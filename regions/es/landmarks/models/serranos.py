"""Torres de Serranos, Valencia (1392 to 1398): the town's north gate, two many-sided towers of 33 m, open at the back."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("serranos")
    m.material("wall", "stone", colour=(197, 176, 140), contrast=1.0)
    m.material("trim", "white_stone", colour=(212, 196, 166))
    slit = Window(0.5, 2.0, "flat", depth=0.6, fill="shadow", bars=None, reveal="trim", trim=(0.12, 0.05), sill=False)
    for k in ("w949545054", "w949545055"):
        p = plan[k]
        r = ccw(np.array(p.exterior.coords)[:-1])
        back = max(range(len(r)), key=lambda i: -float((r[i] + r[(i + 1) % len(r)]) @ (0.35, 0.94)))
        for i in range(len(r)):
            a, b = r[i], r[(i + 1) % len(r)]
            if i == back:   # towards the town: three open floors under pointed vaults
                L = math.dist(a, b)
                hall = Window(min(L - 3.4, 7.0), 8.2, "pointed", depth=3.5, fill="shadow", bars=None, reveal="wall", trim=(0.4, 0.2), sill=False)
                m.wall("wall", a, b, 0, 33, [(L / 2, z, hall) for z in (1.0, 11.5, 22.0)])
                for z in (10.8, 21.3):
                    with m.at(*((a + b) / 2), z, math.degrees(math.atan2(*(b - a)[::-1]))):
                        m.box("trim", 0, -0.3, 0, L, 0.8, 0.5)
                        m.balustrade("trim", [(-L / 2 + 1.8, 0.2), (L / 2 - 1.8, 0.2)], 0.5, 1.0, close=False)
            else:
                m.front("wall", a, b, 0, 33, [(9.0, slit, 1), (19.0, slit, 1)])
        for z, o in ((0.0, 0.7), (16.5, 0.35)):
            m.sweep("trim", r, [(0, z), (o, z + 0.1), (o, z + 0.7), (0, z + 1.3)])
        # the crown on corbels
        big = polygon(shapely.Polygon(r).buffer(0.9, join_style="mitre"))
        br = np.array(big.exterior.coords)[:-1]
        m.sweep("trim", r, [(0, 25.2), (0.35, 25.6), (0.9, 27.0), (0.9, 27.6)])
        for x, y in even(r, 44):
            c = np.array(p.centroid.coords[0])
            v = (np.array((x, y)) - c) / math.dist((x, y), c)
            m.box("trim", *(np.array((x, y)) + v * 0.35), 25.0, 0.9, 0.35, 2.2, math.degrees(math.atan2(v[1], v[0])))
        m.walls("wall", big, 27.4, 33.0)
        m.cap("paving", big, 33.0)
        m.merlons("wall", polygon(big.buffer(-0.35, join_style="mitre")).exterior.coords[:-1], 33.0, 1.3, 0.9, 1.5, 0.7, 0.0)
    # the body between them, with the gate and its blind tracery
    b = polygon(shapely.union(plan["w1287040282"], plan["w1287040283"]).buffer(0.05, join_style="mitre"))
    m.walls("wall", b, 9.5, 24)
    m.cap("paving", b, 24)
    with m.at(-9.9, 3.35, 0, 159):
        gate = Window(5.0, 8.0, "round", depth=3.0, fill="shadow", bars=None, reveal="trim", trim=(1.3, 0.35), sill=False)
        m.porch("wall", 0, 0.9, 0, 11.6, 3.4, 24.0, [(0, 0.1, gate)])
        for i in range(8):
            m.put(Window(0.95, 9.6, "pointed", depth=0.3, fill="trim", bars=None, reveal="trim", trim=(0.14, 0.14), sill=False), -4.55 + i * 1.3, -0.9, 11.2)
        for z in (10.4, 21.8):
            m.box("trim", 0, -0.95, z, 11.6, 0.6, 0.7)
        m.merlons("wall", [(-5.6, -0.3), (5.6, -0.3)], 24.0, 1.2, 0.9, 1.4, 0.7, 0.0, close=False)
    with m.at(-13.3, -5.3, 0, -21):
        m.porch("wall", 0, 0.8, 0, 11.4, 3.4, 20.0, [(0, 0.1, Window(5.0, 8.0, "round", depth=3.0, fill="shadow", bars=None, reveal="trim", trim=(0.9, 0.3), sill=False)),
                                                     (0, 11.0, Window(5.0, 6.6, "pointed", depth=2.0, fill="shadow", bars=None, reveal="trim", trim=(0.5, 0.2), sill=False))])
    # the two polygonal terraces at the foot, with the parapets of the old moat
    for k in ("w1287040285", "w1287040286"):
        q = plan[k]
        m.walls("wall", q, -3, 0.25)
        m.cap("paving", q, 0.25)
