"""Bloom + filmic tone map for render.py output.  python post.py <rawdir> <assetdir>"""
import sys, os, glob
import numpy as np
from PIL import Image

raw, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)


def box1d(a, r, axis):
    a = np.moveaxis(a, axis, 0)
    pad = np.concatenate([np.repeat(a[:1], r + 1, 0), a, np.repeat(a[-1:], r, 0)], 0)
    c = np.cumsum(pad, 0, dtype=np.float64)
    res = (c[2*r + 1:] - c[:-(2*r + 1)]) / (2*r + 1)
    return np.moveaxis(res.astype(np.float32), 0, axis)


def blur(a, sigma):
    r = max(1, int(round(sigma)))
    for _ in range(3):
        a = box1d(box1d(a, r, 0), r, 1)
    return a


def develop(img, s):
    img = np.nan_to_num(img.astype(np.float32))
    lum = img.max(axis=2, keepdims=True)
    bright = img * np.clip((lum - 0.7) / np.maximum(lum, 1e-4), 0, None)
    glow = 0.45 * blur(bright, 2.2*s) + 0.33 * blur(bright, 6*s) + 0.22 * blur(bright, 14*s)
    x = (img + glow * 0.46) * 1.12
    # filmic (ACES fit) then sRGB
    y = np.clip((x * (2.51*x + 0.03)) / (x * (2.43*x + 0.59) + 0.14), 0, 1)
    y = np.where(y <= 0.0031308, y*12.92, 1.055*np.power(np.maximum(y, 1e-6), 1/2.4) - 0.055)
    return np.clip(y, 0, 1)


def save(arr, path):
    rng = np.random.default_rng(7)
    d = (rng.random(arr.shape) - 0.5) / 255.0      # dither: no banding on the black panel
    Image.fromarray((np.clip(arr + d, 0, 1) * 255 + 0.5).astype(np.uint8)).save(
        path, quality=93, subsampling=0)


bgs = {}
for p in ("main", "rack"):
    f = os.path.join(raw, f"bg_{p}.npz")
    if os.path.exists(f):
        a = np.load(f)["img"]
        s = a.shape[1] / 1000
        bgs[p] = develop(a, s)
        save(bgs[p], os.path.join(out, f"bg_{p}.jpg"))

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from layout import KNOBS, BUTTONS, POWERED

n = 0
for f in sorted(glob.glob(os.path.join(raw, "[kb]_*.npz"))):
    base = os.path.basename(f)[:-4]
    name = base.split("_")[1]
    panel = KNOBS[name][5] if base[0] == "k" else BUTTONS[name][4]
    z = np.load(f)
    a, b, x0, y0, x1, y1 = z["meta"]
    s = bgs[panel].shape[1] / 1000
    crop = develop(z["img"], s)[y0 - b:y1 - b, x0 - a:x1 - a]
    bg = bgs[panel][y0:y1, x0:x1]
    h, w = bg.shape[:2]
    # feather into the background so crop edges never show
    yy, xx = np.mgrid[0:h, 0:w]
    if base[0] == "k":      # round, so neighbouring rack knobs never overwrite each other
        r = np.hypot(xx + 0.5 - w/2, yy + 0.5 - h/2)
        soft = 9 if name in POWERED else 4    # the orange glow is wide: fade it out longer
        m = np.clip((min(w, h)/2 - r) / (soft * s), 0, 1)[..., None]
    else:
        edge = np.minimum(np.minimum(xx, w - 1 - xx), np.minimum(yy, h - 1 - yy))
        m = np.clip((edge - 1) / (9 * s), 0, 1)[..., None]
    save(bg + (crop - bg) * m, os.path.join(out, base + ".jpg"))
    n += 1
print("assets:", len(bgs), "bg,", n, "crops")
