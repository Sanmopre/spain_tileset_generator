import json

import numpy as np
import pyogrio.raw
import pytest
import rasterio
import shapely
from rasterio.transform import from_origin
from shapely.geometry import box, mapping

from fetch_core.build import around as A
from fetch_core.fetchers import around as F
from fetch_core.workspace import Workspace

pa = pytest.importorskip("pyarrow")
LON, LAT = -3.80, 40.70
M = 1 / 111320.0


def test_floors_come_from_neighbours_of_the_same_size():
    xy = np.array([[0, 0], [10, 0], [20, 0], [30, 0], [15, 5], [15, 9], [5000, 0]], float)
    floors = np.array([4, 4, 5, 1, np.nan, np.nan, np.nan])
    area = np.array([200, 210, 190, 20, 205, 5000, 200], float)
    out = A.floors_of_neighbours(xy, floors, area)
    assert out[4] == 4                                              # not the shed's one floor
    assert np.isnan(out[5]) and np.isnan(out[6])                    # a hall, and one that stands alone
    assert (out[:4] == floors[:4]).all()


def test_the_canopy_map_is_asked_for_the_right_place():
    x, y = F.mercator(180.0, 0.0)
    assert abs(x - 20037508.34) < 1 and abs(y) < 1e-6
    assert F.quadkeys_for(-3.9, 40.6, -3.8, 40.7) and len(F.quadkeys_for(-4.2, 40.47, -3.52, 40.99)) == 6


@pytest.fixture
def ws(tmp_path):
    import pyarrow.parquet as pq
    w = Workspace(tmp_path / "ws")
    own = box(LON, LAT, LON + .012, LAT + .009)                     # about 1 km x 1 km
    for d in ("raw/around", "norm/horizon"):
        w.p(d).mkdir(parents=True)
    w.p("aoi.geojson").write_text(json.dumps({"type": "FeatureCollection", "features": [
        {"type": "Feature", "properties": {"role": "buffered"}, "geometry": mapping(own)}]}))
    w.p("classes.json").write_text("{}")
    w._manifest = {"schema_version": "2.0.0", "workspace": {"crs": "EPSG:25830", "around_m": 4000.0}, "files": {}, "failures": {}, "build": {}, "attribution": []}
    step, n = .001, 160
    grid = from_origin(LON - .07, LAT + .08, step, step)

    def tif(name, a, t=grid, crs="EPSG:4326", nodata=None):
        with rasterio.open(w.p(name), "w", driver="GTiff", count=1, height=a.shape[0], width=a.shape[1], dtype=a.dtype, transform=t, crs=crs, nodata=nodata) as d:
            d.write(a, 1)
    tif("norm/horizon/0_height.tif", np.full((n, n), 900.0, "float32"))
    tif("norm/horizon/0_classes.tif", np.full((n, n), 5, "uint8"))
    water = np.zeros((n, n), "uint8")
    water[:, :30] = 2                                               # a lake in the west
    tif("norm/horizon/0_water.tif", water)
    x, y = F.mercator(LON - .07, LAT + .08)
    tif("raw/around/canopy.tif", np.full((5000, 5000), 9, "uint8"), from_origin(x, y, 5, 5), "EPSG:3857", 255)

    def house(east, north, side, **more):
        g = box(LON + east * M * 1.32, LAT + north * M, LON + (east + side) * M * 1.32, LAT + (north + side) * M)
        g = g if north != 80 else g.difference(box(*g.bounds[:2], g.centroid.x, g.centroid.y))       # one is L-shaped
        return {"id": f"{east}-{north}", "geometry": shapely.to_wkb(g), "height": None, "num_floors": None, "class": None, "subtype": None,
                "roof_shape": None, "is_underground": None, "names": None, **more}
    rows = [house(100, 100, 12, height=7.0), house(-500, 0, 12, height=7.0, names={"primary": "Casa"}), house(-500, 40, 12, num_floors=3), house(-500, 80, 13, num_floors=3),
            house(-500, 120, 12), house(-500, 160, 12, is_underground=True), house(-500, 200, 2), house(-9000, 0, 12)]
    pq.write_table(pa.Table.from_pylist(rows, schema=pa.schema([("id", pa.string()), ("geometry", pa.binary()), ("height", pa.float64()), ("num_floors", pa.int32()), ("class", pa.string()),
                                                               ("subtype", pa.string()), ("roof_shape", pa.string()), ("is_underground", pa.bool_()), ("names", pa.struct([("primary", pa.string())]))])),
                   w.p("raw/around/building.parquet"))
    return w


def test_a_workspace_of_its_own_for_what_is_around(ws):
    report = A.run(ws, lambda *_: None, lambda lon, lat, h, town: (np.full(lon.shape, 11, "uint8"), {"11": {"name": "pine"}}))
    assert report["buildings"] == 4 and report["reach_m"] == 4000    # not the area's own, nor cellars, kennels and what is farther
    for f in report["outputs"]:
        assert ws.p(f).exists(), f
    _, _, _, (height, levels, ground) = pyogrio.raw.read(ws.p("norm/around/db/ws_around.gpkg"), layer="osm_buildings", columns=["height", "levels", "ground_min"])
    assert np.allclose(ground, 900 - A.SUNK_M) and np.allclose(height[np.isfinite(height)], 7 + A.SUNK_M)
    assert np.isfinite(levels).sum() == 4                            # the last one has those of its neighbours
    features = {f["properties"]["role"]: shapely.geometry.shape(f["geometry"]) for f in json.loads(ws.p("norm/around/aoi.geojson").read_text())["features"]}
    middle = shapely.Point(LON + .006, LAT + .0045)
    assert features["near"].within(features["buffered"].buffer(1e-9)) and not features["buffered"].contains(middle)
    with rasterio.open(ws.p("norm/around/norm/forest.tif")) as s:
        canopy, kinds = s.read(1), s.read(2)
        from pyproj import Transformer
        at = lambda lon, lat: canopy[s.index(*Transformer.from_crs("EPSG:4326", s.crs, always_xy=True).transform(lon, lat))]
        assert at(LON + .03, LAT) == 9 and at(LON - .045, LAT) == 0 and at(LON - 494 * M * 1.32, LAT + 6 * M) == 0     # land, lake, roof
        assert (kinds == 11).all()
    sub = json.loads(ws.p("norm/around/manifest.json").read_text())
    assert sub["build"]["forest"]["species_groups"] == {"11": {"name": "pine"}} and any("Canopy" in a for a in ws.manifest["attribution"])


def test_nothing_around(ws):
    ws.manifest["workspace"]["around_m"] = 0
    assert A.run(ws, lambda *_: None)["buildings"] == 0 and not ws.p("norm/around").exists()
