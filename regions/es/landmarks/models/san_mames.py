"""San Mamés, Bilbao (ACXT, 2013): the stadium of Athletic behind twisted white fins, its roof of cushions drawn in over the field."""
from fetch_core.build.modelkit import *


def make(m):
    outer = max(m.plan("san_mames").values(), key=lambda p: p.area)
    N = 288
    line = even(np.array(outer.exterior.coords)[:-1], N, start=0)
    m.material("skin", "white_paint", colour=(0.78, 0.79, 0.80), rough=0.45, surface="plastic")
    m.material("back", "white_paint", colour=(0.40, 0.42, 0.44), rough=0.6, surface="concrete")
    m.material("red", "concrete", colour=(158, 26, 32), surface="plastic")
    m.material("pale", "concrete", colour=(196, 198, 200))
    m.material("lamp", "white_paint", colour=(0.9, 0.9, 0.85), glow=(1.0, 0.97, 0.9), surface="light")
    c = np.array((0.5, -2.5))
    at = lambda s, z: np.column_stack([c + (line - c) * s, np.full(N, z)])
    nxt = np.roll(line, -1, axis=0) - np.roll(line, 1, axis=0)
    nxt /= np.linalg.norm(nxt, axis=1)[:, None]
    out = np.column_stack([nxt[:, 1], -nxt[:, 0]])
    lobby = m.curtain("lobby", "office_glass", (70, 76, 82), 0.5)
    m.grid(lobby, [at(0.93, 0), at(0.93, 7)], close=True)
    m.grid("back", [at(0.965, 7), at(0.975, 38)], close=True)
    m.grid("pale", [at(0.93, 7)[::-1], at(1.0, 7)[::-1]][::-1], close=True, smooth=False)
    step = 31.0 / 5
    for j in range(5):   # five rings of fins, each twisted a quarter turn from foot to head
        z = 7.0 + j * step
        for i in range(0, N, 2):
            p = line[i] * 1.0
            rows = []
            for t in np.linspace(0, 1, 5):
                a = (t * 1.25 + 0.1) * math.pi / 2
                d = nxt[i] * math.cos(a) + out[i] * math.sin(a)
                e = p - out[i] * 1.0
                rows.append([(*(e - d * 1.05), z + t * (step - 0.35)), (*(e + d * 1.05), z + t * (step - 0.35))])
            m.grid("skin", rows)
            m.grid("skin", [r[::-1] for r in rows])
        m.grid("pale", [at(0.965, z - 0.3), at(0.99, z - 0.3), at(0.99, z), at(0.965, z)], close=True, smooth=False)
    # the roof: folded cushions from the outer ring to the opening over the field
    a = np.arctan2(line[:, 1] - c[1], line[:, 0] - c[0])
    b = a + math.radians(38)
    R = 1 / np.sqrt((np.cos(b) / 46) ** 2 + (np.sin(b) / 31) ** 2)
    hole = np.array((0.0, -2.0)) + np.column_stack([R * np.cos(a), R * np.sin(a)])
    fold = (np.arange(N) % 4 < 2) * 1.0
    rows = [at(0.965, 37.0), at(1.0, 38.5), at(0.995, 41.0)]
    for t in np.linspace(0.05, 1, 12):
        q = c + (line - c) * 0.985 * (1 - t) + (hole - c) * t
        rows.append(np.column_stack([q, 41.5 + 6.5 * math.sin(math.pi * min(1, 0.15 + t * 0.62)) + (fold - 0.5) * 1.1 * min(1, 6 * (1 - t) + 0.1)]))
    m.grid("skin", rows, close=True, smooth=False)
    m.grid("back", [r - (0, 0, 1.0) for r in rows[2:]][::-1], close=True)
    e = rows[-1]
    m.grid("skin", [e, e - (0, 0, 2.2)], close=True)
    for i in range(0, N, 12):
        m.beam("lamp", e[i] - (0, 0, 2.4), e[(i + 5) % N] - (0, 0, 2.4), 0.5)
    # field and stands, the long side to the north-west
    with m.at(1.4, -2.7, 0, 54.0):
        m.football(0, 0, 0.05, 0)
        ring = lambda e, z: np.column_stack([rounded(82 + 2 * e, 118 + 2 * e, 7 + e * 0.75, 10), np.full(44, z)])
        m.cap("pale", polygon(rounded(140, 176, 20)).difference(rectangle(0, 0, 77, 114)), 0.02)
        m.grid("pale", [ring(0, 0.0)[::-1], ring(0, 1.2)[::-1]], close=True, smooth=False)
        for e0, z0, e1, z1 in ((0, 1.2, 20, 10.0), (19, 13.0, 27, 17.5), (27, 20.5, 36, 29.0)):
            m.bowl("red", (ring(e0, z0), ring(e1, z1)))
            m.grid("pale", [ring(e0, z0 - 2.4)[::-1], ring(e0, z0)[::-1]], close=True, smooth=False)
            m.grid("pale", [ring(e1 + 0.2, z1), ring(e0, z0 - 2.4)], close=True, smooth=False)
