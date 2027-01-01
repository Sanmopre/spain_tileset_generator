"""L'Àgora, Valencia (Santiago Calatrava, 2009): steel arches closed by blue broken tiles, movable wings along the ridge."""
from fetch_core.build.modelkit import *


def make(m):
    m.plan("agora")
    m.material("skin", "white_paint", colour=(0.80, 0.80, 0.78), rough=0.35, surface="steel")
    m.material("blue", "white_paint", colour=(0.035, 0.09, 0.30), rough=0.25, surface="roof_tile")
    m.material("pane", "glass", colour=(0.04, 0.07, 0.10))
    A, W, H = 52.0, 33.5, 66.0
    w = lambda u: W * np.maximum(1 - np.abs(u) ** 2.0, 0) ** 0.85
    h = lambda u: 14 + (H - 14) * np.maximum(1 - np.abs(u) ** 2.0, 0) ** 0.75

    def side(u, k, s=1.0):   # k: 0 at the foot, 1 at the ridge
        u, k = np.broadcast_arrays(np.asarray(u, float), np.asarray(k, float))
        return np.stack([A * u, -w(u) * s * np.cos(k * math.pi / 2) ** 0.8, h(u) * s * np.sin(k * math.pi / 2) ** 1.05], axis=-1)
    with m.at(0.5, 0.2, 0, 52.5):
        us = np.linspace(-0.985, 0.985, 50)
        for t in (0, 180):
            with m.at(turn=t):
                lo = 0.02 + 0.20 * np.exp(-(us / 0.6) ** 4)
                rows = [side(us, lo + (0.80 - lo) * k) for k in np.linspace(0, 1, 12)]
                m.grid("blue", rows)
                m.grid("blue", [side(us, lo + (0.80 - lo) * k, 0.97)[::-1] for k in np.linspace(0, 1, 12)])
                m.grid("pane", [side(us, lo * k, 0.95) for k in np.linspace(0, 1, 5)])
                m.grid("pane", [side(us, 0.80 + 0.19 * k, 0.97) for k in np.linspace(0, 1, 5)])
                for u in us[::1]:
                    q = side(u, np.linspace(0.0, 0.995, 14), 1.01)
                    for a, b in zip(q, q[1:]):
                        m.beam("skin", a, b, 0.32, 0.8, ends=False)
                q = side(us, lo, 1.015)
                m.tube("skin", q, 0.5, 8)
                # the wings: slats that rise from the ridge and spread like a comb
                for u in np.linspace(-0.8, 0.8, 60):
                    a = side(u, 0.96, 1.0)
                    b = a + np.array((A * u * 0.10, -11.0 * (1 - u * u) - 2, 9.0 * (1 - u * u) + 3))
                    m.beam("skin", a, b, 0.25, 0.7)
