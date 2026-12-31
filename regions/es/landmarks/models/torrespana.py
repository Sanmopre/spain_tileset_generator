"""Torrespaña, Madrid (Emilio Fernández Martínez de Velasco, 1982): 231 m, a concrete shaft, a round head and a mast."""
from fetch_core.build.modelkit import *


def make(m):
    m.material("shaft", "concrete", colour=(196, 193, 186))
    m.material("red", "white_paint", colour=(0.55, 0.03, 0.02), surface="painted_metal")
    m.material("white", "white_paint", colour=(0.78, 0.78, 0.76), surface="painted_metal")
    m.material("lamp", "white_paint", colour=(0.5, 0.02, 0.01), glow=(1.0, 0.04, 0.02), surface="light")
    glass = m.curtain("glass_wall", "office_glass", (52, 60, 68), 0.5)
    m.lathe("shaft", 0, 0, [(9.5, 0), (7.4, 6), (6.2, 16), (5.6, 60), (5.2, 118)], 48)
    for k in range(8):
        a = math.radians(45 * k)
        m.beam("shaft", (6.6 * math.cos(a), 6.6 * math.sin(a), 0), (5.3 * math.cos(a), 5.3 * math.sin(a), 118), 1.1, 0.8)
    # the head: four storeys that widen, then narrow
    m.lathe("shaft", 0, 0, [(5.2, 116), (6.0, 118), (13.2, 123.5), (13.2, 125.0)], 64)
    z = 125.0
    for r in (13.0, 13.8, 13.8, 12.6):
        m.lathe(glass, 0, 0, [(r - 0.6, z), (r - 0.6, z + 3.2)], 64)
        m.lathe("shaft", 0, 0, [(r - 0.6, z + 3.1), (r + 0.5, z + 3.2), (r + 0.5, z + 4.4), (r - 1.0, z + 4.5)], 64)
        z += 4.5
    m.lathe("shaft", 0, 0, [(13.0, z), (12.6, z + 0.2), (7.0, z + 0.4), (7.0, z + 6.0), (4.0, z + 6.2)], 48)
    for k in range(12):  # dishes and drums on the terraces
        a = math.radians(30 * k + 10)
        m.lathe("white", 10.6 * math.cos(a), 10.6 * math.sin(a), [(0.2, z), (0.2, z + 1.4), (1.1, z + 1.6), (1.1, z + 2.5), (0.2, z + 3.4), (0, z + 3.4)], 14)
    z += 6.2
    m.lathe("shaft", 0, 0, [(3.0, z), (2.6, z + 18)], 24)
    for i in range(3):
        m.lathe("white", 0, 0, [(3.0, z + 3 + 5 * i), (4.4, z + 3.2 + 5 * i), (4.4, z + 3.8 + 5 * i), (3.0, z + 4 + 5 * i)], 32)
    z += 18
    n = 9
    for i in range(n):  # the mast in red and white
        r0, r1 = 1.5 - 1.2 * i / n, 1.5 - 1.2 * (i + 1) / n
        h = (231 - z) / n
        m.lathe("red" if i % 2 == 0 else "white", 0, 0, [(r0, z + h * i), (r1, z + h * (i + 1))], 12)
    for q in (z, 200, 231):
        m.lathe("lamp", 0, 0, [(1.7 if q < 230 else 0.05, q - 0.2), (1.9 if q < 230 else 0.3, q), (1.9 if q < 230 else 0.3, q + 0.4), (0.02, q + 0.8)], 12)
    m.prism("shaft", circle(0, 0, 21, 48), 0, 5.0, top="concrete")
    m.lathe(glass, 0, 0, [(21.1, 1.0), (21.1, 4.2)], 48)
