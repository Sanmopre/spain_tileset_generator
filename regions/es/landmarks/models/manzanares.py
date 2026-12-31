"""Castillo de los Mendoza, Manzanares el Real (Juan Guas, about 1475): granite, round towers studded with balls."""
from fetch_core.build.modelkit import *


def make(m):
    body = polygon(m.outline("manzanares")["parts"][0]["rings"])
    chapel = polygon(m.outline("manzanares")["parts"][1]["rings"])
    m.material("wall", "granite", colour=(198, 178, 148), contrast=0.9)
    m.material("trim", "carved", colour=(206, 190, 164))
    turn = 23.5
    slit = Window(0.35, 1.5, "flat", depth=0.6, fill="shadow", bars=None, reveal="trim", trim=None, sill=False)
    win = Window(1.2, 2.1, "segment", depth=0.7, bars=(2, 2), bar="wood", reveal="trim", trim=(0.25, 0.08))
    gallery = Window(1.7, 2.6, "pointed", depth=0.7, fill="shadow", bars=None, reveal="trim", trim=(0.18, 0.1), sill=False)
    ball = Part()
    ball.lathe("trim", 0, 0, [(0.02, -0.24), (0.17, -0.17), (0.24, 0), (0.17, 0.17), (0.02, 0.24)], 6)

    def corbels(ring, z, out=0.55, h=1.4, gap=0.9):
        """A row of brackets carrying a parapet."""
        line = shapely.LinearRing(ring)
        n = max(6, round(line.length / gap))
        for i in range(n):
            a, b = (np.array(line.interpolate((i + k) / n, normalized=True).coords[0]) for k in (0.0, 0.02))
            m.box("trim", a[0], a[1], z, 0.4, out * 2, h, math.degrees(math.atan2(b[1] - a[1], b[0] - a[0])))

    def crown(outline, z, tower=False):
        p = polygon(outline)
        wide = polygon(p.buffer(0.55, join_style="mitre"))
        ring = np.array(p.exterior.coords)[:-1]
        corbels(ring, z)
        m.prism("wall", wide, z + 1.4, z + 2.3, top=None, bottom=True)
        m.cap("paving", wide, z + 1.5)
        m.walls("wall", polygon(wide.buffer(-0.5, join_style="mitre")).reverse() if False else [np.array(wide.buffer(-0.5, join_style="mitre").exterior.coords)[::-1]], z + 1.5, z + 2.3)
        m.sweep("wall", wide.exterior.coords[:-1], [(0, z + 2.3), (-0.5, z + 2.3)])
        m.merlons("wall", polygon(wide.buffer(-0.25, join_style="mitre")).exterior.coords[:-1], z + 2.3, 0.85, 0.75, 1.15, 0.5, 0.35)

    # the palace: a rectangle around a courtyard; the round corner towers are drawn apart
    core = polygon(body.buffer(-5.2).buffer(5.2, join_style="mitre"))
    core = max(shapely.get_parts(core), key=lambda p: p.area) if core.geom_type != "Polygon" else core
    court = polygon(body.interiors[0].coords)
    wall_top = 14.5
    solid = polygon(core.difference(court))
    m.fronts("wall", solid, 0, wall_top, [(3.0, slit, 7.0, 3), (7.0, win, 6.0, 3)], least=8, holes=False)
    # the gallery of the south front, along the top
    crown(core, wall_top)
    # courtyard: two storeys of arches
    r = np.array(court.exterior.coords)[::-1]
    arcade = Window(2.6, 4.2, "segment", depth=0.5, fill="shadow", bars=None, reveal="trim", trim=(0.2, 0.08), sill=False)
    for a, b in zip(r, r[1:]):
        m.front("wall", a, b, 0, wall_top, [(0.2, arcade, 3.4), (6.2, arcade, 3.4)])
    m.cap("paving", court, 0.05)
    # roofs around the courtyard, behind the walks
    inner = polygon(core.buffer(-2.6, join_style="mitre").difference(court))
    m.pitched("tile", inner, wall_top + 0.6, 16, rise=2.2)
    # towers
    for x, y, r0, h in ((-36.6, 2.2, 4.0, 20.0), (-22.1, -29.1, 4.3, 20.0), (-7.4, 15.4, 4.5, 20.0)):
        ring = np.array(circle(x, y, r0, 28).exterior.coords)[:-1]
        m.lathe("wall", x, y, [(r0 + 0.5, 0), (r0, 1.6), (r0, h)], 28)
        for z in (5.5, 10.0, 15.0):
            for k in range(0, 360, 90):
                a = math.radians(k + 20)
                m.box("shadow", x + (r0 - 0.1) * math.cos(a), y + (r0 - 0.1) * math.sin(a), z, 0.35, 0.3, 1.4, k + 110)
        crown(ring, h)
        # a second, narrower drum with rows of stone balls
        m.lathe("wall", x, y, [(r0 - 1.5, h + 1.5), (r0 - 1.5, h + 5.6)], 24)
        for i, z in enumerate(np.arange(h + 2.0, h + 5.4, 0.8)):
            for k in range(16):
                a = 2 * math.pi * (k + 0.5 * (i % 2)) / 16
                m.put(ball, x + (r0 - 1.45) * math.cos(a), y + (r0 - 1.45) * math.sin(a), z)
        crown(circle(x, y, r0 - 1.5, 24), h + 5.6)
    # the keep, six-sided, at the south east corner
    c = np.array((0.4, -14.6))
    ring = np.array(circle(*c, 5.6, 6, turn).exterior.coords)[:-1]
    m.fronts("wall", ring, 0, 23, [(8.0, win, 1), (17.5, win, 1)])
    crown(ring, 23)
    m.prism("wall", circle(*c, 3.4, 6, turn), 24.4, 29, top="paving")
    crown(circle(*c, 3.4, 6, turn), 29)
    # the chapel's ruined apse to the east
    m.fronts("wall", chapel, 0, 8.5, [(3.0, gallery, 4.5, 1)], least=5)
    m.cap("paving", chapel, 8.5)
    m.merlons("wall", chapel.buffer(-0.35).exterior.coords[:-1], 8.5, 0.9, 0.8, 1.0, 0.5, 0.3)
    # the Isabelline gallery on the south wall: pointed arches under the parapet
    q = np.array(core.exterior.coords)
    k = max(range(len(q) - 1), key=lambda i: math.dist(q[i], q[i + 1]) * (1 if q[i + 1][0] > q[i][0] else 0.2))
    a, b = q[k], q[k + 1]
    d = (b - a) / np.linalg.norm(b - a)
    n = np.array([d[1], -d[0]])
    m.front("trim", a + n * 0.5 + d * 4, b + n * 0.5 - d * 4, 10.6, wall_top, [(11.2, gallery, 2.3)])
    m.box("trim", *((a + b) / 2 + n * 0.25), 10.2, np.linalg.norm(b - a) - 8, 0.5, 0.4, math.degrees(math.atan2(d[1], d[0])))
    # the outer wall with its battlements
    outer = polygon(shapely.union_all([core, chapel, *(circle(x, y, r + 1) for x, y, r in ((-36.6, 2.2, 4), (-22.1, -29.1, 4.3), (-7.4, 15.4, 4.5)))]).buffer(5.5).simplify(0.4))
    ring = [np.array(outer.exterior.coords), np.array(outer.buffer(-1.4).exterior.coords)[::-1]]
    m.prism("wall", shapely.Polygon(ring[0], [ring[1]]), -1.5, 5.2, top="paving")
    m.merlons("wall", outer.buffer(-0.3).exterior.coords[:-1], 5.2, 1.0, 0.8, 1.1, 0.5, 0.35)
    m.cap("paving", outer.buffer(-1.4), 0.03)
