"""Palacio Real, Madrid (Juvarra, Sacchetti, Sabatini, 1738 to 1764): granite base, giant limestone order, balustrade."""
from fetch_core.build.modelkit import *

LOW = {45: 11.0, 47: 9.0, 46: 11.0, 48: 9.0, 49: 13.0, 50: 9.0, 55: 13.0, 56: 9.5, 59: 13.0}


def make(m):
    parts = [polygon(p["rings"]) for p in m.outline("palacio_real")["parts"]]
    main = shapely.union_all([p for i, p in enumerate(parts) if i not in LOW]).buffer(0.6, join_style="mitre").buffer(-0.6, join_style="mitre")
    main = polygon(max(shapely.get_parts(main), key=lambda p: p.area)).simplify(0.45)
    big = [r for r in main.interiors if shapely.Polygon(r).area > 1500]
    main = polygon(shapely.Polygon(main.exterior, big))
    m.footprint = shapely.union_all([main, *(parts[i] for i in LOW)]).buffer(0.4)
    m.material("lime", "carved", colour=(224, 217, 203))
    m.material("gran", "granite", colour=(190, 184, 172), contrast=0.6)
    m.material("roofs", "lead", colour=(142, 136, 132))
    base = Window(1.7, 2.7, "flat", depth=0.6, bars=(4, 5), bar="dark_metal", reveal="gran", trim=(0.25, 0.08))
    mez = Window(1.5, 1.5, "flat", depth=0.5, reveal="gran", trim=(0.2, 0.08), sill=False)
    noble = [Window(1.8, 4.0, "flat", depth=0.5, bars=(2, 5), reveal="lime", trim=(0.28, 0.12), hood=h, balcony=0.9) for h in ("pediment", "arch")]
    upper = Window(1.5, 1.5, "flat", depth=0.45, reveal="lime", trim=(0.22, 0.1), sill=False)
    second = Window(1.6, 2.4, "flat", depth=0.45, reveal="lime", trim=(0.22, 0.1), hood="cornice")
    H = 27.5
    pil = Part()
    pil.box("lime", 0, -0.3, 11.2, 1.15, 0.7, 14.0)
    pil.box("lime", 0, -0.35, 10.2, 1.5, 0.9, 1.0)
    pil.box("lime", 0, -0.4, 24.0, 1.6, 1.0, 1.2)
    for ring in (main.exterior, *main.interiors):
        r = np.array(ring.coords)
        for a, b in zip(r, r[1:]):
            L = math.dist(a, b)
            n = int(L / 4.6 + 0.25)
            f = []
            for i in range(n):
                u = L * (i + 0.5) / n
                f += [(u, 1.6, base), (u, 6.6, mez), (u, 11.6, noble[i % 2]), (u, 18.2, upper), (u, 21.2, second)]
            gran = [(u, z, w) for u, z, w in f if z < 10]
            m.wall("gran", a, b, 0, 10.0, gran)
            m.wall("lime", a, b, 10.0, H, [(u, z, w) for u, z, w in f if z > 10])
            t = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
            for i in range(n + 1 if L > 3 else 0):
                p = a + (b - a) * (i / n if n else 0.5)
                m.put(pil, p[0], p[1], 0, t)
        q = ccw(r) if ring is main.exterior else ccw(r)[::-1]
        for z, prof in ((0, [(0, 0), (0.35, 0.05), (0.35, 1.0), (0, 1.1)]), (0, [(0, 9.4), (0.5, 9.7), (0.5, 10.2), (0, 10.3)]),
                        (0, [(0, 25.2), (0.5, 25.3), (0.5, 26.0), (0.8, 26.2), (1.5, 27.0), (1.5, 27.5), (0, 27.8)])):
            for (o0, z0), (o1, z1) in zip(prof, prof[1:]):  # sweep turns rings outwards by itself, a courtyard needs the inner side
                if ring is main.exterior:
                    m.sweep("lime" if z0 > 5 else "gran", q, [(o0, z0), (o1, z1)])
                else:
                    m.sweep("lime" if z0 > 5 else "gran", ccw(r), [(-o1, z1), (-o0, z0)])
    edge = polygon(main.buffer(0.4, join_style="mitre"))
    m.cap("roofs", edge, 27.7)
    m.balustrade("lime", edge.exterior.coords[:-1], 27.7, 1.7, urn="vase", every=9.2)
    for r in edge.interiors:
        m.balustrade("lime", r.coords[:-1], 27.7, 1.5, urn="ball", every=9.2)
    for p in shapely.get_parts(main.buffer(-3.0, join_style="mitre")):
        if p.area > 30:
            m.pitched("roofs", p, 27.8, 20, rise=3.4)
    for x, y in ((-30, 30), (-12, 24), (12, 27), (35, 27), (-46, 60), (56, 62), (50, 118), (-40, 112), (-14, 112), (20, 112)):
        if main.buffer(-4).contains(shapely.Point(x, y)):
            m.box("lime", x, y, 29, 1.6, 3.2, 5.0, 8)  # chimneys
    # the middle of the south front: columns, the clock and the coat of arms
    south = main.intersection(shapely.LineString([(6, -200), (6, 60)])).bounds[1]
    with m.at(6.0, south, 0, -5.0):
        for x in (-10.5, -4.2, 4.2, 10.5):
            m.box("gran", x, -1.2, 0, 2.2, 2.4, 10.2)
            m.column("lime", x, -1.2, 10.2, 14.8, 0.75, 16)
        m.prism("lime", [(-12, -2.4), (12, -2.4), (12, 0.5), (-12, 0.5)], 25.0, 27.7, bottom=True)
        gate = Window(3.6, 7.4, "round", depth=1.5, fill="shadow", bars=None, reveal="gran", trim=(0.5, 0.2), sill=False)
        for x in (-7.3, 0, 7.3):
            m.box("shadow", x, -0.12, 0.1, 3.4, 0.1, 5.6)
            m.put(gate, x, -0.25, 0)
        m.box("lime", 0, 0.4, 27.7, 11.0, 2.2, 6.4)
        with m.at(0, -0.75, 31.0):
            m.grid("white_paint", [[(1.5 * math.cos(t), 0, 1.5 * math.sin(t)) for t in np.linspace(0, 2 * np.pi, 25)], [(0.01 * math.cos(t), -0.02, 0.01 * math.sin(t)) for t in np.linspace(0, 2 * np.pi, 25)]])
            m.beam("dark_metal", (0, -0.06, 0), (0, -0.06, 1.2), 0.1)
            m.beam("dark_metal", (0, -0.06, 0), (0.8, -0.06, 0.3), 0.12)
        m.faces("lime", [(-5.8, -0.8, 34.1), (5.8, -0.8, 34.1), (0, -0.8, 36.6), (-5.8, 1.5, 34.1), (5.8, 1.5, 34.1), (0, 1.5, 36.6)], [(0, 1, 2), (1, 4, 5), (1, 5, 2), (3, 0, 2), (3, 2, 5), (4, 3, 5)])
        for x in (-7.4, 7.4):
            m.statue("lime", x, 0, 27.7, 4.0)
        for x in (-2.6, 2.6):
            m.lathe("lime", x, 0.4, [(0.5, 34.4), (0.8, 35.4), (0.3, 36.4), (0, 37)], 10)
    # wings around the Plaza de la Armería: arcades with a terrace
    arch = Window(3.0, 6.0, "round", depth=0.9, fill="shadow", bars=None, reveal="lime", trim=(0.35, 0.12), sill=False)
    small = Window(1.4, 2.4, "flat", depth=0.45, reveal="lime", trim=(0.22, 0.1), hood="cornice")
    for i, h in LOW.items():
        p = parts[i].simplify(0.4)
        if p.geom_type != "Polygon":
            continue
        ring = np.array(p.exterior.coords)[:-1]
        m.fronts("lime" if h < 10 else "gran", p, 0, h, [(0.2, arch, 4.8, 0.5)] if h < 10 else [(1.8, small, 4.4, 0.8), (7.6, small, 4.4, 0.8)], least=4.5)
        m.sweep("lime", ring, [(0, h - 0.9), (0.6, h - 0.5), (0.6, h), (0, h + 0.1)])
        if h < 10:
            m.cap("paving", p, h)
            m.balustrade("lime", ring, h, 1.1, urn="ball", every=9.6)
        else:
            m.pitched("roofs", p, h, 18, eaves=0.2)
