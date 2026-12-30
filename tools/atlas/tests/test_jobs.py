"""Pausing, saving and resuming a job, with a stand-in for run_pipeline.ps1.   pytest tools/atlas/tests"""
import json
import re
import sys
import time
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import atlas  # noqa: E402

STEPS = ["fetch", "build", "terrain"]   # atlas puts "upgrade" before them, which the stand-in does at once
FAKE = '''# param( [switch]$Resume )
import sys, time, pathlib
a = sys.argv
steps = a[a.index("-Only") + 1].split(",") if "-Only" in a else ["fetch", "build", "terrain"]
for s in steps:
    print("== " + s, flush=True)
    while s != "upgrade" and not pathlib.Path(__file__).with_name("go_" + s).exists():
        time.sleep(0.02)
    print("   0.1s", flush=True)
# ]$Resume
'''


@pytest.fixture
def jobs(tmp_path, monkeypatch):
    (tmp_path / "ws" / "town").mkdir(parents=True)
    (tmp_path / "ws" / "town" / "manifest.json").write_text(json.dumps({"workspace": {"profile": "full"}, "chunks": [], "files": {}, "failures": {}}))
    (tmp_path / "run_pipeline.ps1").write_text(FAKE)
    monkeypatch.setattr(atlas, "ROOT", tmp_path)
    monkeypatch.setattr(atlas, "WS_DIR", tmp_path / "ws")
    monkeypatch.setattr(atlas, "TILES_DIR", tmp_path / "tiles")
    monkeypatch.setattr(atlas, "JOBS_DIR", tmp_path / "ws" / "_atlas" / "jobs")
    monkeypatch.setattr(atlas, "PIPELINE", [sys.executable])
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
    assert k["cmd"][-3:] == ["-Only", "build,terrain", "-Resume"]
    until(lambda: k["status"] == "done")
    p = again.progress(k)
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
    (atlas.ROOT / "run_pipeline.ps1").write_text("raise SystemExit(3)")
    j = jobs.submit({"name": "town", "steps": STEPS})
    until(lambda: j["status"] == "failed")
    (atlas.ROOT / "run_pipeline.ps1").write_text(FAKE)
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
    # "-Only" leaves out every step that is not named: an older workspace was refused by the first of them
    j = jobs.submit({"name": "town", "steps": ["terrain"]})
    assert j["steps"] == ["upgrade", "terrain"]
    assert j["cmd"][j["cmd"].index("-Only") + 1] == "upgrade,terrain"


def test_the_steps_are_those_of_the_pipeline():
    script = (Path(atlas.__file__).resolve().parents[2] / "run_pipeline.ps1").read_text(encoding="utf-8")
    assert atlas.STEPS_FULL == re.findall(r'^ *Step "(\w+)"', script, re.M)
    assert [s for s in atlas.STEPS_FULL if s in atlas.STEPS_LOWRES] == atlas.STEPS_LOWRES
