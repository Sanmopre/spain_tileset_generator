"""Wind turbines, solar tables and what stands in substations (tiler energy). Front +y."""
from __future__ import annotations

import math

from core import TAU, V
from power import put_lathe, string

KITS = {}


def kit(f):
    KITS[f.__name__] = f; return f


@kit
def turbine_tower(mk):
    """78 m, for a hub at 80 m; the nacelle stands on it"""
    n = (40, 18, 8)[mk.lod]; H = 78.0; r = lambda z: 1.95 - .75 * z / H; Z = (-1, 0, 26, 52, H) if mk.lod == 2 else (-1.0, 0, 13, 26, 39, 52, 65, H)
    mk.lathe([(r(max(z, 0)), z) for z in Z], 0, 0, "turbine_white", n)
    mk.lathe([(2.6, -1.0), (2.6, .12), (2.52, .2), (1.95, .2)], 0, 0, "concrete" if mk.lod < 2 else "concrete_far", n)
    if mk.lod == 2: return
    for z in (26, 52): mk.lathe([(r(z), z - .06), (r(z) + .025, z - .05), (r(z) + .025, z + .05), (r(z), z + .06)], 0, 0, "light_grey", n)
    y = r(2) - .03; mk.loft([(1.55, .48, .10, .06, 0, y), (3.65, .48, .10, .06, 0, y)], "light_grey", 2); mk.loft([(1.62, .40, .10, .04, 0, y + .03), (3.58, .40, .10, .04, 0, y + .03)], "white", 2)         # door, platform, stairs
    if mk.lod: return
    mk.box(-.30, -.27, y + .13, y + .17, 2.4, 2.7, "steel", .003); mk.box(-.22, .22, y + .13, y + .135, 3.05, 3.3, "yellow", .001)
    mk.box(-.75, .75, y, y + 1.1, 1.44, 1.5, "steel", .004)
    for i in range(7): mk.box(-.5, .5, y + 1.1 + i * .27, y + 1.36 + i * .27, 1.26 - i * .2, 1.29 - i * .2, "steel", .003)
    for x in (-.52, .52):
        mk.flat((x, y + 1.1, 1.42), (x, y + 2.95, .05), .03, .16, "steel"); mk.tube([(x * 1.42, y + .02, 2.5), (x * 1.42, y + 1.08, 2.5), (x, y + 1.12, 2.5), (x, y + 2.95, 1.13), (x, y + 2.95, .05)], .021, "steel", 6)
        mk.rod((x * 1.42, y + 1.05, 1.5), (x * 1.42, y + 1.05, 2.5), .02, "steel", 6); mk.rod((x * 1.42, y + .1, 1.95), (x * 1.42, y + 1.05, 1.95), .014, "steel", 6)
        for a in (.35, 1.45): mk.rod((x, y + a + 1.1, 1.42 - a * .74), (x, y + a + 1.1, 2.47 - a * .74), .016, "steel", 6)


@kit
def turbine_nacelle(mk):
    """origin at the tower's top, 2 m below the shaft; rotor of 90 m"""
    lod = mk.lod; n = (28, 14, 8)[lod]; ring = lambda y, hx, z0, z1, r: (y, hx, z0, z1, r)
    S = [ring(-7.9, 1.25, .75, 3.35, .5), ring(-7.6, 1.6, .45, 3.7, .6), ring(-3, 1.9, .05, 3.95, .55), ring(1.6, 1.9, .05, 3.95, .55), ring(2.5, 1.6, .4, 3.65, .9), ring(2.75, 1.35, .7, 3.3, 1.2)]
    k = (3, 1, 0)[lod]; vs, m = [], 4 * (k + 1)
    for y, hx, z0, z1, r in S:
        cz, hz = (z0 + z1) / 2, (z1 - z0) / 2; r = min(r, hx, hz)
        for q, (sx, sz) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
            for i in range(k + 1):
                a = (q + (i / k if k else .5)) * math.pi / 2; c, s = (math.cos(a), math.sin(a)) if k else (sx * .8, sz * .8); vs.append((sx * (hx - r) + c * r, y, cz + sz * (hz - r) + s * r))
    fs = [(i * m + a, (i + 1) * m + a, (i + 1) * m + (a + 1) % m, i * m + (a + 1) % m) for i in range(len(S) - 1) for a in range(m)] + [tuple(range(m)), tuple(reversed(range((len(S) - 1) * m, len(S) * m)))]
    mk.add(vs, fs, "turbine_white", smooth=True, closed=True)
    mk.lathe([(1.30, -.25), (1.30, .25)], 0, 0, "light_grey", n)
    if lod < 2:
        mk.loft([(3.7, 1.35, .28, .06, 0, -7.0), (5.15, 1.35, .28, .06, 0, -7.0)], "light_grey", 1); mk.box(-1.25, 1.25, -6.74, -6.70, 3.98, 5.05, "anthracite", .005)           # cooler, hatch, wind vane
        mk.box(-.6, .6, -4.3, -3.1, 3.9, 4.02, "light_grey", .02)
        for x in (-.9, .9): mk.rod((x, -7.0, 5.1), (x, -7.0, 5.95), .025, "steel", 6)
    if lod == 0:
        mk.box(-1.02, -.78, -7.02, -6.98, 5.9, 5.96, "anthracite", .005); mk.lathe([(.02, 5.92), (.09, 5.97), (.09, 6.02), (.02, 6.05)], .9, -7.0, "anthracite", 8)
        for y in (-5.8, -1.2, 1.0):                                         # rails for the crew's ropes
            for x in (-1.2, 1.2): mk.tube([(x, y, 3.85), (x, y, 4.12), (x, y + .9, 4.12), (x, y + .9, 3.85)], .02, "yellow", 5)
        for s in (-1, 1): mk.box(s * 1.9 - .012, s * 1.9 + .012, -5.4, -4.2, 1.6, 2.5, "anthracite", .004)


def section(chord, thick, twist, n, roundness):
    """airfoil (x across the wind towards the leading edge, y along the wind), as a ring of n points; roundness 1: a circle"""
    P = []
    for i in range(n):
        a = i * TAU / n; c = (1 + math.cos(a)) / 2; t = thick / .2 * (.2969 * math.sqrt(c) - .1260 * c - .3516 * c * c + .2843 * c ** 3 - .1036 * c ** 4) * math.copysign(1, math.sin(a)) if 0 < i < n else 0
        x, y = (.32 - c) * chord, t * chord + .03 * chord * math.sin(math.pi * c); cx, cy = -math.cos(a) * chord / 2, math.sin(a) * chord / 2
        x, y = x + (cx - x) * roundness, y + (cy - y) * roundness; s, q = math.sin(twist), math.cos(twist); P.append((x * q - y * s, x * s + y * q))
    return P


@kit
def turbine_rotor(mk):
    """three blades of 45 m on their hub, whose middle is the origin; turns about y"""
    lod = mk.lod; n = (20, 10, 5)[lod]
    T = [(1.1, 1.9, 1, 14, 1), (2.6, 1.95, 1, 14, 1), (5.0, 2.6, .55, 14, .45), (8.5, 3.45, .33, 12, 0), (12, 3.3, .28, 9.5, 0), (18, 2.75, .24, 6.5, 0), (25, 2.15, .21, 4, 0), (32, 1.65, .19, 2, 0), (39, 1.2, .17, .5, 0), (43, .85, .16, 0, 0), (44.6, .5, .15, -.5, 0), (45, .12, .14, -.5, 0)]
    if lod: T = T[::2] + [T[-1]] if lod == 1 else [T[0], T[3], T[6], T[-1]]
    for b in range(3):
        a = b * TAU / 3; c, s = math.cos(a), math.sin(a); vs = []
        for r, ch, th, tw, rd in T:
            bend = .0009 * r * r
            for x, y in section(ch, th, math.radians(tw + 2), n, rd): vs.append((x * c + r * s, y + bend, -x * s + r * c))
        fs = [(i * n + j, i * n + (j + 1) % n, (i + 1) * n + (j + 1) % n, (i + 1) * n + j) for i in range(len(T) - 1) for j in range(n)] + [tuple(range((len(T) - 1) * n, len(T) * n))]
        u = V(vs[1], float) - V(vs[0], float); f = fs[0]; q = [V(vs[i], float) for i in f]; import numpy as np
        nrm = np.cross(q[1] - q[0], q[2] - q[1]); mid = sum(q) / 4 - V((T[0][0] * s, 0, T[0][0] * c)); fs = fs if np.dot(nrm, mid) > 0 else [g[::-1] for g in fs]
        mk.add(vs, fs, "turbine_white", smooth=True, closed=False)
        mk.turned((s * .7, 0, c * .7), (s * 1.3, 0, c * 1.3), [(1.12, 0), (1.12, .42), (1.0, .5), (.95, .5)], "light_grey", (24, 12, 6)[0])
    mk.turned((0, -1.35, 0), (0, 1.9, 0), [(1.25, 0), (1.45, .5), (1.5, 1.4), (1.35, 2.2), (.95, 2.85), (.45, 3.18), (0, 3.25)], "turbine_white", 28)


def table(mk, units):
    """units x 5 modules, two high, on posts driven into the ground; tilted 25 degrees to the front (south)"""
    lod = mk.lod; W, L, t = 1.13, 2.28, math.radians(25); n = 5 * units; w = n * (W + .02); low, c, s = .75, math.cos(t), math.sin(t); D = 2 * L + .02; y0 = D * c / 2
    P = lambda x, u, h=0.0: (x, y0 - u * c - h * -s, low + u * s + h * c)                      # u up the slope from the front edge, h off the plane
    if lod == 2:
        for i, (m, h, f) in enumerate((("cells", .04, 1), ("alu", 0, -1))):
            q = [P(w / 2, 0, h), P(-w / 2, 0, h), P(-w / 2, D, h), P(w / 2, D, h)]; mk.add(q, [(0, 1, 2, 3)[::f]], m, uvs=[(0, 0), (n, 0), (n, 2), (0, 2)] if f > 0 else [(0, 0), (n, 0), (n, 2), (0, 2)], closed=False)
        for i in range(units): x = -w / 2 + (i + .5) * w / units; mk.rod((x, .3, -.3), (x, .3, low + D * s * .43), .05, "steel_far", 3, caps=False)
        return
    for i in range(n if lod == 0 else units):
        for j in range(2):
            k = 1 if lod == 0 else 5; a, b = -w / 2 + i * k * (W + .02), 0; b = a + k * (W + .02) - .02; u = j * (L + .02); q = [P(b, u, .04), P(a, u, .04), P(a, u + L, .04), P(b, u + L, .04)]
            mk.add(q, [(0, 1, 2, 3)], "cells", uvs=[(0, 0), (k, 0), (k, 1), (0, 1)], closed=False)
            r = [P(b, u, 0), P(a, u, 0), P(a, u + L, 0), P(b, u + L, 0)]; mk.add(q + r, [(4, 5, 1, 0), (5, 6, 2, 1), (6, 7, 3, 2), (7, 4, 0, 3), (7, 6, 5, 4)], "alu", closed=False)
            if lod == 0: mk.box(*sorted(((a + b) / 2 - .07, (a + b) / 2 + .07)), *sorted((P(0, u + L - .2)[1] - .05, P(0, u + L - .2)[1] + .05)), P(0, u + L - .2)[2] - .08, P(0, u + L - .2)[2] - .015, "p_black", .003)
    for u in (.5, 1.75, 2.85, 4.1): mk.flat(P(-w / 2, u, -.04), P(w / 2, u, -.04), .05, .07, "steel", (0, s, c))           # purlins, rafters, posts
    for i in range(2 * units):
        x = -w / 2 + (i + .5) * w / (2 * units); mk.ibeam(P(x, .25, -.12), P(x, D - .25, -.12), .06, .10, "steel", up=(0, s, c)) if lod == 0 else None
        for u in (1.0, 3.55): p = P(x, u, -.16); mk.ibeam((x, p[1], -.35), (x, p[1], p[2]), .08, .10, "steel", up=(0, 1, 0)) if lod == 0 else mk.rod((x, p[1], -.35), (x, p[1], p[2]), .045, "steel", 3, caps=False)
        if lod == 0: a, b = P(x, 3.55, -.16), P(x, 2.0, -.16); mk.flat((x, a[1], a[2] - 1.0), b, .04, .04, "steel")


@kit
def solar_table(mk): table(mk, 4)
@kit
def solar_unit(mk): table(mk, 1)


def post_insulator(mk, x, y, z0, z1, r=.10, m="porcelain"):
    n = max(3, round((z1 - z0) / (.13 if mk.lod == 0 else .3))); s = (z1 - z0 - .1) / n; P = [(r * 1.05, z0), (r * 1.05, z0 + .05)]
    if mk.lod == 2: mk.lathe([(r * 1.3, z0), (r * 1.3, z1)], x, y, m, 5); return
    for i in range(n): z = z0 + .05 + i * s; P += [(r * .7, z), (r * 1.45, z + s * .35), (r * 1.4, z + s * .5), (r * .7, z + s * .75)]
    mk.lathe(P + [(r * .7, z1 - .05), (r, z1 - .05), (r, z1), (0, z1)], x, y, m, (9, 6, 5)[mk.lod])


def stand(mk, x, y, h, w=.22, m="steel"):
    """small lattice support on a footing"""
    mk.rbox(w + .15, w + .15, -.3, .15, .03, "concrete", x, y)
    if mk.lod == 2: mk.box(x - w * .8, x + w * .8, y - w * .8, y + w * .8, .1, h, "steel_far", 0); return
    C = ((1, 1), (-1, 1), (-1, -1), (1, -1)); n = max(1, round(h / (w * 2.4)))
    for k in range(4):
        a, b = C[k], C[(k + 1) % 4]; mk.angle((x + a[0] * w, y + a[1] * w, .1), (x + a[0] * w, y + a[1] * w, h), .06, .006, m, (-a[0], 0, 0), a[0] * a[1])
        for i in range(n if mk.lod == 0 else 0): p, q = (a, b) if i % 2 else (b, a); mk.flat((x + p[0] * w, y + p[1] * w, .1 + (h - .1) * i / n), (x + q[0] * w, y + q[1] * w, .1 + (h - .1) * (i + 1) / n), .035, .005, m, (a[0] + b[0], a[1] + b[1], 0))
    mk.box(x - w - .06, x + w + .06, y - w - .06, y + w + .06, h, h + .04, m, .003)


@kit
def substation_transformer(mk):
    """power transformer, about 7 x 5 m, on its basin"""
    lod = mk.lod; g = "machine_green"
    mk.box(-4.2, 4.2, -3.1, 3.1, -.4, .18, "concrete", .02); mk.box(-4.0, 4.0, -2.9, 2.9, .18, .185, "gravel", 0)
    for y in (-.75, .75): mk.box(-3.4, 3.4, y - .12, y + .12, .18, .42, "steel_dark", .01)
    mk.loft([(.42, 2.3, 1.0, .12), (3.15, 2.3, 1.0, .12)], g, 2); mk.loft([(3.15, 2.42, 1.12, .12), (3.30, 2.42, 1.12, .12)], g, 2)
    if lod < 2:
        for i in range(7): x = -2.0 + i * .667; [mk.box(x - .05, x + .05, *sorted((s * 1.0, s * 1.09)), .5, 3.1, g, .005) for s in (-1, 1)]
    fins = (12, 6, 0)[lod]                                                                     # radiators at both ends
    for s in (-1, 1):
        if not fins: mk.box(*sorted((s * 2.6, s * 3.35)), -1.0, 1.0, .75, 2.95, g, 0); continue
        for i in range(fins): y = -1.0 + (i + .5) * 2.0 / fins; mk.box(*sorted((s * 2.62, s * 3.32)), y - .03, y + .03, .8, 2.9, g, .012)
        for z in (.85, 2.8): mk.rod((s * 2.7, -1.02, z), (s * 2.7, 1.02, z), .07, g, 10); mk.rod((s * 2.2, 0, z), (s * 2.75, 0, z), .08, g, 10)
        if lod == 0:
            for y in (-.5, .5): mk.turned((s * 3.36, y, 1.3), (s * 3.62, y, 1.3), [(.05, 0), (.38, .0), (.38, .22), (.36, .22), (.36, .04), (.05, .04)], "light_grey", 20); mk.turned((s * 3.4, y, 1.3), (s * 3.6, y, 1.3), [(.1, 0), (.1, .18), (0, .2)], "anthracite", 10)
    mk.turned((-1.9, -.75, 4.25), (1.5, -.75, 4.25), [(0, 0), (.32, .0), (.42, .06), (.42, 3.34), (.32, 3.4), (0, 3.4)], "conservator", 20)      # oil tank on top
    for x in (-1.3, .9): mk.box(x - .05, x + .05, -.95, -.55, 3.3, 3.95, g, .005)
    for x in (-1.5, 0, 1.5):                                                                   # high and low voltage bushings
        mk.lathe([(.22, 3.25), (.22, 3.55), (.16, 3.6)], x, .35, g, (14, 8, 5)[lod]); post_insulator(mk, x, .35, 3.6, 5.15, .12); mk.rod((x, .35, 5.15), (x, .35, 5.42), .03, "alu", 6)
        mk.lathe([(.12, 3.25), (.12, 3.45)], x * .55 + .3, .9, g, (10, 6, 4)[lod]); post_insulator(mk, x * .55 + .3, .9, 3.45, 4.0, .07)
    if lod < 2:
        mk.box(-.6, .6, 1.12, 1.45, .8, 2.2, "light_grey", .015); mk.box(-2.0, -1.5, 1.1, 1.3, 1.2, 1.6, "light_grey", .01); mk.tube([(1.4, -.75, 4.0), (1.4, -.75, 3.7), (.9, -.2, 3.5), (.9, -.2, 3.3)], .05, g, 8)
    if lod == 0:
        mk.box(-.02, .02, 1.45, 1.47, .95, 2.05, "anthracite", .002); mk.rod((.45, 1.45, 1.4), (.45, 1.5, 1.4), .03, "p_black", 8); from power import HAS
        if HAS("electric"): mk.plate([(-.42, 1.7), (-.14, 1.7), (-.28, 1.94)], 1.462, .004, "electric")
        for x in (-2.15, -2.45): mk.rod((x, 1.18, .5), (x, 1.18, 3.9), .02, "yellow", 6)
        for i in range(10): mk.rod((-2.45, 1.18, .7 + i * .3), (-2.15, 1.18, .7 + i * .3), .012, "yellow", 6)


@kit
def substation_bay(mk):
    """line bay, 12 x 11 m: portal with strings and busbars, disconnector, circuit breaker, current transformers"""
    lod = mk.lod; H = 11.0; w = .32
    for s in (-1, 1):
        x = s * 5.6; mk.rbox(.75, .75, -.5, .2, .05, "concrete", x, -4.2)
        if lod == 2: mk.box(x - w, x + w, -4.2 - w, -4.2 + w, .1, H, "steel_far", 0); continue
        C = ((1, 1), (-1, 1), (-1, -1), (1, -1)); k = (14, 7)[lod]
        for i in range(4):
            a, b = C[i], C[(i + 1) % 4]; mk.angle((x + a[0] * w, -4.2 + a[1] * w, .1), (x + a[0] * w * .8, -4.2 + a[1] * w * .8, H), .10, .010, "steel", (-a[0], 0, 0), a[0] * a[1])
            for j in range(k):
                p, q = (a, b) if j % 2 else (b, a); e = lambda z: w * (1 - .2 * z / H) - .012; z0, z1 = .1 + (H - .1) * j / k, .1 + (H - .1) * (j + 1) / k
                mk.angle((x + p[0] * e(z0), -4.2 + p[1] * e(z0), z0), (x + q[0] * e(z1), -4.2 + q[1] * e(z1), z1), .05, .006, "steel", (a[0] + b[0], a[1] + b[1], 0))
    if lod == 2: mk.box(-5.9, 5.9, -4.45, -3.95, H - .5, H, "steel_far", 0)
    else:
        for y in (-4.45, -3.95):
            for z in (H - .55, H): mk.angle((-5.9, y, z), (5.9, y, z), .09, .009, "steel", (0, 0, 1))
        k = (16, 8)[lod]
        for i in range(k):
            a, b = -5.9 + 11.8 * i / k, -5.9 + 11.8 * (i + 1) / k; f = (H - .55, H) if i % 2 else (H, H - .55)
            for y in (-4.44, -3.96): mk.angle((a, y, f[0]), (b, y, f[1]), .05, .006, "steel", (0, 1, 0))
            if lod == 0: mk.angle((a, -4.45 if i % 2 else -3.95, H - .5), (b, -3.95 if i % 2 else -4.45, H - .5), .05, .006, "steel")
    for x in (-3.4, 0, 3.4):
        q = mk.sub(); string(q, 1.6, 8, .127, False); mk.put(q, (x, -4.2, H - 2.2)); top = (x, -4.2, H - 2.2)
        for y, h in ((-2.2, 2.4), (-.8, 2.4)): stand(mk, x, y, h); post_insulator(mk, x, y, h + .04, h + 1.45)                  # disconnector
        mk.rod((x, -2.25, 3.95), (x, -.75, 3.95), .035, "alu", 8); stand(mk, x, 1.4, 2.2, .26)                                  # breaker: two chambers on a column
        mk.box(x - .3, x + .3, 1.2, 1.65, 1.0, 1.9, "light_grey", .02); post_insulator(mk, x, 1.4, 2.24, 3.6, .13); mk.turned((x, .95, 3.72), (x, 1.85, 3.72), [(0, 0), (.13, 0), (.13, .9), (0, .9)], "alu", 12); post_insulator(mk, x, 1.4, 3.8, 5.0, .11)
        stand(mk, x, 3.9, 2.3); mk.lathe([(.2, 2.34), (.24, 2.4), (.24, 2.7), (.16, 2.78)], x, 3.9, "conservator", (14, 8, 5)[lod]); post_insulator(mk, x, 3.9, 2.78, 4.2, .13); mk.lathe([(.05, 4.2), (.24, 4.22), (.27, 4.4), (.24, 4.6), (.05, 4.66)], x, 3.9, "alu", (14, 8, 5)[lod])
        wire = lambda a, b, d: mk.tube([tuple(V(a, float) * (1 - t) + V(b, float) * t - V((0, 0, 4 * d * t * (1 - t)))) for t in ((0, .25, .5, .75, 1) if lod == 0 else (0, .5, 1))], .016, "conductor", (6, 3, 3)[lod])
        if lod < 2: wire(top, (x, -2.2, 3.97), .35); wire((x, -.8, 3.97), (x, .95, 3.74), .18); wire((x, 1.4, 5.02), (x, 3.9, 4.5), .25); wire((x, 4.1, 4.4), (x, 5.4, 6.0), .1)
    for z in (6.0,):                                                                                                             # busbar along the bay
        for x in (-5.4, 5.4): stand(mk, x, 5.4, 4.7); post_insulator(mk, x, 5.4, 4.74, 5.9)
        mk.rod((-5.9, 5.4, 6.0), (5.9, 5.4, 6.0), .06, "alu", 10)


@kit
def transformer_kiosk(mk):
    """prefabricated transformer station of the street networks, 4.4 x 2.5 m"""
    mk.box(-2.35, 2.35, -1.4, 1.4, -.4, .10, "render_dark", .01); mk.rbox(2.2, 1.25, .1, 2.45, .04, "render"); mk.loft([(2.45, 2.32, 1.37, .05), (2.56, 2.32, 1.37, .05), (2.62, 2.2, 1.25, .05)], "render_dark", 2)
    if mk.lod == 2: mk.box(-1.9, -.1, 1.25, 1.27, .2, 2.2, "machine_green", 0); return
    for x0, x1 in ((-1.95, -1.02), (-.98, -.05), (.55, 1.45)):
        mk.box(x0, x1, 1.25, 1.29, .18, 2.22, "machine_green", .008); n = (9, 4)[mk.lod]
        for i in range(n):
            for z0 in (.35, 1.5): mk.box(x0 + .1, x1 - .1, 1.29, 1.312, z0 + i * .5 / n, z0 + (i + .55) * .5 / n, "machine_green", 0)
        mk.box(x1 - .12, x1 - .08, 1.29, 1.34, 1.08, 1.24, "steel", .003)
    for s in (-1, 1):
        mk.box(*sorted((s * 2.2, s * 2.225)), -.7, .7, .4, 1.1, "anthracite", .004)
    if mk.lod == 0:
        from power import HAS
        if HAS("electric"): [mk.plate([(x - .13, 1.62 - .3), (x + .13, 1.62 - .3), (x, 1.85 - .3)], 1.322, .004, "electric") for x in (-1.5, -.5)]


@kit
def control_house(mk):
    """small control building of a substation, 8 x 5 m"""
    lod = mk.lod; mk.box(-4.15, 4.15, -2.65, 2.65, -.5, .15, "render_dark", .01); mk.box(-4, 4, -2.5, 2.5, .15, 3.3, "render", .01); mk.box(-4.12, 4.12, -2.62, 2.62, 3.3, 3.65, "render_dark", .02)
    if lod == 2: return
    mk.box(-3.2, -2.1, 2.48, 2.53, .15, 2.3, "machine_green", .01); mk.box(1.0, 2.8, 2.48, 2.52, 1.2, 2.3, "glass", .004)
    for a, b, z0, z1 in ((.92, 1.0, 1.12, 2.38), (2.8, 2.88, 1.12, 2.38), (.92, 2.88, 2.3, 2.38), (.92, 2.88, 1.12, 1.2), (1.87, 1.93, 1.2, 2.3)): mk.box(a, b, 2.48, 2.56, z0, z1, "light_grey", .004)
    mk.box(-1.2, -.3, 2.5, 2.85, .35, 1.0, "light_grey", .02); mk.box(-3.4, -1.9, 2.5, 3.4, -.05, .13, "concrete", .01)
    if lod == 0: mk.turned((-.75, 2.85, .68), (-.75, 2.87, .68), [(0, 0), (.26, 0), (.26, .02), (0, .02)], "anthracite", 20); mk.rod((3.7, 2.55, .3), (3.7, 2.55, 3.3), .04, "alu", 8); mk.box(-2.25, -2.2, 2.53, 2.58, 1.1, 1.25, "steel", .003)


turbine_nacelle.options = dict(stands=False, dirt=0); turbine_rotor.options = dict(stands=False, dirt=0, prune=False)
