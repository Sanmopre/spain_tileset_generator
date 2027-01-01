"""The sea floor up to the coast and the water's own colour (build step shore)."""
import json

import numpy as np
import pyproj
import rasterio
from rasterio.crs import CRS
import shapely
from PIL import Image
from rasterio.transform import Affine, from_origin

from fetch_core.build import shore
from fetch_core.build.plane import Plane
from fetch_core.build.shore import coast_profile, spread_over, without_bright


def test_the_floor_falls_slowly_off_a_beach_and_at_once_off_a_quay():
    away = np.array([1.0, 50.0, 100.0, 300.0])
    same = lambda v: np.full(4, v)
    floor = same(-4.0)
    beach = coast_profile(away, same(0.5), same(1.0), same(0.0), floor)
    assert 0.3 < beach[0] < 0.5 and abs(beach[1] + 1.0) < 0.05 and abs(beach[2] + 2.0) < 0.05 and beach[3] == -4.0
    rock = coast_profile(away, same(2.0), same(0.0), same(0.0), floor)
    assert rock[1] == -4.0 and rock[0] > -0.3
    assert (coast_profile(away, same(3.0), same(0.0), same(1.0), floor) == -4.0).all()


def test_boats_and_surf_are_not_the_waters_colour():
    rgb = np.empty((3, 120, 120), "float32")
    rgb[:] = np.array([40, 90, 100])[:, None, None]
    sea = np.ones((120, 120), bool)
    rgb[:, 50:55, 50:55] = 240
    clean = without_bright(rgb, sea, 3.0)
    assert np.abs(clean - np.array([40, 90, 100])[:, None, None]).max() < 1


def test_unknown_places_take_the_colours_around_them():
    rgb = np.zeros((3, 20, 20), "float32")
    known = np.zeros((20, 20), bool)
    known[:, :10] = True
    rgb[:, :, :10] = 80
    out = spread_over(rgb, known, np.ones((20, 20), bool), 1.0)
    assert np.abs(out - 80).max() < 1


class Workspace:
    """As much of a workspace as the step asks for: 600 m of beach, the sea in the north."""
    crs = "EPSG:25830"
    west, south = 440000.0, 4800000.0

    def __init__(self, root):
        self.root, self.manifest = root, {"build": {"ortho": {"built_at": "once"}}}
        (root / "norm").mkdir()

    def norm(self, *names):
        return self.root.joinpath("norm", *names)

    def raw(self, source):
        return self.root / "raw" / source

    def put(self, name, a, cell, **more):
        a = a if a.ndim == 3 else a[None]
        with rasterio.open(self.norm(name), "w", driver="GTiff", count=a.shape[0], height=a.shape[1], width=a.shape[2], dtype=a.dtype, crs=self.crs,
                           transform=from_origin(self.west, self.south + 600, cell, cell), **more) as ds:
            ds.write(a)

    def read(self, name):
        with rasterio.open(self.norm(name)) as ds:
            return ds.read()


def test_a_beach_gets_a_floor_wet_sand_and_the_colour_of_its_water(tmp_path, monkeypatch):
    ws = Workspace(tmp_path)
    w, s = ws.west, ws.south
    monkeypatch.setattr(shore, "load_sea", lambda ws: [shapely.box(w, s + 300, w + 600, s + 600)])
    lon, lat = pyproj.Transformer.from_crs(ws.crs, "EPSG:4326", always_xy=True).transform(w + 300, s + 300)
    crs = CRS.from_proj4(f"+proj=laea +lat_0={lat} +lon_0={lon} +datum=WGS84 +units=m")
    monkeypatch.setattr(shore, "plane_grid", lambda ws, cell, around=0.0: Plane(crs, Affine(cell, 0, -450, 0, -cell, 450), int(900 / cell), int(900 / cell), [lon, lat], [900.0, 900.0]))
    sea = np.arange(120) < 60       # rows of 5 m from the north
    ground = np.repeat(np.where(sea, -6.0, 1.5)[:, None], 120, axis=1).astype("float32")
    ground[60, 20] = -3.0           # a cell on the coastline, mixed of beach and sea: no pit may stay
    ws.put("dem_orthometric.tif", ground, 5.0, nodata=-9999.0)
    ws.put("dem_ellipsoidal.tif", ground + 50, 5.0, nodata=-9999.0)
    ws.put("landcover.tif", np.repeat(np.repeat(np.where(sea, 1, 10).astype("uint8")[:, None], 120, axis=1), 1, axis=0), 5.0)
    photo = np.empty((3, 1200, 1200), "uint8")
    photo[:, :600] = np.array([40, 95, 105])[:, None, None]
    photo[:, 600:] = np.array([205, 185, 150])[:, None, None]
    glitter = np.random.default_rng(1).integers(-30, 31, (600, 1200))           # one flat colour would be a map maker's fill
    photo[:, :600] = np.clip(photo[:, :600].astype(int) + glitter, 0, 255)
    ws.put("ortho.tif", photo, 0.5)
    ws.put("ortho_clean.tif", photo, 0.5)

    report = shore.run(ws, lambda _: None)
    assert report["sea"] and report["painted"] >= 1 and report["bared_ha"] > 2
    floor, ell = ws.read("dem_orthometric.tif")[0], ws.read("dem_ellipsoidal.tif")[0]
    assert (floor[sea][:, 60] <= 1.5).all() and -1.2 < floor[49, 60] < -0.8      # 50 m off the beach, 1 m deep
    assert np.abs(ell - floor - 50).max() < 0.01 and (floor[61:] == 1.5).all()
    assert floor[60, 20] > -0.5
    after = ws.read("ortho.tif").astype(int)
    assert ws.read("ortho_clean.tif")[0, 560, 600] > 130                       # the photo that the terrain wears, too
    assert after[0, 560, 600] > 130 and after[0, 50, 600] < 70                 # wet sand near the beach, water further out
    assert np.abs(after[:, 900, 600] - [205, 185, 150]).max() < 8
    said = json.loads(ws.norm("sea", "sea.json").read_text())
    assert said["foreshore"] and said["size_m"] == [900.0, 900.0]
    picture = np.asarray(Image.open(ws.norm("sea", "colours.png"))).astype(int)
    assert picture[80, 150, 3] == 255 and np.abs(picture[80, 150, :3] - [40, 95, 105]).max() < 6
    assert picture[299 - 5, 150, 3] == 0                                       # nothing is known inland

    # again, on its own work: the photo of the water is still the first one
    shore.run(ws, lambda _: None)
    again = np.asarray(Image.open(ws.norm("sea", "colours.png"))).astype(int)
    assert np.abs(again[140, 150, :3] - [40, 95, 105]).max() < 6


def test_a_flat_fill_in_the_photo_is_no_water():
    rgb = np.random.default_rng(2).integers(20, 40, (3, 200, 200)).astype("float32")
    rgb[:, :, 120:] = np.array([20, 43, 51])[:, None, None]
    fill = shore.painted_over(rgb, 4.0)
    assert fill[:, 125:].all() and not fill[:, :90].any()


def test_the_satellites_empty_sea_takes_the_colour_around_it():
    rgb = np.full((3, 400, 400), 60.0, "float32")
    rgb[:, :200, 200:] = np.nan
    out, seen = shore.satellite_sea(rgb, np.ones((400, 400), bool), 10.0)
    assert np.abs(out - 60).max() < 1 and not seen[100, 300] and seen[300, 300]


def test_without_sea_nothing_is_left(tmp_path, monkeypatch):
    ws = Workspace(tmp_path)
    monkeypatch.setattr(shore, "load_sea", lambda ws: [])
    ws.norm("sea").mkdir()
    assert shore.run(ws, lambda _: None) == {"sea": False} and not ws.norm("sea").exists()
