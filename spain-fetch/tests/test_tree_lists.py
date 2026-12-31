"""The forest map's stands and the trees that Madrid has counted: what the fetchers keep, and how the counted trees join those of the map."""
import asyncio
import json

import numpy as np
import pytest
import shapely

from fetch_core.build import lidar, osm
from spain_fetch.fetchers import city_trees, mfe

BBOX = [-3.70, 40.40, -3.67, 40.43]
TABLE = """﻿ASSETNUM;NUM_PARQUE;NUM_DISTRITO;NBRE_DISTRITO;NUM_BARRIO;NBRE_BARRIO;X;Y;CODIGO_ESPECIE;ESPECIE;PERIMETRO;ALTURA_TOTAL
1;;03;RETIRO;031;X;441900.000;4474000.500;PPI;PINUS PINEA;118;14,5
2;;03;RETIRO;031;X;441910.000;4474000.500;PCP;PRUNUS CERASIFERA  SUBSP. PISSARDII;;
3;;03;RETIRO;031;X;441920.000;4474000.500;XX;SIN ESPECIE;0;0
4;;15;LINEAL;152;X;446828.300;4480049.950;PPI;PINUS PINEA;18;4
5;;15;LINEAL;152;X;;;PPI;PINUS PINEA;18;4
"""


class Ws:
    crs = "EPSG:25830"

    def __init__(self, root): self.root, self.manifest, self.failed = root, {}, []
    def p(self, *a): return self.root.joinpath(*a)
    def raw(self, s): self.p("raw", s).mkdir(parents=True, exist_ok=True); return self.p("raw", s)
    def entry(self, p): return None
    def record_file(self, *a, **k): pass
    def record_failure(self, *a, **k): self.failed.append(a)
    def set_vintage(self, *a): pass


class Http:
    def __init__(self, pages=(), table=""): self.pages, self.table, self.asked = list(pages), table, []

    async def get_bytes(self, url, params=None):
        self.asked.append(params)
        return json.dumps({"features": self.pages.pop(0)}).encode()

    async def download(self, url, dest):
        dest.write_text(self.table, encoding="utf-8")
        return dest


def stand(i, sp1):
    g = {"type": "Polygon", "coordinates": [[[-3.69, 40.41], [-3.68, 40.41], [-3.68, 40.42], [-3.69, 40.41]]]}
    return {"type": "Feature", "geometry": g, "properties": {"id_ff21": i, "id_sp1": sp1, "nm_o1": 7, "id_sp2": 45, "nm_o2": 3, "id_sp3": 0, "nm_o3": 0, "nm_fccarb": 60, "nm_hmmat": 9}}


def test_forest_map_pages_and_fields(tmp_path, monkeypatch):
    monkeypatch.setattr(mfe, "aoi_bbox", lambda ws: BBOX)
    monkeypatch.setattr(mfe.config, "MFE_PAGE", 2)
    ws, http = Ws(tmp_path), Http([[stand(1, 24), stand(2, 0)], [stand(3, 23)]])
    assert asyncio.run(mfe.fetch(ws, http, lambda *_: None)) == {"downloaded": 1}
    assert [a["startIndex"] for a in http.asked] == [0, 2]
    got = [f["properties"] for f in json.loads((tmp_path / "raw/mfe/stands.geojson").read_text())["features"]]
    assert [p["id"] for p in got] == [1, 3]                                  # (2: no trees)
    assert (got[0]["SP1"], got[0]["O1"], got[0]["SP2"], got[0]["FCCARB"]) == (24, 7, 45, 60)


def counted(tmp_path, monkeypatch):
    monkeypatch.setattr(city_trees, "aoi_bbox", lambda ws, margin: BBOX)
    ws = Ws(tmp_path)
    assert asyncio.run(city_trees.fetch(ws, Http(table=TABLE), lambda *_: None)) == {"downloaded": 1}
    return ws


def test_madrid_keeps_what_lies_here(tmp_path, monkeypatch):
    ws = counted(tmp_path, monkeypatch)
    got = [f["properties"] for f in json.loads((tmp_path / "raw/city_trees/madrid.geojson").read_text(encoding="utf-8"))["features"]]
    assert [(p["ref"], p["species"], p["height"], p["girth_cm"]) for p in got] == [
        ("madrid:1", "Pinus pinea", 14.5, 118), ("madrid:2", "Prunus cerasifera subsp. pissardii", None, None), ("madrid:3", "", None, None)]
    assert [p.name for p in (tmp_path / "raw/city_trees").iterdir()] == ["madrid.geojson"]      # (not the table of the whole city)
    monkeypatch.setattr(city_trees, "aoi_bbox", lambda ws, margin: [-4.9, 38.4, -4.8, 38.5])
    assert asyncio.run(city_trees.fetch(ws, None, lambda *_: None)) == {"none here": 1}


def test_counted_trees_replace_those_of_the_map(tmp_path, monkeypatch):
    ws = counted(tmp_path, monkeypatch)
    at = lambda x, y: shapely.to_wkb(shapely.Point(x, y))
    cols = {"osm_id": ["n1", "n2"], "leaf_type": ["needleleaved", ""], "species": ["Pinus", "Olea"], "height": [np.nan, 5.0], "counted": [0.0, 0.0]}
    geoms, out = osm.counted_trees(ws, [at(441901.5, 4474001), at(441960, 4474000)], cols, lambda *_: None)
    assert out["osm_id"] == ["n2", "madrid:1", "madrid:2", "madrid:3"] and out["counted"] == [0, 1, 1, 1] and len(geoms) == 4
    p = shapely.from_wkb(geoms[1])
    assert (p.x, p.y) == pytest.approx((441900, 4474000.5), abs=0.05)
    assert out["height"][1] == 14.5 and np.isnan(out["height"][2])
    assert any("Madrid" in c for c in ws.manifest["attribution"])


def test_a_crown_between_counted_trees_is_no_tree_of_its_own():
    mapped = [(0, 0, 0), (6, 0, 1), (40, 0, 2)]
    found = [(0.5, 0, 12.0, 6.0), (3.4, 0, 11.0, 7.0), (43, 0, 9.0, 4.0), (20, 0, 8.0, 5.0)]
    got = lidar.merge_trees(found, mapped, lambda x, y: True, counted={0, 1})
    assert sorted((t[2] if t[2] is not None else -1, t[5]) for t in got) == [(-1, "lidar"), (0, "map+lidar"), (1, "map+lidar"), (2, "map+lidar")]
