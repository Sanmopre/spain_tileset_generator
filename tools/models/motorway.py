"""Things of motorways, toll plazas and petrol stations. z = 0 is the ground, front (+y) to the traffic that reads or meets them."""
from __future__ import annotations

import math

import numpy as np

KITS = {}
DOWN = -.5                                                                                 # feet go into the ground: verges slope


def kit(f):
    KITS[f.__name__] = f; return f


@kit
def gantry_leg(mk):
    """post of a gantry: 7.6 m, square tube on a concrete block, with a bracket on top"""
    mk.box(-.55, .55, -.55, .55, -1.0, .12, "concrete", .03); mk.box(-.34, .34, -.34, .34, .12, .16, "steel", 0); mk.loft([(.14, .21, .21, .05), (7.55, .19, .19, .05)], "steel", 2); mk.box(-.24, .24, -.40, .40, 7.5, 7.62, "steel")
    if mk.lod == 0:
        for a in np.arange(8) * math.tau / 8: mk.bolt(.28 * (1 if math.cos(a) > .3 else -1 if math.cos(a) < -.3 else 0), .28 * (1 if math.sin(a) > .3 else -1 if math.sin(a) < -.3 else 0), .16, .022, .06)
        for s in (-1, 1): mk.prism([(s * .2, .16), (s * .32, .16), (s * .2, .5)], -.01, .01, "steel"); mk.prism([(s * .2, .16), (s * .32, .16), (s * .2, .5)], -.01, .01, "steel", "yz")
        mk.box(-.10, .10, -.225, -.205, .7, 1.1, "steel", .005)


@kit
def gantry_bay(mk):
    """2 m of the girder along x: four tubes and their braces, 1.1 m high and .75 m deep; its lower tubes at z = 0"""
    y, h = .36, 1.05
    for a in (-y, y):
        for z in (0, h): mk.flat((-1, a, z), (1, a, z), .10, .10, "steel")
        if mk.lod < 2: mk.rod((-1, a, 0), (0, a, h), .032, "steel", 6, caps=False); mk.rod((0, a, h), (1, a, 0), .032, "steel", 6, caps=False)
    if mk.lod == 0:
        for z in (0, h): mk.rod((-1, -y, z), (0, y, z), .026, "steel", 6, caps=False); mk.rod((0, y, z), (1, -y, z), .026, "steel", 6, caps=False)
        for x in (-1, 0): [mk.rod((x, -y, z), (x, y, z), .026, "steel", 6, caps=False) for z in (0, h)]; mk.rod((x, -y, 0), (x, -y, h), .024, "steel", 6, caps=False); mk.rod((x, y, 0), (x, y, h), .024, "steel", 6, caps=False)


@kit
def sign_post(mk):
    """post behind a panel: an I beam 1 m high, stretched to what is needed (its foot goes 1 m into the ground before that)"""
    mk.ibeam((0, 0, 0), (0, 0, 1), .10, .16, "steel", up=(0, 1, 0))


@kit
def km_post(mk):
    """kilometre panel: post only; the panel with its number is drawn by the tiler"""
    mk.box(-.03, .03, -.05, -.01, DOWN, 1.75, "steel")


@kit
def sos_post(mk):
    """emergency telephone"""
    mk.box(-.28, .28, -.22, .22, -.3, .10, "concrete", .02); mk.box(-.21, .21, -.16, .16, .10, 1.95, "sos_orange", .03); mk.box(-.24, .24, -.19, .19, 1.95, 2.02, "sos_orange", .02)
    for s in (0, 1): q = mk.sub(); q.picture(-.18, .18, 1.42, 1.86, .163, "sos"); mk.put(q, (0, 0, 0), s * math.pi)
    mk.box(-.12, .12, .15, .175, .95, 1.30, "steel_dark", .01); mk.spun((0, .17, 1.05), (0, .19, 1.05), [(.035, 0), (.035, .015), (0, .02)], "red", 12)
    mk.lathe([(.02, 2.0), (.02, 2.9)], 0, 0, "steel", 8); mk.box(-.30, .30, -.26, .26, 2.9, 2.93, "cells") if mk.lod < 2 else None


@kit
def delineator(mk):
    """marker post, 1.05 m, with its reflectors"""
    mk.prism([(-.06, DOWN), (.06, DOWN), (.06, .98), (-.06, 1.05)], -.045, -.005, "white"); mk.box(-.061, .061, -.046, -.003, .70, .92, "black"); mk.box(-.025, .025, -.004, .001, .72, .90, "reflector_amber")


@kit
def chevron_board(mk):
    """nose of an exit: green board with white arrows to both sides, 2 x 1.5 m"""
    for x in (-.6, .6): mk.box(x - .04, x + .04, -.12, -.04, DOWN, 1.9, "steel")
    mk.plate([(-1.0, .5), (1.0, .5), (1.0, 2.0), (-1.0, 2.0)], 0, .03, "nose")


@kit
def crash_cushion(mk):
    """row of folded steel bays in front of the nose, 5 m long, towards the traffic"""
    n = (6, 3, 1)[mk.lod]
    for s in (-1, 1):
        for i in range(n):
            a, b = .2 + 4.8 * i / n, .2 + 4.8 * (i + 1) / n + .12; x = .42 - .012 * i
            for z in ((.42, .72) if mk.lod < 2 else (.42,)): mk.add([(s * (x + d), y, z + q) for y in (a, b) for d, q in ((0, 0), (.06, .05), (.06, .09), (0, .14), (.06, .19), (.06, .23), (0, .28))], [(j, j + 1, 8 + j, 7 + j) for j in range(6)], "steel", closed=False)
    for i in range(n + 1): y = .2 + 4.8 * i / n; mk.box(-.40, .40, y - .03, y + .03, .1, 1.0, "steel")
    mk.box(-.12, .12, 0, 5.1, .02, .12, "steel"); mk.loft([(.25, .45, .22, .2, 0, 5.05), (1.02, .45, .22, .2, 0, 5.05)], "sos_yellow", 4); mk.picture(-.32, .32, .4, .92, 5.275, "nose_small")


@kit
def motorway_lamp(mk):
    """12 m, one arm of 2 m to the front"""
    mk.box(-.4, .4, -.4, .4, -.8, .05, "concrete", .02); mk.lathe([(.16, .05), (.15, 1.2), (.11, 1.25), (.06, 11.4)], 0, 0, "steel", 16); mk.tube([(0, 0, 11.3), (0, .15, 11.9), (0, .7, 12.15), (0, 1.9, 12.25)], .045, "steel", 10); mk.box(-.17, .17, 1.8, 2.55, 12.2, 12.32, "steel", .03); mk.box(-.13, .13, 1.88, 2.5, 12.185, 12.202, "bulb")


# ------------------------------------------------------------------ toll plazas
@kit
def toll_island(mk):
    """island between two lanes, 24 m long and 1.9 m wide, with the booth, the machine, signals and the barrier for the lane at its right (+x side for who comes
    from +y ... the traffic drives to -y). The arm is open"""
    W = .95; c = "concrete"
    mk.loft([(-.2, W, 12, .9), (.17, W, 12, .9), (.20, W - .03, 11.97, .87)], c, 5)
    mk.loft([(.2, W - .1, .9, .5, 0, 10.6), (1.15, W - .2, .7, .5, 0, 10.6)], c, 5); mk.picture(-.62, .62, .45, 1.05, 11.33, "hazard")          # the block that protects the booth
    y0, y1, h = -1.5, 1.5, 2.75                                                            # booth
    mk.box(-.80, .80, y0, y1, .2, 1.15, "toll_blue", .03); mk.box(-.72, .72, y0 + .08, y1 - .08, 1.15, h - .25, "train_glass"); mk.box(-.95, .95, y0 - .2, y1 + .2, h - .25, h, "white", .04)
    if mk.lod < 2:
        for x in (-.75, .75): [mk.box(x - .04, x + .04, y - .04, y + .04, 1.15, h - .25, "alu") for y in (y0 + .06, -.4, y1 - .06)]
        mk.box(.78, .92, -.35, .35, 1.12, 1.18, "inox"); mk.box(-.5, .5, -.6, .2, h, h + .35, "steel", .03)
    mk.box(.25, .75, 3.6, 4.2, .2, 1.75, "p_yellow" if False else "toll_blue", .03); mk.box(.74, .765, 3.68, 4.12, .9, 1.6, "station_dark"); q = mk.sub(); q.picture(-.19, .19, 1.15, 1.5, 0, "tickets", "screen"); mk.put(q, (.767, 3.9, 0), -math.pi / 2)          # machine for cards
    mk.box(.45, .80, -4.9, -4.5, .2, 1.15, "white", .02); mk.box(.55, .65, -4.76, -4.64, 1.0, 4.05, "white"); mk.picture(.45, .80, .95, 1.10, -4.49, "stripes")          # barrier, arm up
    if mk.lod < 2: [mk.box(.546, .654, -4.764, -4.636, 1.4 + i * .6, 1.7 + i * .6, "red") for i in range(5)]; mk.box(.5, .7, -5.6, -5.45, .2, 2.3, "steel"); mk.box(.45, .75, -5.45, -5.3, 1.7, 2.35, "black", .03); mk.spun((.6, -5.31, 2.17), (.6, -5.28, 2.17), [(.09, 0), (0, .02)], "lens_off_red", 14); mk.spun((.6, -5.31, 1.92), (.6, -5.28, 1.92), [(.09, 0), (0, .02)], "lens_green", 14)
    for y in ((8.6, 6.8, -7.5, -9.5) if mk.lod < 2 else ()): mk.lathe([(.09, .2), (.09, 1.1), (.06, 1.18), (0, 1.2)], 0, y, "sos_yellow", 14)


@kit
def toll_column(mk): mk.lathe([(.28, 0), (.28, .1), (.22, .15), (.22, 6.0)], 0, 0, "white", 24)


@kit
def lane_light(mk):
    """panel over an open lane: a green arrow down; .9 m"""
    mk.box(-.47, .47, -.14, 0, -.47, .47, "station_dark", .03); mk.picture(-.42, .42, -.42, .42, .004, "lane_open", "screen")


# ------------------------------------------------------------------ petrol stations
@kit
def fuel_pump(mk):
    """island with a pump for both sides, 4.2 x 1.2 m, along y"""
    mk.loft([(-.1, .60, 2.1, .55), (.14, .60, 2.1, .55), (.16, .58, 2.08, .53)], "concrete", 5)
    mk.box(-.42, .42, -.55, .55, .16, 1.45, "white", .03); mk.box(-.46, .46, -.60, .60, 1.45, 2.05, "fuel_paint", .04); mk.box(-.43, .43, -.56, .56, .16, .34, "station_dark", .02)
    for e in (-1, 1):
        q = mk.sub(); q.picture(-.42, .42, .80, 1.36, 0, "pump", "screen"); mk.put(q, (e * .424, 0, 0), -e * math.pi / 2)
        if mk.lod == 0:
            for i, (y, m) in enumerate(((-.46, "p_green"), (-.30, "p_black"), (.30, "p_yellow"), (.46, "p_black"))): mk.box(e * .42, e * .50, y - .04, y + .04, .92, 1.16, m, .015); mk.tube([(e * .46, y, .93), (e * .60, y, .55), (e * .56, y * 1.05, .35), (e * .47, y * 1.1, .7), (e * .44, y * 1.1, 1.5)], .013, "rubber", 6)
    for y in (-1.75, 1.75): mk.tube([(-.42, y, .12), (-.42, y, .85), (.42, y, .85), (.42, y, .12)], .045, "sos_yellow", 10)
    mk.lathe([(.16, 0), (.16, .5), (.13, .55), (.0, .56)], .0, 1.15, "p_dark", 14, .16)


@kit
def fuel_totem(mk):
    """price sign, 6.5 m, both sides"""
    mk.box(-1.0, 1.0, -.35, .35, -.4, .18, "concrete", .03); [mk.box(s * .78, s * .92, -.10, .10, .18, 6.4, "station_grey", .01) for s in (-1, 1)]; mk.box(-.98, .98, -.17, .17, 1.9, 6.5, "fuel_paint", .06)
    for s in (0, 1): q = mk.sub(); q.picture(-.86, .86, 2.05, 4.75, .173, "prices", "screen"); q.picture(-.62, .62, 5.05, 6.3, .173, "fuel_mark"); mk.put(q, (0, 0, 0), s * math.pi)


@kit
def air_water(mk): mk.box(-.3, .3, -.22, .22, 0, 1.45, "p_blue", .03); mk.picture(-.24, .24, .95, 1.35, .223, "air"); mk.tube([(.31, 0, 1.1), (.42, .05, .7), (.36, .05, .3), (.33, 0, .8)], .012, "rubber", 6)


for _n in ("gantry_bay", "sign_post", "lane_light"): KITS[_n].options = dict(stands=False, dirt=0, prune=False)
for _n in ("gantry_leg", "km_post", "delineator", "chevron_board"): KITS[_n].options = dict(prune=False)
