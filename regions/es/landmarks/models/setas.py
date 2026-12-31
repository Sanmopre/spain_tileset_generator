"""Setas de Sevilla, Metropol Parasol (Jürgen Mayer H., 2011): six mushrooms of laminated timber on a 1.5 m grid."""
from fetch_core.build.modelkit import *

# trunks: x, y, radius of the cap, height of the cap
TRUNKS = ((-29, 12, 21, 23), (-24, -6, 19, 26), (3, 18, 22, 28.5), (22, 40, 17, 24), (14, -14, 18, 25), (14, -52, 21, 22))


def make(m):
    outline = max((polygon(p["rings"]) for p in m.outline("setas")["parts"]), key=lambda p: p.area)
    body = shapely.union_all([p for p in shapely.get_parts(outline)])
    m.material("timber", "white_paint", colour=(0.62, 0.52, 0.37), rough=0.75, surface="wood")
    m.material("deck", "concrete", colour=(224, 214, 190))
    pts = np.array(TRUNKS, float)

    def edge(x, y):
        return shapely.distance(shapely.points(x, y), body.exterior) * np.where(shapely.contains_xy(body, x, y), 1, -1)

    def shape(x, y):
        """Underside and top of the canopy at a point."""
        d = np.hypot(x[..., None] - pts[:, 0], y[..., None] - pts[:, 1])
        w = np.exp(-(d / 15) ** 2) + 1e-9
        top = (w * pts[:, 3]).sum(-1) / w.sum(-1) + 1.6 * np.sin(x / 9.0) * np.cos(y / 11.0)
        e = np.clip(edge(x, y), 0, None)
        top = top - 3.0 * np.exp(-e / 3.0)
        near = d.min(-1)
        thick = 1.0 + 2.6 * (1 - np.exp(-e / 5.0))
        funnel = np.clip((9.5 - near) / 6.8, 0, 1)
        low = top - thick - (top - thick) * funnel ** 2.2  # the trunks widen upwards
        return low, top

    x0, y0, x1, y1 = body.bounds
    step, fine = 1.5, 0.75
    for axis in (0, 1):  # two families of upright panels
        a0, a1, b0, b1 = (x0, x1, y0, y1) if axis == 0 else (y0, y1, x0, x1)
        for a in np.arange(math.ceil(a0 / step) * step, a1, step):
            b = np.arange(b0, b1 + fine, fine)
            x, y = (np.full(len(b), a), b) if axis == 0 else (b, np.full(len(b), a))
            inside = edge(x, y) > 0
            low, top = shape(x, y)
            runs = np.flatnonzero(np.diff(np.concatenate([[0], inside.astype(int), [0]])))
            for i, j in zip(runs[::2], runs[1::2]):
                if j - i < 2:
                    continue
                s = slice(i, j)
                t = 0.07
                nx, ny = (t, 0) if axis == 0 else (0, t)
                f = lambda k: np.stack([np.column_stack([x[s] + k * nx, y[s] + k * ny, z[s]]) for z in (low, top)])
                p, q = f(1), f(-1)
                if axis == 1:
                    p, q = q, p
                m.grid("timber", p, smooth=False)
                m.grid("timber", q[:, ::-1], smooth=False)
                m.grid("timber", np.stack([p[1], q[1]]), smooth=False)
                m.grid("timber", np.stack([q[0], p[0]]), smooth=False)
    # the winding walk on top, and the restaurant's round decks
    loop = [(-31, 30), (-37, 24), (-32, 12), (-30, 0), (-24, -6), (-13, -4), (-2, 2), (3, 15), (14, 24), (17, 34), (22, 46), (27, 46), (26, 36), (22, 25),
            (18, 14), (6, 8), (-3, -5), (4, -16), (14, -24), (12, -34), (5, -36), (1, -30), (4, -20), (-8, -8), (-20, 4), (-24, 16), (-27, 28)]
    line = shapely.Polygon(loop).buffer(3).buffer(-3).exterior
    p = np.array([line.interpolate(t).coords[0] for t in np.linspace(0, line.length, 180)[:-1]])
    e = np.roll(p, -1, 0) - np.roll(p, 1, 0)
    e /= np.linalg.norm(e, axis=1)[:, None]
    nrm = np.column_stack([e[:, 1], -e[:, 0]])
    _, top = shape(p[:, 0], p[:, 1])
    for _ in range(12):
        top = (np.roll(top, 1) + top * 2 + np.roll(top, -1)) / 4
    z = top + 0.9
    row = lambda o, dz: np.column_stack([p + nrm * o, z + dz])
    m.grid("deck", np.stack([row(1.3, 0), row(-1.3, 0)]), close=True)
    m.grid("deck", np.stack([row(1.3, -0.5), row(1.3, 0)]), close=True)
    m.grid("deck", np.stack([row(-1.3, 0), row(-1.3, -0.5)]), close=True)
    m.grid("deck", np.stack([row(-1.3, -0.5), row(1.3, -0.5)]), close=True)
    for o in (1.25, -1.25):
        m.tube("steel", np.vstack([row(o, 1.05), row(o, 1.05)[:1]]), 0.035, 5)
        for i in range(0, len(p), 2):
            q = row(o, 0)[i]
            m.beam("steel", q, q + (0, 0, 1.05), 0.04)
    for x, y, r in ((-24, -4, 8.5), (3, 17, 8.0)):
        zz = float(shape(np.array([x]), np.array([y]))[1][0]) + 0.6
        m.lathe("deck", x, y, [(r - 0.3, zz - 0.8), (r, zz - 0.5), (r, zz), (0, zz)], 40)
        m.lathe("glass", x, y, [(r * 0.55, zz), (r * 0.6, zz + 2.6)], 32)
        m.lathe("deck", x, y, [(r * 0.75, zz + 2.6), (r * 0.72, zz + 2.9), (0, zz + 3.1)], 32)
    # the market hall below: a raised plaza with stairs
    hall = next((polygon(p["rings"]) for p in m.outline("setas")["parts"] if polygon(p["rings"]).area < 6000 and len(p["rings"][0]) < 60), None)
    if hall is not None:
        m.prism("concrete", hall.buffer(-0.5), 0, 4.8, top="paving")
        m.steps("concrete", hall.centroid.x, hall.bounds[1] + 0.5, 0, 26, 10, 4.8, 16)
    for x, y, *_ in TRUNKS[1:3]:  # the lifts stand inside the trunks
        m.lathe("concrete", x, y, [(2.2, 0), (2.2, 20)], 20)
