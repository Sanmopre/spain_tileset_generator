"""Lonja de la Seda, Valencia (1482 to 1548): the silk exchange, its crenellated hall, tower and the pavilion of the consulate."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("lonja_seda")
    m.material("wall", "stone", colour=(202, 182, 146), contrast=0.9)
    m.material("trim", "white_stone", colour=(214, 200, 170))
    m.material("tiles", "tile", colour=(168, 120, 90))
    goth = Window(2.2, 6.4, "pointed", depth=0.7, bars=(3, 4), bar="trim", reveal="trim", trim=(0.45, 0.2))
    door = Window(3.6, 6.0, "pointed", depth=1.0, fill="wood", bars=None, reveal="trim", trim=(0.9, 0.35), sill=False)
    small = Window(1.5, 2.3, "flat", depth=0.5, bars=(2, 2), reveal="trim", trim=(0.25, 0.12))

    def crown(r, z):
        m.sweep("trim", r, [(0, z - 1.0), (0.45, z - 0.5), (0.45, z), (0, z + 0.1)])
        q = polygon(shapely.Polygon(r).buffer(-0.3, join_style="mitre"))
        line = q.exterior
        n = max(8, round(line.length / 2.0))
        for i in range(n):  # merlons shaped like crowns
            x, y = line.interpolate((i + 0.5) / n, normalized=True).coords[0]
            x1, y1 = line.interpolate((i + 0.55) / n, normalized=True).coords[0]
            t = math.degrees(math.atan2(y1 - y, x1 - x))
            m.box("trim", x, y, z, 1.25, 0.45, 1.1, t, bottom=False)
            for s in (-0.48, 0, 0.48):
                with m.at(x, y, z + 1.1, t):
                    m.spire("trim", rectangle(s, 0, 0.3, 0.45), 0, 0.75)
    hall = polygon(plan["w1283251062"].simplify(0.6))
    r = np.array(hall.exterior.coords)[:-1]
    for i in range(len(r)):
        a, b = r[i], r[(i + 1) % len(r)]
        L = math.dist(a, b)
        big = L > 15
        m.front("wall", a, b, 0, 17, [(7.0, goth, 9.0, 3)] if big else [], extra=())
        if L > 30:
            t = math.degrees(math.atan2(*(b - a)[::-1]))
            with m.at(*((a + b) / 2), 0, t):
                m.porch("trim", 0, -0.2, 0, 8.4, 1.6, 15.2, [(0, 0.1, door), (0, 9.2, Window(1.8, 3.8, "pointed", depth=0.6, bars=(2, 3), bar="trim", reveal="trim", trim=(0.35, 0.2)))])
                for s in (-1, 1):
                    m.pinnacle("trim", s * 4.2, -0.9, 0, 18.5, 1.0)
    crown(r, 17.0)
    m.pitched("tiles", polygon(hall.buffer(-0.8, join_style="mitre")), 17.0, 12, rise=2.0, flat="tiles")
    t = plan["w1283251059"]
    t = polygon(shapely.minimum_rotated_rectangle(t))
    r = ccw(np.array(t.exterior.coords))
    m.fronts("wall", t, 0, 26, [(4.0, goth, 1), (13.0, small, 1), (20.0, small, 2)], least=4)
    m.sweep("trim", r, [(0, 17.4), (0.3, 17.6), (0.3, 18.0), (0, 18.2)])
    crown(r, 26.0)
    m.pitched("tiles", polygon(t.buffer(-0.8, join_style="mitre")), 26.0, 14)
    c = polygon(plan["w1283251060"])
    r = np.array(c.exterior.coords)[:-1]
    m.fronts("wall", c, 0, 20, [(3.0, small, 4.2, 1.0), (9.0, goth, 4.2, 1.0), (16.0, Window(1.5, 2.4, "round", depth=0.8, fill="shadow", bars=None, reveal="trim", trim=(0.2, 0.12), sill=False), 2.1, 0.6)], least=4)
    m.sweep("trim", r, [(0, 15.0), (0.3, 15.2), (0.3, 15.5), (0, 15.7)])
    crown(r, 20.0)
    m.pitched("tiles", polygon(c.buffer(-0.8, join_style="mitre")), 20.0, 14)
    # the garden of orange trees behind its wall
    g = plan["w1283251061"]
    m.fronts("wall", g, 0, 9.5, [(3.0, small, 5.0, 1.5)], least=5)
    r = np.array(polygon(g).exterior.coords)[:-1]
    crown(r, 9.5)
    m.pitched("tiles", polygon(g.buffer(-0.8, join_style="mitre")), 9.5, 12)
