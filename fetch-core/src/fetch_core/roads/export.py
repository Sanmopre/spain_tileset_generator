"""The finished network as files: roads.xml (contract/roads.md, contract/roads.xsd), the plain XML files of SUMO and the network
SUMO's netconvert makes of them, and the layers road_* of the workspace database."""
from __future__ import annotations

import heapq
import json
import math
import os
import re
import shutil
import subprocess
import sys
import sysconfig
from collections import defaultdict
from pathlib import Path
from xml.sax.saxutils import quoteattr

import numpy as np
import shapely

from . import geom, tunnels
from .layout import Net

FORMAT = "1.0"


class Names:
    """What things are called, in all files: a road after its way in the map (w123, w123.2 for the next piece), its two directions
    w123f and w123b, lanes w123f_0 from the kerb on (as SUMO does), junctions j1..., roundabouts rb1..."""

    def __init__(self, net: Net):
        used = defaultdict(int)
        self.road = {}
        for i in sorted(net.line):
            o = re.sub(r"[^\w]", "", net.graph.roads[i].osm[0]) or "road"
            used[o] += 1
            self.road[i] = o if used[o] == 1 else f"{o}.{used[o]}"

    def edge(self, i, d):
        return self.road[i] + d

    def lane(self, i, d, k):
        return f"{self.road[i]}{d}_{k}"


class Heights:
    """Height of every street: the ground, straight decks on bridges, tunnels and their ramps (tunnels.py). ground(xy array) -> metres"""

    def __init__(self, net: Net, ground, buildings=(), measured=None):
        """measured: the ground with the dents of the ramps, where `ground` has them closed"""
        self.net, self.ground = net, ground
        g = net.graph
        self.tunnels = tunnels.solve(net, ground, buildings, measured)
        above = {i: bool(g.roads[i].bridge) for i in net.line}
        below = {i: i in self.tunnels.roads for i in net.line}
        J = net.junctions
        ids = list(J)
        base = dict(zip(ids, ground(np.array([J[k].xy for k in ids])))) if ids else {}
        off = {k for k in ids if len(J[k].arms) > 1 and all(above[i] for i, _ in J[k].arms)}
        near = defaultdict(list)
        for i in net.line:
            if above[i]:
                a, b = net.at[i, 0], net.at[i, 1]
                L = max(geom.length(net.line[i]), 1.0)
                near[a].append((b, L)), near[b].append((a, L))
        # a viaduct in several pieces is one deck: heights in between follow from the ends that stand on the ground
        for _ in range(400 if off else 0):
            most = 0.0
            for k in off:
                w = [1 / L for _, L in near[k]]
                z = sum(base[n] / L for n, L in near[k]) / sum(w)
                most, base[k] = max(most, abs(z - base[k])), z
            if most < 0.005:
                break
        self.base, self.off, self.above, self.below = base, off, above, below

    def junction(self, k) -> float:
        return float(self.tunnels.over(k, self.net.junctions[k].xy)[0]) if k in self.tunnels.junctions else self.base[k]

    def flat(self, k) -> bool:
        """it lies on the ground"""
        return k not in self.off and k not in self.tunnels.junctions

    def outline(self, k, p) -> np.ndarray:
        """of a junction at points"""
        if k in self.tunnels.junctions:
            return self.tunnels.over(k, p)
        return np.full(len(p), self.junction(k)) if k in self.off else self.ground(np.asarray(p))

    def road(self, i, line: np.ndarray) -> np.ndarray:
        """heights of the points of a line along road i, in the direction of the road"""
        if not (self.above[i] or self.below[i]):
            return self.ground(line)
        t = geom.stations(line)
        t = t / max(t[-1], 1e-9)
        if self.below[i]:
            z, mid = self.tunnels.height(i, line, t), self.net.line[i]
            deep = np.clip((self.ground(geom.at(mid, t * geom.length(mid))) - z) / 0.5, 0, 1)
            return self.ground(line) * (1 - deep) + z * deep          # level from kerb to kerb where it leaves the ground
        a, b = self.net.at[i, 0], self.net.at[i, 1]
        ends = self.ground(np.array([self.net.line[i][0], self.net.line[i][-1]]))
        z0 = self.base[a] if a in self.off else ends[0]
        z1 = self.base[b] if b in self.off else ends[1]
        z = z0 + (z1 - z0) * t
        return np.maximum(z, self.ground(line)) if not {a, b} & self.off else z


# --------------------------------------------------------------------------------------------- writing
def _pts(p, z, o) -> str:
    return " ".join(f"{x - o[0]:.2f},{y - o[1]:.2f},{h:.2f}" for (x, y), h in zip(p, z))


def _tag(name, a: dict, close=True, pad="") -> str:
    return f"{pad}<{name}" + "".join(f" {k}={quoteattr(str(v))}" for k, v in a.items() if v not in (None, "")) + ("/>" if close else ">")


def _allowed(r) -> tuple[str, str]:
    """(allow, disallow) in the words of SUMO"""
    if r.cls == "pedestrian":
        return "pedestrian bicycle delivery emergency authority", ""
    if r.access in ("no", "private", "permit"):
        return "private emergency authority delivery pedestrian bicycle", ""
    if r.cls in ("motorway", "motorway_link"):
        return "", "pedestrian bicycle moped tram rail_urban rail rail_electric rail_fast ship"
    return "", "tram rail_urban rail rail_electric rail_fast ship"


BUS = "bus coach taxi emergency authority"


def _origin(net: Net) -> np.ndarray:
    p = np.vstack(list(net.line.values()))
    return np.round((p.min(axis=0) + p.max(axis=0)) / 2, -2)


def write_xml(net: Net, z: Heights, path: Path, about: dict) -> dict:
    g, names, o = net.graph, Names(net), _origin(net)
    w = ['<?xml version="1.0" encoding="UTF-8"?>',
         _tag("roadNetwork", {"format": "curated-roads", "version": FORMAT, "name": about["name"]}, False),
         _tag("header", {"crs": about["crs"], "originEast": f"{o[0]:.0f}", "originNorth": f"{o[1]:.0f}", "verticalDatum": about.get("vertical", ""),
                         "drivingSide": "right", "created": about["created"], "source": about["source"], "license": about["license"]}, pad="  "),
         "  <curation>"]
    w += [_tag("fix", {"kind": k, "count": n}, pad="    ") for k, n in sorted(g.fixes.items(), key=lambda x: -x[1])]
    w += ["  </curation>", "  <roads>"]
    crossings = defaultdict(list)
    for i, s, lit in net.crossings:
        crossings[i].append((s, lit))
    to = defaultdict(set)
    for j in net.junctions.values():
        for t in j.turns:
            to[t.src].add(t.turn)
    for i in sorted(net.line):
        r, p = g.roads[i], geom.densify(net.line[i], 10.0)
        ds = [d for d in "fb" if net.lanes(i, d)]
        w.append(_tag("road", {
            "id": names.road[i], "name": r.name, "class": r.cls, "osm": " ".join(r.osm), "from": f"j{net.at[i, 0]}", "to": f"j{net.at[i, 1]}",
            "length": f"{geom.length(p):.2f}", "width": f"{r.side(True) + r.side(False):.2f}", "speedLimit": f"{r.speed:.0f}", "speedLimitFrom": "map" if r.limit else "default",
            "lanesFrom": "map" if r.counted else "default", "sharedLane": "true" if r.shared else None, "surface": r.surface, "bridge": r.bridge, "tunnel": r.tunnel,
            "level": f"{r.layer:.0f}" if r.layer else None, "access": r.access, "service": r.service, "roundabout": f"rb{r.ring}" if r.ring else None,
            "urban": "true" if r.urban else "false"}, False, "    "))
        w.append(f"      <axis>{_pts(p, z.road(i, p), o)}</axis>")
        for d in ds:
            j = net.junctions[net.at[i, 1 if d == "f" else 0]]
            w.append(_tag("direction", {"id": names.edge(i, d), "heading": "forward" if d == "f" else "backward", "end": j.signs.get((i, d)),
                                        "group": net.part.get((i, d))}, False, "      "))
            for k in range(net.lanes(i, d)):
                q = geom.offset(p, net.off(i, d, k))
                h = z.road(i, q)
                q, h = (q, h) if d == "f" else (q[::-1], h[::-1])
                w.append(_tag("lane", {"id": names.lane(i, d, k), "index": k, "width": f"{r.lw:.2f}", "type": "bus" if k in _buses(r, d) else "driving",
                                       "turns": " ".join(sorted(to.get((i, d, k), ())))}, False, "        ") + _pts(q, h, o) + "</lane>")
            w.append("      </direction>")
        for side, m in zip(("left", "right"), r.park):
            if m:
                w.append(_tag("parking", {"side": side, "width": m, "layout": "parallel" if m < 3 else "diagonal" if m < 4.6 else "perpendicular"}, pad="      "))
        for s, lit in sorted(crossings.get(i, ())):
            w.append(_tag("crossing", {"position": f"{s:.2f}", "signals": "true" if lit else "false"}, pad="      "))
        w.append("    </road>")
    w += ["  </roads>", "  <junctions>"]
    n = 0
    for k, j in net.junctions.items():
        w.append(_tag("junction", {"id": f"j{k}", "type": j.kind, "x": f"{j.xy[0] - o[0]:.2f}", "y": f"{j.xy[1] - o[1]:.2f}", "z": f"{z.junction(k):.2f}",
                                   "roundabout": f"rb{j.ring}" if j.ring else None}, False, "    "))
        if j.outline is not None:
            big = max(geom.polygons(j.outline), key=lambda q: q.area)
            c = shapely.get_coordinates(big.exterior)[:-1]
            w.append(f"      <outline>{_pts(c, z.outline(k, c), o)}</outline>")
        for t in j.turns:
            n += 1
            sign = j.signs.get(t.src[:2], "none")
            w.append(_tag("connection", {"from": names.lane(*t.src), "to": names.lane(*t.dst), "turn": t.turn, "waits": sign}, False, "      ")
                     + _pts(t.line, _turn_z(net, z, k, t), o) + "</connection>")
        w.append("    </junction>")
    w += ["  </junctions>", "  <roundabouts>"]
    for q in net.rings:
        ids = [i for i in sorted(net.line) if g.roads[i].ring == q.id]
        w.append(_tag("roundabout", {"id": f"rb{q.id}", "name": q.name, "x": f"{q.centre[0] - o[0]:.2f}", "y": f"{q.centre[1] - o[1]:.2f}", "radius": f"{q.radius:.2f}",
                                     "shape": "circle" if q.circle else "oval", "lanes": q.lanes, "roads": " ".join(names.road[i] for i in ids),
                                     "junctions": " ".join(f"j{k}" for k, j in net.junctions.items() if j.ring == q.id)}, pad="    "))
    w += ["  </roundabouts>", "</roadNetwork>", ""]
    path.write_text("\n".join(w), encoding="utf-8")
    return {"roads": len(net.line), "junctions": len(net.junctions), "roundabouts": len(net.rings), "connections": n,
            "lanes": sum(g.roads[i].lanes for i in net.line), "km": round(sum(geom.length(p) for p in net.line.values()) / 1000, 1)}


def _buses(r, d) -> tuple:
    return r.bus[0 if d == "f" else 1]


def _turn_z(net, z, k, t):
    """from the height at the end of one lane to that at the start of the next"""
    if k not in z.off and not any(z.above[i] or z.below[i] for i, _ in net.junctions[k].arms):
        return z.ground(t.line)
    ends = []
    for (i, d, n), last in ((t.src, True), (t.dst, False)):
        h = z.road(i, net.line[i])
        h = h if d == "f" else h[::-1]
        ends.append(h[-1] if last else h[0])
    s = geom.stations(t.line)
    return ends[0] + (ends[1] - ends[0]) * s / max(s[-1], 1e-9)


# --------------------------------------------------------------------------------------------- SUMO
SUMO_KIND = {"joint": "priority", "roundabout": "priority", "dead_end": "dead_end"}


def write_sumo(net: Net, z: Heights, folder: Path, about: dict) -> None:
    """nodes, edges, connections: every shape is given, so that SUMO's lanes lie on the lanes of roads.xml"""
    from pyproj import CRS
    g, names, o = net.graph, Names(net), _origin(net)
    folder.mkdir(parents=True, exist_ok=True)
    allp = np.vstack(list(net.line.values()))
    lo, hi = allp.min(axis=0), allp.max(axis=0)
    import warnings
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        proj = CRS.from_user_input(about["crs"]).to_proj4().replace(" +type=crs", "")
    where = _tag("location", {"netOffset": f"{-o[0]:.2f},{-o[1]:.2f}", "convBoundary": ",".join(f"{v:.2f}" for v in (*(lo - o), *(hi - o))),
                              "origBoundary": ",".join(f"{v:.6f}" for v in about["bounds"]), "projParameter": proj}, pad="  ")
    head = '<?xml version="1.0" encoding="UTF-8"?>'
    n = [head, "<nodes>", where]
    for k, j in net.junctions.items():
        a = {"id": f"j{k}", "x": f"{j.xy[0] - o[0]:.2f}", "y": f"{j.xy[1] - o[1]:.2f}", "z": f"{z.junction(k):.2f}", "type": SUMO_KIND.get(j.kind, j.kind)}
        if j.outline is not None:
            c = shapely.get_coordinates(max(geom.polygons(j.outline.simplify(0.1)), key=lambda q: q.area).exterior)[:-1]
            a["shape"] = _pts(c, z.outline(k, c), o)
        n.append(_tag("node", a, pad="  "))
    e, c = [head, "<edges>"], [head, "<connections>"]
    linked = set()
    for j in net.junctions.values():
        linked |= {t.src[:2] for t in j.turns}
    for i in sorted(net.line):
        r, p = g.roads[i], geom.densify(net.line[i], 10.0)
        allow, deny = _allowed(r)
        for d in "fb":
            m = net.lanes(i, d)
            if not m:
                continue
            a, b = net.at[i, 0], net.at[i, 1]
            mid = geom.offset(p, (net.off(i, d, 0) + net.off(i, d, m - 1)) / 2)
            h = z.road(i, mid)
            mid, h = (mid, h) if d == "f" else (mid[::-1], h[::-1])
            e.append(_tag("edge", {"id": names.edge(i, d), "from": f"j{a if d == 'f' else b}", "to": f"j{b if d == 'f' else a}", "name": r.name, "type": f"highway.{r.cls}",
                                   "priority": r.rank + (2 if r.ring else 1), "numLanes": m, "speed": f"{r.speed / 3.6:.2f}", "width": f"{r.lw:.2f}", "spreadType": "center",
                                   "allow": allow, "disallow": deny, "shape": _pts(mid, h, o)}, False, "  "))
            for k in range(m):
                q = geom.offset(p, net.off(i, d, k))
                h = z.road(i, q)
                q, h = (q, h) if d == "f" else (q[::-1], h[::-1])
                e.append(_tag("lane", {"index": k, "allow": BUS if k in _buses(r, d) else "", "shape": _pts(q, h, o)}, pad="    "))
            e.append("  </edge>")
            if (i, d) not in linked:
                c.append(_tag("connection", {"from": names.edge(i, d)}, pad="  "))
    for q in net.rings:
        ids = [names.edge(i, "f") for i in sorted(net.line) if g.roads[i].ring == q.id]
        js = [f"j{k}" for k, j in net.junctions.items() if j.ring == q.id]
        if len(ids) > 1:
            e.append(_tag("roundabout", {"nodes": " ".join(js), "edges": " ".join(ids)}, pad="  "))
    for k, j in net.junctions.items():
        for t in j.turns:
            c.append(_tag("connection", {"from": names.edge(*t.src[:2]), "to": names.edge(*t.dst[:2]), "fromLane": t.src[2], "toLane": t.dst[2],
                                         "shape": _pts(t.line, _turn_z(net, z, k, t), o) if geom.length(t.line) > 0.3 else ""}, pad="  "))
    for name, rows, end in (("nod", n, "</nodes>"), ("edg", e, "</edges>"), ("con", c, "</connections>")):
        (folder / f"network.{name}.xml").write_text("\n".join(rows + [end, ""]), encoding="utf-8")
    (folder / "network.netccfg").write_text(f"""{head}
<!-- netconvert -c network.netccfg  makes network.net.xml again, with other options if you like -->
<configuration>
  <input>
    <node-files value="network.nod.xml"/>
    <edge-files value="network.edg.xml"/>
    <connection-files value="network.con.xml"/>
  </input>
  <output><output-file value="network.net.xml"/></output>
  <processing>
    <no-turnarounds value="true"/>
    <offset.disable-normalization value="true"/>
    <geometry.max-segment-length value="0"/>
  </processing>
  <report><no-warnings value="true"/></report>
</configuration>
""", encoding="utf-8")


def tool(name: str) -> str | None:
    """a program of SUMO: from pip install eclipse-sumo, SUMO_HOME or the PATH"""
    exe = name + (".exe" if os.name == "nt" else "")
    places = [Path(sys.executable).parent, Path(sysconfig.get_path("scripts"))]
    if os.environ.get("SUMO_HOME"):
        places.append(Path(os.environ["SUMO_HOME"]) / "bin")
    return next((str(p / exe) for p in places if (p / exe).exists()), None) or shutil.which(name)


def make_net(folder: Path) -> str:
    """network.net.xml; -> "" or why there is none"""
    exe = tool("netconvert")
    out = folder / "network.net.xml"
    out.unlink(missing_ok=True)
    if not exe:
        return "netconvert not found (pip install eclipse-sumo)"
    r = subprocess.run([exe, "-c", "network.netccfg"], cwd=folder, capture_output=True, text=True, encoding="utf-8", errors="replace")
    return "" if r.returncode == 0 and out.exists() else (r.stderr or r.stdout or "netconvert failed").strip()[-400:]


# --------------------------------------------------------------------------------------------- database
def beside_motorway(roads) -> bool:
    """There the ground between the carriageways has no kerb and no pavement"""
    return any(r.cls.startswith("motorway") or r.cls.startswith("trunk") and not r.urban for r in roads)


def medians(net: Net, z: Heights, buildings=(), widest: float = 7.0, largest: float = 1200.0) -> list:
    """[(ground, kind)] of what is left between the carriageways of a street, and of the islands that the lanes of a junction go round:
    a median is paved, an island (large, outside the town) keeps its own ground inside the kerb. None beside motorways"""
    g = net.graph
    flat = [i for i, p in net.line.items() if not z.below[i] and not g.roads[i].bridge and not g.roads[i].tunnel and not g.roads[i].level[1]]
    band = {i: geom.ribbon(net.line[i], g.roads[i].side(True), g.roads[i].side(False)) for i in flat}
    paved = shapely.union_all([*band.values(), *(j.outline for k, j in net.junctions.items() if j.outline is not None and z.flat(k))])
    one = [i for i in flat if g.roads[i].oneway and g.roads[i].rank >= 4 and not g.roads[i].ring and g.roads[i].cls != "service"]
    near = {net.at[i, e] for i in one for e in (0, 1)}
    ground = shapely.union_all([*(band[i] for i in one), *(net.junctions[k].outline for k in near if net.junctions[k].outline is not None and z.flat(k))])
    gaps = ground.buffer(widest / 2).buffer(-widest / 2).difference(paved.buffer(0.02, join_style="mitre")).buffer(-0.3).buffer(0.3)
    tree = shapely.STRtree([band[i] for i in one])
    rings = [shapely.Point(q.centre).buffer(q.radius) for q in net.rings]
    out = []
    houses = shapely.STRtree(buildings) if len(buildings) else None
    free = lambda m: houses is None or not len(houses.query(m, predicate="intersects"))
    streets = shapely.STRtree([band[i] for i in flat])
    for h in (shapely.Polygon(h) for a in geom.polygons(paved.buffer(0.02, join_style="mitre")) for h in a.interiors):
        for m in geom.polygons(h.buffer(-0.3).buffer(0.3)) if h.area < largest else ():
            by = [g.roads[flat[k]] for k in streets.query(m.buffer(0.5), predicate="intersects")]
            if beside_motorway(by):
                continue
            if m.area < 4 or not by or max(r.rank for r in by) < 4 or any(m.intersects(r) for r in rings) or not free(m):
                continue
            out.append((m.simplify(0.05), "median" if m.area < 150 or np.mean([r.urban for r in by]) > 0.5 else "island"))
    done = shapely.STRtree([m for m, _ in out])
    for m in geom.polygons(gaps):
        m = m.simplify(0.05)
        if m.area < 6 or any(m.intersects(r) for r in rings) or len(done.query(m, predicate="intersects")) or not free(m):
            continue
        # a carriageway along two of its sides, not the corner of a pavement: most of its edge is a kerb to a one-way street
        edge = m.exterior
        if beside_motorway(g.roads[one[k]] for k in tree.query(m.buffer(0.2), predicate="intersects")):
            continue
        beside = shapely.union_all([band[one[k]].buffer(0.15) for k in tree.query(m.buffer(0.2), predicate="intersects")])
        if edge.intersection(beside).length > 0.6 * edge.length:
            out.append((m, "median"))
    return out


def _profile(k) -> str:
    """"share of the length,height;..." of a street that leaves the ground"""
    return ";".join(f"{s / k.s[-1]:.5f},{h:.2f}" for s, h in zip(k.s, k.z)) if k else ""


def tables(net: Net, z: Heights, buildings=()) -> dict:
    """layer -> (geometry type, geometries, columns): the streets as they are drawn"""
    g, names = net.graph, Names(net)
    seg, sc = [], defaultdict(list)
    for i in sorted(net.line):
        r, p = g.roads[i], net.line[i]
        l, rt = r.side(True), r.side(False)
        q = geom.offset(p, (l - rt) / 2) if abs(l - rt) > 0.01 else p       # the middle between the kerbs
        ends = z.road(i, p)[[0, -1]] - z.ground(p[[0, -1]])
        seg.append(shapely.LineString(q))
        for k, v in {"road": names.road[i], "osm_id": r.osm[0], "highway": r.cls, "name": r.name, "width": l + rt, "lanes": float(r.lanes), "surface": r.surface,
                     "bridge": r.bridge, "tunnel": r.tunnel, "layer": float(r.layer), "oneway": "yes" if r.oneway else "",
                     "lift0": float(ends[0]) if r.bridge else 0.0, "lift1": float(ends[1]) if r.bridge else 0.0,
                     "profile": _profile(z.tunnels.roads.get(i)),
                     "from_junction": f"j{net.at[i, 0]}", "to_junction": f"j{net.at[i, 1]}",
                     "lanes_forward": float(r.nf), "lanes_backward": float(r.nb), "lane_width": r.lw, "park_left": r.park[0], "park_right": r.park[1],
                     "roundabout": f"rb{r.ring}" if r.ring else "", "speed": r.speed,
                     "tags": json.dumps({"osm": r.osm, "shared": r.shared, "service": r.service, "access": r.access}, ensure_ascii=False)}.items():
            sc[k].append(v)
    jun, jc = [], defaultdict(list)
    for k, j in net.junctions.items():
        if j.outline is None:
            continue
        top = max((g.roads[i] for i, _ in j.arms), key=lambda r: (r.rank, r.width), default=None) or max((g.roads[i] for i in j.inner), key=lambda r: r.rank)
        surf = sorted((g.roads[i] for i, _ in j.arms), key=lambda r: -r.rank)
        deep = bool(j.arms) and all(g.roads[i].level[1] for i, _ in j.arms)
        jun.append(shapely.MultiPolygon(geom.polygons(j.outline)))
        for c, v in {"junction": f"j{k}", "kind": j.kind, "highway": top.cls, "surface": next((r.surface for r in surf if r.surface), ""), "bridge": "yes" if k in z.off else "",
                     "tunnel": "yes" if deep else "", "layer": float(j.level[2]), "lift": float(z.junction(k) - z.ground(j.xy[None])[0]) if k in z.off else 0.0,
                     "heights": ";".join(f"{x:.2f},{y:.2f},{h:.2f}" for x, y, h in z.tunnels.junctions[k][0]) if k in z.tunnels.junctions else "",
                     "x": float(j.xy[0]), "y": float(j.xy[1]), "roundabout": f"rb{j.ring}" if j.ring else ""}.items():
            jc[c].append(v)
    mk, mc = [], defaultdict(list)
    for m in net.marks:
        r = g.roads[m.road]
        if m.s1 <= m.s0 or r.level[1] and m.road not in z.tunnels.roads:
            continue
        shift = (r.side(True) - r.side(False)) / 2
        mk.append(shapely.LineString(m.line))
        for c, v in {"road": names.road[m.road], "kind": m.kind, "s0": m.s0, "s1": m.s1, "off": m.off - shift, "width": m.width, "dash": m.dash, "gap": m.gap, "turns": m.turns, "junction": ""}.items():
            mc[c].append(v)
    for k, kind, p, width, dash, gap in net.over:
        if k in z.off or net.junctions[k].level[1] and k not in z.tunnels.junctions:
            continue
        mk.append(shapely.LineString(p))
        for c, v in {"road": "", "kind": kind, "s0": 0.0, "s1": geom.length(p), "off": 0.0, "width": width, "dash": dash, "gap": gap, "turns": "", "junction": f"j{k}"}.items():
            mc[c].append(v)
    isl, ic = [], defaultdict(list)
    for q in net.rings:
        ids = [i for i in net.line if g.roads[i].ring == q.id]
        ground = shapely.union_all([geom.ribbon(net.line[i], g.roads[i].side(True), g.roads[i].side(False)) for i in ids]
                                   + [j.outline for j in net.junctions.values() if j.ring == q.id and j.outline is not None]).buffer(0.05)
        hole = [shapely.Polygon(h) for a in geom.polygons(ground) for h in a.interiors if shapely.Polygon(h).contains(shapely.Point(q.centre))]
        if hole:
            isl.append(max(hole, key=lambda h: h.area))
            for c, v in {"roundabout": f"rb{q.id}", "kind": "roundabout", "radius": q.radius, "x": float(q.centre[0]), "y": float(q.centre[1])}.items():
                ic[c].append(v)
    for m, kind in medians(net, z, buildings):
        isl.append(m)
        c = m.representative_point()
        for k, v in {"roundabout": "", "kind": kind, "radius": 0.0, "x": c.x, "y": c.y}.items():
            ic[k].append(v)
    fx = g.places
    out = {"road_segments": ("LineString", seg, sc), "road_junctions": ("MultiPolygon", jun, jc), "road_marks": ("LineString", mk, mc),
           "road_islands": ("Polygon", isl, ic),
           "road_fixes": ("Point", [shapely.Point(x, y) for _, x, y, _ in fx], {"kind": [f[0] for f in fx], "osm_id": [f[3] for f in fx]})}
    out |= tunnels.tables(net, z.tunnels, z.ground)
    return {k: v for k, v in out.items() if v[1]}
