"""Palau de les Arts Reina Sofía, Valencia (Santiago Calatrava, 2005): two white shells round decks with gardens, a steel feather above."""
from fetch_core.build.modelkit import *


def make(m):
    m.plan("palau_arts")
    m.material("skin", "white_paint", colour=(0.80, 0.80, 0.78), rough=0.35, surface="concrete")
    m.material("deck", "concrete", colour=(214, 212, 206))
    glass = m.curtain("glass_wall", "office_glass", (66, 78, 84), 0.5)
    A, W, H = 89.0, 40.0, 62.0
    half = lambda u: W * np.maximum(1 - np.abs(u) ** 2.1, 0) ** 0.9
    high = lambda u: H * np.maximum(1 - np.abs(u) ** 2.6, 0) ** 0.62

    def hull(u, t, s=1.0):
        """A point of the hull: u along (-1 to 1), t round it (0 at the foot of one side, pi at the other)."""
        u, t = np.broadcast_arrays(np.asarray(u, float), np.asarray(t, float))
        y, z = np.cos(t), np.sin(t)
        return np.stack([A * u * (0.97 + 0.03 * s), half(u) * s * np.sign(y) * np.abs(y) ** 0.72, high(u) * s * z ** 0.9], axis=-1)
    with m.at(-1.5, 5.0, 0, -40.0):
        us = np.linspace(-0.995, 0.995, 72)
        mid = np.exp(-(np.abs(us + 0.02) / 0.52) ** 4)
        for s in (1, -1):
            lo, hi = 0.02 + 0.78 * mid, 1.18 + 0.1 * mid
            rows = np.array([hull(us, lo * (1 - k) + hi * k) for k in np.linspace(0, 1, 15)])
            inner = np.array([hull(us, lo * (1 - k) + hi * k, 0.965) for k in np.linspace(0, 1, 15)])
            rows[..., 1] *= -s
            inner[..., 1] *= -s
            a, b = (rows, inner[:, ::-1]) if s > 0 else (rows[:, ::-1], inner)
            m.grid("skin", a)
            m.grid("skin", b)
            for p, q in ((rows[0], inner[0]), (inner[-1], rows[-1])):
                m.grid("skin", [q, p] if s > 0 else [p, q], smooth=False)
        # the body inside, its decks with plants
        rows = np.array([hull(us * 0.93, t, 0.84) for t in np.linspace(0.0, math.pi, 25)])
        rows[..., 1] *= -1
        m.grid(glass, rows)
        for z, k in ((6.0, 1.0), (13.5, 1.04), (21.0, 1.05), (28.5, 1.02), (36.0, 0.9)):
            v = np.linspace(-0.47, 0.47, 40)
            w = half(v) * k * np.maximum(1 - (z / high(v)) ** 2.4, 0.05) ** 0.36
            ring = np.vstack([np.column_stack([A * v, -w]), np.column_stack([A * v, w])[::-1]])
            m.prism("deck", ring, z - 0.9, z, bottom=True)
            m.sweep("skin", ring, [(0, z - 0.9), (0.7, z - 0.5), (0.7, z + 0.9), (0.45, z + 0.9), (0.45, z)])
            for i in range(3, 37, 2):
                for s in (-1, 1):
                    m.box("grass_dark", A * v[i], s * (w[i] - 0.9), z, 2.6, 1.1, 1.1 + 0.5 * ((i * 7) % 3))
        for u in np.linspace(-0.36, 0.36, 9):   # slanting fins between the decks
            for s in (-1, 1):
                m.beam("skin", (A * u, s * half(u) * 0.97, 0), (A * u * 1.06, s * half(u) * 0.80, 40.0), 0.9, 1.6)
        # the feather: 230 m long in all, held only at its western end and by one prop
        t = np.linspace(0, 1, 40)
        x = -96 + 178 * t
        z = 22 + 53 * np.sin(np.pi * np.minimum(t * 0.93 + 0.02, 1.0)) ** 0.62 + 6 * t
        w = 1.2 + 7.2 * np.sin(np.pi * np.minimum(t * 0.9 + 0.1, 1)) ** 0.8
        up = np.stack([np.column_stack([x, -w, z]), np.column_stack([x, -w * 0.5, z + 1.6]), np.column_stack([x, 0 * x, z + 2.2]), np.column_stack([x, w * 0.5, z + 1.6]), np.column_stack([x, w, z])])
        m.grid("skin", up)
        m.grid("skin", np.stack([np.column_stack([x, w, z]), np.column_stack([x, w * 0.35, z - 1.9]), np.column_stack([x, -w * 0.35, z - 1.9]), np.column_stack([x, -w, z])]))
        m.beam("skin", (-99, 0, 0), (-95, 0, 32.5), 3.0, 6.0)
        m.beam("skin", (10, 0, 58), (12, 0, 74), 1.8, 4.0)
