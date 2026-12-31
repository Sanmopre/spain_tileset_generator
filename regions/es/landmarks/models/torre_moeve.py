"""Torre Moeve (Caja Madrid, Cepsa), Madrid (Foster + Partners, 2008): 248 m; three stacks of offices hang between two cores."""
from fetch_core.build.modelkit import *


def make(m):
    parts = m.outline("torre_moeve")["parts"]
    glass = m.curtain("glass_wall", "office_glass", (62, 74, 84), 0.5)
    m.material("core", "steel", colour=(0.36, 0.375, 0.39), rough=0.38, metal=0.7)
    for p in parts:
        h, low, ring = p["height"], p["min_height"] or 0.0, ccw(p["rings"][0])
        if h > 247:
            if low > 200:  # the beam across the top
                m.prism("core", ring, low, h, bottom=True)
                continue
            m.prism("core", ring, low, h, top="concrete")
            for z in range(12, 246, 12):
                m.sweep("core", ring, [(0, z), (0.12, z + 0.05), (0.12, z + 0.35), (0, z + 0.4)])
        elif polygon(ring).area > 150 and low < 20:
            continue
        else:
            m.prism(glass, ring, low, h, top="concrete", bottom=True)
    # the office floors, a little inside the outer layer of glass
    corners = [p for p in parts if (p["min_height"] or 0) in (92.1,)]
    body = polygon(shapely.union_all([polygon(p["rings"]) for p in corners] or [circle(0, 0, 5)]).convex_hull)
    body = body.buffer(-1.0, join_style="mitre")
    for a, b in ((25.6, 81.9), (92.1, 153.5), (163.7, 220.0)):
        m.prism(glass, body, a, b, top="concrete", bottom=True)
        for z in (a - 2.0, b):
            m.prism("core", body.buffer(1.1, join_style="mitre"), z, z + 2.0, bottom=True)
    m.prism(glass, body.buffer(-6), 0, 230, top="concrete")
