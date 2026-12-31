"""Estadio Metropolitano, Madrid (Cruz y Ortiz, 2017): a white pleated membrane roof hung from two steel rings."""
from fetch_core.build.modelkit import *


def make(m):
    F = 48          # folds
    N = F * 8
    line = even(m.outline("metropolitano")["parts"][0]["rings"][0], N, start=0)
    c = np.array((0.0, 2.0))
    m.material("skin", "white_paint", colour=(0.80, 0.80, 0.79), rough=0.65, surface="plastic")
    m.material("seat", "concrete", colour=(150, 34, 40), surface="plastic")
    m.material("seat2", "concrete", colour=(196, 198, 202), surface="plastic")
    m.material("lamp", "white_paint", colour=(0.9, 0.9, 0.85), glow=(1.0, 0.97, 0.9), surface="light")
    a = np.arctan2(line[:, 1] - c[1], line[:, 0] - c[0])
    lift = 47.0 + 5.0 * np.cos(2 * a) # higher over the long sides
    hole = c + np.column_stack([51.5 * np.cos(a), 69.5 * np.sin(a)])
    fold = np.abs(((np.arange(N) / 8) % 1) - 0.5) * 2  # 1 on a ridge, 0 in a valley
    rows = []
    edge = c + (line - c) * 1.0
    under = np.column_stack([c + (line - c) * 0.955, lift - 15.0])
    rows.append(under)
    rows.append(np.column_stack([edge, lift - 7.0]))
    rows.append(np.column_stack([c + (line - c) * 0.992, lift]))
    for t in np.linspace(0.06, 1, 10):
        p = c + (line - c) * 0.985 * (1 - t) + (hole - c) * t
        z = lift * (1 - t) + 41.0 * t - 3.0 * math.sin(math.pi * t) + (fold - 0.5) * 6.0 * math.sin(math.pi * min(1, t * 0.95 + 0.05)) ** 0.6
        rows.append(np.column_stack([p, z]))
    m.grid("skin", rows, close=True)
    low = [r - (0, 0, 0.5) for r in rows]
    m.grid("skin", low[::-1], close=True)
    m.tube("steel", np.vstack([np.column_stack([hole, np.full(N, 40.8)])[::4], [[*hole[0], 40.8]]]), 0.8, 8)
    for i in range(0, N, 8):
        p = np.array([*(c + (hole[i] - c) * 1.0), 39.6])
        m.beam("lamp", p, p + (*(hole[(i + 3) % N] - hole[i]), 0), 0.5)
        # raking columns between the ground and the roof
        q, r = c + (line[i] - c) * 0.80, c + (line[i] - c) * 0.94
        m.beam("concrete", (*q, 0), (*r, lift[i] - 15.5), 1.0, 1.6)
        m.beam("steel", (*r, lift[i] - 15.5), (*(c + (line[i] - c) * 0.985), lift[i] - 7.5), 0.5)
    k = np.column_stack([c + (line - c) * 0.78, np.zeros(N)])
    lobby = m.curtain("lobby", "office_glass", (60, 62, 66), 0.5)
    m.grid(lobby, [k, k + (0, 0, 13)], close=True)
    for z in (13.0, 21.0, 29.0):
        o, i = c + (line - c) * (0.80 + z * 0.0035), c + (line - c) * 0.72
        m.grid("concrete", [np.column_stack([i, np.full(N, z)])[::4], np.column_stack([o, np.full(N, z)])[::4]], close=True, smooth=False)
        m.grid("concrete", [np.column_stack([o, np.full(N, z)])[::4], np.column_stack([o, np.full(N, z + 1.2)])[::4]], close=True, smooth=False)
        m.grid("concrete", [np.column_stack([o, np.full(N, z + 1.2)])[::4], np.column_stack([i, np.full(N, z + 1.2)])[::4]], close=True, smooth=False)
    m.football(4.0, 0.0, 0.05, -3.0)
    with m.at(4.0, 0.0, 0, -3.0):
        ring = lambda e, z: np.column_stack([rounded(82 + 2 * e, 120 + 2 * e, 7 + e * 0.75, 10), np.full(44, z)])
        m.cap("concrete", polygon(rounded(150, 180, 20)).difference(rectangle(0, 0, 77, 116)), 0.02)
        m.grid("seat2", [ring(0, 0.0)[::-1], ring(0, 1.2)[::-1]], close=True, smooth=False)
        for e0, z0, e1, z1 in ((0, 1.2, 25, 12.0), (24, 15.5, 33, 20.5), (33, 23.5, 46, 34.0)):
            m.bowl("seat", (ring(e0, z0), ring(e1, z1)))
            m.grid("seat2", [ring(e0, z0 - 2.4)[::-1], ring(e0, z0)[::-1]], close=True, smooth=False)
            m.grid("seat2", [ring(e1 + 0.2, z1), ring(e0, z0 - 2.4)], close=True, smooth=False)
            for i in range(0, 44, 2):
                m.beam("seat2", ring(e0, z0 + 0.1)[i], ring(e1, z1 + 0.1)[i], 1.1, 0.3)
