"""Catedral de la Almudena, Madrid (Cubas, Chueca Goitia, 1883 to 1993): neo-Gothic inside a neoclassical shell, 73 m."""
from fetch_core.build.modelkit import *


def make(m):
    parts = [p for p in m.outline("almudena")["parts"] if p["height"] and p["height"] != 10.11]
    m.footprint = shapely.union_all([polygon(p["rings"]) for p in parts]).buffer(0.5).buffer(-0.3)
    m.material("lime", "carved", colour=(222, 214, 198))
    m.material("gran", "granite", colour=(182, 178, 170), contrast=0.6)
    m.material("slates", "slate", colour=(96, 104, 114))
    win = Window(1.6, 3.2, "round", depth=0.5, bars=(2, 3), reveal="lime", trim=(0.25, 0.1), hood="")
    square = Window(1.4, 2.4, "flat", depth=0.45, reveal="lime", trim=(0.25, 0.1), hood="cornice")
    lancet = Window(2.6, 7.0, "pointed", depth=0.6, bars=(3, 5), bar="lime", reveal="lime", trim=(0.3, 0.12))
    for p in parts:
        h, low, roof = p["height"], p["min_height"] or 0.0, p["roof"]
        poly = polygon(p["rings"])
        ring = np.array(poly.exterior.coords)[:-1]
        c = (ring.min(0) + ring.max(0)) / 2
        if h in (73.0, 60.0) or low > 20 or (low == 12.0):
            continue
        rows = [(3.0, win, 5.0, 1.0)] if h < 14 else [(14.5, lancet, 7.5, 1.0)]
        m.fronts("lime" if h > 14 else "gran", poly, 0, h, rows, least=4.0)
        for z, o in ((0.0, 0.2), (h - 0.9, 0.7)):
            m.sweep("lime", ring, [(0, z), (o, z + 0.3), (o, z + 0.7), (0, z + 0.9)])
        if roof == "gabled" and h > 20:  # nave and transepts
            m.pitched("slates", poly, h, 42, eaves=0.3)
        elif roof == "gabled":
            m.pitched("tile", poly, h, 22, eaves=0.5)
        elif roof == "flat" and h > 20:
            m.cap("lead", poly, h)
            m.balustrade("lime", ring, h, 1.2, urn="ball", every=4.5)
        elif h > 20 and roof == "pyrami":
            m.pitched("slates", poly, h, 40, eaves=0.3)
        else:
            m.pitched("slates", poly, h, 16 if roof == "skilli" else 32, rise=3.0, eaves=0.2)
            if h < 14 and poly.area > 40:
                m.balustrade("lime", ring, h + 0.1, 1.0, urn="ball", every=5.0)
    # buttresses with pinnacles along the nave
    a = math.radians(5.2 + 90)
    d, n = np.array([math.cos(a), math.sin(a)]), np.array([math.sin(a), -math.cos(a)])
    for i in range(6):
        for s in (-1, 1):
            q = np.array((3.0, 22.8)) + d * (-15.5 + i * 6.3) * 1.0 + n * s * 9.0
            r = q + n * s * 8.0
            m.pinnacle("lime", *r, 11.5, 13.0, 1.4, 5)
            m.beam("lime", (*r, 17.5), (*q, 23.5), 0.7, 1.2)
            m.pinnacle("lime", *q, 25.0, 6.5, 1.0, 5)
    # dome: an octagon of eight ribs over a drum
    c = np.array((0.3, -10.55))
    m.lathe("gran", *c, [(11.6, 26), (11.6, 28.5)], 8, 27.5, smooth=False)
    drum = np.array(circle(*c, 10.6, 16, 5).exterior.coords)[:-1]
    m.fronts("lime", drum, 28, 38.5, [(30.0, Window(2.0, 6.2, "round", depth=0.7, bars=(2, 4), bar="lime", reveal="lime", trim=(0.3, 0.12)), 1)], least=1)
    for x, y in drum:
        m.pinnacle("lime", x + (x - c[0]) * 0.05, y + (y - c[1]) * 0.05, 28.5, 14.0, 1.0, math.degrees(math.atan2(y - c[1], x - c[0])))
    m.lathe("lime", *c, [(10.6, 37.8), (11.4, 38.3), (11.4, 38.9), (10.2, 39.2)], 48)
    m.dome("slates", *c, 39.0, 10.2, 16.0, 48, ribs=16, rib="lime", top=2.4)
    ln = np.array(circle(*c, 2.3, 8).exterior.coords)[:-1]
    m.fronts("lime", ln, 54.0, 61.0, [(55.4, Window(0.9, 4.0, "round", depth=0.4, fill="shadow", bars=None, reveal="lime", trim=(0.15, 0.08), sill=False), 1)], least=1)
    m.sweep("lime", ln, [(0, 60.6), (0.6, 61), (0.6, 61.4), (0, 61.6)])
    m.lathe("slates", *c, [(2.6, 61.4), (1.4, 64.0), (0.5, 68.0), (0.15, 70.0)], 8, 22.5)
    m.cross("dark_metal", *c, 69.6, 3.4, 5)
    # the north front towards the palace: two towers, and columns in two storeys between them
    m2 = Window(1.3, 2.9, "flat", depth=0.45, reveal="lime", trim=(0.22, 0.1), hood="pediment")
    bell = Window(1.7, 4.6, "round", depth=0.7, fill="shadow", bars=None, reveal="lime", trim=(0.3, 0.12), sill=False)
    with m.at(-1.4, 50.2, 0, 185.0 - 0.0):  # -y of this frame looks north
        for s in (-1, 1):
            q = [(s * 15.0 - 4.6, -4.6), (s * 15.0 + 4.6, -4.6), (s * 15.0 + 4.6, 4.6), (s * 15.0 - 4.6, 4.6)]
            m.fronts("gran", q, 0, 27, [(3.0, m2, 2), (9.0, square, 2), (15.0, m2, 2), (21.0, square, 2)])
            m.fronts("lime", q, 27, 42, [(31.0, bell, 2)])
            for z, o in ((13.0, 0.5), (26.2, 0.9), (29.2, 0.3), (41.0, 1.0)):
                m.sweep("lime", q, [(0, z), (o, z + 0.3), (o, z + 0.8), (0, z + 1.0)])
            for x, y in q:
                m.box("lime", x, y, 0, 1.3, 1.3, 41.5)
                m.pinnacle("lime", x, y, 42.0, 6.0, 1.3)
            oct_ = np.array(circle(s * 15.0, 0, 3.7, 8, 22.5).exterior.coords)[:-1]
            m.cap("lead", q, 42.0)
            m.fronts("lime", oct_, 42, 50, [(43.6, Window(1.2, 4.6, "round", depth=0.5, fill="shadow", bars=None, reveal="lime", trim=(0.18, 0.08), sill=False), 1)], least=1)
            m.sweep("lime", oct_, [(0, 49.4), (0.6, 49.9), (0.6, 50.4), (0, 50.6)])
            m.lathe("slates", s * 15.0, 0, [(3.9, 50.4), (3.7, 52.0), (2.2, 54.6), (1.2, 55.8), (1.2, 57.4), (1.5, 57.6), (0.4, 60.0), (0.1, 63.0)], 8, 22.5)
            m.cross("dark_metal", s * 15.0, 0, 62.4, 2.2)
        door = Window(3.4, 7.0, "flat", depth=1.2, fill="wood", bars=(2, 4), bar="dark_metal", reveal="lime", trim=(0.4, 0.15), hood="cornice", sill=False)
        m.wall("lime", (-10.4, 0.0), (10.4, 0.0), 0, 27, [(10.4 + x, 0.3, door) for x in (-6.4, 0, 6.4)] + [(10.4 + x, 15.6, Window(2.0, 5.0, "round", depth=0.6, reveal="lime", trim=(0.3, 0.12))) for x in (-6.4, 0, 6.4)])
        for z0, h, r in ((0.6, 11.6, 0.62), (14.4, 10.6, 0.55)):
            for x in (-9.6, -8.0, -3.9, -2.4, 2.4, 3.9, 8.0, 9.6):
                m.column("lime", x, -3.4, z0, h, r, 14)
        for z in (12.2, 25.0):
            m.prism("lime", [(-10.6, -4.4), (10.6, -4.4), (10.6, 0.2), (-10.6, 0.2)], z, z + 1.6, bottom=True)
            m.sweep("lime", [(-10.6, -4.4), (10.6, -4.4)], [(0, z + 0.9), (0.6, z + 1.2), (0.6, z + 1.7), (0, z + 1.9)], close=False)
        m.balustrade("lime", [(-10.4, -4.0), (10.4, -4.0)], 26.8, 1.3, close=False, urn="statue", every=5.2)
        m.faces("lime", [(-6.5, -0.5, 26.8), (6.5, -0.5, 26.8), (0, -0.5, 31.6), (-6.5, 1.5, 26.8), (6.5, 1.5, 26.8), (0, 1.5, 31.6)],
                [(0, 1, 2), (1, 4, 5), (1, 5, 2), (3, 0, 2), (3, 2, 5)])
        m.steps("gran", 0, -4.4, -0.4, 22, 3.4, 1.0, 5)
