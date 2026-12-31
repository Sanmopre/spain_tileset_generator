"""Torre de Cristal, Madrid (César Pelli, 2008): 249 m, a cut crystal of clear glass with a winter garden at the top."""
from fetch_core.build.modelkit import *


def make(m):
    r = ccw(m.outline("torre_cristal")["parts"][0]["rings"][0])
    glass = m.curtain("glass_wall", "office_blue", (92, 116, 134), 0.5)
    m.material("edge", "steel", colour=(0.6, 0.63, 0.66), rough=0.25)
    c = r.mean(0)
    # the four main corners are cut by planes that widen upwards; the roof slopes between 210 and 249 m
    foot = rectangle(c[0], c[1], 48, 32, math.degrees(math.atan2(*(r[1] - r[0])[::-1])) if False else 0)
    u = max((r[(i + 1) % len(r)] - r[i] for i in range(len(r))), key=np.linalg.norm)
    turn = math.degrees(math.atan2(u[1], u[0]))
    w, d = 48.0, 31.5
    def ring(z, cut):
        """An octagon: at each corner two points, `cut` metres back along both sides."""
        q = []
        for (x, y), k in (((w / 2, -d / 2), cut[0]), ((w / 2, d / 2), cut[1]), ((-w / 2, d / 2), cut[2]), ((-w / 2, -d / 2), cut[3])):
            sx, sy = np.sign(x), np.sign(y)
            a, b = (x - sx * k, y), (x, y - sy * k * 0.8)
            q += [a, b] if sx * sy < 0 else [b, a]
        return [(x, y, z if not callable(z) else z(x, y)) for x, y in q]
    with m.at(c[0], c[1], 0, turn):
        roof = lambda x, y: 230 + 19 * (x / 24 * 0.6 + y / 16 * 0.4)
        levels = [ring(0, (1, 12, 1, 12)), ring(105, (6.5, 6.5, 6.5, 6.5)), ring(roof, (12, 1, 12, 1))]
        m.grid(glass, levels, smooth=False, close=True)
        for i in range(8):
            for a, b in zip(levels, levels[1:]):
                m.beam("edge", a[i], b[i], 0.35)
            m.beam("edge", levels[-1][i], levels[-1][(i + 1) % 8], 0.6)
        m.cap(glass, [p[:2] for p in levels[-1]], lambda x, y: roof(x, y) - 4)
        m.box("concrete", 0, 0, 205, 26, 14, 22)
        m.prism("edge", polygon([p[:2] for p in levels[0]]).buffer(3), 5.0, 5.7, bottom=True)
