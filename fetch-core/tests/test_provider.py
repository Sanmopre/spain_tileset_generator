"""The core with a made-up provider that is not Spain: another CRS, its own steps, no Spanish module imported."""
import json
from pathlib import Path

import jsonschema
import shapely

from fetch_core.build import run_build
from fetch_core.grid import buffer_aoi, chunks_for, geojson_fc, read_aoi
from fetch_core.provider import Provider
from fetch_core.workspace import Workspace

ROOT = Path(__file__).resolve().parents[2]

# a 2 x 2 km box near Frankfurt am Main (UTM 32N)
AOI = {"type": "Polygon", "coordinates": [[[8.66, 50.10], [8.69, 50.10], [8.69, 50.118], [8.66, 50.118], [8.66, 50.10]]]}


def provider(calls):
    def step(name):
        def run(ws, log):
            calls.append(name)
            return {"ok": True}
        return run
    return Provider(
        name="test-fetch", version="0.0.1", description="test", crs="EPSG:25832",
        region={"country": "DE", "driving_side": "right", "vertical_datum": "DHHN2016", "rail_gauge_m": 1.435},
        attribution=["test data"], profiles={"full": {"dem_res_m": 1.0, "sources": [], "build_steps": ["a", "b"]}},
        sources=["dgm"], fetchers=lambda: {}, build_steps=["a", "b", "c"],
        build_funcs=lambda: {"a": step("a"), "b": step("b"), "c": step("c")},
        build_followups=[(("a",), ("c",), "a changed")],
        classes_extra="national_prefix:\n  \"1\": 7\n")


def test_workspace_in_another_crs(tmp_path):
    calls = []
    p = provider(calls)
    geom = read_aoi(AOI)
    aoi_w, buf_w, buf_geo = buffer_aoi(geom, 500, p.crs)
    assert 470000 < aoi_w.centroid.x < 480000 and 5540000 < aoi_w.centroid.y < 5560000  # UTM 32N metres
    ws = Workspace(tmp_path / "w")
    ws.create(geojson_fc([({"role": "original"}, geom), ({"role": "buffered"}, buf_geo)]), chunks_for(buf_w), 500, p)
    m = json.loads((tmp_path / "w" / "manifest.json").read_text(encoding="utf-8"))
    jsonschema.validate(m, json.loads((ROOT / "contract" / "manifest.schema.json").read_text(encoding="utf-8")))
    assert ws.crs == "EPSG:25832" and m["workspace"]["region"]["country"] == "DE"
    assert m["generator"] == "test-fetch 0.0.1" and m["attribution"] == ["test data"]
    assert (tmp_path / "w" / "raw" / "dgm").is_dir()
    classes = json.loads((tmp_path / "w" / "classes.json").read_text(encoding="utf-8"))
    assert classes["national_prefix"] == {"1": 7} and "siose_codiige_prefix" not in classes
    # the build runner: provider order, follow-ups only for steps the workspace already had
    run_build(ws, ["a"], lambda s: None, p)
    assert calls == ["a"]
    ws.manifest["build"]["c"] = {"built_at": "x"}
    calls.clear()
    run_build(ws, ["a"], lambda s: None, p)
    assert calls == ["a", "c"]


def test_sea_and_osm_layers_take_the_workspace_crs(tmp_path):
    import numpy as np
    import pyogrio
    from fetch_core.build.osm import write_layer
    p = provider([])
    ws = Workspace(tmp_path / "w")
    geom = read_aoi(AOI)
    _, buf_w, buf_geo = buffer_aoi(geom, 0, p.crs)
    ws.create(geojson_fc([({"role": "buffered"}, buf_geo)]), chunks_for(buf_w), 0, p)
    ws.p("db").mkdir(exist_ok=True)
    write_layer(ws.db_path, "osm_trees", [shapely.to_wkb(shapely.Point(475000, 5550000))],
                {"osm_id": np.array(["n1"], dtype=object)}, "Point", ws.crs)
    info = pyogrio.read_info(ws.db_path, layer="osm_trees")
    assert "25832" in info["crs"]


def test_a_stopped_build_goes_on_where_it_was(tmp_path):
    calls, p = [], provider([])
    broken = {"on": True}

    def b(ws, log):
        if broken["on"]:
            raise KeyboardInterrupt
        calls.append("b")
    p.build_funcs = lambda: {"a": lambda ws, log: calls.append("a"), "b": b, "c": lambda ws, log: calls.append("c")}
    ws = Workspace(tmp_path / "w")
    _, buf_w, buf_geo = buffer_aoi(read_aoi(AOI), 0, p.crs)
    ws.create(geojson_fc([({"role": "buffered"}, buf_geo)]), chunks_for(buf_w), 0, p)
    try:
        run_build(ws, ["a", "b", "c"], lambda s: None, p)
    except KeyboardInterrupt:
        pass
    broken["on"] = False
    ws = Workspace(tmp_path / "w")   # another process
    run_build(ws, None, lambda s: None, p, resume=True)
    assert calls == ["a", "b", "c"] and "build_left" not in ws.manifest
    jsonschema.validate(ws.manifest, json.loads((ROOT / "contract" / "manifest.schema.json").read_text(encoding="utf-8")))


def test_a_finished_file_is_in_the_manifest_soon(tmp_path):
    import time
    p = provider([])
    ws = Workspace(tmp_path / "w")
    _, buf_w, buf_geo = buffer_aoi(read_aoi(AOI), 0, p.crs)
    ws.create(geojson_fc([({"role": "buffered"}, buf_geo)]), chunks_for(buf_w), 0, p)
    ws.save()
    f = ws.p("raw", "dgm", "x.tif")
    f.write_bytes(b"1")
    ws.record_file(f, source="dgm", url=None, chunk="x", crs=None, vintage=None)
    assert not Workspace(tmp_path / "w").is_done(f)
    time.sleep(3.3)   # and nothing else happens
    assert Workspace(tmp_path / "w").is_done(f)


def test_fetch_ends_with_the_sources_that_failed(tmp_path):
    from typer.testing import CliRunner

    from fetch_core.cli import make_app

    async def good(ws, http, log):
        return {"downloaded": 1, "failed": 0}

    async def some(ws, http, log):
        return {"downloaded": 1, "failed": 2}

    async def down(ws, http, log):
        raise ConnectionError("no route")
    p = provider([])
    p.sources, p.fetchers = ["dgm", "dop", "osm"], lambda: {"dgm": good, "dop": some, "osm": down}
    geom = read_aoi(AOI)
    _, buf_w, buf_geo = buffer_aoi(geom, 500, p.crs)
    Workspace(tmp_path / "w").create(geojson_fc([({"role": "original"}, geom), ({"role": "buffered"}, buf_geo)]), chunks_for(buf_w), 500, p)
    r = CliRunner().invoke(make_app(p), ["fetch", "--ws", str(tmp_path / "w"), "--only", "dgm,dop,osm"])
    assert r.exit_code == 0, r.output
    last = r.output.strip().splitlines()[-1]
    assert "2 of 3 sources" in last and "dop (2 failed)" in last and "no route" in last and "dgm" not in last
    assert "WARNING" not in CliRunner().invoke(make_app(p), ["fetch", "--ws", str(tmp_path / "w"), "--only", "dgm"]).output
