"""Torre Mapfre, Barcelona (Ortiz and León, 1992): 154 m, every window a small bay that juts from a white band."""
from fetch_core.build.modelkit import *


def make(m):
    p = m.plan("torre_mapfre")["w54747170"]
    r = ccw(np.array(p.exterior.coords)[:-1])
    m.material("band", "white_metal", colour=(206, 209, 211))
    m.material("pane", "glass", colour=(0.03, 0.05, 0.07))
    c = np.array(p.centroid.coords[0])
    core = polygon(p.buffer(-0.9, join_style="mitre"))
    m.walls("pane", core, 0, 154)
    for i in range(40):
        z = 8.0 + i * 3.6
        m.sweep("band", np.array(core.exterior.coords)[:-1], [(0, z), (0.9, z + 0.7), (0.9, z + 1.5), (0.0, z + 1.7)])
    for a, b in zip(r, np.roll(r, -1, axis=0)):   # the mullions of the slanting panes
        for t in np.linspace(0.02, 0.98, 20):
            x, y = a + (b - a) * t
            v = (np.array((x, y)) - c)
            q = c + v * (1 - 0.75 / 16.6)
            m.beam("band", (*q, 0), (*q, 153), 0.14, 0.2, ends=False)
    m.sweep("band", r, [(-0.9, 0), (0, 0), (0, 1.0), (-0.9, 1.0)])
    m.sweep("band", r, [(-0.9, 151.5), (0, 152), (0, 155.5), (-0.6, 155.5), (-0.6, 153.5)])
    m.cap("concrete", core, 153.6)
    m.box("band", *c, 153.6, 16, 16, 4.0, 45)
    m.beam("dark_metal", (*c, 157), (*c, 170), 0.4)
