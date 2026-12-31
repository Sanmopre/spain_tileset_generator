"""Plaza de toros de Las Ventas, Madrid (José Espeliú, 1929): neo-Mudéjar brick, horseshoe arches and glazed tiles."""
from fetch_core.build.modelkit import *

N = 60  # bays around


def make(m):
    parts = m.outline("las_ventas")["parts"]
    cx, cy, R, top = -9.1, 6.1, 61.9, 21.0
    m.footprint = shapely.union_all([circle(cx, cy, R + 1.5, 60), circle(24.9, -52, 17), circle(-73.8, -7.6, 11), circle(-35.7, -53, 7),
                                     circle(54.6, 4.4, 7), circle(37.2, 52, 11), *(polygon(parts[i]["rings"]) for i in (9, 78))])
    m.material("brick", "brick", colour=(174, 118, 92), contrast=0.7)
    m.material("trim", "carved", colour=(206, 184, 150))
    m.material("azulejo", "white_paint", colour=(0.09, 0.16, 0.26), rough=0.25, surface="porcelain")
    m.material("sand", "sand", colour=(203, 178, 132))
    m.material("red", "wood", colour=(0.26, 0.022, 0.016))
    m.material("seat", "concrete", colour=(196, 190, 180))
    ground = Window(2.7, 4.3, "horseshoe", depth=0.6, bars=(3, 3), bar="dark_metal", reveal="trim", trim=(0.35, 0.12), sill=False)
    pair = Window(1.25, 3.0, "horseshoe", depth=0.5, bars=(2, 3), bar="white_paint", reveal="trim", trim=(0.2, 0.1))
    small = Window(0.8, 1.7, "round", depth=0.45, bars=(1, 2), bar="white_paint", reveal="trim", trim=(0.14, 0.08))
    a = 2 * np.pi * np.arange(N + 1) / N
    ring = lambda r: np.column_stack([cx + r * np.cos(a[:-1]), cy + r * np.sin(a[:-1])])
    side = 2 * R * math.sin(math.pi / N)
    bay = Part()  # one bay of the outer wall, from x = 0 to its width
    bay.wall("brick", (0, 0), (side, 0), 0, top, [(side / 2, 0.5, ground)] + [(side / 2 + s * 1.05, z, pair) for s in (-1, 1) for z in (6.6, 11.6)]
             + [(side / 2 + s * 1.35, 16.6, small) for s in (-1, 0, 1)])
    for x in (0,):
        bay.box("brick", x, -0.25, 0, 1.0, 0.9, top - 0.6)
        bay.box("trim", x, -0.3, top - 2.0, 1.25, 1.1, 0.5)
    for z, h, out in ((5.6, 0.45, 0.4), (10.6, 0.4, 0.35), (15.6, 0.4, 0.35), (top - 0.6, 0.6, 0.6)):
        bay.box("trim", side / 2, -out / 2 + 0.05, z, side, out, h)
    for z in (10.05, 15.1):  # bands of glazed tiles under the sills
        bay.box("azulejo", side / 2, -0.02, z, side - 1.2, 0.1, 0.5)
    outer = ring(R)
    for i in range(N):
        p, q = outer[i], outer[(i + 1) % N]
        m.put(bay, p[0], p[1], 0, math.degrees(math.atan2(q[1] - p[1], q[0] - p[0])))
    # the ring of galleries: roof, columns and two rows of arches towards the arena
    prof = lambda *q: [(r, z) for r, z in q]
    m.lathe("tile", cx, cy, prof((R + 0.9, top - 0.15), (58.4, top + 2.1)), N, smooth=False)
    m.lathe("tile", cx, cy, prof((58.4, top + 2.1), (54.2, top - 0.2)), N, smooth=False)
    m.lathe("trim", cx, cy, prof((54.4, top - 0.4), (R + 0.6, top - 0.4)), N, smooth=False)
    arch = Window(4.0, 3.6, "horseshoe", depth=0.45, fill=None, bars=None, reveal="trim", trim=(0.25, 0.1), sill=False)
    inner = ring(55.4)[::-1]
    low = Window(4.0, 3.2, "segment", depth=0.45, fill=None, bars=None, reveal="trim", trim=(0.2, 0.08), sill=False)
    for i in range(N):
        p, q = inner[i], inner[(i + 1) % N]
        w = math.dist(p, q)
        m.wall("brick", p, q, 11.4, top - 0.4, [(w / 2, 11.9, low), (w / 2, 16.4, arch)])
        m.beam("dark_metal", (*p, 17.3), (*q, 17.3), 0.07)
        m.beam("dark_metal", (*p, 12.8), (*q, 12.8), 0.07)
    m.lathe("seat", cx, cy, prof((55.4, 16.0), (R - 0.3, 16.0)), N)
    m.lathe("shadow", cx, cy, prof((R - 0.5, 11.4), (R - 0.5, top)), N)  # the back wall of the galleries, seen from inside
    m.lathe("brick", cx, cy, [(R - 0.6, top), (R - 0.6, 11.4)], N)
    # seats: steps of stone, aisles, then the red fences and the sand
    q, r, z = [], 32.0, 2.0
    while r < 55.4:
        rise = 0.41 if r < 46.5 else 0.33
        q += [(r, z), (r, z + rise)]
        z += rise
        r += 0.82
        if 46.2 < r < 47.0:
            q += [(r, z)]
            r += 1.4
    q.append((55.4, z))
    # seen from the centre: the profile runs outwards and up, so the surface faces up and inwards
    k = np.array(q)
    b = 2 * np.pi * np.arange(120) / 120
    for i in range(len(k) - 1):
        m.grid("seat", np.stack([np.column_stack([cx + rr * np.cos(-b), cy + rr * np.sin(-b), np.full(120, zz)]) for rr, zz in k[i:i + 2]]), smooth=False, close=True)
    for i in range(20):  # stairs between the blocks of seats
        t = 2 * math.pi * (i + 0.5) / 20
        d = np.array([math.cos(t), math.sin(t)])
        m.beam("trim", (cx + 32 * d[0], cy + 32 * d[1], 2.15), (cx + 46.4 * d[0], cy + 46.4 * d[1], 9.45), 1.0, 0.3)
        if i % 2 == 0:
            m.box("shadow", cx + 38 * d[0], cy + 38 * d[1], 4.2, 1.8, 1.4, 2.0, math.degrees(t) + 90)
    for r, z0, z1 in ((30.0, 0, 1.45), (32.0, 0, 2.05)):
        for s, rr in ((1, r + 0.06), (-1, r - 0.06)):
            pts = [np.column_stack([cx + rr * np.cos(s * b), cy + rr * np.sin(s * b), np.full(120, z)]) for z in (z0, z1)]
            m.grid("red", np.stack(pts), close=True)
        m.lathe("red", cx, cy, [(r + 0.08, z1), (r - 0.08, z1)], 120)
    m.cap("sand", circle(cx, cy, 31.9, 90), 0.04)
    m.material("line", "white_paint", colour=(0.75, 0.73, 0.68))
    for r in (20.0, 23.0):
        m.lathe("line", cx, cy, [(r + 0.06, 0.06), (r - 0.06, 0.06)], 90)
    # the gates: towers with a great horseshoe arch
    great = Window(6.0, 11.0, "horseshoe", depth=1.6, fill="wood", bars=(2, 6), bar="dark_metal", reveal="trim", trim=(0.7, 0.3), sill=False)
    for x, y, w, d, h, main in ((24.9, -52.0, 24, 14, 25.5, True), (-73.8, -7.6, 18, 11, 24.0, False), (-35.7, -53.0, 9.5, 9.5, 23.0, False),
                                (54.6, 4.4, 9, 10, 23.0, False), (37.2, 52.0, 18, 12, 24.0, False)):
        turn = math.degrees(math.atan2(y - cy, x - cx)) + 90
        with m.at(x, y, 0, turn):
            body = rectangle(0, 0, w, d)
            c = [(-w / 2, -d / 2), (w / 2, -d / 2), (w / 2, d / 2), (-w / 2, d / 2)]
            f = [(w / 2, 0.2, great if w > 12 else ground)] + [(w / 2 + s * w * 0.4, z, pair) for s in (-1, 1) for z in (3, 9, 15) if w > 12] \
                + [(w / 2 + i * 1.5, h - 5.0, small) for i in (-2, -1, 0, 1, 2) if w > 12 or abs(i) < 2]
            m.wall("brick", c[0], c[1], 0, h, f)
            for a0, b0 in zip(c[1:], c[2:] + c[:1]):
                m.front("brick", a0, b0, 0, h, [(z, pair, 4.0, 1.0) for z in (6.6, 11.6, 16.6)])
            for z in (5.6, h - 6.4, h - 0.5):
                m.sweep("trim", c, [(0, z), (0.35, z + 0.1), (0.35, z + 0.45), (0, z + 0.5)])
            m.sweep("azulejo", c, [(0.02, h - 7.2), (0.05, h - 7.1), (0.05, h - 6.6), (0.02, h - 6.5)])
            m.pitched("tile", body, h, 24, eaves=0.8)
            if main:
                for s in (-1, 1):  # two turrets
                    m.box("brick", s * (w / 2 + 1.4), -d / 2 + 2.6, 0, 5.2, 5.2, h + 4, bottom=False)
                    for z in (6, 12, 18, 24):
                        m.sweep("trim", np.array(rectangle(s * (w / 2 + 1.4), -d / 2 + 2.6, 5.2, 5.2).exterior.coords)[:-1], [(0, z), (0.3, z + 0.1), (0.3, z + 0.4), (0, z + 0.5)])
                    m.pitched("tile", rectangle(s * (w / 2 + 1.4), -d / 2 + 2.6, 5.2, 5.2), h + 4, 35, eaves=0.6)
    # corrals and stables to the north west
    for i in (9, 78):
        p = parts[i]
        m.fronts("brick", p["rings"], 0, 6.5, [(1.2, pair, 4.5, 1.0)])
        m.pitched("tile", p["rings"], 6.5, 20, eaves=0.5)
