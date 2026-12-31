"""Edificio Metrópolis, Madrid (Jules and Raymond Février, 1911): a round corner with columns, a slate dome and gilding."""
from fetch_core.build.modelkit import *


def make(m):
    parts = m.outline("metropolis")["parts"]
    block = next(p for p in parts if p["height"] == 28.0)
    body = polygon(block["rings"])
    c = np.array((-8.05, -3.35))
    m.material("lime", "carved", colour=(226, 219, 205))
    m.material("slates", "slate", colour=(98, 101, 107))
    shop = Window(3.0, 4.4, "round", depth=0.5, bars=(3, 3), bar="dark_metal", reveal="lime", trim=(0.3, 0.12), sill=False)
    tall = Window(1.5, 3.1, "flat", depth=0.45, reveal="lime", trim=(0.25, 0.1), hood="pediment", balcony=0.8)
    plain = Window(1.4, 2.7, "flat", depth=0.45, reveal="lime", trim=(0.22, 0.08), hood="cornice", balcony=0.6)
    top = Window(1.3, 2.2, "round", depth=0.4, reveal="lime", trim=(0.2, 0.08))
    H = 27.0
    rows = [(0.6, shop, 4.4), (6.9, tall, 3.3), (11.6, plain, 3.3), (15.9, plain, 3.3), (20.1, plain, 3.3), (24.0, top, 3.3)]
    m.fronts("lime", body, 0, H, rows, least=3.0)
    ring = np.array(body.exterior.coords)[:-1]
    for z, o in ((5.8, 0.5), (10.9, 0.25), (23.2, 0.45), (H - 0.7, 0.9)):
        m.sweep("lime", ring, [(0, z), (o * 0.6, z + 0.15), (o, z + 0.5), (o, z + 0.65), (0, z + 0.75)])
    m.balustrade("lime", polygon(body.exterior.coords).buffer(-0.3, join_style="mitre").exterior.coords[:-1], H, 1.1, urn="vase", every=6.6)
    roof = body.buffer(-2.2, join_style="mitre")
    for p in shapely.get_parts(roof):
        if p.area > 20:
            m.pitched("slates", p, H, 62, rise=3.6, flat="lead")
    m.cap("lead", body, H + 0.02)
    # the rotunda at the corner of Alcalá and Gran Vía
    R = 6.9
    n = 24
    round_ring = np.array(circle(*c, R, n).exterior.coords)[:-1]
    m.fronts("lime", round_ring, 0, H + 6.2, [(0.6, Window(1.35, 4.2, "round", depth=0.4, bars=(2, 4), reveal="lime", trim=(0.16, 0.08), sill=False), 1),
                                              (7.0, Window(1.1, 3.0, "flat", depth=0.4, reveal="lime", trim=(0.15, 0.08)), 1),
                                              (12.0, Window(1.1, 2.6, "flat", depth=0.4, reveal="lime", trim=(0.15, 0.08)), 1),
                                              (16.6, Window(1.1, 2.4, "flat", depth=0.4, reveal="lime", trim=(0.15, 0.08)), 1),
                                              (H + 1.6, Window(1.1, 3.0, "round", depth=0.4, reveal="lime", trim=(0.15, 0.08)), 1)], least=1)
    for k in range(12):
        a = 2 * math.pi * (k + 0.0) / 12
        x, y = c + (R + 1.0) * np.array([math.cos(a), math.sin(a)])
        m.box("lime", x, y, 5.6, 1.5, 1.5, 1.4, math.degrees(a))
        m.column("lime", x, y, 7.0, 15.4, 0.5, 14)
        if k % 2 == 0:
            m.statue("lime", c[0] + (R + 1.2) * math.cos(a), c[1] + (R + 1.2) * math.sin(a), 24.0, 3.4, math.degrees(a) + 90)
        m.column("lime", c[0] + (R + 0.3) * math.cos(a), c[1] + (R + 0.3) * math.sin(a), H + 0.6, 5.0, 0.3, 10)
    for z, o in ((5.0, 1.9), (22.4, 2.2), (H + 5.6, 1.2)):
        m.lathe("lime", *c, [(R, z), (R + o * 0.7, z + 0.2), (R + o, z + 0.8), (R + o, z + 1.2), (R, z + 1.5)], 48)
    z = H + 7.0
    m.dome("slates", *c, z, 6.6, 7.6, 48, ribs=12, rib="gold", top=1.6)
    m.lathe("gold", *c, [(6.75, z - 0.1), (6.9, z + 0.3), (6.6, z + 0.5)], 48)
    for k in range(12):  # gilded wreaths between the ribs
        a = 2 * math.pi * (k + 0.5) / 12
        t = math.radians(24)
        x, y = c + 6.7 * math.cos(t) * np.array([math.cos(a), math.sin(a)])
        m.lathe("gold", x, y, [(0.0, z + 2.5), (0.42, z + 2.8), (0.5, z + 3.2), (0.42, z + 3.6), (0, z + 3.9)], 8)
    m.lathe("lime", *c, [(1.9, z + 7.2), (1.9, z + 7.7), (1.3, z + 7.9), (1.3, z + 10.0), (1.7, z + 10.2), (1.7, z + 10.5), (0.9, z + 11.2)], 16)
    # the winged Victory
    v = z + 11.2
    m.statue("bronze", *c, v, 4.6, 40)
    with m.at(*c, v, 40):
        for s in (-1, 1):
            m.faces("bronze", [(0.3 * s, 0.4, 3.2), (3.0 * s, 0.9, 5.2), (2.4 * s, 0.8, 3.4), (0.3 * s, 0.4, 2.0)], [(0, 1, 2), (0, 2, 3), (2, 1, 0), (3, 2, 0)])
