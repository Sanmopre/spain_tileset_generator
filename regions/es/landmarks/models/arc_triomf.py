"""Arc de Triomf, Barcelona (Josep Vilaseca, 1888): the gate of the world fair in red brick, 30 m high."""
from fetch_core.build.modelkit import *


def make(m):
    m.plan("arc_triomf")
    m.material("red", "brick", colour=(178, 108, 80), contrast=0.9)
    m.material("trim", "white_stone", colour=(206, 190, 160))
    m.material("green", "white_paint", colour=(0.06, 0.20, 0.16), rough=0.4, surface="roof_tile")
    with m.at(-0.3, 3.5, 0, 45.0):
        W, D = 27.0, 8.6
        arch = Window(9.6, 17.6, "round", depth=D / 2, fill=None, bars=None, reveal="red", trim=(1.5, 0.35), trim_mat="trim", sill=False)
        for t in (0, 180):
            with m.at(turn=t):
                m.wall("red", (-W / 2, -D / 2), (W / 2, -D / 2), 0, 24.5, [(W / 2, 0.0, arch)])
                m.wall("red", (W / 2, -D / 2), (W / 2, D / 2), 0, 24.5)
                m.box("trim", 0, -D / 2 - 0.35, 19.0, W - 4, 0.5, 3.2)   # the frieze, with figures
                for x in np.linspace(-10.5, 10.5, 22):
                    m.statue("trim", x, -D / 2 - 0.75, 19.3, 2.5)
                for k in range(25):   # brick patterns
                    m.box("green" if k % 2 else "trim", -12.0 + k, -D / 2 - 0.05, 17.9, 0.55, 0.2, 0.55)
                for s in (-1, 1):   # round corner piers with their crowns
                    x, y = s * 11.3, -D / 2 - 0.5
                    m.lathe("red", x, y, [(2.15, 0), (2.15, 1.6), (1.75, 2.0), (1.75, 23.2)], 20)
                    m.lathe("trim", x, y, [(2.3, 0), (2.3, 1.2), (1.9, 1.5)], 20)
                    for z in (6.0, 12.0, 17.5):
                        m.lathe("trim", x, y, [(1.75, z), (2.0, z + 0.2), (2.0, z + 0.6), (1.75, z + 0.8)], 20)
                    for z in (8.5, 14.5):
                        for i in range(8):
                            a = i * math.pi / 4
                            m.box("green", x + 1.75 * math.cos(a), y + 1.75 * math.sin(a), z, 0.2, 0.5, 1.4, math.degrees(a))
                    m.lathe("trim", x, y, [(1.75, 22.8), (2.3, 23.6), (2.3, 24.2)], 20)
                    m.lathe("red", x, y, [(1.9, 24.2), (1.9, 27.0), (2.2, 27.4), (2.2, 27.8)], 16)
                    m.dome("green", x, y, 27.8, 1.9, 1.8, 16, ribs=8, rib="trim")
                    m.lathe("trim", x, y, [(0.3, 29.4), (0.15, 30.4), (0.02, 31.0)], 8)
                    m.statue("trim", s * 7.4, -D / 2 - 1.3, 9.4, 3.4)
                    m.box("trim", s * 7.4, -D / 2 - 0.9, 8.6, 1.8, 1.6, 0.8)
                m.box("trim", 0, -D / 2 - 0.45, 22.3, W - 1, 0.9, 0.8)
                for k in range(20):
                    m.box("trim", -11.4 + k * 1.2, -D / 2 - 0.3, 21.3, 0.35, 0.6, 1.0)
                m.box("trim", 0, -D / 2 - 0.5, 16.4, 2.6, 0.9, 3.4)   # the shield over the keystone
        m.cap("paving", rectangle(0, 0, W, D), 24.5)
        r = np.array(rectangle(0, 0, W - 0.6, D - 0.6).exterior.coords)[:-1]
        m.balustrade("trim", r, 24.5, 1.5, every=2.6)
        for s in (-1, 1):
            m.porch("red", 0, s * (D / 2 - 0.7), 24.5, 9.0, 1.2, 2.6, top="trim", turn=0 if s < 0 else 180)
