"""The curated road network (fetch_core.roads) out of the streets of the workspace.

Reads osm_roads, osm_street_furniture, osm_buildings and osm_turn_restrictions, writes
  roads/roads.xml            streets, lanes, junctions, turns, roundabouts (contract/roads.md)
  roads/sumo/                the same for SUMO: network.nod/.edg/.con.xml, and network.net.xml when netconvert is there
  road_segments, road_junctions, road_marks, road_islands, road_fixes    layers of the database: what is drawn
  tunnel_parts, tunnel_areas, tunnel_objects    walls, ceilings, mouths, cuttings and fittings of road tunnels (roads/tunnels.py)"""
from __future__ import annotations

import json
import sqlite3

import numpy as np
import pyogrio
import pyogrio.raw as R
import rasterio
import shapely

from ..roads import export, graph, layout, rings, tunnels
from ..workspace import now_iso
from . import ramps
from .heights import NODATA, bilinear
from .osm import write_layer

LAYERS = ("road_segments", "road_junctions", "road_marks", "road_islands", "road_fixes", *tunnels.LAYERS)
SIGNS = {"highway=traffic_signals": "traffic_signals", "highway=give_way": "give_way", "highway=stop": "stop"}


def _rows(db, layer, columns=None):
    if layer not in pyogrio.list_layers(db)[:, 0]:
        return
    meta, _, wkb, data = R.read(db, layer=layer, columns=columns)
    for i, g in enumerate(shapely.from_wkb(wkb)):
        if g is not None and not g.is_empty:
            yield g, {k: v[i] for k, v in zip(meta["fields"], data)}


def marked(t: dict) -> bool:
    """a pedestrian crossing with paint"""
    c, m = t.get("crossing", ""), t.get("crossing:markings", "")
    if m == "no" or c in ("no", "unmarked", "informal"):
        return False
    return bool(m) or c in ("zebra", "marked", "uncontrolled", "traffic_signals") or t.get("crossing_ref") == "zebra"


def ground_of(ws):
    """(n x 2 points) -> orthometric heights; beyond the elevation model the height of its nearest cell"""
    p = ws.norm("dem_orthometric.tif")
    if not p.exists():
        return lambda q: np.zeros(len(q))
    with rasterio.open(p) as ds:
        dem, tr = ds.read(1), ds.transform

    def ground(q):
        q = np.asarray(q, float).reshape(-1, 2)
        z = bilinear(dem, tr, q[:, 0], q[:, 1])
        if np.isnan(z).any():
            c = np.clip(((q[:, 0] - tr.c) / tr.a).astype(int), 0, dem.shape[1] - 1)
            r = np.clip(((q[:, 1] - tr.f) / tr.e).astype(int), 0, dem.shape[0] - 1)
            near = dem[r, c]
            z = np.where(np.isnan(z), np.where(near == NODATA, 0.0, near), z)
        return z
    return ground


def drop(db, layers):
    """old layers of an earlier run"""
    have = set(pyogrio.list_layers(db)[:, 0])
    con = sqlite3.connect(db)
    try:
        for n in set(layers) & have:
            con.execute(f'DROP TABLE IF EXISTS "{n}"')
            con.execute(f'DROP TABLE IF EXISTS "rtree_{n}_geom"')
            for t, c in (("gpkg_contents", "table_name"), ("gpkg_geometry_columns", "table_name"), ("gpkg_extensions", "table_name"), ("gpkg_ogr_contents", "table_name")):
                if con.execute("SELECT 1 FROM sqlite_master WHERE name=?", (t,)).fetchone():
                    con.execute(f"DELETE FROM {t} WHERE {c}=?", (n,))
        con.commit()
    finally:
        con.close()


def curate(ways, buildings, points, crossings, restrictions, log=lambda *_: None):
    g = graph.build(ways, restrictions)
    before = len(g.roads)
    graph.drop_copies(g)
    graph.close_gaps(g)
    graph.merge_near_nodes(g)
    found = rings.find(g, buildings)
    graph.spread_lanes(g)
    graph.join(g)
    graph.fit(g, buildings)
    made = rings.rebuild(g, found)
    log(f"  {len(ways)} ways, {before} pieces between the nodes of the map, {len(made)} roundabouts")
    return layout.lay_out(g, made, buildings, points, crossings)


def run(ws, log) -> dict:
    db = ws.db_path
    region = ws.manifest["workspace"].get("region", {})
    if region.get("driving_side", "right") != "right":
        log("  left-hand traffic is not supported yet: the streets stay as the map has them")
        return {"skipped": "left-hand traffic"}
    ways = []
    for g, r in _rows(db, "osm_roads", ["osm_id", "tags"]):
        ways += [(r["osm_id"], json.loads(r["tags"] or "{}"), shapely.get_coordinates(p)) for p in getattr(g, "geoms", [g])]
    # a way through a toll booth is one lane; what the map does not say of a motorway's lanes, the photo does
    from .motorway import lanes_from_photo
    booths = shapely.STRtree([shapely.make_valid(g) for t in ("points", "areas") for g, r in _rows(db, f"osm_transport_{t}", ["kind"]) if r["kind"] == "toll_booth"])
    for _, t, c in ways:
        if len(booths.geometries) and len(c) > 1 and t.get("oneway") == "yes" and len(booths.query(shapely.LineString(c), predicate="dwithin", distance=0.6)):
            t["lanes"] = "1"
            if t.get("highway") in ("motorway", "trunk"):
                t["highway"] += "_link"
    lanes_from_photo(ws, ways, log)
    buildings = [p for g, _ in _rows(db, "osm_buildings", ["osm_id"]) for p in ([shapely.make_valid(g)] if not g.is_valid else [g])]
    points, crossings = [], []
    for g, r in _rows(db, "osm_street_furniture"):
        if r.get("listed") == "city":                # (each mast of a crossing; the map has one point for the whole of it)
            continue
        t = json.loads(r["tags"] or "{}")
        if r["kind"] in SIGNS:
            points.append((SIGNS[r["kind"]], g.x, g.y, t))
        elif r["kind"] == "highway=crossing" and marked(t):
            crossings.append((g.x, g.y, t.get("crossing") == "traffic_signals"))
    turns = [(*map(tuple, shapely.get_coordinates(g)), r["kind"]) for g, r in _rows(db, "osm_turn_restrictions", ["kind"])]
    drop(db, LAYERS)
    ramps.undo(ws)
    folder = ws.p("roads")
    folder.mkdir(exist_ok=True)
    if not ways:
        return {"roads": 0}
    net = curate(ways, buildings, points, crossings, turns, log)
    if not net.line:
        return {"roads": 0}
    measured = ground_of(ws)
    z = export.Heights(net, measured, buildings)
    if z.tunnels.roads:
        places = tunnels.Builder(net, z.tunnels, measured).areas
        open_, covered = ([a for kind, a, _ in places if kind == k] for k in ("open", "covered"))
        n = ramps.fill(ws, open_ + tunnels.dents(net, measured, buildings), covered)
        if n:
            log(f"  the ground beside the ramps of tunnels: {n} cells of the elevation model raised")
            z = export.Heights(net, ground_of(ws), buildings, measured)
    if z.tunnels.report:
        log(f"  tunnels: {z.tunnels.report}")
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    bounds = next(shapely.geometry.shape(f["geometry"]).bounds for f in aoi["features"] if f["properties"].get("role") == "buffered")
    about = {"name": ws.root.name, "crs": ws.crs, "vertical": region.get("vertical_datum", ""), "created": now_iso(), "bounds": bounds,
             "source": "OpenStreetMap contributors", "license": "ODbL 1.0"}
    report = export.write_xml(net, z, folder / "roads.xml", about)
    export.write_sumo(net, z, folder / "sumo", about)
    missing = export.make_net(folder / "sumo")
    log(f"  roads.xml: {report}")
    log(f"  SUMO network: {'roads/sumo/network.net.xml' if not missing else missing}")
    for name, (kind, geoms, cols) in export.tables(net, z, buildings).items():
        write_layer(db, name, [shapely.to_wkb(g) for g in geoms],
                    {k: np.array(v, dtype=float if isinstance(v[0], (int, float)) else object) for k, v in cols.items()}, kind, ws.crs)
    return {**report, "sumo_network": not missing, "curation": dict(net.graph.fixes.most_common()),
            "junction_kinds": {k: sum(j.kind == k for j in net.junctions.values()) for k in sorted({j.kind for j in net.junctions.values()})}}
