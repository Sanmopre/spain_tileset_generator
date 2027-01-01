"""L'Umbracle, Valencia (Santiago Calatrava, 2001): a garden of palms under 55 arches, 320 m long, on top of the car park."""
from fetch_core.build.modelkit import *


def make(m):
    m.plan("umbracle")
    m.material("skin", "white_paint", colour=(0.80, 0.80, 0.78), rough=0.4, surface="concrete")
    m.material("white", "concrete", colour=(214, 212, 206))
    m.material("leaf", "grass_dark", colour=(62, 92, 40))
    m.material("leaf2", "grass_dark", colour=(92, 112, 52))
    m.material("flower", "grass_dark", colour=(168, 52, 108))
    m.material("bark", "wood", colour=(0.16, 0.11, 0.07))
    rng = np.random.default_rng(3)

    def palm(x, y, z, h):
        m.lathe("bark", x, y, [(0.30, z), (0.20, z + h * 0.5), (0.17, z + h)], 7)
        for k in range(15):
            a = k * 2.4 + rng.random()
            lift = rng.uniform(-0.35, 1.0)
            c, s = math.cos(a), math.sin(a)
            p = [np.array((x + c * r, y + s * r, z + h + lift * r - 0.28 * r * r)) for r in (0.1, 0.9, 1.8, 2.7)]
            w = (0.10, 0.42, 0.40, 0.05)
            L = [q + (-s * v, c * v, -0.12 * i) for i, (q, v) in enumerate(zip(p, w))]
            R = [q - (-s * v, c * v, 0.12 * i) for i, (q, v) in enumerate(zip(p, w))]
            m.grid("leaf", [L, p], smooth=False), m.grid("leaf", [p, L], smooth=False)
            m.grid("leaf", [p, R], smooth=False), m.grid("leaf", [R, p], smooth=False)
    with m.at(0.2, -3.2, 0, -40.0):
        L = 134.0
        base = rectangle(0, 0, 2 * L + 2, 36)
        arch = Window(2.6, 2.2, "flat", depth=0.5, fill="shadow", bars=None, reveal="white", trim=None, sill=False)
        m.fronts("white", base, 0, 3.6, [(0.5, arch, 4.9, 1)], least=3)
        m.cap("paving", base, 3.6)
        m.balustrade("white", np.array(base.exterior.coords)[:-1], 3.6, 1.0, every=9.8)
        xs = np.linspace(-L, L, 55)
        t = np.linspace(0, math.pi, 15)
        ring = lambda x, r, h: [(x, r * math.cos(a), 3.6 + h * math.sin(a) ** 0.9) for a in t]
        for i, x in enumerate(xs):
            q = ring(x, 14.6, 14.6)
            for a, b in zip(q, q[1:]):
                m.beam("skin", a, b, 0.30, 0.62, ends=False)
            if i < 54:   # the arches between stand on the tubes, not on the ground
                q = ring(x + (xs[1] - xs[0]) / 2, 14.6, 14.6)[3:12]
                for a, b in zip(q, q[1:]):
                    m.beam("skin", a, b, 0.22, 0.45, ends=False)
        for a in (0.55, 1.0, math.pi / 2, math.pi - 1.0, math.pi - 0.55):
            p = (14.6 * math.cos(a), 3.6 + 14.6 * math.sin(a) ** 0.9)
            m.tube("skin", [(-L, *p), (L, *p)], 0.16, 6)
        for s in (-1, 1):   # beds along both sides
            m.prism("white", rectangle(0, s * 9.0, 2 * L - 6, 4.2), 3.6, 4.2, top="leaf")
            for x in np.arange(-L + 6, L - 6, 2.3):
                m.dome(("leaf", "leaf2", "flower")[int(rng.integers(3))], x, s * (9 + rng.uniform(-1.4, 1.4)), 4.1, rng.uniform(0.7, 1.4), rng.uniform(0.6, 1.5), 7)
            for x in np.arange(-L + 8, L - 6, 9.8):
                palm(x, s * 7.4, 4.2, rng.uniform(5.0, 7.5))
        for x in np.arange(-L + 12, L - 8, 19.6):
            m.lathe("white", x, 0, [(0.9, 3.6), (1.3, 3.9), (1.3, 4.3), (1.1, 4.3)], 14)
            palm(x, 0, 4.1, rng.uniform(6.0, 8.0))
    m.walls("white", m.plan("umbracle")["w1103809345"], 0, 3.0)
    m.cap("white", m.plan("umbracle")["w1103809345"], 3.0)
