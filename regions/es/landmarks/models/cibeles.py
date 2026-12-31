"""Palacio de Cibeles, Madrid (Antonio Palacios, Joaquín Otamendi, 1919): white stone, pinnacles and a stepped middle tower."""
from fetch_core.build.modelkit import *


def make(m):
    parts = [polygon(p["rings"]) for p in m.outline("cibeles")["parts"] if p["name"]]
    everything = shapely.union_all(parts).buffer(0.5, join_style="mitre").buffer(-0.5, join_style="mitre")
    whole = polygon(max(shapely.get_parts(everything), key=lambda p: p.area))
    m.footprint = polygon(whole.exterior.coords).buffer(0.3)
    m.material("lime", "carved", colour=(228, 222, 210))
    m.material("slates", "slate", colour=(98, 104, 112))
    m.material("net", "steel", colour=(0.7, 0.72, 0.74), rough=0.3)
    m.material("clear", "glass", colour=(0.10, 0.13, 0.15))
    hall = parts[[round(p.area) for p in parts].index(min((round(p.area) for p in parts), key=lambda a: abs(a - 2969)))]
    body = polygon(polygon(whole.exterior.coords).difference(hall.buffer(0.2)))
    big = Window(2.6, 6.0, "round", depth=0.7, bars=(3, 4), bar="white_paint", reveal="lime", trim=(0.35, 0.15))
    tri = Window(1.1, 3.0, "round", depth=0.5, bars=(1, 3), reveal="lime", trim=(0.2, 0.12))
    top = Window(1.0, 1.9, "round", depth=0.45, bars=(1, 2), reveal="lime", trim=(0.18, 0.1))
    H = 25.0
    solid = polygon(body.exterior.coords).simplify(0.35)
    ring = np.array(solid.exterior.coords)[:-1]
    m.fronts("lime", solid, 0, H, [(1.0, big, 5.2, 0.6), (9.2, tri, 2.6, 0.6), (14.2, tri, 2.6, 0.6), (19.6, top, 1.9, 0.6)], least=3.0, holes=False)
    m.walls("lime", [np.array(hall.exterior.coords)[::-1]], 0, H)
    for z, o in ((8.0, 0.5), (13.2, 0.25), (18.6, 0.35), (H - 0.8, 0.9)):
        m.sweep("lime", ring, [(0, z), (o, z + 0.3), (o, z + 0.7), (0, z + 0.9)])
    r = np.array(solid.exterior.coords)
    for a, b in zip(r, r[1:]):  # buttresses with pinnacles between the bays
        L = math.dist(a, b)
        n = round(L / 5.2)
        t = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
        for i in range(n + 1 if L > 4 else 1):
            p = a + (b - a) * (i / n if n else 0)
            m.box("lime", p[0], p[1], 0, 1.0, 1.3, H, t)
            m.pinnacle("lime", p[0], p[1], H, 5.5, 0.9, t)
    m.balustrade("lime", ring, H + 0.05, 1.2, every=5.2)
    m.cap("lead", body, H)
    for p in shapely.get_parts(body.buffer(-3.2, join_style="mitre")):
        if p.area > 25:
            m.pitched("slates", p, H, 55, rise=4.2, flat="lead")
    # the glass roof over the inner street
    c = hall.centroid
    lo, hi = hall.bounds[:2], hall.bounds[2:]
    height = lambda x, y: H - 3 + 5.0 * min(1.0, shapely.distance(hall.exterior, shapely.Point(x, y)) / 12.0)
    cells = [q for x in np.arange(lo[0], hi[0], 4.0) for y in np.arange(lo[1], hi[1], 4.0)
             for q in [hall.intersection(shapely.box(x, y, x + 4, y + 4))] if not q.is_empty]
    for q in cells:
        m.cap("clear", q if q.geom_type == "MultiPolygon" else q, height) if q.geom_type in ("Polygon", "MultiPolygon") else None
    inside = hall.buffer(-0.1)
    for u in np.arange(lo[0] - 60, hi[0] + 60, 4.0):
        for s in (-1, 1):
            l = shapely.LineString([(u, lo[1]), (u + s * (hi[1] - lo[1]) * 0.6, hi[1])]).segmentize(6.0).intersection(inside)
            for g in shapely.get_parts(l):
                q = shapely.get_coordinates(g)
                for a, b in zip(q, q[1:]):
                    m.beam("net", (*a, height(*a) + 0.12), (*b, height(*b) + 0.12), 0.16, ends=False)

    def tower(x, y, steps, n, turn, spire, w):
        """Storeys of (radius, height), each narrower than the one below."""
        z = 0.0
        for k, (rr, h) in enumerate(steps):
            q = np.array(circle(x, y, rr, n, turn).exterior.coords)[:-1]
            side = 2 * rr * math.sin(math.pi / n)
            z0 = max(z, 0)
            f = [(z0 + d, w[k], max(1, int(side / (w[k].width + 0.3)))) for d in np.arange(1.2, h - w[k].hole[2][1] - 1.5 if len(w[k].hole) == 4 else h - 5.0, 6.2)] if w[k] else []
            m.fronts("lime", q, z0, z0 + h, f, least=0.8)
            for px, py in q:
                m.box("lime", px, py, z0, 0.8, 0.8, h, math.degrees(math.atan2(py - y, px - x)))
                m.pinnacle("lime", px, py, z0 + h, 4.6 - 0.5 * k, 0.75, math.degrees(math.atan2(py - y, px - x)))
            m.sweep("lime", q, [(0, z0 + h - 1.0), (0.7, z0 + h - 0.5), (0.7, z0 + h), (0, z0 + h + 0.1)])
            m.cap("lead", q, z0 + h + 0.05)
            m.balustrade("lime", q, z0 + h, 1.0, every=3.0)
            z = z0 + h
        rr = steps[-1][0]
        m.lathe("lime", x, y, [(rr * 0.75, z), (rr * 0.7, z + 1.5), (rr * 0.42, z + spire * 0.35), (rr * 0.42, z + spire * 0.45), (rr * 0.16, z + spire * 0.7), (0.05, z + spire)], n, turn)

    tower(-4.2, 3.1, [(9.6, 32.0), (7.6, 12.0), (5.6, 10.0), (3.6, 7.0)], 8, 17.5, 11.0, [tri, big, big, tri])
    d = np.array([math.cos(math.radians(40)), math.sin(math.radians(40))])
    e = np.array([-d[1], d[0]])
    for x, y in ((-36.1, -6.3), (-2.2, 36.5), (-22.5, 0.5), (4.0, 24.0)):
        tower(x, y, [(4.4, 31.0), (3.4, 6.5)], 8, 17.5, 6.0, [tri, tri])
    for x, y in ((-42.0, -58.0), (57.0, 45.0)):
        tower(x, y, [(5.0, 29.0), (3.8, 5.5)], 8, 22.5, 5.0, [tri, tri])
