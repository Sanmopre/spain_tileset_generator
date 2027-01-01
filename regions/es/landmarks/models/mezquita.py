"""Mezquita-Catedral de Córdoba (785 to 987; the cathedral in its middle 1523 to 1607): nineteen naves, the court of the orange trees, the bell tower."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("mezquita")
    m.material("wall", "stone", colour=(199, 170, 122), contrast=1.0)
    m.material("trim", "white_stone", colour=(214, 192, 152))
    m.material("red", "brick", colour=(168, 84, 58), contrast=0.6)
    m.material("tiles", "tile", colour=(165, 118, 86))
    a = 29.0
    u, v = np.array([math.cos(math.radians(a)), math.sin(math.radians(a))]), np.array([-math.sin(math.radians(a)), math.cos(math.radians(a))])
    naves = [p for k, p in plan.items() if p.area > 640 and 110 < shapely.length(p) / 2 - p.area / 113.1 < 116 and k not in ("w1249448500", "w1249448501")]
    hall = polygon(shapely.minimum_rotated_rectangle(shapely.union_all(naves)))
    ring = ccw(np.array(hall.exterior.coords))
    c = np.array(hall.centroid.coords[0])
    half = [abs(np.dot(ring[0] - c, u)), abs(np.dot(ring[0] - c, v))]

    def stepped(a0, b0, z, step=1.5):
        """Merlons in steps, as on the emir's walls."""
        a0, b0 = np.asarray(a0, float), np.asarray(b0, float)
        n = max(1, round(math.dist(a0, b0) / step))
        t = math.degrees(math.atan2(*(b0 - a0)[::-1]))
        for i in range(n):
            x, y = a0 + (b0 - a0) * (i + 0.5) / n
            for w, lo, h in ((1.0, 0, 0.4), (0.66, 0.4, 0.4), (0.32, 0.8, 0.4)):
                m.box("trim", x, y, z + lo, w, 0.45, h, t, bottom=False)
    # the outer wall with its towers, and portals with red and white arches on both long sides
    slit = Window(1.3, 2.6, "horseshoe", depth=0.5, fill="shadow", bars=None, reveal="trim", trim=(0.2, 0.08), sill=False)
    m.walls("wall", hall, 0, 10.6)
    m.sweep("trim", ring, [(0, 9.9), (0.25, 10.1), (0.25, 10.5), (0, 10.7)])
    for p, q in zip(ring, np.roll(ring, -1, axis=0)):
        stepped(p, q, 10.6)
    gate = Window(2.6, 4.4, "horseshoe", depth=0.55, fill="wood", bars=None, reveal="trim", trim=(0.2, 0.1), sill=False)
    for side in (-1, 1):  # west and east
        t = a - 90 if side < 0 else a + 90
        for i in range(10):
            s = -half[1] + 2 * half[1] * (i + 0.02) / 9.6
            x, y = c + u * side * (half[0] + 0.9) + v * s
            m.box("wall", x, y, 0, 2.6, 2.4, 11.6, t, bottom=False)
            with m.at(x, y, 0, t):
                for k in (-0.8, 0.8):
                    m.box("trim", k, -0.8, 11.6, 0.7, 0.5, 0.9, bottom=False)
            if i < 9:
                mid = s + half[1] / 9.6
                with m.at(*(c + u * side * (half[0] + 0.3) + v * mid), 0, t):
                    m.porch("trim", 0, 0, 0, 7.6, 1.0, 8.8, [(0, 0.1, gate), (-2.7, 1.0, Window(0.9, 1.9, "horseshoe", depth=0.4, fill="shadow", bars=None, reveal="red", trim=(0.14, 0.05), sill=False)),
                                                            (2.7, 1.0, Window(0.9, 1.9, "horseshoe", depth=0.4, fill="shadow", bars=None, reveal="red", trim=(0.14, 0.05), sill=False)),
                                                            *[(x, 6.5, Window(0.8, 1.4, "horseshoe", depth=0.3, fill="red", bars=None, reveal="trim", trim=None, sill=False)) for x in (-2.0, 0, 2.0)]])
                    for k in range(11):  # the voussoirs, red and white
                        b = math.radians(-12 + k * 20.4)
                        p0, p1 = [(q * math.cos(b), -0.6, 3.1 + q * math.sin(b)) for q in (1.55, 2.25)]
                        m.beam("red" if k % 2 else "trim", p0, p1, 0.62, 0.16)
                    m.box("trim", 0, -0.75, 8.1, 8.2, 0.7, 0.5)
    for i in range(9):  # the wall towards the river: arches on corbels and piers
        x, y = c - v * (half[1] + 0.8) + u * (-half[0] + 2 * half[0] * (i + 0.5) / 9)
        m.box("wall", x, y, 0, 3.0, 2.2, 11.4, a, bottom=False)
        if i < 8:
            with m.at(*(np.array((x, y)) + u * half[0] / 9 + v * 0.45), 0, a):
                m.porch("trim", 0, 0, 2.6, 4.6, 0.9, 6.2, [(0, 1.0, Window(2.4, 3.8, "flat", depth=0.5, bars=(3, 4), bar="dark_metal", reveal="trim", trim=(0.3, 0.15)))])
    # nineteen roofs side by side with their gutters
    for p in naves:
        q = np.array(shapely.minimum_rotated_rectangle(p).centroid.coords[0])
        wide = p.area / 113.1
        m.gable("tiles", *q, 9.9, wide - 0.9, 111.0, 2.7, a, wall="wall", eaves=0.0)
    m.cap("lead", polygon(hall.buffer(-0.3, join_style="mitre")), 9.88)
    # the front of the hall on the court: one arch for each nave
    edge = [c + v * half[1] - u * half[0], c + v * half[1] + u * half[0]]
    arch = Window(4.3, 6.0, "horseshoe", depth=0.45, fill="wood", bars=None, reveal="trim", trim=(0.35, 0.12), sill=False)
    with m.at(*((edge[0] + edge[1]) / 2 + v * 0.6), 0, a + 180):
        m.porch("wall", 0, 0, 0, 2 * half[0] - 1, 0.9, 10.4, [(x, 0.1, arch) for x in np.linspace(-half[0] + 4, half[0] - 4, 19)], top=None)

    # the cathedral that grew out of its middle
    goth = Window(1.9, 4.6, "round", depth=0.6, bars=(2, 4), reveal="trim", trim=(0.35, 0.15))

    def body(p, lo, hi, rows, pitch, least=4, rail=True, roof="tiles"):
        m.fronts("wall", p, lo, hi, rows, least=least)
        r = np.array(p.exterior.coords)[:-1]
        m.sweep("trim", r, [(0, hi - 0.9), (0.2, hi - 0.7), (0.6, hi - 0.2), (0.6, hi), (0, hi + 0.15)])
        if rail:
            m.balustrade("trim", r, hi, 1.1, every=3.6, urn="ball")
        m.pitched(roof, p, hi, pitch, eaves=-0.4 if rail else 0.3)
    main = rectangle(-1.0, -3.6, 58.5, 14.5, a)
    cross = rectangle(3.6, -1.6, 14.5, 43.0, a)
    for k, h in (("w1323669294", 17.0), ("w1323672585", 17.0), ("w439391530", 15.0), ("w1323230458", 17.5), ("w1323446836", 17.0)):
        body(plan[k], 9, h, [(h - 4.2, Window(1.4, 2.2, "round", depth=0.4, bars=(2, 2), reveal="trim", trim=(0.25, 0.1)), 5.0, 1)], 18, rail=False)
    body(shapely.union(main, cross), 9, 26.0, [(18.5, goth, 6.6, 2)], 24)
    for p in (main, cross):
        r = ccw(np.array(p.exterior.coords))
        for x, y in even(r, 14 if p is main else 10):
            m.pinnacle("trim", x, y, 22.5, 7.5, 1.1, a)
    for i in range(6):  # flying buttresses over the lower roofs
        for s in (-1, 1):
            q = np.array((-1.0, -3.6)) + u * (-26 + i * 5.2) + v * s * 7.4
            o = q + v * s * 7.6
            m.beam("trim", (*o, 17.5), (*q, 23.4), 0.7, 1.1)
            m.pinnacle("trim", *o, 15.0, 6.5, 1.2, a)
    k = np.array(plan["w435905173"].centroid.coords[0])
    sq = rectangle(*k, 15.5, 15.5, a)
    m.fronts("wall", sq, 24, 34, [(28.4, goth, 2)], least=4)
    r = ccw(np.array(sq.exterior.coords))
    m.sweep("trim", r, [(0, 33.1), (0.2, 33.3), (0.7, 33.8), (0.7, 34.0), (0, 34.2)])
    m.balustrade("trim", r, 34.0, 1.1, every=3.0)
    for x, y in r:
        m.pinnacle("trim", x, y, 30.0, 10.0, 1.4, a)
    m.pitched("tiles", sq, 34, 26, eaves=-0.5)
    m.lathe("trim", *k, [(1.0, 37.2), (0.9, 39.4), (1.2, 39.6), (0.1, 41.0)], 8)
    # the older chapels: the lanterns over the mihrab and the Villaviciosa chapel
    for x, y, q in ((21.3, -59.0, 7.0), (-4.8, -34.0, 4.0), (-48.8, -40.7, 3.0)):
        o = np.array(circle(x, y, q, 8, 22.5 + a).exterior.coords)[:-1]
        h = 15.0 if q > 5 else 17.0
        m.fronts("wall", o, 9, h, [(h - 3.2, Window(0.9, 1.7, "horseshoe", depth=0.35, fill="shadow", bars=None, reveal="trim", trim=(0.15, 0.06), sill=False), 2)], least=2)
        m.sweep("trim", o, [(0, h - 0.5), (0.4, h - 0.2), (0.4, h), (0, h + 0.1)])
        m.pitched("tiles", polygon(o), h, 30, eaves=0.3)
    # the court of the orange trees: wall outside, arcade inside, a lean-to roof between
    w = half[0]
    top = float(np.dot(np.array(plan["w1321904980"].centroid.coords[0]) - c, v)) + 1.3
    y0 = half[1]
    P = lambda x, y: c + u * x + v * y
    outer = [P(w, y0), P(w, top), P(-w, top), P(-w, y0)]
    for p, q in zip(outer, outer[1:]):
        p, q = np.array(p), np.array(q)
        n = np.array([(q - p)[1], -(q - p)[0]]) / math.dist(p, q)
        m.walls("wall", polygon(shapely.LineString([p - n * 0.5, q - n * 0.5]).buffer(0.5, cap_style="square")), 0, 10.6)
        m.cap("trim", polygon(shapely.LineString([p - n * 0.5, q - n * 0.5]).buffer(0.5, cap_style="square")), 10.6)
        stepped(p - n * 0.4, q - n * 0.4, 10.6)
        k = max(2, round(math.dist(p, q) / 11))
        for i in range(k + 1):
            x, y = p + (q - p) * i / k + n * 0.6
            m.box("wall", x, y, 0, 2.4, 1.8, 11.2, math.degrees(math.atan2(*(q - p)[::-1])), bottom=False)
    d = 6.0
    inner = [P(-w + d, y0 + 0.6), P(-w + d, top - d), P(w - d, top - d), P(w - d, y0 + 0.6)]
    walk = Window(3.0, 5.4, "horseshoe", depth=0.7, fill=None, bars=None, reveal="trim", trim=(0.3, 0.1), sill=False)
    for p, q in zip(inner, inner[1:]):  # (walls look right: into the court)
        p, q = np.array(p), np.array(q)
        L = math.dist(p, q)
        n = max(3, round(L / 4.0))
        m.wall("wall", p, q, 0, 7.6, [(L * (i + 0.5) / n, 0.0, walk) for i in range(n)])
        s = np.array([-(q - p)[1], (q - p)[0]]) / L
        m.wall("wall", q + s * 0.7, p + s * 0.7, 0, 7.6, [(L * (i + 0.5) / n, 0.0, Window(3.0, 5.4, "horseshoe", depth=0.0, fill=None, bars=None, reveal="trim", trim=None, sill=False)) for i in range(n)])
        for i in range(n + 1):
            m.column("trim", *(p + (q - p) * i / n - s * 0.18), 0, 3.3, 0.17, 10)
        m.sweep("trim", np.array([p, q]), [(0, 6.9), (0.3, 7.1), (0.3, 7.5), (0, 7.6)], close=False)
        ext = (q - p) / L * d
        e0, e1 = (p if p is inner[0] or np.allclose(p, inner[0]) else p - ext * 0.9), (q if np.allclose(q, inner[3]) else q + ext * 0.9)
        m.faces("tiles", [(*(p - s * 0.5), 7.5), (*(q - s * 0.5), 7.5), (*(e1 + s * (d - 1)), 9.6), (*(e0 + s * (d - 1)), 9.6)], [(0, 1, 2), (0, 2, 3)])
        m.faces("wood", [(*(p - s * 0.5), 7.42), (*(q - s * 0.5), 7.42), (*(e1 + s * (d - 1)), 9.5), (*(e0 + s * (d - 1)), 9.5)], [(2, 1, 0), (3, 2, 0)])
    yard = polygon([P(-w + d, y0 + 0.4), P(w - d, y0 + 0.4), P(w - d, top - d), P(-w + d, top - d)])
    m.cap("paving", yard, 0.06)
    for x, y in ((-28, 22), (30, 24), (2, 20)):  # fountains
        f = P(x, y0 + y)
        m.prism("trim", circle(*f, 3.4, 8, a), 0.06, 0.8)
        m.cap("glass", circle(*f, 3.0, 8, a), 0.82)
        m.lathe("trim", *f, [(0.35, 0.8), (0.2, 1.9), (0.8, 2.2), (0.75, 2.3), (0.1, 2.25)], 12)
    # the bell tower round the old minaret, 54 m
    t0 = np.array(plan["w282228343"].centroid.coords[0])
    bell = Window(1.9, 5.0, "round", depth=0.8, fill="shadow", bars=None, reveal="trim", trim=(0.3, 0.15), sill=False)
    blind = Window(1.5, 3.2, "round", depth=0.35, fill="trim", bars=None, reveal="trim", trim=(0.25, 0.1), sill=False)
    z = 0.0
    for size, hi, rows in ((11.6, 23.0, [(3.0, blind, 2), (13.0, blind, 2)]), (10.6, 33.5, [(25.4, bell, 3)]), (8.0, 41.5, [(35.0, Window(1.7, 4.0, "round", depth=0.7, fill="shadow", bars=None, reveal="trim", trim=(0.25, 0.12), sill=False), 2)]),
                           (5.6, 47.0, [(42.6, Window(1.4, 2.8, "round", depth=0.5, fill="shadow", bars=None, reveal="trim", trim=(0.2, 0.1), sill=False), 1)])):
        sq = rectangle(*t0, size, size, a)
        r = ccw(np.array(sq.exterior.coords))
        m.fronts("wall", sq, z, hi, rows, least=2)
        m.sweep("trim", r, [(0, hi - 0.9), (0.2, hi - 0.7), (0.75, hi - 0.2), (0.75, hi), (0, hi + 0.15)])
        for p, q in zip(r, np.roll(r, -1, axis=0)):
            m.pilasters("trim", p, q, z, hi - 0.9, size, 0.9, 0.25)
        m.cap("paving", sq, hi)
        m.balustrade("trim", r, hi, 1.1, every=size / 3, urn="ball")
        z = hi
    m.dome("tiles", *t0, 47.0, 2.5, 2.4, 20, top=0.5)
    m.lathe("trim", *t0, [(0.6, 49.2), (0.5, 50.6), (0.1, 51.0)], 8)
    m.statue("gold", *t0, 50.8, 3.0, a)
