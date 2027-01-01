"""Monument a Colom, Barcelona (Gaietà Buïgas, 1888): an iron column of 60 m with Columbus pointing out to sea."""
from fetch_core.build.modelkit import *


def make(m):
    m.plan("colom")
    m.material("iron", "bronze", colour=(0.055, 0.052, 0.045), rough=0.55)
    c = (0.1, 0.0)
    m.lathe("stone", *c, [(14.0, -0.5), (14.0, 0.3), (13.0, 0.3), (13.0, 0.6), (12.0, 0.6), (12.0, 0.9), (9.3, 0.9), (9.3, 4.2), (9.6, 4.4), (9.6, 5.0), (8.9, 5.0)], 32)
    m.cap("paving", circle(*c, 9.0, 32), 5.0)
    for i in range(8):   # lions of iron round the foot
        a = i * 45 + 22.5
        x, y = c[0] + 11.0 * math.cos(math.radians(a)), c[1] + 11.0 * math.sin(math.radians(a))
        with m.at(x, y, 0.9, a + 90):
            m.box("stone", 0, 0, 0, 1.7, 2.4, 1.3)
            m.loft("iron", [[(-0.5, 1.1, 1.3), (-0.5, -0.7, 1.3), (0.5, -0.7, 1.3), (0.5, 1.1, 1.3)], [(-0.4, 0.9, 2.1), (-0.4, -0.7, 2.6), (0.4, -0.7, 2.6), (0.4, 0.9, 2.1)]], top="iron")
            m.lathe("iron", 0, -0.9, [(0.3, 2.1), (0.62, 2.5), (0.6, 3.1), (0.2, 3.5)], 10)
            m.dome("iron", 0, -1.3, 2.5, 0.35, 0.4, 8)
            for s in (-0.35, 0.35):
                m.box("iron", s, -1.4, 1.3, 0.28, 1.2, 0.35)
        with m.at(c[0] + 8.9 * math.cos(math.radians(a - 22.5)), c[1] + 8.9 * math.sin(math.radians(a - 22.5)), 1.4, a - 22.5 + 90):
            m.box("bronze", 0, -0.45, 0.2, 4.2, 0.2, 2.2)
    o = circle(*c, 6.3, 8)
    m.fronts("stone", o, 5.0, 12.2, [(1.0 + 5.0, Window(2.0, 4.2, "round", depth=0.5, fill="stone", bars=None, reveal="stone", trim=(0.35, 0.2), sill=False), 1)], least=2)
    r = np.array(o.exterior.coords)[:-1]
    m.sweep("stone", r, [(0, 11.2), (0.7, 11.9), (0.7, 12.4), (0, 12.6)])
    m.cap("stone", o, 12.3)
    for i in range(4):   # the four regions of Spain, seated; winged figures above
        a = math.radians(i * 90 + 45)
        m.box("stone", c[0] + 6.6 * math.cos(a), c[1] + 6.6 * math.sin(a), 5.0, 2.0, 2.0, 1.6, math.degrees(a))
        m.statue("stone", c[0] + 6.6 * math.cos(a), c[1] + 6.6 * math.sin(a), 6.6, 3.4, math.degrees(a) + 90)
        x, y = c[0] + 4.2 * math.cos(a), c[1] + 4.2 * math.sin(a)
        m.statue("iron", x, y, 12.4, 3.6, math.degrees(a) + 90)
        for s in (-1, 1):
            b = a + s * 0.9
            m.beam("iron", (x, y, 15.0), (x + 1.7 * math.cos(b), y + 1.7 * math.sin(b), 17.4), 0.5, 0.15)
    m.lathe("stone", *c, [(3.2, 12.3), (3.2, 13.5), (2.6, 14.2), (2.6, 16.0), (2.9, 16.4)], 24)
    m.lathe("iron", *c, [(2.3, 16.0), (2.0, 17.2), (1.75, 18.0), (1.55, 46.0), (1.9, 46.6)], 20)
    for i in range(20):   # flutes
        a = i * math.pi / 10
        m.beam("iron", (c[0] + 1.77 * math.cos(a), c[1] + 1.77 * math.sin(a), 24), (c[0] + 1.6 * math.cos(a), c[1] + 1.6 * math.sin(a), 45.8), 0.16, 0.12, ends=False)
    m.lathe("iron", *c, [(1.75, 18.0), (2.05, 18.4), (1.95, 23.2), (1.7, 23.8)], 20)
    m.lathe("iron", *c, [(1.55, 45.6), (1.9, 46.5), (2.7, 49.2), (3.0, 49.6), (3.0, 50.2), (2.2, 50.2)], 20)
    m.cap("iron", circle(*c, 2.9, 20), 50.2)
    m.balustrade("iron", np.array(circle(*c, 2.8, 16).exterior.coords)[:-1], 50.2, 1.1)
    m.dome("gold", *c, 50.2, 1.9, 2.6, 20)
    m.lathe("iron", *c, [(1.0, 52.4), (1.1, 52.8), (0.8, 53.0)], 14)
    with m.at(*c, 52.9, 60):   # he points to the south-east, over the harbour
        m.statue("iron", 0, 0, 0, 7.0)
        m.beam("iron", (0.6, 0, 5.2), (1.4, -3.0, 5.6), 0.42)
        m.beam("iron", (1.4, -3.0, 5.6), (1.45, -3.7, 5.65), 0.16)
