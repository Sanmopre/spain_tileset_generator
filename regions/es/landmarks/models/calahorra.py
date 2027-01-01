"""Torre de la Calahorra, Córdoba (12th century, enlarged 1369): the keep at the far end of the Roman bridge."""
from fetch_core.build.modelkit import *


def make(m):
    p = next(iter(m.plan("calahorra").values()))
    m.material("wall", "stone", colour=(196, 167, 122), contrast=1.2)
    m.material("trim", "white_stone", colour=(206, 182, 142))
    slit = Window(0.5, 1.9, "flat", depth=0.6, fill="shadow", bars=None, reveal="trim", trim=(0.12, 0.05), sill=False)
    low = polygon(p)
    r = np.array(low.exterior.coords)[:-1]
    m.fronts("wall", low, 0, 14.5, [(4.5, slit, 9.0, 3), (10.0, slit, 9.0, 3)], least=8)
    m.sweep("trim", r, [(0, 13.5), (0.35, 13.9), (0.35, 14.4), (0, 14.5)])
    m.sweep("trim", r, [(0.5, 0.0), (0.5, 1.0), (0, 1.5)])
    m.cap("paving", low, 14.5)
    m.merlons("wall", polygon(low.buffer(-0.3, join_style="mitre")).exterior.coords[:-1], 14.5, 1.2, 0.9, 1.4, 0.6, 0.5)
    # the old towers stand a storey higher in the middle
    top = max(shapely.get_parts(low.buffer(-5.5, join_style="mitre")), key=lambda q: q.area)
    top = polygon(shapely.minimum_rotated_rectangle(top))
    top = polygon(shapely.affinity.scale(top, 0.72, 0.72))
    m.fronts("wall", top, 14.5, 20.5, [(16.0, slit, 5.0, 2)], least=5)
    t = ccw(np.array(top.exterior.coords))
    m.sweep("trim", t, [(0, 19.6), (0.3, 20.0), (0.3, 20.4), (0, 20.5)])
    m.cap("paving", top, 20.5)
    m.merlons("wall", polygon(top.buffer(-0.3, join_style="mitre")).exterior.coords[:-1], 20.5, 1.1, 0.9, 1.3, 0.55, 0.5)
    # the gate looks along the bridge, to the north-west
    with m.at(-9.5, 6.3, 0, 233):
        m.porch("trim", 0, 0, 0, 7.0, 1.2, 9.0, [(0, 0.1, Window(3.2, 5.4, "horseshoe", depth=0.8, fill="wood", bars=None, reveal="trim", trim=(0.5, 0.2), sill=False))])
        m.box("trim", 0, -0.6, 7.2, 2.2, 0.4, 1.5)
