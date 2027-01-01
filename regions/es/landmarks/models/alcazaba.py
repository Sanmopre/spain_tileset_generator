"""Alcazaba of the Alhambra, Granada (1238 on): red ramparts round a parade ground, the Torre de la Vela at its point. Stands on its hill."""
from fetch_core.build.modelkit import *

DEEP = -14.0   # the walls go on down the slope


def make(m):
    p = m.plan("alcazaba")["w26935518"]
    m.material("wall", "plaster", colour=(183, 124, 86), contrast=1.6)
    m.material("rough", "brick", colour=(168, 112, 78), contrast=0.8)
    m.material("trim", "stone", colour=(190, 148, 108))
    slit = Window(0.45, 1.5, "flat", depth=0.5, fill="shadow", bars=None, reveal="wall", trim=None, sill=False)
    twin = Window(1.3, 2.4, "horseshoe", depth=0.6, fill="shadow", bars=None, reveal="wall", trim=(0.15, 0.05), sill=False)
    ring = np.array(p.exterior.coords)[:-1]

    def rampart(line, h, thick=2.2, lo=DEEP, close=True):
        line = np.asarray(line, float)
        path = shapely.LineString(np.vstack([line, line[:1]]) if close else line)
        body = path.buffer(thick / 2, cap_style="flat", join_style="mitre")
        for q in shapely.get_parts(body):
            q = polygon(q)
            m.walls("wall", q, lo, h)
            m.cap("paving", q, h)
            m.merlons("wall", polygon(q.exterior.coords).exterior.coords[:-1], h, 0.9, 0.85, 0.95, 0.45, 0.5)

    def tower(x, y, w, d, h, turn, rows=(), lo=DEEP, bell=False):
        t = rectangle(x, y, w, d, turn)
        m.fronts("wall", t, lo, h, rows, least=3)
        r = ccw(np.array(t.exterior.coords))
        m.sweep("trim", r, [(0, h - 0.9), (0.18, h - 0.8), (0.18, h - 0.6), (0, h - 0.5)])
        m.cap("paving", t, h - 0.02)
        m.merlons("wall", polygon(t.buffer(-0.25, join_style="mitre")).exterior.coords[:-1], h, 1.0, 0.8, 1.2, 0.5, 0.6)
    inner = polygon(p.buffer(-1.3, join_style="mitre"))
    inner = max(shapely.get_parts(inner), key=lambda q: q.area)
    rampart(np.array(inner.exterior.coords)[:-1], 6.5)
    # the west point: the Torre de la Vela, 27 m, with its bell
    tower(-50.5, -8.0, 16.0, 16.0, 20.0, 6, [(4.0, slit, 2), (9.5, twin, 2), (15.0, twin, 2)])
    for s in (-1, 1):
        m.box("rough", -50.5 + s * 1.3, -8.0, 20, 0.9, 1.2, 4.0)
    m.box("rough", -50.5, -8.0, 24.0, 3.9, 1.4, 0.7)
    m.gable("tile", -50.5, -8.0, 24.7, 3.9, 1.4, 1.1, wall="rough")
    m.lathe("bronze", -50.5, -8.0, [(0.75, 21.6), (0.55, 22.0), (0.42, 22.9), (0.1, 23.3)], 14)
    # the east wall: Torre del Homenaje (26 m), Torre Quebrada, Torre del Adarguero
    tower(46.0, 34.5, 11.5, 11.5, 24.0, 0, [(5.0, slit, 2), (11.0, twin, 2), (17.0, twin, 2)])
    tower(46.5, 8.0, 9.0, 10.5, 18.0, 0, [(6.0, slit, 2), (12.0, twin, 1)])
    tower(39.5, -22.0, 9.0, 7.0, 14.0, 0, [(6.0, slit, 1)])
    # the gate of arms and smaller towers of the north and south walls
    tower(-24.5, 29.0, 9.5, 11.0, 13.0, 8, [(2.0, slit, 1), (7.0, twin, 2)])
    tower(-42.5, -29.5, 7.5, 9.0, 11.0, 0, [(5.0, slit, 1)])
    tower(0.0, 13.0, 6.0, 7.0, 10.5, 30, [(5.0, slit, 1)])
    tower(29.0, 28.5, 6.5, 6.5, 11.0, 30, [(5.0, slit, 1)])
    tower(-20.5, -21.0, 7.5, 5.0, 10.0, 0, [(5.0, slit, 1)])
    # the town of the guards: foot-high remains of its houses on the parade ground
    rng = np.random.default_rng(7)
    for i in range(8):
        for j, y in enumerate((-10.5, -3.5, 3.0)):
            x = -33.0 + i * 8.6
            w, d = 7.4, 5.6
            if not inner.buffer(-3).covers(rectangle(x, y, w, d)):
                continue
            h = 0.5 + 0.7 * rng.random()
            for a, b in (((-w / 2, -d / 2), (w / 2, -d / 2)), ((-w / 2, d / 2), (w * 0.2, d / 2)), ((-w / 2, -d / 2), (-w / 2, d / 2)), ((w * 0.1, -d / 2), (w * 0.1, d * 0.3))):
                m.beam("rough", (x + a[0], y + a[1], h / 2), (x + b[0], y + b[1], h / 2), 0.5, h)
