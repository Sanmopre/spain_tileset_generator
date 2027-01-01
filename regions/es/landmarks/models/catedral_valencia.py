"""Catedral de Valencia (1262 on) with the Miguelete (1381 to 1429, 51 m to its terrace) and the glass lantern over the crossing."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("catedral_valencia")
    m.material("wall", "stone", colour=(200, 178, 140), contrast=1.0)
    m.material("trim", "white_stone", colour=(214, 198, 168))
    m.material("tiles", "tile", colour=(170, 120, 88))
    m.material("blue", "tile", colour=(54, 92, 140))
    m.material("alabaster", "plaster", colour=(226, 206, 160))
    turn = 50.0
    goth = Window(1.9, 5.0, "pointed", depth=0.7, bars=(3, 4), bar="trim", reveal="trim", trim=(0.35, 0.15))
    small = Window(1.2, 2.4, "round", depth=0.5, bars=(2, 2), reveal="trim", trim=(0.22, 0.1))

    def body(p, lo, hi, rows=(), pitch=14, rail=False, least=4, rise=2.5):
        for q in shapely.get_parts(p):
            q = polygon(q) if not q.interiors else q
            m.fronts("wall", q, lo, hi, rows, least=least)
            r = np.array(q.exterior.coords)[:-1]
            m.sweep("trim", r, [(0, hi - 0.8), (0.45, hi - 0.35), (0.45, hi), (0, hi + 0.12)])
            if rail:
                m.balustrade("trim", r, hi, 1.1, every=4.0)
            if pitch:
                m.pitched("tiles", q, hi, pitch, rise=rise, eaves=-0.3, flat="tiles")
            else:
                m.cap("tiles", q, hi)
    nave = plan["w367909501"]
    body(nave, 0, 21.0, [(13.5, goth, 8.0, 2)], rail=True, least=6)
    for k in ("w1287107046", "w1287107047", "r17642969", "w1287107045", "w1287107048"):
        body(plan[k], 0, 13.5, [(6.5, small, 7.0, 2)], 10, least=5, rise=1.5)
    for k, h in (("w1287107050", 10.0), ("w1287107043", 10.0), ("w1287107051", 10.0), ("w1287107052", 10.0), ("w1287107049", 10.0), ("w1287107054", 10.0), ("w1287107044", 10.0), ("w1287107069", 11.0),
                 ("w1287107074", 16.0), ("w1287107073", 16.0), ("w1287107075", 10.0), ("w1287107076", 15.0), ("w1287107072", 13.0)):
        body(plan[k], 0, h, [(h - 4.5, small, 4.5, 1)], 0, least=3.5, rise=1.5)
    for k in ("w386499176", "w1287107031", "w1287107036", "w1287107035", "w1287107033", "w1287107034", "w386499180", "w1287107032"):
        c = np.array(plan[k].centroid.coords[0])
        o = np.array(circle(*c, 4.2, 8, 22.5 + turn).exterior.coords)[:-1]
        m.fronts("trim", o, 13.5, 16.8, [(14.3, Window(1.0, 1.7, "round", depth=0.35, bars=(2, 2), reveal="trim", trim=(0.16, 0.08)), 1)], least=2)
        m.sweep("trim", o, [(0, 16.3), (0.4, 16.6), (0.4, 16.9), (0, 17.0)])
        m.dome("blue", *c, 16.9, 3.9, 2.9, 24, ribs=8, rib="trim", top=0.7)
        m.lathe("trim", *c, [(0.75, 19.6), (0.65, 21.2), (0.9, 21.4)], 8)
        m.lathe("blue", *c, [(0.95, 21.4), (0.5, 22.1), (0.05, 22.9)], 8)
    # the lantern: eight sides, two rows of traceried windows with alabaster
    c = np.array(plan["w386225954"].centroid.coords[0])
    o = np.array(circle(*c, 7.5, 8, 22.5 + turn).exterior.coords)[:-1]
    big = Window(4.0, 6.2, "pointed", depth=0.6, fill="alabaster", bars=(4, 4), bar="trim", reveal="trim", trim=(0.4, 0.18), sill=False)
    m.fronts("wall", o, 20.5, 37, [(21.9, big, 1), (29.6, big, 1)], least=2)
    for z in (21.2, 28.7, 36.4):
        m.sweep("trim", o, [(0, z - 0.3), (0.5, z), (0.5, z + 0.4), (0, z + 0.6)])
    for x, y in o:
        a = math.degrees(math.atan2(y - c[1], x - c[0]))
        m.pinnacle("trim", *(c + (np.array((x, y)) - c) * 1.04), 21, 19.0, 1.3, a)
    m.balustrade("trim", o, 37, 1.1, every=3.0)
    m.pitched("tiles", polygon(o), 37, 16, eaves=-0.3)
    # the Miguelete
    t = np.array(plan["w625039852"].centroid.coords[0])
    o = np.array(circle(*t, 7.5, 8, 22.5 + turn).exterior.coords)[:-1]
    m.fronts("wall", o, 0, 51, [(8.0, Window(0.5, 2.2, "flat", depth=0.5, fill="shadow", bars=None, reveal="trim", trim=(0.15, 0.06), sill=False), 1),
                                (22.0, Window(0.5, 2.2, "flat", depth=0.5, fill="shadow", bars=None, reveal="trim", trim=(0.15, 0.06), sill=False), 1),
                                (38.0, Window(2.0, 7.0, "pointed", depth=1.0, fill="shadow", bars=None, reveal="trim", trim=(0.5, 0.25), sill=False), 1)], least=2)
    for x, y in o:
        v = (np.array((x, y)) - t)
        a = math.degrees(math.atan2(v[1], v[0]))
        m.box("wall", *(t + v * 1.0), 0, 1.5, 1.5, 51.0, a, bottom=False)
        for lo, hi in ((15.5, 30.0), (36.0, 49.0)):
            m.pinnacle("trim", *(t + v * 1.11), lo, hi - lo, 0.45, a)
    for z in (13.5, 33.5, 49.8):
        m.sweep("trim", np.array(circle(*t, 8.1, 8, 22.5 + turn).exterior.coords)[:-1], [(0, z - 0.5), (0.5, z), (0.5, z + 0.5), (0, z + 0.8)])
    m.cap("paving", circle(*t, 8.0, 8, 22.5 + turn), 51)
    m.balustrade("trim", np.array(circle(*t, 8.0, 8, 22.5 + turn).exterior.coords)[:-1], 51, 1.3, every=3.0, urn="ball")
    with m.at(*t, 51, turn):  # the bell gable on the terrace
        arch = Window(2.2, 5.0, "round", depth=1.0, fill=None, bars=None, reveal="trim", trim=(0.35, 0.15), sill=False)
        m.porch("trim", 0, 0, 0, 5.2, 2.0, 8.0, [(0, 1.2, arch)])
        m.wall("trim", (2.6, 1.0), (-2.6, 1.0), 0, 8.0, [(2.6, 1.2, arch)])
        m.gable("trim", 0, 0, 8.0, 5.6, 2.2, 1.8, wall="trim")
        m.lathe("bronze", 0, 0, [(1.05, 2.4), (0.8, 2.9), (0.55, 4.2), (0.1, 4.7)], 16)
        m.cross("dark_metal", 0, 0, 9.6, 2.2)
    # the baroque front (Puerta de los Hierros): a curved screen three storeys high, the big building in the dip between tower and nave
    with m.at(-21.6, 1.0, 0, -36):
        door = Window(3.4, 6.4, "round", depth=0.8, fill="wood", bars=None, reveal="trim", trim=(0.6, 0.3), sill=False)
        m.porch("trim", 0, 0, 0, 13.0, 3.0, 14.0, [(0, 0.1, door), (0, 9.0, Window(2.4, 3.4, "round", depth=0.7, bars=(2, 3), reveal="trim", trim=(0.4, 0.2)))])
        m.porch("trim", 0, 0, 14.0, 8.6, 2.6, 9.0, [(0, 2.0, Window(3.6, 3.6, "circle", depth=0.6, bars=(4, 4), reveal="trim", trim=(0.5, 0.25)))])
        m.porch("trim", 0, 0, 23.0, 5.6, 2.2, 6.0, [(0, 1.0, Window(1.8, 3.4, "round", depth=0.5, fill="trim", bars=None, reveal="trim", trim=(0.3, 0.15)))])
        m.gable("trim", 0, 0, 29.0, 6.0, 2.4, 1.8, wall="trim")
        for x in (-5.5, -3.0, 3.0, 5.5):
            m.column("trim", x, -2.1, 0, 7.6, 0.45)
            m.column("trim", x * 0.95, -2.0, 8.6, 4.8, 0.36)
            m.statue("trim", x, -1.5, 15.0, 2.6)
        for z, w in ((7.6, 13.4), (13.4, 13.4), (22.4, 9.2)):
            m.box("trim", 0, -0.7, z, w, 3.6, 1.0)
        for s in (-1, 1):
            m.statue("trim", s * 3.6, -0.8, 23.4, 2.6)
    p = plan["w135630266"]
    body(p, 0, 15.0, [(8.5, goth, 1)], 18, least=8, rise=9)
