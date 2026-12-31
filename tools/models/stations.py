"""What stands on platforms and beside tracks. Platform things: z = 0 is the platform, front to +y (the track). Signals and buffer stops: z = 0 is the
head of the rails, front to the train that comes (+y)."""
from __future__ import annotations

import math

import numpy as np

KITS = {}


def kit(f):
    KITS[f.__name__] = f; return f


@kit
def canopy_island(mk):
    """one bay of 6 m of a roof on a row of columns: 6.4 m wide, 3.4 m to its lower edge, a gutter over the columns"""
    f = "station_grey"; W, L = 3.2, 3.0
    mk.lathe([(.17, 0), (.17, .04), (.125, .05), (.115, 3.0), (.115, 3.45)], 0, 0, f, 20) if mk.lod < 2 else mk.box(-.1, .1, -.1, .1, 0, 3.4, f)
    if mk.lod == 0: mk.lathe([(.24, 0), (.24, .02), (.18, .03)], 0, 0, "steel", 20); [mk.bolt(.2 * math.cos(a), .2 * math.sin(a), .02, .016, .03) for a in np.arange(6) * math.tau / 6]
    for s in (-1, 1):                                                                      # arms that get thinner outwards
        if mk.lod < 2: mk.prism([(0, 3.05), (s * .3, 3.22), (s * (W - .15), 3.70), (s * (W - .15), 3.80), (0, 3.52)], -.05, .05, f); mk.box(s * .1, s * (W - .2), -.10, .10, 3.50, 3.51, f) if False else None
        if mk.lod == 0: mk.rod((s * .1, 0, 2.55), (s * 1.15, 0, 3.42), .035, f, 10)
        P = [(0, 3.52), (s * W, 3.86), (s * W, 3.92), (0, 3.58)]; mk.prism(P, -L, L, "station_white")                    # deck, white underneath
        if mk.lod == 0:
            for y in np.arange(-2.4, 2.5, 1.2): mk.flat((s * .1, y, 3.54), (s * (W - .1), y, 3.86), .06, .08, f)
            n = 20; mk.add([(s * x, -L + 2 * L * i / (2 * n), 3.60 + .34 * x / W + .035 * (i % 2)) for x in (.12, W + .04) for i in range(2 * n + 1)], [(i, i + 1, 2 * n + 2 + i, 2 * n + 1 + i) for i in range(2 * n)], "sheet", closed=False)
        else: mk.add([(s * .1, -L, 3.61), (s * .1, L, 3.61), (s * W, L, 3.95), (s * W, -L, 3.95)], [(0, 1, 2, 3)], "sheet", closed=False)
        mk.box(s * (W - .02), s * (W + .03), -L, L, 3.80, 4.02, "red_station")
    mk.box(-.16, .16, -L, L, 3.50, 3.56, "steel")
    for x in (-1.5, 1.5): mk.box(x - .07, x + .07, -1.35, 1.35, 3.42 + .16, 3.48 + .16, f); mk.box(x - .05, x + .05, -1.3, 1.3, 3.565, 3.585, "bulb")


@kit
def canopy_side(mk):
    """one bay of 6 m that stands on columns at the back (-y) and reaches 3.4 m towards the track"""
    f = "station_grey"; L = 3.0
    if mk.lod < 2: mk.ibeam((0, -.1, 0), (0, -.1, 3.5), .16, .22, f, up=(0, 1, 0)); mk.prism([(-.2, 3.05), (.1, 3.12), (3.2, 3.72), (3.2, 3.82), (-.2, 3.50)], -.06, .06, f, "yz")
    else: mk.box(-.1, .1, -.2, 0, 0, 3.5, f)
    mk.prism([(-.35, 3.48), (3.4, 3.85), (3.4, 3.91), (-.35, 3.54)], -L, L, "station_white", "yz"); mk.box(-L, L, 3.38, 3.44, 3.78, 4.0, "red_station")
    if mk.lod == 0:
        n = 20; mk.add([(-L + 2 * L * i / (2 * n), y, 3.56 + .37 * (y + .35) / 3.75 + .035 * (i % 2)) for y in (-.38, 3.38) for i in range(2 * n + 1)], [(i, 2 * n + 1 + i, 2 * n + 2 + i, i + 1) for i in range(2 * n)], "sheet", closed=False)
        for x in np.arange(-2.4, 2.5, 1.2): mk.flat((x, -.3, 3.48), (x, 3.3, 3.83), .06, .08, f)
    else: mk.add([(-L, -.35, 3.56), (L, -.35, 3.56), (L, 3.4, 3.93), (-L, 3.4, 3.93)], [(0, 1, 2, 3)], "sheet", closed=False)
    mk.box(-1.3, 1.3, 1.55, 1.69, 3.55, 3.61, f); mk.box(-1.25, 1.25, 1.57, 1.67, 3.535, 3.555, "bulb")


@kit
def platform_shelter(mk):
    """glass shelter with a bench, 4 x 1.5 m"""
    f = "station_grey"; w, b, h = 2.0, -.72, 2.45
    for x in (-w, 0, w): mk.box(x - .035, x + .035, b - .035, b + .035, 0, h, f, .006)
    for x in (-w, w): mk.box(x - .035, x + .035, .5, .57, 0, h, f, .006)
    mk.prism([(-.85, h), (.95, h + .14), (.95, h + .20), (-.85, h + .06)], -w - .15, w + .15, "station_white", "yz")
    for i in (0, 1):
        x0 = -w + i * w + .05; Q = [(x0, b, .15), (x0 + w - .1, b, .15), (x0 + w - .1, b, h - .1), (x0, b, h - .1)]; mk.add(Q, [(3, 2, 1, 0)], "pane", closed=False)
    for s in (-1, 1): mk.add([(s * w, b + .05, .15), (s * w, .5, .15), (s * w, .5, h - .1), (s * w, b + .05, h - .1)], [(0, 1, 2, 3)], "pane", closed=False)
    if mk.lod < 2: [mk.box(-w, w, b - .02, b + .02, z - .02, z + .02, f) for z in (.15, h - .1)]; mk.box(-1.5, 1.5, -.52, -.12, .43, .46, "inox", .005); [mk.box(x - .03, x + .03, -.45, -.2, 0, .43, f) for x in (-1.1, 1.1)]


@kit
def platform_bench(mk):
    """back to back seats of perforated steel, 1.9 m"""
    for s in (-1, 1):
        mk.prism([(s * .06, .46), (s * .48, .42), (s * .50, .45), (s * .08, .50)], -.95, .95, "inox", "yz"); mk.prism([(s * .05, .50), (s * .10, .50), (s * .20, .88), (s * .17, .90)], -.95, .95, "inox", "yz")
    for x in (-.7, .7): mk.box(x - .03, x + .03, -.05, .05, 0, .46, "station_grey"); mk.box(x - .03, x + .03, -.35, .35, .38, .43, "station_grey") if mk.lod < 2 else None
    if mk.lod == 0: [mk.tube([(x, s * .1, .48), (x, s * .14, .66), (x, s * .42, .66), (x, s * .44, .45)], .014, "steel", 6) for x in (-.93, -.32, .32, .93) for s in (-1, 1)]


@kit
def platform_lamp(mk):
    """7 m with two arms along the platform's width"""
    mk.lathe([(.12, 0), (.12, .9), (.075, 1.0), (.05, 6.8), (.0, 6.85)], 0, 0, "station_grey", 16)
    for s in (-1, 1): mk.tube([(0, 0, 6.5), (0, s * .5, 6.75), (0, s * 1.0, 6.8)], .03, "station_grey", 8); mk.box(-.13, .13, s * .75, s * 1.35, 6.78, 6.86, "station_grey", .02); mk.box(-.10, .10, s * .8, s * 1.3, 6.765, 6.782, "bulb")


@kit
def platform_clock(mk):
    mk.lathe([(.07, 0), (.045, .1), (.04, 2.6)], 0, 0, "station_grey", 12)
    for s in (0, 1): q = mk.sub(); q.lathe([(0, 0), (.33, 0), (.36, .02), (.36, .09)], 0, 0, "station_grey", 32, 0, "y"); q.plate([(.32 * math.cos(a), .32 * math.sin(a)) for a in np.arange(32) * math.tau / 32], .095, .002, "clock"); mk.put(q, (0, 0, 2.95), s * math.pi)


@kit
def platform_screen(mk):
    """departures on two posts, both sides"""
    for x in (-.8, .8): mk.box(x - .04, x + .04, -.04, .04, 0, 2.95, "station_grey", .006)
    mk.box(-.95, .95, -.11, .11, 2.35, 2.95, "station_dark", .02)
    for s in (0, 1): q = mk.sub(); q.picture(-.9, .9, 2.4, 2.9, .113, "departures", "screen"); mk.put(q, (0, 0, 0), s * math.pi)


@kit
def ticket_machine(mk):
    mk.box(-.42, .42, -.32, .28, 0, 1.85, "red_station", .03); mk.box(-.36, .36, .27, .30, .35, 1.75, "station_dark", .01); mk.picture(-.30, .30, 1.12, 1.55, .303, "tickets", "screen"); mk.box(-.12, .12, .28, .33, .55, .72, "inox", .01)


@kit
def vending_machine(mk):
    mk.box(-.46, .46, -.42, .38, .06, 1.86, "station_dark", .03); mk.picture(-.42, .22, .42, 1.78, .383, "vending", "screen"); mk.box(.25, .42, .37, .40, .9, 1.5, "inox", .01); mk.box(-.4, .2, .37, .39, .14, .34, "hole")


@kit
def platform_bin(mk):
    mk.lathe([(.05, 0), (.05, .3)], 0, 0, "station_grey", 10); mk.lathe([(.20, .3), (.21, .34), (.21, .95), (.17, .95), (.17, .45), (0, .45)], 0, 0, "inox", 24); mk.lathe([(.215, .88), (.215, .97), (.19, .98)], 0, 0, "red_station", 24)


@kit
def underpass(mk):
    """glazed house over the stairs to the subway, 7.5 x 2.9 m; it opens to +y"""
    f = "station_grey"; w, y0, y1, h = 1.45, -3.75, 3.75, 2.9
    for s in (-1, 1): mk.box(s * (w - .09), s * w, y0, y1, 0, 1.0, "concrete", .01); mk.add([(s * (w - .04), y0, 1.0), (s * (w - .04), y1, 1.0), (s * (w - .04), y1, h - .12), (s * (w - .04), y0, h - .12)], [(0, 1, 2, 3)], "pane", closed=False)
    mk.box(-w, w, y0, y0 + .1, 0, 1.0, "concrete", .01); mk.add([(-w, y0 + .05, 1.0), (w, y0 + .05, 1.0), (w, y0 + .05, h - .12), (-w, y0 + .05, h - .12)], [(0, 1, 2, 3)], "pane", closed=False)
    for y in np.linspace(y0 + .04, y1 - .04, (6, 6, 2)[mk.lod]): [mk.box(s * (w - .10), s * (w - .01), y - .04, y + .04, 0, h, f) for s in (-1, 1)]
    mk.box(-w - .2, w + .2, y0 - .2, y1 + .5, h - .06, h + .10, "station_white", .02); mk.box(-w - .22, w + .22, y1 + .45, y1 + .52, h - .10, h + .14, "red_station")
    n = (20, 8, 1)[mk.lod]                                                                 # the first steps, and the dark below: a picture of depth, since the platform has no hole
    mk.box(-w + .1, w - .1, y0 + .1, y1 - .7, .002, .02, "hole")
    if mk.lod < 2:
        for i in range(5): mk.box(-w + .1, w - .1, y1 - .7 - .3 * i, y1 - .68 - .3 * i, .015, .03 , "yellow")
        for s in (-1, 1): mk.tube([(s * (w - .2), y1, .95), (s * (w - .2), y0 + .3, .95)], .022, "inox", 8)
    mk.picture(-.7, .7, h - .62, h - .16, y1 + .1, "exit"); mk.box(-.75, .75, y1 + .02, y1 + .097, h - .66, h - .12, "station_dark")


# ------------------------------------------------------------------ beside the track
def head(mk, x, y, z, lit, n=3):
    """a signal head with its hoods; lit: number of the lens that is on, from the top"""
    H = .33 * n + .16; mk.loft([(z, .21, .09, .19, x, y), (z + H, .21, .09, .19, x, y)], "black", 3) if False else mk.box(x - .21, x + .21, y - .09, y + .09, z, z + H, "black", .05)
    mk.box(x - .30, x + .30, y - .095, y - .080, z - .09, z + H + .09, "black", .0)
    mk.box(x - .31, x + .31, y - .11, y - .095, z - .10, z + H + .10, "white", .0) if mk.lod < 2 else None
    cols = {3: ("green", "red", "amber"), 4: ("green", "red", "amber", "white"), 2: ("red", "white")}[n]
    for i, c in enumerate(cols):
        zc = z + H - .24 - .33 * i; m = ("lens_white" if c == "white" else f"lens_{c}") if False else (f"rail_{c}" if i == lit else {"white": "glass"}.get(c, f"lens_off_{c}"))
        mk.spun((x, y + .085, zc), (x, y + .11, zc), [(.105, 0), (.10, .01), (0, .022)], m, 20)
        if mk.lod == 0:
            a = np.linspace(-.35, math.pi + .35, 13); P = [(x + .125 * math.cos(t), y + d, zc + .125 * math.sin(t)) for d, t in [(.09, t) for t in a] + [(.09 + .24 * max(.35, math.sin(max(.2, min(t, math.pi - .2)))), t) for t in a]]
            mk.add(P, [(i, i + 1, 14 + i, 13 + i) for i in range(12)], "black", smooth=True, closed=False)


@kit
def signal_main(mk):
    """main signal on a mast of 4.9 m with its ladder; it shows red"""
    z = 3.6
    mk.box(-.32, .32, -.32, .32, -1.2, -.42, "concrete", .02); mk.lathe([(.085, -.45), (.085, .3), (.07, .32), (.07, 5.15), (0, 5.2)], 0, -.17, "steel", 16)
    head(mk, 0, 0, z, 1, 3)
    if mk.lod < 2: mk.box(-.10, .10, -.12, -.10, 1.55, 2.45, "white"); mk.box(-.10, .10, -.10, -.095, 1.85, 2.15, "red"); mk.box(-.20, .20, -.12, -.10, 2.75, 3.0, "white"); mk.picture(-.19, .19, 2.76, 2.99, -.095, "sig_no")
    if mk.lod == 0:
        for s in (-.19, .19): mk.rod((s, -.42, -.4), (s, -.30, 4.6), .017, "steel", 6)
        for i in range(15): t = i / 15; mk.rod((-.19, -.42 + .12 * t, -.2 + 4.8 * t), (.19, -.42 + .12 * t, -.2 + 4.8 * t), .011, "steel", 5)
        mk.box(-.34, .34, -.75, -.25, 2.95, 2.99, "steel"); mk.tube([(-.34, -.25, 2.98), (-.34, -.75, 3.9), (.34, -.75, 3.9), (.34, -.25, 2.98)], .016, "steel", 6)


@kit
def signal_dwarf(mk):
    mk.box(-.24, .24, -.2, .2, -.9, -.40, "concrete", .02); mk.lathe([(.05, -.42), (.05, .02)], 0, 0, "steel", 10); head(mk, 0, .0, .0, 0, 2)


@kit
def buffer_stop(mk):
    """rails bent up to a beam with two rubber heads, painted red and white; it faces +y"""
    for s in (-1, 1):
        x = s * .87
        for q, w in ((1.7, .16), (-.0, .16)): pass
        mk.bar((x, -1.9, -.10), (x, -.05, 1.0), [(-.07, -.03), (.07, -.03), (.07, .10), (-.07, .10)], "rail_rust"); mk.bar((x, -.10, -.18), (x, -.02, 1.35), [(-.08, -.07), (.08, -.07), (.08, .07), (-.08, .07)], "rail_rust", (0, 1, 0))
        mk.spun((s * .98, 0, 1.05), (s * .98, .45, 1.05), [(.12, 0), (.12, .28), (.23, .30), (.24, .42), (0, .46)], "rubber", 18)
    mk.box(-1.35, 1.35, -.14, .10, .86, 1.26, "white", .02); mk.picture(-1.33, 1.33, .88, 1.24, .104, "stripes")
    if mk.lod < 2: mk.lathe([(.03, 1.26), (.03, 1.6)], 0, -.02, "steel", 8); q = mk.sub(); q.plate([(.21 * math.cos(a), .21 * math.sin(a)) for a in np.arange(24) * math.tau / 24], .0, .01, "stop_disc"); mk.put(q, (0, .03, 1.78))


@kit
def relay_hut(mk):
    """concrete cabin for signalling beside the line, 2.6 x 2 x 2.5 m"""
    mk.box(-1.3, 1.3, -1.0, 1.0, 0, 2.45, "render", .02); mk.box(-1.42, 1.42, -1.12, 1.12, 2.45, 2.60, "concrete", .02); mk.box(-.45, .45, 1.0, 1.04, .08, 2.1, "station_grey", .01); mk.box(.7, 1.15, 1.0, 1.02, 1.6, 1.95, "hole")
    if mk.lod == 0: [mk.box(.72, 1.13, 1.015, 1.035, 1.63 + i * .06, 1.655 + i * .06, "steel") for i in range(5)]; mk.box(.3, .4, 1.04, 1.07, 1.0, 1.12, "steel")


@kit
def track_cabinet(mk):
    mk.box(-.4, .4, -.2, .2, 0, .15, "concrete"); mk.box(-.38, .38, -.18, .18, .15, 1.2, "station_grey", .02); mk.box(-.42, .42, -.22, .22, 1.2, 1.26, "station_grey", .01)


@kit
def rail_km_post(mk):
    """kilometre stone beside the track"""
    mk.loft([(-.3, .19, .09, .03), (.95, .19, .09, .03), (1.05, .15, .07, .03)], "station_white", 3)


for _n in ("signal_main", "signal_dwarf", "buffer_stop"): KITS[_n].options = dict(stands=False, dirt=0, prune=False)
