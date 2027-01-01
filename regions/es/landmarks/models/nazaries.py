"""Palacios Nazaríes, Alhambra de Granada (14th century): the Comares tower over the valley, the court of the myrtles, the court of the lions."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("nazaries")
    m.material("wall", "plaster", colour=(190, 134, 96), contrast=1.5)
    m.material("white", "plaster", colour=(223, 208, 180))
    m.material("stucco", "carved", colour=(219, 198, 162), contrast=1.3)
    m.material("marble", "white_stone", colour=(226, 222, 214))
    m.material("tiles", "tile", colour=(166, 112, 80))
    m.material("myrtle", "grass_dark", colour=(52, 78, 38))
    m.material("pool", "glass", colour=(0.03, 0.055, 0.045), surface="glass")
    arch = Window(1.4, 2.6, "horseshoe", depth=0.6, fill="shadow", bars=None, reveal="stucco", trim=(0.2, 0.06), sill=False)
    small = Window(0.7, 1.3, "round", depth=0.4, fill="shadow", bars=None, reveal="white", trim=(0.1, 0.05), sill=False)
    # the tower of Comares: 45 m from its foot in the ravine, of which half stands above the court
    t = polygon(shapely.minimum_rotated_rectangle(plan["w196481141"]))
    r = ccw(np.array(t.exterior.coords))
    m.fronts("wall", t, -22.0, 24.0, [(1.8, arch, 3, 1.5), (7.6, small, 5, 2.0)], least=5)
    m.sweep("stucco", r, [(0, 22.0), (0.2, 22.1), (0.2, 22.4), (0, 22.5)])
    m.cap("paving", t, 23.9)
    m.merlons("wall", polygon(t.buffer(-0.3, join_style="mitre")).exterior.coords[:-1], 24, 1.1, 0.9, 1.3, 0.6, 0.8)
    q = polygon(t.buffer(-3.2, join_style="mitre"))
    m.walls("white", q, 23.8, 25.5)
    m.pitched("tiles", q, 25.5, 24, eaves=0.5)
    # the long hall between the tower and the court, its roof across
    hall = rectangle(-0.6, -10.4, 24.0, 5.0, -0.6)
    m.fronts("white", hall, -4, 7.5, [(4.5, small, 3.0, 1)], least=8)
    m.pitched("tiles", hall, 7.5, 24, eaves=0.5)
    for x in (-14.5, 13.0):  # little towers at the ends of the hall
        b = rectangle(x, -11.5, 5.0, 6.0, -0.6)
        m.fronts("white", b, -4, 9.5, [(6.2, small, 2, 0.5)], least=3)
        m.pitched("tiles", b, 9.5, 24, eaves=0.5)

    # one side of a court: slim columns, pierced arches, a tiled roof over the walk
    def arcade(a, b, n, h=5.2, deep=3.4, pair=False):
        a, b = np.asarray(a, float), np.asarray(b, float)
        length = math.dist(a, b)
        w = length / n
        opening = Window(w - 0.55, h - 1.0, "horseshoe", depth=0.35, fill=None, bars=None, reveal="stucco", trim=(0.12, 0.05), sill=False)
        m.wall("stucco", a, b, 0.1, h, [(w * (i + 0.5), 0.0, opening) for i in range(n)])
        u = (b - a) / length
        v = np.array([-u[1], u[0]])
        for i in range(n + 1):
            for k in ((-0.14, 0.14) if pair and i % 2 else (0.0,)):
                m.column("marble", *(a + u * (w * i + k) + v * 0.17), 0.1, 2.9, 0.11, 8)
        m.wall("stucco", b + v * 0.35, a + v * 0.35, 0.1, h, [(w * (i + 0.5), 0.0, Window(w - 0.55, h - 1.0, "horseshoe", depth=0.0, fill=None, bars=None, reveal="stucco", trim=None, sill=False)) for i in range(n)])
        m.wall("white", a + v * deep, b + v * deep, 0, h, [(length * (i + 0.5) / 3, 0.1, arch) for i in range(3)])
        o = 0.5
        m.faces("tiles", [(*(a - v * o), h - 0.1), (*(b - v * o), h - 0.1), (*(b + v * (deep + 0.2)), h + 1.6), (*(a + v * (deep + 0.2)), h + 1.6)], [(0, 1, 2), (0, 2, 3)])
        m.faces("wood", [(*(a - v * o), h - 0.16), (*(b - v * o), h - 0.16), (*(b + v * deep), h - 0.05), (*(a + v * deep), h - 0.05)], [(2, 1, 0), (3, 2, 0)])
    # court of the myrtles: a pool between two hedges, arcades at both ends
    c = np.array((-0.4, -33.6))
    m.cap("marble", rectangle(*c, 22.6, 38.8, -0.6), 0.08)
    m.prism("marble", rectangle(c[0], c[1], 8.2, 34.6, -0.6), 0.08, 0.2)
    m.cap("pool", rectangle(c[0], c[1], 7.3, 33.8, -0.6), 0.22)
    for s in (-1, 1):
        m.box("myrtle", c[0] + s * 5.5, c[1], 0.08, 1.7, 33.0, 0.85, -0.6)
    arcade((11.0, -17.0), (-12.0, -16.8), 7)
    arcade((-12.0, -50.2), (10.6, -50.4), 7)
    for k in ("w1484416229", "w1484416226"):
        p = plan[k]
        m.fronts("white", p, -1, 7.0, [(1.0, arch, 6.0, 2), (4.6, small, 6.0, 2)], least=8)
        m.pitched("tiles", p, 7.0, 24, eaves=0.5)
    p = plan["w1227822815"]
    m.fronts("white", p, -1, 9.0, [(5.8, small, 4.0, 1.5)], least=6)
    m.pitched("tiles", p, 9.0, 22, eaves=0.5)
    # court of the lions: 124 columns, two pavilions, the fountain
    x0, x1, y0, y1 = 24.3, 52.5, -60.8, -46.6
    mid = np.array(((x0 + x1) / 2, (y0 + y1) / 2))
    m.cap("marble", shapely.box(x0 - 4, y0 - 3.4, x1 + 2, y1 + 3.2), 0.08)
    for a, b, n in (((x0, y0), (x1, y0), 15), ((x1, y0), (x1, y1), 8), ((x1, y1), (x0, y1), 15), ((x0, y1), (x0, y0), 8)):
        # (the walk lies outside the court: the wall looks inwards)
        arcade(b, a, n, 4.6, 2.9, pair=True)
    for x in (x0 + 2.6, x1 - 2.6):
        for u in np.linspace(-2.4, 2.4, 4):
            for v in (-2.4, 2.4):
                for w in (-0.14, 0.14):
                    m.column("marble", x + u + w, mid[1] + v, 0.1, 2.9, 0.1, 8)
                    m.column("marble", x + v, mid[1] + u + w, 0.1, 2.9, 0.1, 8)
        sq = rectangle(x, mid[1], 5.4, 5.4)
        m.fronts("stucco", sq, 2.9, 5.2, [], least=1)
        m.cap("wood", sq, 2.9, up=False)
        m.pitched("tiles", sq, 5.2, 26, eaves=0.5)
    m.lathe("marble", *mid, [(0.3, 0.1), (0.3, 1.0), (1.3, 1.15), (1.45, 1.6), (1.3, 1.62), (0.2, 1.4)], 24)
    for k in range(12):
        a = k * 30
        with m.at(mid[0] + 1.5 * math.cos(math.radians(a)), mid[1] + 1.5 * math.sin(math.radians(a)), 0.1, a + 90):
            m.box("marble", 0, 0, 0.35, 0.34, 0.75, 0.42)
            m.lathe("marble", 0, -0.45, [(0.1, 0.5), (0.24, 0.68), (0.22, 0.95), (0.05, 1.08)], 8)
            for u in (-0.11, 0.11):
                for v in (-0.3, 0.28):
                    m.box("marble", u, v, 0, 0.11, 0.12, 0.38)
    for s in ((1, 0), (-1, 0), (0, 1), (0, -1)):  # four rills
        m.beam("pool", (mid[0] + s[0] * 2.2, mid[1] + s[1] * 2.2, 0.09), (mid[0] + s[0] * (9 if s[0] else 6.6), mid[1] + s[1] * (9 if s[0] else 6.6), 0.09), 0.25, 0.03)
    for k, h in (("w197859973", 7.5), ("w1484408899", 8.0), ("w197859974", 7.5)):
        p = plan[k]
        m.fronts("white", p, -1, h, [(h - 2.6, small, 4.0, 1.5)], least=6)
        m.pitched("tiles", p, h, 23, eaves=0.5)
    # Abencerrajes and Dos Hermanas: star-shaped lanterns with windows over the roofs
    for x, y, n in ((40.0, -68.2, 8), (38.4, -38.5, 8)):
        base = rectangle(x, y, 9.0, 9.0)
        m.fronts("white", base, 0, 9.0, [(4.0, small, 2)], least=3)
        m.pitched("tiles", base, 9.0, 22, rise=1.0, eaves=0.5, flat="tiles")
        o = np.array(circle(x, y, 3.7, n, 22.5).exterior.coords)[:-1]
        m.fronts("white", o, 9.5, 13.0, [(10.9, small, 2)], least=1)
        m.pitched("tiles", polygon(o), 13.0, 28, eaves=0.5)
