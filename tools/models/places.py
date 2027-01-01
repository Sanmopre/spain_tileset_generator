"""What stands in cemeteries, on beaches, at salt pans, on landfills and along ski lifts and cable cars, and the old windmills (tiler places). Front +y."""
from __future__ import annotations

import math
import random

from core import TAU

KITS = {}


def kit(f):
    KITS[f.__name__] = f; return f


# ------------------------------------------------------------------ cemeteries
def flowers(mk, x, y, z, seed, n=7, r=.10):
    """a bunch in a vase"""
    if mk.lod == 2: return
    rng = random.Random(seed); mk.lathe([(.045, 0), (.06, .10), (.05, .18)], x, y, "marble_dark", 8, z)
    for i in range(n if mk.lod == 0 else 3):
        a, d = rng.random() * TAU, rng.random() * r; mk.lathe([(.012, 0), (.045, .03), (.04, .07), (.01, .10)], x + math.cos(a) * d, y + math.sin(a) * d, rng.choice(("flower_red", "flower_yellow", "flower_white", "leaves")), 6, z + .18 + rng.random() * .12)


def cross(mk, x, y, z, h, mat, t=.09):
    mk.box(x - t / 2, x + t / 2, y - t / 2, y + t / 2, z, z + h, mat, .008); mk.box(x - h * .30, x + h * .30, y - t / 2, y + t / 2, z + h * .62, z + h * .62 + t, mat, .008)


def niches(mk, seed, tiers=4, cols=4):
    """A piece of a wall of niches (nichos), 3.2 m long: openings one above the other, closed by stones of marble with flowers in front."""
    rng = random.Random(seed); w, h, d, z0 = .80, .78, 2.5, .28; L = cols * w; top = z0 + tiers * h
    mk.box(-L / 2, L / 2, -d / 2, d / 2 - .30, 0, top + .1, "limewash")                                      # the body
    mk.box(-L / 2, L / 2, -d / 2 - .02, d / 2 + .02, -1.1, z0 - .08, "granite", .01)     # (the foot goes down into a slope)
    for i in range(tiers + 1): mk.box(-L / 2, L / 2, d / 2 - .32, d / 2, z0 + i * h - .08, z0 + i * h, "limewash")
    for i in range(cols + 1):
        x = -L / 2 + i * w; mk.box(max(-L / 2, x - .05), min(L / 2, x + .05), d / 2 - .32, d / 2 - .005, z0, top, "limewash")
    for s in (1, -1):                                                                                     # a low roof of tiles
        mk.add([(-L / 2, s * (d / 2 + .18), top + .06), (L / 2, s * (d / 2 + .18), top + .06), (L / 2, 0, top + .52), (-L / 2, 0, top + .52)][::-s], [(0, 1, 2, 3)], "tiles", closed=False)
        mk.box(-L / 2, L / 2, s * (d / 2 + .18) - .03, s * (d / 2 + .18) + .03, top - .02, top + .08, "limewash")
    for s in (-1, 1): mk.add([(s * L / 2, -d / 2 - .15, top), (s * L / 2, d / 2 + .15, top), (s * L / 2, 0, top + .50)][::s], [(0, 1, 2)], "limewash", closed=False)
    for i in range(tiers):
        for j in range(cols):
            x, z = -L / 2 + (j + .5) * w, z0 + i * h; k = rng.random(); y = d / 2 - .22
            mat = "render_dark" if k < .07 else ("marble_dark" if k < .32 else ("sandstone" if k < .40 else "marble"))
            mk.box(x - .35, x + .35, y - .05, y, z + .0, z + .70, mat)
            if k < .07 or mk.lod == 2: continue
            o = "marble" if mat == "marble_dark" else "iron"
            if mk.lod == 0:
                cross(mk, x + rng.choice((-.2, 0, .2)), y + .012, z + .38, .24, "brass" if rng.random() < .6 else o, .022)
                for q in range(3): mk.box(x - .20 + .03 * q, x + .20 - .03 * q, y, y + .006, z + .30 - q * .07, z + .325 - q * .07, o)
                if rng.random() < .35: mk.box(x + .16, x + .27, y, y + .012, z + .42, z + .56, "brass", .004)     # the photograph
            if rng.random() < .62: flowers(mk, x + rng.choice((-.22, .22)), y + .10, z, seed * 97 + i * 11 + j, 6, .07)


@kit
def niche_wall(mk): niches(mk, 1)
@kit
def niche_wall_2(mk): niches(mk, 2)
@kit
def niche_wall_3(mk): niches(mk, 3, 5)


def tomb(mk, mat, head, seed):
    """a grave under its slab, head to the back: 2.3 x 1.0 m; its foot goes down into a slope"""
    mk.box(-.52, .52, -1.15, 1.15, -.7, .16, "granite", .015); mk.box(-.46, .46, -1.08, 1.06, .16, .36, mat, .015); mk.box(-.49, .49, -1.10, 1.09, .36, .44, mat, .02)
    if head == "stone":
        mk.prism([(-.42, .44), (.42, .44), (.42, 1.05), (.25, 1.22), (-.25, 1.22), (-.42, 1.05)], -1.06, -.94, mat); cross(mk, 0, -1.0, 1.22, .55, mat, .09)
    elif head == "cross": mk.box(-.28, .28, -1.06, -.78, .44, .70, mat, .02); cross(mk, 0, -.92, .70, 1.15, mat, .12)
    elif head == "angel":
        mk.box(-.30, .30, -1.08, -.68, .44, .95, mat, .02); mk.loft([(.95, .17, .14, .1, 0, -.88), (1.35, .13, .10, .09, 0, -.88), (1.62, .15, .09, .08, 0, -.88), (1.72, .06, .05, .05, 0, -.88)], mat); mk.lathe([(.05, 1.70), (.085, 1.78), (.08, 1.88), (.02, 1.94)], 0, -.88, mat, 10)
        for s in (-1, 1): mk.add([(s * .06, -.97, 1.62), (s * .36, -1.03, 1.78), (s * .30, -1.03, 1.30), (s * .08, -.97, 1.15)], [(0, 1, 2, 3), (3, 2, 1, 0)], mat, closed=False)
    if mk.lod == 0:
        o = "brass" if mat == "marble_dark" else "iron"
        for q in range(3): mk.box(-.26 + .04 * q, .26 - .04 * q, -.30 + q * .13, -.265 + q * .13, .44, .448, o)
    flowers(mk, -.25, .78, .44, seed, 9, .14); flowers(mk, .22, -.52, .44, seed + 5, 7, .12)


@kit
def tomb_marble(mk): tomb(mk, "marble", "stone", 3)
@kit
def tomb_dark(mk): tomb(mk, "marble_dark", "cross", 7)
@kit
def tomb_stone(mk): tomb(mk, "sandstone", "cross", 11)
@kit
def tomb_angel(mk): tomb(mk, "marble", "angel", 19)


@kit
def pantheon(mk):
    """a family's chapel, 3.2 x 3.8 m, with an iron door"""
    mk.box(-1.75, 1.75, -2.0, 2.15, -1.1, .30, "granite", .02); mk.box(-1.55, 1.55, -1.85, 1.55, .30, 3.2, "sandstone", .01)
    for s in (-1, 1):
        mk.box(s * 1.45 - .18, s * 1.45 + .18, 1.5, 1.86, .30, 3.0, "marble", .02); mk.box(s * 1.45 - .24, s * 1.45 + .24, 1.48, 1.92, 2.95, 3.2, "marble", .02)
        if mk.lod < 2:
            mk.box(s * 1.545, s * 1.60, -.35, .35, 1.3, 2.5, "glass")
            for z in (1.25, 2.5): mk.box(s * 1.54, s * 1.66, -.42, .42, z, z + .07, "marble", .01)
    mk.box(-1.78, 1.78, -2.02, 1.95, 3.2, 3.42, "marble", .03)
    for s in (-1, 1): mk.add([(s * 1.75, -1.98, 3.42), (s * 1.75, 1.92, 3.42), (0, 1.92, 4.45), (0, -1.98, 4.45)][::s], [(0, 1, 2, 3)], "granite", closed=False)
    mk.add([(-1.75, 1.92, 3.42), (1.75, 1.92, 3.42), (0, 1.92, 4.45)], [(2, 1, 0)], "marble", closed=False); mk.add([(-1.75, -1.98, 3.42), (1.75, -1.98, 3.42), (0, -1.98, 4.45)], [(0, 1, 2)], "marble", closed=False)
    cross(mk, 0, 1.75, 4.40, .95, "marble", .12); mk.box(-.62, .62, 1.53, 1.58, .30, 2.55, "hole")
    for s in (-1, 1): mk.box(s * .74 - .12, s * .74 + .12, 1.5, 1.72, .30, 2.6, "marble", .02)
    mk.box(-.90, .90, 1.5, 1.74, 2.55, 2.85, "marble", .02)
    if mk.lod < 2:
        for i in range(9): mk.box(-.58 + i * .145 - .012, -.58 + i * .145 + .012, 1.60, 1.63, .32, 2.5, "iron")
        for z in (.45, 1.3, 2.4): mk.box(-.6, .6, 1.595, 1.64, z, z + .05, "iron")
        for s in (-1, 1): flowers(mk, s * 1.0, 1.98, .30, 31 + s, 9, .15)


@kit
def cemetery_cross(mk):
    """the cross in the middle, on three steps"""
    for i in range(3): r = 1.7 - i * .42; mk.box(-r, r, -r, r, i * .24 - (0 if i else .7), i * .24 + .24, "granite", .02)
    mk.box(-.42, .42, -.42, .42, .72, 1.65, "sandstone", .03); mk.box(-.52, .52, -.52, .52, 1.65, 1.80, "sandstone", .03); mk.lathe([(.20, 1.8), (.15, 3.7), (.24, 3.9)], 0, 0, "sandstone", 12); cross(mk, 0, 0, 3.9, 1.6, "iron", .12)


@kit
def cemetery_gate(mk):
    """two piers, an arch with its cross, and iron leaves standing open; 5 m wide"""
    for s in (-1, 1):
        mk.box(s * 2.1 - .42, s * 2.1 + .42, -.40, .40, -.6, 3.6, "limewash", .02); mk.box(s * 2.1 - .50, s * 2.1 + .50, -.48, .48, -.6, .45, "granite", .02); mk.box(s * 2.1 - .52, s * 2.1 + .52, -.50, .50, 3.6, 3.8, "sandstone", .03)
        mk.lathe([(.10, 3.8), (.24, 4.0), (.24, 4.25), (.05, 4.5)], s * 2.1, 0, "sandstone", 12)
        mk.box(s * 1.66 - .03, s * 1.66 + .03, -1.68, -.05, .12, .17, "iron"); mk.box(s * 1.66 - .03, s * 1.66 + .03, -1.68, -.05, 2.2, 2.25, "iron")
        for i in range(mk.num(13, 9, 5)): y = -.08 - i * 1.58 / (mk.num(13, 9, 5) - 1); mk.rod((s * 1.66, y, .10), (s * 1.66, y, 2.45), .011, "iron", 6)
    k = mk.num(14, 8, 5); R = [(1.68 * math.cos(math.pi * i / k), 2.9 + 1.1 * math.sin(math.pi * i / k)) for i in range(k + 1)]; Q = [(x * 1.28, 2.9 + (z - 2.9) * 1.55) for x, z in R]
    for i in range(k): mk.prism([R[i], Q[i], Q[i + 1], R[i + 1]], -.30, .30, "limewash")
    cross(mk, 0, 0, 4.55, .9, "iron", .08)


# ------------------------------------------------------------------ beaches
def sunbed(mk, x, y, cloth="cloth_white", up=.55):
    """a bed 1.9 m long, its head to -y and raised"""
    if mk.lod == 2: return mk.box(x - .32, x + .32, y - .9, y + .95, .22, .30, cloth)
    for s in (-1, 1):
        mk.flat((x + s * .31, y - .25, .30), (x + s * .31, y + .95, .30), .03, .05, "p_white"); mk.flat((x + s * .31, y - .25, .30), (x + s * .31, y - .92, .30 + up * .8), .03, .05, "p_white")
        for q in (-.55, .75): mk.rod((x + s * .31, y + q, 0), (x + s * .31, y + q * .92, .30), .018, "p_white", 6)
    mk.add([(x - .29, y + .95, .33), (x + .29, y + .95, .33), (x + .29, y - .25, .33), (x - .29, y - .25, .33), (x + .29, y - .92, .33 + up * .8), (x - .29, y - .92, .33 + up * .8)], [(0, 3, 2, 1), (3, 5, 4, 2), (1, 2, 3, 0), (2, 4, 5, 3)], cloth, closed=False)


def straw_roof(mk, r, z, h, seed=1):
    """a hat of straw in layers, frayed at its edge"""
    n = mk.num(20, 12, 7); rng = random.Random(seed)
    for k, (a, b) in enumerate(((0, .55), (.38, .82), (.66, 1.0)) if mk.lod < 2 else ((0, 1.0),)):
        j = [1 + rng.uniform(-.05, .05) for _ in range(n)]; P = lambda q, dz, w: [(math.cos(i * TAU / n) * r * q * (j[i] if w else 1), math.sin(i * TAU / n) * r * q * (j[i] if w else 1), z + h * (1 - q) + dz - (.05 * (j[i] - 1) * 10 if w else 0)) for i in range(n)]
        lo, hi = P(b, .03 * (2 - k) - .03, True), P(max(a, .02), .03 * (2 - k) + .05, False); und = [(x, y, q - .07) for x, y, q in lo]
        mk.add(lo + hi + und, [(i, (i + 1) % n, n + (i + 1) % n, n + i) for i in range(n)] + [(2 * n + i, 2 * n + (i + 1) % n, (i + 1) % n, i) for i in range(n)] + [(2 * n + (i + 1) % n, 2 * n + i, n + i, n + (i + 1) % n) for i in range(n)], "straw", closed=False)
    mk.lathe([(r * .07, z + h - .02), (r * .05, z + h + .14), (.01, z + h + .22)], 0, 0, "straw", 8)


@kit
def beach_parasol_straw(mk):
    """the thatched parasol of the concession, with its two beds"""
    mk.rod((0, 0, 0), (0, 0, 2.55), .045, "timber", 8); straw_roof(mk, 1.25, 2.05, .62)
    for i in range(mk.num(8, 5, 3)): a = i * TAU / mk.num(8, 5, 3); mk.rod((0, 0, 2.52), (math.cos(a) * 1.1, math.sin(a) * 1.1, 2.10), .014, "timber", 5)
    mk.lathe([(.22, .62), (.22, .65)], 0, 0, "slats", 12)
    for s in (-1, 1): sunbed(mk, s * .72, .30)


def cloth_parasol(mk, a, b, r=.95, x=0, y=0, h=1.95, tilt=.14):
    n = mk.num(16, 8, 8); mk.rod((x, y, 0), (x + tilt * h * .6, y, h + .05), .016, "alu", 6); cx, cy = x + tilt * h * .6, y
    P = [(cx + math.cos(i * TAU / n) * r, cy + math.sin(i * TAU / n) * r, h - .36 - tilt * math.cos(i * TAU / n) * r) for i in range(n)]; M = [(cx + (p[0] - cx) * .55, cy + (p[1] - cy) * .55, h - .10 - tilt * .55 * (p[0] - cx)) for p in P]; V = [(p[0], p[1], p[2] - .09) for p in P]
    for i in range(n):
        j = (i + 1) % n; m = a if (i * 8 // n) % 2 else b
        for f in ((P[i], P[j], M[j], M[i]), (V[i], V[j], P[j], P[i])): mk.add(list(f), [(0, 1, 2, 3), (3, 2, 1, 0)], m, closed=False)
        mk.add([M[i], M[j], (cx, cy, h)], [(0, 1, 2), (2, 1, 0)], m, closed=False)


def towel(mk, x, y, a, mat, mat2):
    c, s = math.cos(a), math.sin(a); P = lambda u, v, z=.025: (x + u * c - v * s, y + u * s + v * c, z)
    for i in range(5 if mk.lod < 2 else 1):
        n = 5 if mk.lod < 2 else 1; v0, v1 = -.9 + 1.8 * i / n, -.9 + 1.8 * (i + 1) / n; mk.add([P(-.45, v0), P(.45, v0), P(.45, v1), P(-.45, v1)], [(0, 1, 2, 3)], mat if i % 2 else mat2, closed=False)


@kit
def beach_umbrella_blue(mk): cloth_parasol(mk, "cloth_blue", "cloth_white"); towel(mk, -.55, -.7, .2, "cloth_orange", "cloth_white"); towel(mk, .65, -.6, -.15, "cloth_blue", "cloth_white"); cooler(mk, .2, .7, "p_blue")
@kit
def beach_umbrella_red(mk): cloth_parasol(mk, "cloth_red", "cloth_yellow"); towel(mk, .5, -.7, .1, "cloth_green", "cloth_yellow"); cooler(mk, -.5, .5, "red"); chair(mk, .9, .9)
@kit
def beach_umbrella_green(mk): cloth_parasol(mk, "cloth_green", "cloth_green"); towel(mk, -.5, -.8, -.1, "cloth_red", "cloth_white"); chair(mk, .7, .2); chair(mk, -.9, .7)
@kit
def beach_umbrella_orange(mk): cloth_parasol(mk, "cloth_orange", "cloth_white", 1.05); towel(mk, .6, -.6, .3, "cloth_blue", "cloth_blue"); towel(mk, -.6, -.5, 0, "cloth_yellow", "cloth_red")


def cooler(mk, x, y, mat): mk.rbox(.24, .16, .0, .30, .03, mat, x, y); mk.rbox(.25, .17, .30, .37, .03, "p_white", x, y)


def chair(mk, x, y):
    for s in (-1, 1): mk.rod((x + s * .27, y - .30, 0), (x + s * .27, y + .30, .55), .013, "alu", 5); mk.rod((x + s * .27, y + .28, 0), (x + s * .27, y - .38, .85), .013, "alu", 5)
    mk.add([(x - .26, y + .24, .36), (x + .26, y + .24, .36), (x + .26, y - .20, .28), (x - .26, y - .20, .28), (x + .26, y - .38, .84), (x - .26, y - .38, .84)], [(0, 3, 2, 1), (3, 5, 4, 2), (1, 2, 3, 0), (2, 4, 5, 3)], "cloth_blue", closed=False)


@kit
def chiringuito(mk):
    """a beach bar on a deck of planks, 9 x 7 m: hut with a counter, tables under straw, its board"""
    mk.box(-4.6, 4.6, -3.6, 3.6, .0, .22, "planks", .01)
    for x in (-4.3, 0, 4.3): mk.box(x - .1, x + .1, -3.5, 3.5, -.5, .05, "timber")
    mk.box(-4.2, 1.4, -3.3, -.9, .22, 1.20, "planks", .01)                                                 # hut: lower walls, posts, back, roof
    mk.box(-4.2, 1.4, -3.3, -3.2, 1.2, 2.75, "planks"); mk.box(-4.2, -4.1, -3.3, -.9, 1.2, 2.75, "planks"); mk.box(1.3, 1.4, -3.3, -.9, 1.2, 2.75, "planks")
    mk.box(-4.4, 1.6, -1.05, -.45, 1.20, 1.27, "slats", .01); mk.box(-4.1, 1.3, -3.2, -2.7, 1.2, 1.25, "inox")
    for x in (-4.1, -1.4, 1.3): mk.box(x - .06, x + .06, -1.0, -.88, 1.2, 2.75, "timber")
    if mk.lod < 2:
        rng = random.Random(4)
        for x in range(26): mk.lathe([(.035, 0), (.035, .17), (.014, .23), (.014, .29)], -3.9 + x * .2, -3.0, rng.choice(("glass", "p_green", "lens_amber", "p_brown")), 6, 1.95)
        mk.box(-4.05, 1.25, -3.18, -2.85, 1.90, 1.95, "slats"); mk.rbox(.35, .3, 1.25, 1.85, .03, "inox", -3.4, -2.95); mk.rbox(.35, .33, .22, 2.0, .02, "red", .8, -2.85)
        for i in range(6):
            x = -3.8 + i * .95; mk.lathe([(.16, .22), (.02, .26), (.02, .90), (.17, .92), (.17, .97)], x, -.05, "timber", 10)
    for s in (1, -1):                                                                                    # the hut's straw roof, and that of the terrace
        mk.add([(-4.7, -2.1 + s * 1.75, 2.62), (1.9, -2.1 + s * 1.75, 2.62), (1.9, -2.1, 3.75), (-4.7, -2.1, 3.75)][::-s], [(0, 1, 2, 3)], "straw", closed=False); mk.add([(-4.7, -2.1 + s * 1.75, 2.50), (1.9, -2.1 + s * 1.75, 2.50), (1.9, -2.1, 3.60), (-4.7, -2.1, 3.60)][::s], [(0, 1, 2, 3)], "straw", closed=False); mk.box(-4.7, 1.9, -2.1 + s * 1.75 - .03, -2.1 + s * 1.75 + .03, 2.48, 2.64, "straw")
    for x in (-4.69, 1.89): mk.prism([(-3.85, 2.55), (-.35, 2.55), (-2.1, 3.7)], x - .04, x + .04, "straw", "yz")
    mk.box(-3.6, .8, -.40, -.34, 2.68, 3.15, "blue", .01)
    for i, (x, y) in enumerate(((-3.2, 1.7), (-.4, 2.1), (2.8, 1.9), (3.1, -1.6))):
        q = mk.sub(); q.rod((0, 0, .22), (0, 0, 2.6), .05, "timber", 8); straw_roof(q, 1.35, 2.2, .6, i); q.lathe([(.52, .95), (.52, 1.0)], 0, 0, "slats", 14)
        for k in range(4):
            a = k * TAU / 4 + .5; cx, cy = math.cos(a) * .85, math.sin(a) * .85
            if mk.lod < 2: q.rbox(.21, .21, .62, .67, .04, "p_white", cx, cy); q.rbox(.21 if abs(math.sin(a)) > .7 else .025, .025 if abs(math.sin(a)) > .7 else .21, .67, 1.07, .01, "p_white", cx * 1.24, cy * 1.24); [q.rod((cx + u * .17, cy + v * .17, .22), (cx + u * .15, cy + v * .15, .62), .014, "p_white", 5) for u in (-1, 1) for v in (-1, 1)]
        mk.put(q, (x, y, 0))
    mk.flat((4.4, 3.4, .2), (4.4, 3.4, 4.3), .06, .06, "timber"); mk.add([(4.4, 3.44, 3.6), (4.4, 4.3, 3.65), (4.4, 4.3, 4.2), (4.4, 3.44, 4.25)], [(0, 1, 2, 3), (3, 2, 1, 0)], "cloth_red", closed=False)


@kit
def lifeguard_tower(mk):
    """the high chair of the lifeguards, with its roof, flag and board"""
    for sx in (-1, 1):
        for sy in (-1, 1): mk.flat((sx * 1.05, sy * 1.05, 0), (sx * .72, sy * .72, 2.3), .10, .10, "timber")
        mk.flat((sx * 1.0, -1.0, .4), (sx * .75, .75, 2.1), .06, .06, "timber"); mk.flat((sx * .95, .95, .7), (sx * .95, -.95, .7), .07, .07, "timber")
    mk.box(-1.0, 1.0, -1.0, 1.0, 2.3, 2.38, "planks", .01)
    for sx in (-1, 1):
        for sy in (-1, 1): mk.box(sx * .92 - .04, sx * .92 + .04, sy * .92 - .04, sy * .92 + .04, 2.38, 4.35, "white")
        mk.box(sx * .92 - .02, sx * .92 + .02, -.92, .92, 3.25, 3.33, "white"); mk.box(sx * .90, sx * .93, -.9, .9, 2.45, 3.05, "red")
    mk.box(-.9, .9, -.94, -.91, 2.45, 3.05, "red"); mk.box(-.92, .92, -.95, -.89, 3.25, 3.33, "white")
    mk.add([(-1.3, -1.3, 4.3), (1.3, -1.3, 4.3), (1.3, 1.3, 4.3), (-1.3, 1.3, 4.3), (0, 0, 4.95)], [(0, 1, 4), (1, 2, 4), (2, 3, 4), (3, 0, 4), (3, 2, 1, 0)], "red")
    for i in range(7): z = .3 + i * .3; mk.rod((-.32, 1.18 - z * .14, z), (.32, 1.18 - z * .14, z), .022, "timber", 6)
    for s in (-1, 1): mk.flat((s * .34, 1.22, 0), (s * .34, .86, 2.6), .05, .07, "timber")
    mk.rod((1.15, -1.15, 0), (1.15, -1.15, 6.2), .035, "white", 8); mk.add([(1.15, -1.13, 5.3), (1.15, -.2, 5.35), (1.15, -.2, 6.0), (1.15, -1.13, 6.05)], [(0, 1, 2, 3), (3, 2, 1, 0)], "cloth_green", closed=False)
    if mk.lod < 2: mk.tube([(1.0 + .0, .15 + math.cos(i * TAU / 14) * .36, 1.35 + math.sin(i * TAU / 14) * .36) for i in range(14)], .065, "orange", 8, closed=True)


@kit
def beach_shower(mk):
    """a shower post with four heads on a slab, and a tap for feet"""
    mk.box(-1.1, 1.1, -1.1, 1.1, -.25, .06, "concrete", .01); mk.rod((0, 0, 0), (0, 0, 2.3), .07, "inox", 10)
    for i in range(4):
        a = i * TAU / 4; c, s = math.cos(a), math.sin(a); mk.tube([(c * .05, s * .05, 2.15), (c * .30, s * .30, 2.28), (c * .42, s * .42, 2.20)], .018, "inox", 6); mk.lathe([(.02, .05), (.07, .0)], c * .42, s * .42, "inox", 10, 2.13); mk.lathe([(.03, 0), (.03, .03)], c * .08, s * .08, "blue", 8, 1.1)


@kit
def boardwalk(mk):
    """a piece of the path of planks over the sand, 3 m"""
    if mk.lod == 2: return mk.box(-.9, .9, -1.5, 1.5, -.15, .07, "planks")
    for s in (-.6, .6): mk.box(s - .05, s + .05, -1.5, 1.5, -.2, .03, "timber")
    n = 20 if mk.lod == 0 else 10
    for i in range(n): y = -1.5 + 3 * i / n; mk.box(-.9, .9, y + .006, y + 3 / n - .006, .03, .07, "planks")


@kit
def pedal_boat(mk):
    """a pedalo with a slide, drawn up on the sand"""
    for s in (-1, 1): mk.loft([(.0, .16, 1.45, .1, s * .55, 0), (.22, .24, 1.75, .15, s * .55, 0), (.48, .22, 1.70, .12, s * .55, 0)], "yellow")
    mk.rbox(.78, 1.05, .46, .62, .1, "white", 0, -.1)
    for s in (-1, 1): mk.rbox(.28, .26, .62, .80, .06, "p_blue", s * .38, -.1); mk.rbox(.28, .07, .78, 1.25, .05, "p_blue", s * .38, -.40)
    mk.add([(-.25, -.75, 1.55), (.25, -.75, 1.55), (.25, -1.9, .55), (-.25, -1.9, .55)], [(0, 1, 2, 3), (3, 2, 1, 0)], "red", closed=False)
    for s in (-1, 1): mk.rod((s * .27, -.75, .6), (s * .27, -.75, 1.95), .018, "inox", 6)


# ------------------------------------------------------------------ landfills and salt pans
@kit
def landfill_compactor(mk):
    """a compactor with steel drums full of teeth and a blade"""
    import farm
    farm.hull(mk, [(-3.1, .95, 1.0, 2.3, .15), (-1.0, 1.0, .95, 2.45, .15), (.1, 1.0, .9, 1.8, .15), (2.6, .9, .9, 1.7, .15)], "yellow"); farm.cab(mk, .85, -.9, .9, 1.9, 3.45, "black", "yellow")
    for s in (-1, 1):
        for y in (-1.95, 1.75):
            mk.spun((s * .55, y, .85), (s * 1.75, y, .85), [(0, 0), (.72, 0), (.72, 1.2), (0, 1.2)], "steel_dark", 20)
            if mk.lod < 2:
                for i in range(12):
                    a = i * TAU / 12
                    for k in range(4 if mk.lod == 0 else 2): x = s * (.72 + .28 * k); b = a + (k % 2) * TAU / 24; mk.flat((x, y + math.cos(b) * .70, .85 + math.sin(b) * .70), (x, y + math.cos(b) * .86, .85 + math.sin(b) * .86), .12, .12, "steel")
    mk.box(-1.9, 1.9, 3.15, 3.28, .15, 1.15, "yellow", .02)
    for i in range(9): x = -1.8 + i * .45; mk.rod((x, 3.2, 1.1), (x, 3.2, 1.75), .025, "yellow", 5)
    mk.rod((-1.85, 3.2, 1.75), (1.85, 3.2, 1.75), .03, "yellow", 6)
    for s in (-1, 1): mk.flat((s * .8, 1.3, .8), (s * .8, 3.15, .6), .14, .18, "anthracite")
    mk.rod((.7, -2.2, 2.3), (.7, -2.2, 3.1), .05, "black", 8)


@kit
def landfill_gas_well(mk):
    """the head of a gas well, with its hose"""
    mk.lathe([(.45, -.3), (.45, .25)], 0, 0, "concrete", 14); mk.rod((0, 0, .2), (0, 0, 1.35), .08, "p_black", 10); mk.rod((0, 0, 1.35), (0, 0, 1.42), .13, "p_black", 10); mk.tube([(0, 0, 1.05), (.25, 0, 1.1), (.45, .05, .9), (.6, .3, .3), (.7, .9, .08), (.8, 2.2, .06)], .05, "p_black", 8); mk.rod((.14, 0, 1.08), (.14, 0, 1.28), .03, "red", 6)


@kit
def waste_bales(mk):
    """pressed waste in wrapped bales, stacked"""
    rng = random.Random(6)
    for z in range(3):
        for x in range(4 - z):
            for y in range(2): cx, cy = (x - (3 - z) / 2) * 1.28 + rng.uniform(-.04, .04), (y - .5) * 1.28; mk.rbox(.60, .60, z * 1.16, z * 1.16 + 1.12, .12, rng.choice(("wrap", "p_black", "p_white", "wrap")), cx, cy, .05)


@kit
def salt_sluice(mk):
    """a small wooden gate between two pans"""
    for s in (-1, 1): mk.box(s * .6 - .07, s * .6 + .07, -.07, .07, -.6, 1.15, "timber", .008)
    mk.box(-.68, .68, -.08, .08, 1.0, 1.14, "timber", .008); mk.box(-.54, .54, -.025, .025, -.5, .55, "planks"); mk.box(-.05, .05, -.05, -.02, .3, 1.35, "timber")


# ------------------------------------------------------------------ the windmill of La Mancha
@kit
def windmill(mk):
    """A tower mill as at Consuegra: a whitewashed cylinder on a blue foot, twelve small windows under a cap of black wood, four sails of
    lattice, and the long pole behind that turns the cap. Front +y: the sails. 8 m to the eaves, sails of 8.5 m."""
    R, H = 3.35, 7.6; n = 40; lod = mk.lod
    mk.lathe([(R * 1.05, -1.2), (R * 1.04, .55), (R * 1.01, .60)], 0, 0, "blue", n); mk.lathe([(R * 1.01, .60), (R * .97, H * .5), (R * .94, H)], 0, 0, "limewash", n)
    if lod < 2:
        for i in range(12): a = (i + .5) * TAU / 12; c, s = math.cos(a), math.sin(a); mk.flat((c * R * .85, s * R * .85, H - .72), (c * R * .957, s * R * .957, H - .72), .30, .36, "hole")
        for a, z in ((-1.2, 3.4), (1.9, 4.2), (3.0, 3.1)): c, s = math.cos(a), math.sin(a); mk.flat((c * R * .88, s * R * .88, z), (c * R * .992, s * R * .992, z), .45, .6, "hole"); mk.flat((c * R * .9, s * R * .9, z - .38), (c * R * 1.02, s * R * 1.02, z - .38), .62, .08, "granite")
        mk.box(-.75, .75, -R * 1.07, -R * .9, 0, 2.35, "granite", .02); mk.box(-.55, .55, -R * 1.09, -R * .9, .05, 2.15, "timber", .01); mk.box(-1.0, 1.0, -R * 1.25, -R * .9, -.4, .08, "granite", .02)
    mk.lathe([(R * .98, H - .05), (R * 1.07, H + .05), (R * 1.07, H + .22), (R * .98, H + .32), (.55, H + 3.05), (.1, H + 3.35)], 0, 0, "soot", n); mk.lathe([(.07, 0), (.14, .18), (.02, .42)], 0, 0, "soot", 8, H + 3.3)
    if lod < 2:
        for i in range(28): a = i * TAU / 28; mk.flat((math.cos(a) * R * .97, math.sin(a) * R * .97, H + .36), (math.cos(a) * .5, math.sin(a) * .5, H + 3.07), .05, .05, "timber")
    z0 = H + 1.35; mk.prism([(-.75, H + .25), (.75, H + .25), (.75, z0 + .55), (0, z0 + 1.05), (-.75, z0 + .55)], 1.0, R * 1.05, "soot")
    mk.rod((0, 1.2, z0), (0, R * 1.05 + 1.25, z0 + .16), .24, "timber", 12, .20); hy, hz = R * 1.05 + .95, z0 + .12
    for k in range(4):                                                                                   # the sails: a pole, cross bars, canvas rolled on one of them
        a = k * TAU / 4 + .55; c, s = math.cos(a), math.sin(a); P = lambda r, w, y=0.0: (c * r - s * w, hy + y + (r * .012), hz + s * r + c * w)
        mk.flat(P(-.4, 0), P(8.5, 0), .16, .20, "timber", (0, 1, 0))
        m = mk.num(19, 10, 5)
        for i in range(m): r = 1.5 + i * 6.85 / (m - 1); mk.flat(P(r, -.95, .05), P(r, .95, .05), .045, .05, "timber", (0, 1, 0))
        for w in (-.95, -.48, .48, .95): mk.flat(P(1.45, w, .09), P(8.4, w, .09), .04, .04, "timber", (0, 1, 0))
        if k % 2 == 0 and lod < 2: mk.rod(P(1.6, -.80, .17), P(8.2, -.80, .17), .10, "cloth_white", 8)
    for s in (-1, 1): mk.flat((s * .9, -R * .7, H + .9), (0, -R * 1.9, 1.1), .14, .16, "timber")
    mk.flat((0, -R * .55, H + 1.5), (0, -R * 2.05, .75), .22, .26, "timber")
    mk.box(-.09, .09, -R * 2.0 - .09, -R * 2.0 + .09, -.5, 1.0, "granite", .01)


# ------------------------------------------------------------------ ski lifts and cable cars (cables and masts: tiler/src/places.cpp)
def sheaves(mk, x, y0, y1, z, n, r=.20):
    mk.flat((x, y0, z), (x, y1, z), .10, .16, "grey")
    for i in range(n): y = y0 + (y1 - y0) * (i + .5) / n; mk.spun((x - .06, y, z), (x + .18, y, z), [(0, 0), (r, 0), (r * .8, .08), (r * .8, .16), (r, .24), (0, .24)], "rubber", 14)


@kit
def lift_head(mk):
    """the head of a chair lift's mast, origin where it stands on the mast: a crossbar, the sheaves for both ropes at x = -2.6 and 2.6, catwalks"""
    mk.rbox(.34, .34, -.5, .35, .08, "grey"); mk.bar((-2.75, 0, .1), (2.75, 0, .1), [(-.17, -.2), (.17, -.2), (.17, .2), (-.17, .2)], "grey")
    for s in (-1, 1):
        sheaves(mk, s * 2.6, -1.1, 1.1, .46, 6); mk.box(s * 2.6 - .05, s * 2.6 + .05, -.1, .1, .25, .46, "grey")
        if mk.lod < 2:
            mk.box(s * 2.05 - .28, s * 2.05 + .28, -1.1, 1.1, -.10, -.06, "sheet"); mk.rod((s * 1.78, -1.1, .9), (s * 1.78, 1.1, .9), .018, "steel", 6)
            for y in (-1.1, 0, 1.1): mk.rod((s * 1.78, y, -.1), (s * 1.78, y, .9), .016, "steel", 6)
    mk.flat((-.25, 0, .3), (-.25, 0, 1.5), .08, .08, "grey"); mk.flat((.25, 0, .3), (.25, 0, 1.5), .08, .08, "grey"); mk.flat((-.25, 0, 1.5), (.25, 0, 1.5), .08, .08, "grey")


@kit
def lift_chair(mk):
    """a chair for four, its grip at the origin"""
    mk.rbox(.10, .18, -.16, .10, .03, "grey"); mk.tube([(0, 0, -.1), (0, -.10, -.5), (0, -.16, -1.7), (0, -.10, -2.0)], .035, "steel", 8); mk.rod((-1.0, -.1, -2.0), (1.0, -.1, -2.0), .03, "steel", 8)
    for s in (-1, 1): mk.tube([(s * 1.0, -.1, -2.0), (s * 1.03, -.22, -2.5), (s * 1.03, -.18, -2.95), (s * 1.0, .36, -3.0)], .025, "steel", 8); mk.tube([(s * .98, -.12, -2.2), (s * 1.0, .45, -2.55), (s * .98, .62, -3.05)], .018, "steel", 6)
    mk.box(-1.0, 1.0, -.16, .38, -3.02, -2.95, "p_black", .02); mk.add([(-1.0, -.16, -2.95), (1.0, -.16, -2.95), (1.0, -.26, -2.45), (-1.0, -.26, -2.45)], [(0, 1, 2, 3), (3, 2, 1, 0)], "p_blue", closed=False); mk.rod((-.98, .62, -3.05), (.98, .62, -3.05), .02, "steel", 6)
    for x in (-.5, 0, .5): mk.rod((x, .62, -3.05), (x, .70, -3.42), .014, "steel", 5); mk.rod((x - .15, .70, -3.42), (x + .15, .70, -3.42), .014, "steel", 5)


@kit
def lift_gondola(mk):
    """a cabin for eight, its grip at the origin"""
    mk.rbox(.10, .22, -.16, .10, .03, "grey"); mk.tube([(0, 0, -.1), (.0, 0, -.9), (0, 0, -1.25)], .05, "steel", 8)
    for s in (-1, 1): mk.flat((0, 0, -1.2), (0, s * .6, -1.42), .07, .07, "steel")
    mk.loft([(-3.55, .62, .78, .25), (-3.35, .80, .95, .30), (-2.75, .88, 1.02, .30)], "white"); mk.loft([(-2.75, .875, 1.015, .30), (-1.72, .82, .94, .30)], "glass"); mk.loft([(-1.72, .83, .95, .30), (-1.50, .72, .84, .28), (-1.42, .50, .60, .22)], "white")
    if mk.lod < 2:
        for sx in (-1, 1):
            for sy in (-1, 1): mk.flat((sx * .78, sy * .90, -2.78), (sx * .73, sy * .83, -1.70), .07, .07, "white")
            mk.flat((sx * .90, 0, -3.3), (sx * .84, 0, -1.7), .05, .04, "black"); mk.box(sx * .88, sx * .94, -.70, .70, -2.95, -2.80, "red", .01); mk.box(sx * .9, sx * 1.02, -.5, .5, -3.25, -3.18, "steel", .01)


@kit
def lift_cabin(mk):
    """the cabin of a large cable car, its carriage at the origin"""
    mk.flat((0, -1.5, .0), (0, 1.5, .0), .14, .24, "grey")
    for y in (-1.25, -.75, .75, 1.25): mk.spun((-.08, y, .16), (.08, y, .16), [(0, 0), (.16, 0), (.16, .16), (0, .16)], "rubber", 12)
    mk.flat((0, 0, 0), (0, 0, -3.1), .20, .26, "grey")
    for s in (-1, 1): mk.flat((0, 0, -2.4), (0, s * 1.5, -3.25), .10, .12, "grey")
    mk.loft([(-5.75, .95, 1.55, .45), (-5.50, 1.15, 1.75, .5), (-4.75, 1.2, 1.80, .5)], "red"); mk.loft([(-4.75, 1.195, 1.795, .5), (-3.65, 1.15, 1.75, .5)], "glass"); mk.loft([(-3.65, 1.17, 1.77, .5), (-3.35, 1.1, 1.65, .48), (-3.2, .8, 1.3, .4)], "red")
    if mk.lod < 2:
        for i in range(4):
            for s in (-1, 1): y = -1.15 + i * .77; mk.flat((s * 1.2, y, -4.78), (s * 1.16, y, -3.62), .06, .05, "red", (1, 0, 0))
        mk.box(-1.21, 1.21, -1.3, 1.3, -5.15, -5.05, "white", .01)


@kit
def lift_tbar(mk):
    """the hanger of a drag lift, its grip at the origin"""
    mk.rbox(.06, .12, -.14, .08, .02, "grey"); mk.lathe([(.05, -.62), (.14, -.55), (.14, -.20), (.05, -.12)], 0, 0, "p_black", 12); mk.rod((0, 0, -.6), (0, -.5, -3.3), .018, "steel", 6); mk.lathe([(.05, 0), (.17, .03), (.17, .06), (.03, .09)], 0, -.5, "p_black", 12, -3.38)


@kit
def lift_station(mk):
    """the end of a chair lift: the big wheel under a roof on one foot, origin on the ground, the rope comes from +y at 4.6 m"""
    mk.rbox(.55, .9, -.5, 3.9, .15, "concrete", 0, -1.2); mk.loft([(5.0, 2.9, 3.9, 1.3, 0, 0), (5.35, 3.15, 4.15, 1.5, 0, 0), (6.1, 2.9, 3.9, 1.5, 0, 0), (6.45, 2.0, 3.0, 1.2, 0, 0)], "white", 5)
    mk.loft([(5.34, 3.17, 4.17, 1.5, 0, 0), (5.62, 3.13, 4.13, 1.5, 0, 0)], "blue", 5); mk.spun((0, 0, 4.50), (0, 0, 4.72), [(0, 0), (2.60, 0), (2.5, .07), (2.5, .15), (2.60, .22), (0, .22)], "anthracite", 36); mk.rod((0, -.2, 3.9), (0, -.2, 5.1), .28, "grey", 12); mk.flat((0, -1.9, 4.15), (0, 2.2, 4.15), .5, .45, "grey")
    mk.flat((0, 2.0, 4.0), (0, 2.6, 0), .35, .35, "grey")
    mk.box(4.3, 6.7, -2.2, 1.2, 0, .15, "concrete"); mk.box(4.4, 6.6, -2.1, 1.1, .15, 2.6, "planks", .01); mk.box(4.2, 6.8, -2.3, 1.3, 2.6, 2.78, "sheet", .02); mk.box(4.36, 4.42, -1.4, .6, 1.1, 2.2, "glass"); mk.box(4.9, 5.9, 1.08, 1.14, .15, 2.2, "anthracite")
    for s in (-1, 1):
        for y in (3.5, 6.5): mk.rod((s * 3.9, y, 0), (s * 3.9, y, 1.1), .03, "yellow", 6)
        mk.rod((s * 3.9, 3.5, 1.05), (s * 3.9, 6.5, 1.05), .03, "yellow", 6)


@kit
def gondola_station(mk):
    """a hall for the cabins of a gondola or cable car, 12 x 18 m, open towards +y; the ropes enter at 5 m"""
    W, D = 6.0, 9.0; mk.box(-W, W, -D, D, -1.5, .25, "concrete", .02); mk.box(-W, W, -D, -D + .3, .25, 7.0, "concrete")
    for s in (-1, 1):
        mk.box(s * W, s * (W - .25), -D, D - 4, .25, 3.0, "concrete"); mk.box(s * (W - .05), s * (W - .12), -D, D - 4, 3.0, 6.6, "glass")
        for i in range(6): y = -D + .3 + i * (2 * D - 4.6) / 5; mk.box(s * W, s * (W - .3), y - .15, y + .15, .25, 7.0, "anthracite")
    mk.prism([(-W - .8, 6.9), (-W - .8, 7.25), (0, 9.0), (W + .8, 7.25), (W + .8, 6.9), (0, 8.6)], -D - .6, D + 1.0, "sheet")
    for y in (-D + .15, D - 4): mk.prism([(-W, 6.9), (W, 6.9), (0, 8.55)], y - .1, y + .1, "glass")
    mk.spun((0, 0, 4.9), (0, 0, 5.1), [(0, 0), (2.7, 0), (2.6, .1), (2.7, .2), (0, .2)], "anthracite", 36)
    for y in (-3, 3): mk.box(-.3, .3, y - .3, y + .3, .25, 7.9, "grey")
    mk.flat((0, -5, 5.5), (0, D, 5.5), .4, .5, "grey")
