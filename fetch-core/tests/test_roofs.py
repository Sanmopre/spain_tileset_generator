"""Build step roofs: slopes over outlines, and the cover and colour of roofs in an invented photo."""
import numpy as np
import pyogrio.raw as R
import pytest
import rasterio
import shapely

pytest.importorskip("scipy")
from fetch_core.build import roof_photo, roofs
from fetch_core.build.osm import write_layer
from fetch_core.workspace import Workspace

CRS = "EPSG:25830"
X, Y = 440600.0, 4473100.0
CLAY, GREY, RED, STREET = (170, 125, 98), (165, 165, 163), (165, 92, 86), (128, 127, 126)
# name: (outline, colour in the photo, columns of the map)
L = shapely.Polygon([(60, 10), (90, 10), (90, 20), (72, 20), (72, 40), (60, 40)])
HOUSES = {"tiles": (shapely.box(10, 10, 30, 22), CLAY, {}), "ell": (L, CLAY, {}), "flat": (shapely.box(10, 50, 34, 70), GREY, {}),
          "terrace": (shapely.box(50, 50, 74, 70), RED, {}), "row_a": (shapely.box(100, 50, 110, 62), CLAY, {}), "row_b": (shapely.box(110, 50, 120, 62), CLAY, {}),
          "under_a_pad": (shapely.box(70, 90, 90, 110), CLAY, {}), "mapped_flat": (shapely.box(100, 90, 120, 110), CLAY, {"roof_shape": "flat"}), "yard": (shapely.box(20, 90, 60, 120) - shapely.box(32, 100, 48, 110), CLAY, {})}


@pytest.fixture(scope="module")
def town(tmp_path_factory):
    ws = Workspace(tmp_path_factory.mktemp("roofs") / "w")
    ws._manifest = {"workspace": {"crs": CRS, "chunk_size_m": 2500}, "chunks": ["E440000_N4472500"], "files": {}, "failures": {}, "build": {}, "attribution": []}
    for d in ("raw/pnoa", "norm", "db"):
        ws.p(d).mkdir(parents=True)
    ws.save()
    rng = np.random.default_rng(4)
    px = .25
    n = int(150 / px)
    x, y = np.meshgrid((np.arange(n) + .5) * px, 150 - (np.arange(n) + .5) * px)
    im = np.repeat(np.array(STREET, float)[:, None, None], n, 1).repeat(n, 2)
    for g, c, _ in HOUSES.values():
        im[:, shapely.contains_xy(g, x, y)] = np.array(c, float)[:, None]
    im[:, shapely.contains_xy(shapely.box(14, 54, 24, 64), x, y)] = np.array(RED, float)[:, None]       # a terrace on the flat roof
    im = np.clip(im + rng.normal(0, 3, im.shape), 1, 255).astype("uint8")
    with rasterio.open(ws.p("raw", "pnoa", "E440000_N4472500.tif"), "w", driver="GTiff", width=n, height=n, count=3, dtype="uint8", crs=CRS,
                       transform=rasterio.transform.Affine(px, 0, X, 0, -px, Y + 150)) as d:
        d.write(im)
    k = len(HOUSES)
    write_layer(ws.db_path, "osm_buildings", [shapely.to_wkb(shapely.transform(g, lambda v: v + (X, Y))) for g, _, _ in HOUSES.values()],
                {"osm_id": np.array(list(HOUSES), object), "building": np.array(["yes"] * k, object), "height": np.full(k, 9.0), "levels": np.full(k, np.nan),
                 "roof_shape": np.array([q.get("roof_shape", "") for *_, q in HOUSES.values()], object), "roof_height": np.full(k, np.nan), "ground_mean": np.full(k, 650.0)},
                "MultiPolygon", CRS)
    write_layer(ws.db_path, "osm_helipads", [shapely.to_wkb(shapely.Point(X + 80, Y + 100)), shapely.to_wkb(shapely.Point(X + 20, Y + 16))], {"roof": np.array([1, 0])}, "Unknown", CRS)
    report = roofs.run(ws, lambda *_: None)
    read = lambda layer: (lambda m, _, w, d: (shapely.from_wkb(w), {f: d[i] for i, f in enumerate(m["fields"])}))(*R.read(ws.db_path, layer=layer))
    return ws, report, read("osm_buildings"), read("roof_faces")


def of(town, name):
    _, _, (_, b), (g, f) = town
    i = list(b["osm_id"]).index(name)
    k = f["osm_id"] == name
    return {q: b[q][i] for q in b}, g[k], f["role"][k], f["kind"][k]


def test_covers(town):
    kinds = {n: of(town, n)[0]["roof_kind"] for n in HOUSES}
    assert kinds["tiles"] == kinds["ell"] == kinds["row_a"] == kinds["yard"] == "clay_tile"
    assert kinds["flat"] in ("concrete", "gravel") and kinds["terrace"] == "red_terrace"
    assert kinds["mapped_flat"] != "clay_tile"                                   # tiles do not hold on a flat roof


def test_slopes_only_where_there_are_tiles(town):
    rise = {n: float(of(town, n)[0]["roof_rise"]) for n in HOUSES}
    assert all(rise[n] > 1 for n in ("tiles", "ell", "row_a", "row_b", "yard")) and rise["flat"] == rise["terrace"] == rise["mapped_flat"] == rise["under_a_pad"] == 0
    for n in HOUSES:
        b = of(town, n)[0]
        assert float(b["roof_eave"]) == pytest.approx(9.0 - rise[n], abs=.02)     # the height of the map is that of the ridge


@pytest.mark.parametrize("name", ["tiles", "ell", "row_a", "yard"])
def test_the_faces_cover_the_outline_and_close(town, name):
    _, g, role, _ = of(town, name)
    solid = [q for q, r in zip(g, role) if r == "slope" or r == "flat"]
    whole = shapely.transform(HOUSES[name][0], lambda v: v + (X, Y))
    flat = shapely.union_all([shapely.force_2d(q) for q in solid])
    assert flat.buffer(.02).contains(whole) and sum(q.area for q in solid) == pytest.approx(flat.area, rel=.01)     # no holes, nothing twice
    z = np.concatenate([shapely.get_coordinates(q, include_z=True)[:, 2] for q in solid])
    assert -.5 < z.min() < 0 < 1 < z.max() < 5                                    # the eaves hang below the top of the walls


def test_the_wall_between_two_houses_has_no_eaves(town):
    _, g, role, _ = of(town, "row_a")
    beyond = [q for q, r in zip(g, role) if r in ("slope", "under")]
    assert max(shapely.bounds(q)[2] for q in beyond) < X + 110 + .02              # nothing hangs over the neighbour
    assert "gable" in role


def test_a_patch_of_another_colour(town):
    _, g, _, kind = of(town, "flat")
    red = [q.area for q, k in zip(g, kind) if k == "red_terrace"]
    assert sum(red) == pytest.approx(100, rel=.15)


def test_again_is_the_same(town):
    ws, report, *_ = town
    assert {k: v for k, v in roofs.run(ws, lambda *_: None).items()} == report


def test_kinds():
    assert roof_photo.kind_of((175, 137, 110)) == "clay_tile" and roof_photo.kind_of((160, 144, 131)) == "clay_tile"   # Madrid; Seville, through haze
    assert roof_photo.kind_of((165, 124, 120)) == "red_terrace" and roof_photo.kind_of((235, 235, 232)) == "white"
    assert roof_photo.kind_of((70, 72, 76)) == "slate"
