"""Torre Emperador (Espacio), Madrid (Pei Cobb Freed, 2008): 230 m, a square at the foot that turns into two crossing arcs."""
from fetch_core.build.modelkit import *


def make(m):
    parts = sorted((p for p in m.outline("torre_emperador")["parts"] if p["height"]), key=lambda p: p["height"])
    glass = m.curtain("glass_wall", "office_glass", (84, 98, 106), 0.5)
    m.material("edge", "steel", colour=(0.55, 0.57, 0.58), rough=0.3)
    levels = {}
    for p in parts:
        levels.setdefault(p["height"], p)
    hs = [h for h in levels if h >= 16]
    rings = [np.column_stack([even(levels[h]["rings"][0], 96, start=12), np.full(96, h)]) for h in hs[::2] + ([hs[-1]] if hs[-1] not in hs[::2] else [])]
    foot = rings[0].copy()
    foot[:, 2] = 0
    m.grid(glass, [foot] + rings, close=True)
    for r in ([foot] + rings)[1:]:
        m.grid("edge", [r + (0, 0, -0.35), (r - np.append(r[:, :2].mean(0), 0)) * (1.006, 1.006, 1) + np.append(r[:, :2].mean(0), 0), r + (0, 0, 0.35)], close=True, smooth=False)
    last = rings[-1]
    m.cap("concrete", last[:, :2], hs[-1] - 6)
    inside = (last - np.append(last[:, :2].mean(0), 0)) * (0.98, 0.98, 1) + np.append(last[:, :2].mean(0), 0)
    m.grid("edge", [inside, inside - (0, 0, 6)], close=True)
    c = last[:, :2].mean(0)
    m.box("concrete", c[0], c[1], hs[-1] - 6, 14, 14, 4, 12)
    low = polygon(foot[:, :2]).buffer(4)
    m.prism("edge", low, 7, 7.8, bottom=True)
