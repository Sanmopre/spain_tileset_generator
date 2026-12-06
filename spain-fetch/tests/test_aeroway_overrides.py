import json

import shapely

from spain_fetch.build import aeroway_overrides as ao


def _columns():
    lines = ([], {k: [] for k in ("osm_id", "aeroway", "ref", "name", "surface", "runway", "width")})
    areas = ([], {k: [] for k in ("osm_id", "aeroway", "ref", "name", "surface")})
    points = ([], {k: [] for k in ("osm_id", "aeroway", "ref", "kind", "colour", "tags")})
    return {"lines": lines, "areas": areas, "points": points}


def test_overrides_replace_osm_inside_and_add_features(tmp_path, monkeypatch):
    fc = {"type": "FeatureCollection", "features": [
        {"type": "Feature", "properties": {"role": "replace"},
         "geometry": {"type": "Polygon", "coordinates": [[[0, 0], [100, 0], [100, 100], [0, 100], [0, 0]]]}},
        {"type": "Feature", "properties": {"aeroway": "runway", "ref": "18/36", "width": 45},
         "geometry": {"type": "LineString", "coordinates": [[50, 10], [50, 90]]}},
        {"type": "Feature", "properties": {"aeroway": "taxiway"},
         "geometry": {"type": "LineString", "coordinates": [[10, 50], [50, 50]]}},
        {"type": "Feature", "properties": {"aeroway": "holding_position", "holding_position:type": "runway"},
         "geometry": {"type": "Point", "coordinates": [30, 50]}},
    ]}
    (tmp_path / "test.geojson").write_text(json.dumps(fc))
    monkeypatch.setenv("SPAIN_AEROWAY_OVERRIDES", str(tmp_path))
    feats = ao.load(lambda x, y: (x, y), shapely.box(-10, -10, 200, 200))
    cols = _columns()
    # an OSM runway inside the replace area and a taxiway outside it
    for oid, g in (("w1", shapely.LineString([(40, 5), (40, 95)])), ("w2", shapely.LineString([(150, 0), (150, 50)]))):
        cols["lines"][0].append(shapely.to_wkb(g))
        for k, v in {"osm_id": oid, "aeroway": "runway", "ref": "", "name": "", "surface": "", "runway": "", "width": 45.0}.items():
            cols["lines"][1][k].append(v)
    report = ao.apply(feats, cols, lambda m: None)
    assert report["replaced_osm"] == 1
    assert cols["lines"][1]["osm_id"] == ["w2", "override:test:1", "override:test:2"]
    assert cols["lines"][1]["width"][2] == 23.0  # the OSM default for taxiways
    assert cols["points"][1]["kind"] == ["runway"]
    assert len(cols["lines"][0]) == 3


def test_files_outside_the_workspace_are_ignored(tmp_path, monkeypatch):
    fc = {"type": "FeatureCollection", "features": [{"type": "Feature", "properties": {"aeroway": "taxiway"},
          "geometry": {"type": "LineString", "coordinates": [[1000, 0], [1100, 0]]}}]}
    (tmp_path / "far.geojson").write_text(json.dumps(fc))
    monkeypatch.setenv("SPAIN_AEROWAY_OVERRIDES", str(tmp_path))
    assert ao.load(lambda x, y: (x, y), shapely.box(0, 0, 100, 100)) == []
