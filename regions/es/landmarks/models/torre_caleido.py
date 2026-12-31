"""Torre Caleido, Madrid (Fenwick Iribarren, Serrano-Suñer, 2021): 181 m, a slab across a long terraced base."""
from fetch_core.build.modelkit import *


def make(m):
    parts = m.outline("torre_caleido")["parts"]
    glass = m.curtain("glass_wall", "office_fins", (120, 122, 118), 0.5)
    dark = m.curtain("dark_wall", "office_glass", (46, 54, 60), 0.5)
    m.material("white", "white_metal", colour=(235, 235, 232), rough=0.5)
    for p in parts:
        h, low, ring = p["height"], p["min_height"] or 0.0, ccw(p["rings"][0])
        if h < 30:
            m.prism(dark, ring, 0, h, top="paving")
            m.sweep("white", ring, [(0, h - 1.2), (0.9, h - 1.2), (0.9, h + 0.9), (-0.4, h + 0.9)])
            for z in (5, 10):
                if z < h - 3:
                    m.sweep("white", ring, [(0, z), (0.7, z), (0.7, z + 0.7), (0, z + 0.7)])
        elif h > 180:
            m.prism(glass, polygon(ring).buffer(-0.4, join_style="mitre"), h * 0 + 14, h - 1, top="concrete")
            m.sweep("white", ring, [(-0.4, h - 2), (0.2, h - 2), (0.2, h + 1), (-0.6, h + 1)])
            for x, y in ring:  # white corners, all the way up
                m.box("white", x, y, 14, 1.4, 1.4, h - 13, 12)
            for z in (40, 150):
                m.sweep("white", ring, [(-0.4, z), (0.3, z), (0.3, z + 1.4), (-0.4, z + 1.4)])
        else:
            m.prism(dark, polygon(ring).buffer(0.3, join_style="mitre"), low, h, top="concrete", bottom=True)
