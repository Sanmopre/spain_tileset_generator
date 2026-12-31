"""Faro de Moncloa, Madrid (Salvador Pérez Arroyo, 1992): 110 m of steel, with a crescent of windows 92 m up."""
from fetch_core.build.modelkit import *


def make(m):
    m.material("tube", "white_metal", colour=(214, 218, 220), rough=0.4)
    m.material("lamp", "white_paint", colour=(0.9, 0.9, 0.85), glow=(1.0, 0.96, 0.85), surface="light")
    glass = m.curtain("glass_wall", "office_glass", (50, 60, 70), 0.5)
    m.lathe("tube", 0, 0, [(3.6, 0), (3.4, 88)], 32)
    m.box(glass, -4.2, 0, 0, 3.0, 4.2, 90)  # the glass lift
    for y in (-2.1, 2.1):
        m.beam("steel", (-5.7, y, 0), (-5.7, y, 92), 0.35)
    for k in range(6):
        z = 14 * (k + 1)
        m.lathe("tube", 0, 0, [(3.4, z), (4.6, z + 0.2), (4.6, z + 0.6), (3.4, z + 0.8)], 32)
    # the crescent: a slab bent around the shaft, open towards the city centre
    t = np.radians(np.linspace(-125, 125, 41))
    ring = lambda r, z, s=1.0: np.column_stack([r * np.cos(t) - 2.0, r * np.sin(t), np.full(41, z)])
    out = lambda z: 12.5
    for z0, z1, r0, r1, mat in ((86.0, 88.5, 7.5, 12.0, "tube"), (88.5, 92.6, 12.0, 13.0, glass), (92.6, 94.2, 13.3, 13.3, "tube")):
        m.grid(mat, [ring(r0, z0), ring(r1, z1)], smooth=True)
        m.grid(mat, [ring(5.2, z0)[::-1], ring(5.2, z1)[::-1]], smooth=True)
    m.grid("tube", [ring(5.2, 86.0), ring(7.5, 86.0)][::-1], smooth=False)
    m.grid("tube", [ring(13.3, 94.2), ring(5.2, 94.6)], smooth=False)
    for i in (0, -1):
        q = [ring(5.2, 86.0)[i], ring(7.5, 86.0)[i], ring(12.0, 88.5)[i], ring(13.3, 94.2)[i], ring(5.2, 94.2)[i]]
        m.faces("tube", q, [(0, 1, 2), (0, 2, 3), (0, 3, 4), (2, 1, 0), (3, 2, 0), (4, 3, 0)])
    m.lathe("tube", 0, 0, [(3.4, 88), (3.0, 100), (1.6, 102)], 24)
    for x, y in ((-1.0, 1.2), (-1.0, -1.2), (1.4, 0)):
        m.tube("steel", [(x, y, 100), (x, y, 110)], [0.35, 0.12], 8)
    for i in range(0, 41, 4):
        p = ring(13.4, 94.4)[i]
        m.box("lamp", *p, 0.6, 0.6, 0.4)
    m.prism("concrete", circle(0, 0, 9, 32), 0, 3.6)
