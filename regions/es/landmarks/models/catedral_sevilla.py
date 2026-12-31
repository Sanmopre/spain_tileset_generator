"""Seville's cathedral (1434 to 1528) with the Giralda, the Almohad minaret of 1198 and its belfry of 1568."""
from fetch_core.build.modelkit import *


def giralda(m):
    """Drawn around its own axis: a shaft of 13.6 m, 51 m high, with the belfry and the turning statue on top."""
    m.material("almohad", "pale_brick", colour=(202, 166, 126), contrast=0.7)
    m.material("bell_stone", "carved", colour=(214, 194, 160))
    m.material("tiles", "white_paint", colour=(0.07, 0.10, 0.16), rough=0.3, surface="porcelain")
    s, H = 13.6, 50.5
    twin = Window(1.0, 2.7, "horseshoe", depth=0.7, fill="shadow", bars=None, reveal="bell_stone", trim=(0.14, 0.08), sill=False)
    niche = Window(3.4, 5.6, "pointed", depth=0.35, fill="almohad", bars=None, reveal="bell_stone", trim=(0.22, 0.1), sill=False)
    # sebka: a panel of interlaced lozenges in relief
    w, h = 3.3, 14.0
    net = Part()
    net.box("bell_stone", 0, -0.05, 0, w + 0.3, 0.1, 0.2)
    for x in (-w / 2, w / 2):
        net.box("bell_stone", x, -0.08, 0, 0.18, 0.16, h)
    net.box("bell_stone", 0, -0.08, h, w + 0.3, 0.16, 0.25)
    step = w / 3
    for k in range(-6, 16):
        for d in (1, -1):
            z0 = k * step * 1.4
            a, b = [(-w / 2, z0), (w / 2, z0 + w * 1.4)] if d > 0 else [(w / 2, z0), (-w / 2, z0 + w * 1.4)]
            t0, t1 = max(0, (0 - a[1]) / (b[1] - a[1])), min(1, (h - a[1]) / (b[1] - a[1]))
            if t1 > t0:
                p, q = ((a[0] + (b[0] - a[0]) * t, -0.06, a[1] + (b[1] - a[1]) * t) for t in (t0, t1))
                net.beam("bell_stone", p, q, 0.13, 0.12)
    c = s / 2
    corners = [(-c, -c), (c, -c), (c, c), (-c, c)]
    for a, b in zip(corners, corners[1:] + corners[:1]):
        f = [(c, 25.0, niche), (c, 34.0, niche)] + [(c + u, z, twin) for z in (13.0, 20.0, 26.2, 35.2, 42.6) for u in (-0.75, 0.75) if z < 21 or z > 40]
        m.wall("almohad", a, b, 0, H, f)
        with m.at(*a, 0, math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))):
            for x in (c - 4.45, c + 4.45):
                m.put(net, x, 0, 24.0)
                m.box("bell_stone", x, -0.05, 21.6, w + 0.2, 0.1, 0.25)
            for z in (26.2, 35.2):
                for u in (-0.75, 0.75):
                    m.box("shadow", c + u, 0.3, z, 0.8, 0.15, 2.3)
            for z in (12.6, 19.6, 24.7, 33.7, 42.2):  # the balconies
                m.box("bell_stone", c, -0.5, z, 3.4, 1.0, 0.25)
                for x in np.arange(-1.6, 1.61, 0.32):
                    m.box("bell_stone", c + x, -0.92, z + 0.25, 0.1, 0.1, 0.8)
                m.box("bell_stone", c, -0.92, z + 1.0, 3.4, 0.16, 0.14)
            blind = Window(1.0, 3.6, "horseshoe", depth=0.25, fill="almohad", bars=None, reveal="bell_stone", trim=(0.12, 0.08), sill=False)
            for i in range(10):
                m.put(blind, 0.7 + (s - 1.4) * (i + 0.5) / 10, -0.27, 45.4)
    for z, o in ((44.6, 0.25), (H - 0.6, 0.9)):
        m.sweep("bell_stone", corners, [(0, z), (o, z + 0.3), (o, z + 0.7), (0, z + 0.8)])
    m.cap("bell_stone", polygon(corners).buffer(0.9, join_style="mitre"), H + 0.15)
    m.balustrade("bell_stone", polygon(corners).buffer(0.6, join_style="mitre").exterior.coords[:-1], H + 0.15, 1.0, urn="ball", every=3.5)
    # the bells: five openings a side
    z = H + 0.1
    k = 5.9
    sq = [(-k, -k), (k, -k), (k, k), (-k, k)]
    big = Window(2.1, 6.6, "round", depth=0.9, fill=None, bars=None, reveal="bell_stone", trim=(0.2, 0.1), sill=False)
    side = Window(1.25, 4.6, "round", depth=0.9, fill=None, bars=None, reveal="bell_stone", trim=(0.15, 0.08), sill=False)
    lens = Window(1.0, 1.0, "circle", depth=0.6, fill="shadow", bars=None, reveal="bell_stone", trim=(0.15, 0.08), sill=False)
    f = [(k, z + 0.4, big)] + [(k + u, z + 0.4, side) for u in (-4.3, -2.35, 2.35, 4.3)] + [(k + u, z + 5.6, lens) for u in (-4.3, -2.35, 2.35, 4.3)]
    for a, b in zip(sq, sq[1:] + sq[:1]):
        m.wall("bell_stone", a, b, z, z + 8.4, f)
        m.pilasters("bell_stone", a, b, z, z + 8.2, [1][0] and 4, 0.4, 0.2)
        d = np.subtract(b, a) / (2 * k)
        for u in (k, k - 2.35, k + 2.35):
            p = np.add(a, d * u) + 0.75 * np.array([-d[1], d[0]])
            m.lathe("bronze", *p, [(0.75, z + 2.4), (0.62, z + 2.7), (0.45, z + 3.6), (0.3, z + 3.9), (0, z + 4.0)], 14)
    m.prism("shadow", rectangle(0, 0, 6.5, 6.5), z, z + 8.3)
    m.sweep("bell_stone", sq, [(0, z + 8.0), (0.7, z + 8.4), (0.7, z + 8.8), (0, z + 8.9)])
    m.cap("bell_stone", sq, z + 8.85)
    m.balustrade("bell_stone", sq, z + 8.85, 1.0, urn="vase", every=3.9)
    for x, y in sq:
        m.lathe("bronze", x * 1.03, y * 1.03, [(0.3, z + 9.9), (0.12, z + 10.6), (0.7, z + 11.6), (0.5, z + 12.4), (0, z + 13.4)], 10)
    # the upper bodies
    z += 8.85
    for r, h, n, open_ in ((3.9, 7.8, 4, 2), (3.0, 6.6, 4, 1), (2.5, 6.2, 16, 0), (1.7, 5.4, 16, 0)):
        ring = np.array((rectangle(0, 0, 2 * r, 2 * r) if n == 4 else circle(0, 0, r, n)).exterior.coords)[:-1]
        w = Window(1.5 if n == 4 else 0.55, h * 0.62, "round", depth=0.5, fill="shadow", bars=None, reveal="bell_stone", trim=(0.15, 0.08), sill=False)
        m.fronts("bell_stone", ring, z, z + h, [(z + h * 0.14, w, open_ or 1)], least=0.4)
        for x, y in ring:
            m.column("bell_stone", x * 1.06, y * 1.06, z, h - 0.6, 0.22, 8)
        m.sweep("bell_stone", ring, [(0, z + h - 0.7), (0.5, z + h - 0.3), (0.5, z + h), (0, z + h + 0.1)])
        m.sweep("tiles", ring, [(0.03, z + h - 1.2), (0.06, z + h - 1.15), (0.06, z + h - 0.8), (0.03, z + h - 0.75)])
        m.cap("bell_stone", ring, z + h + 0.05)
        if n == 4:
            m.balustrade("bell_stone", ring, z + h + 0.05, 0.8, urn="ball", every=2.4)
        z += h
    m.dome("bell_stone", 0, 0, z, 1.6, 1.8, 20)
    m.lathe("bronze", 0, 0, [(0.35, z + 1.7), (0.9, z + 2.4), (0.9, z + 2.8), (0.3, z + 3.5)], 14)
    m.statue("bronze", 0, 0, z + 3.4, 4.2, 150)
    m.beam("bronze", (0.9, 0.6, z + 3.8), (0.9, 0.6, z + 8.0), 0.09)
    m.faces("bronze", [(0.95, 0.6, z + 5.4), (2.1, 0.9, z + 5.6), (2.0, 0.9, z + 7.2), (0.95, 0.6, z + 7.4)], [(0, 1, 2), (0, 2, 3), (2, 1, 0), (3, 2, 0)])


def make(m):
    parts = m.outline("catedral_sevilla")["parts"]
    m.material("gothic", "stone", colour=(206, 186, 152), contrast=0.9)
    m.material("deck", "paving", colour=(196, 176, 146))
    m.material("moorish", "pale_brick", colour=(196, 158, 118), contrast=0.6)
    lancet = Window(3.0, 7.5, "pointed", depth=0.8, bars=(4, 5), bar="gothic", reveal="gothic", trim=(0.35, 0.15))
    clere = Window(3.4, 6.4, "pointed", depth=0.7, bars=(4, 4), bar="gothic", reveal="gothic", trim=(0.3, 0.12))
    square = Window(1.6, 2.6, "flat", depth=0.5, bars=(2, 3), reveal="gothic", trim=(0.25, 0.1), hood="cornice")
    keep = {i: p for i, p in enumerate(parts) if p["height"] and abs(np.mean(p["rings"][0], axis=0)[0]) < 100 and np.mean(p["rings"][0], axis=0)[1] > -90}
    ground = [polygon(p["rings"]) for p in keep.values() if polygon(p["rings"]).area > 40]
    m.footprint = shapely.union_all(ground).buffer(0.6).buffer(-0.4)

    def crest(ring, z, every=4.6, tall=5.5, least=6.0):
        """The openwork parapet, with a pinnacle every few metres."""
        ring = ccw(ring)
        for a, b in zip(ring, np.roll(ring, -1, 0)):
            L = math.dist(a, b)
            if L < 1.0:
                continue
            t = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
            with m.at(a[0], a[1], z, t):
                m.box("gothic", L / 2, 0.2, 0, L, 0.35, 0.3)
                m.box("gothic", L / 2, 0.2, 1.15, L, 0.3, 0.2)
                for i in range(int(L / 0.55)):
                    m.box("gothic", (i + 0.5) * 0.55, 0.2, 0.3, 0.14, 0.2, 0.85, bottom=False)
                    m.spire("gothic", rectangle((i + 0.5) * 0.55, 0.2, 0.3, 0.2), 1.35, 0.45)
                if L > least:
                    for i in range(round(L / every) + 1):
                        m.pinnacle("gothic", L * i / round(L / every), 0.1, 0, tall, 0.75)

    done = {43, 44, 46, 47, 49, 51}  # the Giralda has its own drawing
    domes = {i for i, p in keep.items() if p["roof"] == "dome"}
    for i, p in keep.items():
        if i in done:
            continue
        h, low = p["height"], p["min_height"] or 0.0
        poly = polygon(p["rings"])
        ring = np.array(poly.exterior.coords)[:-1]
        c = ((ring.min(0) + ring.max(0)) / 2)
        if i in domes and low > 11:
            r = (ring.max(0) - ring.min(0)).mean() / 2
            if h - low < 9 and r > 3:
                m.dome("deck", *c, low, r, h - low, 32, ribs=8, rib="gothic", top=min(1.2, r * 0.2))
                m.lathe("gothic", *c, [(1.5, h - 0.4), (1.5, h + 2.4), (1.9, h + 2.6), (0.2, h + 4.0), (0, h + 5)], 12)
            continue
        if p["roof"] == "pyrami":
            m.pinnacle("gothic", *c, 36, h - 36, 2.6)
            continue
        if p["roof"] == "gabled":  # the wings around the court of the orange trees
            wide = Window(3.2, 5.4, "horseshoe", depth=0.8, fill="shadow", bars=None, reveal="moorish", trim=(0.25, 0.1), sill=False)
            m.fronts("moorish", poly, 0, h - 5, [(0.4, wide, 5.2, 1.0)], least=9)
            m.pitched("tile", poly, h - 5, 22, eaves=0.2)
            m.merlons("moorish", poly.buffer(-0.35, join_style="mitre").exterior.coords[:-1], h - 5, 0.9, 0.55, 1.5, 0.5, 0.0)
            continue
        if h > 34 and h < 43:      # nave and crossing: the clerestory shows above the aisles
            m.walls("gothic", poly, 0, 25.4)
            m.fronts("gothic", poly, 25.4, h, [(27.0, clere, 9.0, 1.0)], least=7)
            m.cap("deck", poly, h)
            crest(ring, h, 9.0, 6.5)
        elif h > 43:
            m.prism("gothic", poly, 30, h)
        elif h > 23:
            m.fronts("gothic", poly, 0, h, [(12.5, lancet, 9.0, 1.0)], least=7)
            m.cap("deck", poly, h)
            crest(ring, h, 9.0, 6.0)
        else:
            m.fronts("gothic", poly, 0, h, [(3.2, square, 6.5, 1.5)] + ([(h - 6.0, square, 6.5, 1.5)] if h > 11.5 else []), least=6)
            m.cap("deck", poly, h)
            if h < 13:
                m.balustrade("gothic", ring, h, 1.2, urn="vase", every=6.0)
            else:
                crest(ring, h, 6.0, 3.5)
        for z in (0.0, h * 0.46, h - 1.0):
            m.sweep("gothic", ring, [(0, z), (0.35, z + 0.1), (0.35, z + 0.5), (0, z + 0.7)])
    # flying buttresses from the aisles to the nave
    nave = polygon(parts[18]["rings"])
    axis = math.radians(-4.0)
    d, n = np.array([math.cos(axis + math.radians(0.5)), math.sin(axis)]), np.array([-math.sin(axis), math.cos(axis)])
    for u in np.arange(-70, 24, 9.0):
        if -12 < u < 8:
            continue
        for s in (-1, 1):
            q = np.array((-3.0, -13.2)) + d * u + n * s * 8.0
            a, b, e = q, q + n * s * 9.0, q + n * s * 18.0
            for p0, p1, z0, z1 in ((a, b, 33.5, 28.5), (b, e, 29.5, 26.6)):
                m.beam("gothic", (*p0, z0), (*p1, z1), 0.8, 1.1)
            for w in (b, e):
                m.pinnacle("gothic", *w, 25.4, 8.0 if w is b else 6.0, 1.3, -4)
    # the west front: three doorways
    portal = Window(5.0, 11.5, "pointed", depth=2.0, fill="wood", bars=(2, 5), bar="dark_metal", reveal="gothic", trim=(1.1, 0.5), sill=False)
    small = Window(3.6, 8.0, "pointed", depth=1.6, fill="wood", bars=(2, 4), bar="dark_metal", reveal="gothic", trim=(0.8, 0.4), sill=False)
    rose = Window(5.2, 5.2, "circle", depth=0.5, bars=(6, 6), bar="gothic", reveal="gothic", trim=(0.6, 0.3), sill=False)
    west = polygon(parts[16]["rings"])
    x = west.bounds[0]
    c = west.centroid
    m.wall("gothic", (x - 0.2, c.y + 21), (x - 1.8, c.y - 21), 0, 23.5, [(21, 0.2, portal), (7, 0.2, small), (35, 0.2, small), (21, 15.4, rose)])
    m.front("gothic", (x - 1.8, c.y - 21), (x + 9, c.y - 21.7), 0, 23.5, [])
    m.front("gothic", (x + 9, c.y + 20.3), (x - 0.2, c.y + 21), 0, 23.5, [])
    for y in (-21, -14, -7, 7, 14, 21):
        m.pinnacle("gothic", x - 1.0 + 0.04 * y, c.y + y, 0 if abs(y) > 20 else 13, 32 if abs(y) > 20 else 17, 1.6)
    t = polygon(parts[44]["rings"]).centroid
    with m.at(t.x, t.y, 0, -4.2):
        giralda(m)
