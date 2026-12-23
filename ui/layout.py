# Single source of truth for UI geometry (logical px, origin top-left).
# gen_layout.py turns this into src/Layout.h.
W, H, RACK_H = 1000, 540, 230
SCALE = 2                       # render pixels per logical px

SCREEN = (230, 62, 540, 284)    # x, y, w, h
READOUTS = {"time": (118, 326, 128, 32), "count": (882, 326, 128, 32)}

BIG = dict(cap=52, ring=73, label=90, half=106)
SMALL = dict(cap=19, ring=29, half=38)

# name: (cx, cy, kind, notches, frames, panel)
KNOBS = {
    "time":      (118, 196, "big", 14, 53, "main"),
    "count":     (882, 196, "big", 16, 16, "main"),
    "decay":     (388, 424, "small", 21, 41, "main"),
    "mix":       (612, 424, "small", 21, 41, "main"),
    "washlen":   (842, 482, "small", 21, 41, "main"),
    "washamt":   (922, 482, "small", 21, 41, "main"),
    "damp":      (62, 118, "small", 21, 41, "rack"),
    "lowcut":    (138, 118, "small", 21, 41, "rack"),
    "highcut":   (214, 118, "small", 21, 41, "rack"),
    "drive":     (290, 118, "small", 21, 41, "rack"),
    "wobble":    (388, 118, "small", 21, 41, "rack"),
    "width":     (464, 118, "small", 21, 41, "rack"),
    "duck":      (540, 118, "small", 21, 41, "rack"),
    "dblamt":    (638, 118, "small", 21, 41, "rack"),
    "dbldetune": (714, 118, "small", 21, 41, "rack"),
    "dbltime":   (790, 118, "small", 21, 41, "rack"),
    "output":    (946, 118, "small", 21, 41, "rack"),
}

# name: (cx, cy, w, h, panel, label, led colour, states)
BUTTONS = {
    "sync":   (118, 376, 92, 32, "main", "SYNC", "blue", 2),
    "ping":   (882, 376, 112, 32, "main", "PING PONG", "blue", 2),
    "swell":  (882, 418, 112, 32, "main", "SWELL", "orange", 2),
    "bounce": (118, 420, 112, 30, "main", "BOUNCE", "green", 2),
    "reverse": (118, 464, 112, 30, "main", "REVERSE", "violet", 2),
    "climb":  (104, 508, 84, 30, "main", "CLIMB", "pink", 2),
    "invert": (163, 508, 28, 28, "main", "INV", "pink", 2),
    "dbl":    (500, 424, 108, 32, "main", "DOUBLER", "blue", 2),
    "rack":   (500, 505, 156, 28, "main", "SETTINGS", "blue", 2),
    "target": (866, 122, 56, 62, "rack", "", "blue", 3),
}
BUTTON_PAD = 14

TIME_LABELS = ["1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T",
               "1/8D", "1/4", "1/2T", "1/4D", "1/2", "1/2D", "1/1"]

KNOB_LABELS = {"decay": "DECAY", "mix": "MIX", "damp": "DAMP", "lowcut": "LOW CUT",
               "highcut": "HIGH CUT", "drive": "DRIVE", "wobble": "WOBBLE",
               "width": "WIDTH", "duck": "DUCK", "dblamt": "AMOUNT",
               "dbldetune": "DETUNE", "dbltime": "SPREAD", "output": "OUTPUT"}

# knobs that sit completely dark until SWELL is on (rendered lit and unlit)
POWERED = ("washlen", "washamt")

# rack module frames: (x0, x1, title)
MODULES = [(16, 336, "TONE"), (344, 584, "MOTION"), (592, 900, "DOUBLER"), (908, 984, "OUT")]
