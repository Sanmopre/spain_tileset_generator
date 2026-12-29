"""The curated road network (roads/, build/roadnet.py) on small invented streets."""
import json
import subprocess
from pathlib import Path

import numpy as np
import pytest
import shapely

from fetch_core.build import roadnet
from fetch_core.roads import export, graph

XSD = Path(__file__).parents[2] / "contract" / "roads.xsd"
ABOUT = {"name": "test", "crs": "EPSG:25830", "created": "2026-01-01T00:00:00+00:00", "source": "invented", "license": "none", "bounds": (-3.7, 40.4, -3.69, 40.41)}
HOME = np.array([440000.0, 4474000.0])


def way(i, points, **tags):
    return f"w{i}", {"highway": "residential", **{k.replace("_", ":"): v for k, v in tags.items()}}, np.array(points, float) + HOME


def curate(ways, buildings=(), points=(), crossings=(), bans=()):
    return roadnet.curate(ways, [shapely.affinity.translate(b, *HOME) for b in buildings], [(k, x + HOME[0], y + HOME[1], {}) for k, x, y in points],
                          [(x + HOME[0], y + HOME[1], lit) for x, y, lit in crossings], [(*(tuple(np.array(p) + HOME) for p in b[:3]), b[3]) for b in bans])


def cross(**tags):
    """two streets that cross at 0, 0"""
    return [way(1, [(-80, 0), (0, 0)], name="A", **tags), way(2, [(0, 0), (80, 0)], name="A", **tags), way(3, [(0, -80), (0, 0)], name="B"), way(4, [(0, 0), (0, 80)], name="B")]


def ring(r=20.0, n=16, **tags):
    """a roundabout with four streets; the circle is drawn against the clock"""
    a = np.linspace(0, 2 * np.pi, n + 1)
    c = np.c_[np.cos(a), np.sin(a)] * r
    return [way(10, c, **tags)] + [way(11 + k, [c[k * n // 4], c[k * n // 4] * 5]) for k in range(4)]


def middle(net):
    return max(net.junctions.values(), key=lambda j: len(j.arms))


def test_crossing():
    net = curate(cross())
    j = middle(net)
    assert len(j.arms) == 4 and len(net.line) == 4
    assert {t.turn for t in j.turns} >= {"left", "right", "through"}
    assert len([t for t in j.turns if t.turn != "uturn"]) == 12              # three ways out for each of the four streets
    corner = shapely.Point(*(HOME + 60))
    assert j.outline.is_valid and not j.outline.contains(corner)


def test_turns_go_from_lane_to_lane():
    net = curate(cross(lanes="4", highway="primary"))
    for j in net.junctions.values():
        for t in j.turns:
            for end, lane in ((t.line[0], net.lane(*t.src)[-1]), (t.line[-1], net.lane(*t.dst)[0])):
                assert np.hypot(*(end - lane)) < 0.05


def test_right_hand_traffic():
    net = curate([way(1, [(0, 0), (100, 0)])])
    i = next(iter(net.line))
    assert net.lane(i, "f", 0)[0][1] < HOME[1] < net.lane(i, "b", 0)[0][1]
    assert net.lane(i, "b", 0)[0][0] > net.lane(i, "b", 0)[-1][0]            # points in driving direction


def test_turn_ban():
    j = middle(curate(cross(), bans=[((-80, 0), (0, 0), (0, 80), "no")]))
    left = [t for t in j.turns if t.line[0][0] < HOME[0] - 2 and t.line[-1][1] > HOME[1] + 2 and abs(t.line[0][1] - HOME[1]) < 4]
    assert left == []


@pytest.mark.parametrize("tags", [{"junction": "roundabout"}, {}], ids=["tagged", "by its shape, mapped as two-way"])
def test_roundabout(tags):
    net = curate(ring(**tags))
    assert len(net.rings) == 1
    q = net.rings[0]
    assert abs(q.radius - 20) < 1.5 and np.hypot(*(q.centre - HOME)) < 0.5 and q.circle
    parts = [i for i in net.line if net.graph.roads[i].ring]
    assert len(parts) == 4 and all(net.graph.roads[i].oneway for i in parts)
    for i in parts:
        p = net.lane(i, "f", 0) - q.centre
        assert np.cross(np.c_[p[:-1], np.zeros(len(p) - 1)], np.c_[p[1:], np.zeros(len(p) - 1)])[:, 2].min() > 0   # against the clock
    for j in net.junctions.values():                                        # who comes in gives way, who goes round does not
        for (i, d), s in j.signs.items():
            if j.ring:
                assert s == ("priority" if net.graph.roads[i].ring else "yield")


def test_square_block_is_no_roundabout():
    house = shapely.box(-30, -30, 30, 30)
    c = [(-40, -40), (40, -40), (40, 40), (-40, 40)]
    net = curate([way(k + 1, [c[k], c[(k + 1) % 4]]) for k in range(4)] + [way(k + 5, [c[k], (c[k][0] * 3, c[k][1] * 3)]) for k in range(4)], [house])
    assert net.rings == []


def test_street_next_to_houses_gets_narrower():
    net = curate([way(1, [(0, 0), (100, 0)])], [shapely.box(0, 2.6, 100, 12), shapely.box(0, -12, 100, -2.6)])
    i = next(iter(net.line))
    assert net.graph.roads[i].width <= 5.2


def test_copies_and_gaps():
    net = curate([way(1, [(0, 0), (100, 0)]), way(2, [(0, 0), (100, 0)]), way(3, [(50, 60), (50, 2)])])
    assert net.graph.fixes["street drawn twice"] == 1
    assert len(middle(net).arms) == 3                                       # the open end reaches the street now


def test_signals():
    j = middle(curate(cross(highway="secondary"), points=[("traffic_signals", 0, 0)], crossings=[(20, 0, True)]))
    assert j.kind == "traffic_light" and set(j.signs.values()) == {"signal"}


def test_bridge_is_above_the_street_below():
    net = curate([way(1, [(-100, 0), (-40, 0)]), way(2, [(-40, 0), (40, 0)], bridge="yes", layer="1"), way(3, [(40, 0), (100, 0)]), way(4, [(0, -80), (0, 80)])])
    assert all(len(j.arms) < 4 for j in net.junctions.values())
    valley = lambda p: 100 - 8 * np.exp(-((np.asarray(p, float).reshape(-1, 2)[:, 0] - HOME[0]) / 15) ** 2)
    z = export.Heights(net, valley)
    i = next(i for i in net.line if net.graph.roads[i].bridge)
    assert z.road(i, net.line[i]).min() > 99
    assert valley(HOME)[0] < 93


def test_tags():
    r = graph.road_of("w1", {"highway": "primary", "lanes": "3", "oneway": "yes", "maxspeed": "30 mph", "turn:lanes": "left|through|through;right"}, np.array([(0, 0), (10, 0)], float))
    assert (r.nf, r.nb) == (3, 0) and r.counted and round(r.speed) == 48
    r = graph.road_of("w1", {"highway": "residential", "oneway": "-1"}, np.array([(0, 0), (10, 0)], float))
    assert r.oneway and tuple(r.pts[0]) == (10, 0)
    assert graph.road_of("w1", {"highway": "footway"}, np.array([(0, 0), (10, 0)], float)) is None


@pytest.fixture
def written(tmp_path):
    net = curate(ring(junction="roundabout", name="Glorieta & \"co\"") + [way(20, [(100, 0), (180, 0)], lanes="2"), way(21, [(180, -60), (180, 0)]), way(22, [(180, 0), (180, 60)])],
                 crossings=[(60, 0, False)])
    z = export.Heights(net, lambda p: np.full(len(np.asarray(p).reshape(-1, 2)), 600.0))
    report = export.write_xml(net, z, tmp_path / "roads.xml", ABOUT)
    export.write_sumo(net, z, tmp_path / "sumo", ABOUT)
    return net, z, tmp_path, report


def test_xml(written):
    etree = pytest.importorskip("lxml.etree")
    net, _, folder, report = written
    doc = etree.parse(folder / "roads.xml")
    schema = etree.XMLSchema(etree.parse(XSD))
    assert schema.validate(doc), schema.error_log
    assert report["roundabouts"] == len(doc.findall(".//roundabout")) == 1
    lanes, joints = {x.get("id") for x in doc.iter("lane")}, {x.get("id") for x in doc.iter("junction")}
    assert len(lanes) == report["lanes"]
    assert all({c.get("from"), c.get("to")} <= lanes for c in doc.iter("connection"))
    assert all({r.get("from"), r.get("to")} <= joints for r in doc.iter("road"))
    assert len(doc.findall(".//crossing")) == 1


def test_sumo(written):
    if not export.tool("netconvert"):
        pytest.skip("SUMO is not installed")
    net, _, folder, report = written
    assert export.make_net(folder / "sumo") == ""
    import xml.etree.ElementTree as ET
    root = ET.parse(folder / "sumo" / "network.net.xml").getroot()
    lanes = {x.get("id"): x for e in root.findall("edge") if e.get("function") != "internal" for x in e.findall("lane")}
    ours = {x.get("id"): x.text for x in ET.parse(folder / "roads.xml").getroot().iter("lane")}
    assert set(lanes) == set(ours)
    read = lambda s: shapely.LineString([[float(v) for v in p.split(",")[:2]] for p in s.split()])
    assert max(shapely.hausdorff_distance(read(lanes[i].get("shape")), read(ours[i])) for i in ours) < 0.3
    assert len([c for c in root.findall("connection") if not c.get("from").startswith(":")]) == report["connections"]
    assert len(root.findall("roundabout")) == 1
    go = ('<routes><trip id="a" depart="0" from="w12f" to="w13f"/></routes>')
    (folder / "sumo" / "one.xml").write_text(go)
    edges = {i.rsplit("_", 1)[0] for i in lanes}
    start, end = next(e for e in sorted(edges) if e.startswith("w12") and e.endswith("b")), next(e for e in sorted(edges) if e.startswith("w13") and e.endswith("f"))
    (folder / "sumo" / "one.xml").write_text(f'<routes><trip id="a" depart="0" from="{start}" to="{end}"/></routes>')
    r = subprocess.run([export.tool("sumo"), "-n", "network.net.xml", "-r", "one.xml", "--tripinfo-output", "out.xml", "--no-step-log"],
                       cwd=folder / "sumo", capture_output=True, text=True)
    assert r.returncode == 0 and ET.parse(folder / "sumo" / "out.xml").getroot().find("tripinfo") is not None, r.stderr


def test_tables(written):
    net, z, *_ = written
    t = export.tables(net, z)
    assert t["road_segments"][0] == "LineString" and len(t["road_segments"][1]) == len(net.line)
    for _, geoms, cols in t.values():
        assert all(len(v) == len(geoms) for v in cols.values()) and all(g.is_valid for g in geoms)
    hole = t["road_islands"][1][0]
    assert hole.contains(shapely.Point(*HOME)) and hole.area > 500
    kinds = set(t["road_marks"][2]["kind"])
    assert {"zebra", "yield"} <= kinds
    json.loads(t["road_segments"][2]["tags"][0])


def test_median_between_two_carriageways():
    out, back = way(1, [(-100, 0), (100, 0)], oneway="yes", highway="primary", lanes="2"), way(2, [(100, 10), (-100, 10)], oneway="yes", highway="primary", lanes="2")
    net = curate([out, back])
    flat = lambda n: type("Z", (), {"below": {i: False for i in n.line}, "off": {}})()
    found = [m for m, _ in export.medians(net, flat(net))]
    assert len(found) == 1 and 150 < found[0].length / 2 < 215
    assert not any(found[0].intersects(shapely.LineString(p)) for p in net.line.values())
    wide = curate([out, way(2, [(100, 40), (-100, 40)], oneway="yes", highway="primary", lanes="2")])
    assert not export.medians(wide, flat(wide))
