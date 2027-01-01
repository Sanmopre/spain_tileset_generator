"""Alcázar de Toledo (Covarrubias, Herrera, 1537 on; rebuilt after 1936): a square palace with four slate-capped towers, 60 m."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("alcazar_toledo")
    m.material("wall", "stone", colour=(197, 172, 132), contrast=0.9)
    m.material("trim", "carved", colour=(214, 198, 168))
    m.material("base", "granite", colour=(176, 166, 148))
    m.material("new", "granite", colour=(186, 166, 134), contrast=0.5)
    m.material("slates", "slate", colour=(84, 90, 100))
    grand = Window(1.9, 3.6, "flat", depth=0.5, bars=(2, 4), reveal="trim", trim=(0.35, 0.16), hood="pediment", balcony=0.9)
    plain = Window(1.5, 2.4, "flat", depth=0.5, bars=(2, 3), reveal="trim", trim=(0.25, 0.1), hood="cornice")
    small = Window(1.2, 1.5, "flat", depth=0.5, bars=(2, 2), reveal="trim", trim=(0.22, 0.08))
    arch = Window(2.2, 3.4, "round", depth=0.5, bars=(2, 3), reveal="trim", trim=(0.3, 0.14), sill=False)
    body = shapely.union_all([plan[k] for k in ("w1552568906", "w1552568907", "w1552568908")]).buffer(0.2).buffer(-0.2)
    body = polygon(max(shapely.get_parts(body), key=lambda p: p.area))
    court = polygon(body.interiors[0].coords)
    solid = polygon(body.exterior.coords)
    top = 27.0
    m.fronts("wall", solid, 0, top, [(1.6, small, 5.4, 3), (6.2, plain, 5.4, 3), (12.6, grand, 5.4, 3), (20.4, arch, 5.4, 3)], least=8)
    ring = np.array(solid.exterior.coords)[:-1]
    for z, o, h in ((0.0, 0.45, 1.0), (5.0, 0.3, 0.5), (11.6, 0.4, 0.6), (19.2, 0.4, 0.6), (top - 1.0, 1.1, 1.3)):
        m.sweep("trim", ring, [(0, z), (o, z + h * 0.3), (o, z + h * 0.8), (0, z + h)])
    m.balustrade("trim", ring, top + 0.3, 1.2, urn="ball", every=5.4)
    # the courtyard: two storeys of arches on columns
    inner = np.array(court.exterior.coords)[::-1]
    bay = Window(3.3, 6.2, "round", depth=2.6, fill="wall", bars=None, reveal="trim", trim=(0.3, 0.1), sill=False)
    for a, b in zip(inner, inner[1:]):
        m.front("trim", a, b, 0, top, [(0.3, bay, 4.3), (9.6, bay, 4.3), (20.0, plain, 4.3)])
    m.cap("paving", court, 0.06)
    for z in (8.6, 18.2, top - 0.6):
        m.sweep("trim", np.array(court.exterior.coords)[:-1], [(0, z), (-0.5, z + 0.3), (-0.5, z + 0.6), (0, z + 0.7)])
    m.lathe("bronze", 7.0, 3.0, [(1.6, 0), (1.5, 2.4), (0.5, 2.6), (0.45, 4.6), (0.05, 4.7)], 12)
    m.pitched("slates", polygon(solid.buffer(-1.5, join_style="mitre").difference(court)), top + 0.4, 30, rise=4.6, flat="lead")
    # four towers
    for k in ("w1173930255", "w1173930256", "w1173930253", "w1173930254"):
        t = polygon(shapely.minimum_rotated_rectangle(plan[k]))
        r = np.array(t.exterior.coords)[:-1]
        c = r.mean(0)
        m.fronts("wall", t, 0, 36.5, [(6.2, plain, 2, 1.5), (12.6, plain, 2, 1.5), (20.4, plain, 2, 1.5), (30.0, arch, 3, 1.0)], least=4)
        for z, o, h in ((0.0, 0.5, 1.2), (11.6, 0.4, 0.6), (19.2, 0.4, 0.6), (27.4, 0.7, 1.0), (35.6, 1.1, 1.4)):
            m.sweep("trim", r, [(0, z), (o, z + h * 0.3), (o, z + h * 0.8), (0, z + h)])
        m.cap("lead", t, 36.5)
        m.balustrade("trim", r, 36.9, 1.1, urn="ball", every=4.0)
        # the slate spire: a bell-shaped foot, then steep to a small lantern
        q = polygon(t.buffer(-1.2, join_style="mitre"))
        foot = np.array(q.exterior.coords)[:-1]
        rows = []
        for s, z in ((1.0, 36.6), (0.84, 38.4), (0.74, 40.6), (0.30, 48.8)):
            rows.append([(*(c + (v - c) * s), z) for v in foot])
        m.loft("slates", rows, top="lead")
        side = math.dist(foot[0], foot[1]) * 0.24
        turn = math.degrees(math.atan2(foot[1][1] - foot[0][1], foot[1][0] - foot[0][0]))
        lantern = rectangle(*c, side, side, turn)
        m.fronts("trim", lantern, 48.8, 51.4, [(49.1, Window(1.0, 1.8, "round", depth=0.3, fill="shadow", bars=None, reveal="trim", trim=None, sill=False), 1)], least=1)
        m.sweep("trim", lantern.exterior.coords[:-1], [(0, 51.2), (0.3, 51.4), (0.3, 51.6), (0, 51.7)])
        m.spire("slates", polygon(lantern.buffer(0.25, join_style="mitre")), 51.6, 6.0)
        m.lathe("gold", *c, [(0.05, 57.0), (0.05, 57.6), (0.3, 57.9), (0.3, 58.1), (0.05, 58.4), (0.03, 60.0)], 8)
    # the gate of the north front
    gate = Window(3.6, 6.4, "round", depth=0.8, fill="wood", bars=None, reveal="trim", trim=(0.9, 0.35), sill=False, hood="cornice")
    a, b = np.array((36.0, 41.2)), np.array((-19.5, 42.7))
    with m.at(*((a + b) / 2), 0, math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))):
        m.porch("wall", 0, -0.45, 0, 11.0, 1.9, 11.4, [(0, 0.1, gate)])
        for x in (-3.4, 3.4):
            m.column("trim", x, -1.9, 0.1, 7.2, 0.45)
        m.box("trim", 0, -1.7, 7.3, 9.0, 1.4, 1.1)
    # the army museum of 2010 on the north side: low, plain, of the same stone
    for k, h in (("w1552572679", 9.0), ("w1552572682", 11.0)):
        p = plan[k]
        m.fronts("new", p, 0, h, [(h - 4.2, Window(0.9, 2.6, "flat", depth=0.6, bars=None, reveal="new", trim=None, sill=False), 3.2)], least=10)
        r = np.array(p.exterior.coords)[:-1]
        m.sweep("new", r, [(0, h), (0, h + 0.9), (-0.4, h + 0.9), (-0.4, h)])
        m.cap("concrete", p, h + 0.02)
