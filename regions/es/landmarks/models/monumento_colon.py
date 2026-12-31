"""Monumento a la Fe Descubridora, Huelva (Gertrude V. Whitney, 1929): 37 m of stone at the meeting of the Tinto and the Odiel."""
from fetch_core.build.modelkit import *


def make(m):
    m.material("rock_wall", "stone", colour=(206, 192, 168), contrast=0.9)
    m.material("figure", "carved", colour=(212, 200, 178))
    m.prism("rock_wall", rectangle(0, 0, 61, 61), -2.5, 0.45, top="paving")
    m.sweep("rock_wall", rectangle(0, 0, 61, 61).exterior.coords[:-1], [(0, 0.2), (0.3, 0.3), (0.3, 1.2), (-0.4, 1.2), (-0.4, 0.4)])
    z = 0.45
    for w, h in ((19, 0.5), (17.6, 0.5), (16.2, 0.5), (14.8, 0.5)):
        m.prism("rock_wall", rectangle(0, 0, w, w), z, z + h)
        z += h
    # the base with its four reliefs
    base = [(-5.6, -5.6), (5.6, -5.6), (5.6, 5.6), (-5.6, 5.6)]
    panel = Window(8.0, 4.4, "flat", depth=0.35, fill="figure", bars=None, reveal="rock_wall", trim=(0.3, 0.12), sill=False)
    door = Window(1.6, 2.8, "flat", depth=0.6, fill="dark_metal", bars=None, reveal="rock_wall", trim=(0.25, 0.1), sill=False)
    m.fronts("rock_wall", base, z, z + 12.0, [(z + 5.6, panel, 1), (z + 0.1, door, 1)])
    for i in range(4):  # figures of the reliefs
        with m.at(0, 0, 0, 90 * i):
            for x in np.arange(-3.3, 3.4, 1.1):
                m.statue("figure", x, -5.35, z + 5.7, 3.2 + 0.4 * math.cos(x * 2))
    m.sweep("rock_wall", base, [(0, z + 11.2), (0.5, z + 11.6), (0.5, z + 12.2), (-0.8, z + 13.0)])
    m.prism("rock_wall", rectangle(0, 0, 9.6, 9.6), z + 12, z + 14.0)
    z += 14.0
    # a cubist figure, robed and hooded, leaning on a cross in the shape of a T
    rows = []
    for t, w, d, y in ((0, 6.2, 5.0, 0), (0.12, 5.6, 4.4, 0.1), (0.35, 4.9, 3.8, 0.2), (0.6, 4.7, 3.5, 0.2), (0.74, 5.0, 3.4, 0.1), (0.82, 4.4, 3.0, 0.0), (0.86, 2.6, 2.4, -0.1)):
        q = np.array([(-0.5, -0.28), (-0.22, -0.5), (0.22, -0.5), (0.5, -0.28), (0.5, 0.3), (0.2, 0.5), (-0.2, 0.5), (-0.5, 0.3)]) * (w, d) + (0, y + 0.8)
        rows.append(np.column_stack([q, np.full(8, z + 20.5 * t)]))
    m.loft("figure", rows, top="figure")
    for x in (-1.7, -0.85, 0.0, 0.85, 1.7):  # folds of the robe
        m.beam("figure", (x * 1.2, -1.75, z), (x, -0.95, z + 15), 0.35, 0.5)
    head = [(2.0, 2.1, 0.86), (2.4, 2.5, 0.9), (2.4, 2.5, 0.96), (1.8, 1.9, 1.0), (0.7, 0.8, 1.02)]
    m.loft("figure", [np.column_stack([np.array([(-.5, -.3), (-.25, -.5), (.25, -.5), (.5, -.3), (.5, .4), (.25, .5), (-.25, .5), (-.5, .4)]) * (w, d) + (0, 0.6), np.full(8, z + 20.5 * t)]) for w, d, t in head], top="figure")
    m.box("figure", 0, -2.6, z, 1.5, 1.4, 15.6)
    m.box("figure", 0, -2.6, z + 13.6, 9.2, 1.5, 1.9)
    for s in (-1, 1):  # arms over the bar of the cross
        m.beam("figure", (s * 2.2, 0.2, z + 16.0), (s * 3.6, -2.2, z + 15.7), 1.3, 1.3)
        m.beam("figure", (s * 3.6, -2.2, z + 15.7), (s * 1.4, -2.9, z + 15.9), 1.1, 1.0)
