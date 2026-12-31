"""Torre Sevilla (César Pelli, 2015): 180 m, an ellipse that narrows upwards behind terracotta louvres."""
from fetch_core.build.modelkit import *


def make(m):
    N = 96
    line = even(next(p["rings"][0] for p in m.outline("torre_sevilla")["parts"] if p["height"]), N, start=0)
    c = line.mean(0)
    top = 180.5
    glass = m.curtain("glass_wall", "office_glass", (70, 78, 84), 0.5)
    m.material("clay", "white_paint", colour=(0.42, 0.20, 0.12), rough=0.7, surface="brick")
    k = lambda z: 1.0 - 0.16 * (z / top) ** 1.7
    at = lambda z, s=1.0: np.column_stack([c + (line - c) * k(z) * s, np.full(N, z)])
    zs = np.linspace(0, top - 9, 20)
    m.grid(glass, [at(z, 0.985) for z in zs], close=True)
    for i in range(1, 41):
        z = i * 4.2
        for d in (0.0, 1.0, 2.0):
            if z + d < top - 10:
                m.grid("clay", [at(z + d, 0.985), at(z + d, 1.012), at(z + d + 0.32, 1.012), at(z + d + 0.32, 0.985)], close=True, smooth=False)
    for i in range(0, N, 3):  # upright fins
        q = [at(z, 1.0)[i] for z in zs]
        for a, b in zip(q, q[1:]):
            m.beam("clay", a, b, 0.22, 0.45, ends=False)
    m.grid("clay", [at(top - 9, 0.99), at(top - 9, 1.012), at(top, 1.012), at(top, 0.97), at(top - 7, 0.97)], close=True, smooth=False)
    m.cap("concrete", at(top - 7, 0.97)[:, :2], top - 7)
    m.cap("concrete", at(top - 9, 0.99)[:, :2], top - 9)
    m.box("steel", *c, top - 7, 12, 8, 4)
    m.prism("clay", polygon(line).buffer(6), 6.4, 7.2, bottom=True, top="concrete")
