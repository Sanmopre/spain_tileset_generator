import json

import numpy as np
import pyogrio.raw as R
import rasterio
import shapely
from pyproj import Transformer
from rasterio.transform import Affine

from spain_fetch.build import dem as dem_step
from spain_fetch.build import hydro
from fetch_core.build.osm import intermittent, write_layer
from fetch_core.fetchers.gsw import tile_names
from fetch_core.grid import Chunk
from fetch_core.workspace import Workspace
from spain_fetch.fetchers.hydro import next_link
from spain_fetch.provider import PROVIDER

TO_GEO = Transformer.from_crs("EPSG:25830", "EPSG:4326", always_xy=True)


def _geo(g):
    """EPSG:25830 shapely geometry -> GeoJSON dict in WGS84 (the IGN API serves CRS84)."""
    return shapely.geometry.mapping(shapely.transform(g, lambda xy: np.column_stack(TO_GEO.transform(xy[:, 0], xy[:, 1]))))


def _ws(tmp_path):
    ws = Workspace(tmp_path / "ws")
    box = shapely.box(425000, 4505000, 427500, 4507500)
    aoi = {"type": "FeatureCollection", "features": [
        {"type": "Feature", "properties": {"role": r}, "geometry": _geo(box)} for r in ("original", "buffered")]}
    ws.create(aoi, [Chunk.parse("E425000_N4505000")], 0.0, PROVIDER)
    return ws


def _ign(ws, coll, feats):
    p = ws.raw("hydro") / f"{coll}.geojson"
    p.write_text(json.dumps({"type": "FeatureCollection", "features": [
        {"type": "Feature", "properties": props, "geometry": _geo(g)} for g, props in feats]}), encoding="utf-8")


def _read(ws, layer):
    meta, _, g, d = R.read(ws.db_path, layer=layer)
    return shapely.from_wkb(g), {f: d[i] for i, f in enumerate(meta["fields"])}


def test_helpers():
    assert hydro.persistence("Permanente") == "permanent" and hydro.persistence("Esporádico") == "sporadic"
    assert hydro.persistence("No aplicable") == "" and hydro.persistence(None) == ""
    assert hydro.name_key("Río  Manzanares") == hydro.name_key("rio manzanares")
    assert intermittent({"intermittent": "yes"}) == "yes" and intermittent({"seasonal": "summer"}) == "yes"
    assert intermittent({"seasonal": "no"}) == "" and intermittent({}) == ""
    assert next_link({"links": [{"rel": "self", "href": "a"}, {"rel": "next", "href": "b"}]}) == "b"
    assert next_link({"links": []}) is None
    # GSW tiles are named after their north-west corner
    assert tile_names((-3.9, 40.7, -3.8, 40.8)) == ["10W_50N"]
    assert tile_names((-7.0, 37.2, -6.9, 37.3)) == ["10W_40N"]
    assert tile_names((-3.9, 39.9, -3.8, 40.1)) == ["10W_40N", "10W_50N"]
    assert tile_names((-0.1, 40.1, 0.1, 40.2)) == ["10W_50N", "0E_50N"]


def test_course_persistence_and_downhill():
    osm = [shapely.LineString([(0, 0), (1000, 0)]), shapely.LineString([(0, 500), (1000, 500)])]
    ign = [shapely.LineString([(0, 10), (1000, 10)])]
    assert hydro.course_persistence(osm, ign, ["seasonal"]) == ["seasonal", ""]
    assert hydro.course_persistence(osm, [], []) == ["", ""]
    dem = np.array([[10.0, 5.0]], dtype=np.float32)  # west high, east low
    tr = Affine(10, 0, 0, 0, -10, 10)
    up = shapely.LineString([(15, 5), (5, 5)])  # starts low, ends high: reversed
    assert hydro.orient_downhill(up, dem, tr).coords[0] == (5.0, 5.0)
    down = shapely.LineString([(5, 5), (15, 5)])
    assert hydro.orient_downhill(down, dem, tr).coords[0] == (5.0, 5.0)


def test_fusion(tmp_path):
    ws = _ws(tmp_path)
    reservoir = shapely.box(425500, 4505500, 426500, 4506500)
    write_layer(ws.db_path, "osm_land", [shapely.to_wkb(reservoir)],
                {"osm_id": np.array(["w1"], dtype=object), "class_id": np.array([1], dtype=np.int32),
                 "grp": np.array(["water"], dtype=object), "tag": np.array(["natural=water"], dtype=object),
                 "name": np.array([""], dtype=object), "area_m2": np.array([reservoir.area]),
                 "intermittent": np.array([""], dtype=object)}, "MultiPolygon", ws.crs)
    stream = shapely.LineString([(425100, 4507000), (425100, 4505100)])
    river = shapely.LineString([(427000, 4507400), (427000, 4505100)])
    write_layer(ws.db_path, "osm_waterways", [shapely.to_wkb(stream), shapely.to_wkb(river)],
                {"osm_id": np.array(["w2", "w3"], dtype=object), "waterway": np.array(["stream", "river"], dtype=object),
                 "name": np.array(["", "Río Prueba"], dtype=object), "width": np.array([3.0, 15.0]),
                 "intermittent": np.array(["yes", ""], dtype=object)}, "LineString", ws.crs)
    _ign(ws, "standingwater", [
        (reservoir.buffer(20), {"nombre": "Embalse de Prueba", "tipo_aestd": "Embalse", "persistd": "No aplicable",
                                "elevacion": 900.0, "hydroid_localid": "SW1"}),
        (shapely.box(426800, 4505200, 426900, 4505300), {"tipo_aestd": "Lago", "persistd": "Permanente",
                                                          "elevacion": 880.0, "hydroid_localid": "SW2"}),
        (shapely.box(425300, 4507200, 425350, 4507250), {"tipo_aestd": "Lago", "persistd": "Esporádico",
                                                          "hydroid_localid": "SW3"}),
    ])
    _ign(ws, "watercourse", [
        # the same river 30 m off and named alike: already mapped
        (shapely.LineString([(427030, 4507400), (427030, 4505100)]),
         {"nombre": "Rio Prueba", "persistd": "Permanente", "tipo_cursod": "Curso natural", "hydroid_localid": "C1"}),
        # a permanent stream nobody mapped
        (shapely.LineString([(426000, 4507400), (426000, 4506800)]),
         {"persistd": "Permanente", "tipo_cursod": "Curso natural", "hydroid_localid": "C2"}),
        # seasonal: not added
        (shapely.LineString([(425800, 4507400), (425800, 4506800)]),
         {"persistd": "Estacional", "tipo_cursod": "Curso natural", "hydroid_localid": "C3"}),
    ])
    _ign(ws, "wetland", [(shapely.box(425000, 4507300, 425200, 4507500), {"nombre": "Marisma", "hydroid_localid": "W1"})])
    _ign(ws, "damorweir", [(shapely.LineString([(425500, 4505490), (426500, 4505490)]),
                            {"z_coron": 905.0, "materiald": "Hormigón", "hydroid_localid": "D1"})])
    rep = hydro.run(ws, lambda *_: None)

    g, f = _read(ws, "water_bodies")
    by = {f["id"][i]: i for i in range(len(g))}
    r = by["w1"]
    assert f["source"][r] == "osm+ign" and f["name"][r] == "Embalse de Prueba" and f["kind"][r] == "reservoir"
    assert f["mapped_level"][r] == 900.0 and f["dam_crest"][r] == 905.0 and f["draw"][r] == 1
    assert f["source"][by["ign:SW2"]] == "ign" and f["draw"][by["ign:SW2"]] == 1
    assert f["persistence"][by["ign:SW3"]] == "sporadic" and f["draw"][by["ign:SW3"]] == 0  # no GSW: not drawn
    assert rep["ign_bodies_added"] == 2 and rep["dams"] == 1 and rep["wetlands"] == 1

    g, f = _read(ws, "water_courses")
    by = {f["id"][i]: i for i in range(len(g))}
    assert f["persistence"][by["w2"]] == "intermittent" and f["draw"][by["w2"]] == 0
    assert f["draw"][by["w3"]] == 1
    ign = [i for i in range(len(g)) if f["source"][i] == "ign"]
    assert len(ign) == 1 and f["id"][ign[0]].startswith("ign:C2") and f["waterway"][ign[0]] == "river"
    assert abs(g[ign[0]].length - 600) < 1
    assert any("Hydrography" in a for a in ws.manifest["attribution"])


def test_sea_floor(tmp_path):
    ws = _ws(tmp_path)
    tr = Affine(5, 0, 425000, 0, -5, 4507500)
    filled = np.zeros((500, 500), dtype=np.float32)
    mask = np.zeros_like(filled, dtype=bool)
    mask[:, 250:] = True
    rep = dem_step.sea_floor(ws, mask, tr, filled.copy(), lambda *_: None)
    assert rep["source"] == "flat"
    # EMODnet: deeper to the east, a tidal flat (positive) at the west edge of the sea
    w, s, e, n = TO_GEO.transform_bounds(425000, 4505000, 427500, 4507500)
    cols = 60
    depth = np.tile(np.linspace(2.0, -30.0, cols, dtype=np.float32), (40, 1))
    btr = rasterio.transform.from_bounds(w - 0.01, s - 0.01, e + 0.01, n + 0.01, cols, 40)
    p = ws.raw("bathymetry") / "emodnet.tif"
    with rasterio.open(p, "w", driver="GTiff", width=cols, height=40, count=1, dtype="float32", crs="EPSG:4326",
                       transform=btr) as dst:
        dst.write(depth, 1)
    out = filled.copy()
    rep = dem_step.sea_floor(ws, mask, tr, out, lambda *_: None)
    assert rep["source"] == "EMODnet bathymetry" and rep["bathymetry_share"] == 1.0
    assert (out[:, :250] == 0).all()                       # land untouched
    assert out[:, 250:].max() <= -1.0                       # never above SEA_FLOOR_MAX_M
    assert out[250, 499] < out[250, 260] - 5                # deeper offshore
    assert any("EMODnet" in a for a in ws.manifest["attribution"])


def test_a_beach_between_the_tides_is_no_lake():
    sea = shapely.box(0, 0, 1000, 500)
    beach, pond = shapely.box(100, 512, 900, 560), shapely.box(100, 700, 200, 800)
    assert hydro.without_shore([beach, pond], sea) == [pond]
    assert hydro.without_shore([beach, pond], None) == [beach, pond]
