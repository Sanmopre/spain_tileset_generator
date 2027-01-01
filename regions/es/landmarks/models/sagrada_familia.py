"""Sagrada Família, Barcelona (Antoni Gaudí, begun 1882): eight finished bell towers, the four evangelists, Mary, and Jesus at 172.5 m.

The Glory front (south-east) is not built yet, so it is left bare. Heights: 98 to 112 m on the two fronts, 135, 138, 172.5 m."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("sagrada_familia")
    m.material("old", "stone", colour=(168, 142, 108), contrast=1.5)
    m.material("wall", "stone", colour=(202, 184, 152), contrast=1.0)
    m.material("pale", "white_stone", colour=(218, 206, 182), contrast=0.9)
    m.material("ceramic", "white_paint", colour=(0.82, 0.82, 0.80), rough=0.2, surface="roof_tile")
    m.material("red", "white_paint", colour=(0.50, 0.05, 0.03), rough=0.3, surface="roof_tile")
    m.material("yellow", "white_paint", colour=(0.72, 0.42, 0.05), rough=0.3, surface="roof_tile")
    m.material("green", "white_paint", colour=(0.05, 0.16, 0.06), rough=0.5, surface="roof_tile")
    m.material("lamp", "white_paint", colour=(0.9, 0.9, 0.85), glow=(1.0, 0.97, 0.9), surface="light")
    out = plan["r9194723"]
    rng = np.random.default_rng(1882)

    def bell(x, y, h, r, mat, crown, z0=0.0):
        """One of the bell towers: a steep parabola, pierced by slanting louvres between ribs, a mosaic pinnacle on top."""
        body = h * 0.80
        prof = lambda z: r * np.maximum(1 - (np.maximum(z, 0) / (h * 1.02)) ** 2.3, 0.02) ** 0.72
        zs = np.linspace(z0, body, 22)
        m.lathe(mat, x, y, np.column_stack([prof(zs) * 0.93, zs]), 16)
        for k in range(12):
            a = k * math.pi / 6
            u = np.array((math.cos(a), math.sin(a)))
            q = [(x + u[0] * prof(z), y + u[1] * prof(z), z) for z in zs]
            for p0, p1 in zip(q, q[1:]):
                m.beam(mat, p0, p1, max(0.35, 0.16 * r), 0.7, ends=False)
            b = a + math.pi / 12
            n = int((body - h * 0.34) / 2.1)
            for j in range(n):   # openings with their louvres
                z = h * 0.34 + j * 2.1
                q0 = prof(z) * 0.93
                c, s = math.cos(b), math.sin(b)
                w = 2 * q0 * math.sin(math.pi / 12) * 0.52
                m.box("shadow", x + c * (q0 - 0.1), y + s * (q0 - 0.1), z, 0.3, w, 1.5, math.degrees(b), bottom=False)
                m.beam(mat, (x + c * (q0 - 0.05), y + s * (q0 - 0.05), z + 1.5), (x + c * (q0 + 0.55), y + s * (q0 + 0.55), z + 1.0), w, 0.16)
        q = prof(body)
        m.lathe(mat, x, y, [(q * 0.93, body - 0.5), (q * 1.25, body + 0.4), (q * 1.1, body + 1.2), (q * 0.7, body + 2.2)], 12)
        # the pinnacle: a bishop's ring, staff and mitre in Murano glass
        t = h - body
        m.lathe(crown, x, y, [(q * 0.66, body + 2.0), (q * 0.46, body + t * 0.30), (q * 0.60, body + t * 0.36), (q * 0.40, body + t * 0.44), (q * 0.34, body + t * 0.58)], 10)
        a = rng.uniform(0, 180)
        with m.at(x, y, body + t * 0.58, a):
            R = t * 0.17
            ring = [(R * math.cos(i * math.pi / 8), 0, R * 0.9 + R * math.sin(i * math.pi / 8)) for i in range(17)]
            m.tube("yellow", ring, R * 0.20, 8)
            m.lathe("red", 0, 0, [(0.02, R * 0.45), (R * 0.5, R * 0.9), (0.02, R * 1.35)], 10)
            for i in range(8):
                b = i * math.pi / 4
                m.dome("ceramic", (R * 1.16) * math.cos(b), 0, R * 0.9 + R * 1.16 * math.sin(b), R * 0.16, n=8)
            m.beam("ceramic", (-R * 0.9, 0, R * 2.1), (R * 0.9, 0, R * 2.1), R * 0.35)
            m.beam("ceramic", (0, 0, R * 1.9), (0, 0, t * 0.42), R * 0.35)

    def great(x, y, h, r, mat, sides=12, z0=40.0, tip=0.10, rows=16):
        """A tower over the crossing: facets that lean in, rows of three-sided windows."""
        prof = lambda z: r * (1 - ((z - z0) / (h - z0)) ** 1.5) * (1 - tip) + r * tip
        zs = np.linspace(z0, h, 26)
        turn = 180 / sides
        m.lathe(mat, x, y, np.column_stack([prof(zs), zs]), sides, turn, smooth=False)
        for k in range(sides):
            a = math.radians(turn + k * 360 / sides)
            q = [(x + prof(z) * 1.02 * math.cos(a), y + prof(z) * 1.02 * math.sin(a), z) for z in zs]
            for p0, p1 in zip(q, q[1:]):
                m.beam("pale", p0, p1, 0.55, 0.55, ends=False)
            b = a + math.pi / sides
            for j in range(rows):
                z = z0 + 9 + (h - z0) * 0.86 * j / rows
                R = prof(z) * math.cos(math.pi / sides)
                R1 = prof(z + 3.6) * math.cos(math.pi / sides)
                w = R * math.tan(math.pi / sides) * (0.62 if j % 2 else 0.5)
                c, s = math.cos(b), math.sin(b)
                P = lambda t, R, z: (x + c * (R + 0.06) - s * t, y + s * (R + 0.06) + c * t, z)
                tri = [P(-w, R, z), P(w, R, z), P(0, R1, z + 3.6)] if j % 2 else [P(-w, R1, z + 3.6), P(0, R, z), P(w, R1, z + 3.6)]
                m.faces("shadow", tri, [(0, 1, 2)])
        return prof(h)
    window = Window(2.6, 9.5, "pointed", depth=0.7, bars=(3, 7), bar="pale", reveal="pale", trim=(0.45, 0.25))
    upper = Window(2.2, 8.5, "round", depth=0.6, bars=(3, 6), bar="pale", reveal="pale", trim=(0.4, 0.2))
    rose = Window(3.6, 3.6, "circle", depth=0.6, bars=(4, 4), bar="pale", reveal="pale", trim=(0.5, 0.25))

    def fruit(x, y, z, h, mat):
        m.pinnacle("pale", x, y, z, h, 1.5)
        for k in range(6):
            a = k * 1.05
            m.dome(mat, x + 0.55 * math.cos(a), y + 0.55 * math.sin(a), z + h * 0.96 + 0.3 * (k % 2), 0.6, 0.8, 8)
        m.dome(mat, x, y, z + h + 0.4, 0.75, 1.3, 8)
    with m.at(-4.5, -0.5, 0, 45):
        # lower parts: the crypt, sacristies, cloister
        low = shapely.affinity.rotate(shapely.affinity.translate(out.buffer(-0.2), 4.5, 0.5), -45, origin=(0, 0))
        for g in shapely.get_parts(low):
            g = polygon(g.simplify(0.5))
            m.walls("wall", g, 0, 9.5)
            m.cap("pale", g, 9.5)
        # nave (to the Glory front), transept (Nativity to Passion) and the apse
        nave = shapely.box(-22.5, -49, 22.5, 0)
        high = shapely.box(-11.5, -49, 11.5, 0)
        cross = shapely.box(-35, -15, 31, 15)
        apse = shapely.Point(0, 14).buffer(21.5, quad_segs=6).intersection(shapely.box(-30, 10, 30, 60))
        m.fronts("wall", nave, 0, 32, [(5.0, window, 7.5, 1.5), (20.0, rose, 7.5, 1.5)], least=6)
        m.fronts("wall", cross, 0, 45, [(5.0, window, 7.5, 1.5), (19.0, upper, 7.5, 1.5), (33.0, upper, 7.5, 1.5)], least=6)
        m.fronts("wall", high, 30, 46, [(34.0, upper, 7.5, 1.5)], least=6)
        for x in (-17, 17):   # a gable over each bay of the aisles, fruit on top
            for y in np.arange(-45, -16, 7.5):
                m.gable("pale", x, y, 32, 7.0, 11.0, 7.0, 90, wall="wall")
                fruit(math.copysign(22.3, x), y, 30, 11.5, ("red", "yellow", "green")[int(rng.integers(3))])
                m.beam("pale", (math.copysign(21, x), y + 3.7, 32), (math.copysign(11.5, x), y + 3.7, 42), 0.8, 1.2)
        for y in np.arange(-45, -16, 7.5):
            m.spire("pale", rectangle(0, y, 9, 6.6), 46, 14)
            m.lathe("lamp", 0, y, [(0.5, 60), (0.5, 60.8), (0.05, 61.4)], 8)
            for x in (-11.5, 11.5):
                m.pinnacle("pale", x, y + 3.7, 42, 11, 1.1)
        m.pitched("pale", high, 46, 30)
        m.cap("pale", nave, 32)
        m.pitched("pale", cross, 45, 32)
        m.fronts("old", apse, 0, 42, [(6.0, Window(1.7, 8.0, "pointed", depth=0.6, bars=(2, 6), bar="pale", reveal="old", trim=(0.35, 0.2)), 1), (21.0, Window(1.7, 8.0, "pointed", depth=0.6, bars=(2, 6), bar="pale", reveal="old", trim=(0.35, 0.2)), 1),
                                        (33.5, Window(1.8, 1.8, "circle", depth=0.5, bars=(2, 2), bar="pale", reveal="old", trim=(0.3, 0.2)), 1)], least=3)
        m.pitched("pale", apse, 42, 34)
        r = np.array(polygon(apse).exterior.coords)[:-1]
        for x, y in r:
            if y > 12:
                v = np.array((x, y - 14)) / 21.5
                m.box("old", x + v[0] * 0.4, y + v[1] * 0.4, 0, 1.6, 1.3, 40, math.degrees(math.atan2(v[1], v[0])), bottom=False)
                m.pinnacle("old", x + v[0] * 0.4, y + v[1] * 0.4, 40, 14, 1.5, math.degrees(math.atan2(v[1], v[0])))
        # the six towers of the middle
        for x, y in ((-12.5, -12.5), (12.5, -12.5), (-12.5, 12.5), (12.5, 12.5)):
            great(x, y, 124, 5.8, "wall", 8, 40, 0.16, 15)
            m.lathe("ceramic", x, y, [(1.2, 123.5), (1.9, 125), (1.0, 126.5)], 10)
            for s in (-1, 1):   # the winged figure of each evangelist
                m.loft("ceramic", [[(x + s * 0.3, y - 0.5, 126), (x + s * 2.2, y - 0.3, 127.5), (x + s * 2.2, y + 0.3, 127.5), (x + s * 0.3, y + 0.5, 126)][::s], [(x + s * 0.3, y - 0.3, 130), (x + s * 3.4, y - 0.1, 134), (x + s * 3.4, y + 0.1, 134), (x + s * 0.3, y + 0.3, 130)][::s]], top="ceramic")
            m.dome("ceramic", x, y, 126.5, 1.5, 5.5, 12)
        great(0, 21, 127, 8.0, "wall", 12, 40, 0.10, 15)   # Mary, with the star
        m.lathe("ceramic", 0, 21, [(0.8, 126.5), (0.5, 131.5)], 10)
        for v in np.array([(1, 1, 1), (1, 1, -1), (1, -1, 1), (-1, 1, 1), (1, 0, 0), (0, 1, 0), (0, 0, 1)], float):
            v /= np.linalg.norm(v)
            for s in (-1, 1):
                a = np.array((0, 21, 134.2))
                b = a + v * s * 3.75
                w = np.cross(v, (0.3, 0.5, 0.8))
                w /= np.linalg.norm(w)
                u = np.cross(v, w)
                base = [a + (w * p + u * q) * 1.0 + v * s * 0.6 for p, q in ((1, 1), (-1, 1), (-1, -1), (1, -1))]
                m.faces("lamp", [*base, b], [(0, 1, 4), (1, 2, 4), (2, 3, 4), (3, 0, 4)] if s > 0 else [(1, 0, 4), (2, 1, 4), (3, 2, 4), (0, 3, 4)])
        great(0, 0, 155, 9.5, "wall", 12, 44, 0.20, 20)   # Jesus, 172.5 m with its cross of four arms
        m.lathe("ceramic", 0, 0, [(2.2, 154.5), (2.9, 156), (1.6, 158)], 12)
        m.prism("ceramic", circle(0, 0, 1.5, 8, 22.5), 157, 172.5)
        for a in (0, 90):
            m.beam("ceramic", *[(s * 6.7 * math.cos(math.radians(a)), s * 6.7 * math.sin(math.radians(a)), 165) for s in (-1, 1)], 2.8, 2.8)
            m.beam("lamp", *[(s * 6.9 * math.cos(math.radians(a)), s * 6.9 * math.sin(math.radians(a)), 165) for s in (-1, 1)], 1.7, 1.7)
        # the Nativity front (north-east): overgrown stone, three porches, the cypress with its doves
        for y, h in ((-16.5, 98), (-5.9, 107), (5.9, 107), (16.5, 98)):
            bell(33.5, y, h, 4.6, "old", "red")
        with m.at(36.5, 0, 0, 90):
            for x, w, d, top in ((0, 11.5, 9.5, 40), (-12.6, 8.5, 7.5, 28), (12.6, 8.5, 7.5, 28)):
                m.porch("old", x, 1.0, 0, w, 7.0, 13.0 if w > 10 else 11.0, [(0, 0.1, Window(w - 4.0, 9.6 if w > 10 else 7.6, "pointed", depth=3.5, fill="shadow", bars=None, reveal="old", trim=(0.9, 0.5), sill=False))])
                z0 = 13.0 if w > 10 else 11.0
                m.loft("old", [[(x - w / 2, -2.4, z0), (x + w / 2, -2.4, z0), (x + w / 2, 4.4, z0), (x - w / 2, 4.4, z0)], [(x - w / 3, -0.8, z0 + (top - z0) * 0.5), (x + w / 3, -0.8, z0 + (top - z0) * 0.5), (x + w / 3, 3.4, z0 + (top - z0) * 0.5), (x - w / 3, 3.4, z0 + (top - z0) * 0.5)],
                                [(x - 0.7, 0.6, top), (x + 0.7, 0.6, top), (x + 0.7, 2.0, top), (x - 0.7, 2.0, top)]], top="old")
                for k in range(34):   # the crowd of figures and leaves
                    t = rng.uniform(0, 1)
                    z = z0 + (top - z0) * t * 0.85
                    px = x + rng.uniform(-1, 1) * w / 2 * (1 - t) * 0.9
                    py = -2.4 + 3.0 * t
                    if k % 3:
                        m.dome("old", px, py, z, rng.uniform(0.5, 1.2), rng.uniform(0.7, 2.0), 7)
                    else:
                        m.statue("old", px, py - 0.5, z, rng.uniform(1.6, 2.6))
            for x in (-18, -7.2, 7.2, 18):
                m.lathe("old", x, -1.4, [(1.5, 0), (1.1, 1.5), (1.0, 9), (1.5, 10.5), (1.2, 12), (0.5, 20), (0.1, 24)], 10)
            m.lathe("green", 0, 0.9, [(0.6, 40), (2.0, 42), (2.1, 45), (1.4, 50), (0.1, 56)], 12)
            for k in range(14):
                a, z = k * 2.4, 42 + k * 0.85
                m.dome("ceramic", 1.95 * (1 - k * 0.045) * math.cos(a), 0.9 + 1.95 * (1 - k * 0.045) * math.sin(a), z, 0.42, 0.5, 6)
            m.cross("ceramic", 0, 0.9, 55.6, 2.6)
            m.beam("old", (-5.5, 3.5, 58), (5.5, 3.5, 58), 1.2, 2.0)   # the bridge between the middle towers
        # the Passion front (south-west): bare stone, six leaning columns like bones
        for y, h in ((-16.5, 107), (-5.9, 112), (5.9, 112), (16.5, 107)):
            bell(-36.0, y, h, 4.6, "wall", "yellow")
        with m.at(-41.0, 0, 0, -90):
            m.porch("pale", 0, 1.5, 0, 31, 4.0, 15, [(x, 0.1, Window(w, h, "flat", depth=2.0, fill="bronze", bars=None, reveal="pale", trim=(0.5, 0.2), sill=False)) for x, w, h in ((-10, 4.6, 7.0), (0, 6.4, 8.6), (10, 4.6, 7.0))])
            roof = [(-16.5, -7.5, 16.5), (0, -9.0, 25.5), (16.5, -7.5, 16.5), (16.5, 3.0, 19.0), (0, 3.0, 29.0), (-16.5, 3.0, 19.0)]
            m.faces("pale", roof, [(0, 1, 4), (0, 4, 5), (1, 2, 3), (1, 3, 4)])
            m.faces("pale", [(x, y, z - 1.4) for x, y, z in roof], [(4, 1, 0), (5, 4, 0), (3, 2, 1), (4, 3, 1)])
            m.beam("pale", (-16.5, -7.5, 15.8), (0, -9.0, 24.8), 0.6, 1.5), m.beam("pale", (0, -9.0, 24.8), (16.5, -7.5, 15.8), 0.6, 1.5)
            for x in (-14.5, -8.7, -3.0, 3.0, 8.7, 14.5):
                top = (x * 0.92, -6.6, 24.2 - abs(x) * 0.53)
                foot = (x * 1.12, -9.6, 0)
                q = [np.array(foot) * (1 - t) + np.array(top) * t for t in np.linspace(0, 1, 7)]
                for (a, b), w in zip(zip(q, q[1:]), (1.9, 1.5, 1.2, 1.2, 1.5, 2.0)):
                    m.beam("pale", a, b, w)
            for x in np.linspace(-13, 13, 9):
                m.statue("pale", x, -1.2, 9.6 if abs(x) < 4 else 8.2, 2.7)
            m.cross("dark_metal", 0, -3.0, 18, 5.5)
            for i, x in enumerate(np.linspace(-13.5, 13.5, 11)):   # the colonnade of bones above
                m.beam("pale", (x, 0.8, 19), (x, 0.8, 31 - abs(x) * 0.55), 0.8)
            m.beam("pale", (-14.5, 0.8, 23), (0, 0.8, 31.5), 1.2, 1.2), m.beam("pale", (0, 0.8, 31.5), (14.5, 0.8, 23), 1.2, 1.2)
            m.statue("gold", 0, 3.5, 58, 4.5)
            m.beam("wall", (-5.5, 3.5, 58), (5.5, 3.5, 58), 1.2, 2.0)
        # the unfinished Glory side: bare piers with their iron
        for x in np.linspace(-21, 21, 7):
            m.box("wall", x, -50.0, 0, 1.6, 2.0, 27 + 4 * (abs(x) < 15), bottom=False)
            for d in (-0.5, 0.5):
                m.beam("dark_metal", (x + d, -50, 27), (x + d, -50, 33.2 if abs(x) < 15 else 29), 0.08)
