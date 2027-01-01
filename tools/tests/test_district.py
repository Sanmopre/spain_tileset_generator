"""tools/district.py: from the workspace to the request for the Blender generator.   pytest tools/tests"""
import json
import subprocess
import sys
from pathlib import Path

import numpy as np
import pytest
import shapely

pyogrio = pytest.importorskip("pyogrio")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import district  # noqa: E402

BOX = (-1000, -1000, 1000, 1000)


def write(gpkg, layer, geoms, **cols):
    fields = list(cols)
    pyogrio.raw.write(gpkg, geometry=np.array(shapely.to_wkb(geoms), dtype=object), field_data=[np.array(cols[f], dtype=object if isinstance(cols[f][0], str) else float) for f in fields],
                      fields=np.array(fields), layer=layer, driver="GPKG", geometry_type=geoms[0].geom_type, crs="EPSG:25830", append=Path(gpkg).exists())


@pytest.fixture
def gpkg(tmp_path):
    p = tmp_path / "ws.gpkg"
    write(p, "osm_buildings", [shapely.box(0, 0, 20, 10), shapely.box(5, 2, 9, 6), shapely.box(19, 0, 30, 10), shapely.box(50, 50, 60, 60)],
          osm_id=["w1", "w2", "w3", "w4"], building=["apartments", "apartments", "church", "roof"], part_of=["r9", "r9", "", ""],
          levels=[3.0, 6.0, np.nan, 1.0], height=[np.nan, np.nan, 40.0, np.nan])
    write(p, "osm_roads", [shapely.LineString([(0, -5), (30, -5)]), shapely.LineString([(30, -5), (30, -40)])], osm_id=["1", "2"], highway=["residential"] * 2,
          name=["Calle de la Cava Baja", "Plaza Mayor"], tags=["{}", "{}"])
    return p


def test_buildings_do_not_overlap_and_the_tallest_part_names_them(gpkg):
    bs = {b["ref"]: b for b in district.read_buildings(gpkg, BOX)}
    assert set(bs) == {"w2", "w3"}                       # the parts of r9 are one building; a roof is none
    assert sorted(bs["w2"]["osm_ids"]) == ["w1", "w2"]
    assert [p["floors_above"] for p in bs["w2"]["parts"]] == [6, 3]
    assert bs["w3"]["parts"][0]["floors_above"] == 7 and bs["w3"]["kind"] == "church"     # a church tower is no block of 13 floors
    polys = [shapely.Polygon(q["exterior"], q["holes"]) for b in bs.values() for p in b["parts"] for q in p["polys"]]
    assert sum(p.area for p in polys) == pytest.approx(shapely.union_all(polys).area, abs=0.1) == pytest.approx(300, abs=0.5)


def test_what_a_building_is_comes_from_its_name_or_type():
    k = lambda name, building="yes": district.kind_of({"name": name, "building": building})
    assert k("Real Iglesia de San Andrés") == k("Parroquia de San León Magno") == k("", "cathedral") == "church"
    assert k("Mercado de la Cebada", "retail") == "market" and k("Casa de la Villa", "public") == "townhall" and k("Palacio de Anglona", "civic") == "palace"
    assert k("Teatro La Latina", "commercial") == "theatre" and k("Petit Palace Plaza Mayor", "hotel") is None and k("Museo de San Isidro") == "museum"
    assert k("Iglesias e Hijos", "retail") is None and k("", "apartments") is None


def test_streets_meet_at_shared_points(gpkg):
    ways, _, names = district.read_streets(gpkg, BOX)
    assert ways[0]["nodes"][-1] == ways[1]["nodes"][0] and ways[0]["nodes"][0] != ways[1]["nodes"][1]
    assert [district.sign(n) for n in names] == ["C/ CAVA BAJA", "PL. MAYOR"]


def test_curated_streets_go_along(gpkg):
    assert district.read_network(gpkg, BOX) is None      # a workspace from before the build step roadnet
    write(gpkg, "road_segments", [shapely.LineString([(0, -5), (20, -5)])], road=["w1"], highway=["residential"], oneway=["yes"], lanes=[2.0], lane_width=[3.0], width=[8.6],
          park_left=[0.0], park_right=[2.2], bridge=[""], tunnel=[""])
    write(gpkg, "road_junctions", [shapely.MultiPolygon([shapely.box(20, -10, 40, 0)])], junction=["j1"], kind=["priority"], highway=["residential"], x=[30.0], y=[-5.0], bridge=[""], tunnel=[""])
    write(gpkg, "road_marks", [shapely.LineString([(0, -5), (20, -5)])] * 2, road=["w1"] * 2, kind=["lane", "arrow"], width=[0.1, 1.2], dash=[2.0, 0.0])
    n = district.read_network(gpkg, BOX)
    assert n["streets"] == [{"id": "w1", "pts": [[0, -5], [20, -5]], "highway": "residential", "oneway": True, "lanes": 2, "lane_width": 3.0, "width": 8.6, "park": [0, 2.2],
                             "bridge": False, "tunnel": False}]
    assert n["junctions"][0]["xy"] == [30, -5] and len(n["junctions"][0]["rings"]) == 1 and not n["junctions"][0]["bridge"]
    assert [m["kind"] for m in n["marks"]] == ["lane"] and n["islands"] == []


def test_zones_count_only_with_styles(tmp_path):
    p = tmp_path / "z.geojson"
    p.write_text(json.dumps({"features": [{"properties": {"profile": "town"}}]}))
    assert district.style_zones(p) is None
    p.write_text(json.dumps({"features": [{"properties": {"style": "urban"}}]}))
    assert district.style_zones(p) == str(p)


@pytest.mark.skipif(not (district.GENERATOR / "scripts" / "district.py").exists(), reason="the submodule is not checked out")
def test_the_submodule_speaks_the_same_contract():
    said = subprocess.run([sys.executable, str(district.GENERATOR / "scripts" / "district.py"), "--contract"], capture_output=True, text=True, check=True).stdout
    assert int(said) == district.CONTRACT


@pytest.mark.skipif(not (district.GENERATOR / "styles").exists(), reason="the submodule is not checked out")
def test_district_files_name_styles_that_exist():
    for p in (ROOT / "regions").glob("*/districts/*.json"):
        style = json.loads(p.read_text(encoding="utf-8")).get("style")
        if style:
            assert (p.parent / style if style.endswith(".json") else district.GENERATOR / "styles" / f"{style}.json").exists(), p


def test_airports_have_their_own_way_in(tmp_path, monkeypatch):
    import airport
    f = tmp_path / "a.json"
    f.write_text(json.dumps({"kind": "airport", "name": "a"}))
    got = []
    monkeypatch.setattr(airport, "main", got.append)
    monkeypatch.setattr(sys, "argv", ["district.py", "--ws", str(tmp_path), "--district", str(f), "--jobs", "3", "--zones", "z"])
    district.main()
    assert got[0][:4] == ["--ws", str(tmp_path), "--airport", str(f)] and got[0][-2:] == ["--jobs", "3"]


def test_a_building_is_known_by_its_cadastral_reference(tmp_path):
    p = tmp_path / "ws.gpkg"
    write(p, "osm_buildings", [shapely.box(0, 0, 20, 10), shapely.box(30, 0, 40, 10)], osm_id=["w1", "w2"], building=["apartments"] * 2,
          part_of=["", ""], cadastre_ref=["1234567VK4713S", ""], levels=[3.0, 3.0], height=[np.nan, np.nan])
    bs = {b["ref"]: b for b in district.read_buildings(p, BOX)}
    assert set(bs) == {"1234567VK4713S", "w2"}           # the OSM id only where the cadastre has none: it changes with the map
    assert bs["1234567VK4713S"]["osm_ids"] == ["w1"]


def test_roofs_seen_in_the_photo_go_along():
    row = {"height": 14.0, "roof_shape": "", "roof_material": "", "roof_kind": "clay_tile", "roof_rgb": "#906b4d", "roof_eave": 12.0, "roof_rise": 2.5}
    look = district.looks_of(row)
    assert look == {"height": 14.5, "roof_height": 2.5, "roof_cover": "clay_tile", "roof_rgb": "#906b4d", "roof_shape": "any"}
    assert district.looks_of({**row, "roof_shape": "gabled"})["roof_shape"] == "gabled"
    assert district.looks_of({**row, "roof_shape": "gabled", "roof_rise": 0.0})["roof_shape"] == "flat"     # a terrace, whatever the map says
    assert district.looks_of({**row, "roof_z": 660.0, "street_z": 645.0})["height"] == 15.5                 # measured: from the street


def test_the_database_is_the_first_by_name(tmp_path):
    (tmp_path / "db").mkdir()
    for name in ("b.gpkg", "a.gpkg", "c.gpkg"):
        (tmp_path / "db" / name).write_bytes(b"")
    assert district.database_of(tmp_path).name == "a.gpkg"
    with pytest.raises(SystemExit):
        district.database_of(tmp_path / "db")


# ---- which ground gets the detail ----
@pytest.fixture
def town(tmp_path):
    """a workspace 1.2 km wide with houses every 40 m, close together in its north-east corner; (workspace, metres -> lon/lat)"""
    import pyproj
    to = pyproj.Transformer.from_crs(25830, 4326, always_xy=True).transform
    lonlat = lambda g: shapely.geometry.mapping(shapely.transform(g, to, interleaved=False))
    x0, y0 = 440000, 4470000
    (tmp_path / "db").mkdir()
    homes = [shapely.box(x, y, x + 10, y + 10) for x in range(x0, x0 + 1200, 40) for y in range(y0, y0 + 1200, 40)]
    homes += [shapely.box(x, y, x + 10, y + 10) for x in range(x0 + 800, x0 + 1000, 20) for y in range(y0 + 810, y0 + 1000, 20)]
    write(tmp_path / "db" / "a.gpkg", "osm_buildings", homes, osm_id=[f"w{i}" for i in range(len(homes))], building=["yes"] * len(homes))
    (tmp_path / "manifest.json").write_text(json.dumps({"workspace": {"crs": "EPSG:25830"}}))

    def area(w):
        (tmp_path / "aoi.geojson").write_text(json.dumps({"features": [{"type": "Feature", "properties": {"role": "original"}, "geometry": lonlat(shapely.box(x0, y0, x0 + w, y0 + w))}]}))

    def zones(*zs, **defaults):
        p = tmp_path / "zones.geojson"
        p.write_text(json.dumps({"style_defaults": defaults, "features": [{"type": "Feature", "properties": q, "geometry": lonlat(shapely.box(x0 + a, y0 + b, x0 + c, y0 + d))} for (a, b, c, d), q in zs]}))
        found = district.districts_of(tmp_path, p)
        for f in found:
            if "area" in f:
                f["m2"] = metres(f["area"]).area
        return found
    metres = lambda g: shapely.transform(shapely.geometry.shape(g), pyproj.Transformer.from_crs(4326, 25830, always_xy=True).transform, interleaved=False)
    area(1200)
    return tmp_path, area, zones


def test_drawn_zones_are_detailed_unless_they_say_simple(town):
    _, _, zones = town
    a, b = zones(((0, 0, 200, 200), {"name": "Casco antiguo (centro)", "style": "urban"}), ((700, 700, 900, 900), {"style": "village"}))
    assert a["name"] == "casco_antiguo_centro" and a["m2"] == pytest.approx(40000, rel=0.01) and b["m2"] == pytest.approx(40000, rel=0.01)
    one, = zones(((0, 0, 200, 200), {"name": "x", "style": "urban"}), ((210, 0, 400, 200), {"name": "y", "style": "village"}))
    assert one["around"] == "urban" and a["around"] == "urban"                      # the style of the streets beyond the edge
    assert one["name"] == "x" and one["m2"] == pytest.approx(78000, rel=0.01)       # neighbours are built together
    one, = zones(((0, 0, 400, 400), {"name": "x", "style": "urban"}), ((0, 0, 400, 200), {"name": "y", "style": "village", "buildings": "simple"}))
    assert one["m2"] == pytest.approx(80000, rel=0.01)
    one, = zones(((1100, 1100, 1500, 1500), {"name": "x", "style": "urban"}))
    assert one["m2"] == pytest.approx(10000, rel=0.01)                              # only inside the area


def test_an_area_without_detailed_zones(town):
    ws, area, zones = town
    profile = ((0, 0, 1200, 1200), {"name": "m", "profile": "metropolis"})          # (says how the simple buildings look, no more)
    spot, = zones(profile)
    assert 880 < spot["center"][0] - 440000 < 920 and 880 < spot["center"][1] - 4470000 < 930 and spot["radius"] == district.MIDDLE_RADIUS
    assert zones(profile, buildings="simple") == []
    area(600)
    whole, = zones(profile)
    assert whole["m2"] == pytest.approx(360000, rel=0.01)
    assert [d["name"] for d in district.districts_of(ws)] == [whole["name"]]


def test_the_request_has_the_area(town):
    ws, _, zones = town
    spec = zones(((0, 0, 200, 100), {"name": "x", "style": "urban"}))[0]
    q = district.make_request(ws, spec, ws, ws, ws / "zones.geojson")
    assert q["center"] == [440100, 4470050] and q["radius"] == 112 and q["middle"] == 0 and q["zones"]
    assert shapely.Polygon(q["area"][0]["exterior"]).area == pytest.approx(20000, rel=0.01)


def test_a_place_where_helicopters_land_is_left_free(gpkg):
    pad, roof = shapely.box(100, 100, 120, 120), shapely.box(1, 1, 8, 8)
    write(gpkg, "helipads", [pad, roof], place=["ground", "roof"])
    write(gpkg, "helipad_areas", [pad.buffer(3)], drop=["trees"])
    write(gpkg, "osm_trees", [shapely.Point(110, 110), shapely.Point(122, 110), shapely.Point(140, 110)], osm_id=["1", "2", "3"])
    write(gpkg, "osm_street_furniture", [shapely.Point(110, 122), shapely.Point(110, 140)], osm_id=["4", "5"], kind=["amenity=bench"] * 2)
    assert [g.bounds for g in district.read_landmarks(gpkg, BOX)] == [pad.bounds]           # the house under the deck stays
    assert {n["id"] for n in district.read_streets(gpkg, BOX)[1]} == {"t3", "n5"}
    shapes = {b["ref"]: [p.get("roof_shape") for p in b["parts"]] for b in district.read_buildings(gpkg, BOX)}
    assert shapes["w2"] == ["flat", "flat"] and shapes["w3"] == [None]                       # no roof slopes up through a deck


def test_what_stands_on_the_ground_of_a_landmark_is_left_out(gpkg):
    assert district.read_landmarks(gpkg, BOX) == []         # a workspace without them
    write(gpkg, "landmarks", [shapely.box(19, 0, 31, 11), shapely.box(40, 0, 42, 2)], id=["gate", "hill"], drop=["buildings,trees", "trees"])
    write(gpkg, "osm_masts", [shapely.Point(5, 5), shapely.Point(8, 8)], kind=["chimney", "mast"], diameter=[3.0, 1.0], height=[40.0, 20.0])
    marks = district.read_landmarks(gpkg, BOX)
    assert len(marks) == 2 and marks[1].area > 3.14 * 1.5 ** 2
    assert {b["ref"] for b in district.read_buildings(gpkg, BOX, marks)} == {"w2"}          # without the church, which is the landmark
