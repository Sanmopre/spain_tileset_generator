"""Declared crops (SIGPAC): what is kept of them, and that they count more than SIOSE."""
import asyncio
import json

import numpy as np
import pyogrio
import shapely
import shapely.ops
from pyproj import Transformer
from shapely.geometry import box, mapping

from spain_fetch.build import crops
from spain_fetch.fetchers import sigpac


def lonlat(g):
    to = Transformer.from_crs("EPSG:25830", "OGC:CRS84", always_xy=True)
    return shapely.ops.transform(to.transform, g)


class Pages:
    def __init__(self, pages):
        self.pages = pages

    async def get_bytes(self, url, params):
        k = int(url[-1]) if params is None else 0
        links = [{"rel": "next", "href": f"https://example.com/{k + 1}"}] if k + 1 < len(self.pages) else []
        return json.dumps({"type": "FeatureCollection", "features": self.pages[k], "links": links}).encode()


def feature(i, code, g):
    return {"type": "Feature", "id": i, "properties": {"parc_producto": code, "exp_num": "0123"}, "geometry": mapping(lonlat(g))}


class FakeWs:
    crs = "EPSG:25830"

    def __init__(self, root):
        self.root = root

    def p(self, *a):
        return self.root.joinpath(*a)


def test_codes_are_named_once():
    codes = [c for v in crops._DECLARED.values() for c in v]
    assert len(codes) == len(set(codes))
    assert crops.DECLARED[101] == ("olive", "") and crops.DECLARED[102] == ("vineyard", "") and crops.DECLARED[33] == ("arable", "sunflower")


def test_every_page_and_no_file_numbers(tmp_path, monkeypatch):
    x, y = 353000, 4162000
    class Ws(FakeWs):
        def raw(self, s): self.p("raw", s).mkdir(parents=True, exist_ok=True); return self.p("raw", s)
        def entry(self, p): return None
        def record_file(self, *a, **k): pass
        def set_vintage(self, *a): pass
    monkeypatch.setattr(sigpac, "aoi_bbox", lambda ws: [-4.7, 37.5, -4.6, 37.6])
    ws = Ws(tmp_path)
    http = Pages([[feature(1, 101, box(x, y, x + 100, y + 100))], [feature(2, 5, box(x + 100, y, x + 200, y + 100)), feature(3, 62, box(x, y - 100, x + 100, y))]])
    assert asyncio.run(sigpac.fetch(ws, http, lambda *_: None)) == {"downloaded": 1}
    text = (tmp_path / "raw/sigpac/declared_crops.geojson").read_text()
    assert "exp_num" not in text and len(json.loads(text)["features"]) == 3
    got = {f.ref: (f.crop, f.species, round(f.geom.area)) for f in crops.declared_fields(ws)}
    assert got == {"sigpac:1": ("olive", "", 10000), "sigpac:2": ("arable", "barley", 10000)}   # (pasture is left to SIOSE)


def test_declared_crops_count_more_than_siose(tmp_path, monkeypatch):
    x, y = 353000, 4162000
    (tmp_path / "raw/siose").mkdir(parents=True), (tmp_path / "raw/sigpac").mkdir()
    pyogrio.raw.write(tmp_path / "raw/siose/E353_N4162.gpkg", shapely.to_wkb([box(x, y, x + 200, y + 100), box(x, y + 200, x + 50, y + 250)]),
                      [np.array(v, dtype=object) for v in (["a", "b"], ["210", "233"])], ["local_id", "codiige"],
                      layer="landcover", geometry_type="Polygon", crs="EPSG:25830", driver="GPKG")
    feats = [{"id": 7, "properties": {"crop": 101}, "geometry": mapping(lonlat(box(x, y, x + 100, y + 100)))}]
    (tmp_path / "raw/sigpac/declared_crops.geojson").write_text(json.dumps({"features": feats}))
    monkeypatch.setattr(crops.crops, "osm_fields", lambda ws: [])
    got = {f.ref: (f.crop, round(f.geom.area, -2)) for f in crops.fields(FakeWs(tmp_path), lambda *_: None)}
    assert got == {"sigpac:7": ("olive", 10000), "siose:a": ("arable", 10000), "siose:b": ("vineyard", 2500)}
