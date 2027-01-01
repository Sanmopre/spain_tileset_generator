"""San Juan de los Reyes, Toledo (Juan Guas, 1477 on): one tall nave of Isabelline Gothic, a lantern with pinnacles, a cloister."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("san_juan_reyes")
    m.material("wall", "granite", colour=(203, 186, 155), contrast=0.8)
    m.material("trim", "carved", colour=(221, 208, 182))
    m.material("tiles", "tile", colour=(172, 120, 88))
    turn = 27.5  # of the long axis of the church
    lancet = Window(2.4, 7.0, "pointed", depth=0.8, bars=(2, 4), bar="trim", reveal="trim", trim=(0.35, 0.15))
    small = Window(1.1, 1.9, "flat", depth=0.5, bars=(2, 2), reveal="trim", trim=(0.2, 0.08))
    # the church: the plan gives the whole south wing; the high part is the nave with its choir
    nave = plan["w1552419302"]
    box = polygon(shapely.minimum_rotated_rectangle(nave))
    r = ccw(np.array(box.exterior.coords))
    c = np.array(box.centroid.coords[0])
    d = np.array([math.cos(math.radians(turn)), math.sin(math.radians(turn))])
    n = np.array([-d[1], d[0]])
    at = lambda u, v: c + d * u + n * v
    low = np.array([at(-25, -7.5), at(25, -7.5), at(25, 7.5), at(-25, 7.5)])
    m.fronts("wall", low, 0, 23, [(12.5, lancet, 8.0, 3)], least=8)
    m.sweep("trim", low, [(0, 11.0), (0.35, 11.2), (0.35, 11.6), (0, 11.8)])
    m.sweep("trim", low, [(0, 22.0), (0.7, 22.5), (0.7, 23.0), (0, 23.3)])
    m.balustrade("trim", low, 23, 1.4, every=4.0, urn="ball")
    m.pitched("tiles", polygon(low).buffer(-0.5, join_style="mitre"), 23.2, 24)
    m.buttresses("wall", low, 0, 23.5, 8.2, 1.6, 2.0, top=8.0)
    # the lantern over the crossing: a square turned into an octagon
    q = at(13.5, 0)
    sq = rectangle(*q, 15.8, 15.8, turn)
    m.fronts("wall", sq, 20, 29, [(22.0, lancet, 1)], least=5)
    m.sweep("trim", sq.exterior.coords[:-1], [(0, 28.0), (0.7, 28.5), (0.7, 29.0), (0, 29.3)])
    m.balustrade("trim", sq.exterior.coords[:-1], 29, 1.4, every=3.2)
    m.cap("lead", sq, 29.05)
    octo = np.array(circle(*q, 7.0, 8, turn + 22.5).exterior.coords)[:-1]
    m.fronts("trim", octo, 29, 36, [(30.6, Window(1.7, 4.2, "pointed", depth=0.5, bars=(2, 3), bar="trim", reveal="trim", trim=(0.2, 0.1)), 2)], least=2)
    m.sweep("trim", octo, [(0, 35.3), (0.5, 35.6), (0.5, 36.0), (0, 36.2)])
    m.balustrade("trim", octo, 36, 1.2, every=2.6)
    m.pitched("tiles", polygon(octo), 36, 24)
    for x, y in np.vstack([octo, ccw(np.array(sq.exterior.coords))]):
        v = np.array((x, y)) - q
        m.pinnacle("trim", *(q + v * 1.02), 29, 13.0 if np.linalg.norm(v) < 9 else 11.0, 1.1, turn)
    # the portal to the north and the chains of freed prisoners on the east end
    with m.at(*at(-8.0, 7.6), 0, turn + 180):
        m.porch("trim", 0, 0.5, 0, 7.4, 1.6, 7.4, [(0, 0.1, Window(3.4, 6.0, "round", depth=0.9, fill="wood", bars=None, reveal="trim", trim=(0.9, 0.3), sill=False))])
        for x in (-3.2, 3.2):
            m.pinnacle("trim", x, -0.5, 0, 12.0, 1.0)
        m.box("trim", 0, -0.3, 7.2, 7.4, 0.9, 0.5)
        for x in (-2.0, 0, 2.0):
            m.statue("trim", x, -0.45, 7.7, 1.9)
    with m.at(*at(25.1, 0), 0, turn + 90):
        for i in range(-3, 4):
            for z in (13.4, 15.6, 17.8):
                m.tube("dark_metal", [(i * 1.7 + 0.25 * math.sin(k * 1.2), -0.12, z - k * 0.35) for k in range(5)], 0.07, 5)
    # the friary round its cloister, two storeys
    for k, h in (("w1552419318", 11.5), ("w1552419298", 10.5), ("w1552419306", 10.0)):
        p = plan[k]
        m.fronts("wall", p, 0, h, [(2.0, small, 5.0, 1.5), (7.0, small, 5.0, 1.5)], least=7)
        m.pitched("tiles", p, h, 20, eaves=0.5)
    p = plan["r21282450"]
    m.fronts("wall", p, 0, 12.5, [(8.5, small, 5.0, 1.5)], least=7, holes=False)
    yard = np.array(p.interiors[0].coords)
    if shapely.LinearRing(yard).is_ccw:
        yard = yard[::-1]
    lower = Window(3.2, 5.2, "pointed", depth=1.8, fill="wall", bars=None, reveal="trim", trim=(0.35, 0.15), sill=False)
    upper = Window(3.0, 3.4, "segment", depth=1.8, fill="wall", bars=None, reveal="trim", trim=(0.25, 0.12), sill=False)
    for a, b in zip(yard, yard[1:]):
        m.front("trim", a, b, 0, 12.5, [(0.7, lower, 4.6), (7.2, upper, 4.6)])
    m.balustrade("trim", yard[:-1], 12.5, 1.1, every=4.6, urn="ball")
    m.pitched("tiles", p, 12.4, 18, rise=1.6, flat="tiles")
    m.cap("grass", polygon(yard), 0.08)
    p = plan["r21282451"]
    m.fronts("wall", p, 0, 9.5, [(1.5, small, 4.0, 1), (5.6, small, 4.0, 1)], least=5)
    m.pitched("tiles", p, 9.5, 18, rise=3, eaves=0.4)
    p = plan["w1552419301"].buffer(0)  # the garden wing: low
    m.fronts("wall", p, 0, 5.0, [(1.4, small, 6.0, 1)], least=7)
    m.pitched("tiles", polygon(p), 5.0, 14, rise=1.5, eaves=0.3, flat="tiles")
