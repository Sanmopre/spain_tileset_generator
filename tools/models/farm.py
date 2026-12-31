"""What stands in the country (tiler countryside): farm machines, bales, silos, troughs, gates, huts, wells, centre pivots and the
machines of quarries. Front +y."""
from __future__ import annotations

import math

import numpy as np

from core import TAU

KITS = {}


def kit(f):
    KITS[f.__name__] = f; return f


def hull(mk, rings, mat, seg=3, axis="y", smooth=True):
    """a body along y: rings = [(y, half width, z low, z high, corner radius)] (axis x: the same, turned a quarter)"""
    k = (seg, 1, 0)[mk.lod]; m = 4 * (k + 1); vs = []
    for y, hx, z0, z1, r in rings:
        cz, hz = (z0 + z1) / 2, (z1 - z0) / 2; r = min(r, hx, hz)
        for q, (sx, sz) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
            for i in range(k + 1):
                a = (q + (i / k if k else .5)) * math.pi / 2; c, s = (math.cos(a), math.sin(a)) if k else (sx, sz)
                p = (sx * (hx - r) + c * r, y, cz + sz * (hz - r) + s * r); vs.append(p if axis == "y" else (p[1], -p[0], p[2]))
    n = len(rings); fs = [(i * m + a, (i + 1) * m + a, (i + 1) * m + (a + 1) % m, i * m + (a + 1) % m) for i in range(n - 1) for a in range(m)] + [tuple(range(m)), tuple(reversed(range((n - 1) * m, n * m)))]
    mk.add(vs, fs, mat, smooth=smooth, closed=True)


def wheel(mk, x, y, r, w, rim="white", z=None, lugs=0, hub=.58, out=None):
    """a tyre on its rim, its axle along x; out: the side its dish shows (that of x)"""
    z = r if z is None else z; s = (1 if x >= 0 else -1) if out is None else out; a, b = (x - s * w / 2, y, z), (x + s * w / 2, y, z); n = 36 if r > .5 else 24
    mk.spun(a, b, [(r * hub, 0), (r * .86, 0), (r * .97, w * .10), (r, w * .24), (r, w * .76), (r * .97, w * .90), (r * .86, w), (r * hub, w)] if mk.lod < 2 else [(0, 0), (r, 0), (r, w), (r * hub, w)], "rubber", n, caps=False)
    mk.spun(a, b, [(0, w * .30), (r * hub * .9, w * .30), (r * hub, w * .1), (r * hub, w * .96), (r * (hub - .04), w * .96), (r * (hub - .08), w * .72), (r * .22, w * .60), (r * .20, w * .84), (0, w * .84)] if mk.lod < 2 else [(0, w * .7), (r * hub, w * .7), (r * hub, w * .98)], rim, n, caps=False)
    if mk.lod: return
    for i in range(8): t = i * TAU / 8; mk.bolt(x + s * w * .34, y + math.cos(t) * r * .13, z + math.sin(t) * r * .13, .014, .02, "steel", (s, 0, 0))
    for i in range(lugs):                                                 # chevrons of a farm tyre
        for side in (-1, 1):
            t0 = (i + (.5 if side > 0 else 0)) * TAU / lugs; t1 = t0 + .30 * TAU / lugs * 2; h = r + .012
            p = lambda t, u: (x + side * u * w, y + math.cos(t) * h, z + math.sin(t) * h)
            up = (0, math.cos(t0), math.sin(t0)); mk.flat(p(t0, .02), p(t1, .47), .055, .055, "rubber", up)


def arc_plate(mk, x0, x1, y, z, r, a0, a1, mat, t=.03, n=10):
    """a mudguard: a piece of a cylinder with its axis along x"""
    n = mk.num(n); P = [(y + math.cos(a0 + (a1 - a0) * i / n) * r, z + math.sin(a0 + (a1 - a0) * i / n) * r) for i in range(n + 1)]; Q = [(y + math.cos(a0 + (a1 - a0) * i / n) * (r + t), z + math.sin(a0 + (a1 - a0) * i / n) * (r + t)) for i in range(n + 1)]
    for i in range(n): mk.prism([P[i], P[i + 1], Q[i + 1], Q[i]], x0, x1, mat, "yz")


def cab(mk, x, y0, y1, z0, z1, frame, roof, lean=.12, seat=True):
    """a glazed cab: panes between its posts, a roof with lamps. x: half width"""
    t = .05; far = mk.lod == 2
    c0 = [(-x, y0), (x, y0), (x, y1), (-x, y1)]; c1 = [(-x * .92, y0 + lean * .3), (x * .92, y0 + lean * .3), (x * .92, y1 - lean), (-x * .92, y1 - lean)]
    if far: hull(mk, [(y0, x * .97, z0, z1, .05), (y1 - lean / 2, x * .97, z0, z1, .05)], "glass")
    else:
        for i in range(4):
            j = (i + 1) % 4; a, b = c0[i], c0[j]; c, d = c1[j], c1[i]
            mk.add([(*a, z0), (*b, z0), (*c, z1), (*d, z1)], [(0, 1, 2, 3)], "pane", closed=False)
            mk.flat((*a, z0), (*d, z1), t, t, frame, up=(0, 1, 0)); mk.flat((*a, z0), (*b, z0), t, t, frame); mk.flat((*d, z1), (*c, z1), t, t, frame)
            if i in (1, 3): mk.flat(((a[0] + b[0]) / 2, a[1] * .45 + b[1] * .55, z0), ((c[0] + d[0]) / 2, d[1] * .45 + c[1] * .55, z1), t, t * .8, frame, up=(0, 1, 0))
        if seat:
            mk.rbox(.24, .24, z0, z0 + .32, .06, "p_black", 0, y0 + .48); mk.rbox(.24, .06, z0 + .3, z0 + .92, .05, "p_black", 0, y0 + .22)
            ym = y1 - .42; mk.rod((0, ym + .2, z0), (0, ym - .02, z0 + .56), .03, "p_black", 6)
            if mk.lod == 0: mk.tube([(math.cos(i * TAU / 16) * .19, ym - .02 + math.sin(i * TAU / 16) * .18, z0 + .57 + math.sin(i * TAU / 16) * .08) for i in range(16)], .014, "p_black", 6, closed=True)
    ym, hy = (c1[0][1] + c1[2][1]) / 2, (c1[2][1] - c1[0][1]) / 2
    mk.loft([(z1, x * .97, hy + .06, .08, 0, ym), (z1 + .10, x * 1.0, hy + .10, .12, 0, ym), (z1 + .17, x * .9, hy + .0, .14, 0, ym)], roof)
    if mk.lod < 2:
        for sx in (-1, 1):
            for yy, nrm in ((c1[2][1] + .1, 1), (c1[0][1] - .1, -1)): mk.box(sx * x * .72 - .09, sx * x * .72 + .09, yy - .02, yy + .02, z1 + .0, z1 + .10, "bulb" if nrm > 0 else "lens_red", .01)
        mk.lathe([(.05, 0), (.05, .1), (.03, .13), (0, .14)], x * .6, y0 + .3, "lens_amber", 10, z1 + .16)


def tractor(mk, paint, rim):
    lod = mk.lod; RY, FY = -.95, 1.50
    hull(mk, [(-1.25, .24, .62, 1.12, .05), (.2, .24, .50, 1.05, .05), (2.15, .20, .58, .95, .05)], "anthracite")
    hull(mk, [(.32, .40, .98, 1.66, .13), (.9, .39, .96, 1.62, .14), (1.9, .35, .92, 1.50, .15), (2.32, .32, .92, 1.40, .15), (2.42, .26, .97, 1.30, .12)], paint)
    if lod < 2:
        for s in (-1, 1):
            for i in range(6): mk.flat((s * .385, 1.1 + i * .11, 1.05), (s * .372, 1.13 + i * .11, 1.34), .02, .05, "black", up=(1, 0, 0))
            mk.box(s * .10, s * .24, 2.38, 2.435, 1.14, 1.24, "bulb", .01)
        mk.box(-.21, .21, 2.36, 2.43, 1.0, 1.11, "black", .01)
        mk.rbox(.29, .16, .60, .92, .04, "anthracite", 0, 2.58)                     # weights in front
        mk.tube([(.43, 1.0, 1.35), (.47, 1.0, 1.6), (.47, 1.0, 2.35), (.47, .93, 2.5)], .045, "black", 10); mk.lathe([(.07, 1.55), (.07, 2.05)], .47, 1.0, "steel_dark", 12)
        mk.rbox(.14, .40, .50, .95, .06, "p_black", -.42, .25); mk.rbox(.14, .35, .55, .92, .06, "anthracite", .42, .25)          # tank, battery
        for i in range(3): mk.box(-.80, -.45, .38 - .0, .62, .42 + i * .26, .45 + i * .26, "black", .01)
        mk.rod((-.84, RY, .82), (.84, RY, .82), .11, "anthracite", 10); mk.rod((-.8, FY, .56), (.8, FY, .56), .09, "anthracite", 10)
        for s in (-1, 1):
            mk.flat((s * .18, -1.2, .62), (s * .42, -1.95, .52), .04, .09, "steel_dark"); mk.rod((s * .3, -1.35, 1.12), (s * .33, -1.65, .57), .02, "steel_dark", 6)
            mk.flat((s * .62, .62, 1.95), (s * 1.02, .85, 2.0), .02, .02, "black"); mk.box(s * .96, s * 1.14, .84, .87, 1.72, 2.08, "black", .01)
        mk.flat((0, -1.25, 1.05), (0, -1.85, .92), .05, .05, "steel_dark")
    cab(mk, .74, -1.05, .42, 1.22, 2.62, "black", paint)
    mk.box(-.74, .74, -1.05, .42, 1.06, 1.24, "anthracite", .02)
    for s in (-1, 1):
        arc_plate(mk, s * .58, s * 1.12, RY, .82, .90, .25, 2.75, paint)
        wheel(mk, s * .87, RY, .82, .50, rim, lugs=20); wheel(mk, s * .84, FY, .56, .36, rim, lugs=18)


@kit
def tractor_red(mk): tractor(mk, "red", "light_grey")


@kit
def tractor_blue(mk): tractor(mk, "blue", "white")


@kit
def tractor_green(mk): tractor(mk, "farm_green", "farm_cream")


@kit
def farm_trailer(mk):
    """a tipping trailer, two axles, 5 m"""
    y0, y1 = -2.5, 2.3
    for s in (-1, 1): mk.box(s * .45 - .05, s * .45 + .05, y0, y1 + .3, .78, .98, "red_oxide", .01)
    mk.box(-1.1, 1.1, y0, y1, 1.0, 1.08, "red_oxide", .01)
    for s in (-1, 1):
        mk.box(s * 1.14, s * 1.08, y0, y1, 1.05, 1.85, "red_oxide", .008)
        if mk.lod < 2:
            for i in range(8): y = y0 + .05 + i * (y1 - y0 - .1) / 7; mk.box(s * 1.13, s * 1.20, y - .04, y + .04, 1.0, 1.85, "red_oxide", .008)
            mk.box(s * 1.07, s * 1.21, y0, y1, 1.82, 1.90, "red_oxide", .01)
    for y in (y0, y1): mk.box(-1.12, 1.12, y - .03, y + .03, 1.05, 1.85, "red_oxide", .008)
    if mk.lod < 2:
        for x in (-.6, 0, .6): mk.box(x - .04, x + .04, y0 - .08, y0 - .02, 1.05, 1.85, "red_oxide", .008)
        for s in (-1, 1): mk.box(s * .75, s * .98, y0 - .06, y0 - .02, .82, .95, "lens_red", .01)
        mk.rod((0, 1.0, .75), (0, 1.9, 1.0), .06, "steel", 10)
    for s in (-1, 1): mk.flat((s * .45, y1 + .3, .88), (0, y1 + 1.55, .60), .10, .12, "red_oxide")
    mk.rod((0, y1 + 1.2, .05), (0, y1 + 1.2, .85), .035, "steel", 8); mk.lathe([(.12, 0), (.12, .03)], 0, y1 + 1.2, "steel", 10)
    for y in (-1.45, -.45):
        mk.rod((-.95, y, .45), (.95, y, .45), .06, "anthracite", 8); mk.box(-.5, .5, y - .1, y + .1, .5, .8, "anthracite", .01)
        for s in (-1, 1): wheel(mk, s * .92, y, .45, .30, "white", lugs=0)


@kit
def baler(mk):
    """a round baler behind its drawbar"""
    hull(mk, [(-1.6, .62, 1.0, 1.9, .3), (-1.35, .72, .55, 2.35, .5), (-.4, .72, .42, 2.62, .6), (.45, .72, .45, 2.45, .5), (.85, .7, .7, 1.75, .3)], "red", 4)
    for s in (-1, 1):
        mk.rbox(.13, .95, .62, 2.15, .10, "light_grey", s * .84, -.35); wheel(mk, s * 1.16, -.35, .52, .38, "white", lugs=16)
    mk.box(-1.05, 1.05, .75, 1.0, .35, .5, "anthracite", .01); mk.rod((-1.05, 1.05, .32), (1.05, 1.05, .32), .13, "steel_dark", 12)
    if mk.lod < 2:
        for i in range(22):
            x = -1.0 + i * 2 / 21; mk.rod((x, 1.05, .32), (x, 1.24, .10), .006, "steel", 4)
        mk.rod((0, .9, .85), (0, 2.6, .78), .045, "yellow", 8)
    for s in (-1, 1): mk.flat((s * .5, .85, .72), (0, 2.75, .55), .09, .12, "anthracite")
    mk.rod((0, 2.3, .03), (0, 2.3, .75), .035, "steel", 8)


@kit
def disc_harrow(mk):
    for y, a in ((-.55, .18), (.45, -.18)):
        for s in (-1, 1):
            p = lambda t: (s * t, y + s * 0 + a * t * 1.0, .30)
            mk.rod(p(.1), p(1.45), .025, "steel", 6)
            for i in range(7): c = p(.15 + i * .21); mk.spun((c[0] - .03, c[1], .30), (c[0] + .03, c[1], .30), [(0, .0), (.30, .03), (0, .045)], "steel_dark", 18)
            mk.flat((s * .1, y + .1 * a, .78), (s * 1.45, y + a * 1.45, .78), .10, .10, "farm_green"); mk.rod(p(.75), (s * .75, y + a * .75, .78), .03, "farm_green", 6)
    for s in (-1, 1): mk.flat((s * .5, -.75, .84), (s * .5, 1.0, .84), .10, .10, "farm_green"); mk.flat((s * .45, .95, .84), (s * .40, 1.35, .60), .06, .10, "farm_green")
    mk.flat((0, .9, .84), (0, 1.25, 1.35), .07, .07, "farm_green")


# ------------------------------------------------------------------ straw
def round_bale(mk, r, w, z, mat="straw", x=0.0, y=0.0):
    a, b = (x - w / 2, y, z), (x + w / 2, y, z)
    mk.spun(a, b, [(0, .02), (r * .4, .0), (r * .9, .01), (r * .985, .05), (r, .12), (r, w - .12), (r * .985, w - .05), (r * .9, w - .01), (r * .4, w), (0, w - .02)] if mk.lod < 2 else [(0, 0), (r, 0), (r, w), (0, w)], mat, 32)


@kit
def bale_round(mk): round_bale(mk, .75, 1.22, .72)


@kit
def bale_wrapped(mk): round_bale(mk, .72, 1.24, .69, "wrap")


@kit
def bales_round_stack(mk):
    """eleven round bales, their axes along x, three rows high"""
    for q in range(2):
        for i, n in enumerate((4, 3, 2)):
            for k in range(n): round_bale(mk, .74, 1.2, .72 + i * 1.26, x=(q - .5) * 1.24, y=(k - (n - 1) / 2) * 1.47)


def square_bale(mk, x, y, z, along_x, rng, L=2.35, W=1.18, H=.88):
    hx, hy = (L / 2, W / 2) if along_x else (W / 2, L / 2); hx -= .02; hy -= .02; j = rng.uniform(-.03, .03, 2)
    mk.loft([(z + .01, hx - .02, hy - .02, .06, x + j[0], y + j[1]), (z + .07, hx, hy, .08, x + j[0], y + j[1]), (z + H - .06, hx, hy, .08, x + j[0], y + j[1]), (z + H, hx - .04, hy - .04, .06, x + j[0], y + j[1])], "straw", 2)
    if mk.lod: return
    for i in range(6):                                                    # strings
        t = -.5 + (i + .5) / 6
        if along_x: mk.box(x + j[0] - hx - .004, x + j[0] + hx + .004, y + j[1] + t * 2 * hy - .006, y + j[1] + t * 2 * hy + .006, z + .05, z + H + .004, "p_blue", 0)
        else: mk.box(x + j[0] + t * 2 * hx - .006, x + j[0] + t * 2 * hx + .006, y + j[1] - hy - .004, y + j[1] + hy + .004, z + .05, z + H + .004, "p_blue", 0)


@kit
def bales_square_stack(mk):
    """36 large square bales: 7.1 x 4.7 m, five high at one end"""
    rng = np.random.default_rng(3)
    for k in range(5):
        for i in range(6 if k < 4 else 3):
            for j in range(2):
                if k == 3 and i > 4: continue
                square_bale(mk, (i - 2.5) * 1.19, (j - .5) * 2.37, k * .88, False, rng)


@kit
def bale_square(mk): square_bale(mk, 0, 0, 0, False, np.random.default_rng(1))


# ------------------------------------------------------------------ yards and pastures
@kit
def feed_silo(mk):
    """a steel hopper on four legs, 7.5 m"""
    n = 28; mk.lathe([(.22, 1.5), (1.28, 3.2), (1.28, 6.5), (.45, 7.15), (.45, 7.3), (0, 7.36)], 0, 0, "white", n)
    if mk.lod < 2:
        for z in (3.2, 4.3, 5.4, 6.5): mk.lathe([(1.28, z - .03), (1.31, z - .02), (1.31, z + .02), (1.28, z + .03)], 0, 0, "light_grey", n)
        for i in range(12): mk.box(-.22, .22, 1.36, 1.38, 1.0 + i * .5, 1.03 + i * .5, "steel", 0)
        for s in (-.22, .22): mk.rod((s, 1.37, .4), (s, 1.37, 6.6), .02, "steel", 6)
        mk.tube([(0, 0, 1.35), (.6, 0, 1.15), (2.6, 0, 2.2)], .08, "p_grey", 8); mk.lathe([(.24, 1.15), (.24, 1.52)], 0, 0, "anthracite", 12)
    for i in range(4):
        a = (i + .5) * TAU / 4; c, s = math.cos(a), math.sin(a); mk.rod((c * 1.25, s * 1.25, 0), (c * 1.25, s * 1.25, 3.6), .06, "steel", 8); mk.rbox(.18, .18, 0, .06, .01, "concrete", c * 1.25, s * 1.25)
        if mk.lod < 2: b = a + TAU / 4; mk.rod((c * 1.25, s * 1.25, .4), (math.cos(b) * 1.25, math.sin(b) * 1.25, 2.4), .025, "steel", 6)


@kit
def grain_silo(mk):
    """a galvanised bin of corrugated sheet, 7 m across and 9.5 m to the ridge"""
    n = 48; R = 3.5; mk.lathe([(R + .15, 0), (R + .15, .3), (R, .3)], 0, 0, "concrete", n)
    Z = [.3 + i * 6.6 / (24 if mk.lod == 0 else 1) for i in range((24 if mk.lod == 0 else 1) + 1)]
    mk.lathe([(R + (.02 if i % 2 else 0), z) for i, z in enumerate(Z)], 0, 0, "steel", n)
    mk.lathe([(R + .12, 6.86), (R + .10, 6.94), (.5, 9.0), (.5, 9.25), (0, 9.4)], 0, 0, "steel", n)
    if mk.lod < 2:
        for i in range(16):
            a = i * TAU / 16; c, s = math.cos(a), math.sin(a); mk.rod((c * (R + .05), s * (R + .05), .3), (c * (R + .05), s * (R + .05), 6.85), .035, "steel", 4); mk.rod((c * (R + .05), s * (R + .05), 7.0), (c * .5, s * .5, 9.03), .025, "steel", 4)
        mk.rbox(.45, .05, .5, 2.2, .05, "light_grey", 0, R + .05)
        for s in (-.22, .22): mk.rod((1.4 + s, 3.38, .4), (1.4 + s, 3.38, 7.1), .02, "steel", 6)
        for i in range(22): mk.box(1.18, 1.62, 3.37, 3.39, .5 + i * .3, .53 + i * .3, "steel", 0)


@kit
def fuel_tank(mk):
    for y in (-.75, .75): mk.box(-.5, .5, y - .1, y + .1, 0, .75, "concrete", .01); mk.box(-.55, .55, y - .04, y + .04, .7, 1.0, "anthracite", .01)
    mk.spun((0, -1.3, 1.35), (0, 1.3, 1.35), [(0, 0), (.5, .04), (.62, .14), (.62, 2.46), (.5, 2.56), (0, 2.6)], "farm_green", 24)
    if mk.lod < 2: mk.rbox(.16, .12, 1.0, 1.45, .03, "red", 0, 1.42); mk.tube([(.1, 1.5, 1.2), (.3, 1.55, .6), (.45, 1.45, .9), (.35, 1.4, 1.3)], .018, "rubber", 6); mk.lathe([(.12, 1.96), (.12, 2.05)], 0, 0, "steel", 12)


@kit
def water_trough(mk):
    """3 m of concrete, filled"""
    mk.box(-1.5, 1.5, -.42, .42, 0, .12, "concrete", .02)
    for s in (-1, 1): mk.box(-1.5, 1.5, s * .42, s * .32, 0, .55, "concrete", .02); mk.box(s * 1.5, s * 1.4, -.42, .42, 0, .55, "concrete", .02)
    mk.box(-1.4, 1.4, -.32, .32, .44, .455, "water")
    if mk.lod < 2: mk.box(1.05, 1.42, -.34, .34, .5, .58, "steel", .01); mk.tube([(1.5, .1, .0), (1.56, .1, .0), (1.56, .1, .62), (1.3, .1, .62)], .02, "p_black", 6)


@kit
def hay_feeder(mk):
    """a ring of steel tube with a bale in it"""
    n = 24 if mk.lod < 2 else 10; R = 1.1; ring = lambda z: [(math.cos(i * TAU / n) * R, math.sin(i * TAU / n) * R, z) for i in range(n)]
    for z in (.08, .55, 1.15): mk.tube(ring(z), .025, "steel", 6, closed=True)
    for i in range(n): c, s = math.cos(i * TAU / n) * R, math.sin(i * TAU / n) * R; mk.rod((c, s, .08), (c, s, .55 if i % 2 else 1.15), .018, "steel", 5)
    mk.lathe([(.70, 0), (.74, .1), (.72, .6), (.6, .8), (.25, .9), (0, .88)], 0, 0, "straw", 24)


@kit
def farm_gate(mk):
    """4 m of steel tube between two posts; it opens along x"""
    for s in (-1, 1): mk.rod((s * 2.1, 0, 0), (s * 2.1, 0, 1.55), .07, "steel", 10); mk.lathe([(.07, 1.55), (0, 1.58)], s * 2.1, 0, "steel", 10)
    zs = (.25, .5, .75, 1.0, 1.25) if mk.lod < 2 else (.25, .75, 1.25)
    for z in zs: mk.rod((-1.98, 0, z), (1.98, 0, z), .021, "steel", 7)
    for x in (-1.98, 0, 1.98): mk.rod((x, 0, .25), (x, 0, 1.25), .021, "steel", 7)
    if mk.lod < 2: mk.rod((-1.98, 0, .25), (0, 0, 1.25), .015, "steel", 6); mk.box(1.95, 2.08, -.03, .03, .85, .92, "steel_dark", .005)


@kit
def beehives(mk):
    """a row of eight hives on their stands"""
    for i in range(8):
        x = (i - 3.5) * .85; p = ("white", "p_blue", "p_yellow", "white", "p_green", "white", "p_yellow", "p_blue")[i]
        mk.box(x - .27, x + .27, -.22, .22, 0, .16, "timber", .005); mk.box(x - .25, x + .25, -.21, .21, .16, .62, p, .008); mk.box(x - .28, x + .28, -.24, .24, .60, .69, "steel", .008)
        if mk.lod == 0: mk.box(x - .1, x + .1, .205, .213, .19, .21, "hole"); mk.box(x - .2, x + .2, .2, .30, .155, .175, "timber", .003)


def rubble(mk, x0, x1, y0, y1, z0, z1, rng, step=.5, mat="drystone"):
    """a wall with an uneven face"""
    if mk.lod: mk.box(x0, x1, y0, y1, z0, z1, mat); return
    from mathutils import noise as N, Vector
    nx, ny, nz = (max(1, int(round(d / step))) for d in (x1 - x0, y1 - y0, z1 - z0)); ix = {}; vs = []; fs = []
    def v(i, j, k):
        if (i, j, k) not in ix:
            p = Vector((x0 + (x1 - x0) * i / nx, y0 + (y1 - y0) * j / ny, z0 + (z1 - z0) * k / nz)); q = N.noise_vector(p * 2.1 + Vector((7, 3, 1))) * .035
            ix[i, j, k] = len(vs); vs.append((p.x + q.x, p.y + q.y, p.z + (q.z if 0 < k else 0)))
        return ix[i, j, k]
    for a, b, c, ax, f in ((nx, ny, nz, 2, lambda i, j, k: (i, j, k)), (ny, nz, nx, 0, lambda i, j, k: (k, i, j)), (nx, nz, ny, 1, lambda i, j, k: (i, k, j))):
        for i in range(a):
            for j in range(b):
                for end in (0, c):
                    q = (v(*f(i, j, end)), v(*f(i + 1, j, end)), v(*f(i + 1, j + 1, end)), v(*f(i, j + 1, end))); P = [np.array(vs[t]) for t in q]
                    q = q if np.cross(P[2] - P[0], P[3] - P[1])[ax] * (1 if end else -1) > 0 else q[::-1]; fs += [q[:3], (q[0], q[2], q[3])]
    mk.add(vs, fs, mat, closed=True)


@kit
def stone_hut(mk):
    """a field hut of dry stone with a tiled roof of one slope, 4.6 x 3.6 m"""
    rng = np.random.default_rng(2); X, Y, t, h0, h1 = 2.3, 1.8, .5, 2.05, 2.75
    rubble(mk, -X, X, -Y, -Y + t, -.4, h1, rng)
    for s in (-1, 1):
        x0, x1 = sorted((s * X, s * (X - t))); rubble(mk, x0, x1, -Y + t, Y - t, -.4, h0, rng); mk.prism([(-Y + .02, h0 - .02), (Y - .02, h0 - .02), (-Y + .02, h1)], x0 + .01, x1 - .01, "drystone", "yz")
    rubble(mk, -X, -.45, Y - t, Y, -.4, h0, rng); rubble(mk, .45, X, Y - t, Y, -.4, h0, rng)
    mk.box(-.75, .75, Y - t - .02, Y + .03, 1.78, h0, "timber", .01); mk.box(-.45, .45, Y - t + .05, Y - t + .1, -.02, 1.8, "planks", .006)
    s = (h1 - h0) / (2 * Y); hang = .28; a, b = (-Y - hang, h1 + hang * s + .02), (Y + hang, h0 - hang * s + .02)
    mk.prism([a, b, (b[0], b[1] + .10), (a[0], a[1] + .10)], -X - .2, X + .2, "tiles", "yz")
    if mk.lod == 0:
        n = 22
        for i in range(n):                                                # rows of curved tiles
            x = -X - .1 + (2 * X + .2) * i / (n - 1); mk.rod((x, a[0], a[1] + .10), (x, b[0], b[1] + .10), .075, "tiles", 8, r2=.085)


@kit
def stone_chozo(mk):
    """a round shepherd's hut of dry stone, 3.4 m across"""
    n = 28; mk.lathe([(1.70, -.3), (1.68, 0), (1.62, 1.5), (1.45, 1.75), (1.05, 2.35), (.55, 2.75), (.0, 2.92)], 0, 0, "drystone", n)
    mk.box(-.42, .42, 1.45, 1.78, -.1, 1.45, "drystone", .02); mk.box(-.34, .34, 1.70, 1.80, 0, 1.28, "hole"); mk.box(-.6, .6, 1.5, 1.84, 1.28, 1.48, "granite", .03)
    if mk.lod == 0:
        rng = np.random.default_rng(5)
        for i in range(60):
            a = rng.uniform(0, TAU); z = rng.uniform(.1, 1.5); r = 1.68 - .04 * z
            if abs(a - TAU / 4) < .5: continue
            mk.lathe([(0, -.07), (.11, -.03), (.12, .03), (0, .07)], math.cos(a) * r, math.sin(a) * r, "drystone", 6, z)


@kit
def stone_well(mk):
    """a round well with an iron arch, its pulley and a bucket"""
    n = 28; mk.lathe([(.95, -.3), (.95, .72), (.62, .72), (.62, .1)], 0, 0, "drystone", n); mk.lathe([(1.0, .72), (1.02, .76), (1.02, .84), (.98, .88), (.62, .88), (.60, .84), (.60, .72)], 0, 0, "granite", n)
    mk.lathe([(.62, .12), (0, .12)], 0, 0, "water", n)
    m = 12 if mk.lod < 2 else 5; mk.tube([(-.8, 0, .85)] + [(-math.cos(i * math.pi / m) * .8, 0, 1.6 + math.sin(i * math.pi / m) * .8) for i in range(m + 1)] + [(.8, 0, .85)], .028, "iron", 8)
    if mk.lod < 2:
        mk.spun((0, -.03, 2.2), (0, .03, 2.2), [(.02, 0), (.13, 0), (.10, .03), (.13, .06), (.02, .06)], "iron", 16); mk.rod((0, 0, 2.2), (0, 0, 2.4), .012, "iron", 5)
        mk.rod((.115, 0, 2.2), (.115, 0, 1.25), .009, "cable", 5); mk.lathe([(.10, .95), (.13, 1.2), (.12, 1.2), (.09, .97)], .115, 0, "steel", 14)
    mk.box(1.15, 2.05, -.35, .35, 0, .5, "granite", .03); mk.box(1.22, 1.98, -.28, .28, .43, .505, "water")


@kit
def noria_pump(mk):
    """a pump house of an irrigated field: hut, manifold, filter"""
    mk.box(-1.4, 1.4, -1.4, 1.2, 0, 2.5, "render", .02); mk.box(-1.6, 1.6, -1.6, 1.4, 2.5, 2.64, "concrete", .02); mk.box(-.45, .45, 1.18, 1.24, .02, 2.05, "farm_green", .01)
    if mk.lod < 2: mk.box(-1.1, -.7, 1.2, 1.26, 1.3, 1.9, "light_grey", .01)
    mk.tube([(1.4, -.4, .5), (2.4, -.4, .5), (2.4, -.4, 1.1), (2.8, -.4, 1.1), (2.8, -.4, -.1)], .11, "p_blue" if mk.lod else "blue", 12)
    if mk.lod < 2: mk.spun((2.1, -1.0, .75), (2.1, .2, .75), [(0, 0), (.25, .03), (.28, .1), (.28, 1.1), (.25, 1.17), (0, 1.2)], "blue", 18)


# ------------------------------------------------------------------ centre pivots. A span is SPAN metres; the pipe is PIPE above the ground
SPAN, PIPE = 48.0, 3.9


@kit
def pivot_centre(mk):
    """the pyramid the boom turns about"""
    mk.box(-1.9, 1.9, -1.9, 1.9, -.2, .18, "concrete", .02)
    for sx in (-1, 1):
        for sy in (-1, 1): mk.angle((sx * 1.6, sy * 1.6, .18), (sx * .25, sy * .25, PIPE - .1), .10, .012, "steel", up=(0, 0, 1))
    for z in (1.4, 2.6):
        r = 1.6 - 1.35 * (z - .18) / (PIPE - .28); c = [(-r, -r), (r, -r), (r, r), (-r, r)]
        for i in range(4): mk.rod((*c[i], z), (*c[(i + 1) % 4], z), .03, "steel", 5)
    mk.rod((0, 0, -.1), (0, 0, PIPE + .25), .11, "steel", 14); mk.spun((0, 0, PIPE - .25), (0, 0, PIPE + .3), [(.11, 0), (.2, .05), (.2, .5), (.11, .55)], "steel_dark", 14)
    if mk.lod < 2: mk.rbox(.32, .16, 1.0, 1.95, .02, "light_grey", 0, 1.35, .01); mk.rod((0, 1.28, 1.95), (0, .3, 3.4), .025, "p_black", 6)


@kit
def pivot_span(mk):
    """one span along +y: the pipe on its truss, the hoses with their sprinklers, the tower with its two wheels at the end.
    The origin is under the pipe's inner end, on the ground"""
    lod = mk.lod; L = SPAN; n = 8; P = lambda t: PIPE + .55 * math.sin(math.pi * t); D = lambda t: PIPE - 1.15 * math.sin(math.pi * min(1, max(0, t))) ** .7
    ks = 16 if lod < 2 else 4; mk.tube([(0, L * i / ks, P(i / ks)) for i in range(ks + 1)], .084, "steel", 12)
    X = lambda t: .55 * math.sin(math.pi * t) ** .5
    for i in range(n):
        a, b = i / n, (i + 1) / n
        for s in (-1, 1): mk.rod((s * X(a) if i else 0, L * a, D(a) if i else PIPE), (s * X(b) if i < n - 1 else 0, L * b, D(b) if i < n - 1 else PIPE), .014, "steel_dark" if lod else "steel", 5)
        if i and lod < 2:
            for s in (-1, 1): mk.angle((s * .05, L * a, P(a) - .06), (s * X(a), L * a, D(a)), .05, .006, "steel", up=(0, 1, 0))
            mk.angle((-X(a), L * a, D(a)), (X(a), L * a, D(a)), .05, .006, "steel")
    if lod < 2:
        for i in range(18):                                               # drops: a gooseneck, a hose, a sprinkler
            t = (i + .5) / 18; y = L * t; s = 1 if i % 2 else -1; z = P(t)
            mk.tube([(0, y, z + .08), (s * .10, y, z + .22), (s * .24, y, z + .12), (s * .26, y, z - .3), (s * .26, y, 1.7)] if lod == 0 else [(s * .26, y, z), (s * .26, y, 1.7)], .013, "p_black", 5)
            if lod == 0: mk.lathe([(.02, 1.58), (.05, 1.6), (.05, 1.62), (.015, 1.72)], s * .26, y, "p_blue", 8)
    W, y = 1.95, L                                                        # the tower: its wheels run across the boom
    for s in (-1, 1):
        mk.angle((s * W, y, .75), (s * .12, y - .05, PIPE - .05), .09, .010, "steel", up=(0, 1, 0))
        if lod < 2: mk.angle((s * W * .9, y - .35, .75), (s * .12, y - 1.4, PIPE - .05), .06, .008, "steel", up=(0, 1, 0)); mk.rod((s * W * .55, y, 2.15), (0, y, .85), .02, "steel", 5)
    mk.box(-W - .1, W + .1, y - .1, y + .1, .72, .90, "steel", .01)
    for s in (-1, 1):
        w = mk.sub(); wheel(w, .22, 0, .64, .30, "steel", lugs=14); mk.put(w, (s * W, y, 0), math.pi / 2)
    if lod < 2: mk.rbox(.16, .14, .90, 1.2, .02, "light_grey", 0, y); mk.rbox(.13, .10, PIPE - .75, PIPE - .3, .02, "p_grey", .3, y)


@kit
def pivot_end(mk):
    """the overhang after the last tower, with its end gun"""
    L = 13.0; mk.tube([(0, L * i / 6, PIPE + .25 * math.sin(i / 6 * math.pi)) for i in range(7)], .07, "steel", 10)
    for s in (-1, 1): mk.rod((0, 0, PIPE + 1.5), (s * .1, L * .75, PIPE + .2), .01, "steel", 4)
    mk.rod((0, 0, PIPE), (0, 0, PIPE + 1.5), .04, "steel", 6)
    if mk.lod < 2:
        for i in range(5): y = L * (i + .5) / 5; mk.rod((.2, y, PIPE), (.2, y, 1.7), .013, "p_black", 5)
        mk.tube([(0, L, PIPE), (0, L, PIPE + .35), (0, L + .7, PIPE + .75)], .035, "alu", 8)


# ------------------------------------------------------------------ quarries
def track(mk, x, y0, y1, w, h):
    """a crawler track along y"""
    n = 8 if mk.lod < 2 else 2; r = h / 2; P = [(y1 - r + math.sin(i * math.pi / n) * r, r + math.cos(i * math.pi / n) * r) for i in range(n + 1)] + [(y0 + r - math.sin(i * math.pi / n) * r, r - math.cos(i * math.pi / n) * r) for i in range(n + 1)]
    mk.prism(P, x - w / 2, x + w / 2, "steel_dark", "yz")
    if mk.lod: return
    L = (y1 - y0 - 2 * r); m = int(L / .2)
    for i in range(m + 1): y = y0 + r + L * i / m; mk.box(x - w / 2 - .01, x + w / 2 + .01, y - .03, y + .03, h - .005, h + .035, "steel_dark", 0)
    s = 1 if x > 0 else -1
    for i in range(6): y = y0 + r + L * i / 5; mk.spun((x + s * w * .5, y, r * .8 if 0 < i < 5 else r), (x + s * (w * .5 + .03), y, r * .8 if 0 < i < 5 else r), [(0, 0), (r * .55, 0), (r * .5, .03), (0, .03)], "anthracite", 14)


@kit
def excavator(mk):
    """a 30 t excavator, its bucket on the ground"""
    for s in (-1, 1): track(mk, s * 1.25, -2.1, 2.1, .6, .95)
    mk.box(-1.0, 1.0, -.9, .9, .5, .95, "anthracite", .03); mk.lathe([(.75, .95), (.75, 1.12)], 0, 0, "steel_dark", 20)
    mk.box(-1.4, 1.4, -2.2, 1.5, 1.1, 1.35, "anthracite", .03); hull(mk, [(-3.0, 1.35, 1.2, 2.2, .2), (-2.6, 1.42, 1.15, 2.4, .2), (-1.0, 1.42, 1.3, 2.4, .1), (-.2, 1.42, 1.3, 2.1, .1)], "yellow")
    b = mk.sub(); cab(b, .46, -.35, 1.45, 1.35, 2.85, "black", "yellow"); mk.put(b, (-.93, .1, 0)); mk.box(.45, 1.4, -.2, 1.3, 1.3, 1.85, "yellow", .03)
    J = [(0, .35, 1.6), (0, 2.6, 4.7), (0, 4.6, 4.95), (0, 7.4, 2.2)]
    for a, c, h0, h1 in ((J[0], J[1], .75, .85), (J[1], J[2], .85, .55), ):
        mk.bar(a, c, [(-.26, -h0 / 2), (.26, -h0 / 2), (.26, h0 / 2), (-.26, h0 / 2)], "yellow", prof2=[(-.24, -h1 / 2), (.24, -h1 / 2), (.24, h1 / 2), (-.24, h1 / 2)])
    mk.bar((0, 4.1, 5.35), J[3], [(-.21, -.35), (.21, -.35), (.21, .35), (-.21, .35)], "yellow", prof2=[(-.17, -.16), (.17, -.16), (.17, .16), (-.17, .16)])
    if mk.lod < 2:
        for s in (-1, 1): mk.rod((s * .42, .75, 1.55), (s * .42, 1.6, 2.75), .09, "anthracite", 10); mk.rod((s * .42, 1.6, 2.75), (s * .42, 2.3, 3.9), .05, "inox", 8)
        mk.rod((0, 2.5, 5.3), (0, 3.5, 5.75), .09, "anthracite", 10); mk.rod((0, 3.5, 5.75), (0, 4.0, 5.85), .05, "inox", 8); mk.rod((0, 4.9, 5.2), (0, 6.2, 4.0), .07, "anthracite", 10); mk.rod((0, 6.2, 4.0), (0, 7.1, 2.9), .045, "inox", 8)
    mk.prism([(7.55, 2.3), (7.75, 1.7), (7.45, .75), (6.9, .15), (6.2, .05), (6.35, .45), (6.6, 1.2), (7.05, 1.9)], -.75, .75, "steel_dark", "yz")
    if mk.lod == 0:
        for i in range(5): x = -.65 + i * .325; mk.box(x - .06, x + .06, 5.95, 6.25, .02, .12, "steel", .01)


@kit
def wheel_loader(mk):
    """a wheel loader, its bucket down"""
    for y in (-1.65, 1.65):
        for s in (-1, 1): wheel(mk, s * 1.05, y, .82, .62, "yellow", lugs=16)
        mk.rod((-1, y, .82), (1, y, .82), .16, "anthracite", 10)
    hull(mk, [(-3.4, .95, 1.0, 1.9, .2), (-3.1, 1.05, .95, 2.15, .2), (-.9, 1.05, .95, 2.3, .15)], "yellow"); mk.box(-.6, .6, -1.0, 2.2, .75, 1.3, "anthracite", .03); mk.box(-.75, .75, .4, 2.2, 1.0, 1.7, "yellow", .03)
    b = mk.sub(); cab(b, .72, -.8, .75, 1.95, 3.25, "black", "yellow"); mk.put(b, (0, -.35, 0)); mk.box(-.78, .78, -1.2, .45, 1.3, 1.97, "yellow", .03)
    for s in (-1, 1):
        arc_plate(mk, s * .75, s * 1.38, -1.65, .82, .93, .3, 2.6, "yellow", .04); mk.flat((s * .55, 1.1, 1.75), (s * .55, 3.4, .75), .12, .32, "yellow", up=(0, 0, 1))
        if mk.lod < 2: mk.rod((s * .35, .8, 1.2), (s * .35, 2.6, 1.0), .07, "inox", 8)
    mk.prism([(3.1, 1.35), (3.25, 1.3), (3.35, .3), (3.7, .16), (4.55, .06), (4.55, .02), (3.6, .04), (3.2, .22)], -1.45, 1.45, "steel_dark", "yz")
    for s in (-1, 1): mk.prism([(3.15, 1.32), (3.25, .2), (4.4, .05), (3.9, .7), (3.4, 1.3)], s * 1.45, s * 1.42, "steel_dark", "yz")


@kit
def dump_truck(mk):
    """a rigid quarry truck, 8 m"""
    for s in (-1, 1): wheel(mk, s * 1.45, 2.3, .95, .6, "yellow", lugs=16); wheel(mk, s * 1.15, -1.6, .95, .55, "yellow", lugs=16); wheel(mk, s * 1.75, -1.6, .95, .55, "yellow", lugs=16)
    for s in (-1, 1): mk.box(s * .55 - .12, s * .55 + .12, -2.6, 3.2, .85, 1.25, "anthracite", .02)
    mk.rod((-1.5, -1.6, .95), (1.5, -1.6, .95), .28, "anthracite", 12); mk.rod((-1.4, 2.3, .95), (1.4, 2.3, .95), .16, "anthracite", 10)
    hull(mk, [(1.3, 1.0, 1.2, 2.2, .1), (3.6, 1.0, 1.2, 2.15, .15), (3.85, .95, 1.25, 2.0, .15)], "yellow"); mk.box(-1.8, 1.8, 1.3, 3.75, 2.15, 2.25, "yellow", .02)
    b = mk.sub(); cab(b, .62, -.75, .75, 2.25, 3.55, "black", "yellow"); mk.put(b, (-1.05, 2.4, 0))
    if mk.lod < 2:
        for i in range(5): mk.box(-.75, .75, 3.84, 3.88, 1.4 + i * .12, 1.45 + i * .12, "black", 0)
        for s in (-1, 1): mk.box(s * 1.1, s * 1.4, 3.7, 3.78, 1.95, 2.12, "bulb", .01); mk.rod((s * .9, 3.8, .5), (s * 1.5, 3.8, 2.2), .03, "yellow", 6)
    P = [(1.0, 1.55), (-3.3, 2.05), (-3.7, 2.55), (1.25, 3.55), (1.25, 1.9)]
    for s in (-1, 1): mk.prism([(1.0, 1.55), (-3.4, 2.15), (-3.6, 2.9), (1.15, 3.45)], s * 1.85, s * 1.75, "yellow", "yz")
    mk.prism([(1.05, 1.45), (-3.5, 2.05), (-3.5, 2.2), (1.05, 1.62)], -1.85, 1.85, "steel_dark", "yz"); mk.prism([(1.0, 1.5), (1.15, 3.5), (3.7, 3.72), (3.7, 3.82), (1.05, 3.62), (.88, 1.5)], -1.85, 1.85, "yellow", "yz")
    if mk.lod < 2:
        for s in (-1, 1):
            for i in range(5): y = -2.9 + i * .9; mk.box(s * 1.84, s * 1.94, y - .06, y + .06, 2.05 - .13 * (y + 3) / 1.0 * .9 + .1, 3.0 + .11 * (y + 3), "yellow", .01)


def belt(mk, a, b, w=.8, legs=True, hood=False):
    """a conveyor from a up to b (points at the middle of the belt)"""
    mk.flat((a[0], a[1], a[2]), (b[0], b[1], b[2]), w, .05, "rubber")
    d = np.array(b, float) - np.array(a, float); L = np.linalg.norm(d); d /= L; s = np.array([d[1], -d[0], 0]); s /= max(np.linalg.norm(s), 1e-9)
    for q in (-1, 1):
        o = s * q * (w / 2 + .08); p = lambda t, z: tuple(np.array(a) + d * t + o + [0, 0, z])
        for z in (-.1, -.75): mk.flat(p(0, z), p(L, z), .07, .10, "farm_green")
        n = max(2, int(L / 1.5))
        if mk.lod < 2:
            for i in range(n): mk.flat(p(L * i / n, -.1 if i % 2 else -.75), p(L * (i + 1) / n, -.75 if i % 2 else -.1), .05, .05, "farm_green")
    if legs:
        for t in (.35, .75):
            c = np.array(a) + d * L * t
            for q in (-1, 1): mk.flat(tuple(c + s * q * .5 + [0, 0, -.7]), (c[0] + s[0] * q * .9, c[1] + s[1] * q * .9, 0), .12, .12, "farm_green", up=(1, 0, 0))


@kit
def conveyor(mk):
    """a stacking belt, 18 m, that drops at 7 m: the heap belongs under y = 9"""
    belt(mk, (0, -9, 1.2), (0, 8.6, 7.2)); mk.prism([(-.9, 1.2), (.9, 1.2), (1.3, 2.3), (-1.3, 2.3)], -9.9, -8.3, "farm_green", "xz")
    for s in (-1, 1): wheel(mk, s * .95, -1.5, .5, .3, "white", lugs=0)
    mk.rod((-1, -1.5, .5), (1, -1.5, .5), .08, "anthracite", 8)
    mk.spun((-.45, 8.6, 7.2), (.45, 8.6, 7.2), [(0, 0), (.2, 0), (.2, .9), (0, .9)], "steel_dark", 14)


@kit
def crusher(mk):
    """a crushing and screening plant: feeding hopper on a ramp wall, jaw crusher, screen tower with three belts"""
    mk.box(-2.2, 2.2, -8.5, -6.2, 0, 4.2, "concrete", .04); mk.prism([(-1.2, 4.2), (1.2, 4.2), (2.4, 6.1), (-2.4, 6.1)], -8.3, -5.6, "sheet", "xz")
    for x in (-1.8, 1.8):
        for y in (-5.4, -2.6): mk.ibeam((x, y, 0), (x, y, 3.0), .22, .22, "farm_green", up=(0, 1, 0))
    mk.box(-2.0, 2.0, -5.7, -2.3, 3.0, 3.2, "farm_green", .02); hull(mk, [(-5.2, 1.1, 3.2, 5.0, .15), (-4.0, 1.2, 3.2, 5.6, .15), (-2.7, 1.0, 3.2, 4.6, .15)], "yellow")
    for s in (-1, 1): mk.spun((s * 1.2, -3.9, 4.5), (s * 1.5, -3.9, 4.5), [(0, 0), (.75, 0), (.75, .3), (0, .3)], "anthracite", 24)
    belt(mk, (0, -3.0, 1.2), (0, 6.0, 7.4), .9)
    for x in (-2.0, 2.0):
        for y in (4.6, 8.4): mk.ibeam((x, y, 0), (x, y, 7.4), .24, .24, "farm_green", up=(0, 1, 0))
    if mk.lod < 2:
        for x in (-2.0, 2.0):
            for z in (0, 2.4): mk.rod((x, 4.6, z + .3), (x, 8.4, z + 2.4), .05, "farm_green", 6)
        for y in (4.6, 8.4): mk.rod((-2, y, 1), (2, y, 4.6), .05, "farm_green", 6)
    mk.box(-2.6, 2.6, 4.1, 8.9, 4.9, 5.05, "steel", .01); mk.box(-1.7, 1.7, 4.6, 8.4, 5.2, 7.6, "sheet", .03); mk.prism([(4.3, 7.5), (8.7, 7.5), (8.7, 8.0), (4.3, 9.0)], -2.2, 2.2, "sheet", "yz")
    if mk.lod < 2:
        for x in (-2.6, 2.6):
            for z in (5.5, 6.0): mk.rod((x, 4.1, z), (x, 8.9, z), .025, "yellow", 5)
            for i in range(5): y = 4.1 + i * 1.2; mk.rod((x, y, 5.05), (x, y, 6.0), .025, "yellow", 5)
    belt(mk, (1.2, 6.5, 4.4), (10.5, 6.5, 6.6), .7); belt(mk, (-1.2, 6.5, 4.4), (-10.5, 6.5, 6.6), .7); belt(mk, (0, 8.0, 4.2), (0, 16.5, 6.4), .7)
    mk.box(3.6, 6.2, -8.0, -2.0, .3, 2.9, "light_grey", .03); mk.box(3.58, 6.22, -4.4, -3.4, .35, 2.4, "anthracite", .01) if mk.lod < 2 else None
