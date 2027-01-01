"""Hotel Arts, Barcelona (SOM, Bruce Graham, 1992): 154 m of glass inside a white steel frame that stands clear of it."""
from fetch_core.build.modelkit import *


def make(m):
    m.plan("hotel_arts")
    glass = m.curtain("glass_wall", "office_glass", (64, 86, 92), 0.5)
    m.material("white", "white_metal", colour=(226, 228, 228))
    with m.at(0.1, 0.1, 0, 45):
        S, H = 17.6, 154.0
        k = rectangle(0, 0, 30.4, 30.4)
        m.walls(glass, k, 0, 142)
        m.cap("concrete", k, 142)
        m.box("concrete", 0, 0, 142, 18, 18, 7)
        step = H / 11
        xs = np.linspace(-S, S, 5)
        for t in (0, 90, 180, 270):
            with m.at(turn=t):
                for x in xs[:-1]:
                    m.beam("white", (x, -S, 0), (x, -S, H), 0.75, 0.75)
                for i in range(1, 12):
                    m.beam("white", (-S, -S, i * step), (S, -S, i * step), 0.6, 0.8)
                for i in range(44):
                    m.beam("white", (-15.3, -15.4, 3.4 * i + 3.0), (15.3, -15.4, 3.4 * i + 3.0), 0.35, 0.5) if 3.4 * i < 138 else None
                for i in range(11):   # one cross for each four storeys, in the middle bays
                    a, b = i * step, (i + 1) * step
                    for p, q in ((xs[1], xs[3]), (xs[3], xs[1])):
                        m.beam("white", (p, -S, a), (q, -S, b), 0.42)
                    for x in xs[1:4]:
                        m.beam("white", (x, -S, b), (x * 0.86, -15.2, b), 0.3)
