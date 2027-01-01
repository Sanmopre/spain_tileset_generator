"""How deep road tunnels run and what is built for them (roads/tunnels.py), on small invented streets."""
import numpy as np
import pytest
import shapely

from fetch_core.roads import export, geom, tunnels
from test_roadnet import HOME, curate, way


def flat(p):
    return np.full(len(np.asarray(p).reshape(-1, 2)), 100.0)


def underpass(a=60, far=300, **more):
    """a street along x that dives under another one at x = 0"""
    t = {"highway": "secondary", **more}
    return [way(1, [(-far, 0), (-a, 0)], **t), way(2, [(-a, 0), (a, 0)], tunnel="yes", layer="-1", **t), way(3, [(a, 0), (far, 0)], **t),
            way(4, [(0, -80), (0, 0), (0, 80)], highway="primary")]


def solved(ways, ground=flat, buildings=()):
    net = curate(ways, buildings)
    return net, export.Heights(net, ground, [shapely.affinity.translate(b, *HOME) for b in buildings])


def deep(net, layer=-1):
    return next(i for i in net.line if net.graph.roads[i].level[1] and net.graph.roads[i].layer == layer)


def test_a_car_fits_under_the_street_and_climbs_gently():
    net, z = solved(underpass())
    k = z.tunnels.roads[deep(net)]
    under = np.abs(geom.at(net.line[deep(net)], k.s)[:, 0] - HOME[0]) < 8
    assert (k.top[under] - k.z[under] >= 4.5).all() and (k.top[under] <= 99.3).all()
    for i, r in z.tunnels.roads.items():
        assert np.abs(np.diff(r.z) / np.diff(r.s)).max() < 0.09
    far = [i for i in net.line if not net.graph.roads[i].level[1]]
    assert all(z.road(i, net.line[i]).max() == pytest.approx(100, abs=0.01) for i in far)           # each reaches the ground again


def test_heights_go_on_from_street_to_street():
    net, z = solved(underpass())
    for k, j in net.junctions.items():
        ends = [z.road(i, net.line[i])[0 if e == 0 else -1] for i, e in j.arms]
        assert max(ends) - min(ends) < 0.6
        for t in j.turns:
            assert abs(z.junction(k) - np.mean(ends)) < 0.4


def test_a_short_ramp_is_steeper_but_stays_under_the_street():
    ways = underpass(a=30, far=75) + [way(5, [(-75, 0), (-75, 80)]), way(6, [(-75, 0), (-75, -80)]), way(7, [(75, 0), (75, 80)]), way(8, [(75, 0), (75, -80)])]
    net, z = solved(ways)
    assert z.tunnels.report["open under streets or houses"] == 0
    corner = [k for k, j in net.junctions.items() if len(j.arms) == 3]
    assert len(corner) == 2 and all(abs(z.junction(k) - 100) < 0.15 for k in corner)                # the crossing at its end stays where it is


def test_a_second_level_runs_under_the_first():
    ways = [way(1, [(-200, 0), (200, 0)], tunnel="yes", layer="-1", highway="primary"), way(2, [(0, -400), (0, 400)], tunnel="yes", layer="-2", highway="primary")]
    net, z = solved(ways)
    upper, lower = z.tunnels.roads[deep(net, -1)], z.tunnels.roads[deep(net, -2)]
    a, b = np.interp(200, upper.s, upper.z), np.interp(400, lower.s, lower.top)
    assert b < a - 0.6


def test_a_passage_under_a_house_stays_on_the_ground():
    net, z = solved([way(1, [(-60, 0), (-10, 0)]), way(2, [(-10, 0), (10, 0)], tunnel="yes"), way(3, [(10, 0), (60, 0)])], buildings=[shapely.box(-11, -20, 11, 20)])
    assert not z.tunnels.roads and len(z.tunnels.skipped) == 1


def test_tunnel_under_a_hill():
    hill = lambda p: 100 + 40 * np.exp(-((np.asarray(p, float).reshape(-1, 2)[:, 0] - HOME[0]) / 60) ** 2)
    net, z = solved(underpass(a=120), hill)
    k = z.tunnels.roads[deep(net)]
    assert np.abs(np.diff(k.z)).max() < 0.5 and k.z.max() < 103                                      # level through the hill, not over it


def test_what_is_built():
    net, z = solved(underpass(a=130))
    t = tunnels.tables(net, z.tunnels, flat)
    kinds = t["tunnel_parts"][2]["kind"]
    assert {"wall", "cutting", "ceiling", "mouth"} <= set(kinds) and kinds.count("mouth") == 2
    i = deep(net)
    road = shapely.LineString(net.line[i])
    walls = [g for g, k in zip(t["tunnel_parts"][1], kinds) if k == "wall"]
    along = shapely.union_all([w for w in walls]).length
    covered = np.diff(z.tunnels.roads[i].s)[~np.isnan(z.tunnels.roads[i].top[1:])].sum()
    assert along == pytest.approx(2 * covered, rel=0.08)                                            # two sides, nothing across the road
    r = net.graph.roads[i]
    assert all(w.distance(road) > r.side(True) for w in walls)
    things = t["tunnel_objects"][2]
    assert things["kind"].count("lamp") > 10 and "exit_sign" in things["kind"]
    cut = shapely.union_all([a for a, k in zip(t["tunnel_areas"][1], t["tunnel_areas"][2]["kind"]) if k == "open"])
    assert not cut.intersects(shapely.LineString(np.array([(0, -80), (0, 80)]) + HOME))              # the street above is not cut through


def test_two_carriageways_side_by_side_share_their_hall():
    t = {"highway": "motorway", "oneway": "yes", "lanes": "2"}
    ways = [way(1, [(-150, 0), (150, 0)], tunnel="yes", layer="-1", **t), way(2, [(150, 8.0), (-150, 8.0)], tunnel="yes", layer="-1", **t)]
    net, z = solved(ways)
    parts = tunnels.tables(net, z.tunnels, flat)["tunnel_parts"]
    mid = shapely.LineString(np.array([(-140, 4), (140, 4)]) + HOME)
    assert not any(g.distance(mid) < 0.5 and k == "wall" for g, k in zip(parts[1], parts[2]["kind"]))


@pytest.mark.parametrize("turn", [3, 10, 45])
def test_no_wall_stands_across_the_road_in_a_bend(turn):
    t, a = {"highway": "secondary"}, np.radians(turn)
    bend = (-60 + 30 * np.cos(a), 30 * np.sin(a))
    end = (bend[0] + 150, bend[1])
    net, z = solved([way(1, [(-300, 0), (-60, 0)], **t), way(2, [(-60, 0), bend, end], tunnel="yes", layer="-1", **t),
                     way(3, [end, (end[0] + 300, end[1])], **t), way(4, [(0, -90), (0, 120)], highway="primary")])
    b = tunnels.Builder(net, z.tunnels, flat)
    walls = [shapely.LineString(p[:, :2]) for kind, _, p, _ in b.parts if kind in ("wall", "cutting", "outside")]
    assert sum(w.length for w in walls) > 300
    for i in z.tunnels.roads:
        r = net.graph.roads[i]
        lane = geom.ribbon(net.line[i], r.side(True) - 0.5, r.side(False) - 0.5)
        assert sum(w.intersection(lane).length for w in walls) < 0.1
