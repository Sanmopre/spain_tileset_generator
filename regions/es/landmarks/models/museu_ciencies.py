"""Museu de les Ciències Príncipe Felipe, Valencia (Santiago Calatrava, 2000): 220 m of white ribs, a cascade of glass on one side."""
from fetch_core.build.modelkit import *


def make(m):
    m.plan("museu_ciencies")
    m.material("skin", "white_paint", colour=(0.80, 0.80, 0.78), rough=0.4, surface="concrete")
    m.material("white", "concrete", colour=(216, 214, 208))
    glass = m.curtain("glass_wall", "office_glass", (74, 92, 98), 0.5)
    with m.at(20.0, 25.0, 0, -41.0):
        N, X = 20, 100.0
        section = [(-38, 0), (-38, 14), (-37, 27), (-27, 36.5), (-12, 39), (2, 34), (14, 25.5), (25, 16.5), (35, 9), (40, 4.5), (41, 0)]
        xs = np.linspace(-X, X, N * 2 + 1)
        fold = np.where(np.arange(N * 2 + 1) % 2, 1.0, 0.0)
        s = np.array(section, float)
        nrm = np.gradient(s, axis=0)
        nrm = np.column_stack([-nrm[:, 1], nrm[:, 0]])
        nrm /= np.linalg.norm(nrm, axis=1)[:, None]
        bump = np.array([0, 0.5, 1, 1.4, 1.5, 1.6, 1.8, 1.8, 1.6, 0.8, 0])
        P = np.array([[(x, *(s[i] + nrm[i] * (0.4 + f * bump[i]) * (1 if nrm[i] @ (s[i] - (0, 12)) > 0 else -1))) for x, f in zip(xs, fold)] for i in range(len(s))])
        m.grid(glass, P[:3], smooth=False)
        m.grid("white", P[2:6], smooth=False)
        m.grid(glass, P[5:], smooth=False)
        for x in xs[::2]:   # a rib on each fold
            q = [(x, *p) for p in s]
            for a, b in zip(q, q[1:]):
                m.beam("skin", a, b, 0.9, 1.7)
        for z in (4.5, 9.0, 14.0, 20.5, 27.0):
            y = np.interp(z, s[6:, 1][::-1], s[6:, 0][::-1]) if z < 25 else 11.5
            m.beam("skin", (-X, y, z), (X, y, z), 0.5, 0.5)
            m.beam("skin", (-X, -38.4, z), (X, -38.4, z), 0.5, 0.5)
        # the leaning props of the long front over the gallery
        m.prism("white", rectangle(0, -46.5, 2 * X + 6, 17), 0, 7.0)
        m.balustrade("skin", [(-X, -54.6), (X, -54.6)], 7.0, 1.1, close=False, every=10)
        for i, x in enumerate(xs[1::2]):
            m.beam("skin", (x, -54.0, 0), (x, -46.5, 14.5), 1.2, 1.9)
            for d in (-5.0, 5.0):
                m.beam("skin", (x, -46.6, 14.2), (x + d, -38.4, 26.5), 0.7, 1.0)
            m.beam("skin", (x, -46.6, 14.2), (x, -38.2, 14.5), 0.6, 0.9)
            if i % 2 == 0:
                m.put(Window(6.4, 5.0, "round", depth=0.1, fill="shadow", bars=None, reveal="skin", trim=(0.5, 0.3), sill=False), x, -55.15, 0.1)
        # both ends: great triangles that lean outwards, glass between their bars
        for e in (-1, 1):
            x0, x1 = e * (X + 0.5), e * (X + 9.0)
            q = np.array([(x0, *p) for p in s])
            m.faces(glass, q, [(0, i, i + 1) if e < 0 else (0, i + 1, i) for i in range(1, len(s) - 1)])
            top = (x1, -14.0, 47.0)
            for y in (-70.0, 44.0):
                m.beam("skin", (e * (X + 3), y, 0), top, 2.4, 3.2)
            for z in np.linspace(5, 40, 9):
                k = z / 47.0
                m.beam("skin", (e * (X + 3) * (1 - k) + x1 * k, -70 + 56 * k, z), (e * (X + 3) * (1 - k) + x1 * k, 44 - 58 * k, z), 0.5, 0.8)
            m.beam("skin", top, (x0, -12, 39.5), 1.6, 2.2)
