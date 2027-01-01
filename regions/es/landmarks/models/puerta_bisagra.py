"""Puerta de Bisagra Nueva, Toledo (Alonso de Covarrubias, 1559): two round towers with the eagle of Charles V, a court, two green spires."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("puerta_bisagra")
    p = plan["r4028505"]
    m.footprint = polygon(p.exterior.coords)
    m.material("wall", "granite", colour=(190, 172, 142))
    m.material("trim", "carved", colour=(212, 197, 168))
    m.material("glazed", "tile", colour=(58, 112, 84))
    m.material("glazed2", "tile", colour=(196, 186, 160))
    slit = Window(0.5, 1.4, "flat", depth=0.5, fill="shadow", bars=None, reveal="trim", trim=(0.15, 0.06), sill=False)
    gate = Window(4.6, 7.4, "round", depth=1.6, fill="shadow", bars=None, reveal="trim", trim=(1.0, 0.45), sill=False)
    yard = np.array(p.interiors[0].coords)
    h = 11.0
    m.fronts("wall", p, 0, h, [(6.5, slit, 5.0, 1.5)], least=5, holes=False)
    ring = np.array(p.exterior.coords)[:-1]
    m.sweep("trim", ring, [(0, h - 0.8), (0.45, h - 0.5), (0.45, h), (0, h)])
    m.merlons("wall", ring, h, 0.9, 0.8, 1.1, 0.6, 0.55)
    if shapely.LinearRing(yard).is_ccw:
        yard = yard[::-1]
    for a, b in zip(yard, yard[1:]):
        m.front("wall", a, b, 0, h, [(1.0, Window(1.4, 2.6, "round", depth=0.5, fill="wood", bars=None, reveal="trim", trim=(0.2, 0.08), sill=False), 6.0, 2)])
    m.cap("paving", p, h - 0.02)
    m.cap("paving", polygon(yard), 0.06)
    # the north front: two round towers and the arms of the empire between them
    for x, y in ((-18.0, -8.3), (-2.0, -10.2)):
        m.lathe("wall", x, y, [(5.5, 0), (5.1, 1.5), (5.0, 15.0), (5.5, 15.5), (5.5, 16.2)], 28)
        m.cap("paving", circle(x, y, 5.4, 28), 15.6)
        m.merlons("wall", circle(x, y, 5.2, 14).exterior.coords[:-1], 16.1, 1.0, 0.8, 1.2, 0.55, 0.6)
        for z in (4.0, 9.0):
            m.lathe("trim", x, y, [(5.05, z), (5.3, z + 0.15), (5.3, z + 0.4), (5.05, z + 0.55)], 28)
        for a in (50, 90, 130):
            q = math.radians(a)
            with m.at(x + 5.02 * math.cos(q), y + 5.02 * math.sin(q), 0, a + 90):
                m.put(slit, 0, -0.03, 11.0)
    with m.at(-10.0, -6.6, 0, 173.5):
        m.porch("trim", 0, 1.0, 0, 9.5, 2.4, 18.0, [(0, 0.1, gate)])
        m.box("trim", 0, -0.3, 9.0, 9.9, 0.9, 0.6)
        # the two-headed eagle between two columns
        m.faces("trim", [(-2.6, -0.5, 11.2), (2.6, -0.5, 11.2), (3.2, -0.5, 15.0), (0, -0.5, 16.4), (-3.2, -0.5, 15.0)], [(0, 1, 2), (0, 2, 3), (0, 3, 4)])
        m.faces("stone", [(-1.3, -0.62, 11.0), (1.3, -0.62, 11.0), (1.3, -0.62, 13.4), (0, -0.62, 14.0), (-1.3, -0.62, 13.4)], [(0, 1, 2), (0, 2, 3), (0, 3, 4)])
        for s in (-1, 1):
            m.tube("trim", [(s * 0.3, -0.6, 14.0), (s * 0.8, -0.65, 15.2), (s * 1.5, -0.65, 15.6)], [0.35, 0.28, 0.12], 7)
            m.column("trim", s * 4.0, -0.6, 9.6, 5.6, 0.32)
        m.box("trim", 0, -0.2, 17.4, 10.2, 1.2, 0.6)
        m.gable("trim", 0, 0.6, 18.0, 9.6, 1.6, 2.2, wall="trim")
        m.statue("trim", 0, 0.5, 20.0, 2.6)
    # the south front: a gate between two square towers with spires of green and white tiles
    with m.at(-15.5, -46.5, 0, -7.0):
        m.porch("trim", 0, 0.3, 0, 8.0, 2.4, 9.0, [(0, 0.1, Window(4.0, 6.6, "round", depth=1.6, fill="shadow", bars=None, reveal="trim", trim=(0.8, 0.3), sill=False))])
    for x, y in ((-26.6, -40.2), (-5.8, -42.6)):
        t = rectangle(x, y, 6.2, 6.2, -7.0)
        r = ccw(np.array(t.exterior.coords))
        m.fronts("wall", t, 0, 16.5, [(5.0, slit, 1), (11.6, Window(1.3, 2.4, "round", depth=0.5, fill="shadow", bars=None, reveal="trim", trim=(0.2, 0.08)), 2)], least=3)
        m.sweep("trim", r, [(0, 15.7), (0.5, 16.0), (0.5, 16.5), (0, 16.6)])
        big = polygon(t.buffer(0.3, join_style="mitre"))
        foot = ccw(np.array(big.exterior.coords))
        c = foot.mean(0)
        last = 0.0
        for k in range(6):  # chequered bands
            a, b = k / 6, (k + 1) / 6
            ra, rb = ([(*(c + (v - c) * (1 - t) ** 1.0), 16.6 + 8.4 * t) for v in foot] for t in (a, min(b, 0.995)))
            m.loft("glazed" if k % 2 == 0 else "glazed2", [ra, rb])
        m.lathe("dark_metal", *c, [(0.12, 24.8), (0.3, 25.2), (0.05, 25.6), (0.04, 26.8)], 8)
