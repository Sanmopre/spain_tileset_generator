"""Overhead power lines: lattice towers, poles, strings of insulators and what hangs on the wires. The tiler (power.cpp) puts them
together: the arms and wires are where power::layout says, for the heights H given here; other heights are scaled.
x is across the line, y along it. The tiler's left of travel is -x here."""
from __future__ import annotations

import math

from core import TAU, V

KITS = {}


def kit(f):
    KITS[f.__name__] = f; return f


def lattice(mk, H, circuits, hv):
    lod = mk.lod; bw, tw = (.11 if hv else .10) * H, .032 * H; a = (.19 if hv else .17) * H
    arms = [(.60 * H, a, a), (.73 * H, 1.15 * a, 1.15 * a), (.86 * H, a, a)] if circuits == 2 else [(.72 * H, a, a), (.86 * H, .6 * a, 0)]
    top = arms[-1][0] + 1.0; zw = arms[0][0] - 2.0; w = lambda z: bw + (tw - bw) * z / zw if z < zw else tw
    leg, br, thin = (.20, .09, .06) if hv else (.12, .06, .045); steel = "steel" if lod < 2 else "steel_far"
    L = lambda p, q, s, up=(0, 0, 1), f=1: mk.angle(p, q, s, s * .12 if lod == 0 else s * .2, steel, up, f)
    depth = lambda r: min(2.6, max(1.0, .12 * r))
    zs = [0.0]
    while zs[-1] < zw - 1.0:
        n = zs[-1] + max(1.7, (1.75, 1.75, 2.6)[lod] * w(zs[-1])); zs.append(n if n < zw - 1.2 else zw)
    for z, l, r in arms: zs += [z, z + depth(max(l, r))]
    zs.append(top); zs = sorted(zs); lv = [zs[0]]
    for z in zs[1:]:
        if z <= top + 1e-6 and z - lv[-1] > .7: lv.append(z)
    if lv[-1] < top: lv[-1] = top
    C = ((1, 1), (-1, 1), (-1, -1), (1, -1)); at = lambda k, z: V((C[k % 4][0] * w(z), C[k % 4][1] * w(z), z), float)
    leg_at = at; at = lambda k, z: V((C[k % 4][0] * (w(z) - .022), C[k % 4][1] * (w(z) - .022), z), float)        # (braces behind the legs' faces)
    for k in range(4):                                                      # legs in long pieces, on concrete feet
        for z0, z1 in ((0, zw), (zw, top)): L(leg_at(k, z0), leg_at(k, z1), leg if z0 == 0 else leg * .8, (-C[k][0], 0, 0), C[k][0] * C[k][1])
        p = at(k, 0); mk.rbox(leg * 2.2, leg * 2.2, -2.5, .32, .05, "concrete" if lod < 2 else "concrete_far", float(p[0]), float(p[1]), top=.04)
    for i, (z0, z1) in enumerate(zip(lv, lv[1:])):
        big = z1 <= zw + .01 and z1 - z0 > 2.4
        for k in range(4):
            out = V((C[k][0] + C[(k + 1) % 4][0], C[k][1] + C[(k + 1) % 4][1], 0), float) / 2; p, q, r, s = at(k, z0), at(k + 1, z0), at(k, z1), at(k + 1, z1)
            if big or (lod == 0 and hv):
                L(p, s, br, out); L(q, r, br, out, -1)
                if lod == 0 and big:                                         # thin struts that hold the legs
                    t = w(z0) / (w(z0) + w(z1)); m = p + (s - p) * t
                    for e, f, g in ((p, r, s), (q, s, r)):
                        h = e + (f - e) * (t * .5); L(e + (m - e) * .5, h, thin, out); L(h, e + (m - e) * .5 + V((0, 0, .02)), thin, out)
                        h = e + (f - e) * (t + (1 - t) * .5); L(m + (g * 0 + f - m) * .5, h, thin, out)
            else: L(*((p, s) if i % 2 else (q, r)), br, out)
            if lod < 2 or z1 >= zw - .01 and i % 2: L(r, s, br, (0, 0, 1))
        if lod == 0 and z1 in (zw, *[z for z, _, _ in arms]): L(at(0, z1), at(2, z1), thin); L(at(1, z1), at(3, z1), thin)
    for k in range(4): L(at(k, top), (0, 0, H), br * 1.3, (-C[k][0], 0, 0))
    if lod < 2:
        for f in (.35, .68):
            for k in range(4): p = at(k, top) * (1 - f) + V((0, 0, H)) * f; q = at(k + 1, top) * (1 - f) + V((0, 0, H)) * f; L(p, q, thin)
    for z, left, right in arms:
        for side, r in ((-1, left), (1, right)):
            if r <= 0: continue
            d = depth(r); tip = V((side * r, 0, z), float); n = max(2, round((r - w(z)) / (1.15 if hv else 1.0))) if lod == 0 else (3 if lod == 1 else 0)
            for y in (-1, 1):
                lo, hi = V((side * w(z), y * w(z), z), float), V((side * w(z + d), y * w(z + d), z + d), float); e = tip + V((0, y * .06, 0))
                L(lo, e, br * 1.25, (0, 0, 1), side * y); L(hi, e + V((0, 0, .12)), br * 1.1, (0, 0, 1), side * y)
                for i in range(n):                                          # side face, zigzag
                    f, g = i / n, (i + 1) / n; L(lo + (e - lo) * f, hi + (e - hi) * min(g, .97), thin, (0, y, 0))
                    if lod == 0 and i: L(lo + (e - lo) * f, hi + (e - hi) * f, thin, (0, y, 0))
            for i in range(n):                                              # under face
                f, g = i / n, min((i + 1) / n, .97); p = V((side * w(z), w(z), z), float); q = V((side * w(z), -w(z), z), float)
                if i % 2: p, q = q, p
                L(p + (tip - p) * f, q + (tip - q) * g, thin)
            if lod < 2: mk.flat(tip + V((0, -.16, .0)), tip + V((0, .16, .0)), .14, .16, "steel"); mk.flat(tip + V((0, 0, .06)), tip + V((0, 0, -.12)), .10, .02, "steel", (0, 1, 0))
    if lod < 2:                                                             # peak: clamp of the earth wire; sign, number, steps
        mk.flat((0, -.12, H - .02), (0, .12, H - .02), .06, .10, "steel"); p = (at(0, 2.6) + at(1, 2.6)) / 2; y = float(p[1]) + .05; tri = [(-.21, 2.45), (.21, 2.45), (0, 2.82)]; mk.plate(tri, y, .004, "electric") if HAS("electric") else None
        for z in (2.45, 2.80): mk.flat((-w(z), float(at(0, z)[1]), z), (w(z), float(at(0, z)[1]), z), .05, .012, "steel", (0, 0, 1))
    if lod == 0:
        for i in range(int((top - 3) / .42)):
            z = 3 + i * .42; p = at(2, z); mk.rod(p, p + V((-.17 if i % 2 else 0, 0 if i % 2 else -.17, 0)), .011, "steel", 4)


def HAS(cell):
    import pictures
    return cell in pictures.CELLS


@kit
def tower_hv_1(mk): lattice(mk, 36.0, 1, True)
@kit
def tower_hv_2(mk): lattice(mk, 36.0, 2, True)
@kit
def tower_mv_1(mk): lattice(mk, 22.0, 1, False)
@kit
def tower_mv_2(mk): lattice(mk, 22.0, 2, False)


for _k in KITS.values(): _k.options = dict(prune=False)


def string(mk, length, discs, r, strain):
    """cap and pin insulators of glass; origin at the wire, up to the arm"""
    lod = mk.lod; z0, z1 = (.34, length - .22) if not strain else (.42, length - .16); s = (z1 - z0) / discs
    if lod == 2: mk.lathe([(.02, 0), (r * .62, z0), (r * .62, z1), (.02, length)], 0, 0, "glass_insulator", 5); return
    mk.rod((0, 0, z1 - .02), (0, 0, length), .016, "steel", 6); mk.rod((0, 0, .10), (0, 0, z0 + .02), .016, "steel", 6)
    if lod == 1: mk.lathe([(.03, z0)] + [p for i in range(discs // 2) for p in ((r, z0 + (2 * i + .5) * s), (r * .35, z0 + (2 * i + 1.6) * s))] + [(.03, z1)], 0, 0, "glass_insulator", 10)
    else:
        for i in range(discs):
            z = z0 + i * s; mk.lathe([(.022, z + .02 * s), (r * .45, z + .02 * s), (r, z + .12 * s), (r * .97, z + .24 * s), (r * .36, z + .56 * s)], 0, 0, "glass_insulator", 12)
            mk.lathe([(r * .36, z + .52 * s), (r * .34, z + .84 * s), (.012, z + .95 * s), (.012, z + 1.04 * s)], 0, 0, "steel_dark", 8)
    if strain: mk.lathe([(.018, -.30), (.030, -.26), (.034, .14), (.02, .20)], 0, 0, "alu", 10); mk.flat((0, 0, .1), (0, 0, z0), .012, .07, "steel", (0, 1, 0))
    else:                                                                  # suspension clamp: a boat around the wire, on armour rods
        mk.tube([(0, -.62, .0), (0, 0, .0), (0, .62, .0)], .030, "alu", 8); mk.loft([(-.055, .035, .07, .02), (-.02, .05, .15, .02), (.05, .045, .12, .02)], "steel", 2)
        for x in (-.055, .055): mk.flat((x, 0, -.01), (x * .3, 0, .13), .045, .010, "steel", (0, 1, 0))
        if length > 2: ring(mk, .20, .18)


def ring(mk, z, r):
    n = mk.num(16, 8); mk.tube([(r * 1.5 * math.cos(i * TAU / n), r * math.sin(i * TAU / n), z) for i in range(n)], .014, "alu", mk.num(6, 3), closed=True)


@kit
def string_hv(mk): string(mk, 2.7, 15, .135, False)
@kit
def strain_hv(mk): string(mk, 2.7, 15, .135, True)
@kit
def string_mv(mk): string(mk, 1.4, 6, .127, False)
@kit
def strain_mv(mk): string(mk, 1.4, 6, .127, True)


@kit
def wire_damper(mk):
    """Stockbridge damper under the wire (origin on the wire, which runs along y)"""
    if mk.lod == 2: mk.box(-.02, .02, -.18, .18, -.10, -.05, "steel_dark", 0); return
    mk.flat((0, 0, .02), (0, 0, -.09), .03, .05, "alu", (0, 1, 0)); mk.rod((0, -.2, -.09), (0, .2, -.09), .006, "steel", 4)
    for s in (-1, 1): mk.turned((0, s * .12, -.09), (0, s * .24, -.09), [(0, 0), (.028, .01), (.030, .09), (.018, .12), (0, .12)], "steel_dark", 8)


@kit
def wire_spacer(mk):
    """keeps the two wires of a phase 40 cm apart"""
    if mk.lod == 2: mk.box(-.2, .2, -.015, .015, -.02, .02, "alu", 0); return
    mk.flat((-.17, 0, 0), (.17, 0, 0), .035, .05, "alu")
    for x in (-.2, .2): mk.turned((x, -.05, 0), (x, .05, 0), [(0, 0), (.036, .0), (.036, .1), (0, .1)], "alu", 8)


@kit
def wire_ball(mk):
    """warning ball for pilots, 60 cm"""
    n = mk.num(24, 12, 7); m = mk.num(12, 7, 5); mk.lathe([(.3 * math.sin(math.pi * i / m), -.3 * math.cos(math.pi * i / m)) for i in range(m + 1)], 0, 0, "orange", n)
    if mk.lod == 0: mk.lathe([(.302, -.012), (.312, -.012), (.312, .012), (.302, .012)], 0, 0, "orange", n); mk.turned((0, -.36, 0), (0, .36, 0), [(0, 0), (.035, 0), (.035, .72), (0, .72)], "alu", 8)


@kit
def pole_concrete(mk):
    """12 m, hollow panels on two sides as Spanish poles have them"""
    H = 12.0; m = "concrete" if mk.lod < 2 else "concrete_far"; wx = lambda z: .20 - .09 * z / H; wy = lambda z: .15 - .06 * z / H
    if mk.lod == 2: mk.loft([(-.3, wx(0), wy(0), 0), (H, wx(H), wy(H), 0)], m, 0); return
    mk.loft([(-.3, wx(0), wy(0), .02), (H - .03, wx(H), wy(H), .02), (H, wx(H) - .02, wy(H) - .02, .02)], m, 1); z = 1.6
    while z < H - 1.6:                                                     # sunk panels
        h, i = 1.05, wx(z + 1.05) * .52
        for s in (-1, 1):
            y = lambda q: s * (wy(q) + .002); P = [(-i, z), (i, z), (i, z + h), (-i, z + h)]; P = P if s < 0 else P[::-1]; mk.add([(x, y(q), q) for x, q in P], [(0, 1, 2, 3)], "concrete_dark", closed=False)
        z += 1.45
    if mk.lod == 0:
        for z in range(3, 11): mk.rod((-wx(z) - .13, 0, z + .3), (wx(z) + .13, 0, z + .3), .009, "steel", 4)
        mk.flat((wx(2) * .0, wy(1.2) + .01, .0), (0, wy(2.6) + .01, 2.6), .03, .008, "steel", (0, 1, 0))
        if HAS("electric"): mk.plate([(-.1, 2.1), (.1, 2.1), (0, 2.28)], wy(2.2) + .008, .004, "electric")


@kit
def pole_concrete_head(mk):
    """cross-arm with two pin insulators and a third on top; origin 1 m below the pole's top"""
    if mk.lod == 2: mk.flat((-1.2, 0, .43), (1.2, 0, .43), .07, .07, "steel_far"); [mk.rod((x, 0, z), (x, 0, z + .4), .06, "porcelain", 4) for x, z in ((-1.1, .45), (1.1, .45), (0, .95))]; return
    for y in (-.13, .13): mk.angle((-1.22, y, .40), (1.22, y, .40), .07, .007, "steel", (0, 0, 1), 1 if y > 0 else -1)
    for x in (-1.1, -.16, .16, 1.1): mk.flat((x, -.14, .475), (x, .14, .475), .06, .008, "steel")
    for s in (-1, 1): mk.flat((s * .75, .15, .40), (s * .10, .13, -.15), .035, .007, "steel", (0, 1, 0)); mk.flat((s * .75, -.15, .40), (s * .10, -.13, -.15), .035, .007, "steel", (0, 1, 0))
    mk.box(-.13, .13, -.11, .11, 1.0, 1.03, "steel", .004)
    for x, z in ((-1.1, .48), (1.1, .48), (0, 1.03)):
        top = .85 if x else 1.35; k = (top - z) / .37; mk.rod((x, 0, z - .08), (x, 0, z + .12), .012, "steel", 6)
        mk.lathe([(.03, z + .06 * k), (.075, z + .05 * k), (.085, z + .09 * k), (.045, z + .15 * k), (.072, z + .16 * k), (.078, z + .20 * k), (.04, z + .25 * k), (.058, z + .27 * k), (.058, z + .31 * k), (.036, z + .335 * k), (.045, top - .02), (.03, top), (0, top)], 0, 0, "porcelain", 14, z=0) if x == 0 else \
            put_lathe(mk, x, z, k, top)


def put_lathe(mk, x, z, k, top):
    mk.lathe([(.03, z + .06 * k), (.075, z + .05 * k), (.085, z + .09 * k), (.045, z + .15 * k), (.072, z + .16 * k), (.078, z + .20 * k), (.04, z + .25 * k), (.058, z + .27 * k), (.058, z + .31 * k), (.036, z + .335 * k), (.045, top - .02), (.03, top), (0, top)], x, 0, "porcelain", 14)


@kit
def pole_timber(mk):
    H = 8.0; mk.lathe([(.125, -.3), (.12, 0), (.085, H - .02), (.07, H), (0, H + .03)], 0, 0, "pole_wood", mk.num(14, 7, 4))
    if mk.lod == 0:
        for z in (1.9, 2.0): mk.lathe([(.119, z), (.121, z), (.121, z + .02), (.119, z + .02)], 0, 0, "steel", 14)
        mk.box(-.05, .05, .11, .118, 1.62, 1.72, "alu", .002)


@kit
def pole_timber_head(mk):
    """hook and clamp of the twisted cable, .25 m to the left; origin .5 m below the top"""
    if mk.lod == 2: mk.rod((-.04, 0, 0), (-.25, 0, .02), .015, "steel_far", 3); return
    mk.rod((.12, 0, .10), (-.24, 0, .10), .008, "steel", 6); mk.rod((-.24, 0, .10), (-.25, 0, .03), .008, "steel", 6); mk.loft([(-.04, .022, .07, .01), (.035, .018, .05, .01)], "p_black", 1, ) if 0 else mk.box(-.272, -.228, -.07, .07, -.045, .04, "p_black", .01)


for _k, _f in KITS.items():
    if _k.startswith(("wire", "str")) or _k.endswith("head"): _f.options = dict(stands=False, dirt=0)      # they hang
