"""Rolling stock for sidings and depots. Every car: its middle at the origin, the head of the rails at z = 0, front to +y. The paint of the
sides is one picture (livery, drawn by the same table that places windows and doors), the glass lies on it as panes of their own.
The liveries are free inventions in the manner of what runs in Spain; there are no logos."""
from __future__ import annotations

import math

import numpy as np
from PIL import Image, ImageDraw

from core import V

KITS = {}
PX, STRIP, ZLO, ZHI, SPAN = 4096, 400, .30, 4.40, 26.5              # the picture: pixels wide, pixels per car, heights and length it covers, m


def kit(f):
    KITS[f.__name__] = f; return f


# ------------------------------------------------------------------ what the cars are like
def _even(a, b, n, w): return [(a + (b - a) * (i + .5) / n - w / 2, a + (b - a) * (i + .5) / n + w / 2) for i in range(n)]


# L length of the body, hw half width, z0 and z1 skirt and top of the roof, nose: how long the shaped front is (0: none), windows [(y0, y1)] between wz,
# doors [(middle, width)] from dz up, bogies [y]
CARS = {
    "commuter_end": dict(L=22.0, hw=1.47, z0=.42, z1=3.92, nose=1.9, wz=(1.92, 2.92), windows=[(-10.2, -8.9), (-5.9, -4.2), (-3.9, -2.2), (-1.9, -.5), (2.5, 4.2), (4.5, 6.0)], doors=[(-7.4, 1.3), (1.0, 1.3)], dz=.98, bogies=(-9.2, 6.9), cab=(8.5, 9.7), colour="red"),
    "commuter_mid": dict(L=17.6, hw=1.47, z0=.42, z1=3.92, nose=0, wz=(1.92, 2.92), windows=[(-8.0, -6.4), (-6.1, -4.7), (-1.9, -.1), (.1, 1.9), (4.7, 6.1), (6.4, 8.0)], doors=[(-3.3, 1.3), (3.3, 1.3)], dz=.98, bogies=(-7.0, 7.0), colour="red"),
    "highspeed_end": dict(L=25.4, hw=1.475, z0=.38, z1=3.86, nose=6.6, wz=(2.02, 2.76), windows=_even(-9.6, 3.6, 7, 1.55), doors=[(-11.1, .95)], dz=1.18, bogies=(-8.7, 8.2), cab=(4.9, 5.9), colour="plum"),
    "highspeed_mid": dict(L=24.4, hw=1.475, z0=.38, z1=3.86, nose=0, wz=(2.02, 2.76), windows=_even(-9.9, 9.9, 10, 1.6), doors=[(-11.1, .95), (11.1, .95)], dz=1.18, bogies=(-8.7, 8.7), colour="plum"),
    "metro_end": dict(L=17.5, hw=1.36, z0=.48, z1=3.60, nose=1.1, wz=(1.78, 2.72), windows=[(-7.9, -6.9), (-4.6, -2.7), (.2, 2.1), (4.9, 5.7)], doors=[(-5.75, 1.3), (-1.25, 1.3), (3.45, 1.3)], dz=1.06, bogies=(-5.6, 5.6), cab=(6.35, 7.0), colour="blue"),
    "metro_mid": dict(L=17.2, hw=1.36, z0=.48, z1=3.60, nose=0, wz=(1.78, 2.72), windows=[(-8.0, -6.9), (-4.7, -2.4), (-.6, .6), (2.4, 4.7), (6.9, 8.0)], doors=[(-5.8, 1.3), (-1.5, 1.3), (1.5, 1.3), (5.8, 1.3)], dz=1.06, bogies=(-5.6, 5.6), colour="blue"),
    "tram_end": dict(L=10.4, hw=1.32, z0=.18, z1=3.42, nose=1.7, wz=(1.25, 2.62), windows=[(-5.0, -3.6), (-3.4, -1.8), (.3, 2.0)], doors=[(-.75, 1.3), (2.75, .8)], dz=.36, bogies=(-1.9,), cab=(3.0, 3.35), colour="green"),
    "tram_mid": dict(L=7.0, hw=1.32, z0=.18, z1=3.42, nose=0, wz=(1.25, 2.62), windows=[(-3.35, -1.9), (-1.7, -.2), (1.9, 3.35)], doors=[(.95, 1.3)], dz=.36, bogies=(), colour="green"),
    "locomotive": dict(L=17.8, hw=1.49, z0=1.02, z1=3.95, nose=1.5, wz=(2.1, 2.9), windows=[], doors=[], dz=1.1, bogies=(-5.2, 5.2), cab=(6.6, 7.35), colour="freight", both=True),
}
PAINT = {  # body, stripe, doors, low
    "red": ((233, 233, 230), (176, 26, 42), (176, 26, 42), (96, 98, 102)), "plum": ((236, 236, 234), (104, 26, 74), (214, 214, 212), (150, 152, 156)),
    "blue": ((230, 232, 232), (32, 104, 176), (32, 104, 176), (70, 78, 90)), "green": ((236, 236, 232), (34, 128, 96), (52, 56, 60), (52, 56, 60)),
    "freight": ((206, 208, 206), (164, 30, 34), (206, 208, 206), (78, 80, 84))}
ROW = {n: i for i, n in enumerate(CARS)}


def uv(name, y, z):
    row = ROW[name]; return (y / SPAN + .5, 1 - (row * STRIP + STRIP * (ZHI - min(max(z, ZLO), ZHI)) / (ZHI - ZLO)) / PX)


def livery():
    """the sides of all cars, one row each"""
    im = Image.new("RGB", (PX, PX), (160, 160, 160)); rng = np.random.default_rng(12); s = 2
    for name, c in CARS.items():
        body, stripe, door, low = PAINT[c["colour"]]; W, H = PX * s // 1, STRIP * s
        r = Image.new("RGB", (W, H), body); d = ImageDraw.Draw(r); X = lambda y: (y / SPAN + .5) * W; Z = lambda z: (ZHI - z) / (ZHI - ZLO) * H
        box = lambda y0, y1, z0, z1, col, rad=0, **k: d.rounded_rectangle([X(y0), Z(z1), X(y1), Z(z0)], rad * W / SPAN, fill=col, **k)
        h = c["L"] / 2; w0, w1 = c["wz"]; k = c["colour"]
        box(-14, 14, 0, c["z0"] + .30, low)
        if k == "red":
            box(-14, 14, c["z0"] + .30, c["z0"] + .46, stripe); box(-14, 14, w1 + .30, w1 + .36, stripe)
            if c["nose"]: d.polygon([(X(h - 5.2), Z(.3)), (X(14), Z(.3)), (X(14), Z(4.4)), (X(h - 3.2), Z(4.4))], fill=stripe)
        if k == "plum":
            box(-14, 14, 1.52, 1.72, stripe); box(-14, 14, 1.44, 1.48, stripe)
            if c["nose"]: d.polygon([(X(h - 9), Z(1.52)), (X(h - 1), Z(.95)), (X(14), Z(.95)), (X(14), Z(1.15)), (X(h - 1), Z(1.15)), (X(h - 8), Z(1.72))], fill=stripe)
        if k == "blue": box(-14, 14, c["z0"] + .30, 1.42, stripe); box(-14, 14, w1 + .34, 4.4, stripe)
        if k == "green":
            box(-14, 14, w1 + .12, w1 + .42, stripe); box(-14, 14, c["z0"] + .3, c["z0"] + .52, stripe)
            if c["nose"]: d.polygon([(X(h - 2.6), Z(.2)), (X(14), Z(.2)), (X(14), Z(4.4)), (X(h - 1.6), Z(4.4))], fill=stripe)
        if k == "freight":
            box(-14, 14, 1.0, 1.45, low); box(-14, 14, 1.52, 1.62, (236, 190, 40))
            for e in (-1, 1): d.polygon([(X(e * (h - 3.4)), Z(1.62)), (X(e * 14), Z(1.62)), (X(e * 14), Z(4.4)), (X(e * (h - 2.2)), Z(4.4))], fill=stripe)
            for y in (-3.6, -1.2, 1.2, 3.6):                                            # louvres of the machine room
                box(y - .95, y + .95, 2.35, 3.15, (120, 122, 124), .03)
                for i in range(12): box(y - .9, y + .9, 2.40 + i * .06, 2.43 + i * .06, (62, 64, 66))
            for y in (-5.6, -2.4, 0, 2.4, 5.6): box(y - .008, y + .008, 1.1, 3.4, (130, 132, 132))
        if c["windows"] and k != "red" and k != "blue": box(c["windows"][0][0] - .25, c["windows"][-1][1] + .25, w0 - .10, w1 + .10, (34, 37, 41), .12)      # dark band around the windows
        if k == "red": box(c["windows"][0][0] - .2, c["windows"][-1][1] + .2, w0 - .08, w1 + .08, (38, 40, 44), .1)
        for y0, y1 in c["windows"]: box(y0 - .05, y1 + .05, w0 - .05, w1 + .05, (24, 26, 28), .10); box(y0, y1, w0, w1, (46, 56, 62), .08)
        for y, w in c["doors"]:
            top = min(w1 + .16, c["z1"] - .5); box(y - w / 2 - .05, y + w / 2 + .05, c["dz"] - .04, top + .05, (40, 42, 44), .06); box(y - w / 2, y + w / 2, c["dz"], top, door, .05)
            for e in ((-1, 1) if w > 1 else (0,)):
                a = y + e * w / 4; q = w / 4 - .09 if e else w / 2 - .16; box(a - q, a + q, w0 - .22, top - .14, (42, 50, 56), .07)
            if w > 1: box(y - .008, y + .008, c["dz"], top, (30, 32, 34))
            box(y + w / 2 + .12, y + w / 2 + .20, 1.75 if c["dz"] > .6 else 1.2, 1.85 if c["dz"] > .6 else 1.3, (90, 200, 90))
        if c.get("cab") and k != "red":
            for e in ((1, -1) if c.get("both") else (1,)): a, b = sorted((e * c["cab"][0], e * c["cab"][1])); box(a - .05, b + .05, w0 - .05, w1 + .02, (24, 26, 28), .08); box(a, b, w0, w1 - .03, (46, 56, 62), .06)
        elif c.get("cab"): box(c["cab"][0] - .05, c["cab"][1] + .05, w0 - .05, w1 + .02, (24, 26, 28), .08); box(*c["cab"], w0, w1 - .03, (46, 56, 62), .06)
        for y in np.arange(-h + 1.3, h - .5, 2.6): box(y - .006, y + .006, c["z0"], c["z0"] + .30, (30, 32, 34))            # flaps of the skirt
        a = np.asarray(r.resize((PX, STRIP), Image.LANCZOS), float) / 255
        from pictures import noise
        n = np.concatenate([noise(1024, 60, 60 + ROW[name])] * 4, 1)[:STRIP]; v = np.concatenate([noise(1024, 5, 90 + ROW[name])] * 4, 1)[:STRIP]
        run = np.repeat(np.convolve(rng.random(PX), np.ones(9) / 9, "same")[None], STRIP, 0); low_ = np.linspace(0, 1, STRIP)[:, None] ** 2.2          # brake dust below, streaks from the roof
        a = a * (1 - .05 * n - .03 * v)[..., None]; t = np.clip(low_ * (.18 + .34 * n) + .10 * np.clip(run - .5, 0, 1) * 2, 0, .5)[..., None]; a = a * (1 - t) + V([.30, .25, .20]) * t
        im.paste(Image.fromarray((np.clip(a, 0, 1) * 255).astype(np.uint8)), (0, ROW[name] * STRIP))
    return np.asarray(im, float) / 255


# ------------------------------------------------------------------ the body
SHAPE = [(.90, 0.0), (.985, .13), (1.0, .30), (1.0, .56), (.975, .72), (.90, .84), (.76, .925), (.52, .975), (.24, .995), (0, 1.0)]       # half of the section: share of the half width, share of the height


def ring(c, y, wide=1.0, low=0.0, high=1.0, lean=0.0, lod=0, square=0.0):
    """the section at y: `wide` of the width, between the shares low and high of the height; lean: how far its top lies back"""
    half = SHAPE if lod == 0 else [SHAPE[i] for i in ((0, 2, 3, 5, 6, 7, 9) if lod == 1 else (0, 3, 5, 7, 9))]
    H = c["z1"] - c["z0"]; P = []
    for sx, q in half:
        z = c["z0"] + H * (low + (high - low) * q); P.append((c["hw"] * wide * sx, y - lean * q ** 1.6, z))
    return P + [(-x, y_, z) for x, y_, z in reversed(P[:-1])]


def body(mk, name):
    """shell with its paint, front and roof; returns the rings of the front"""
    c = CARS[name]; h, n, lod = c["L"] / 2, c["nose"], mk.lod; k = c["colour"]; steps = (12, 5, 3)[lod]; R = []
    def front(e):
        out = []
        for i in range(1, steps + 1):
            t = i / steps
            if k == "plum": t = 1 - (1 - t) ** 1.6                                         # closer rings where the tip is round
            y = h - n + n * t
            if k == "plum": u = t ** 26; wide, high, low, lean = (1 - .62 * t ** 2.6) * (1 - .55 * u), (1 - .60 * t ** 1.35 - .05 * t ** 6) * (1 - .30 * u), .02 * t + .07 * u, 0
            elif k in ("red", "blue", "freight"): q = {"red": 1.0, "blue": .55, "freight": .50}[k]; wide, high, low, lean = 1 - .20 * q * t ** 2.8, 1 - .16 * q * t ** 2, .02 * t, 1.25 * q * t
            else: wide, high, low, lean = 1 - .26 * t ** 2.4, 1 - .12 * t ** 2, .03 * t, 1.15 * t
            r = ring(c, y, wide, low, high, lean, lod); out.append(r if e > 0 else [(x, -y_, z) for x, y_, z in r])
        return out
    a = -h + (n if c.get("both") else 0); mid = [a, h - n] if lod else list(np.linspace(a, h - n, 7))
    R = [ring(c, y, lod=lod) for y in mid] + (front(1) if n else [])
    if c.get("both"): R = front(-1)[::-1] + R
    m = len(R[0]); P = V([p for r in R for p in r]); N = np.zeros_like(P); F = []
    for i in range(len(R) - 1):
        for j in range(m - 1): F.append((i * m + j, (i + 1) * m + j, (i + 1) * m + j + 1, i * m + j + 1))
    ctr = V([0, 0, c["z0"] + .45 * (c["z1"] - c["z0"])]); G = []
    for f in F:
        q = np.cross(P[f[2]] - P[f[0]], P[f[3]] - P[f[1]]); o = P[list(f)].mean(0) - ctr; o[1] = max(0, abs(o[1]) - (h - n)) * np.sign(o[1])
        if q @ o < 0: q = -q; f = f[::-1]
        G.append(f); N[list(f)] += q
    N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-9)
    sorts = {}; top = c["z0"] + .845 * (c["z1"] - c["z0"])
    for f in G:
        q = np.cross(P[f[1]] - P[f[0]], P[f[2]] - P[f[1]]); q /= max(np.linalg.norm(q), 1e-9); mid_ = P[list(f)].mean(0); nose = abs(mid_[1]) > h - n
        up = q[2] > .62 and mid_[2] > top and not (nose and k in ("plum", "red", "green"))
        sorts.setdefault("roof" if up else "livery", []).append(f)
    for mat, fs in sorts.items():
        ids = sorted({i for f in fs for i in f}); at = {v: i for i, v in enumerate(ids)}
        mk.add([tuple(P[i]) for i in ids], [tuple(at[i] for i in f) for f in fs], mat, uvs=[uv(name, P[i][1], P[i][2]) for i in ids] if mat == "livery" else None, smooth=True, closed=False, normals=[tuple(N[i]) for i in ids])
    ends = [R[0], R[-1]]
    for e, r in zip((-1, 1), ends): mk.add(list(r), [tuple(range(m)) if e < 0 else tuple(reversed(range(m)))], "train_dark" if not (n and (e > 0 or c.get("both"))) else {"red": "train_red", "plum": "white", "blue": "train_dark", "green": "train_dark", "freight": "train_red"}[k], closed=False)
    return R


def pane(mk, c, y0, y1, z0, z1, mat="train_glass", out=.012):
    """a window on both sides, bent as the side is"""
    H = c["z1"] - c["z0"]; zs = [z0, (z0 + z1) / 2, z1] if mk.lod == 0 else [z0, z1]
    def x(z):
        q = (z - c["z0"]) / H; return c["hw"] * float(np.interp(q, [s[1] for s in SHAPE], [s[0] for s in SHAPE]))
    for e in (-1, 1):
        vs = [(e * (x(z) + out), y, z) for z in zs for y in (y0, y1)]; fs = [(2 * i, 2 * i + 1, 2 * i + 3, 2 * i + 2) for i in range(len(zs) - 1)]
        mk.add(vs, fs if e > 0 else [f[::-1] for f in fs], mat, smooth=True, closed=False)


def screen(mk, c, zlo, zhi, share, flip=1):
    """the windscreen: a piece of the front, a little in front of it"""
    lod = mk.lod; n, h, k = c["nose"], c["L"] / 2, c["colour"]; H = c["z1"] - c["z0"]; cols, rows = (12, 6)[lod > 0], (5, 2)[lod > 0]; P = []
    q0 = {"red": 1.0, "blue": .55, "freight": .50}.get(k, 1.0); wide = 1 - .20 * q0 if k != "green" else .74; high = 1 - .16 * q0 if k != "green" else .88; lean = 1.25 * q0 if k != "green" else 1.15; low = .02 if k != "green" else .03
    for i in range(rows + 1):
        z = zlo + (zhi - zlo) * i / rows; q = ((z - c["z0"]) / H - low) / (high - low); w = c["hw"] * wide * float(np.interp(q, [s[1] for s in SHAPE], [s[0] for s in SHAPE])) * share
        for j in range(cols + 1): t = 2 * j / cols - 1; P.append((w * t, h - lean * max(q, 0) ** 1.6 + .02, z))
    m = cols + 1; F = [(i * m + j + 1, i * m + j, (i + 1) * m + j, (i + 1) * m + j + 1) for i in range(rows) for j in range(cols)]
    for e in ((1, -1) if c.get("both") else (1,)): mk.add([(x * e, y * e, z) for x, y, z in P], F, "train_glass", smooth=True, closed=False)


def bogie(mk, y, r=.44, base=2.4, gauge=1.668, frame="train_dark"):
    """two axles in a frame with springs and axle boxes"""
    x = gauge / 2 + .035
    if mk.lod == 2: [mk.box(s * x - .06, s * x + .06, y - base / 2 - r, y + base / 2 + r, .02, .72, frame) for s in (-1, 1)]; return
    for e in (-1, 1):
        ye = y + e * base / 2
        mk.rod((-x, ye, r), (x, ye, r), .085, "rail_rust", 10)
        for s in (-1, 1):
            a = [(0, 0), (.16, 0), (.17, .03), (r - .08, .02), (r - .07, -.02), (r, -.02), (r + .006, .085), (r + .03, .09), (r + .03, .118), (0, .10)]        # disc, tyre and flange, from the outside in
            mk.spun((s * (x + .035), ye, r), (s * (x - .2), ye, r), a, "wheel", mk.num(28, 12))
            mk.box(s * (x + .06), s * (x + .24), ye - .15, ye + .15, r - .14, r + .16, frame, .03)
            if mk.lod == 0:
                mk.spun((s * (x + .23), ye, r), (s * (x + .29), ye, r), [(.11, 0), (.11, .03), (.07, .05), (0, .05)], frame, 12)
                for q in (-.24, .24): mk.spun((s * (x + .15), ye + q, r + .02), (s * (x + .15), ye + q, r + .3), [(0, 0)] + [(.075 + .012 * (i % 2), .02 + i * .022) for i in range(12)] + [(0, .28)], "rubber", 10)
    for s in (-1, 1):
        q = s * (x + .15); pr = [(-base / 2 - .42, .62), (-base / 2 - .42, .74), (-base / 2 + .25, .78), (-.55, .58), (.55, .58), (base / 2 - .25, .78), (base / 2 + .42, .74), (base / 2 + .42, .62), (base / 2 - .28, .62), (.5, .42), (-.5, .42), (-base / 2 + .28, .62)]
        mk.prism([(y + a, b) for a, b in pr], q - .06, q + .06, frame, "yz")
        if mk.lod == 0:
            for w in (-.22, .22): mk.spun((q, y + w, .58), (q, y + w, .98), [(0, 0), (.13, 0), (.14, .06), (.12, .1), (.14, .16), (.12, .22), (.14, .28), (.12, .34), (.12, .4), (0, .4)], "rubber", 14)
            mk.tube([(q + s * .10, y - .9, .70), (q + s * .12, y - .2, .92), (q + s * .10, y + .7, .72)], .018, "rubber", 6)
    mk.box(-x, x, y - .18, y + .18, .5, .72, frame, .03)
    if mk.lod == 0:
        for e in (-1, 1): mk.box(-.4, .4, y + e * .62 - .22, y + e * .62 + .22, .26, .62, frame, .04)                                      # motors


def pantograph(mk, y, z, flip=1):
    """folded down"""
    if mk.lod == 2: mk.box(-.75, .75, y - .9, y + .9, z, z + .28, "steel_far"); return
    for x in (-.45, .45):
        for q in (-.5, .5): mk.spun((x, y + q, z), (x, y + q, z + .22), [(.05, 0), (.075, .03), (.045, .06), (.075, .09), (.045, .12), (.075, .15), (.05, .18), (.05, .22)], "porcelain", 10)
        mk.flat((x, y - .6, z + .24), (x, y + .6, z + .24), .06, .05, "steel")
    mk.flat((-.5, y - .5, z + .24), (.5, y - .5, z + .24), .08, .05, "steel"); mk.flat((-.5, y + .5, z + .24), (.5, y + .5, z + .24), .06, .05, "steel")
    mk.rod((0, y - .5 * flip, z + .28), (0, y + .95 * flip, z + .36), .035, "steel", 8); [mk.rod((s * .06, y + .95 * flip, z + .36), (s * .32, y - .55 * flip, z + .46), .018, "steel", 6) for s in (-1, 1)]
    for q in (-.16, .16): mk.tube([(-.85, y - .55 * flip + q, z + .34), (-.62, y - .55 * flip + q, z + .47), (.62, y - .55 * flip + q, z + .47), (.85, y - .55 * flip + q, z + .34)], .018, "brass", 6)


def units(mk, z, list_):
    """boxes on the roof: (y, length, half width, height)"""
    for y, l, w, h in list_:
        mk.loft([(z - .15, w, l / 2, .06, 0, y), (z + h - .05, w, l / 2, .06, 0, y), (z + h, w - .06, l / 2 - .06, .04, 0, y)], "roof", 3)
        if mk.lod == 0:
            for q in np.arange(y - l / 2 + .25, y + l / 2 - .2, .34): mk.box(-w + .16, w - .16, q, q + .16, z + h - .004, z + h + .012, "train_dark")


def lamps(mk, c, z, x, y, r=.09):
    """head lamps and tail lamps of a front (off: the trains stand there with nobody in them)"""
    for e in ((1, -1) if c.get("both") else (1,)):
        for s in (-1, 1):
            for q, m in ((0, "lamp_glass"), (.24, "lens_off_red")):
                if mk.lod == 2: continue
                p = (s * (x - q), e * (y - .03), z); mk.spun(p, (p[0], p[1] + e * .06, z), [(r + .02, 0), (r + .02, .04), (r, .045)], "steel", 14); mk.spun((p[0], p[1] + e * .03, z), (p[0], p[1] + e * .08, z), [(r, 0), (r, .012), (0, .02)], m, 14)


def coupler(mk, y, e, z=.95):
    if mk.lod == 2: return
    mk.rod((0, y, z), (0, y + e * .38, z), .07, "train_dark", 10); mk.box(-.17, .17, y + e * .34, y + e * .46, z - .15, z + .15, "steel_dark", .03); mk.box(-.6, .6, y - .06, y + .06, z - .25, z + .2, "train_dark", .02)


def buffers(mk, y, e, z=1.05):
    for s in (-1, 1):
        x = s * .98; mk.spun((x, y - e * .02, z), (x, y + e * .52, z), [(.13, 0), (.13, .22), (.09, .24), (.09, .46), (.22, .48), (.22, .52), (0, .54)], "steel_dark", 16)
    mk.box(-1.35, 1.35, y - e * .10, y, z - .2, z + .2, "train_dark", .02)
    if mk.lod == 0: mk.tube([(0, y, z), (0, y + e * .25, z - .1), (0, y + e * .32, z - .34), (0, y + e * .2, z - .4)], .03, "steel_dark", 8); mk.tube([(.45, y, z - .1), (.45, y + e * .2, z - .35), (.42, y + e * .12, z - .55)], .022, "rubber", 6)


def gangway(mk, c, y, e, l=.36):
    """bellows between two cars"""
    w, z0, z1 = c["hw"] * .84, c["z0"] + .25, c["z1"] - .28; n = (6, 2, 1)[mk.lod]; o = lambda q: [(-w + q, z0 + q), (w - q, z0 + q), (w - q, z1 - q), (-w + q, z1 - q)]
    for i in range(n): a = y + e * l * i / n; mk.prism(o(.0 if i % 2 == 0 else .07), min(a, a + e * l / n), max(a, a + e * l / n), "rubber")


def number(mk, c, y, z, cell, w=1.4, h=.22):
    if mk.lod == 2: return
    for e in (-1, 1): s = mk.sub(); s.picture(-w / 2, w / 2, z - h / 2, z + h / 2, 0, cell); mk.put(s, (e * (c["hw"] + .008), y, 0), -e * math.pi / 2)


def glazing(mk, name):
    c = CARS[name]; w0, w1 = c["wz"]
    if mk.lod == 2: return
    for a, b in c["windows"]: pane(mk, c, a, b, w0, w1)
    for y, w in c["doors"]:
        top = min(w1 + .16, c["z1"] - .5)
        for e in ((-1, 1) if w > 1 else (0,)): a = y + e * w / 4; q = w / 4 - .09 if e else w / 2 - .16; pane(mk, c, a - q, a + q, w0 - .22, top - .14)
    if c.get("cab"):
        for e in ((1, -1) if c.get("both") else (1,)): a, b = sorted((e * c["cab"][0], e * c["cab"][1])); pane(mk, c, a, b, w0, w1 - .03)


def under(mk, c, spans):
    """equipment below the floor"""
    for a, b in spans:
        n = max(1, round((b - a) / 2.2))
        for i in range(n if mk.lod == 0 else 1):
            y0, y1 = (a + (b - a) * i / n + .06, a + (b - a) * (i + 1) / n - .06) if mk.lod == 0 else (a, b); mk.box(-c["hw"] * .88, c["hw"] * .88, y0, y1, c["z0"] - .14 + .03 * (i % 2), c["z0"] + .1, "train_dark", .04)


# ------------------------------------------------------------------ passenger trains
def passenger(mk, name, roof, gauge=1.668, r=.44, base=2.5, pan=None, lamp=None, num=None):
    c = CARS[name]; body(mk, name); glazing(mk, name); h = c["L"] / 2
    if c["nose"] and c["colour"] != "plum": screen(mk, c, *lamp["screen"], lamp.get("share", .86))
    if c["nose"] and c["colour"] == "plum": bullet(mk, c)
    for y in c["bogies"]: bogie(mk, y, r, base, gauge)
    units(mk, c["z1"], roof)
    if pan is not None: pantograph(mk, pan, c["z1"] + .02)
    if lamp and "z" in lamp: lamps(mk, c, lamp["z"], lamp["x"], h - lamp.get("back", 0))
    if num: number(mk, c, num[1], num[2], num[0])
    b = sorted(c["bogies"]); e = [-h + .4, *[q for y in b for q in (y - base / 2 - .9, y + base / 2 + .9)], h - c["nose"] * .9 - .3]
    under(mk, c, [(p, q) for p, q in zip(e[::2], e[1::2]) if q - p > 1])
    if c["z0"] > .3 or c["nose"] == 0: gangway(mk, c, -h, -1); [gangway(mk, c, h, 1) if not c["nose"] else None if c["colour"] == "plum" else coupler(mk, h - .15, 1, .75 if c["colour"] != "green" else .5)]


def bullet(mk, c):
    """the windscreen of the high-speed front: on the slope, over the driver"""
    lod = mk.lod; h, n = c["L"] / 2, c["nose"]; P, cols, rows = [], (12, 6, 4)[lod], (8, 4, 2)[lod]; H = c["z1"] - c["z0"]
    def surf(t, q): wide, high, low = 1 - .62 * t ** 2.6, 1 - .60 * t ** 1.35 - .05 * t ** 6, .02 * t; return c["hw"] * wide, c["z0"] + H * low, H * (high - low)
    for i in range(rows + 1):
        t = .13 + .33 * i / rows; w, z0, hh = surf(t, 0); y = h - n + n * t; S = .74 - .12 * abs(2 * i / rows - 1) ** 3
        for j in range(cols + 1): a = 2 * j / cols - 1; q = float(np.interp(S * abs(a), [x for x, _ in SHAPE[::-1][:6]], [z for _, z in SHAPE[::-1][:6]])); P.append((w * S * a, y, z0 + hh * q + .02))
    m = cols + 1; mk.add(P, [(i * m + j, i * m + j + 1, (i + 1) * m + j + 1, (i + 1) * m + j) for i in range(rows) for j in range(cols)], "train_glass", smooth=True, closed=False)
    for s in (-1, 1):                                                                       # lamps in the cheeks
        t = .80; w, z0, hh = surf(t, 0); y = h - n + n * t
        if lod < 2: mk.spun((s * w * .80, y - .10, z0 + hh * .60), (s * w * 1.0, y + .20, z0 + hh * .62), [(.11, 0), (.11, .10), (0, .14)], "lamp_glass", 14)


@kit
def train_commuter_end(mk): passenger(mk, "commuter_end", [(-7.5, 3.2, 1.0, .30), (-2.5, 3.0, 1.0, .26), (3.2, 3.2, 1.0, .30)], lamp=dict(screen=(2.0, 3.12), z=1.42, x=1.02), num=("n_commuter", 7.6, 1.62))


@kit
def train_commuter_mid(mk): passenger(mk, "commuter_mid", [(-5.6, 3.0, 1.0, .30), (5.6, 3.0, 1.0, .30)], pan=0.0)


@kit
def train_highspeed_end(mk): passenger(mk, "highspeed_end", [(-10.6, 2.6, .9, .12), (0, 8.0, .8, .10)], gauge=1.435, r=.46, base=2.5, num=("n_highspeed", -7.4, 1.05))


@kit
def train_highspeed_mid(mk): passenger(mk, "highspeed_mid", [(-6.8, 6.0, .85, .12), (7.0, 5.5, .85, .12)], gauge=1.435, r=.46, base=2.5, pan=0.0)


@kit
def train_metro_end(mk): passenger(mk, "metro_end", [(-4.4, 3.0, .9, .22), (3.0, 3.0, .9, .22)], gauge=1.445, r=.43, base=2.2, lamp=dict(screen=(1.9, 3.0), z=1.32, x=.98), num=("n_metro", 5.3, 1.32))


@kit
def train_metro_mid(mk): passenger(mk, "metro_mid", [(-4.6, 3.0, .9, .22), (4.6, 3.0, .9, .22)], gauge=1.445, r=.43, base=2.2, pan=0.0)


@kit
def train_tram_end(mk): passenger(mk, "tram_end", [(-2.8, 3.4, .95, .26), (1.4, 2.4, .95, .26)], gauge=1.435, r=.30, base=1.8, lamp=dict(screen=(1.05, 2.75), z=.80, x=.92, share=.90))


@kit
def train_tram_mid(mk): passenger(mk, "tram_mid", [(-1.9, 2.4, .95, .26)], gauge=1.435, r=.30, base=1.8, pan=1.2)


# ------------------------------------------------------------------ freight
@kit
def train_locomotive(mk):
    c = CARS["locomotive"]; body(mk, "locomotive"); glazing(mk, "locomotive"); screen(mk, c, 2.15, 3.12, .84); h = c["L"] / 2
    for y in c["bogies"]: bogie(mk, y, .55, 2.9)
    units(mk, c["z1"], [(0, 5.0, 1.1, .16), (-4.0, 1.2, .8, .3)]); [pantograph(mk, y, c["z1"] + .02, f) for y, f in ((-5.2, 1), (5.2, -1))]
    lamps(mk, c, 1.62, 1.08, h - .02); number(mk, c, 0, 1.92, "n_loco", 2.2, .34)
    mk.box(-1.2, 1.2, -2.9, 2.9, .28, 1.02, "train_dark", .06); mk.box(-1.40, 1.40, -h + .1, h - .1, .92, 1.08, "train_dark")
    for e in (-1, 1):
        buffers(mk, e * (h - .02), e)
        if mk.lod == 2: continue
        mk.prism([(-1.3, .28), (1.3, .28), (1.2, .72), (-1.2, .72)], e * (h - .12), e * (h - .02), "train_dark")
        for s in (-1, 1):
            for i in range(3): mk.box(s * 1.18, s * 1.46, e * 7.9 - .22, e * 7.9 + .22, .42 + i * .26, .45 + i * .26, "steel")
            if mk.lod == 0: [mk.tube([(s * 1.52, e * (7.9 + q), 1.15), (s * 1.56, e * (7.9 + q), 1.3), (s * 1.56, e * (7.9 + q), 2.4), (s * 1.50, e * (7.9 + q), 2.5)], .016, "inox", 6) for q in (-.36, .36)]


def wagon_frame(mk, L, z=1.12, sag=.0, mat="train_dark", base=1.8):
    h = L / 2; b = h - 2.3
    for s in (-1, 1): mk.ibeam((s * .62, -h + .1, z - .19), (s * .62, h - .1, z - .19), .16, .38, mat)
    if mk.lod < 2: [mk.box(-1.25, 1.25, y - .07, y + .07, z - .22, z - .02, mat) for y in np.linspace(-h + .5, h - .5, max(4, round(L / 2.2)))]
    for e in (-1, 1): bogie(mk, e * b, .46, base); buffers(mk, e * h, e)
    if mk.lod == 0: mk.spun((-.3, 1.0, .72), (-.3, 2.0, .72), [(0, 0), (.18, .04), (.2, .1), (.2, .9), (.18, .96), (0, 1.0)], mat, 14); mk.rod((-.3, 1.0, .72), (-.3, -2.0, .8), .03, "steel_dark", 6)


@kit
def train_flat(mk):
    """container wagon, 60 feet"""
    wagon_frame(mk, 18.6, 1.16)
    for s in (-1, 1): mk.bar((s * 1.22, -9.2, 1.0), (s * 1.22, 9.2, 1.0), [(-.05, -.16), (.05, -.16), (.05, .16), (-.05, .16)], "train_rust")
    if mk.lod < 2: [mk.box(s * 1.0, s * 1.22, y - .09, y + .09, 1.14, 1.20, "steel_dark") for s in (-1, 1) for y in (-9.1, -3.0, 3.0, 9.1)]


def box_container(mk, y, L, mat, cell):
    x, z0, z1 = 1.219, 1.20, 3.79; h = L / 2
    if mk.lod: mk.box(-x, x, y - h, y + h, z0, z1, mat); return
    n = round(L / .276)
    for s in (-1, 1):                                                                       # corrugated sides
        P = [(s * (x - .036 * (i % 4 in (2, 3))), y - h + .09 + (L - .18) * i / (4 * n), z) for z in (z0 + .16, z1 - .10) for i in range(4 * n + 1)]; m = 4 * n + 1
        mk.add(P, [(i, i + 1, m + i + 1, m + i) if s > 0 else (i + 1, i, m + i, m + i + 1) for i in range(4 * n)], mat, closed=False)
    mk.box(-x + .02, x - .02, y - h + .05, y + h - .05, z1 - .05, z1 - .01, mat); mk.box(-x + .05, x - .05, y - h + .06, y + h - .06, z0 + .05, z0 + .14, "train_dark")
    for s in (-1, 1):
        for e in (-1, 1): mk.box(s * (x - .15), s * x, y + e * (h - .13), y + e * h, z0, z1, mat, .012); [mk.box(s * (x - .165), s * (x + .003), y + e * (h - .175), y + e * (h + .003), z, z + .12, "steel_dark", .01) for z in (z0, z1 - .12)]
        mk.box(s * (x - .06), s * x, y - h, y + h, z0, z0 + .17, mat); mk.box(s * (x - .06), s * x, y - h, y + h, z1 - .11, z1, mat)
    mk.box(-x + .1, x - .1, y - h + .02, y - h + .07, z0 + .1, z1 - .1, mat)
    e = y + h; mk.box(-x + .1, x - .1, e - .08, e - .03, z0 + .1, z1 - .1, mat); mk.box(-.01, .01, e - .04, e - .02, z0 + .15, z1 - .12, "train_dark")
    for q in (-.85, -.35, .35, .85): mk.rod((q, e - .005, z0 + .15), (q, e - .005, z1 - .12), .018, "steel", 8); mk.box(q - .02, q + .2, e - .01, e + .012, z0 + 1.0, z0 + 1.04, "steel")
    for s in (-1, 1): q = mk.sub(); q.picture(-.9, .9, z0 + 1.55, z0 + 2.2, 0, cell); mk.put(q, (s * (x + .004), y + (h - 1.5) * .8, 0), -s * math.pi / 2)


@kit
def train_containers_a(mk): train_flat(mk); box_container(mk, -3.05, 12.19, "box_blue", "c_blue"); box_container(mk, 6.15, 6.06, "box_red", "c_red")


@kit
def train_containers_b(mk): train_flat(mk); box_container(mk, 3.05, 12.19, "box_green", "c_green"); box_container(mk, -6.15, 6.06, "box_ochre", "c_ochre")


@kit
def train_tank(mk):
    """tank wagon, 14.4 m"""
    wagon_frame(mk, 14.4, 1.05); R, z, h = 1.42, 2.56, 6.6
    mk.spun((0, -h, z), (0, h, z), [(0, 0), (.6, .04), (1.0, .14), (1.28, .33), (R, .62)] + ([(R, 2 * h * i / 6) for i in range(1, 6)]) + [(R, 2 * h - .62), (1.28, 2 * h - .33), (1.0, 2 * h - .14), (.6, 2 * h - .04), (0, 2 * h)], "tank_grey", mk.num(40, 18, 10))
    for y in (-4.6, 0, 4.6): mk.prism([(-1.2, 1.0), (1.2, 1.0), (1.3, 1.95), (0, 1.35), (-1.3, 1.95)], y - .12, y + .12, "train_dark") if mk.lod < 2 else None
    if mk.lod == 2: return
    for y in (-4.6, -1.5, 1.5, 4.6): mk.spun((0, y - .05, z), (0, y + .05, z), [(R - .02, 0), (R + .012, 0), (R + .012, .1), (R - .02, .1)], "steel_dark", 40)
    mk.lathe([(.36, 0), (.36, .22), (.42, .24), (.42, .32), (.1, .38), (0, .38)], 0, 0, "tank_grey", 20, z + R - .06)
    mk.box(-.55, .55, -2.4, 2.4, z + R + .10, z + R + .13, "steel"); [mk.rod((s * .55, y, z + R + .1), (s * .55, y, z + R + .85), .018, "steel", 6) for s in (-1, 1) for y in (-2.4, 0, 2.4)]; [mk.rod((s * .55, -2.4, z + R + q), (s * .55, 2.4, z + R + q), .018, "steel", 6) for s in (-1, 1) for q in (.48, .85)]
    if mk.lod == 0:
        for s in (-.22, .22): mk.tube([(s, h + .06, 1.25), (s, h + .03, 2.6), (s, h - .55, 3.75), (s, 2.4, z + R + .12)], .02, "steel", 6)
        for i in range(8): mk.rod((-.22, h + .055, 1.4 + i * .28), (.22, h + .055, 1.4 + i * .28), .013, "steel", 5) if i < 5 else None
    for s in (-1, 1): q = mk.sub(); q.picture(-.6, .6, 2.1, 2.7, 0, "hazmat"); mk.put(q, (s * (R + .012), 3.0, 0), -s * math.pi / 2)


@kit
def train_hopper(mk):
    """hopper for ballast and ore, 12.8 m"""
    wagon_frame(mk, 12.8, 1.05); h = 5.5; W = 1.42
    P = [(-W, -h, 3.35), (W, -h, 3.35), (W, h, 3.35), (-W, h, 3.35), (-W, -h, 2.15), (W, -h, 2.15), (W, h, 2.15), (-W, h, 2.15), (-.8, -h + 1.9, 1.12), (.8, -h + 1.9, 1.12), (.8, h - 1.9, 1.12), (-.8, h - 1.9, 1.12)]
    mk.add(P, [(0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7), (4, 5, 9, 8), (5, 6, 10, 9), (6, 7, 11, 10), (7, 4, 8, 11), (8, 9, 10, 11), (3, 2, 1, 0)], "hopper_brown", closed=True)
    n = (15, 7, 0)[mk.lod]; g = np.random.default_rng(3).normal(0, .05, (n + 1, 9)) if n else None                      # the load
    if n:
        G = [(-W + .06 + (2 * W - .12) * j / 8, -h + .06 + (2 * h - .12) * i / n, 3.24 + .28 * (1 - abs(j / 4 - 1) ** 2) * (1 - abs(2 * i / n - 1) ** 6) + g[i, j]) for i in range(n + 1) for j in range(9)]; mk.add(G, [(i * 9 + j, i * 9 + j + 1, i * 9 + j + 10, i * 9 + j + 9) for i in range(n) for j in range(8)], "gravel", smooth=True, closed=False)
        for s in (-1, 1): mk.box(s * (W - .02), s * (W + .06), -h, h, 3.26, 3.42, "hopper_brown", .01); mk.box(-W, W, s * h - .04, s * h + .04, 3.26, 3.42, "hopper_brown", .01); [mk.bar((s * W, y, 3.3), (s * W, y, 2.12), [(-.05, 0), (.05, 0), (.05, .09), (-.05, .09)], "hopper_brown", (s, 0, 0)) for y in np.linspace(-h + .1, h - .1, 9)]
    for s in (-1, 1):
        for e in (-1, 1): mk.rod((s * 1.2, e * (h + .3), 1.05), (s * 1.3, e * h, 2.4), .05, "hopper_brown", 6)


@kit
def train_covered(mk):
    """covered wagon with sliding walls, 15.5 m"""
    wagon_frame(mk, 15.5, 1.12); h = 7.5
    pr = [(-1.44, 1.14), (1.44, 1.14), (1.44, 3.25)] + [(1.44 * math.cos(a), 3.25 + .62 * math.sin(a)) for a in np.linspace(.25, math.pi - .25, mk.num(12, 6, 3))] + [(-1.44, 3.25)]
    mk.prism(pr, -h, h, "wagon_grey")
    if mk.lod == 2: return
    for s in (-1, 1):
        for y in np.linspace(-h + .1, h - .1, 13): mk.box(s * 1.43, s * 1.475, y - .035, y + .035, 1.2, 3.25, "wagon_grey", .006)
        mk.box(s * 1.42, s * 1.50, -h, h, 3.22, 3.32, "steel_dark"); mk.box(s * 1.42, s * 1.50, -h, h, 1.10, 1.22, "steel_dark"); mk.box(s * 1.47, s * 1.51, -.05, .05, 1.25, 3.2, "steel", .005)
        if mk.lod == 0: [mk.rod((s * 1.53, y, 1.5), (s * 1.53, y, 2.4), .02, "steel", 8) for y in (-.4, .4)]


for _n, _f in KITS.items(): _f.options = dict(stands=False, dirt=0, prune=False)
