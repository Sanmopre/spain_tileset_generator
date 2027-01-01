"""Hotel W, Barcelona (Ricardo Bofill, 2009): the glass sail of 99 m beside the sea, on its podium."""
from fetch_core.build.modelkit import *


def make(m):
    p = m.plan("hotel_w")["r21282017"]
    glass = m.curtain("sail", "office_glass", (120, 140, 152), 0.45)
    dark = m.curtain("dark", "office_glass", (70, 82, 92), 0.5)
    m.material("white", "white_metal", colour=(222, 224, 226))
    m.material("deck", "concrete", colour=(196, 180, 156))
    m.material("pool", "glass", colour=(0.02, 0.22, 0.30))
    pod = polygon(p.exterior.coords)
    m.walls("white", pod, 0, 8.0)
    m.cap("deck", pod, 8.0)
    r = np.array(pod.exterior.coords)[:-1]
    m.sweep("white", r, [(0, 7.2), (0.3, 7.4), (0.3, 9.0), (0, 9.0)])
    for x, y, w, d in ((-37, 75, 17, 7), (52, 44, 9, 17)):
        m.prism("white", rectangle(x, y, w + 1.6, d + 1.6, -8), 8.0, 8.25)
        m.cap("pool", rectangle(x, y, w, d, -8), 8.3)
    with m.at(0.0, 12.0, 0, -7.0):
        # the slab behind the sail, and the lower wing
        slab = shapely.box(-37, -20, 36, -6)
        for q, h in ((slab, 70.0), (shapely.box(-37, -6, -19, 20), 62.0)):
            m.walls(dark, q, 0, h)
            m.cap("concrete", q, h)
            e = np.array(ccw(np.array(q.exterior.coords)))
            for z in np.arange(11, h, 3.6):
                m.sweep("white", e, [(0, z - 0.25), (0.25, z - 0.25), (0.25, z + 0.25), (0, z + 0.25)])
            m.sweep("white", e, [(0, h - 0.5), (0.35, h - 0.5), (0.35, h + 1.2), (0, h + 1.2)])
        # the sail: a lens in plan whose seaward edge leans back as it rises
        n = 28
        def ring(z):
            x1 = 40.0 - 15.0 * (max(z, 0) / 98.8) ** 2.4
            x0 = -21.0
            t = np.linspace(0, math.pi, n)
            x = (x0 + x1) / 2 - (x1 - x0) / 2 * np.cos(t)
            y = np.sin(t) ** 0.85
            return np.column_stack([np.concatenate([x, x[::-1][1:-1]]), np.concatenate([5.0 - 14.0 * y, (5.0 + 14.0 * y)[::-1][1:-1]]), np.full(2 * n - 2, z)])
        zs = np.linspace(0, 98.8, 28)
        m.grid(glass, [ring(z) for z in zs], close=True)
        for z in np.arange(8.0, 98.8, 3.63):
            a = ring(z)
            m.sweep("white", a[:, :2], [(0, z - 0.1), (0.22, z - 0.1), (0.22, z + 0.14), (0, z + 0.14)])
        for i in (0, n - 1):
            q = [ring(z)[i] for z in zs]
            for a, b in zip(q, q[1:]):
                m.beam("white", a, b, 0.9, 0.9, ends=False)
        a = ring(98.8)
        m.sweep("white", a[:, :2], [(0, 98.0), (0.5, 98.0), (0.5, 100.0), (0, 100.0)])
        m.cap("concrete", a[:, :2], 97.5)
        for x in np.linspace(-16, 20, 10):   # the open frame on top
            m.beam("white", (x, -4, 99.6), (x, 14, 99.6), 0.3, 0.5)
