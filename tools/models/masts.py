"""Communication towers and masts, chimneys and water towers (tiler masts). Widths follow halfWidth of tiler/src/masts.cpp, which
puts the warning lamps; other heights are scaled. ..._red: painted in the red and white bands of an obstacle to aircraft."""
from __future__ import annotations

import math

from core import TAU, V

KITS = {}
C = ((1, 1), (-1, 1), (-1, -1), (1, -1))


def kit(f):
    KITS[f.__name__] = f; return f


def both(name, build):
    """the plain model and the one in warning colours"""
    KITS[name] = lambda mk: build(mk, False); KITS[name + "_red"] = lambda mk: build(mk, True)


def paint(red, H, z, plain): return plain if not red else ("red", "white")[min(6, max(0, int(z / H * 7))) % 2]


def bands(red, H, z0, z1):
    """pieces of one colour between two heights"""
    c = [z0] + ([H * i / 7 for i in range(1, 7) if z0 < H * i / 7 - .05 and H * i / 7 + .05 < z1] if red else []) + [z1]; return list(zip(c, c[1:]))


def panel(mk, x, y, z, a, h=2.0, unit=True):
    """sector antenna on its pipe, pointing towards the angle a, with the radio behind it"""
    d, n = (math.cos(a), math.sin(a)), (-math.sin(a), math.cos(a)); at = lambda f, s, zz: (x + d[0] * f + n[0] * s, y + d[1] * f + n[1] * s, z + zz)
    if mk.lod == 2: mk.flat(at(.12, 0, -h / 2), at(.12, 0, h / 2), .30, .14, "radome", (d[0], d[1], 0)); return
    q = mk.sub(); q.loft([(-h / 2, .15, .07, .05), (h / 2, .15, .07, .05)], "radome", 3); mk.put(q, at(.19, 0, 0), a - math.pi / 2); mk.rod(at(0, 0, -h / 2 - .15), at(0, 0, h / 2 + .15), .035, "steel", 8)
    if mk.lod: return
    for zz in (-h * .36, h * .36): mk.flat(at(0, 0, zz), at(.13, 0, zz), .07, .06, "steel")
    if unit:
        q = mk.sub(); q.rbox(.15, .09, -.24, .24, .02, "light_grey", top=.01); [q.box(-.14, .14, -.115, -.09, -.2 + i * .1, -.17 + i * .1, "light_grey", 0) for i in range(5)]; mk.put(q, at(-.16, 0, -h * .12), a + math.pi / 2)
        for s in (-.08, 0, .08): mk.tube([at(.19, s, -h / 2), at(.17, s, -h / 2 - .18), at(-.05, s, -h / 2 - .1), at(-.14, s * .8, -h * .12 - .24)], .011, "cable", 4)


def dish(mk, x, y, z, a, r):
    """microwave dish under its cover"""
    d = V((math.cos(a), math.sin(a), 0), float); p = V((x, y, z), float); mk.turned(p + d * .12, p + d * .75, [(0, 0), (r * .45, .02), (r * .8, r * .22), (r, r * .42), (r * 1.02, r * .42), (r * 1.02, r * .85), (r * .97, r * .88), (0, r * .95)], "radome", 24)
    if mk.lod < 2: mk.rod(p, p + d * .16, .05, "steel", 8); mk.rod(p + V((0, 0, -.35)), p + V((0, 0, .35)), .045, "steel", 8)


def ladder(mk, x, y, z0, z1, x1=None, y1=None):
    x1, y1 = x if x1 is None else x1, y if y1 is None else y1; k = max(1, int((z1 - z0) / .3)); p = lambda z, s: (x + (x1 - x) * (z - z0) / (z1 - z0) + s * .2, y + (y1 - y) * (z - z0) / (z1 - z0), z)
    for s in (-1, 1): mk.flat(p(z0, s), p(z1, s), .012, .05, "steel", (0, 1, 0))
    if mk.lod == 0:
        for i in range(1, k): z = z0 + (z1 - z0) * i / k; mk.rod(p(z, -1), p(z, 1), .010, "steel", 4, caps=False)


def platform(mk, z, inner, outer, n=12, rail=True, m="steel"):
    k = (n, max(6, n // 2), 0)[mk.lod]
    if not k: mk.lathe([(outer, z - .06), (outer, z + .04), (0, z + .04)], 0, 0, m, 8); return
    mk.lathe([(inner, z), (outer, z), (outer, z + .05), (inner, z + .05)], 0, 0, m, k)
    if not rail: return
    P = [(math.cos(i * TAU / k) * (outer - .04), math.sin(i * TAU / k) * (outer - .04)) for i in range(k)]
    for h in (.55, 1.1): mk.tube([(x, y, z + h) for x, y in P], .022, m, 4, closed=True)
    for x, y in P: mk.rod((x, y, z), (x, y, z + 1.1), .02, m, 4, caps=False)


def antennas(mk, w, top, rows, turn, dishes):
    for r in range(rows):
        z = top - 1.6 - 3.4 * r
        for k in range(3):
            a = turn + k * TAU / 3; d, n = (math.cos(a), math.sin(a)), (-math.sin(a), math.cos(a)); f = w + .55
            for zz in (-.65, .65):
                if mk.lod < 2: mk.rod((d[0] * f - n[0] * .95, d[1] * f - n[1] * .95, z + zz), (d[0] * f + n[0] * .95, d[1] * f + n[1] * .95, z + zz), .035, "steel", 6); [mk.rod((d[0] * w * .55 + n[0] * e * .4, d[1] * w * .55 + n[1] * e * .4, z + zz), (d[0] * f + n[0] * e, d[1] * f + n[1] * e, z + zz), .03, "steel", 5) for e in (-.45, .45)]
            for e, h in ((-.75, 2.0), (0, 1.5), (.75, 2.0)): panel(mk, d[0] * f + n[0] * e, d[1] * f + n[1] * e, z, a, h)
    for i, (z, a, r) in enumerate(dishes): dish(mk, math.cos(a) * w, math.sin(a) * w, z, a, r)


def lattice(H):
    def build(mk, red):
        base, tip = max(1.6, .055 * H), max(.45, .010 * H); top = H - min(3.0, H * .08); w = lambda z: base + (tip - base) * z / H / .8 if z < .8 * H else tip; lod = mk.lod
        leg = min(.16, max(.06, .0022 * H)) * 1.7; br = leg * .55; zs = [0.0]
        while zs[-1] < top - .4: z = zs[-1]; zs.append(min(top, z + max(1.4, (1.8, 1.8, 3.4)[lod] * w(z))))
        plain = "steel" if lod < 2 else "steel_far"; at = lambda k, z, o=0.0: V((C[k % 4][0] * (w(z) - o), C[k % 4][1] * (w(z) - o), z), float)
        t = .12 if lod == 0 else .2
        for k in range(4):
            p = at(k, 0); mk.rbox(.45, .45, -1.6, .25, .05, "concrete" if lod < 2 else "concrete_far", float(p[0]), float(p[1]), top=.03)
            for z0, z1 in ((0, .8 * H), (.8 * H, top)):
                for a, b in bands(red, H, z0, z1): mk.angle(at(k, a), at(k, b), leg if z0 == 0 else leg * .75, leg * t, paint(red, H, (a + b) / 2, plain), (-C[k][0], 0, 0), C[k][0] * C[k][1])
        for i, (z0, z1) in enumerate(zip(zs, zs[1:])):
            m = paint(red, H, (z0 + z1) / 2, plain)
            for k in range(4):
                o = (C[k][0] + C[(k + 1) % 4][0], C[k][1] + C[(k + 1) % 4][1], 0); q = lambda a, z: at(a, z, .012)
                mk.angle(q(k, z0), q(k + 1, z1), br, br * t, m, o)
                if lod < 2 or i % 2 == 0: mk.angle(q(k + 1, z0), q(k, z1), br, br * t, m, o, -1)
                if lod < 2: mk.angle(q(k, z1), q(k + 1, z1), br, br * t, m)
        if lod < 2:
            ladder(mk, 0, base * .25, .3, top - .4, 0, tip * .3); mk.flat((.35 * base * .5, -.1, .3), (tip * .3, -.05, top - 2), .30, .06, "cable", (0, 1, 0))          # cables
        rows = 2 if H > 32 else 1; antennas(mk, tip * 1.3, top, rows, .5, [(z, a, r) for z, a, r in ((top - 1.8 - 3.4 * rows, 2.2, .6), (top - 3.9 - 3.4 * rows, 4.4, .45), (top - 6.6 - 3.4 * rows, 1.2, .9 if H > 60 else .3)) if z > .4 * H])
        if H > 40: platform(mk, top - 3.4 * rows - 1.0, tip * .2, tip + 1.0, 12)
        mk.rod((0, 0, top - .4), (0, 0, H), .035, "steel", 6, .012); mk.box(-tip * .9, tip * .9, -tip * .9, tip * .9, top - .02, top + .02, "steel" if lod < 2 else "steel_far", 0)
        q = mk.sub(); s = min(1.0, base * .42); q.rbox(s, s * .62, -.8, .12, .02, "concrete"); q.rbox(s * .92, s * .5, .12, 2.1, .03, "light_grey", top=.02)                       # equipment between the legs
        if lod == 0:
            for x in (-.45, .45): q.box(s * x - s * .4, s * x + s * .4, s * .5, s * .5 + .02, .3, 2.0, "light_grey", .006); [q.box(s * x - s * .28, s * x + s * .28, s * .52, s * .53, z, z + .03, "anthracite", 0) for z in (1.45, 1.52, 1.59, 1.66)]
        mk.put(q)
    return build


both("mast_lattice_25", lattice(25.0)); both("mast_lattice_42", lattice(42.0)); both("mast_lattice_75", lattice(75.0))


def guyed(mk, red):
    """60 m, held by three times two guys"""
    H, w, lod = 60.0, .32, mk.lod; top = H - 3.0; plain = "steel" if lod < 2 else "steel_far"; T = [(w * 1.25 * math.cos(i * TAU / 3), w * 1.25 * math.sin(i * TAU / 3)) for i in range(3)]
    mk.rbox(.45, .45, -1.0, .2, .04, "concrete" if lod < 2 else "concrete_far"); mk.lathe([(.05, .2), (w, .75), (w * .8, .8)], 0, 0, "steel", 8); step = (.9, 1.3, 5.0)[lod]
    for a, b in bands(red, H, .8, top):
        for x, y in T: mk.rod((x, y, a), (x, y, b), .035 if lod < 2 else .05, paint(red, H, (a + b) / 2, plain), (8, 8, 3)[lod], caps=False)
    n = round((top - .8) / step)
    for i in range(n):
        z0, z1 = .8 + (top - .8) * i / n, .8 + (top - .8) * (i + 1) / n
        for k in range(3): p, q = (T[k], T[(k + 1) % 3])[::1 if i % 2 else -1]; mk.rod((*p, z0), (*q, z1), .014 if lod < 2 else .03, paint(red, H, (z0 + z1) / 2, plain), 4, caps=False)
    for k in range(3):
        a = k * TAU / 3; reach = H * .32; e = (math.cos(a) * reach, math.sin(a) * reach); mk.rbox(.5, .5, -1.0, .35, .06, "concrete" if lod < 2 else "concrete_far", *e)
        for f in (.33, .63, .93):
            p, q = (math.cos(a) * w, math.sin(a) * w, top * f), (*e, .45); mk.rod(p, q, (.010, .012, .02)[lod], "steel", (5, 3, 3)[lod], caps=False)
            if lod == 0:
                for t in (.35, .7): c = V(p, float) * t + V(q, float) * (1 - t); mk.turned(c, c + (V(p, float) - V(q, float)) / math.dist(p, q) * .3, [(0, 0), (.05, .03), (.05, .27), (0, .3)], "porcelain", 8)
    antennas(mk, w, top, 1, .5, [(top - 6.0, 2.2, .45), (top - 9.0, 4.4, .35)]); mk.rod((0, 0, top - .3), (0, 0, H), .035, "steel", 6, .012)
    q = mk.sub(); q.rbox(1.1, .6, -.6, .1, .02, "concrete"); q.rbox(1.0, .5, .1, 2.0, .03, "light_grey", top=.02); mk.put(q, (1.9, 1.9, 0))


both("mast_guyed", guyed)


def pole(mk, red):
    """tube of 28 m"""
    H, lod = 28.0, mk.lod; top = H - .08 * H; r = lambda z: .364 * (1 - .55 * z / H); n = (20, 10, 6)[lod]
    mk.rbox(1.0, 1.0, -1.2, .15, .05, "concrete" if lod < 2 else "concrete_far", top=.03); mk.lathe([(.62, .15), (.62, .19), (r(0), .19)], 0, 0, "steel", n)
    for a, b in bands(red, H, .15, top): mk.lathe([(r(a), a), (r(b), b)], 0, 0, paint(red, H, (a + b) / 2, "steel"), n)
    mk.lathe([(r(top), top), (.06, top + .02), (.012, H)], 0, 0, "steel", max(6, n // 2)); antennas(mk, r(top), top, 1, .5, [(top - 5.4, 2.2, .35)])
    if lod: return
    for i in range(10): mk.bolt(math.cos(i * TAU / 10) * .54, math.sin(i * TAU / 10) * .54, .19, .035, .05)
    for i in range(int((top - 4) / .35)): z = 3 + i * .35; s = 1 if i % 2 else -1; mk.rod((0, -r(z) + .01, z), (s * .09, -r(z) - .16, z), .009, "steel", 4, caps=False)
    mk.box(-.2, .2, r(1) - .01, r(1) + .01, .7, 1.4, "light_grey", .01); q = mk.sub(); q.rbox(.8, .42, -.5, .1, .02, "concrete"); q.rbox(.72, .36, .1, 1.75, .03, "light_grey", top=.02); mk.put(q, (0, 1.7, 0))


both("mast_pole", pole)


def tv(mk, red):
    """concrete tower of 110 m with platforms and an antenna on top"""
    H, lod = 110.0, mk.lod; n = (36, 18, 8)[lod]; base, shaft = 6.05, 78.0; r = lambda z: base * (1 - z / shaft) ** 1.6 * .55 + 2.0 + .4 * (1 - z / shaft); m = "concrete" if lod < 2 else "concrete_far"
    Z = [-2, 0] + [shaft * i / 8 for i in range(1, 9)] if lod < 2 else [-2, 0, 20, shaft]; mk.lathe([(r(max(z, 0)), z) for z in Z], 0, 0, m, n)
    mk.lathe([(r(60), 60), (6.2, 63), (6.6, 63.4), (6.6, 64), (6.1, 64.1), (6.1, 66.4), (6.6, 66.5), (6.6, 67), (2.1, 67.1)], 0, 0, m, n)                  # the pod, with a band of windows
    if lod < 2: mk.lathe([(6.13, 64.3), (6.13, 66.2)], 0, 0, "glass", n)
    if lod == 0: [mk.box(6.10, 6.2, -.05, .05, 64.1, 66.4, "light_grey", 0) if 0 else mk.flat((math.cos(i * TAU / 24) * 6.15, math.sin(i * TAU / 24) * 6.15, 64.1), (math.cos(i * TAU / 24) * 6.15, math.sin(i * TAU / 24) * 6.15, 66.4), .10, .06, "light_grey", (math.cos(i * TAU / 24), math.sin(i * TAU / 24), 0)) for i in range(24)]
    for z in (70.0, 74.0): platform(mk, z, 1.9, 4.2, 20)
    platform(mk, 67.1, 1.9, 6.4, 24)
    for z in (71.2, 75.2):
        for i in range(5): a = i * TAU / 5 + z; dish(mk, math.cos(a) * 3.3, math.sin(a) * 3.3, z, a, (.6, .9, .45, 1.2, .6)[i])
    for a, b in ((78, 86), (86, 94), (94, 102), (102, 107)):
        k = {78: 1.0, 86: .7, 94: .45, 102: .2}[a]; mk.lathe([(k, a), (k, b)], 0, 0, ("red", "white")[(a // 8) % 2] if red else "white", (20, 10, 6)[lod])
        if lod == 0 and k > .3: [mk.box(-.25, .25, k, k + .22, z, z + .9, "radome", .02) if s == 0 else mk.put(_antenna(mk, k, z), yaw=s * math.pi / 2) for z in (a + 1, a + 2.4, a + 3.8, a + 5.2) for s in range(4)]
    mk.rod((0, 0, 107), (0, 0, H), .06, "steel", 6, .02)
    if lod < 2: mk.box(-.6, .6, r(1) - .35, r(1) + .1, 0, 2.3, "light_grey", .02)


def _antenna(mk, k, z): q = mk.sub(); q.box(-.25, .25, k, k + .22, z, z + .9, "radome", .02); return q


both("tower_concrete", tv)


def chimney(H, brick):
    def build(mk, red):
        lod = mk.lod; n = (36, 18, 8)[lod]; r0 = max(1.0, .045 * H); r = lambda z: r0 * (1 - .35 * z / H); m = "brick" if brick else "concrete" if lod < 2 else "concrete_far"
        if brick: mk.loft([(-1.2, r0 * 1.35, r0 * 1.35, .02), (3.2, r0 * 1.35, r0 * 1.35, .02), (3.5, r0 * 1.42, r0 * 1.42, .02), (3.75, r0 * 1.1, r0 * 1.1, .02)], "brick", 0)
        else: mk.lathe([(r0 * 1.25, -1.2), (r0 * 1.25, .35), (r0, .4)], 0, 0, m, n)
        for a, b in bands(red, H, -.5 if not red else .0, H - .9): mk.lathe([(r(max(a, 0)), a), (r(b), b)], 0, 0, paint(red, H, (a + b) / 2, m), n)
        rim = H - .9; e = r(H); mk.lathe([(r(rim), rim)] + ([(e + .10, rim + .1), (e + .10, rim + .28), (e + .22, rim + .36), (e + .22, rim + .62), (e + .10, rim + .7)] if brick else [(e + .14, rim + .08), (e + .14, H - .1)]) + [(e + .10, H), (e - .28, H)], 0, 0, "red" if red else m, n)
        mk.lathe([(e - .28, H), (e - .34, H - 2.2), (e * .6, H - 2.2)] if lod < 2 else [(e - .28, H), (e * .6, H - .3)], 0, 0, "soot", n)
        z = H - (2.2 if lod < 2 else .3); mk.lathe([(e * .6, z), (0, z + .002)], 0, 0, "flue", 8)              # what smokes: as wide as its plume begins
        if lod < 2:
            if brick: [mk.lathe([(r(z) + .002, z - .05), (r(z) + .018, z - .05), (r(z) + .018, z + .05), (r(z) + .002, z + .05)], 0, 0, "iron", n) for z in [H * f for f in (.25, .4, .55, .7, .85)]]
            else: [platform(mk, z, r(z), r(z) + 1.0, 18) for z in ((H - 3.2,) if H < 60 else (H * .5, H - 4))]
            ladder(mk, 0, -r(3) - .22, 3.0, H - .3, 0, -r(H) - .28)
        if lod == 0:
            z = 3.0
            while z < H - 1.5: mk.flat((0, -r(z) + .02, z), (0, -r(z) - .22, z), .04, .012, "steel"); z += 2.6
            z = 5.0
            while z < H - 1.5:                                             # cage of the ladder
                y = -r(z) - .25; mk.tube([(-.32, y + .0, z), (-.34, y - .35, z), (0, y - .62, z), (.34, y - .35, z), (.32, y, z)], .012, "steel", 4); z += 1.5
        mk.box(-.45, .45, r0 * (1.33 if brick else .95), r0 * (1.36 if brick else 1.02) + .03, .1, 2.0, "iron", .01)
    return build


KITS["chimney_brick"] = lambda mk: chimney(35.0, True)(mk, False)
both("chimney_concrete", chimney(45.0, False)); both("chimney_tall", chimney(130.0, False))


@kit
def water_tower(mk):
    """26 m: a shaft and a bowl of concrete"""
    H, lod = 26.0, mk.lod; n = (48, 20, 10)[lod]; r, tank, h = 1.82, 4.42, 5.2; m = "concrete" if lod < 2 else "concrete_far"
    mk.lathe([(r + .5, -1.2), (r + .5, .3), (r, .35), (r, H - h * 1.7)] + [(r + (tank - r) * (1 - math.cos(t * math.pi / 2)) ** .8, H - h * 1.7 + h * .7 * math.sin(t * math.pi / 2) ** 1.2) for t in ((.25, .5, .75, 1) if lod < 2 else (1,))]
             + [(tank, H - .75), (tank + .15, H - .7), (tank + .15, H - .5), (tank * .5, H - .1), (.6, H), (0, H)], 0, 0, m, n)
    if lod == 2: return
    for i in range(16): a = i * TAU / 16; d = (math.cos(a), math.sin(a)); mk.flat((d[0] * (tank + .04), d[1] * (tank + .04), H - h + .1), (d[0] * (tank + .04), d[1] * (tank + .04), H - .75), .22, .16, "concrete_dark", (*d, 0))
    mk.box(-.5, .5, r - .08, r + .06, .3, 2.4, "machine_green", .01); platform(mk, H - .45, tank - .3, tank - .1, 24); mk.lathe([(.45, H), (.45, H + .5), (.5, H + .55), (0, H + .65)], 1.0, 0, "light_grey", 12)
    for z in (6, 10, 14): mk.box(-.3, .3, r - .05, r + .03, z, z + 1.0, "glass", .01)
    ladder(mk, 0, -tank - .25, H - h - .3, H - .3)


@kit
def water_tower_frame(mk):
    """26 m: a round tank on eight legs with rings of beams"""
    H, lod = 26.0, mk.lod; n = (40, 20, 8)[lod]; tank, z0 = 3.9, 20.4; m = "concrete" if lod < 2 else "concrete_far"; k = 8
    mk.lathe([(0, z0 - .6), (tank - .3, z0 - .3), (tank + .2, z0 - .3), (tank + .2, z0), (tank, z0 + .05), (tank, H - 1.4), (tank + .22, H - 1.35), (tank + .22, H - 1.15), (tank * .5, H - .35), (.5, H - .1), (0, H)], 0, 0, m, n)
    P = lambda i, z: (math.cos(i * TAU / k) * (3.9 - .5 * z / z0), math.sin(i * TAU / k) * (3.9 - .5 * z / z0), z)
    mk.lathe([(4.6, -1.2), (4.6, .25), (3.2, .25)], 0, 0, m, k)
    for i in range(k):
        mk.flat(P(i, .2), P(i, z0 - .3), .45, .45, m, (math.cos(i * TAU / k), math.sin(i * TAU / k), 0))
        for z in (6.8, 13.4) if lod < 2 else (10,): mk.flat(P(i, z), P(i + 1, z), .3, .45, m)
    mk.lathe([(.55, 0), (.55, z0 - .5)], 0, 0, m, (14, 8, 5)[lod])
    if lod < 2: ladder(mk, 0, -4.35, 2.5, H - 1.2, 0, -tank - .4); platform(mk, z0 - .05, tank + .1, tank + 1.0, 24)


for _f in KITS.values(): _f.options = dict(prune=False)
