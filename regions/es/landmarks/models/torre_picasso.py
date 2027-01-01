"""Torre Picasso, Madrid (Minoru Yamasaki, 1988): 157 m of white aluminium piers over tall arches."""
from fetch_core.build.modelkit import *


def make(m):
    ring = ccw(m.outline("torre_picasso")["parts"][0]["rings"][0])
    body = polygon(ring)
    top = 157.0
    glass = m.curtain("glass_wall", "office_glass", (40, 46, 52), 0.5)
    m.material("skin", "white_metal", colour=(232, 232, 228), rough=0.5)
    inner = body.buffer(-0.45, join_style="mitre")
    m.prism(glass, inner, 0, top - 6, top=None)
    m.prism("skin", body, top - 6, top, top="concrete")
    m.sweep("skin", ring, [(0, top - 6.4), (0.35, top - 6.2), (0.35, top - 5.6), (0, top - 5.4)])
    r = np.array(polygon(ring).exterior.coords)
    pier = Part()
    pier.box("skin", 0, 0.05, 12.0, 0.95, 0.9, top - 18)
    band = Part()
    for a, b in zip(r, r[1:]):
        length = math.dist(a, b)
        turn = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
        n = max(1, round(length / 2.15))
        for i in range(n + 1):
            q = a + (b - a) * i / n
            m.put(pier, q[0], q[1], 0, turn)
        with m.at(a[0], a[1], 0, turn):
            for j in range(1, 38):
                m.box("skin", length / 2, 0.22, 12.0 + j * 3.75, length, 0.3, 1.05)
    # tall round arches at the foot, dark glass behind
    w = Window(8.4, 11.0, "round", depth=2.2, bars=(4, 5), bar="steel", reveal="skin", trim=(0.7, 0.3), sill=False)
    for a, b in zip(r, r[1:]):
        m.front("skin", a, b, 0, 13.5, [(0, w, 3, 2.0)] if math.dist(a, b) > 30 else [])
    for x, y, s in ((-4, 6, 9), (5, -6, 12)):              # (the helicopter deck of the map stands over them: tiler helipads)
        m.box("concrete", x, y, top, s, 7, 2.4)
