"""Torres de Quart, Valencia (1441 to 1460): the west gate, two round towers of 34 m still scarred by the cannon of 1808."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("quart")
    m.material("wall", "stone", colour=(190, 160, 118), contrast=1.3)
    m.material("trim", "white_stone", colour=(204, 180, 140))
    m.material("scar", "stone", colour=(120, 98, 72), contrast=1.2)
    slit = Window(0.45, 1.8, "flat", depth=0.5, fill="shadow", bars=None, reveal="wall", trim=None, sill=False)
    rng = np.random.default_rng(1808)
    for k in ("r10273980", "r10273979"):
        p = polygon(plan[k].exterior.coords)
        r = np.array(p.exterior.coords)[:-1]
        c = np.array(p.centroid.coords[0])
        back = max(range(len(r)), key=lambda i: math.dist(r[i], r[(i + 1) % len(r)]) * ((r[i] + r[(i + 1) % len(r)])[0] / 2 > c[0] + 3))
        for i in range(len(r)):
            a, b = r[i], r[(i + 1) % len(r)]
            L = math.dist(a, b)
            if i == back:
                hall = Window(min(6.6, L - 4), 8.0, "pointed", depth=3.0, fill="shadow", bars=None, reveal="wall", trim=(0.4, 0.2), sill=False)
                m.wall("wall", a, b, 0, 34, [(L / 2, z, hall) for z in (1.0, 12.0, 22.5)])
            else:
                m.front("wall", a, b, 0, 34, [(13.0, slit, 1)] if i % 4 == 1 and L > 1.2 else [])
        m.sweep("trim", r, [(0, 0), (0.9, 0.0), (0.7, 2.0), (0, 4.0)])
        m.sweep("trim", r, [(0, 20.6), (0.3, 20.8), (0.3, 21.3), (0, 21.5)])
        big = polygon(p.buffer(0.9))
        m.sweep("trim", r, [(0, 26.6), (0.3, 27.0), (0.9, 28.2), (0.9, 28.8)])
        m.walls("wall", big, 28.6, 34)
        m.cap("paving", big, 34)
        m.merlons("wall", even(np.array(big.buffer(-0.35).exterior.coords)[:-1], 30), 34, 1.3, 0.9, 1.5, 0.7, 0.0)
        for i in range(70):  # the holes of the cannon balls, on the side of the fields
            a = math.radians(180 + rng.uniform(-80, 80))
            z = rng.uniform(4, 26)
            line = shapely.LineString([c, c + 30 * np.array((math.cos(a), math.sin(a)))]).intersection(p.exterior)
            if line.is_empty:
                continue
            q = np.array(shapely.get_coordinates(line)[0])
            s = rng.uniform(0.25, 0.6)
            with m.at(*(q + 0.02 * (q - c) / math.dist(q, c)), z, math.degrees(a) + 90, s):
                m.put(Window(1.0, 1.0, "circle", depth=0.0, fill="scar", bars=None, reveal="scar", trim=None))
    with m.at(2.6, -5.0, 0, -85):
        gate = Window(4.6, 7.4, "round", depth=2.6, fill="shadow", bars=None, reveal="trim", trim=(1.0, 0.3), sill=False)
        m.porch("wall", 0, 0, 0, 9.6, 8.4, 25.0, [(0, 0.1, gate), (0, 12.0, Window(1.6, 3.0, "pointed", depth=0.6, fill="shadow", bars=None, reveal="trim", trim=(0.3, 0.15)))])
        m.box("trim", 0, -4.3, 20.5, 9.6, 0.6, 0.8)
        m.merlons("wall", [(-4.4, -3.9), (4.4, -3.9)], 25, 1.2, 0.9, 1.4, 0.7, 0.0, close=False)
    with m.at(2.6, -5.0, 0, 95):
        m.porch("wall", 0, -4.3, 0, 9.0, 3.0, 22.0, [(0, 0.1, Window(4.6, 7.4, "round", depth=2.6, fill="shadow", bars=None, reveal="trim", trim=(0.8, 0.3), sill=False))])
    w = plan["w743301405"]
    m.walls("wall", w, 0, 9.0)
    m.cap("trim", w, 9.0)
