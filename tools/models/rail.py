"""Sleepers with their fastenings, masts and arms of overhead lines, and posts of guard rails. The tiler (rail.cpp, barriers.cpp)
draws the rails, wires and beams that run along the line. x is across the track, y along it."""
from __future__ import annotations

import math

from core import TAU, V

KITS = {}


def kit(f):
    KITS[f.__name__] = f; return f


# ------------------------------------------------------------------ sleepers: the rail's foot is at z = 0
def fastening(mk, x, wood):
    """pad, two shoulders and two spring clips"""
    mk.box(x - .078, x + .078, -.09, .09, -.012, 0, "steel_dark" if wood else "rubber", 0)
    if wood: mk.box(x - .17, x + .17, -.075, .075, -.016, -.004, "rail_rust", .003)
    for s in (-1, 1):
        for y in ((-.045,) if s > 0 else (.045,)) if wood else (0,):
            mk.rod((x + s * .125, y, -.012), (x + s * .125, y, .026), .017, "rail_rust", 6)
        mk.tube([(x + s * a, b, c) for a, b, c in ((.150, .05, .010), (.150, -.035, .012), (.110, -.055, .022), (.070, -.020, .024), (.070, .025, .024), (.105, .055, .024), (.140, .030, .030))], .0075, "rail_rust", 5)


def sleeper(mk, gauge, wood):
    lod, far = mk.lod, mk.lod == 2; L = 1.30; c = gauge / 2 + .036                 # the middle of the rail
    if wood:
        m = "sleeper_wood" if not far else "sleeper_wood_far"
        if far: mk.loft([(-.15, L, .125, 0), (-.004, L, .125, 0)], m, 0); return
        mk.box(-L, L, -.125, .125, -.17, -.004, m, .006 if lod == 0 else 0)
    else:
        m = "concrete" if not far else "concrete_far"; T = -.012
        if far: mk.loft([(-.15, L, .14, 0), (T, L - .02, .11, 0)], m, 0); return
        # a waist in the middle, seats that lean 1:20 towards the track's middle
        xs = [-L, -c - .17, -c + .17, -.42, .42, c - .17, c + .17, L]; tops = [T - .05, T, T - .004, T - .055, T - .055, T - .004, T, T - .05]; w = [.105, .11, .11, .085, .085, .11, .11, .105]; P = []
        for x, z, q in zip(xs, tops, w): P += [(x, -q - .035, -.20), (x, -q, z), (x, q, z), (x, q + .035, -.20)]
        F = []
        for i in range(len(xs) - 1):
            a = 4 * i; F += [(a + 1, a, a + 4, a + 5), (a + 2, a + 1, a + 5, a + 6), (a + 3, a + 2, a + 6, a + 7)]
        n = 4 * (len(xs) - 1); F += [(0, 1, 2, 3), (n + 3, n + 2, n + 1, n)]
        mk.add(P, F, m, closed=False)
    if lod == 0:
        for x in (-c, c): fastening(mk, x, wood)
    else:
        for x in (-c, c): mk.box(x - .15, x + .15, -.05, .05, -.012, .022, "rail_rust", 0)


for _n, _g in (("iberian", 1.668), ("standard", 1.435)):
    for _w, _m in ((False, "concrete"), (True, "timber")):
        def _f(mk, g=_g, w=_w): sleeper(mk, g, w)
        _f.options = dict(stands=False, dirt=0, prune=False); KITS[f"sleeper_{_m}_{_n}"] = _f


# ------------------------------------------------------------------ overhead line: the rail's head is at z = 0 of the arm
@kit
def catenary_mast(mk):
    """7.8 m over the rail: two channels joined by plates, on a concrete block; the track is towards +y"""
    H = 7.8
    if mk.lod == 2: mk.loft([(-.6, .14, .10, 0), (H, .10, .08, 0)], "steel_far", 0); return
    mk.box(-.35, .35, -.35, .35, -.9, -.32, "concrete", .02)
    for s in (-1, 1): mk.bar((s * .13, 0, -.4), (s * .085, 0, H), [(-.05, -.02), (.05, -.02), (.05, .02), (.042, .02), (.042, -.012), (-.042, -.012), (-.042, .02), (-.05, .02)], "steel", (0, s, 0)) if mk.lod == 0 else mk.flat((s * .13, 0, -.4), (s * .085, 0, H), .1, .04, "steel", (0, 1, 0))
    z, k = 0.1, 0
    while z < H - .3:
        x = .13 - .045 * z / H; h = .50
        if mk.lod == 0:
            for y in (-.052, .052): mk.flat((-x, y, z + (h if k % 2 else 0)), (x, y, z + (0 if k % 2 else h)), .05, .006, "steel", (0, 1, 0))
        else:
            mk.flat((-x, 0, z + (h if k % 2 else 0)), (x, 0, z + (0 if k % 2 else h)), .05, .09, "steel", (0, 1, 0))
        z += h; k += 1
    mk.box(-.12, .12, -.06, .06, H - .01, H + .01, "steel", 0)
    if mk.lod == 0:
        for x in (-.24, .24):
            for y in (-.18, .18): mk.bolt(x, y, -.32, .016, .05, "steel")
        mk.plate([(-.09, 2.0), (.09, 2.0), (.09, 2.28), (-.09, 2.28)], .066, .004, "electric") if _has("electric") else None


def _has(cell):
    import pictures
    return cell in getattr(pictures, "CELLS", {})


def insulator(mk, a, b, n=7):
    d = V(b, float) - V(a, float); l = float(math.sqrt((d ** 2).sum())); prof = [(.016, 0)]
    if mk.lod: mk.rod(a, b, .04, "porcelain", 6); return
    for i in range(n):
        z = l * (i + .5) / n; prof += [(.020, z - .018), (.052, z - .006), (.052, z), (.020, z + .012)]
    mk.turned(a, b, prof + [(.016, l)], "porcelain", 12)


@kit
def catenary_arm(mk):
    """cantilever for a wire 3.2 m in front of the mast (origin: middle of the mast at the height of the rail's head): the contact wire at 5.3 m, .2 m to
    this side of the track's middle, the carrying wire at 6.7 m"""
    R = 3.2; m = "steel" if mk.lod < 2 else "steel_far"; n = mk.num(8, 5, 3)
    if mk.lod == 2: mk.rod((0, .1, 5.75), (0, R, 6.72), .04, m, 3); mk.rod((0, .1, 6.75), (0, R - .1, 6.75), .03, m, 3); mk.rod((0, .9, 5.75), (0, R + .2, 5.75), .03, m, 3); return
    insulator(mk, (0, .10, 6.78), (0, .52, 6.78)); insulator(mk, (0, .10, 5.62), (0, .46, 5.77))
    mk.rod((0, .5, 6.78), (0, R + .08, 6.78), .022, m, n)                                  # top tube
    mk.rod((0, .46, 5.77), (0, R, 6.70), .030, m, n)                                       # bracket tube
    mk.rod((0, .95, 5.97), (0, R + .55, 5.86), .024, m, n)                                 # register tube
    mk.rod((0, R + .1, 6.60), (0, R + .45, 5.86), .010, m, 4); mk.rod((0, 1.5, 6.21), (0, 1.5, 5.93), .012, m, 4)
    mk.tube([(0, R + .50, 5.86), (0, R + .50, 5.70), (0, R + .15, 5.40), (0, R - .2, 5.315)], .012, "alu", mk.num(6, 4, 3))   # steady arm
    mk.box(-.02, .02, R - .03, R + .03, 6.66, 6.80, m, 0); mk.box(-.02, .02, R - .22, R - .18, 5.30, 5.34, "brass", 0)
    for z in (6.78, 5.62): mk.box(-.12, .12, .05, .11, z - .05, z + .05, m, 0)


catenary_arm.options = dict(stands=False, dirt=0, prune=False); catenary_mast.options = dict(prune=False)


# ------------------------------------------------------------------ guard rails
@kit
def guard_post(mk):
    """.75 m, a channel section, with the distance piece and the bolt; the beam is in front (+y .1 to .18)"""
    H = .73
    if mk.lod == 2: mk.box(-.03, .03, -.06, .10, -.3, H - .05, "steel_far", 0); return
    P = [(-.03, -.06), (.03, -.06), (.03, -.045), (-.022, -.045), (-.022, .045), (.03, .045), (.03, .06), (-.03, .06)]
    mk.add([(x, y, z) for z in (-.3, H) for x, y in P], [tuple(range(8, 16))] + [(i, (i + 1) % 8, (i + 1) % 8 + 8, i + 8) for i in range(8)], "steel", closed=False)
    mk.box(-.035, .035, .06, .10, .48, .70, "steel", .004 if mk.lod == 0 else 0)
    if mk.lod == 0: mk.turned((0, .10, .595), (0, .122, .595), [(0, 0), (.018, 0), (.018, .012), (.010, .022), (0, .022)], "steel", 8)
