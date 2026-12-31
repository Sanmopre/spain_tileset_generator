"""Draws the pictures of facades for import_textures.py: walls of scanned material with openings, frames, glass, blinds,
shutters, railings, mouldings and bands laid out in whole window bays and storeys.

A facade is an array of six bands (H x W):
  0..2  colour, sRGB 0..255
  3     height above the wall, metres: goes into the normal map only
  4     roughness
  5     depth behind the wall, metres, 0 .. REVEAL; GLASS where one looks through a pane. It is written into the red channel of the
        roughness picture (depth_to_red), from which Iris makes windows that lie back in the wall and rooms behind the glass. Red
        is free in glTF's metallic-roughness picture, so every other viewer shows the plain picture."""
from __future__ import annotations

import numpy as np

BANDS = 6
REVEAL = 0.24     # deepest reveal, metres
GLASS = 0.5
IRON, SHADOW = [30, 31, 33], [0, 0, 0]


def depth_to_red(depth):
    """0..1: 1 is the wall's face, 0 is glass; 0.5 m from one end to the other"""
    return 1.0 - np.clip(depth, 0, GLASS) / GLASS


class Wall:
    """The canvas, in metres: x to the right, y up from the lower edge. What sticks out of one side comes in at the other."""

    def __init__(self, colour, canvas_m, ppm, roughness):
        h, w = colour.shape[1:]
        self.ppm, self.size, self.shape = ppm, canvas_m, (h, w)
        flat = np.zeros((1, h, w), np.float32)
        self.img = np.concatenate([np.clip(colour, 0, 250), flat, flat + roughness, flat]).astype(np.float32)

    def box(self, x0, y0, x1, y1):
        """(rows, columns, x, y): the pixels of a box, wrapped round, and where they are in metres (from the box's own numbers)"""
        p, (h, w) = self.ppm, self.shape
        c = np.arange(int(round(x0 * p)), max(int(round(x1 * p)), int(round(x0 * p)) + 1))
        r = np.arange(int(round(y0 * p)), max(int(round(y1 * p)), int(round(y0 * p)) + 1))
        return np.ix_((h - 1 - r) % h, c % w), ((c + 0.5) / p)[None], ((r + 0.5) / p)[:, None]

    def fill(self, x0, y0, x1, y1, colour=None, alpha=1.0, z=None, rough=None, depth=None, where=None):
        """`where(x, y)`: the share of each pixel that is filled (or true / false)"""
        if x1 <= x0 or y1 <= y0:
            return
        ix, x, y = self.box(x0, y0, x1, y1)
        a = np.broadcast_to(np.asarray(where(x, y), np.float32) if where else np.float32(1), (y.size, x.size))
        if colour is not None:
            k = a * alpha
            for b in range(3):
                col = colour[b] if not callable(colour) else colour(x, y)[b]
                band = self.img[b]
                band[ix] = band[ix] * (1 - k) + col * k
        for b, v in ((3, z), (4, rough), (5, depth)):
            if v is not None:
                band = self.img[b]
                band[ix] = np.where(a > 0.5, v, band[ix])

    def shade(self, x0, y0, x1, y1, alpha):
        self.fill(x0, y0, x1, y1, SHADOW, alpha)


def arch(cx, spring, w, rise):
    """True under an arch of span w that starts at the height `spring` and rises `rise` at its middle (0: a flat top)"""
    if rise <= 0:
        return lambda x, y: (abs(x - cx) <= w / 2) & (y <= spring)
    r = (w * w / 4 + rise * rise) / (2 * rise)
    return lambda x, y: (abs(x - cx) <= w / 2) & ((y <= spring) | ((x - cx) ** 2 + (y - (spring + rise - r)) ** 2 <= r * r))


def railing(wall, x0, x1, y0, height, colour=IRON, step=0.115, belly=False, depth=0.0):
    """Iron bars in front of an opening, in the plane of the wall: the room lies far behind them"""
    bar = 0.009
    wall.fill(x0, y0, x1, y0 + height, colour, rough=0.55, z=0.03, depth=depth,
              where=lambda x, y: (abs((x - x0) % step - step / 2) < bar) | (y > y0 + height - 0.04) | (y < y0 + 0.03) | (abs(y - y0 - height * 0.80) < 0.008))
    if belly:   # rings between the bars
        r = step * 0.46
        wall.fill(x0, y0 + height * 0.82, x1, y0 + height - 0.03, colour, rough=0.55, z=0.03, depth=depth,
                  where=lambda x, y: abs(np.hypot((x - x0) % step - step / 2, y - (y0 + height * 0.88)) - r * 0.8) < 0.008)


def opening(wall, cx, y0, s, rng):
    """One window or french window, its lower edge at y0. s: see FACADES in import_textures.py"""
    w, h, rise = s["w"], s["h"], s.get("rise", 0.0)
    x0, x1, y1 = cx - w / 2, cx + w / 2, y0 + h
    spring = y1 - rise
    inside = arch(cx, spring, w, rise)
    # --- what frames it on the wall
    t = s.get("surround", 0)
    if t:
        col, foot = s["surround_colour"], y0 - (t if s.get("surround_foot") else 0)
        out = arch(cx, spring, w + 2 * t, rise + t if rise else 0)
        top = y1 + t
        around = (lambda x, y: out(x, y)) if rise else (lambda x, y: np.ones(np.broadcast(x, y).shape, bool))
        wall.fill(x0 - t, foot, x1 + t, top, col, 0.92, z=0.035, rough=0.8, where=around)
        wall.fill(x0 - t, foot, x1 + t, top, [c * 0.84 for c in col], 0.6, where=lambda x, y: around(x, y) & (abs(abs(x - cx) - w / 2 - t * 0.45) < 0.008) & (y < spring))
        wall.fill(x1 + t, foot - 0.03, x1 + t + 0.035, top - 0.03, SHADOW, 0.28)
        if s.get("quoins"):      # long and short stones, as on brick houses
            e, course = 0.13, 0.32
            for k in range(int(h / course) + 1):
                if k % 2:
                    a, b = y0 + k * course, min(y0 + (k + 1) * course, y1)
                    for q0, q1 in ((x0 - t - e, x0 - t), (x1 + t, x1 + t + e)):
                        wall.fill(q0, a, q1, b, col, 0.92, z=0.03)
    if (top_piece := s.get("lintel")) is not None:
        col, e, th = s.get("surround_colour", [205, 200, 188]), t + s.get("lintel_over", 0.12), s.get("lintel_h", 0.16)
        y = y1 + t + (0.0 if top_piece == "beam" else 0.10)
        wall.shade(x0 - e, y - 0.09, x1 + e, y, 0.33)
        wall.fill(x0 - e, y, x1 + e, y + th, col, 0.95, z=0.07, rough=0.8)
        if top_piece == "cornice":
            wall.fill(x0 - e - 0.05, y + th, x1 + e + 0.05, y + th + 0.05, [min(255, c * 1.06) for c in col], z=0.11)
        if top_piece == "pediment":
            half, up = w / 2 + e + 0.05, 0.34
            tri = lambda x, y_: (y_ - (y + th)) <= up * (1 - abs(x - cx) / half)
            wall.fill(cx - half, y + th, cx + half, y + th + up, [c * 0.9 for c in col], z=0.05, where=tri)
            wall.fill(cx - half, y + th, cx + half, y + th + up, col, z=0.10, where=lambda x, y_: tri(x, y_) & ((y_ - (y + th)) > up * (1 - abs(x - cx) / half) - 0.055))
        if s.get("keystone"):
            wall.fill(cx - 0.09, y1 - 0.02, cx + 0.09, y1 + t + 0.14, col, z=0.08)
    if s.get("brick_arch"):      # bricks on edge over the opening
        out = arch(cx, spring, w + 0.5, rise + 0.25)
        col = s["brick_arch"]
        wall.fill(x0 - 0.25, spring - 0.02, x1 + 0.25, y1 + 0.27, col, 0.8, z=0.03, where=lambda x, y: out(x, y) & ~inside(x, y))
        wall.fill(x0 - 0.25, spring - 0.02, x1 + 0.25, y1 + 0.27, [c * 0.55 for c in col], 0.7,
                  where=lambda x, y: out(x, y) & ~inside(x, y) & ((np.arctan2(x - cx, y - spring + w * 0.7) * (w + 0.4)) % 0.075 < 0.012))
    # --- shutters folded back on the wall
    if s.get("shutter") and s.get("leaves", "open") == "open":
        c, lw = s["shutter"], w / 2
        for a in (x0 - lw - 0.02 - t, x1 + 0.02 + t):
            wall.fill(a + 0.04, y0 - 0.03, a + lw + 0.04, y1 - 0.04, SHADOW, 0.28)
            louvres(wall, a, a + lw, y0 + 0.02, y1 - 0.01 - rise, c, 0.0, z=0.035)
    # --- the hole, the frame, the glass
    back = s.get("reveal", 0.18)
    dark = s.get("reveal_colour", [150, 143, 130])
    wall.fill(x0, y0, x1, y1, dark, z=-0.08, rough=0.9, depth=back, where=inside)
    f, spec = 0.05, s["frame"]
    in_frame = arch(cx, spring, w - 0.05, max(rise - 0.02, 0) if rise else 0)
    wall.fill(x0 + 0.025, y0 + 0.02, x1 - 0.025, y1 - (0 if rise else 0.03), spec, z=-0.05, rough=0.42, depth=back, where=in_frame)
    glass = arch(cx, spring - (0 if rise else f + 0.03), w - 0.05 - 2 * f, max(rise - f, 0) if rise else 0)
    panel = s.get("panel", 0.0)                                       # french windows: a wooden panel at the foot
    g0, g1 = y0 + f + 0.02 + panel, y1 - f * 0.4
    cols = s.get("casements", 2)
    rows = s.get("panes", 1)

    def pane(x, y):
        u = (x - (x0 + 0.025 + f)) / (w - 0.05 - 2 * f) * cols % 1.0
        ok = glass(x, y) & (np.minimum(u, 1 - u) > (0.028 / (w / cols) if cols > 1 else -1))
        transom = s.get("transom")
        if transom:
            ok = ok & (abs(y - (y1 - transom)) > 0.03)
        if rows > 1:
            v = (y - g0) / max(g1 - g0 - (transom or 0), 0.1) * rows
            ok = ok & ((abs(v - np.round(v)) > 0.011 * rows / (g1 - g0)) | (np.round(v) < 1) | (v > rows - 0.2))
        return ok
    sky = lambda x, y: [58 - 30 * (g1 - y) / (g1 - g0), 70 - 34 * (g1 - y) / (g1 - g0), 84 - 38 * (g1 - y) / (g1 - g0)]
    wall.fill(x0, g0, x1, g1, sky, z=-0.07, rough=0.06, depth=GLASS, where=pane)
    if panel:
        wall.fill(x0 + 0.09, y0 + 0.07, cx - 0.04, y0 + panel, [c * 0.82 for c in spec], z=-0.06)
        wall.fill(cx + 0.04, y0 + 0.07, x1 - 0.09, y0 + panel, [c * 0.82 for c in spec], z=-0.06)
    if s.get("curtain") and rng.random() < s["curtain"]:            # thin white cloth right behind some panes
        part = rng.choice([1.0, 0.5, 0.35])
        cloth = lambda x, y: [205 + 16 * np.sin((x - x0) * 62)] * 3
        keep = lambda x, y: pane(x, y) & (abs(x - cx) > w / 2 * (1 - part))
        wall.fill(x0, g0, x1, g1, cloth, 0.78, rough=0.25, depth=back + 0.02, where=keep)
    if s.get("blind") and (blinds := s.get("blind_open")):          # roller blind, let down to somewhere
        shut = (1 - rng.choice(blinds)) * (h - 0.1)
        c = s["blind"]
        if shut > 0.05:
            lo = y1 - 0.02 - shut
            wall.fill(x0 + 0.03, lo, x1 - 0.03, y1 - 0.02, c, z=-0.045, rough=0.6, depth=back * 0.72, where=inside)
            wall.fill(x0 + 0.03, lo, x1 - 0.03, y1 - 0.02, [v * 0.62 for v in c], 0.55, z=-0.052, where=lambda x, y: inside(x, y) & ((y - lo) % 0.045 < 0.011))
            wall.fill(x0 + 0.03, lo - 0.02, x1 - 0.03, lo + 0.015, [v * 0.5 for v in c], 0.8, depth=back * 0.72)
    if s.get("shutter") and s.get("leaves") == "mixed":             # louvred leaves inside the reveal, each open, ajar or shut
        n = 2
        for k in range(n):
            if rng.random() < 0.55:
                a = x0 + 0.02 + k * (w - 0.04) / n
                louvres(wall, a, a + (w - 0.04) / n - 0.005, y0 + 0.02, spring - 0.02, s["shutter"], back * 0.6, z=-0.03)
    # soft shade at the head and the left side of the hole; Iris adds the real depth close up
    wall.fill(x0, y1 - 0.16, x1, y1, SHADOW, 0.42, where=lambda x, y: inside(x, y) * np.clip(1 - (y1 - y) / 0.16, 0, 1))
    wall.fill(x0, y0, x0 + 0.07, y1, SHADOW, 0.35, where=inside)
    # --- in front of it
    if s.get("bars"):                                               # a window grille, standing out from the wall
        e = 0.07
        wall.fill(x0 - e, y0 - e, x1 + e, y1 + e, IRON, rough=0.55, z=0.05, depth=0.0,
                  where=lambda x, y: (abs((x - x0 + e) % 0.12 - 0.06) < 0.0085) | (abs((y - y0 + e) % (h / 3 + 0.03) - 0.02) < 0.012))
    if s.get("railing"):
        railing(wall, x0 - 0.03, x1 + 0.03, y0 + 0.02, s["railing"], s.get("railing_colour", IRON), belly=s.get("belly", False))
    if s.get("sill", True) and y0 > 0.3:
        c = s.get("sill_colour", [206, 200, 188])
        wall.fill(x0 - 0.06, y0 - 0.055, x1 + 0.06, y0 + 0.01, c, z=0.05, rough=0.8, depth=0)
        wall.shade(x0 - 0.06, y0 - 0.12, x1 + 0.06, y0 - 0.055, 0.27)
        # rain runs off the ends of the sill
        for e in (x0 - 0.05, x1 + 0.01):
            wall.fill(e, y0 - 0.9, e + 0.05, y0 - 0.06, [60, 56, 50], 0.16, where=lambda x, y: np.clip((y - (y0 - 0.9)) / 0.84, 0, 1))


def louvres(wall, x0, x1, y0, y1, c, depth, z):
    wall.fill(x0, y0, x1, y1, c, z=z, rough=0.6, depth=depth)
    mid = (y0 + y1) / 2
    wall.fill(x0 + 0.05, y0 + 0.07, x1 - 0.05, y1 - 0.07, [v * 0.55 for v in c], 0.75, z=z - 0.012,
              where=lambda x, y: ((y - y0) % 0.055 < 0.02) & (abs(y - mid) > 0.045))


def glazing(wall, spec, k, rng):
    """A storey of a glass or office front, the k-th from below."""
    win, floor, (w, _) = spec["window"], spec["floor_m"], wall.size
    y0, style = k * floor, win["style"]
    if style in ("curtain", "ribbon"):
        curtain = style == "curtain"
        sill = y0 + win["spandrel"]
        head = y0 + floor - (0.0 if curtain else 0.35)
        n = int(round(w / win["pane_m"]))
        if not curtain:
            wall.fill(0, sill, w, head, [40, 42, 44], z=-0.10, depth=0.18)
        tone_hi, tone_lo = win.get("tone", [46, 60, 70]), win.get("band", [36, 46, 54])
        for i in range(n):
            x0, x1, dark, e = i * w / n, (i + 1) * w / n, rng.uniform(0.8, 1.15), 0.03
            parts = [(sill, head, tone_hi, True)] + ([(y0, sill, tone_lo, False)] if curtain else [])
            for a, b, tone, clear in parts:
                back = 0.03 if curtain else 0.18
                wall.fill(x0, a, x1, b, win["frame"], z=0.0 if curtain else -0.08, rough=0.4, depth=0.0 if curtain else back)
                col = lambda x, y: [t * dark * (0.85 + 0.5 * (y - a) / (b - a)) for t in tone]
                wall.fill(x0 + e, a + e, x1 - e, b - e, col, z=-0.04 if curtain else -0.10, rough=0.05 if clear else 0.12, depth=GLASS if clear else back)
            if rng.random() < win.get("blinds", 0.28):
                lo = head - (head - sill) * rng.uniform(0.25, 0.8)
                wall.fill(x0 + e, lo, x1 - e, head - e, [168, 168, 163], 0.6, depth=0.06 if curtain else 0.2)
        if fin := win.get("fins"):
            for i in range(int(round(w / fin))):
                x = i * fin
                wall.fill(x + 0.05, y0, x + 0.16, y0 + floor, SHADOW, 0.3)
                wall.fill(x - 0.05, y0, x + 0.05, y0 + floor, win["fin_colour"], z=0.12, rough=0.35, depth=0)
        if not curtain:
            wall.fill(0, sill - 0.05, w, sill, [170, 172, 172], z=0.05, rough=0.4)
            wall.shade(0, sill - 0.10, w, sill - 0.05, 0.25)
        return
    # "grid": a deep frame of stone or concrete with one large pane in each bay
    bay, pier = spec["bay_m"], win["pier"]
    for i in range(spec["bays"]):
        x0, x1, a, b = i * bay + pier / 2, (i + 1) * bay - pier / 2, y0 + win["spandrel"], y0 + floor - 0.12
        wall.fill(x0, a, x1, b, [120, 116, 108], z=-0.1, depth=0.22)
        wall.shade(x0, b - 0.2, x1, b, 0.35)
        wall.fill(x0 + 0.02, a + 0.02, x1 - 0.02, b - 0.02, win["frame"], rough=0.4, depth=0.22)
        half = (x0 + x1) / 2
        tone = [44, 56, 64]
        for p, q in ((x0 + 0.08, half - 0.03), (half + 0.03, x1 - 0.08)):
            d = rng.uniform(0.8, 1.2)
            wall.fill(p, a + 0.08, q, b - 0.08, lambda x, y: [t * d * (0.9 + 0.5 * (y - a) / (b - a)) for t in tone], z=-0.12, rough=0.05, depth=GLASS)
            if rng.random() < 0.3:
                wall.fill(p, b - (b - a) * rng.uniform(0.3, 0.8), q, b - 0.08, [170, 168, 160], 0.6, depth=0.23)


def draw(spec, colour, roughness, ppm, rng):
    """The six bands of a facade. colour: the wall's material over the whole canvas"""
    bays, floors, bay, floor = spec["bays"], spec["floors"], spec["bay_m"], spec["floor_m"]
    canvas = [bay * bays, floor * floors]
    wall = Wall(colour, canvas, ppm, roughness)
    for axis, step in enumerate(spec.get("joints_m", [])):          # joints between panels
        for k in range(int(round(canvas[axis] / step))) if step else ():
            q = k * step
            box = (q, 0, q + 0.016, canvas[1]) if axis == 0 else (0, q, canvas[0], q + 0.016)
            wall.fill(*box, [58, 56, 52], 0.7, z=-0.015)
    for b in spec.get("bands", []):                                 # string courses, slabs, rows of patterned brick
        for f in range(floors):
            y0, y1 = f * floor + b["y"], f * floor + b["y"] + b["h"]
            wall.shade(0, y0 - 0.06, canvas[0], y0, 0.22 if b.get("z", 0) > 0 else 0.0)
            wall.fill(0, y0, canvas[0], y1, b["colour"], b.get("alpha", 0.94), z=b.get("z", 0.03), rough=b.get("rough"))
            if p := b.get("pattern"):                               # diamonds or teeth in a second colour
                s = b["h"]
                pick = {"diamond": lambda x, y: abs((x % (1.5 * s)) - 0.75 * s) + abs(y - (y0 + y1) / 2) < 0.36 * s, "teeth": lambda x, y: (x % 0.24 < 0.12) & (y > y0 + s * 0.45)}[p]
                wall.fill(0, y0, canvas[0], y1, b["second"], 0.9, z=b.get("z", 0.03) + 0.02, where=pick)
    if p := spec.get("pilasters"):
        for i in range(bays):
            x = i * bay
            wall.fill(x + p["w"] / 2, 0, x + p["w"] / 2 + 0.04, canvas[1], SHADOW, 0.25)
            wall.fill(x - p["w"] / 2, 0, x + p["w"] / 2, canvas[1], p["colour"], p.get("alpha", 0.9), z=0.06)
    win = spec.get("window")
    for f in range(floors if win else 0):
        if win["style"] in ("curtain", "ribbon", "grid"):
            glazing(wall, spec, f, rng)
            continue
        for b in range(bays):
            s, shift = win, 0.0
            if win.get("small_every") and (b + f * win.get("small_step", 0)) % win["small_every"] == win["small_every"] - 1:
                s = {**win, **win["small"]}                         # a bathroom or a staircase
            if win.get("shift"):
                shift = win["shift"] * (1 if (b + f) % 2 else -1)
            opening(wall, (b + 0.5) * bay + shift, f * floor + s["y"], s, rng)
    return wall.img, canvas
