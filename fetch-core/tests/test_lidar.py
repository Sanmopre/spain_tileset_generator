"""Build step lidar on an invented cloud whose every height is known."""
import json

import numpy as np
import pyogrio
import pyogrio.raw as R
import pytest
import rasterio
import shapely

pytest.importorskip("laspy")
pytest.importorskip("scipy")
from fetch_core.build import lidar
from fetch_core.build.osm import write_layer
from fetch_core.build.rasters import workspace_grid, write_array_cog
from fetch_core.workspace import Workspace

CRS = "EPSG:25830"
X, Y = 440600.0, 4473100.0            # south-west corner of the 200 x 200 m with points
GEOID = 52.0


def ground(x, y):
    """5 % up to the east, and a bank of 3 m that a 5 m model smooths away"""
    return 600 + .05 * (x - X) + 3.0 * (y - Y > 150)


# name: (x, y, width, depth, eaves above the ground at its middle, rise of the roof, shape)
HOUSES = {"flat": (20, 20, 20, 14, 12.0, 0.0, "flat"), "gabled": (60, 20, 24, 10, 7.0, 2.5, "gabled"), "hipped": (110, 20, 22, 14, 9.0, 3.0, "hipped"),
          "skillion": (150, 20, 18, 9, 5.0, 2.6, "skillion"), "gone": (20, 60, 12, 12, 0.0, 0.0, "")}
TREES = [(40, 100, 9.0, 3.0), (60, 100, 14.0, 4.0), (72, 118, 6.0, 1.8), (120, 100, 18.0, 5.0)]     # x, y, height, radius
DECK = 618.0                          # a bridge along y = 180, from x = 20 to 180


def roof(kind, w, d, rise, u, v):
    """height over the eaves at u, v from the middle"""
    a, b = d / 2 - np.abs(v), w / 2 - np.abs(u)
    s = rise / (d / 2)
    return {"flat": 0 * u, "gabled": a * s, "hipped": np.minimum(a, b) * s, "skillion": (v + d / 2) * rise / d, "": 0 * u}[kind]


def cloud(rng, offset=0.0):
    n = 200 * 200 * 5
    x, y = rng.uniform(0, 200, n), rng.uniform(0, 200, n)
    z = ground(x + X, y + Y); c = np.full(n, 2, np.uint8)
    for ox, oy, w, d, eave, rise, kind in HOUSES.values():
        k = (x > ox) & (x < ox + w) & (y > oy) & (y < oy + d)
        if kind:
            z[k] = ground(ox + w / 2 + X, oy + d / 2 + Y) + eave + roof(kind, w, d, rise, x[k] - ox - w / 2, y[k] - oy - d / 2); c[k] = 6
    k = (np.abs(y - 180) < 4) & (x > 20) & (x < 180)
    z[k] = DECK + .01 * (x[k] - 20); c[k] = 17
    for tx, ty, h, r in TREES:
        q = np.hypot(x - tx, y - ty); k = q < r
        z[k] = ground(tx + X, ty + Y) + h - .45 * h * (q[k] / r) ** 2; c[k] = 5
    return x + X, y + Y, z + rng.normal(0, .04, n) + offset, c


def make(tmp_path, offset=0.0):
    import laspy
    ws = Workspace(tmp_path / "w")
    ws._manifest = {"workspace": {"crs": CRS, "chunk_size_m": 2500}, "chunks": ["E440000_N4472500"], "files": {}, "failures": {}, "build": {}, "attribution": []}
    for d in ("raw/lidar", "norm", "db"):
        ws.p(d).mkdir(parents=True)
    ws.save()
    las = laspy.create(point_format=6, file_version="1.4")
    las.header.scales, las.header.offsets = [.01] * 3, [X, Y, 0]
    las.x, las.y, las.z, las.classification = cloud(np.random.default_rng(3), offset)
    las.write(ws.p("raw", "lidar", "invented.laz"))
    # the elevation model of the map: 5 m cells, without the bank
    tr, w, h, _ = workspace_grid(ws, 5.0)
    xs = tr.c + (np.arange(w) + .5) * 5
    dem = np.repeat((600 + .05 * (xs - X))[None], h, 0).astype("float32")
    for k, up in (("orthometric", 0), ("ellipsoidal", GEOID)):
        write_array_cog(dem + np.float32(up), ws.norm(f"dem_{k}.tif"), tr, CRS, nodata=-9999.0)
    n = len(HOUSES)
    write_layer(ws.db_path, "osm_buildings", [shapely.to_wkb(shapely.box(X + a, Y + b, X + a + c, Y + b + d)) for a, b, c, d, *_ in HOUSES.values()],
                {"osm_id": np.array(list(HOUSES), object), "building": np.array(["yes"] * n, object), "height": np.array([25.0] + [np.nan] * (n - 1)),
                 "levels": np.array([4.0, 9.0, np.nan, np.nan, 2.0]), "roof_shape": np.array([""] * n, object), "roof_height": np.full(n, np.nan)}, "MultiPolygon", CRS)
    # one mapped tree 1.5 m from its crown, one that is not there, one beyond the points
    write_layer(ws.db_path, "osm_trees", [shapely.to_wkb(shapely.Point(X + a, Y + b)) for a, b in ((41.5, 100), (90, 60), (900, 900))],
                {"osm_id": np.array(["n1", "n2", "n3"], object), "leaf_type": np.array(["broadleaved", "", ""], object),
                 "species": np.array(["Platanus", "", ""], object), "height": np.full(3, np.nan)}, "Point", CRS)
    L = shapely.LineString([(X + 20, Y + 180), (X + 180, Y + 180)])
    write_layer(ws.db_path, "road_segments", [shapely.to_wkb(L)], {"road": np.array(["r1"], object), "bridge": np.array(["yes"], object), "width": np.array([7.0]),
                "lift0": np.array([0.0]), "lift1": np.array([0.0])}, "LineString", CRS)
    return ws


def table(ws, layer):
    meta, _, wkb, data = R.read(ws.db_path, layer=layer)
    return shapely.from_wkb(wkb), {f: data[i] for i, f in enumerate(meta["fields"])}


@pytest.fixture(scope="module")
def built(tmp_path_factory):
    ws = make(tmp_path_factory.mktemp("lidar"))
    return ws, lidar.run(ws, lambda *_: None)


def test_buildings(built):
    ws, rep = built
    _, b = table(ws, "osm_buildings")
    at = {k: i for i, k in enumerate(b["osm_id"])}
    for name, (_, _, _, _, eave, rise, kind) in HOUSES.items():
        i = at[name]
        if not kind:
            assert b["height_source"][i] == "" and np.isnan(b["height"][i]) and b["levels"][i] == 2
            continue
        assert b["roof_shape"][i] == kind, name
        assert b["height"][i] == pytest.approx(eave + rise, abs=.35), name
        assert b["roof_height"][i] == pytest.approx(rise, abs=.6), name
    assert b["map_height"][at["flat"]] == 25 and b["levels"][at["flat"]] == 4       # the mapped floors fit the measured height
    assert b["levels"][at["gabled"]] == 2                                          # nine floors in 7 m do not
    assert rep["buildings_measured"] == 4


def test_ground(built):
    ws, _ = built
    with rasterio.open(ws.norm("dem_orthometric.tif")) as o, rasterio.open(ws.norm("dem_ellipsoidal.tif")) as e:
        assert o.res == (1.0, 1.0)
        for x, y in ((100, 60), (100, 148), (100, 153), (30, 27)):                 # both sides of the bank, and under a house
            z = next(o.sample([(X + x, Y + y)]))[0]
            assert z == pytest.approx(ground(X + x, Y + y), abs=.25)
            assert next(e.sample([(X + x, Y + y)]))[0] - z == pytest.approx(GEOID, abs=.01)
        assert next(o.sample([(X + 100, Y + 1000)]))[0] == pytest.approx(605, abs=.05)   # the old model, far from the points


def test_trees(built):
    ws, rep = built
    g, t = table(ws, "osm_trees")
    lone = {(tx, ty): (h, r) for tx, ty, h, r in TREES}
    seen = [(p.x - X, p.y - Y, h, d, s) for p, h, d, s in zip(g, t["height"], t["crown_diameter"], t["source"]) if "lidar" in s]
    assert len(seen) == len(TREES)
    for x, y, h, d, _ in seen:
        (tx, ty), (H, r) = min(lone.items(), key=lambda k: np.hypot(k[0][0] - x, k[0][1] - y))
        assert np.hypot(tx - x, ty - y) < 1.8 and h == pytest.approx(H, abs=.6) and d == pytest.approx(2 * r, rel=.25)
    assert rep["trees"] == {"lidar": 3, "map": 1, "map+lidar": 1, "map, no crown seen": 1}
    assert t["species"][list(t["source"]).index("map+lidar")] == "Platanus"


def test_bridge(built):
    ws, _ = built
    assert lidar.run_streets(ws, lambda *_: None)["measured"] == 1
    _, r = table(ws, "road_segments")
    for k, x in (("lift0", 20), ("lift1", 180)):
        assert r[k][0] + ground(X + x, Y + 180) == pytest.approx(DECK + .01 * (x - 20), abs=.25)


def test_again_is_the_same(built):
    ws, rep = built
    before = [table(ws, k) for k in ("osm_buildings", "osm_trees")]
    again = lidar.run(ws, lambda *_: None)
    assert {k: again[k] for k in ("trees", "roof_shapes", "height_change_m")} == {k: rep[k] for k in ("trees", "roof_shapes", "height_change_m")}
    for (_, a), layer in zip(before, ("osm_buildings", "osm_trees")):
        b = table(ws, layer)[1]
        assert list(a) == list(b)
        for k in a:
            np.testing.assert_array_equal(a[k], b[k])


def test_other_height_system_is_refused(tmp_path):
    with pytest.raises(RuntimeError, match="sea level"):
        lidar.run(make(tmp_path, offset=GEOID), lambda *_: None)


def test_without_files_nothing_changes(tmp_path):
    ws = make(tmp_path)
    ws.p("raw", "lidar", "invented.laz").unlink()
    assert "skipped" in lidar.run(ws, lambda *_: None)
    assert "height_source" not in table(ws, "osm_buildings")[1]


# ---- without a cloud: grids of the ground, of buildings and of plants
def grid(ws, layer, cell, f):
    n = int(2500 / cell)
    x, y = 440000 + (np.arange(n) + .5) * cell, 4472500 + 2500 - (np.arange(n) + .5) * cell
    gx, gy = np.meshgrid(x, y)
    p = ws.p("raw", "lidar_grids"); p.mkdir(parents=True, exist_ok=True)
    with rasterio.open(p / f"{layer}_E440000_N4472500.tif", "w", driver="GTiff", width=n, height=n, count=1, dtype="float32", crs=CRS,
                       transform=rasterio.transform.Affine(cell, 0, 440000, 0, -cell, 4475000), nodata=float("nan")) as ds:
        ds.write(f(gx, gy).astype("float32"), 1)


@pytest.fixture(scope="module")
def coarse(tmp_path_factory):
    ws = make(tmp_path_factory.mktemp("grids"))
    ws.p("raw", "lidar", "invented.laz").unlink()
    write_layer(ws.db_path, "osm_roads", [shapely.to_wkb(shapely.LineString([(X + 20, Y + 180), (X + 180, Y + 180)]))],
                {"osm_id": np.array(["w1"], object), "bridge": np.array(["yes"], object)}, "LineString", CRS)
    deck = lambda x, y: (x > X + 20) & (x < X + 180) & (abs(y - Y - 180) < 5)
    grid(ws, "ground", 2.0, lambda x, y: np.where(deck(x, y), 612, 600 + .05 * (x - X) + .4))
    a, b, c, d = HOUSES["gabled"][:4]
    house = lambda x, y: (x > X + a) & (x < X + a + c) & (y > Y + b) & (y < Y + b + d)
    grid(ws, "buildings", 2.5, lambda x, y: np.where(house(x, y), 9.0, 0))
    grid(ws, "plants", 2.5, lambda x, y: np.where(np.hypot(x - X - 41, y - Y - 100) < 4, 11.0, 0) + np.where((x > X + 500) & (x < X + 900) & (y > Y + 500) & (y < Y + 900), 15.0, 0))
    return ws, lidar.run(ws, lambda *_: None)


def test_grids_give_heights_but_no_roof_shapes(coarse):
    ws, rep = coarse
    _, b = table(ws, "osm_buildings")
    at = {k: i for i, k in enumerate(b["osm_id"])}
    i = at["gabled"]
    assert b["height"][i] == 9 and b["height_source"][i] == "lidar" and not b["roof_shape"][i] and np.isnan(b["roof_height"][i])
    assert b["height"][at["flat"]] == 25 and b["height_source"][at["flat"]] == "map"       # a mapped height stays
    assert rep["buildings_measured"] == 1 and rep["mapped_heights_kept"] == 1


def test_grids_trees(coarse):
    ws, rep = coarse
    g, t = table(ws, "osm_trees")
    assert rep["trees"] == {"map+lidar": 1, "map, no crown seen": 2}                # the wood stays with the canopy map
    assert t["height"][list(t["source"]).index("map+lidar")] == pytest.approx(11, abs=.3)
    with rasterio.open(ws.norm("lidar_cover.tif")) as c:
        assert next(c.sample([(X + 700, Y + 700)]))[0] == 0 and next(c.sample([(X + 100, Y + 100)]))[0] == 1


def test_grids_ground_goes_under_the_bridge_and_the_deck_over_it(coarse):
    ws, _ = coarse
    with rasterio.open(ws.norm("dem_orthometric.tif")) as o:
        assert next(o.sample([(X + 100, Y + 180)]))[0] == pytest.approx(605, abs=.5)
        assert next(o.sample([(X + 100, Y + 60)]))[0] == pytest.approx(605.4, abs=.1)
    assert lidar.run_streets(ws, lambda *_: None)["measured"] == 1
    _, r = table(ws, "road_segments")
    from fetch_core.build.roadnet import ground_of
    z = ground_of(ws)(np.array([[X + 180, Y + 180]]))[0]
    assert r["lift1"][0] + z == pytest.approx(612, abs=.6)


def test_the_floor_of_the_sea_stays(tmp_path):
    ws = make(tmp_path)
    ws.p("raw", "lidar", "invented.laz").unlink()
    tr, w, h, _ = workspace_grid(ws, 5.0)
    xs = tr.c + (np.arange(w) + .5) * 5
    dem = np.repeat(np.where(xs < 440600, 2.0, -6.0)[None], h, 0).astype("float32")      # three quarters of it are sea
    for k, up in (("orthometric", 0), ("ellipsoidal", GEOID)):
        write_array_cog(dem + np.float32(up), ws.norm(f"dem_{k}.tif"), tr, CRS, nodata=-9999.0)
    grid(ws, "ground", 2.0, lambda x, y: np.where(x < 440600, 2.4, 0.0))
    for layer in ("buildings", "plants"):
        grid(ws, layer, 2.5, lambda x, y: x * 0)
    lidar.run(ws, lambda *_: None)
    with rasterio.open(ws.norm("dem_orthometric.tif")) as o:
        at = lambda x: float(next(o.sample([(x, 4473700)]))[0])
        assert at(440300) == pytest.approx(2.4, abs=.1) and at(440700) == pytest.approx(-6, abs=.1) and at(441500) == -6


def test_no_trunk_on_the_road():
    road = shapely.LineString([(0, 0), (100, 0)]).buffer(4, cap_style="flat")
    at = np.array([shapely.Point(*p) for p in ((10, 3), (30, 2), (50, 3), (50, 4.6), (70, 9))], object)
    new, moved = lidar.off_the_road(at, road, np.array([shapely.box(20, 4, 40, 12)], object))
    assert moved == 1 and new[0].distance(road) == pytest.approx(.6, abs=.01)
    assert new[1] is None and new[2] is None            # a house there, another tree there
    assert new[3] is at[3] and new[4] is at[4]


def test_no_trees_in_the_sea():
    trees = [(5.0, 5.0, None, 7.0, 3.0, "lidar"), (15.0, 5.0, None, 7.0, 3.0, "lidar"), (15.0, 6.0, 0, 7.0, 3.0, "map")]
    assert lidar.ashore(trees, [shapely.box(10, 0, 20, 20)]) == [trees[0], trees[2]] and lidar.ashore(trees, []) == trees


def test_half_metre_grids_do_as_well_as_points(tmp_path):
    """the ground and the surface as the IGN gives them (MDT50cm, MDS50cm), instead of points"""
    ws = make(tmp_path)
    ws.p("raw", "lidar", "invented.laz").unlink()
    c = (np.arange(400) + .5) * .5
    x, y = np.meshgrid(c, 200 - c)
    low = ground(x + X, y + Y)
    top = low.copy()
    for ox, oy, w, d, eave, rise, kind in HOUSES.values():
        k = (x > ox) & (x < ox + w) & (y > oy) & (y < oy + d)
        if kind:
            top[k] = ground(ox + w / 2 + X, oy + d / 2 + Y) + eave + roof(kind, w, d, rise, x[k] - ox - w / 2, y[k] - oy - d / 2)
    for tx, ty, h, r in TREES:
        q = np.hypot(x - tx, y - ty); k = q < r
        top[k] = ground(tx + X, ty + Y) + h - .45 * h * (q[k] / r) ** 2
    for name, a in (("MDT50cm-invented", low), ("MDS50cm-invented", top)):
        write_array_cog(a.astype("float32"), ws.p("raw", "lidar", f"{name}.tif"), rasterio.transform.Affine(.5, 0, X, 0, -.5, Y + 200), CRS, nodata=-9999.0)
    report = lidar.run(ws, lambda *_: None)
    assert report["blocks_from_points"] and report["buildings_measured"] == 4
    _, cols = table(ws, "osm_buildings")
    assert [str(v) for v in cols["roof_shape"][:4]] == ["flat", "gabled", "hipped", "skillion"]
    for k, (_, _, _, _, eave, rise, _) in enumerate(list(HOUSES.values())[:4]):
        assert float(cols["height"][k]) == pytest.approx(eave + rise, abs=.5)
    with rasterio.open(ws.norm("dem_orthometric.tif")) as ds:
        v = next(ds.sample([(X + 100, Y + 170)]))[0]
    assert v == pytest.approx(ground(X + 100, Y + 170), abs=.1)      # the bank that the old model does not have
