import json
from pathlib import Path

import jsonschema
import numpy as np
import pytest
from shapely.geometry import box

from fetch_core.build.osm import parse_other_tags
from fetch_core.classes import ClassMap, parse_length
from fetch_core.fetchers.worldcover import tile_names
from fetch_core.grid import Chunk, buffer_aoi, chunks_for, read_aoi
from fetch_core.workspace import Workspace
from spain_fetch import config
from spain_fetch.build.landcover import majority_filter
from spain_fetch.fetchers.pnoa import is_blank
from spain_fetch.fetchers.siose import parse_page
from spain_fetch.provider import PROVIDER

ROOT = Path(__file__).resolve().parents[2]
AOI = json.loads((ROOT / "regions" / "es" / "examples" / "test_aoi.geojson").read_text())


def classmap():
    import yaml
    from importlib import resources
    core = resources.files("fetch_core").joinpath("data/classes.yaml").read_text(encoding="utf-8")
    return ClassMap(yaml.safe_load(core + "\n" + PROVIDER.classes_extra))


def test_chunk_ids_are_grid_aligned_and_stable():
    _, buf, _ = buffer_aoi(read_aoi(AOI), 1000, config.WORK_CRS)
    chunks = chunks_for(buf)
    assert chunks, "AOI must produce chunks"
    for c in chunks:
        assert c.x0 % 2500 == 0 and c.y0 % 2500 == 0
        assert Chunk.parse(c.id) == c
        assert box(*c.bounds()).intersects(buf)
    # a bigger AOI contains every chunk of the smaller one (shared cache)
    _, buf2, _ = buffer_aoi(read_aoi(AOI), 3000, config.WORK_CRS)
    assert {c.id for c in chunks} <= {c.id for c in chunks_for(buf2)}


def test_chunk_id_format():
    assert Chunk(440000, 4472500).id == "E440000_N4472500"


def test_init_writes_workspace(tmp_path):
    ws = Workspace(tmp_path / "w")
    geom = read_aoi(AOI)
    _, buf, bgeo = buffer_aoi(geom, 1000, config.WORK_CRS)
    ws.create({"type": "FeatureCollection", "features": []}, chunks_for(buf), 1000, PROVIDER)
    m = json.loads((tmp_path / "w" / "manifest.json").read_text())
    schema = json.loads((ROOT / "contract" / "manifest.schema.json").read_text())
    jsonschema.validate(m, schema)
    assert (tmp_path / "w" / "classes.json").exists()


def test_siose_prefix_mapping():
    cm = classmap()
    assert cm.prefix_class("siose_codiige_prefix", "312") == 3      # conifer forest
    assert cm.prefix_class("siose_codiige_prefix", "352") == 9      # rock
    assert cm.prefix_class("siose_codiige_prefix", "513") == 1      # water
    assert cm.prefix_class("siose_codiige_prefix", "240") == 5      # pasture mosaic
    assert cm.prefix_class("siose_codiige_prefix", "210") == 6      # crops
    assert [cm.prefix_class("siose_codiige_prefix", c) for c in ("231", "232", "233", "234", "236")] == [14, 14, 13, 12, 14]
    assert cm.prefix_class("siose_codiige_prefix", "101") == 7
    assert cm.prefix_class("siose_codiige_prefix", "") == 0


def test_osm_rules():
    cm = classmap()
    assert cm.osm_polygon_class({"natural": "water"}) == (1, "water")
    assert cm.osm_polygon_class({"landuse": "forest"}) == (3, "land")
    assert cm.osm_polygon_class({"amenity": "parking"}) == (8, "road")
    assert cm.osm_polygon_class({"landuse": "orchard", "trees": "olive_trees"}) == (12, "land")
    assert cm.osm_polygon_class({"landuse": "orchard", "trees": "orange_trees"}) == (14, "land")
    assert cm.osm_polygon_class({"landuse": "vineyard"}) == (13, "land")
    assert cm.osm_polygon_class({"landuse": "farmland"}) == (6, "land")
    assert cm.osm_polygon_class({"shop": "bakery"}) is None
    assert cm.road_width("footway", {}) is None
    assert cm.road_width("primary", {}) == 12
    assert cm.road_width("residential", {"width": "8 m"}) == 8


def test_parse_length():
    assert parse_length("12") == 12
    assert parse_length("12.5 m") == 12.5
    assert parse_length("3,5") == 3.5
    assert abs(parse_length("40'") - 12.192) < 1e-6
    assert parse_length("unknown") is None


def test_parse_other_tags():
    t = parse_other_tags('"building:levels"=>"3","roof:shape"=>"gabled","name"=>"Casa \\"X\\""')
    assert t["building:levels"] == "3" and t["roof:shape"] == "gabled" and t["name"] == 'Casa "X"'


def test_majority_filter_removes_noise_but_not_water_edges():
    a = np.full((7, 7), 5, dtype=np.uint8)
    a[3, 3] = 6                      # single noisy pixel
    out = majority_filter(a)
    assert out[2, 2] == 5            # interior index (3,3) -> (2,2)
    b = np.full((7, 7), 5, dtype=np.uint8)
    b[3, 3] = 1                      # a single water pixel is never removed
    b[3, 4] = 6                      # neighbour of water keeps its class
    out = majority_filter(b)
    assert out[2, 2] == 1 and out[2, 3] == 6


def test_blank_detection():
    assert is_blank(np.full((3, 10, 10), 255, np.uint8))
    assert is_blank(np.zeros((3, 10, 10), np.uint8))
    rng = np.random.default_rng(0)
    assert not is_blank(rng.integers(0, 255, (3, 10, 10), dtype=np.uint8))


def test_worldcover_tile_names():
    assert tile_names((-3.9, 40.7, -3.8, 40.8)) == ["N39W006"]
    assert set(tile_names((-0.5, 40.7, 0.5, 40.8))) == {"N39W003", "N39E000"}


def test_siose_gml_parsing():
    xml = b"""<?xml version='1.0' encoding='UTF-8'?>
<wfs:FeatureCollection xmlns:wfs="http://www.opengis.net/wfs/2.0" xmlns:gml="http://www.opengis.net/gml/3.2"
 numberMatched="1" numberReturned="1">
 <wfs:member><lcv:LandCoverUnit xmlns:lcv="http://inspire.ec.europa.eu/schemas/lcv/4.0" gml:id="a">
  <lcv:inspireId><base:Identifier xmlns:base="http://inspire.ec.europa.eu/schemas/base/3.3"><base:localId>abc</base:localId></base:Identifier></lcv:inspireId>
  <lcv:geometry><gml:Surface gml:id="s"><gml:patches><gml:PolygonPatch><gml:exterior><gml:LinearRing>
   <gml:posList>0 0 10 0 10 10 0 10 0 0</gml:posList></gml:LinearRing></gml:exterior></gml:PolygonPatch></gml:patches></gml:Surface></lcv:geometry>
  <lcv:landCoverObservation><lcv:LandCoverObservation>
   <lcv:class xmlns:xlink="http://www.w3.org/1999/xlink" xlink:href="https://registro.idee.es/codelist/CODIIGEValue/312"/>
   <lcv:mosaic><lcv:LandCoverValue><lcv:class xmlns:xlink="http://www.w3.org/1999/xlink" xlink:href="https://registro.idee.es/codelist/CODIIGEValue/312"/>
    <lcv:coveredPercentage>80</lcv:coveredPercentage></lcv:LandCoverValue></lcv:mosaic>
   <lcv:observationDate>2016-01-01T00:00:00</lcv:observationDate>
  </lcv:LandCoverObservation></lcv:landCoverObservation>
 </lcv:LandCoverUnit></wfs:member></wfs:FeatureCollection>"""
    feats, n = parse_page(xml)
    assert n == 1 and feats[0]["codiige"] == "312" and feats[0]["dominant_pct"] == 80
    assert feats[0]["geom"].area == pytest.approx(100)
    assert feats[0]["obs_date"] == "2016-01-01"


def test_config_sane():
    assert config.PNOA_MAX_PX >= 1024
    assert config.CHUNK_SIZE_M % config.MDT_RES_M == 0
