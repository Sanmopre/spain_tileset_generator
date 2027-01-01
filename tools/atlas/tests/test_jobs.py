"""Pausing, saving and resuming a job, with a stand-in for the programs that tools/pipeline.py calls.   pytest tools/atlas/tests"""
import json
import re
import sys
import time
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import atlas  # noqa: E402

STEPS = ["fetch", "build", "terrain"]   # atlas puts "upgrade" before them, which the stand-in does at once
TOOLS = Path(atlas.__file__).resolve().parents[1]
FAKE = f'''
import sys, time
from pathlib import Path
sys.path.insert(0, {str(TOOLS)!r})
import pipeline

def do(run, name, resume, together):      # the real pipeline, whose steps wait for a file instead of working
    if name == "fetch":
        run.status.step(name, detail="pnoa")
    while name != "upgrade" and not Path(__file__).parents[1].joinpath("go_" + name).exists():
        time.sleep(0.02)

pipeline.Run.do = do
pipeline.Run.warnings = lambda run: ["a warning"]
sys.exit(pipeline.main())
'''


@pytest.fixture
def jobs(tmp_path, monkeypatch):
    (tmp_path / "ws" / "town").mkdir(parents=True)
    (tmp_path / "ws" / "town" / "manifest.json").write_text(json.dumps({"workspace": {"profile": "full"}, "chunks": [], "files": {}, "failures": {}}))
    (tmp_path / "tools").mkdir()
    (tmp_path / "tools" / "pipeline.py").write_text(FAKE)
    monkeypatch.setattr(atlas, "ROOT", tmp_path)
    monkeypatch.setattr(atlas, "WS_DIR", tmp_path / "ws")
    monkeypatch.setattr(atlas, "TILES_DIR", tmp_path / "tiles")
    monkeypatch.setattr(atlas, "JOBS_DIR", tmp_path / "ws" / "_atlas" / "jobs")
    j = atlas.Jobs()
    yield j
    j.close()


def until(check, seconds=15):
    end = time.time() + seconds
    while time.time() < end:
        if check():
            return
        time.sleep(0.05)
    raise AssertionError("waited too long")


def start(jobs):
    j = jobs.submit({"name": "town", "steps": STEPS})
    until(lambda: jobs.progress(j)["current"] == "fetch")
    return j


def go(step):
    (atlas.ROOT / f"go_{step}").touch()


def test_pause_and_resume_after_a_restart(jobs):
    j = start(jobs)
    go("fetch")
    until(lambda: jobs.progress(j)["current"] == "build")
    jobs.pause(j["id"])
    until(lambda: j["status"] == "paused")
    p = jobs.progress(j)
    assert p["stopped_in"] == "build" and p["resumable"]
    assert [s["state"] for s in p["step_states"].values()] == ["done", "done", "paused", "pending"]
    with pytest.raises(ValueError, match="paused job"):
        jobs.submit({"name": "town"})

    again = atlas.Jobs()   # another atlas, another day
    k = again.jobs[j["id"]]
    assert k["status"] == "paused"
    go("build"), go("terrain")
    again.resume(k["id"])
    assert k["cmd"][-3:] == ["--only", "build,terrain", "--resume"]
    until(lambda: k["status"] == "done")
    p = again.progress(k)
    assert p["warnings"] == ["a warning"]
    assert p["percent"] == 100 and not p["resumable"]
    assert len(re.findall("^== fetch", (atlas.ROOT / k["log"]).read_text(), re.M)) == 1


def test_pause_after_the_step(jobs):
    j = start(jobs)
    jobs.pause(j["id"], after_step=True)
    time.sleep(0.7)
    assert j["status"] == "running"
    go("fetch")
    until(lambda: j["status"] == "paused")
    assert jobs.progress(j)["step_states"]["fetch"]["state"] == "done"
    jobs.resume(j["id"])
    assert j["cmd"][-2] == "build,terrain"


def test_closing_atlas_saves_the_job(jobs):
    j = start(jobs)
    jobs.close()
    assert json.loads((atlas.JOBS_DIR / f"{j['id']}.json").read_text())["status"] == "paused"


def test_a_crash_leaves_no_second_pipeline(jobs):
    j = start(jobs)
    pid = j["pid"]
    again = atlas.Jobs()   # the first one never said goodbye
    assert again.jobs[j["id"]]["status"] == "interrupted" and again.progress(again.jobs[j["id"]])["resumable"]
    until(lambda: jobs.jobs[j["id"]]["status"] != "running")   # its pipeline (pid) was ended
    assert pid


def test_a_failed_step_can_be_tried_again(jobs):
    (atlas.ROOT / "tools" / "pipeline.py").write_text("raise SystemExit(3)")
    j = jobs.submit({"name": "town", "steps": STEPS})
    until(lambda: j["status"] == "failed")
    (atlas.ROOT / "tools" / "pipeline.py").write_text(FAKE)
    go("fetch"), go("build"), go("terrain")
    jobs.resume(j["id"])
    until(lambda: j["status"] == "done")


def test_airport_district_file(tmp_path, monkeypatch):
    monkeypatch.setattr(atlas, "ROOT", tmp_path)
    monkeypatch.setattr(atlas, "REGION", tmp_path / "regions" / "es")
    (tmp_path / "regions" / "es").mkdir(parents=True)
    f = tmp_path / atlas.district_file("lepe", {"airport": True, "aircraft": 0}, {})
    assert json.loads(f.read_text()) == {"kind": "airport", "name": "lepe_airport", "aircraft": 0.0}
    with pytest.raises(ValueError):
        atlas.district_file("lepe", {"airport": True, "aircraft": 2}, {})


def test_a_rebuild_upgrades_the_workspace_first(jobs):
    # "--only" leaves out every step that is not named: an older workspace was refused by the first of them
    j = jobs.submit({"name": "town", "steps": ["terrain"]})
    assert j["steps"] == ["upgrade", "terrain"]
    assert j["cmd"][j["cmd"].index("--only") + 1] == "upgrade,terrain"


def test_the_steps_are_those_of_the_pipeline():
    steps = json.loads((TOOLS.parent / "tiler" / "layers.json").read_text(encoding="utf-8"))["steps"]
    assert atlas.STEPS_FULL == [s["name"] for s in steps]
    assert atlas.STEPS_LOWRES == [s["name"] for s in steps if "lowres" in s["profiles"]]
    assert "LAYER_ORDER" not in (TOOLS / "atlas" / "index.html").read_text(encoding="utf-8")


def test_changing_your_mind_about_the_pause(jobs):
    j = start(jobs)
    jobs.pause(j["id"], after_step=True)
    jobs.pause(j["id"], after_step=True)
    assert not jobs.progress(j)["pause_after"]
    for s in STEPS:
        go(s)
    until(lambda: j["status"] == "done")


def test_what_the_page_shows_while_it_works(jobs):
    j = start(jobs)
    until(lambda: jobs.progress(j)["fetch"]["source"] == "pnoa")  # the pipeline runs before its first line is in the log
    go("fetch"), go("build")
    until(lambda: jobs.progress(j)["current"] == "terrain")
    made = atlas.TILES_DIR / "town" / ".building" / "terrain" / "14"
    made.mkdir(parents=True)
    (made / "1.glb").touch()
    until(lambda: jobs.progress(j)["files_written"] == {"terrain": 1})
    with open(atlas.ROOT / j["log"], "ab") as f:
        f.write(b"x" * 80 + b"\n" + b"y\n" * 10**6)
    assert len(jobs.progress(j)["log_tail"]) < 200


def test_a_job_of_an_older_atlas_goes_on(jobs):
    old = {"id": "1", "name": "town", "profile": "full", "new": False, "steps": ["upgrade", *STEPS], "status": "paused", "created": 1.0, "started": 1.0,
           "ended": 2.0, "returncode": None, "log": "ws/_atlas/jobs/1.log",
           "cmd": ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "C:\\x\\run_pipeline.ps1", "-Aoi", "a.geojson", "-Name", "town",
                   "-Buildings", "blender", "-Only", "build,terrain", "-Resume"]}
    (atlas.JOBS_DIR / "1.json").write_text(json.dumps(old))
    again = atlas.Jobs()
    for s in STEPS:
        go(s)
    again.resume("1")
    assert again.jobs["1"]["cmd"][2:] == ["--aoi", "a.geojson", "--name", "town", "--buildings", "blender", "--only", "upgrade,fetch,build,terrain", "--resume"]
    until(lambda: again.jobs["1"]["status"] == "done")


def test_a_rebuilt_layer_matches_the_others(jobs):
    built = atlas.TILES_DIR / "town" / ".built"
    built.mkdir(parents=True)
    (built / "water.json").write_text(json.dumps({"options": ["--meshopt", "--ktx2", "water"]}))
    (built / "roads.json").write_text(json.dumps({"options": ["--meshopt", "--ktx2", "roads", "--sidewalks"]}))
    assert jobs.submit({"name": "town", "steps": ["terrain"]})["cmd"][-6:] == ["--compress", "--sidewalks", "--buildings", "simple", "--only", "upgrade,terrain"]


def test_detailed_buildings_unless_simple_ones_are_chosen(jobs):
    kind = lambda **b: (lambda j: (jobs.cancel(j["id"]), j["cmd"][j["cmd"].index("--buildings") + 1], "blender" in j["steps"])[1:])(jobs.submit({"name": "town", **b}))
    assert kind() == ("detailed", True) and kind(buildings="simple") == ("simple", False)
    with pytest.raises(ValueError):
        kind(buildings="wooden")


def test_what_will_be_detailed(tmp_path, monkeypatch):
    import shapely
    monkeypatch.setattr(atlas, "REGION", tmp_path)
    (tmp_path / "zones").mkdir()
    area, half = shapely.box(-3.70, 40.40, -3.69, 40.41), shapely.box(-3.70, 40.40, -3.695, 40.41)
    assert atlas.detailed_ground(area)["blocks"] and not atlas.detailed_ground(area)["whole"]
    assert atlas.detailed_ground(shapely.box(-3.70, 40.40, -3.695, 40.404))["whole"]

    def save(**p):
        return atlas.save_zones({"type": "FeatureCollection", "features": [{"type": "Feature", "properties": {"name": "old town", "style": "urban", **p}, "geometry": shapely.geometry.mapping(half)}]})
    monkeypatch.setattr(atlas, "ROOT", tmp_path)
    save()
    d = atlas.detailed_ground(area)
    assert d["zones"] == ["old town"] and d["km2"] == pytest.approx(0.47, abs=0.02)
    save(buildings="simple")
    assert atlas.detailed_ground(area)["zones"] == []
    with pytest.raises(ValueError):
        save(buildings="wooden")


def test_closing_starts_nothing_more(jobs):
    j = start(jobs)
    (atlas.WS_DIR / "city").mkdir()
    (atlas.WS_DIR / "city" / "manifest.json").write_text((atlas.WS_DIR / "town" / "manifest.json").read_text())
    k = jobs.submit({"name": "city", "steps": STEPS})
    jobs.close()
    assert j["status"] == "paused" and k["started"] is None and not jobs.worker.is_alive()
