"""Palacio de Carlos V, Alhambra de Granada (Pedro Machuca, 1527 on): a square of 63 m with a round court of 30 m inside."""
from fetch_core.build.modelkit import *


def make(m):
    p = m.plan("carlos_v")["r2640220"]
    m.footprint = polygon(p.exterior.coords)
    m.material("wall", "stone", colour=(201, 178, 140), contrast=1.1)
    m.material("trim", "carved", colour=(211, 192, 158))
    m.material("marble", "white_stone", colour=(198, 194, 186))
    m.material("tiles", "tile", colour=(170, 116, 82))
    ring = ccw(np.array(p.exterior.coords))
    round_low = Window(1.3, 1.3, "circle", depth=0.5, bars=None, reveal="trim", trim=(0.3, 0.12))
    flat_low = Window(1.7, 2.6, "flat", depth=0.5, bars=(2, 3), bar="dark_metal", reveal="trim", trim=(0.35, 0.15), hood="cornice")
    up = Window(1.7, 3.0, "flat", depth=0.5, bars=(2, 3), reveal="trim", trim=(0.35, 0.18), hood="pediment", balcony=0.5)
    h = 17.4
    rows = [(1.9, flat_low, 4.1, 1.2), (5.7, round_low, 4.1, 1.2), (9.9, up, 4.1, 1.2), (14.5, round_low, 4.1, 1.2)]
    m.fronts("wall", p, 0, h, rows, least=10, holes=False)
    # rusticated below: courses of cushions
    for k in range(9):
        z = 0.9 + k * 0.72
        m.sweep("wall", ring, [(0, z), (0.16, z + 0.12), (0.16, z + 0.52), (0, z + 0.62)])
    for z, o, t in ((0.0, 0.7, 0.8), (8.0, 0.8, 0.9), (h - 1.3, 1.2, 1.4)):
        m.sweep("trim", ring, [(0, z), (o * 0.6, z + t * 0.3), (o, z + t * 0.5), (o, z + t * 0.9), (0, z + t)])
    for a, b in zip(np.vstack([ring]), np.vstack([ring[1:], ring[:1]])):
        m.pilasters("trim", a, b, 0.8, 8.0, 4.1, 0.75, 0.5, margin=1.2)
        m.pilasters("trim", a, b, 8.9, h - 1.3, 4.1, 0.7, 0.4, margin=1.2)
    # the marble fronts in the middle of the south and west sides
    for a, b in zip(ring, np.vstack([ring[1:], ring[:1]])):
        mid, t = (a + b) / 2, math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
        out = (b - a) / np.linalg.norm(b - a)
        if -out[0] * 0 + out[1] < -0.9 or out[0] > 0.9:  # west and south
            with m.at(*mid, 0, t):
                door = Window(1.7, 3.8, "flat", depth=0.5, fill="wood", bars=None, reveal="marble", trim=(0.35, 0.2), sill=False, hood="pediment")
                relief = Window(1.5, 1.5, "circle", depth=0.3, fill="marble", bars=None, reveal="marble", trim=(0.25, 0.15))
                side = Window(1.6, 3.2, "flat", depth=0.5, bars=(2, 3), reveal="marble", trim=(0.3, 0.2), hood="pediment")
                m.porch("marble", 0, -0.35, 0, 15.0, 1.3, 8.2, [
                    (0, 0.1, Window(2.9, 5.6, "flat", depth=0.5, fill="wood", bars=None, reveal="marble", trim=(0.45, 0.3), sill=False, hood="pediment")),
                    (-4.6, 0.1, door), (4.6, 0.1, door), (-4.6, 5.9, relief), (4.6, 5.9, relief)])
                m.porch("marble", 0, -0.3, 8.9, 13.0, 1.1, 7.4, [
                    (0, 0.9, Window(2.6, 4.6, "round", depth=0.5, bars=(2, 4), reveal="marble", trim=(0.4, 0.25), balcony=1.0)), (-4.0, 1.1, side), (4.0, 1.1, side)])
                for x in (-7.0, -6.1, -2.7, -2.0, 2.0, 2.7, 6.1, 7.0):
                    m.column("marble", x, -1.4, 0.8, 7.0, 0.3)
                m.box("marble", 0, -1.3, 7.8, 15.6, 1.4, 0.8)
                for x in (-6.0, -5.3, -2.3, 2.3, 5.3, 6.0):
                    m.column("marble", x, -1.2, 9.0, 6.6, 0.27)
    # the round court: a ring of 32 Doric columns below, Ionic above
    c = np.array(polygon(p.interiors[0].coords).centroid.coords[0])
    R, r0 = 21.0, 15.4
    m.lathe("wall", *c, [(R, h), (R, 0)], 48)  # the wall behind the ring walk, seen from inside
    hole = circle(*c, R, 48)
    for k in range(32):
        a = math.radians(360 * (k + 0.5) / 32)
        x, y = c[0] + r0 * math.cos(a), c[1] + r0 * math.sin(a)
        m.column("marble", x, y, 0.1, 5.4, 0.42)
        m.column("marble", x, y, 8.0, 4.0, 0.3)
    for z, t in ((5.5, 1.6), (12.0, 1.4)):
        o = np.array(circle(*c, r0 + 0.55, 64).exterior.coords)
        i = np.array(circle(*c, r0 - 0.55, 64).exterior.coords)
        m.prism("trim", [o, i[::-1]], z, z + t, bottom=True)
    gallery = [np.array(circle(*c, R, 48).exterior.coords), np.array(circle(*c, r0 - 0.5, 48).exterior.coords)[::-1]]
    m.cap("paving", gallery, 7.1)
    m.cap("trim", gallery, 7.0, up=False)
    m.cap("trim", gallery, 13.3, up=False)
    m.balustrade("trim", circle(*c, r0, 32).exterior.coords[:-1], 7.1, 0.9, every=3.0)
    m.cap("paving", circle(*c, R, 48), 0.06)
    # roofs: tiles that fall towards the outer walls, flat round the court
    roof = polygon(polygon(p.exterior.coords).buffer(-0.4, join_style="mitre").difference(circle(*c, r0 - 0.6, 48)))
    m.pitched("tiles", roof, h - 0.1, 14, rise=2.0, flat="tiles")
