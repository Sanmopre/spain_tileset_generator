"""Towers of the harbour cable car, Barcelona (Carles Buïgas, 1931): Sant Sebastià, 78 m on the beach; Jaume I, 107 m on the quay."""
from fetch_core.build.modelkit import *


def make(m, variant="sebastia"):
    tall = variant == "jaume"
    H, deck = (107.0, 66.0) if tall else (78.0, 64.0)
    base = 9.5 if tall else 11.0
    m.footprint = circle(0, 0, base * 1.15, 24)
    m.material("iron", "white_paint", colour=(0.30, 0.31, 0.31), rough=0.55, surface="painted_metal")
    n = 4 if tall else 8
    leg = lambda z: 2.6 + (base - 2.6) * (1 - min(z / deck, 1.0)) ** 1.6
    off = 45 if tall else 22.5
    P = lambda i, z: np.array((leg(z) * math.cos(math.radians(off + i * 360 / n)), leg(z) * math.sin(math.radians(off + i * 360 / n)), z))
    zs = [0.0]
    while zs[-1] < deck - 1:
        zs.append(min(deck, zs[-1] + max(3.2, leg(zs[-1]) * 0.85)))
    for i in range(n):
        m.box("concrete", *P(i, 0)[:2], -0.5, 2.0, 2.0, 1.4, off + i * 360 / n)
        for a, b in zip(zs, zs[1:]):
            m.beam("iron", P(i, a), P(i, b), 0.55)
            m.beam("iron", P(i, b), P((i + 1) % n, b), 0.25)
            m.beam("iron", P(i, a), P((i + 1) % n, b), 0.2, ends=False)
            m.beam("iron", P((i + 1) % n, a), P(i, b), 0.2, ends=False)
    m.box("iron", 0, 0, 0, 2.4, 2.4, deck)   # the lift
    # the station: a round room with windows, galleries above
    m.lathe("iron", 0, 0, [(2.6, deck - 2.0), (6.6, deck), (6.6, deck + 1.1)], 24)
    m.lathe("glass", 0, 0, [(6.4, deck + 1.1), (6.4, deck + 3.6)], 24)
    m.lathe("iron", 0, 0, [(6.4, deck + 3.5), (7.2, deck + 3.7), (7.2, deck + 4.0), (0.2, deck + 4.9)], 24)
    for i in range(24):
        a = i * math.pi / 12
        m.beam("iron", (6.45 * math.cos(a), 6.45 * math.sin(a), deck + 1), (6.45 * math.cos(a), 6.45 * math.sin(a), deck + 3.6), 0.12)
    if tall:
        top = lambda z: 2.6 - 2.1 * (z - deck) / (H - deck)
        q = [deck + 4, *np.arange(deck + 8, H - 2, 4.0), H]
        for a, b in zip(q, q[1:]):
            for i in range(4):
                u, w = math.radians(45 + 90 * i), math.radians(135 + 90 * i)
                p0, p1, r1 = (top(a) * math.cos(u), top(a) * math.sin(u), a), (top(b) * math.cos(u), top(b) * math.sin(u), b), (top(b) * math.cos(w), top(b) * math.sin(w), b)
                m.beam("iron", p0, p1, 0.3), m.beam("iron", p1, r1, 0.14), m.beam("iron", p0, r1, 0.14, ends=False)
        m.lathe("iron", 0, 0, [(1.9, deck + 18), (3.0, deck + 19), (3.0, deck + 20), (1.9, deck + 20.2)], 16)
    else:
        m.lathe("iron", 0, 0, [(4.0, deck + 4.5), (4.0, deck + 8.0), (4.6, deck + 8.3), (4.6, deck + 8.7), (0.3, deck + 10.0)], 20)
        m.beam("iron", (0, 0, deck + 9.5), (0, 0, H), 0.25)
