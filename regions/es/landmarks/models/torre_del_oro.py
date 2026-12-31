"""Torre del Oro, Seville (Almohad, 1221; upper storeys 14th century and 1760): twelve sides, 36 m, a small golden dome."""
from fetch_core.build.modelkit import *


def make(m):
    ring = ccw(m.outline("torre_del_oro")["parts"][0]["rings"][0])
    c = ring.mean(0)
    m.material("wall", "stone", colour=(203, 176, 133), contrast=0.9)
    m.material("quoin", "granite", colour=(196, 176, 142))
    m.material("tiles", "gold", colour=(0.62, 0.42, 0.10), metal=0.4, rough=0.35)
    slit = Window(0.5, 1.6, "round", depth=0.5, fill="shadow", bars=None, reveal="wall", trim=None, sill=False)
    win = Window(1.1, 1.9, "round", depth=0.6, bars=(2, 2), reveal="quoin", trim=(0.2, 0.06))
    blind = Window(1.3, 2.6, "horseshoe", depth=0.3, fill="wall", bars=None, reveal="quoin", trim=(0.16, 0.05), sill=False)
    m.fronts("wall", ring, 0, 21, [(5, slit, 1), (10.5, win, 1), (16.4, blind, 2)])
    for x, y in ring:
        m.box("quoin", x, y, 0, 0.9, 0.9, 21, math.degrees(math.atan2(y - c[1], x - c[0])))
    for z in (0.0, 9.3, 15.2, 20.4):
        m.sweep("quoin", ring, [(0, z), (0.22, z + 0.05), (0.22, z + 0.45), (0, z + 0.55)])
    m.cap("paving", ring, 21)
    m.sweep("wall", ring, [(0, 21), (0, 21.9), (-0.6, 21.9), (-0.6, 21)])
    m.merlons("wall", polygon(ring).buffer(-0.3, join_style="mitre").exterior.coords[:-1], 21.9, 0.95, 0.75, 1.0, 0.55, 0.65)
    r2 = np.array(circle(*c, 3.55, 12, 15).exterior.coords)[:-1]
    m.fronts("wall", r2, 21, 29, [(22.6, blind, 1), (26.0, slit, 1)], least=1.5)
    m.sweep("quoin", r2, [(0, 28.5), (0.25, 28.6), (0.25, 29), (0, 29.1)])
    m.cap("paving", r2, 29)
    m.merlons("wall", polygon(r2).buffer(-0.25).exterior.coords[:-1], 29, 0.6, 0.45, 0.7, 0.4, 0.4)
    r3 = np.array(circle(*c, 1.9, 8, 22).exterior.coords)[:-1]
    m.fronts("plaster", r3, 29, 33, [(29.8, Window(0.8, 2.4, "round", depth=0.4, bars=(1, 2), reveal="quoin", trim=(0.1, 0.05)), 1)], least=1)
    m.sweep("quoin", r3, [(0, 32.8), (0.3, 32.9), (0.3, 33.2), (0, 33.3)])
    m.dome("tiles", *c, 33.2, 1.85, 2.0, 24, ribs=8)
    m.lathe("tiles", *c, [(0.3, 35.1), (0.4, 35.6), (0.12, 36), (0.05, 36.8), (0, 37)], 12)
