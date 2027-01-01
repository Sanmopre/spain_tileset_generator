"""Torre Iberdrola, Bilbao (César Pelli, 2011): 165 m, three curved sides of glass that narrow towards the top."""
from fetch_core.build.modelkit import *


def make(m):
    p = m.plan("torre_iberdrola")["w172710744"]
    N = 90
    line = even(np.array(p.exterior.coords)[:-1], N, start=0)
    c = line.mean(0)
    top = 165.0
    glass = m.curtain("glass_wall", "office_glass", (104, 124, 138), 0.45)
    m.material("fin", "white_metal", colour=(196, 204, 210))
    k = lambda z: 1.0 - 0.16 * (z / top) ** 1.4
    at = lambda z, s=1.0: np.column_stack([c + (line - c) * k(z) * s, np.full(N, z)])
    zs = np.linspace(0, top, 24)
    m.grid(glass, [at(z, 0.985) for z in zs], close=True)
    m.grid("fin", [at(z, 0.96)[::-1] for z in (top - 7, top)], close=True)
    for i in range(1, 41):
        z = i * 4.1
        m.grid("fin", [at(z, 0.985), at(z, 1.0), at(z + 0.35, 1.0), at(z + 0.35, 0.985)], close=True, smooth=False)
    for i in range(0, N, 2):
        q = [at(z, 0.992)[i] for z in zs[::3]] + [at(top, 0.992)[i]]
        for a, b in zip(q, q[1:]):
            m.beam("fin", a, b, 0.14, 0.3, ends=False)
    m.cap("concrete", at(top - 7, 0.97)[:, :2], top - 7)
    m.box("concrete", *c, top - 7, 14, 12, 4.5, 30)
    m.prism("fin", polygon(line).buffer(5.5), 7.0, 7.8, bottom=True, top="concrete")
