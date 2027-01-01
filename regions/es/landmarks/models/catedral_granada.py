"""Catedral de Granada (1523 to 1704): five naves, the round chancel under its high dome, Alonso Cano's front of three deep arches."""
from fetch_core.build.modelkit import *


def make(m):
    plan = m.plan("catedral_granada")
    m.material("wall", "stone", colour=(207, 184, 146), contrast=0.9)
    m.material("trim", "white_stone", colour=(219, 204, 174))
    m.material("tiles", "tile", colour=(172, 118, 84))
    turn = -47.0   # the front looks south-west
    round_w = Window(2.4, 5.4, "round", depth=0.7, bars=(3, 4), reveal="trim", trim=(0.4, 0.18))
    small = Window(1.5, 3.0, "round", depth=0.5, bars=(2, 3), reveal="trim", trim=(0.3, 0.12))
    eye = Window(2.6, 2.6, "circle", depth=0.6, bars=(2, 2), reveal="trim", trim=(0.4, 0.15))

    def body(p, lo, hi, rows, pitch=20, rail=False, least=4, rise=1e9):
        m.fronts("wall", p, lo, hi, rows, least=least)
        r = np.array(p.exterior.coords)[:-1]
        m.sweep("trim", r, [(0, hi - 1.1), (0.25, hi - 0.9), (0.7, hi - 0.3), (0.7, hi), (0, hi + 0.15)])
        if rail:
            m.balustrade("trim", r, hi, 1.2, every=4.0, urn="ball")
        if pitch:
            m.pitched("tiles", p, hi, pitch, rise=rise, eaves=-0.5 if rail else 0.3, flat="tiles" if rise < 99 else None)
        else:
            m.cap("tiles", p, hi)
    # aisles, chapels and the tall nave with its cross
    for k in ("w1525113057", "w1525113058", "w1525113055", "w1525113056", "w1525113060", "w1525113061", "w1525113059"):
        body(plan[k], 0, 26.5, [(7.0, round_w, 8.0, 2), (18.5, eye, 8.0, 2)], 16)
    for k in ("w1525113054", "w1525113062"):
        body(plan[k], 0, 16.5, [(8.0, round_w, 8.0, 2)], 16)
    nave = plan["w438126632"]
    body(nave, 20, 34.5, [(27.6, round_w, 8.0, 2)], 20, rail=True, least=6)
    # the chancel: ring of chapels, ring of the ambulatory, the drum with two rows of windows, the dome
    body(polygon(plan["w1524283507"].exterior.coords), 0, 16.5, [(7.5, small, 7.0, 1.5)], 12, least=3, rise=2.5)
    body(plan["w598422622"], 0, 26.5, [(19.5, small, 5.0, 1.0)], 14, rail=True, least=3, rise=2.5)
    c = np.array(plan["w1525113069"].centroid.coords[0])
    drum = np.array(circle(*c, 11.0, 20).exterior.coords)[:-1]
    m.fronts("wall", drum, 24, 43, [(28.5, small, 1), (34.5, round_w, 1)], least=2)
    for x, y in drum:
        v = (np.array((x, y)) - c) / 11.0
        a = math.degrees(math.atan2(v[1], v[0]))
        m.box("trim", *(c + v * 11.2), 26.5, 0.9, 0.9, 15.5, a)
        m.pinnacle("trim", *(c + v * 11.3), 43.0, 3.2, 0.8, a)
    for i in range(10):
        a = math.radians(i * 36 + 9)
        v = np.array((math.cos(a), math.sin(a)))
        m.beam("wall", (*(c + v * 18.0), 27.6), (*(c + v * 11.2), 33.5), 1.0, 1.4)
        m.pinnacle("trim", *(c + v * 18.4), 26.5, 5.0, 1.3, math.degrees(a))
    m.sweep("trim", drum, [(0, 41.9), (0.3, 42.1), (0.8, 42.7), (0.8, 43.0), (0, 43.2)])
    m.dome("tiles", *c, 43.0, 10.4, 4.6, 40, ribs=10, rib="trim", top=1.9)
    m.lathe("trim", *c, [(2.0, 46.8), (1.9, 47.0), (1.9, 49.0), (2.3, 49.3), (2.2, 49.5)], 12)
    m.lathe("tiles", *c, [(2.2, 49.5), (1.2, 50.8), (0.1, 51.6)], 12)
    m.cross("dark_metal", *c, 51.5, 2.4, turn)
    p = plan["w1525113071"]  # the stair tower beside the chancel
    body(p, 20, 46.0, [(40.5, small, 1)], 30, least=3)
    # the front: three arches as deep as rooms
    door = Window(3.6, 7.4, "flat", depth=0.8, fill="wood", bars=None, reveal="trim", trim=(0.6, 0.3), sill=False, hood="pediment")
    with m.at(-45.6, -39.2, 0, turn):
        def bay(x, w, h, top):
            m.porch("wall", x, 0.6, 0, w, 7.6, top, [(0, 0.1, Window(w - 4.4, h, "round", depth=4.6, fill="wall", bars=None, reveal="trim", trim=(0.7, 0.35), sill=False))])
            m.box("trim", x, -3.3, top - 1.5, w + 0.6, 1.0, 1.5)
        bay(0, 17.5, 29.0, 36.0)
        for s in (-1, 1):
            bay(s * 16.9, 15.5, 23.5, 30.0)
        for x, hi in ((-24.6, 30.0), (-9.0, 36.0), (9.0, 36.0), (24.6, 30.0)):  # the four piers
            m.box("trim", x, -3.5, 0, 3.0, 1.6, hi - 1.5, bottom=False)
            m.box("trim", x, -4.0, 17.5, 3.8, 1.6, 1.3)
            m.box("trim", x, -3.9, 0, 3.6, 1.4, 1.8, bottom=False)
            m.statue("trim", x, -4.1, 18.8, 3.0)
            m.pinnacle("trim", x, -2.6, hi, 6.5, 1.8)
        for x, s in ((0, 1.25), (-16.9, 1.0), (16.9, 1.0)):  # inside each arch: door, relief, round window
            y = 0.6 - 3.8 + 4.6
            m.put(door, x, y - 0.8 * s - 0.1, 0.1, scale=s)
            m.box("trim", x, y - 0.1, 11.4, 9.5 * s, 0.5, 0.9)
            m.put(Window(2.8, 2.8, "circle", depth=0.05, fill="trim", bars=None, reveal="trim", trim=(0.5, 0.25)), x, y - 0.06, 13.0, scale=s)
            m.put(Window(3.0, 3.0, "circle", depth=0.05, bars=(4, 4), reveal="trim", trim=(0.6, 0.25)), x, y - 0.06, 17.6, scale=s)
    # the tower of San Miguel, never finished
    t = rectangle(-63.5, -8.5, 13.0, 13.0, turn)
    bell = Window(2.6, 7.0, "round", depth=0.9, fill="shadow", bars=None, reveal="trim", trim=(0.5, 0.25), sill=False)
    niche = Window(2.0, 4.6, "round", depth=0.4, fill="trim", bars=None, reveal="trim", trim=(0.4, 0.25), hood="pediment")
    m.fronts("wall", t, 0, 55, [(4.5, niche, 2), (19.5, niche, 2), (32.0, niche, 2), (43.5, bell, 2)], least=3)
    r = ccw(np.array(t.exterior.coords))
    for z in (15.0, 28.5, 40.5, 54.0):
        m.sweep("trim", r, [(0, z - 0.5), (0.3, z - 0.2), (0.8, z + 0.5), (0.8, z + 0.9), (0, z + 1.1)])
    for a, b in zip(r, np.roll(r, -1, axis=0)):
        for lo, hi in ((0, 14.5), (16.1, 28.0), (29.6, 40.0), (41.6, 53.5)):
            m.pilasters("trim", a, b, lo, hi, 5.6, 1.2, 0.4)
    m.cap("tiles", t, 55)
    m.balustrade("trim", r, 55.0, 1.3, every=3.0, urn="ball")
    # the Sagrario, a church of its own with a dome
    sag = plan["r20774140"]
    body(sag, 0, 22.0, [(5.0, small, 9.0, 3), (14.0, small, 9.0, 3)], 15, rail=True, least=6, rise=3.0)
    q = plan["w1524283509"]
    c = np.array(q.centroid.coords[0])
    o = np.array(circle(*c, 6.5, 8, 22.5).exterior.coords)[:-1]
    m.fronts("wall", o, 22, 30, [(24.6, small, 1)], least=2)
    m.sweep("trim", o, [(0, 29.2), (0.6, 29.7), (0.6, 30.0), (0, 30.2)])
    m.dome("tiles", *c, 30.0, 6.1, 5.4, 32, ribs=8, rib="trim", top=1.0)
    m.lathe("trim", *c, [(1.1, 35.0), (1.0, 37.2), (1.3, 37.4), (0.1, 38.8)], 10)
    # the Capilla Real: late Gothic, pinnacles and a pierced rail
    cap = plan["w1527514439"]
    goth = Window(1.8, 4.6, "pointed", depth=0.6, bars=(2, 4), reveal="trim", trim=(0.3, 0.14))
    body(cap, 0, 21.0, [(12.0, goth, 7.0, 2)], 22, rail=True, least=5)
    for x, y in even(np.array(cap.exterior.coords)[:-1], 20):
        m.pinnacle("trim", x, y, 18.0, 7.0, 1.0, 43)
    for k, h, pt in (("w1527514438", 11, 0), ("w1527514435", 13, 18), ("w1527514437", 14, 18), ("w1527514440", 11, 0), ("w1524283510", 15, 0), ("w1524283517", 10, 0), ("w1524283515", 10, 0)):
        body(plan[k], 0, h, [(h - 5.5, small, 6.0, 1.5)], pt, rail=not pt and h == 11, least=5)
