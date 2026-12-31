"""Plaza de España, Seville (Aníbal González, 1929): a half circle of brick arcades and tiles between two towers of 74 m."""
from fetch_core.build.modelkit import *


def make(m):
    parts = [p | {"poly": polygon(p["rings"])} for p in m.outline("plaza_espana")["parts"] if p["height"] and p["height"] != 74.0]
    m.footprint = shapely.union_all([p["poly"] for p in parts]).buffer(0.8).buffer(-0.5)
    m.material("brick", "pale_brick", colour=(196, 134, 92), contrast=0.8)
    m.material("cream", "carved", colour=(224, 206, 172))
    m.material("azulejo", "white_paint", colour=(0.08, 0.17, 0.36), rough=0.25, surface="porcelain")
    m.material("tiles2", "tile", colour=(172, 110, 78))
    arch = Window(2.7, 5.6, "round", depth=1.2, fill="shadow", bars=None, reveal="cream", trim=(0.3, 0.12), sill=False)
    win = Window(1.5, 2.8, "flat", depth=0.5, reveal="cream", trim=(0.25, 0.1), hood="cornice", balcony=0.6)
    twin = Window(1.2, 2.4, "round", depth=0.5, reveal="cream", trim=(0.2, 0.1))
    for p in parts:
        h, low, poly = p["height"], p["min_height"] or 0.0, p["poly"]
        ring = np.array(poly.exterior.coords)[:-1]
        if h in (30.0, 40.0, 60.0):
            continue
        poly2 = poly.simplify(0.3)
        if h == 6.0:  # the gallery in front: arches on pairs of marble columns, a terrace above
            m.fronts("brick", poly2, 0, 6.6, [(0.1, arch, 3.9, 0.3)], least=6)
            m.cap("paving", poly, 6.6)
            m.sweep("cream", ring, [(0, 5.9), (0.5, 6.2), (0.5, 6.6), (0, 6.8)])
            m.sweep("azulejo", ring, [(0.02, 5.6), (0.05, 5.62), (0.05, 5.86), (0.02, 5.9)])
            m.balustrade("cream", ring, 6.6, 1.1, urn="ball", every=7.8)
            continue
        rows = [(1.2, twin, 4.0, 0.8), (7.6, win, 4.0, 0.8)] + ([(13.4, twin, 4.0, 0.8)] if h > 18 else []) + ([(18.0, twin, 4.0, 0.8)] if h > 23 else [])
        rows = [r for r in rows if r[0] > low]
        m.fronts("brick", poly2, low, h, rows, least=4)
        for z, o in ((6.6, 0.3), (12.4, 0.35), (h - 0.9, 0.8)):
            if low < z < h:
                m.sweep("cream", ring, [(0, z), (o, z + 0.25), (o, z + 0.6), (0, z + 0.8)])
        if poly.area < 60:   # turrets of the middle building
            m.pitched("azulejo" if h > 25 else "tiles2", poly, h, 48, eaves=0.3)
            c = poly.centroid
            m.lathe("cream", c.x, c.y, [(0.5, h + 4), (0.2, h + 5), (0.5, h + 5.6), (0, h + 7)], 10)
        elif p["roof"] in ("gabled", "hipped", "pyrami", "skilli") or h < 15:
            m.pitched("tiles2", poly, h, 26, rise=5.0, eaves=0.6)
        else:
            m.pitched("tiles2", poly, h, 18, rise=2.2, eaves=0.2, flat="paving")
            m.balustrade("cream", ring, h, 1.2, urn="vase", every=6.0)
    # the two towers
    for c in ((-12.8, -135.65), (-119.2, 85.15)):
        with m.at(*c, 0, 26.0):
            tall = Window(1.8, 6.0, "round", depth=0.7, fill="shadow", bars=None, reveal="cream", trim=(0.3, 0.12), sill=False)
            pair = Window(1.3, 3.0, "round", depth=0.5, reveal="cream", trim=(0.2, 0.1))
            z = 0.0
            for r, h, f in ((5.6, 34.0, [(2.0, arch, 1), (10.5, win, 2), (17.0, pair, 2), (24.0, tall, 2)]), (4.6, 14.0, [(36.5, tall, 2)])):
                q = [(-r, -r), (r, -r), (r, r), (-r, r)]
                m.fronts("brick", q, z, z + h, f)
                for x, y in q:
                    m.box("cream", x, y, z, 1.1, 1.1, h - 0.6)
                for k in ((9.0, 15.5, 22.5) if z == 0 else ()):
                    m.sweep("cream", q, [(0, k), (0.35, k + 0.2), (0.35, k + 0.6), (0, k + 0.8)])
                    m.sweep("azulejo", q, [(0.02, k - 0.7), (0.06, k - 0.68), (0.06, k - 0.1), (0.02, k)])
                z += h
                m.sweep("cream", q, [(0, z - 1.2), (0.6, z - 0.8), (1.0, z - 0.4), (1.0, z), (0, z + 0.1)])
                m.cap("paving", polygon(q).buffer(0.9, join_style="mitre"), z + 0.02)
                m.balustrade("cream", polygon(q).buffer(0.6, join_style="mitre").exterior.coords[:-1], z, 1.1, urn="vase", every=4.2)
            o = np.array(circle(0, 0, 3.4, 8, 22.5).exterior.coords)[:-1]
            m.fronts("brick", o, z, z + 9.5, [(z + 1.5, Window(1.3, 5.4, "round", depth=0.5, fill="shadow", bars=None, reveal="cream", trim=(0.2, 0.1), sill=False), 1)], least=1)
            for x, y in o:
                m.column("cream", x * 1.08, y * 1.08, z, 8.4, 0.25, 8)
            m.sweep("cream", o, [(0, z + 8.6), (0.7, z + 9.0), (0.7, z + 9.5), (0, z + 9.6)])
            z += 9.5
            m.lathe("azulejo", 0, 0, [(3.3, z), (3.2, z + 1.4), (2.4, z + 3.2), (1.3, z + 4.4), (0.9, z + 5.0)], 24)
            m.lathe("cream", 0, 0, [(0.9, z + 4.8), (0.9, z + 7.4), (1.3, z + 7.7), (0.5, z + 9.2), (0.2, z + 11.0), (0.5, z + 11.8), (0, z + 13.0)], 12)
            m.cross("dark_metal", 0, 0, z + 12.4, 3.6)
    # the gate of the middle building, towards the square
    a, b = np.array((68.0, 29.6)), np.array((61.0, 44.2))
    gate = Window(4.4, 10.5, "round", depth=1.8, fill="shadow", bars=None, reveal="cream", trim=(0.7, 0.3), sill=False)
    d = (b - a) / np.linalg.norm(b - a)
    n = np.array([-d[1], d[0]])
    p, q = b + n * 1.6 + d * 2, a + n * 1.6 - d * 2
    m.front("cream", p, q, 0, 21, [(0.2, gate, 1), (14.0, win, 3)])
    m.front("cream", q, q - n * 3, 0, 21, [])
    m.front("cream", p - n * 3, p, 0, 21, [])
    m.cap("paving", [p, q, q - n * 3, p - n * 3], 21)
    t = math.degrees(math.atan2(*(q - p)[::-1]))
    for k in (0.08, 0.26, 0.74, 0.92):
        c = p + (q - p) * k + n * 0.9
        m.column("cream", *c, 0, 14, 0.5, 14)
        m.statue("cream", *c, 14.0, 3.0, t)
    m.balustrade("cream", [p, q], 21, 1.2, close=False, urn="vase", every=4)
    # bridges over the canal, with tiled railings
    centre = np.array((-3.4, -26.0))
    for x, y in ((-37.0, 82.0), (40.0, -64.0), (14.0, 40.0), (37.0, -6.0)):
        a = math.atan2(y - centre[1], x - centre[0])
        with m.at(x, y, 0, math.degrees(a) - 90):
            L, W = 22.0, 5.0
            u = np.linspace(-L / 2, L / 2, 15)
            top = 2.4 * np.cos(u / L * np.pi) + 0.15
            m.grid("paving", [[(-W / 2, s, z) for s, z in zip(u, top)][::-1], [(W / 2, s, z) for s, z in zip(u, top)][::-1]])
            for s in (-1, 1):
                x0 = s * W / 2
                w = [[(x0, k, max(0.0, z - 0.9) * 0.9) for k, z in zip(u, top)], [(x0, k, z) for k, z in zip(u, top)]]
                w = w if s > 0 else [r[::-1] for r in w]
                m.grid("brick", w, smooth=False)
                rail = [[(x0 + s * 0.1, k, z) for k, z in zip(u, top)], [(x0 + s * 0.1, k, z + 1.0) for k, z in zip(u, top)]]
                m.grid("azulejo", rail if s > 0 else [r[::-1] for r in rail], smooth=False)
                back = [[(x0 - s * 0.1, k, z) for k, z in zip(u, top)], [(x0 - s * 0.1, k, z + 1.0) for k, z in zip(u, top)]]
                m.grid("azulejo", back if s < 0 else [r[::-1] for r in back], smooth=False)
                m.tube("cream", [(x0, k, z + 1.03) for k, z in zip(u, top)], 0.16, 6)
                for k in (0, 7, 14):
                    m.box("cream", x0, u[k], top[k] - 0.1, 0.5, 0.5, 1.5)
                    m.lathe("cream", x0, u[k], [(0.12, top[k] + 1.4), (0.3, top[k] + 1.8), (0.05, top[k] + 2.3)], 8)
