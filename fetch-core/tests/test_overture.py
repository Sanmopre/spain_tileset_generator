"""Overture Maps files read as OpenStreetMap features (build/overture.py)."""
import pytest
import shapely

pa = pytest.importorskip("pyarrow")
import pyarrow.parquet as pq  # noqa: E402

from fetch_core.build import overture  # noqa: E402


def osm(record):
    return [{"dataset": "OpenStreetMap", "record_id": record}]


def save(folder, name, rows):
    pq.write_table(pa.Table.from_pylist(rows), folder / f"{name}.parquet")


@pytest.fixture
def folder(tmp_path):
    sq = lambda *b: shapely.to_wkb(shapely.box(*b))
    save(tmp_path, "building", [
        {"id": "a", "geometry": sq(0, 0, 10, 10), "sources": osm("w11@3"), "class": "apartments", "subtype": "residential", "height": 21.0, "num_floors": 6, "has_parts": True, "names": None},
        {"id": "b", "geometry": sq(20, 0, 30, 10), "sources": osm("w12@1"), "class": None, "subtype": "religious", "height": None, "num_floors": None, "has_parts": False, "names": {"primary": "San Andrés"}}])
    save(tmp_path, "building_part", [
        {"id": "p1", "building_id": "a", "geometry": sq(0, 0, 10, 5), "sources": osm("w13@1"), "height": 21.0, "num_floors": 6, "names": None},
        {"id": "p2", "building_id": "a", "geometry": sq(0, 5, 10, 10), "sources": osm("w14@1"), "height": 9.0, "num_floors": 2, "names": None}])
    line = lambda *p: shapely.to_wkb(shapely.LineString(p))
    save(tmp_path, "segment", [
        {"id": "s1", "geometry": line((0, 0), (5, 0)), "sources": osm("w21@1"), "subtype": "road", "class": "residential", "names": {"primary": "Calle del Nuncio"},
         "access_restrictions": [{"access_type": "denied", "when": {"heading": "backward"}}]}])
    return tmp_path


def test_parts_replace_the_outline(folder):
    rows = {t.get("osm_id") or t.get("osm_way_id"): t for _, t in overture.read_layer(folder, "multipolygons")}
    parts = [t for t in rows.values() if t.get("overture:building") == "w11"]
    assert len(rows) == 3 and len(parts) == 2
    church = next(t for t in rows.values() if t.get("name") == "San Andrés")
    assert church["building"] == "church"


def test_streets_get_their_osm_tags_back(folder):
    (_, t), = overture.read_layer(folder, "lines")
    assert (t["highway"], t["oneway"], t["name"], t["osm_id"]) == ("residential", "yes", "Calle del Nuncio", "21")
