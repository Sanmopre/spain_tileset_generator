"""Puerta de Alcalá, Madrid (Francesco Sabatini, 1778): five openings in granite with Colmenar limestone columns."""
from fetch_core.build.modelkit import *


def make(m):
    m.material("body", "granite", colour=(188, 178, 160), contrast=0.7)
    m.material("lime", "carved", colour=(222, 214, 198))
    L, D = 44.0, 9.4
    arch = Window(5.3, 10.6, "round", depth=0.02, fill=None, bars=None, reveal="lime", trim=(0.7, 0.18), trim_mat="lime", sill=False)
    door = Window(3.3, 6.2, "flat", depth=0.02, fill=None, bars=None, reveal="lime", trim=(0.5, 0.15), trim_mat="lime", hood="cornice", sill=False)
    niche = Window(2.4, 2.4, "flat", depth=0.35, fill="lime", bars=None, reveal="lime", trim=(0.25, 0.1), trim_mat="lime")
    xs = [(-17.6, door), (-9.0, arch), (0.0, arch), (9.0, arch), (17.6, door)]
    with m.at(-3.7, 0.55, 0, 100.0):  # its fronts look east and west
        for turn in (0, 180):
            with m.at(turn=turn):
                m.wall("body", (-L / 2, -D / 2), (L / 2, -D / 2), 0, 14.6, [(L / 2 + x, 0.0, w) for x, w in xs] + [(L / 2 + x, 9.2, niche) for x in (-17.6, 17.6)])
                m.wall("body", (L / 2, -D / 2), (L / 2, D / 2), 0, 14.6)
                # columns in front of the piers: pairs beside the middle arch
                for x in (-21.0, -14.2, -13.0 + 0.2, -5.2, -3.7, 3.7, 5.2, 12.8, 14.2, 21.0):
                    if turn == 0 or abs(x) < 6:
                        m.box("lime", x, -D / 2 - 0.75, 0, 1.6, 1.7, 1.7)
                        m.column("lime", x, -D / 2 - 0.8, 1.7, 10.9, 0.56, 16)
                    else:
                        m.box("lime", x, -D / 2 - 0.12, 0, 1.2, 0.35, 12.6)
                        m.box("lime", x, -D / 2 - 0.2, 11.7, 1.6, 0.5, 0.9)
        # the vaults of the passages
        for x, w in xs:
            r = np.array(w.hole) + (x, 0)
            r = np.vstack([r[1:], r[:1]])
            m.grid("body", np.stack([np.column_stack([r[:, 0], np.full(len(r), y), r[:, 1]]) for y in (-D / 2, D / 2)])[::-1], smooth=False)
        body = np.array([(-L / 2, -D / 2), (L / 2, -D / 2), (L / 2, D / 2), (-L / 2, D / 2)])
        for x0, x1, out in ((-L / 2, L / 2, 0.0), (-6.4, 6.4, 1.5), (-22, -20, 1.5), (20, 22, 1.5)):
            ring = [(x0, -D / 2 - out), (x1, -D / 2 - out), (x1, D / 2 + out), (x0, D / 2 + out)]
            m.walls("lime", ring, 12.6, 14.6)
            m.cap("lime", ring, 12.6, up=False)
            m.sweep("lime", ring, [(0, 12.6), (0.12, 12.65), (0.12, 13.2), (0.3, 13.3), (0.3, 13.6), (0.9, 14.2), (1.0, 14.6), (0, 14.75)])
            m.cap("lime", ring, 14.74)
        m.cap("lime", body, 14.75)
        # the attic with its inscription, a curved pediment and the coat of arms
        attic = [(-7.4, -4.4), (7.4, -4.4), (7.4, 4.4), (-7.4, 4.4)]
        tablet = Window(8.4, 2.9, "flat", depth=0.22, fill="lime", bars=None, reveal="lime", trim=(0.35, 0.15), trim_mat="lime", sill=False)
        m.fronts("body", attic, 14.6, 20.0, [(15.9, tablet, 1)], least=10)
        for s in (-1, 1):
            m.box("lime", s * 6.6, 0, 14.6, 1.5, 9.4, 5.4)
        m.sweep("lime", attic, [(0, 19.6), (0.5, 20.0), (0.5, 20.4), (0, 20.5)])
        t = np.linspace(0, np.pi, 17)
        arc = np.column_stack([7.6 * np.cos(t), 20.4 + 2.5 * np.sin(t)])
        m.grid("lime", np.stack([np.column_stack([arc[:, 0], np.full(17, y), arc[:, 1]]) for y in (-4.9, 4.9)])[::-1])
        for s in (-1, 1):
            f = [(0, i, i + 1) for i in range(1, 16)]
            m.faces("lime", np.column_stack([arc[:, 0], np.full(17, s * 4.4), arc[:, 1]]), f if s < 0 else [(a, c, b) for a, b, c in f])
        m.lathe("lime", 0, 0, [(1.7, 22.7), (1.9, 23.4), (1.6, 24.8), (0.9, 25.6), (1.1, 26.0), (0.7, 26.8), (0, 27.2)], 14)
        for s in (-1, 1):
            m.statue("lime", s * 2.4, -0.4, 22.5, 3.2)
            m.statue("lime", s * 2.9, 0.8, 22.0, 2.8, 180)
            for x in (9.5, 14.0, 21.0):  # trophies of arms over the side openings
                m.lathe("lime", s * x, 0, [(0.9, 14.7), (0.9, 15.6), (0.35, 15.8), (0.8, 16.6), (0.9, 17.5), (0.4, 18.2), (0.5, 18.6), (0, 19.2)], 10)
        for x in range(-21, 22, 6):
            for y in (-1, 1):
                if abs(x) > 8:
                    m.statue("lime", x, y * 4.2, 14.7, 1.9, 0 if y < 0 else 180)
        m.prism("body", rectangle(0, 0, L + 3, D + 5), -0.3, 0.12, top="paving")
