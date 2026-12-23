"""Models the Skipstone faceplate + rack in Blender and path traces them (Cycles).

blender -b -P render.py -- <outdir> [--preview] [--only main|rack] [--skip-frames]
Writes linear float crops as .npy; post.py adds bloom + tone map.
"""
import bpy, bmesh, sys, os, math, time
import numpy as np
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from layout import *

argv = sys.argv[sys.argv.index("--") + 1:]
OUT = argv[0]
PREVIEW = "--preview" in argv
ONLY = argv[argv.index("--only") + 1] if "--only" in argv else None
SKIP_FRAMES = "--skip-frames" in argv
BUTTONS_ONLY = "--buttons-only" in argv    # main background + button states, knob frames kept
STYLE = argv[argv.index("--style") + 1] if "--style" in argv else "mix"       # mix (blue ring big, silver small)|classic|ring|glow|edge
KNOB_PREVIEW = "--knob-preview" in argv
os.makedirs(OUT, exist_ok=True)

FONT = None
MARGIN = 40  # extra logical-render px around crops, for bloom in post


def P(px, py, H_, z=0.0):
    return Vector((px / 100.0, (H_ - py) / 100.0, z))


# ---------------------------------------------------------------- materials
def mat(name, base=(0.5, 0.5, 0.5), metal=0.0, rough=0.5, emit=None, strength=0.0,
        coat=0.0, aniso=0.0, spec=0.5):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*base, 1)
    b.inputs["Metallic"].default_value = metal
    b.inputs["Roughness"].default_value = rough
    b.inputs["Specular IOR Level"].default_value = spec
    b.inputs["Coat Weight"].default_value = coat
    b.inputs["Coat Roughness"].default_value = 0.06
    if emit:
        b.inputs["Emission Color"].default_value = (*emit, 1)
        b.inputs["Emission Strength"].default_value = strength
    if aniso:
        b.inputs["Anisotropic"].default_value = aniso
        t = m.node_tree.nodes.new("ShaderNodeTangent")
        t.direction_type = "RADIAL"
        t.axis = "Z"
        m.node_tree.links.new(t.outputs["Tangent"], b.inputs["Tangent"])
    return m


def add_grain(m, scale, bump, rough_lo=None, rough_hi=None, rings=False):
    nt = m.node_tree
    b = nt.nodes["Principled BSDF"]
    tc = nt.nodes.new("ShaderNodeTexCoord")
    noise = nt.nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = scale
    noise.inputs["Detail"].default_value = 3.0
    if rings:  # spun-metal: noise driven by radius only
        ln = nt.nodes.new("ShaderNodeVectorMath"); ln.operation = "LENGTH"
        mul = nt.nodes.new("ShaderNodeVectorMath"); mul.operation = "MULTIPLY"
        mul.inputs[1].default_value = (1, 1, 0)
        comb = nt.nodes.new("ShaderNodeCombineXYZ")
        nt.links.new(tc.outputs["Object"], mul.inputs[0])
        nt.links.new(mul.outputs[0], ln.inputs[0])
        nt.links.new(ln.outputs["Value"], comb.inputs["X"])
        nt.links.new(comb.outputs[0], noise.inputs["Vector"])
    else:
        nt.links.new(tc.outputs["Object"], noise.inputs["Vector"])
    bp = nt.nodes.new("ShaderNodeBump")
    bp.inputs["Strength"].default_value = bump
    bp.inputs["Distance"].default_value = 0.01
    nt.links.new(noise.outputs["Fac"], bp.inputs["Height"])
    nt.links.new(bp.outputs["Normal"], b.inputs["Normal"])
    if rough_lo is not None:
        mr = nt.nodes.new("ShaderNodeMapRange")
        mr.inputs["From Min"].default_value = 0.3
        mr.inputs["From Max"].default_value = 0.7
        mr.inputs["To Min"].default_value = rough_lo
        mr.inputs["To Max"].default_value = rough_hi
        nt.links.new(noise.outputs["Fac"], mr.inputs["Value"])
        nt.links.new(mr.outputs[0], b.inputs["Roughness"])


M = {}


def make_materials():
    M["panel"] = mat("panel", (0.0065, 0.0068, 0.0078), metal=0.55, rough=0.42, spec=0.35)
    add_grain(M["panel"], 38.0, 0.22, 0.36, 0.5)
    M["cheek"] = mat("cheek", (0.014, 0.015, 0.017), metal=1.0, rough=0.3)
    add_grain(M["cheek"], 60.0, 0.15)
    M["chrome"] = mat("chrome", (0.55, 0.57, 0.6), metal=1.0, rough=0.16)
    M["darkchrome"] = mat("darkchrome", (0.09, 0.095, 0.11), metal=1.0, rough=0.2)
    M["knobside"] = mat("knobside", (0.22, 0.23, 0.25), metal=1.0, rough=0.26)
    M["knobtop"] = mat("knobtop", (0.34, 0.35, 0.38), metal=1.0, rough=0.3, aniso=0.75)
    add_grain(M["knobtop"], 90.0, 0.12, 0.22, 0.38, rings=True)
    if STYLE != "classic":
        for key, col in (("knobside", (0.035, 0.038, 0.045)), ("knobtop", (0.052, 0.056, 0.066))):
            M[key].node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (*col, 1)
        M["ringsilver"] = mat("ringsilver", (0.75, 0.78, 0.82), metal=1.0, rough=0.22,
                              emit=(0.7, 0.78, 0.9), strength=0.35)
        M["ringblue"] = mat("ringblue", (0.02, 0.1, 0.4), rough=0.3, emit=(0.015, 0.25, 1.0), strength=4.0)
    M["skirt"] = mat("skirt", (0.012, 0.012, 0.014), metal=0.8, rough=0.25)
    M["glass"] = mat("glass", (0.0018, 0.0022, 0.0032), rough=0.07, spec=0.18, coat=0.15)
    M["lcd"] = mat("lcd", (0.001, 0.0016, 0.003), rough=0.1, spec=0.2)
    M["off"] = mat("notch_off", (0.014, 0.022, 0.045), metal=0.5, rough=0.28, coat=0.25, spec=0.3)
    M["blue"] = mat("notch_blue", (0.02, 0.12, 0.5), rough=0.3, emit=(0.015, 0.22, 1.0), strength=7.5)
    M["red"] = mat("notch_red", (0.4, 0.02, 0.02), rough=0.3, emit=(1.0, 0.012, 0.012), strength=8.0)
    M["orange"] = mat("led_orange", (0.45, 0.14, 0.01), rough=0.3, emit=(1.0, 0.23, 0.004), strength=8.0)
    M["ledoff_ring"] = mat("ring_unlit", (0.16, 0.17, 0.19), metal=1.0, rough=0.28)
    M["ledoff_ptr"] = mat("pointer_unlit", (0.07, 0.008, 0.008), metal=0.5, rough=0.35)
    M["green"] = mat("led_green", (0.01, 0.3, 0.1), rough=0.3, emit=(0.01, 1.0, 0.22), strength=5.5)
    M["violet"] = mat("led_violet", (0.12, 0.03, 0.4), rough=0.3, emit=(0.28, 0.07, 1.0), strength=8.5)
    M["pink"] = mat("led_pink", (0.4, 0.02, 0.15), rough=0.3, emit=(1.0, 0.03, 0.28), strength=7.0)
    M["bluedim"] = mat("blue_trim", (0.01, 0.05, 0.2), rough=0.3, emit=(0.015, 0.2, 1.0), strength=1.8)
    M["ink"] = mat("ink", (0.42, 0.45, 0.5), metal=0.3, rough=0.4, emit=(0.6, 0.66, 0.75), strength=0.06)
    M["inkdim"] = mat("inkdim", (0.17, 0.19, 0.23), metal=0.3, rough=0.4, emit=(0.5, 0.6, 0.8), strength=0.025)
    M["logo"] = mat("logo", (0.8, 0.83, 0.88), metal=1.0, rough=0.32, emit=(0.55, 0.66, 0.85), strength=0.42)
    M["btn"] = mat("btn", (0.03, 0.032, 0.037), metal=0.9, rough=0.3)
    add_grain(M["btn"], 120.0, 0.08)


# ---------------------------------------------------------------- geometry
def link(o):
    bpy.context.scene.collection.objects.link(o)
    return o


def mesh_obj(name, bm, material, smooth=False):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    me.materials.append(material)
    if smooth:
        for p in me.polygons:
            p.use_smooth = True
        me.set_sharp_from_angle(angle=math.radians(38))
    return link(bpy.data.objects.new(name, me))


def bevel(o, width, seg=3):
    md = o.modifiers.new("bev", "BEVEL")
    md.width = width
    md.segments = seg
    md.limit_method = "ANGLE"
    md.angle_limit = math.radians(40)
    md.harden_normals = False
    return o


def rrect_pts(w, h, r, n=8):
    r = min(r, w / 2 - 1e-4, h / 2 - 1e-4)
    pts = []
    for cx, cy, a0 in ((w/2 - r, h/2 - r, 0), (-w/2 + r, h/2 - r, 90),
                       (-w/2 + r, -h/2 + r, 180), (w/2 - r, -h/2 + r, 270)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def prism(name, pts, z0, z1, material, bev=0.0):
    bm = bmesh.new()
    lo = [bm.verts.new((x, y, z0)) for x, y in pts]
    hi = [bm.verts.new((x, y, z1)) for x, y in pts]
    n = len(pts)
    bm.faces.new(hi)
    bm.faces.new(lo[::-1])
    for i in range(n):
        bm.faces.new((lo[i], lo[(i+1) % n], hi[(i+1) % n], hi[i]))
    o = mesh_obj(name, bm, material, smooth=True)
    if bev:
        bevel(o, bev)
    return o


def box(name, cx, cy, w, h, z0, z1, r, material, H_, bev=0.0):
    o = prism(name, rrect_pts(w/100, h/100, r/100), z0, z1, material, bev)
    o.location = P(cx, cy, H_)
    return o


def frame(name, cx, cy, w, h, t, z0, z1, r, material, H_, bev=0.012):
    """Rounded rectangular ring (bezel); w/h are the inner opening."""
    inner = rrect_pts(w/100, h/100, r/100)
    outer = rrect_pts((w + 2*t)/100, (h + 2*t)/100, (r + t)/100)
    bm = bmesh.new()
    n = len(inner)
    vs = [[bm.verts.new((x, y, z)) for x, y in pts] for pts, z in
          ((inner, z0), (inner, z1), (outer, z1), (outer, z0))]
    for k in range(4):
        a, b = vs[k], vs[(k+1) % 4]
        for i in range(n):
            bm.faces.new((a[i], a[(i+1) % n], b[(i+1) % n], b[i]))
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    o = mesh_obj(name, bm, material, smooth=True)
    bevel(o, bev)
    o.location = P(cx, cy, H_)
    return o


def revolve(name, profile, material, seg=128, ribs=0, rib_depth=0.0, rib_range=None):
    """Surface of revolution from [(r, z)], optional knurl ribs on a z range."""
    bm = bmesh.new()
    rings = []
    for r, z in profile:
        ring = []
        for i in range(seg):
            a = 2 * math.pi * i / seg
            rr = r
            if ribs and rib_range and rib_range[0] <= z <= rib_range[1]:
                rr = r * (1 - rib_depth * (0.5 - 0.5 * math.cos(a * ribs)) ** 3)
            ring.append(bm.verts.new((rr * math.cos(a), rr * math.sin(a), z)))
        rings.append(ring)
    for a, b in zip(rings, rings[1:]):
        for i in range(seg):
            bm.faces.new((a[i], a[(i+1) % seg], b[(i+1) % seg], b[i]))
    bm.faces.new(rings[-1])
    bm.faces.new(rings[0][::-1])
    return mesh_obj(name, bm, material, smooth=True)


def text(body, px, py, size, material, H_, z=0.004, align="CENTER", spacing=1.08, extrude=0.003):
    cu = bpy.data.curves.new("t", "FONT")
    cu.body = body
    cu.font = FONT
    cu.size = size / 100
    cu.align_x = align
    cu.align_y = "CENTER"
    cu.space_character = spacing
    cu.extrude = extrude
    cu.materials.append(material)
    o = link(bpy.data.objects.new("t", cu))
    o.location = P(px, py, H_, z)
    return o


def screw(px, py, H_):
    loc = P(px, py, H_)
    w = revolve("washer", [(0.085, 0.0), (0.085, 0.012), (0.07, 0.02)], M["darkchrome"], 48)
    w.location = loc
    h = revolve("screw", [(0.06, 0.018), (0.058, 0.04), (0.048, 0.052), (0.02, 0.055)], M["chrome"], 48)
    h.location = loc
    cut = prism("hex", [(0.026*math.cos(i*math.pi/3), 0.026*math.sin(i*math.pi/3)) for i in range(6)],
                0.052, 0.058, M["skirt"])
    cut.location = loc
    cut.rotation_euler.z = (px * 7 + py) % 60 * math.pi / 180


# ---------------------------------------------------------------- controls
KNOB = {}


def knob(name, H_):
    cx, cy, kind, notches, frames, _ = KNOBS[name]
    g = BIG if kind == "big" else SMALL
    R = g["cap"] / 100
    ring = g["ring"] / 100
    hgt = 0.36 if kind == "big" else 0.22
    loc = P(cx, cy, H_)
    line = None
    style = ("glow" if kind == "big" else "ring") if STYLE == "mix" else STYLE

    base = revolve("base", [(R*1.2, 0.0), (R*1.19, 0.025), (R*1.14, 0.04), (R*1.07, 0.045)], M["darkchrome"])
    base.location = loc
    trim = revolve("trim", [(R*1.105, 0.04), (R*1.09, 0.052), (R*1.075, 0.04)], M["chrome"])
    trim.location = loc

    cap = revolve("cap", [(R*1.02, 0.04), (R*1.0, 0.07), (R*0.985, 0.075), (R*0.96, hgt*0.93),
                          (R*0.92, hgt*0.985), (R*0.86, hgt)],
                  M["knobside"], seg=384, ribs=48 if kind == "big" else 30, rib_depth=0.075,
                  rib_range=(0.072, hgt*0.95))
    cap.location = loc
    top = revolve("top", [(R*0.845, hgt - 0.01), (R*0.83, hgt + 0.012), (R*0.78, hgt + 0.022),
                          (R*0.4, hgt + 0.03), (R*0.02, hgt + 0.032)], M["knobtop"])
    top.location = loc

    if style in ("ring", "glow"):
        line = revolve("edgeline", [(R*0.835, hgt + 0.008), (R*0.815, hgt + 0.03), (R*0.77, hgt + 0.032),
                                    (R*0.75, hgt + 0.012)], M["ringsilver" if style == "ring" else "ringblue"])
        line.location = loc

    # red pointer set into the cap ("edge": a slim line out at the rim)
    pw, pl = (R * 0.085, R * 0.36) if style == "edge" else (R * 0.11, R * 0.42)
    slot = prism("slot", rrect_pts(pw * 1.7, pl * 1.14, pw * 0.8), 0, 0.006, M["skirt"])
    ptr = prism("ptr", rrect_pts(pw, pl, pw * 0.5), 0, 0.012, M["red"])

    segs = []
    for i in range(notches):
        a = math.radians(225 - 270 * i / (notches - 1))
        nl = (0.135 if kind == "big" else 0.08)
        nw = (0.048 if kind == "big" else 0.026)
        d = Vector((math.cos(a), math.sin(a), 0))
        hold = prism("hold", rrect_pts(nl + 0.026, nw + 0.022, (nw + 0.022) / 2), 0.0, 0.016, M["darkchrome"], 0.004)
        hold.location = loc + d * ring
        hold.rotation_euler.z = a
        s = prism("seg", rrect_pts(nl, nw, nw / 2), 0.012, 0.034, M["off"], 0.008)
        s.location = loc + d * ring
        s.rotation_euler.z = a
        segs.append(s)

    KNOB[name] = dict(loc=loc, R=R, hgt=hgt, ptr=ptr, slot=slot, segs=segs,
                      spin=[cap, top], notches=notches, frames=frames, line=line,
                      lit="orange" if name in POWERED else "blue",
                      pr=0.62 if style == "edge" else (0.46 if style in ("ring", "glow") else 0.56))

    if name == "time":
        for i, lbl in enumerate(TIME_LABELS):
            a = math.radians(225 - 270 * i / (notches - 1))
            text(lbl, cx + g["label"] * math.cos(a), cy - g["label"] * math.sin(a), 9.5, M["ink"], H_)
    if name == "count":
        for i in range(16):
            a = math.radians(225 - 270 * i / 15)
            text(str(i + 1), cx + g["label"] * math.cos(a), cy - g["label"] * math.sin(a), 10.0, M["ink"], H_)

    set_knob(name, 0.5)


def set_knob(name, v, power=True):
    k = KNOB[name]
    a = math.radians(225 - 270 * v)
    for o in k["spin"]:
        o.rotation_euler.z = a
    d = Vector((math.cos(a), math.sin(a), 0))
    for o, z in ((k["slot"], k["hgt"] + 0.022), (k["ptr"], k["hgt"] + 0.024)):
        o.location = k["loc"] + d * (k["R"] * k["pr"]) + Vector((0, 0, z))
        o.rotation_euler.z = a - math.pi / 2
    cur = int(v * (k["notches"] - 1) + 0.5)
    for i, s in enumerate(k["segs"]):
        s.data.materials[0] = M["off"] if not power else (M["red"] if i == cur else (M[k["lit"]] if i < cur else M["off"]))
    if name in POWERED:   # unpowered: not one LED on, only metal
        k["ptr"].data.materials[0] = M["red"] if power else M["ledoff_ptr"]
        k["line"].data.materials[0] = M["ringsilver"] if power else M["ledoff_ring"]


BTN = {}


def button(name, H_):
    cx, cy, w, h, _, label, colour, states = BUTTONS[name]
    frame("bfr", cx, cy, w, h, 3.5, 0.0, 0.045, 7, M["darkchrome"], H_, 0.01)
    box("bcap", cx, cy, w - 4, h - 4, 0.0, 0.065, 6, M["btn"], H_, 0.016)
    leds, inks = [], []
    if name == "target":
        for i, lbl in enumerate(["ECHO", "DRY", "BOTH"]):
            y = cy - 18 + 18 * i
            leds.append(box("led", cx - 17, y, 7, 7, 0.06, 0.082, 3.5, M["off"], H_, 0.006))
            text(lbl, cx + 6, y, 10, M["ink"], H_, z=0.068)
    elif name == "invert":   # square key: the legend itself lights up
        leds.append(text(label, cx, cy, 10.5, M["ink"], H_, z=0.068))
    else:
        leds.append(box("led", cx - w/2 + 14, cy, 6, h - 16, 0.06, 0.08, 3, M["off"], H_, 0.006))
        inks.append(text(label, cx + 7, cy, 12.5, M["ink"], H_, z=0.068))
    BTN[name] = dict(leds=leds, states=states, colour=colour)
    set_button(name, 0)


def set_button(name, state):
    leds = BTN[name]["leds"]
    if name == "invert":
        leds[0].data.materials[0] = M[BTN[name]["colour"]] if state else M["ink"]
    elif name == "target":
        for i, l in enumerate(leds):
            l.data.materials[0] = M["blue"] if i == state else M["off"]
    else:
        leds[0].data.materials[0] = M[BTN[name]["colour"]] if state else M["off"]


# ---------------------------------------------------------------- panels
def faceplate(H_, rack):
    w = W
    box("plate", w/2, H_/2, w + 6, H_ + 6, -0.5, 0.0, 4, M["panel"], H_, 0.02)
    # edge chamfer rails
    frame("rim", w/2, H_/2, w - 10, H_ - 8, 3, -0.02, 0.022, 10, M["cheek"], H_, 0.012)
    for x in (17, w - 17):
        for y in (17, H_ - 17):
            screw(x, y, H_)


def build_main():
    faceplate(H, False)
    sx, sy, sw, sh = SCREEN
    cx, cy = sx + sw/2, sy + sh/2
    box("glass", cx, cy, sw + 4, sh + 4, -0.02, 0.006, 8, M["glass"], H)
    frame("bz1", cx, cy, sw + 2, sh + 2, 6, -0.02, 0.085, 8, M["darkchrome"], H, 0.022)
    frame("bz2", cx, cy, sw + 16, sh + 16, 2.2, -0.02, 0.05, 14, M["chrome"], H, 0.008)
    frame("glow", cx, cy, sw + 23, sh + 23, 1.1, 0.0, 0.006, 17, M["bluedim"], H, 0.001)
    for name, (rx, ry, rw, rh) in READOUTS.items():
        box("lcd", rx, ry, rw, rh, -0.02, 0.006, 6, M["lcd"], H)
        frame("lbz", rx, ry, rw, rh, 4, -0.02, 0.05, 6, M["darkchrome"], H, 0.014)

    text("S K I P S T O N E", W/2, 30, 24, M["logo"], H, z=0.006, spacing=1.0, extrude=0.008)
    text("MULTI-TAP DELAY", 96, 31, 10.5, M["inkdim"], H, spacing=1.3)
    text("STEREO  /  VST3", 904, 31, 10.5, M["inkdim"], H, spacing=1.3)
    for x0, x1 in ((180, 388), (612, 820)):
        box("rule", (x0 + x1)/2, 30, x1 - x0, 1.2, 0.0, 0.008, 0.5, M["darkchrome"], H)
    text("TIME", 118, 86, 14, M["ink"], H, spacing=1.35)
    text("REPEATS", 882, 86, 14, M["ink"], H, spacing=1.35)
    text("DECAY", 388, 476, 11.5, M["ink"], H, spacing=1.25)
    text("MIX", 612, 476, 11.5, M["ink"], H, spacing=1.25)
    for n in ("time", "count", "decay", "mix", "washlen", "washamt"):
        knob(n, H)
    text("LENGTH", 842, 524, 9.5, M["ink"], H, spacing=1.2)
    text("WASH", 922, 524, 9.5, M["ink"], H, spacing=1.2)
    for n in POWERED:
        set_knob(n, 0.5, power=False)
    for n in ("sync", "ping", "swell", "bounce", "reverse", "climb", "invert", "dbl", "rack"):
        button(n, H)


def build_rack():
    H_ = RACK_H
    faceplate(H_, True)
    for x0, x1, title in MODULES:
        cx = (x0 + x1) / 2
        box("well", cx, 115, x1 - x0, 190, -0.03, 0.004, 9, M["cheek"], H_, 0.006)
        frame("mfr", cx, 115, x1 - x0 - 4, 186, 2, -0.02, 0.028, 8, M["darkchrome"], H_, 0.008)
        text(title, cx, 44, 12, M["ink"], H_, z=0.012, spacing=1.4)
        box("uline", cx, 58, min(46, x1 - x0 - 30), 1.6, 0.0, 0.012, 0.6, M["bluedim"], H_)
    for n, k in KNOBS.items():
        if k[5] == "rack":
            knob(n, H_)
            text(KNOB_LABELS[n], k[0], 174, 10.5, M["ink"], H_, z=0.012, spacing=1.2)
    button("target", H_)
    text("APPLY TO", 866, 174, 10.5, M["ink"], H_, z=0.012, spacing=1.2)


# ---------------------------------------------------------------- scene
def area(name, loc, size, energy, color, aim, shape="RECTANGLE", sy=None):
    l = bpy.data.lights.new(name, "AREA")
    l.shape = shape
    l.size = size
    l.size_y = sy or size
    l.energy = energy
    l.color = color
    o = link(bpy.data.objects.new(name, l))
    o.location = loc
    o.rotation_euler = (Vector(aim) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    o.visible_camera = False
    return o


def setup(H_):
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    prefs = bpy.context.preferences.addons["cycles"].preferences
    for kind in ("HIP", "OPTIX", "CUDA"):
        try:
            prefs.compute_device_type = kind
        except TypeError:
            continue
        prefs.get_devices()
        devs = [d for d in prefs.devices if d.type == kind]
        if devs:
            for d in prefs.devices:
                d.use = d.type == kind and "9060" in d.name
            if not any(d.use for d in prefs.devices):
                devs[0].use = True
            sc.cycles.device = "GPU"
            print("GPU:", [d.name for d in prefs.devices if d.use])
            break

    s = SCALE if not PREVIEW else 1
    sc.render.resolution_x = W * s
    sc.render.resolution_y = H_ * s
    sc.render.resolution_percentage = 100
    sc.cycles.use_denoising = True
    sc.cycles.denoiser = "OPENIMAGEDENOISE"
    sc.cycles.denoising_use_gpu = True
    sc.cycles.use_adaptive_sampling = True
    sc.cycles.adaptive_threshold = 0.008
    sc.cycles.max_bounces = 8
    sc.cycles.sample_clamp_indirect = 8.0
    sc.cycles.filter_width = 1.3
    sc.render.use_persistent_data = True
    sc.view_settings.view_transform = "Standard"
    sc.render.image_settings.file_format = "OPEN_EXR"
    sc.render.image_settings.color_mode = "RGB"
    sc.render.image_settings.color_depth = "16"

    cam = bpy.data.cameras.new("cam")
    cam.lens = 150
    cam.sensor_width = 36
    cam.sensor_fit = "HORIZONTAL"
    co = link(bpy.data.objects.new("cam", cam))
    co.location = (W / 200, H_ / 200, W / 100 * 150 / 36)
    sc.camera = co

    world = bpy.data.worlds.new("w")
    sc.world = world
    world.use_nodes = True
    nt = world.node_tree
    bg = nt.nodes["Background"]
    env = nt.nodes.new("ShaderNodeTexEnvironment")
    env.image = bpy.data.images.load(os.path.join(
        bpy.utils.system_resource("DATAFILES"), "studiolights", "world", "studio.exr"))
    tc = nt.nodes.new("ShaderNodeTexCoord")
    mp = nt.nodes.new("ShaderNodeMapping")
    mp.inputs["Rotation"].default_value = (math.radians(35), math.radians(-20), math.radians(70))
    nt.links.new(tc.outputs["Generated"], mp.inputs["Vector"])
    nt.links.new(mp.outputs["Vector"], env.inputs["Vector"])
    nt.links.new(env.outputs["Color"], bg.inputs["Color"])
    bg.inputs["Strength"].default_value = 0.34

    cx, cy = W / 200, H_ / 200
    area("key", (cx - 4.0, cy + 4.2, 4.6), 3.2, 210, (1.0, 0.95, 0.9), (cx - 1.0, cy, 0))
    area("fill", (cx + 6.5, cy - 0.5, 3.6), 1.2, 75, (0.72, 0.82, 1.0), (cx + 1.5, cy, 0), sy=5.0)
    area("strip", (cx, cy + 5.0, 2.2), 9.0, 80, (0.85, 0.9, 1.0), (cx, cy + 0.5, 0), sy=0.5)


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    KNOB.clear()
    BTN.clear()
    M.clear()
    global FONT
    FONT = bpy.data.fonts.load(r"C:\Windows\Fonts\bahnschrift.ttf")
    make_materials()


def render(samples):
    """Render the whole panel; return linear float RGB, top row first."""
    sc = bpy.context.scene
    sc.cycles.samples = samples
    tmp = os.path.join(OUT, "_tmp.exr")
    sc.render.filepath = tmp
    bpy.ops.render.render(write_still=True)
    img = bpy.data.images.load(tmp, check_existing=False)
    w, h = img.size
    arr = np.empty(w * h * 4, np.float32)
    img.pixels.foreach_get(arr)
    bpy.data.images.remove(img)
    return arr.reshape(h, w, 4)[::-1, :, :3].astype(np.float16)


def crop(arr, path, rect):
    """Cut a logical-px rect plus bloom margin out of a full render."""
    s = SCALE if not PREVIEW else 1
    H_px, W_px = arr.shape[:2]
    x0, y0, x1, y1 = [int(v * s) for v in rect]
    a, b = max(0, x0 - MARGIN), max(0, y0 - MARGIN)
    c, d = min(W_px, x1 + MARGIN), min(H_px, y1 + MARGIN)
    np.savez(path, img=arr[b:d, a:c], meta=np.array([a, b, x0, y0, x1, y1], np.int32))


def swell_pass(names, H_):
    """Lit and unlit frames of the powered knobs, border-rendering just their corner."""
    s = SCALE
    half = SMALL["half"]
    x0 = min(KNOBS[n][0] for n in names) - half - 24
    x1 = max(KNOBS[n][0] for n in names) + half + 24
    y0 = min(KNOBS[n][1] for n in names) - half - 24
    y1 = min(H_, max(KNOBS[n][1] for n in names) + half + 24)
    sc = bpy.context.scene
    sc.render.use_border = True
    sc.render.use_crop_to_border = True
    sc.render.border_min_x, sc.render.border_max_x = x0 / W, x1 / W
    sc.render.border_min_y, sc.render.border_max_y = 1 - y1 / H_, 1 - y0 / H_
    for power in (True, False):
        for f in range(KNOBS[names[0]][4]):
            for n in names:
                set_knob(n, f / (KNOBS[n][4] - 1), power)
            img = render(64)
            for n in names:
                cx, cy = KNOBS[n][0], KNOBS[n][1]
                rect = [(cx - half - x0) * s, (cy - half - y0) * s, (cx + half - x0) * s, (cy + half - y0) * s]
                a, b = max(0, rect[0] - MARGIN), max(0, rect[1] - MARGIN)
                c, d = min(img.shape[1], rect[2] + MARGIN), min(img.shape[0], rect[3] + MARGIN)
                # meta is in full-panel pixels, as post.py expects
                meta = np.array([a + x0*s, b + y0*s, (cx - half)*s, (cy - half)*s, (cx + half)*s, (cy + half)*s], np.int32)
                np.savez(os.path.join(OUT, f"k_{n}_{f:03d}{'' if power else '_off'}.npz"), img=img[b:d, a:c], meta=meta)
    for n in names:
        set_knob(n, 0.5, power=False)
    sc.render.use_border = False
    print("SWELL KNOBS DONE", flush=True)


for panel, H_, build in (("main", H, build_main), ("rack", RACK_H, build_rack)):
    if ONLY and ONLY != panel:
        continue
    reset()
    build()
    setup(H_)
    if KNOB_PREVIEW:
        sc = bpy.context.scene
        sc.render.use_border = True
        sc.render.use_crop_to_border = True
        for n in ("time", "decay"):
            cx, cy = KNOBS[n][0], KNOBS[n][1]
            half = (BIG if KNOBS[n][2] == "big" else SMALL)["half"] + 6
            sc.render.border_min_x, sc.render.border_max_x = (cx - half) / W, (cx + half) / W
            sc.render.border_min_y, sc.render.border_max_y = 1 - (cy + half) / H_, 1 - (cy - half) / H_
            np.savez(os.path.join(OUT, f"{STYLE}_{n}.npz"), img=render(160))
        break
    # background notches stay dark: all their light comes from the knob crops
    for n in KNOB:
        for seg in KNOB[n]["segs"]:
            seg.data.materials[0] = M["off"]
    np.savez(os.path.join(OUT, f"bg_{panel}.npz"), img=render(48 if PREVIEW else 320),
             meta=np.array([], np.int32))
    if PREVIEW or SKIP_FRAMES:
        continue
    # controls never overlap, so every full render advances all of them at once
    knobs = {n: k for n, k in KNOBS.items() if k[5] == panel}
    buttons = {n: b for n, b in BUTTONS.items() if b[4] == panel}
    powered = [n for n in knobs if n in POWERED]
    for n in powered:
        del knobs[n]
    total = 2 if BUTTONS_ONLY else max(k[4] for k in knobs.values())
    for f in range(total):
        for n, k in knobs.items():
            set_knob(n, min(f, k[4] - 1) / (k[4] - 1))
        for n, b in buttons.items():
            set_button(n, min(f, b[7] - 1))
        t0 = time.time()
        img = render(64)
        for n, k in knobs.items():
            if f < k[4] and not BUTTONS_ONLY:
                half = (BIG if k[2] == "big" else SMALL)["half"]
                crop(img, os.path.join(OUT, f"k_{n}_{f:03d}.npz"), (k[0] - half, k[1] - half, k[0] + half, k[1] + half))
        for n, b in buttons.items():
            if f < b[7]:
                cx, cy, w, h = b[0], b[1], b[2], b[3]
                crop(img, os.path.join(OUT, f"b_{n}_{f}.npz"), (cx - w/2 - BUTTON_PAD, cy - h/2 - BUTTON_PAD,
                                                             cx + w/2 + BUTTON_PAD, cy + h/2 + BUTTON_PAD))
        print("FRAME", panel, f + 1, "/", total, round(time.time() - t0, 2), "s", flush=True)
    if powered and "--no-swell" not in argv:
        swell_pass(powered, H_)
print("ALL DONE")
