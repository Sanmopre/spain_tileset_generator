"""Faro de Moncloa, Madrid (Salvador Pérez Arroyo, 1992): 110 m of steel, with a half disc of windows 92 m up, to the south of the shaft."""
from fetch_core.build.modelkit import *


def make(m):
    m.material("tube", "white_metal", colour=(214, 218, 220), rough=0.4)
    m.material("lamp", "white_paint", colour=(0.9, 0.9, 0.85), glow=(1.0, 0.96, 0.85), surface="light")
    glass = m.curtain("glass_wall", "office_glass", (50, 60, 70), 0.5)
    m.lathe("tube", 0, 0, [(3.6, 0), (3.4, 88)], 32)
    m.box(glass, 0, 4.2, 0, 4.2, 3.0, 86)  # the glass lift
    for x in (-2.1, 2.1):
        m.beam("steel", (x, 5.7, 0), (x, 5.7, 86), 0.35)
    for k in range(6):
        z = 14 * (k + 1)
        m.lathe("tube", 0, 0, [(3.4, z), (4.6, z + 0.2), (4.6, z + 0.6), (3.4, z + 0.8)], 32)
    # the head: a disc around a point 4 m south of the shaft, cut off straight behind it
    def disc(r, z=None):
        cut = math.asin(min(5.6 / r, 1.0))
        t = np.linspace(-math.pi - cut, cut, 49)
        q = np.column_stack([r * np.cos(t), r * np.sin(t) - 4.0])
        return q if z is None else np.column_stack([q, np.full(len(q), z)])
    m.cap("tube", disc(9.0), 86.0, up=False)
    m.loft("tube", [disc(9.0, 86.0), disc(13.0, 88.5)])
    m.loft(glass, [disc(13.0, 88.5), disc(13.8, 92.6)])
    m.loft("tube", [disc(14.2, 92.5), disc(14.2, 94.2)])
    m.cap("tube", disc(14.2), 92.5, up=False)
    m.cap("tube", disc(14.2), 94.2)
    for r in (4, 6, 8, 10, 12):  # the steps of the roof
        m.loft("tube", [disc(max(r, 5.7) + 0.12, 94.2), disc(max(r, 5.7) + 0.12, 94.5), disc(max(r, 5.7) - 0.12, 94.5), disc(max(r, 5.7) - 0.12, 94.2)])
    m.lathe("tube", 0, 0, [(3.4, 88), (3.0, 100), (1.6, 102)], 24)
    for x, y in ((-1.0, 1.2), (-1.0, -1.2), (1.4, 0)):
        m.tube("steel", [(x, y, 100), (x, y, 110)], [0.35, 0.12], 8)
    for p in disc(13.6, 94.2)[::4]:
        m.box("lamp", *p, 0.6, 0.6, 0.4)
    m.prism("concrete", circle(0, 0, 9, 32), 0, 3.6)
