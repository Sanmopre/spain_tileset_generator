"""Basílica de San Francisco el Grande, Madrid (Cabezas, Sabatini, 1784): a rotunda with a dome 33 m wide and 58 m high."""
from fetch_core.build.modelkit import *


def make(m):
    parts = m.outline("san_francisco")["parts"]
    church = polygon(next(p for p in parts if p["height"])["rings"])
    convent = [polygon(p["rings"]) for p in parts if not p["height"] and len(p["rings"]) != 1] + [polygon(p["rings"]) for p in parts if not p["height"] and 200 < polygon(p["rings"]).area < 900]
    m.footprint = shapely.union_all([church, *convent]).buffer(0.3)
    m.material("ochre", "plaster", colour=(208, 184, 148))
    m.material("gran", "granite", colour=(186, 178, 164), contrast=0.6)
    m.material("copper", "lead", colour=(138, 152, 152))
    win = Window(1.5, 2.6, "flat", depth=0.45, reveal="gran", trim=(0.25, 0.1), hood="cornice")
    thermal = Window(3.0, 2.6, "round", depth=0.5, bars=(3, 2), reveal="gran", trim=(0.3, 0.1))
    m.fronts("ochre", church, 0, 14, [(3.0, win, 5.5), (9.3, thermal, 7.0, 1.0)], least=5)
    ring = np.array(church.exterior.coords)[:-1]
    for z, o in ((0.0, 0.3), (7.6, 0.25), (13.2, 0.9)):
        m.sweep("gran", ring, [(0, z), (o, z + 0.3), (o, z + 0.7), (0, z + 0.9)])
    m.pitched("copper", church, 14, 14, rise=3.0)
    c = np.array((0.6, -0.2))  # the axis of the great dome, from the photo
    R = 18.6
    m.lathe("ochre", *c, [(R + 1.2, 8), (R + 1.2, 19.5)], 64)
    m.lathe("gran", *c, [(R + 1.2, 19.0), (R + 2.0, 19.5), (R + 2.0, 20.0), (R, 20.3)], 64)
    n = 32
    drum = np.array(circle(*c, R, n).exterior.coords)[:-1]
    light = Window(1.8, 4.6, "round", depth=0.7, bars=(2, 4), reveal="gran", trim=(0.25, 0.12))
    for i in range(n):
        m.front("ochre", drum[i], drum[(i + 1) % n], 19.5, 28.0, [(21.4, light, 1)] if i % 2 == 0 else [])
        a = 2 * math.pi * i / n
        m.box("gran", c[0] + (R + 0.2) * math.cos(a), c[1] + (R + 0.2) * math.sin(a), 20, 0.9, 0.9, 7.6, math.degrees(a))
    m.lathe("gran", *c, [(R, 27.4), (R + 0.9, 27.9), (R + 0.9, 28.5), (R - 0.5, 28.8)], 64)
    m.lathe("copper", *c, [(R - 0.2, 28.8), (R - 0.4, 30.5), (R - 1.4, 31.4)], 64)
    m.dome("copper", *c, 31.2, R - 1.4, 15.8, 64, ribs=32, rib="copper", top=3.2)
    m.lathe("ochre", *c, [(3.1, 46.6), (3.1, 52.0)], 24)
    for i in range(8):
        a = math.radians(45 * i)
        m.box("glass", c[0] + 3.05 * math.cos(a), c[1] + 3.05 * math.sin(a), 47.8, 0.2, 1.0, 3.2, math.degrees(a))
        m.column("gran", c[0] + 3.4 * math.cos(a + 0.39), c[1] + 3.4 * math.sin(a + 0.39), 46.8, 5.0, 0.24, 8)
    m.lathe("gran", *c, [(3.1, 51.8), (3.8, 52.1), (3.8, 52.5), (3.0, 52.7)], 24)
    m.dome("copper", *c, 52.6, 3.0, 2.6, 24, ribs=8)
    m.cross("dark_metal", *c, 55.0, 3.6, 98)
    # chapels with small domes around the rotunda, two bell towers beside the front
    for k in range(6):
        a = math.radians(-152 + 52 * k + (26 if k > 2 else 0))
        x, y = c + 24.6 * np.array([math.cos(a), math.sin(a)])
        if church.contains(shapely.Point(x, y).buffer(3)):
            m.lathe("ochre", x, y, [(4.0, 14), (4.0, 17.6)], 24)
            m.lathe("gran", x, y, [(4.0, 17.2), (4.5, 17.5), (4.5, 17.9), (3.8, 18)], 24)
            m.dome("copper", x, y, 18, 3.8, 3.4, 24, ribs=8, top=0.8)
            m.lathe("gran", x, y, [(0.8, 21.2), (0.8, 22.6), (0, 23.6)], 10)
    front = math.radians(8)  # it faces the street to the east
    d, s = np.array([math.cos(front), math.sin(front)]), np.array([-math.sin(front), math.cos(front)])
    bell = Window(1.7, 3.6, "round", depth=0.6, fill="shadow", bars=None, reveal="gran", trim=(0.25, 0.1))
    for k in (-1, 1):
        x, y = c + d * 25.0 + s * k * 15.5
        q = np.array(rectangle(x, y, 6.2, 6.2, 8).exterior.coords)[:-1]
        m.fronts("ochre", q, 0, 27, [(3.5, win, 1), (9.3, win, 1), (20.0, bell, 1)])
        for z, o in ((13.6, 0.7), (18.0, 0.4), (25.8, 0.8)):
            m.sweep("gran", q, [(0, z), (o, z + 0.3), (o, z + 0.7), (0, z + 0.9)])
        for p in q:
            m.box("gran", *p, 0, 0.9, 0.9, 26, 8)
        m.lathe("copper", x, y, [(3.6, 27), (3.4, 28.5), (2.2, 30.4), (1.3, 31.2), (1.3, 32.6), (1.7, 32.8), (0.3, 34.4), (0.05, 36.5)], 8, 23)
        m.cross("dark_metal", x, y, 36.0, 1.8, 98)
    # the portico: three arches between pilasters, a balustrade above
    p0, p1 = c + d * 29.5 - s * 13, c + d * 29.5 + s * 13
    gate = Window(4.0, 7.2, "round", depth=1.6, fill="wood", bars=(2, 4), bar="dark_metal", reveal="gran", trim=(0.5, 0.2), sill=False)
    m.front("ochre", p0, p1, 0, 17.5, [(0.6, gate, 3, 3.0), (10.4, Window(2.2, 4.0, "round", depth=0.6, reveal="gran", trim=(0.35, 0.12), hood="pediment"), 3, 3.0)])
    m.pilasters("gran", p0, p1, 0, 16.5, 4, 1.2, 0.45, 0.8)
    back = [p1 - d * 9, p0 - d * 9]
    m.front("ochre", p1, back[0], 0, 17.5, [])
    m.front("ochre", back[1], p0, 0, 17.5, [])
    box = np.array([p0, p1, *back])
    m.sweep("gran", box, [(0, 16.4), (0.9, 16.9), (0.9, 17.5), (0, 17.7)])
    m.cap("copper", box, 17.6)
    m.balustrade("gran", [p0, p1], 17.6, 1.2, close=False, urn="statue", every=6.5)
    m.steps("gran", *(c + d * 29.5), 0, 22, 4.0, 1.2, 6, math.degrees(math.atan2(s[1], s[0])))
    for p in convent:
        m.fronts("ochre", p, 0, 11.5, [(2.0, win, 4.5), (7.2, win, 4.5)], least=4)
        m.pitched("tile", p, 11.5, 22, eaves=0.5)
