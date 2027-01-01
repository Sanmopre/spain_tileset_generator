"""L'Hemisfèric, Valencia (Santiago Calatrava, 1998): an eye in the water; a concrete lid over the globe of its cinema."""
from fetch_core.build.modelkit import *


def make(m):
    m.plan("hemisferic")
    m.material("skin", "white_paint", colour=(0.80, 0.80, 0.78), rough=0.35, surface="concrete")
    m.material("pane", "glass", colour=(0.05, 0.08, 0.10))
    A, W, H = 52.0, 24.0, 25.0
    w = lambda u: W * np.maximum(1 - np.abs(u) ** 2, 0) ** 0.75
    h = lambda u: H * np.maximum(1 - np.abs(u) ** 2.2, 0) ** 0.6

    def pt(u, t, s=1.0):
        u, t = np.broadcast_arrays(np.asarray(u, float), np.asarray(t, float))
        return np.stack([A * u, -w(u) * s * np.cos(t), 0.2 + h(u) * s * np.sin(t)], axis=-1)
    with m.at(-0.9, -0.9, 0, -41.0):
        us = np.linspace(-0.99, 0.99, 64)
        lid = np.linspace(0.92, math.pi - 0.92, 17)
        m.grid("skin", [pt(us, t) for t in lid])
        m.grid("skin", [pt(us, t, 0.95)[::-1] for t in lid])
        for t, f in ((lid[0], 1), (lid[-1], -1)):   # the thick edges of the lid
            a, b = pt(us, t, 0.95), pt(us, t, 1.0)
            m.grid("skin", [a, b][::f], smooth=False)
        # the globe of the cinema and the glass below the lid
        m.dome("white_metal", 0, 0, 0.2, 13.5, 15.5, 40, top=0.2)
        for s in (0, 1):
            ts = np.linspace(0.03, 0.9, 6) if s == 0 else np.linspace(math.pi - 0.9, math.pi - 0.03, 6)
            if s == 0:
                m.grid("pane", [pt(us, t, 0.94) for t in ts])
            for i, u in enumerate(np.linspace(-0.93, 0.93, 54)):   # the slats, one side half open like a lid
                q = pt(u, ts, 0.97 if s == 0 else 1.06)
                if s:
                    q[:, 2] += 1.2 * np.sin(np.linspace(0, math.pi, 6))
                for a, b in zip(q, q[1:]):
                    m.beam("skin", a, b, 0.28, 0.6, ends=False)
            if s:
                for t in (ts[1], ts[-1]):
                    q = pt(np.linspace(-0.93, 0.93, 30), t, 1.06)
                    m.tube("skin", q, 0.3, 6)
        ring = np.vstack([np.column_stack([A * us * 1.03, -w(us) * 1.03 - 1.2]), np.column_stack([A * us * 1.03, w(us) * 1.03 + 1.2])[::-1]])
        m.prism("deck" if "deck" in m.materials else "concrete", ring, -0.5, 0.25)
        for s in (-1, 1):   # the tails at both corners of the eye
            m.loft("skin", [[(s * 48, -3, 0), (s * 56, -1, 0), (s * 56, 1, 0), (s * 48, 3, 0)][::s], [(s * 48, -2.2, 5), (s * 57, -0.5, 1.6), (s * 57, 0.5, 1.6), (s * 48, 2.2, 5)][::s]], top="skin")
