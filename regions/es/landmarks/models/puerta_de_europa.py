"""Puerta de Europa, Madrid (Johnson/Burgee, 1996): two towers of 114 m that lean 15 degrees towards each other."""
from fetch_core.build.modelkit import *


def make(m, side):
    parts = sorted(m.outline(f"puerta_europa_{side}")["parts"], key=lambda p: p["height"])
    low, high = (ccw(p["rings"][0]) for p in (parts[0], parts[-1]))
    # the top storey's outline starts at the same corner
    k = min(range(4), key=lambda i: sum(math.dist(a - low.mean(0), b - high.mean(0)) for a, b in zip(low, np.roll(high, -i, 0))))
    high = np.roll(high, -k, 0)
    top = 114.7
    glass = m.curtain("glass_wall", "office_glass", (46, 50, 54), 0.45)
    m.material("rib", "steel", colour=(0.42, 0.43, 0.44), rough=0.4)
    at = lambda i, t: np.append(low[i % 4] + (high[i % 4] - low[i % 4]) * t, top * t)
    ring = lambda t, out=0.0: np.array([at(i, t) for i in range(4)]) + 0
    m.grid(glass, [ring(0), ring(1)], smooth=False, close=True)
    c = lambda t: ring(t)[:, :2].mean(0)
    push = lambda p, t, d: np.append(c(t) + (p[:2] - c(t)) * (1 + d / 17.6), p[2])
    for i in range(4):
        m.beam("rib", push(at(i, 0), 0, 0.2), push(at(i, 1), 1, 0.2), 1.5)  # corners
        point = lambda u, t: push(at(i, t) + (at(i + 1, t) - at(i, t)) * u, t, 0.25)
        lean = (high.mean(0) - low.mean(0)) / 31.0
        edge = (low[(i + 1) % 4] - low[i]) / np.linalg.norm(low[(i + 1) % 4] - low[i])
        if abs(edge @ lean) > 0.5:  # the sides that show the slant: an upright and the two diagonals of the bracing
            m.beam("rib", point(0.5, 0), point(0.5, 1), 1.3)
            for a, b in (((0, 0), (1, 0.55)), ((1, 0.0), (0, 0.55)), ((0, 0.55), (1, 1.0)), ((1, 0.55), (0, 1.0))):
                m.beam("rib", point(*a), point(*b), 1.1)
        else:
            for u in (0.25, 0.5, 0.75):
                m.beam("rib", point(u, 0), point(u, 1), 0.8)
        for j in range(1, 27):
            m.beam("rib", point(0, j / 27), point(1, j / 27), 0.3)
        for j in (0.015, 0.3, 0.55, 0.985):
            m.beam("rib", point(0, j), point(1, j), 1.1)
    m.cap("concrete", high, top)
    with m.at(*high.mean(0), top):
        m.prism("rib", rectangle(0, 0, 35, 35, math.degrees(math.atan2(*(high[1] - high[0])[::-1]))).difference(
            rectangle(0, 0, 33.8, 33.8, math.degrees(math.atan2(*(high[1] - high[0])[::-1])))), 0, 1.4)
        m.material("deck", "concrete", colour=(56, 88, 140) if side == "oeste" else (150, 74, 50))
        m.lathe("deck", 0, 0, [(11, 0), (11, 2.6), (0, 2.6)], 40)  # helicopter deck
        m.material("line", "white_paint", colour=(0.8, 0.8, 0.8))
        m.lathe("line", 0, 0, [(8.6, 2.63), (8.0, 2.63)], 40)
        for x in (-1.5, 1.5):
            m.box("line", x, 0, 2.6, 0.5, 5, 0.04)
        m.box("line", 0, 0, 2.6, 3, 0.5, 0.04)
    # the hall at its foot
    m.prism("rib", polygon(low).buffer(1.2, join_style="mitre"), 0, 0.5)
