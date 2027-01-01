"""Catedral de Santa María, Toledo (1226 to 1493): five naves, one finished tower of 90 m with three crowns of thorns."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("catedral_toledo")
    m.material("wall", "stone", colour=(201, 181, 146), contrast=0.9)
    m.material("gran", "granite", colour=(172, 162, 146))
    m.material("trim", "white_stone", colour=(221, 211, 190))
    m.material("tiles", "tile", colour=(168, 116, 84))
    m.material("slates", "slate", colour=(92, 98, 108))
    lancet = Window(3.6, 8.2, "pointed", depth=0.7, bars=(4, 5), bar="trim", reveal="trim", trim=(0.35, 0.15))
    aisle = Window(2.6, 4.6, "pointed", depth=0.7, bars=(3, 4), bar="trim", reveal="trim", trim=(0.3, 0.12))
    small = Window(1.2, 2.2, "round", depth=0.5, bars=(2, 2), reveal="trim", trim=(0.2, 0.08))
    rose = Window(8.6, 8.6, "circle", depth=0.8, bars=(6, 6), bar="trim", reveal="trim", trim=(0.7, 0.3))
    # chapels and aisles
    low = plan["r21278404"]
    m.fronts("wall", low, 0, 13.0, [(4.6, aisle, 9.0, 2)], least=8)
    r = np.array(low.exterior.coords)[:-1]
    m.sweep("trim", r, [(0, 12.2), (0.5, 12.6), (0.5, 13.0), (0, 13.2)])
    m.balustrade("trim", r, 13.0, 1.1, every=5.0)
    m.pitched("tiles", low, 13.0, 15, rise=2.0, flat="tiles")
    ring2 = plan["w1552164148"]
    m.fronts("wall", ring2, 12.0, 19.0, [(14.0, small, 6.0, 1)], least=6)
    m.pitched("tiles", ring2, 19.0, 16, rise=2.6, flat="tiles")
    # nave, transept and choir
    high = plan["w1552164151"]
    hr = np.array(high.exterior.coords)[:-1]
    m.fronts("wall", high, 14.0, 31.0, [(20.0, lancet, 7.6, 2)], least=7)
    m.sweep("trim", hr, [(0, 30.0), (0.6, 30.5), (0.6, 31.0), (0, 31.3)])
    m.balustrade("trim", hr, 31.0, 1.2, every=4.0)
    m.pitched("tiles", high, 31.0, 30, eaves=-0.6)
    # flying buttresses: two rows along the nave
    a0 = math.atan2(3.0, 55.0)  # the axis of the nave leans a little
    d, n = np.array([math.cos(a0), math.sin(a0)]), np.array([-math.sin(a0), math.cos(a0)])
    for i in range(8):
        base = np.array((-48.0, -4.0)) + d * (i * 6.6)
        for s in (-1, 1):
            q = base + n * s * 7.8
            o = base + n * s * 17.5
            m.pinnacle("trim", *o, 17.0, 10.5, 1.5, math.degrees(a0))
            m.beam("wall", (*o, 21.5), (*q, 27.5), 0.7, 1.1)
            m.pinnacle("trim", *q, 30.0, 6.0, 0.9, math.degrees(a0))
    t = np.linspace(-1.35, 1.35, 7)
    for a in t:  # round the choir
        q = np.array((29.0, 0.5)) + 9.5 * np.array([math.cos(a), math.sin(a)])
        o = np.array((29.0, 0.5)) + 21.0 * np.array([math.cos(a), math.sin(a)])
        m.pinnacle("trim", *o, 17.0, 10.0, 1.4, math.degrees(a))
        m.beam("wall", (*o, 21.5), (*q, 27.5), 0.7, 1.1)
        m.pinnacle("trim", *q, 30.0, 6.0, 0.9, math.degrees(a))
    # the west front between the towers, with the Puerta del Perdón
    with m.at(-58.2, -4.5, 0, math.degrees(a0) - 90):
        side = Window(4.6, 8.6, "pointed", depth=1.2, fill="wood", bars=None, reveal="trim", trim=(0.9, 0.4), sill=False)
        m.porch("trim", 0, 1.2, 0, 27.0, 2.6, 27.0, [
            (0, 0.1, Window(7.4, 11.4, "pointed", depth=1.6, fill="wood", bars=None, reveal="trim", trim=(1.2, 0.6), sill=False)),
            (-9.0, 0.1, side), (9.0, 0.1, side), (0, 15.8, rose)])
        for x in (-13, -5.2, 5.2, 13):
            m.pinnacle("trim", x, -0.6, 12.0, 15.0, 1.5)
            m.box("trim", x, -0.6, 0, 1.8, 1.8, 12.2, bottom=False)
        for x in np.linspace(-11.5, 11.5, 13):
            m.statue("trim", x, -0.6, 13.9, 2.1)
        m.box("trim", 0, -0.4, 13.2, 26.0, 1.2, 0.7)
        m.balustrade("trim", [(-13.4, 0), (13.4, 0)], 27.0, 1.2, close=False, every=3.0, urn="ball")
    for k, zz in (("south", -30.5), ("north", 26.5)):  # the fronts of the transept
        s = -1 if k == "south" else 1
        with m.at(11.5 if s < 0 else 10.5, zz, 0, 0 if s < 0 else 180):
            m.porch("wall", 0, 0.1, 0, 14.6, 2.2, 31.0, [
                (0, 19.0, rose), (0, 0.1, Window(5.2, 9.0, "pointed", depth=1.2, fill="wood", bars=None, reveal="trim", trim=(1.1, 0.5), sill=False))])
            m.gable("tiles", 0, 1.2, 31.0, 14.6, 4.4, 5.0, wall="wall")
            for x in (-7.2, 7.2):
                m.pinnacle("trim", x, -0.8, 20.0, 17.0, 1.5)
    # the tower
    tw = polygon(shapely.minimum_rotated_rectangle(plan["w660075807"].buffer(-1.2)))
    c = np.array(tw.centroid.coords[0])
    r = ccw(np.array(tw.exterior.coords))
    turn = math.degrees(math.atan2(r[1][1] - r[0][1], r[1][0] - r[0][0]))
    bell = Window(2.4, 7.2, "pointed", depth=0.9, fill="shadow", bars=None, reveal="trim", trim=(0.4, 0.2), sill=False)
    blind = Window(1.3, 4.0, "pointed", depth=0.35, fill="wall", bars=None, reveal="trim", trim=(0.2, 0.1), sill=False)
    m.fronts("gran", tw, 0, 12, [(4.0, small, 1)], least=3)
    m.fronts("wall", tw, 12, 52, [(14.5, blind, 4, 1.0), (21.5, blind, 4, 1.0), (28.5, blind, 4, 1.0), (38.0, bell, 2, 0.9)], least=3)
    for z in (0.0, 12.0, 20.0, 27.0, 35.0, 48.5):
        m.sweep("trim", r, [(0, z), (0.5, z + 0.3), (0.5, z + 0.8), (0, z + 1.0)])
    for x, y in r:
        m.pinnacle("trim", x, y, 12, 48.0, 1.7, turn)
    m.cap("lead", tw, 52)
    m.balustrade("trim", r, 52, 1.3, every=2.6)
    octo = np.array(circle(*c, 4.9, 8, turn + 22.5).exterior.coords)[:-1]
    m.fronts("trim", octo, 52, 66, [(53.5, Window(1.7, 8.2, "pointed", depth=0.5, fill="shadow", bars=None, reveal="trim", trim=(0.25, 0.12), sill=False), 1)], least=2)
    for x, y in octo:
        v = np.array((x, y)) - c
        o = c + v * 1.32
        m.pinnacle("trim", *o, 52, 16.5, 0.9, math.degrees(math.atan2(v[1], v[0])))
        m.beam("trim", (*o, 60.0), (x, y, 63.5), 0.35, 0.5)
    m.sweep("trim", octo, [(0, 65.2), (0.5, 65.6), (0.5, 66.0), (0, 66.2)])
    m.balustrade("trim", octo, 66, 1.0, every=2.0)
    m.lathe("slates", *c, [(3.9, 66.0), (0.35, 86.0)], 8, turn + 22.5, smooth=False)
    for z, q in ((70.5, 3.6), (75.0, 2.8), (79.5, 2.0)):  # the crowns of thorns
        m.lathe("slates", *c, [(q * 0.85, z - 0.3), (q, z), (q * 0.85, z + 0.4)], 16)
        for i in range(16):
            a = i * math.pi / 8
            u = np.array((math.cos(a), math.sin(a)))
            m.beam("slates", (*(c + u * q * 0.9), z), (*(c + u * (q + 1.0)), z + 0.75), 0.16)
    m.lathe("gold", *c, [(0.3, 85.6), (0.25, 86.0), (0.6, 86.5), (0.6, 86.9), (0.1, 87.3)], 10)
    m.cross("dark_metal", *c, 87.2, 2.8, turn)
    # the Mozarabic chapel on the other side: an octagon with a dome by El Greco's son
    p = plan["w1552164154"]
    o = np.array(p.exterior.coords)[:-1]
    c = np.array(p.centroid.coords[0])
    big = rectangle(c[0], c[1], 12.5, 12.5, math.degrees(a0))
    m.fronts("gran", big, 0, 20, [(5.0, small, 2), (13.0, small, 2)], least=3)
    m.sweep("trim", big.exterior.coords[:-1], [(0, 19.2), (0.6, 19.6), (0.6, 20.0), (0, 20.2)])
    m.cap("lead", big, 20)
    m.fronts("wall", o, 20, 28, [(22.0, small, 1)], least=2)
    m.sweep("trim", o, [(0, 27.2), (0.6, 27.6), (0.6, 28.0), (0, 28.2)])
    m.dome("slates", *c, 28, 4.9, 6.0, 24, ribs=8, rib="trim", top=1.1)
    m.lathe("trim", *c, [(1.2, 33.6), (1.1, 36.6), (1.4, 36.8)], 12)
    m.lathe("slates", *c, [(1.5, 36.8), (0.8, 38.2), (0.08, 40.0)], 12)
    # chapels with roofs of their own behind the choir
    for k, h in (("w1552164147", 23.0), ("w1552164146", 23.0), ("w1552164144", 26.0)):
        p = plan[k]
        o = np.array(p.exterior.coords)[:-1]
        m.fronts("wall", p, 0, h, [(h - 7.0, aisle, 1)], least=4)
        m.sweep("trim", o, [(0, h - 0.8), (0.5, h - 0.4), (0.5, h), (0, h + 0.2)])
        m.pitched("tiles", p, h, 32, eaves=0.3)
        for x, y in o:
            m.pinnacle("trim", x, y, h - 2.5, 7.0, 0.9)
    for k, h in (("w1552164142", 16.0), ("w1552164138", 16.0), ("w1552164130", 15.0), ("w1552164131", 12.0), ("w1552164139", 14.0), ("w1552164137", 9.0), ("w1552164134", 12.0), ("w1552164136", 15.0)):
        p = plan[k]
        m.fronts("gran", p, 0, h, [(h - 6.0, small, 5.0, 1)], least=5)
        m.pitched("tiles", p, h, 20, eaves=0.4)
    # cloister
    p = plan["r21278403"]
    m.fronts("gran", p, 0, 13, [(8.0, small, 7.0, 2)], least=8, holes=False)
    yard = np.array(p.interiors[0].coords)
    arch = Window(4.6, 7.4, "pointed", depth=2.2, fill="wall", bars=None, reveal="trim", trim=(0.35, 0.15), sill=False)
    if shapely.LinearRing(yard).is_ccw:
        yard = yard[::-1]
    for a, b in zip(yard, yard[1:]):
        m.front("wall", a, b, 0, 13, [(0.6, arch, 6.6)])
    m.pitched("tiles", p, 13, 18, rise=2.4, flat="tiles")
    m.cap("grass", polygon(yard), 0.08)
