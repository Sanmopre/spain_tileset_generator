"""Puerta de Toledo, Madrid (Antonio López Aguado, 1827): a round arch between two straight passages, in granite, with Ionic
columns of Colmenar limestone and a group of statues on its attic. Measures from its parts in OpenStreetMap."""
from fetch_core.build.modelkit import *


def ring_of(x, w, d):
    return [(x - w / 2, -d / 2), (x + w / 2, -d / 2), (x + w / 2, d / 2), (x - w / 2, d / 2)]


def make(m):
    m.material("body", "granite", colour=(176, 168, 152), contrast=0.7)
    m.material("lime", "carved", colour=(216, 208, 190))
    L, D, H = 26.0, 6.4, 13.0
    arch = Window(5.0, 10.6, "round", depth=0.02, fill=None, bars=None, reveal="lime", trim=(0.6, 0.18), trim_mat="lime", sill=False)
    door = Window(4.7, 6.5, "flat", depth=0.02, fill=None, bars=None, reveal="lime", trim=(0.45, 0.14), trim_mat="lime", hood="cornice", sill=False)
    relief = Window(3.6, 1.7, "flat", depth=0.2, fill="lime", bars=None, reveal="lime", trim=(0.22, 0.1), trim_mat="lime", sill=False)
    xs = [(-9.0, door), (0.0, arch), (9.0, door)]
    with m.at(-0.14, -0.17, 0, -19.09):
        for turn in (0, 180):
            with m.at(turn=turn):
                m.wall("body", (-L / 2, -D / 2), (L / 2, -D / 2), 0, H, [(L / 2 + x, 0.0, w) for x, w in xs] + [(L / 2 + x, 8.6, relief) for x in (-9.0, 9.0)])
                m.wall("body", (L / 2, -D / 2), (L / 2, D / 2), 0, H)
                for x in (-4.6, -3.35, 3.35, 4.6):      # the columns beside the arch
                    m.box("lime", x, -D / 2 - 0.45, 0, 1.15, 1.1, 1.3)
                    m.column("lime", x, -D / 2 - 0.45, 1.3, 9.9, 0.46, 18)
                for x in (-12.5, -6.1, 6.1, 12.5):      # the pilasters of the sides
                    m.box("lime", x, -D / 2 - 0.1, 0, 0.95, 0.3, 11.1)
                    m.box("lime", x, -D / 2 - 0.16, 11.1, 1.15, 0.42, 0.5)
        for x, w in xs:                                 # the vaults of the passages
            r = np.array(w.hole) + (x, 0)
            r = np.vstack([r[1:], r[:1]])
            m.grid("body", np.stack([np.column_stack([r[:, 0], np.full(len(r), y), r[:, 1]]) for y in (-D / 2, D / 2)])[::-1], smooth=False)
        for x0, x1, out in ((-L / 2, L / 2, 0.0), (-5.3, 5.3, 1.0)):    # the entablature, which comes forward over the columns
            ring = ring_of((x0 + x1) / 2, x1 - x0, D + 2 * out)
            m.walls("lime", ring, 11.2, 13.0)
            m.cap("lime", ring, 11.2, up=False)
            m.sweep("lime", ring, [(0, 11.2), (0.08, 11.25), (0.08, 11.85), (0.16, 11.9), (0.16, 12.45), (0.65, 12.8), (0.75, 13.0), (0, 13.15)])
            m.cap("lime", ring, 13.14)
        for s in (-1, 1):                               # low attics over the passages, with trophies of arms
            ring = ring_of(s * 9.2, 7.6, 5.0)
            m.walls("body", ring, 13.1, 14.5)
            m.sweep("lime", ring, [(0, 14.4), (0.22, 14.6), (0.22, 14.8), (0, 14.85)])
            m.cap("lime", ring, 14.84)
            m.lathe("lime", s * 9.2, 0, [(0.9, 14.8), (0.95, 15.4), (0.4, 15.6), (0.75, 16.1), (0.7, 16.8), (0.3, 17.2), (0.42, 17.5), (0, 17.9)], 12)
            for k in (-1, 1):
                m.lathe("lime", s * 9.2 + k * 1.5, 0, [(0.55, 14.8), (0.62, 15.3), (0.25, 15.5), (0.45, 15.9), (0, 16.3)], 10)
        attic = ring_of(0, 10.2, 5.6)              # the attic of the middle with its inscription
        tablet = Window(7.0, 1.7, "flat", depth=0.16, fill="lime", bars=None, reveal="lime", trim=(0.25, 0.1), trim_mat="lime", sill=False)
        m.fronts("body", attic, 13.1, 16.0, [(13.6, tablet, 1)], least=9)
        m.sweep("lime", attic, [(0, 15.8), (0.35, 16.1), (0.35, 16.35), (0, 16.4)])
        m.cap("lime", attic, 16.39)
        m.box("lime", 0, 0, 16.3, 3.0, 2.6, 0.5)        # Spain between the Genius of Madrid and the Provinces
        m.statue("lime", 0, -0.2, 16.8, 3.0)
        for s in (-1, 1):
            m.statue("lime", s * 1.5, 0.1, 16.4, 2.3, s * 25)
            m.statue("lime", s * 3.2, 0.0, 16.4, 1.9, s * 40)
        m.prism("body", rectangle(0, 0, L + 2.2, D + 3.4), -0.4, 0.1, top="paving")
