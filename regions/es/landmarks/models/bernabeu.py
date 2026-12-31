"""Estadio Santiago Bernabéu, Madrid, after its rebuilding (gmp, L35, Ribas, 2019 to 2024): steel louvres and a closed roof edge."""
from fetch_core.build.modelkit import *


def make(m):
    N = 288
    line = even(m.outline("bernabeu")["parts"][0]["rings"][0], N, start=0)
    line = (line + np.roll(line, 1, 0) + np.roll(line, -1, 0)) / 3
    c = np.array((0.0, -2.0))
    a = np.arctan2(line[:, 1] - c[1], line[:, 0] - c[0])
    m.material("louvre", "steel", colour=(0.62, 0.64, 0.66), rough=0.3, metal=0.9)
    m.material("roof_steel", "white_metal", colour=(206, 210, 213), rough=0.42)
    m.material("seat", "concrete", colour=(38, 60, 122), surface="plastic")
    m.material("seat2", "concrete", colour=(214, 216, 220), surface="plastic")
    m.material("lamp", "white_paint", colour=(0.9, 0.9, 0.85), glow=(1.0, 0.97, 0.9), surface="light")
    lobby = m.curtain("lobby", "office_glass", (52, 58, 64), 0.5)
    at = lambda k, z: np.column_stack([c + (line - c) * np.reshape(k, (-1, 1)), np.broadcast_to(z, N)])
    # the skin: bands of louvres that swell and twist around the building
    top = 51.0 + 3.0 * np.cos(2 * a) + 1.5 * np.sin(3 * a + 1)
    foot = 7.0 + 2.5 * np.sin(2 * a + 0.6)
    m.grid(lobby, [at(0.935, 0.0), at(0.935, 12.0)], close=True)
    n = 40
    body = lambda t: 0.955 + 0.045 * np.sin(np.pi * np.clip(t * 0.92 + 0.08, 0, 1)) ** 0.7
    rows = []
    for i in range(n + 1):
        t = i / n
        z = foot + (top - foot) * t
        wave = 0.5 + 0.5 * np.sin(3 * a + 5.0 * t + 0.8 * np.sin(2 * a))
        rows.append((body(t) - 0.0045 * wave, z))
        if i < n:
            z1 = foot + (top - foot) * (t + 0.72 / n)
            rows.append((body(t + 0.72 / n) + 0.0045 * wave, z1))
    m.grid("louvre", [at(k, z) for k, z in rows], close=True, smooth=False)
    m.grid("louvre", [at(0.935, 9.0), at(rows[0][0], rows[0][1])], close=True)
    # roof: rings of standing seams towards the opening over the pitch
    turn = math.radians(-4.0)
    hole = rounded(74, 112, 9, 71, 0, 0)[:N]
    hole = np.array([shapely.LinearRing(rounded(72, 108, 8, 12)).interpolate(i / N, normalized=True).coords[0] for i in range(N)])
    hole = hole @ np.array([[math.cos(turn), math.sin(turn)], [-math.sin(turn), math.cos(turn)]]) + (-5.0, -3.0)
    h = np.arctan2(hole[:, 1] + 3, hole[:, 0] + 5)
    k = int(np.argmin(np.abs(np.angle(np.exp(1j * (h - a[0]))))))
    hole = np.roll(hole, -k, 0)
    inner = np.column_stack([hole, np.full(N, 46.0)])
    outer = at(body(1.0), top)
    rows = []
    for i in range(23):
        t = i / 22
        p = outer + (inner - outer) * t
        p[:, 2] += 4.5 * math.sin(math.pi * t) ** 0.8
        rows += [p, p + (0, 0, 0.45)] if i % 2 else [p]
    m.grid("roof_steel", rows, close=True, smooth=False)
    under = inner - (0, 0, 3.4)
    m.grid("roof_steel", [inner, under][::1], close=True, smooth=False) if False else m.grid("roof_steel", [under[::-1], inner[::-1]], close=True, smooth=False)
    m.grid("roof_steel", [(outer - (0, 0, 7.5))[::1], under][::-1], close=True, smooth=False)
    for i in range(0, N, 6):  # floodlights along the edge of the opening
        p, q = under[i], under[(i + 3) % N]
        m.beam("lamp", p + (0, 0, 0.6), q + (0, 0, 0.6), 0.5)
    # the pitch and the stands
    m.material("grass", "grass")
    m.football(-5.0, -3.0, 0.05, -4.0)
    with m.at(-5.0, -3.0, 0, -4.0):
        ring = lambda e, z, r=6: np.column_stack([rounded(82 + 2 * e, 120 + 2 * e * 0.72, r + e * 0.5, 10), np.full(44, z)])
        m.cap("concrete", polygon(rounded(150, 170, 20)).difference(rectangle(0, 0, 77, 116)), 0.02)
        m.grid("seat2", [ring(0, 0.0)[::-1], ring(0, 1.2)[::-1]], close=True, smooth=False)
        for e0, z0, e1, z1, mat in ((0, 1.2, 21, 10.5, "seat"), (20, 14.0, 30, 20.0, "seat"), (31, 23.0, 42, 31.0, "seat"), (42, 34.0, 53, 44.0, "seat")):
            m.bowl(mat, (ring(e0, z0), ring(e1, z1)))
            m.grid("seat2", [ring(e0, z0 - 2.6)[::-1], ring(e0, z0)[::-1]], close=True, smooth=False)
            m.grid(lobby, [ring(e1, z1)[::-1], ring(e1, z1 + 3.4)[::-1]], close=True, smooth=False)
            m.grid("seat2", [ring(e1 + 0.2, z1 - 3.0), ring(e0, z0 - 2.6)], close=True, smooth=False)
        for i in range(0, 44, 2):  # stairs
            for e0, z0, e1, z1 in ((0, 1.3, 21, 10.6), (42, 34.1, 53, 44.1), (31, 23.1, 42, 31.1)):
                p, q = ring(e0, z0)[i], ring(e1, z1)[i]
                m.beam("seat2", p, q, 1.1, 0.3)
