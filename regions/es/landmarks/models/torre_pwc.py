"""Torre PwC (Sacyr Vallehermoso), Madrid (Carlos Rubio, Enrique Álvarez-Sala, 2008): 236 m, three curved lobes in scales of glass."""
from fetch_core.build.modelkit import *


def make(m):
    ring = ccw(m.outline("torre_pwc")["parts"][0]["rings"][0])
    top = 236.0
    glass = m.curtain("glass_wall", "office_glass", (58, 72, 86), 0.5)
    body = polygon(ring)
    m.prism(glass, body.buffer(-0.3), 0, top - 8, top="concrete")
    m.material("scale", "steel", colour=(0.30, 0.36, 0.42), rough=0.18, metal=0.6)
    # glass scales: each storey's screen leans out over the one below
    for i in range(int((top - 16) / 4.0)):
        z = 10 + i * 4.0
        m.sweep("scale", ring, [(-0.05, z), (0.42, z - 0.1), (0.42, z + 0.05), (0.0, z + 0.5)])
    m.walls("scale", body, top - 8, top)
    m.walls("scale", shapely.Polygon(np.array(body.buffer(-0.5).exterior.coords)[::-1]), top - 8, top)
    c = body.centroid
    m.lathe("concrete", c.x, c.y, [(12, top - 8), (12, top - 1), (0, top - 1)], 32)
    m.tube("steel", [(c.x, c.y, top - 1), (c.x, c.y, top + 8)], [0.3, 0.1])
