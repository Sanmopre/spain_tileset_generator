"""Museo Guggenheim Bilbao (Frank Gehry, 1997): limestone blocks and titanium petals round a 50 m atrium, the boat along the river."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("guggenheim")
    m.material("titan", "lead", colour=(196, 186, 168), contrast=1.3, rough=0.32, metal=0.75, size=3.0)
    m.material("titan2", "lead", colour=(176, 170, 160), contrast=1.3, rough=0.36, metal=0.75, size=3.0)
    m.material("lime", "stone", colour=(214, 194, 156), contrast=0.9)
    m.material("blue", "plaster", colour=(70, 96, 132))
    m.material("roof", "concrete", colour=(186, 182, 172))
    glass = m.curtain("glass_wall", "office_glass", (70, 84, 92), 0.5)
    N = 64

    def petal(ring, h, mat="titan", twist=0.0, lean=(0, 0), flare=1.0, wave=0.12, phase=0.0, belly=0.06, z0=0.0, roof=True):
        """A wall of sheets that swells, turns and leans as it rises; its upper edge runs in a wave."""
        r = even(ring, N)
        c = r.mean(0)
        a = np.arctan2(r[:, 1] - c[1], r[:, 0] - c[0])
        rows = []
        for t in np.linspace(0, 1, 15):
            s = (1 + (flare - 1) * t ** 1.5) * (1 + belly * np.sin(math.pi * t) * (1 + 0.8 * np.sin(2 * a + phase)))
            b = math.radians(twist) * t
            v = (r - c) * s[:, None]
            q = np.column_stack([v[:, 0] * math.cos(b) - v[:, 1] * math.sin(b), v[:, 0] * math.sin(b) + v[:, 1] * math.cos(b)]) + c + np.array(lean) * t ** 2
            top = h * (1 + wave * np.sin(a + phase) + 0.5 * wave * np.sin(2 * a - phase))
            rows.append(np.column_stack([q, z0 + (top - z0) * t]))
        m.grid(mat, rows, close=True)
        k = rows[-1]
        q = np.column_stack([k[:, :2].mean(0) + (k[:, :2] - k[:, :2].mean(0)) * 0.95, k[:, 2] - 0.1])
        m.grid(mat, [k, q], close=True, smooth=False)
        if roof:
            low = float(k[:, 2].min()) - 1.5
            m.grid(mat, [q, np.column_stack([q[:, :2], np.full(N, low)])], close=True, smooth=False)
            m.cap("roof", q[:, :2], low)
        return rows

    def block(key, h, mat="lime", roof="roof", windows=()):
        p = plan[key]
        m.fronts(mat, p, 0, h, windows, least=8)
        m.cap(roof, p, h - 0.6)
        r = np.array(p.exterior.coords)[:-1]
        m.sweep(mat, r[::1], [(0, h), (-0.5, h), (-0.5, h - 0.6)])
    sky = lambda x, y, w, d, z, t: (m.box("white_metal", x, y, z, w, d, 1.2, t), m.cap("glass", rectangle(x, y, w - 0.5, d - 0.5, t), z + 1.25))
    # stone blocks: the three classic galleries and the offices
    block("w118500240", 15.0)
    block("w118500243", 20.5)
    for t in (-16, 1, 18):
        sky(-1.5 + t * 0.13, -33.5 + t, 4.5, 5.0, 19.9, -8)
    block("w118500249", 13.0, windows=[(4.0, Window(2.2, 2.2, "flat", bars=(2, 2), reveal="lime"), 5.0, 2)])
    block("w118500684", 12.0)
    block("w118506777", 21.0)
    block("w118500682", 23.0)
    for t in (-7, 5):
        sky(-49.5 + t, 4.0 + t * 0.25, 5.5, 4.0, 22.4, 14)
    block("w118507299", 11.0, "blue", windows=[(3.0, Window(2.4, 1.8, "flat", bars=(2, 1), reveal="blue"), 5.0, 2), (7.0, Window(2.4, 1.8, "flat", bars=(2, 1), reveal="blue"), 5.0, 2)])
    petal(plan["w118506144"].exterior.coords[:-1], 17, "titan2", 12, (1, -1), 1.15, 0.1, 1.0)
    # the glass of the atrium between the petals
    core = polygon(shapely.union_all([plan[k] for k in ("w118506011", "w118506009", "w118506014")]).convex_hull.buffer(-3))
    m.walls(glass, core, 0, 33)
    m.cap("roof", core, 33)
    # the flower: petals of titanium, highest in the middle
    for key, h, tw, lean, fl, wv, ph in (
            ("w118506011", 41, 14, (2, -2), 1.05, 0.20, 0.6), ("w118506009", 44, -18, (-3, 2), 1.30, 0.14, 2.2), ("w118506014", 38, 16, (4, 2), 1.12, 0.17, 4.0),
            ("w118506013", 50, 25, (-1, 3), 1.7, 0.10, 3.1), ("w118507297", 36, -14, (-3, -1), 1.10, 0.15, 5.2), ("w118506015", 27, 10, (3, 1), 1.0, 0.16, 1.4),
            ("w118506007", 28, 16, (-2, 2), 1.08, 0.14, 0.2), ("w118506003", 21, -8, (-2, 3), 0.97, 0.16, 2.9), ("w118506004", 31, 9, (-1, 3), 1.05, 0.18, 1.9),
            ("w118500252", 25, 8, (-4, 0), 0.92, 0.20, 3.6), ("w118501965", 17, 6, (2, -1), 0.94, 0.14, 0.4)):
        petal(plan[key].exterior.coords[:-1], h, "titan" if tw > 0 else "titan2", tw, lean, fl, wv, ph)
    with m.at(-24, -44, 0, 60):   # the curls in front of the south side
        petal(np.array(circle(0, 0, 6.5, 24).exterior.coords)[:-1] * (1.3, 0.8), 30, "titan2", -35, (2, 3), 1.2, 0.16, 1.0)
    # the canopy over the terrace, on one stone column
    c = np.array(plan["w118506112"].exterior.coords)[:-1]
    q = even(c, N)
    mid = q.mean(0)
    z = 27.5 + 2.5 * np.sin((q[:, 0] - mid[0]) * 0.16) + 0.10 * (q[:, 1] - mid[1])
    up, lo = np.column_stack([q, z + 0.7]), np.column_stack([q, z])
    k = lambda ring, s, dz: np.column_stack([mid + (ring[:, :2] - mid) * s, ring[:, 2] * s + (29 + dz) * (1 - s)])
    m.grid("titan", [lo, up, k(up, 0.5, 1.6), k(up, 0.02, 2.0)], close=True)
    m.grid("titan2", [k(lo, 0.02, 0.0), k(lo, 0.5, 0.2), lo], close=True)
    m.prism("lime", rectangle(*mid, 3.4, 3.0, 35), 0, 28.0)

    # the boat: 130 m of gallery along the water that passes under the La Salve bridge
    north = np.array([(14, 24), (28, 21.5), (46, 19.5), (66, 15.5), (82, 11.0), (94, 6.5)], float)
    south = np.array([(22, 9), (38, 6.0), (52, 3.0), (66, -2.0), (80, -7.0), (91, -9.5)], float)
    t = np.linspace(0, 1, 40)
    on = lambda line: np.column_stack([np.interp(t, np.linspace(0, 1, 6), line[:, i]) for i in (0, 1)])
    sm = lambda a: np.array([np.convolve(np.pad(a[:, i], 4, mode="reflect", reflect_type="odd"), np.ones(9) / 9, "valid") for i in (0, 1)]).T
    a, b = sm(on(south)), sm(on(north))
    h = 24 - 8 * np.sin(math.pi * np.minimum(t * 1.1, 1)) ** 1.5 - 4 * t
    rows = []
    for s, e in ((0, 0), (0.0, 0.35), (-0.03, 0.66), (0.05, 0.88), (0.25, 1.0), (0.52, 1.02), (0.78, 0.97), (0.97, 0.80), (1.05, 0.5), (1.0, 0.2), (0.99, 0)):
        rows.append(np.column_stack([a + (b - a) * s, h * e * (1 + 0.10 * np.sin(6 * t + 3 * s))]))
    m.grid("titan", rows)
    for end, flip in ((-1, False), (0, True)):
        ring = [r[end] for r in rows]
        f = [(0, i, i + 1) for i in range(1, len(ring) - 1)]
        m.faces("lime" if end else "titan2", ring, [x[::-1] for x in f] if flip else f)
    strip = polygon(np.vstack([a, b[::-1]]))
    m.footprint = shapely.union_all([m.footprint, strip.buffer(1.0), core])
