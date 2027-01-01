"""Torre Glòries, Barcelona (Jean Nouvel, 2005): 144 m, red at the foot to blue at the top behind 56,000 glass louvres."""
from fetch_core.build.modelkit import *


def make(m):
    line = np.array(m.plan("torre_glories")["w44213122"].exterior.coords)[:-1]
    N = 72
    line = even(line, N, start=0)
    c = line.mean(0)
    for k, v in {"red": (0.42, 0.03, 0.02), "rust": (0.45, 0.10, 0.03), "violet": (0.16, 0.05, 0.20), "blue": (0.02, 0.08, 0.34), "sky": (0.10, 0.26, 0.48), "grey": (0.34, 0.38, 0.42)}.items():
        m.material(k, "white_paint", colour=v, rough=0.25, surface="painted_metal")
    m.material("pane", "glass", colour=(0.03, 0.045, 0.06))
    m.material("louvre", "white_paint", colour=(0.42, 0.50, 0.58), rough=0.12, surface="glass")
    top = 144.4
    k = lambda z: np.where(z < 70, 1.0, np.maximum(1 - (np.maximum(z - 70, 0) / (top - 70)) ** 2.35, 0) ** 0.5)
    at = lambda z, s=1.0: np.column_stack([c + (line - c) * float(k(z)) * s, np.full(N, z)])
    rng = np.random.default_rng(144)
    zs = np.concatenate([np.arange(0, 118, 2.2), np.linspace(118, top - 0.15, 16)])
    names = ("red", "rust", "violet", "blue", "sky", "grey")
    for a, b in zip(zs, zs[1:]):
        t = a / top
        p = np.array([max(0, 0.75 - 2.2 * t), max(0, 0.35 - 0.9 * t), 0.12, 0.15 + 0.9 * t, 0.1 + 0.6 * t, 0.06 + 0.5 * t ** 2])
        pick = rng.choice(6, N, p=p / p.sum())
        lo, hi = at(a, 0.985), at(b, 0.985)
        hole = (rng.random(N) < 0.26) & (b < 122)
        for i in range(N):
            j = (i + 1) % N
            m.faces("pane" if hole[i] else names[pick[i]], [lo[i], lo[j], hi[j], hi[i]], [(0, 1, 2), (0, 2, 3)])
    for z in np.arange(1.5, 138, 1.5):   # louvres, tilted outwards
        m.grid("louvre", [at(z, 1.0), at(z + 0.28, 1.028 if z < 120 else 1.02)], close=True, smooth=False)
        m.grid("louvre", [at(z + 0.28, 1.028 if z < 120 else 1.02), at(z, 1.0)], close=True, smooth=False)
    for i in range(0, N, 3):
        q = [at(z, 1.0)[i] for z in zs[::4]]
        for a, b in zip(q, q[1:]):
            m.beam("steel", a, b, 0.10, 0.2, ends=False)
    m.grid("concrete", [at(0, 1.35) - (0, 0, 0.3), at(0, 1.35) + (0, 0, 0.3), at(0, 0.98) + (0, 0, 0.3)], close=True, smooth=False)
