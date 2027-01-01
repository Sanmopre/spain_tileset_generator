"""The order of the steps, what is out of date, failures, stops: tools/pipeline.py with stand-ins for the programs it calls."""
import json
import sys
import threading
import time
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pipeline  # noqa: E402

STEPS = pipeline.load_steps()
LAYERS = [n for n, s in STEPS.items() if s["kind"] == "layer"]
READ = sorted({r for n in LAYERS for r in STEPS[n]["reads"]})


class Town:
    """A workspace, and programs that note what they were asked."""

    def __init__(self, root: Path, monkeypatch):
        self.root, self.calls, self.fails, self.lock = root, [], set(), threading.Lock()
        self.now, self.most, self.wait = 0, 0, 0.0
        monkeypatch.setattr(pipeline, "ROOT", root)
        monkeypatch.setattr(pipeline.submodule, "take", lambda *a: (True, "there"))
        monkeypatch.setattr(pipeline, "load_steps", lambda path=None: STEPS)
        monkeypatch.setattr(pipeline.Run, "call", lambda run, cmd, step, *a, **k: self.call(run, cmd, step))
        self.ws, self.out = root / "ws" / "town", root / "tiles" / "town"
        self.ws.mkdir(parents=True)
        self.manifest = {"build": {s: {"built_at": "monday"} for s in READ}, "fetch_log": []}
        self.save()

    def save(self):
        (self.ws / "manifest.json").write_text(json.dumps(self.manifest))

    def call(self, run, cmd, step):
        with self.lock:
            self.calls.append((step, cmd))
            self.now += 1
            self.most = max(self.most, self.now)
        time.sleep(self.wait)
        with self.lock:
            self.now -= 1
        if step in self.fails:
            raise pipeline.Failed(f"{step} failed (1)")
        if step in LAYERS:      # as tiler/src/stage.cpp does
            (self.out / step).mkdir(parents=True, exist_ok=True)
            (self.out / step / "tileset.json").touch()
            (self.out / ".built").mkdir(exist_ok=True)
            note = {"drawn": True, "options": pipeline.look(cmd[1:]), "districts": {},
                    "build": {s: self.manifest["build"][s]["built_at"] for s in STEPS[step]["reads"] if s in self.manifest["build"]}}
            (self.out / ".built" / f"{step}.json").write_text(json.dumps(note))
        elif step == "assemble":
            (self.out / "tileset.json").touch()
        return 0

    def run(self, *args):
        """with the simple buildings, unless the test says something about them or has Blender"""
        self.calls = []
        args = [*args, *(["--buildings", "simple"] if not {"--buildings", "--blender", "--low-res", "--only"} & set(args) else [])]
        code = pipeline.main(["--name", "town", *args])
        return code, [s for s, _ in self.calls]

    def status(self):
        return json.loads((self.root / "ws" / "_status" / "town.json").read_text())


@pytest.fixture
def town(tmp_path, monkeypatch):
    return Town(tmp_path, monkeypatch)


# ---- the list ----
def test_the_list_is_in_an_order_that_works():
    seen = set()
    for n, s in STEPS.items():
        assert set(s["after"]) - {"layers"} <= seen, n
        seen.add(n)
        if s["kind"] == "layer":
            assert s["title"] and s["material"] and (s["reads"] or n == "district"), n


def test_layers_read_steps_that_exist():
    sys.path[:0] = [str(Path(pipeline.__file__).resolve().parents[1] / d / "src") for d in ("fetch-core", "spain-fetch")]
    config = pytest.importorskip("spain_fetch.config")
    known = {s for p in config.PROFILES.values() for s in p["build_steps"]}
    assert set(READ) <= known, set(READ) - known


def test_needs_goes_through_steps_that_are_not_chosen():
    chosen = ["fetch", "roads", "assemble"]
    assert pipeline.needs("roads", chosen, STEPS) == {"fetch"}
    assert pipeline.needs("assemble", chosen, STEPS) == {"fetch", "roads"}


# ---- runs ----
def test_a_whole_run(town):
    code, calls = town.run("--jobs", "1")
    assert code == 0 and calls == [n for n in STEPS if n not in ("blender", "district")]
    s = town.status()
    assert s["state"] == "done" and all(v["state"] == "done" and "seconds" in v for v in s["steps"].values())


def test_a_low_resolution_run(town):
    code, calls = town.run("--low-res", "--exclude", "madrid,huelva", "--jobs", "1")
    assert code == 0 and calls == [n for n, s in STEPS.items() if "lowres" in s["profiles"]]
    terrain = next(c for s, c in town.calls if s == "terrain")
    assert "--horizon" not in next(c for s, c in town.calls if s == "init")
    assert terrain.count("--exclude") == 2 and terrain[terrain.index("--leaf-level") + 1] == "14"


def test_an_area_without_a_horizon(town):
    town.run("--horizon", "0", "--jobs", "1")
    init = next(c for s, c in town.calls if s == "init")
    assert float(init[init.index("--horizon") + 1]) == 0


def test_towns_and_woods_around(town):
    town.run("--around", "5", "--exclude", "other", "--jobs", "1")
    init = next(c for s, c in town.calls if s == "init")
    assert float(init[init.index("--around") + 1]) == 5
    for layer in ("horizon_towns", "horizon_trees", "horizon_woods"):
        call = next(c for s, c in town.calls if layer in c)
        assert call[call.index("--exclude") + 1].endswith("other"), layer


def test_the_deepest_imagery_follows_the_photo(town):
    def asked():
        town.calls.clear()
        return lambda *a: (town.run("--jobs", "1", *a), {s: c for s, c in town.calls})[1]
    made = asked()()
    assert made["init"][made["init"].index("--ortho-res") + 1] == "0.25" and made["terrain"][made["terrain"].index("--leaf-level") + 1] == "18"
    made = asked()("--photo-res", "0.5")
    assert made["init"][made["init"].index("--ortho-res") + 1] == "0.5" and made["terrain"][made["terrain"].index("--leaf-level") + 1] == "17"


@pytest.mark.parametrize("name", ["seasons", "sea", "flood"])
def test_the_folders_beside_the_tiles_go_into_the_tileset(town, name):
    made, there = town.root / "ws" / "town" / "norm" / name, town.root / "tiles" / "town" / name
    made.mkdir(parents=True)
    (made / f"{name}.json").write_text("{}")
    town.run("--jobs", "1")
    assert (there / f"{name}.json").exists()
    (made / f"{name}.json").unlink()
    town.run("--jobs", "1", "--only", "assemble")
    assert not there.exists()


def test_two_layers_at_a_time(town):
    town.wait = 0.05
    code, calls = town.run("--jobs", "2", "--only", ",".join(LAYERS[:6]) + ",query,assemble,check")
    assert code == 0 and town.most == 2 and calls[-3:] == ["query", "assemble", "check"]


def test_a_failed_layer_stops_the_run(town):
    town.fails = {"water"}
    code, calls = town.run("--jobs", "1")
    assert code == 1 and calls[-1] == "water" and "assemble" not in calls
    s = town.status()
    assert s["state"] == "failed" and s["steps"]["water"]["state"] == "failed" and "water failed" in s["steps"]["water"]["error"]
    assert s["steps"]["terrain"]["state"] == "done" and s["steps"]["roads"]["state"] == "pending"


def test_a_layer_at_work_may_end_when_another_fails(town):
    town.fails, town.wait = {"terrain"}, 0.05
    code, calls = town.run("--jobs", "2", "--only", "terrain,water,roads")
    assert code == 1 and sorted(calls) == ["terrain", "water"] and town.status()["steps"]["water"]["state"] == "done"


def test_only_the_first_step_is_resumed(town):
    town.run("--jobs", "1", "--only", "build,terrain", "--resume")
    assert ["--resume" in c for _, c in town.calls] == [True, False]
    town.run("--jobs", "1", "--only", "terrain,water", "--resume")
    assert ["--resume" in c for _, c in town.calls] == [True, False]


def test_asked_to_stop(town):
    stop = town.root / "ws" / "_status" / "town.json.stop"
    stop.parent.mkdir()
    stop.touch()
    code, calls = town.run()
    assert (code, calls) == (3, []) and town.status()["state"] == "stopped"


def test_unknown_steps(town, capsys):
    assert town.run("--only", "roads,rodas")[0] == 1
    assert "rodas" in capsys.readouterr().err


# ---- out of date ----
def test_only_what_changed(town, capsys):
    town.run()
    assert town.run("--only", "changed") == (0, [])
    town.manifest["build"]["roadnet"]["built_at"] = "tuesday"
    town.save()
    code, calls = town.run("--only", "changed", "--jobs", "1")
    assert code == 0 and calls == [n for n in LAYERS if "roadnet" in STEPS[n]["reads"] and n != "district"] + ["query", "assemble", "check"]
    assert town.run("--only", "changed") == (0, [])
    assert town.run("--only", "changed", "--sidewalks", "--jobs", "1")[1] == ["roads", "query", "assemble", "check"]      # other options


def test_a_stale_layer_is_told(town, capsys):
    town.run()
    town.manifest["build"]["osm"]["built_at"] = "tuesday"
    town.manifest["fetch_log"] = [{"source": "catastro", "summary": {"error": "ConnectError"}}, {"source": "osm", "summary": {"failed": 0, "done": 1}}]
    town.save()
    town.run("--only", "roads")
    notes = town.status()["warnings"]
    assert "catastro" in notes[0] and "osm" not in notes[0]
    assert notes[1].startswith("layers that are out of date: terrain, water") and "(newer map data: osm)" in notes[1] and "roads" not in notes[1]


def test_a_layer_that_is_gone(town):
    town.run()
    (town.out / "water" / "tileset.json").unlink()
    assert town.run("--only", "changed", "--jobs", "1")[1] == ["water", "query", "assemble", "check"]


# ---- detailed districts ----
def test_a_failed_blender_keeps_the_districts(town):
    old = town.ws / "detail" / "old" / "district.json"
    old.parent.mkdir(parents=True)
    old.write_text("{}")
    town.fails = {"blender"}
    code, calls = town.run("--buildings", "blender", "--blender", "x", "--only", "blender,district,assemble")
    assert code == 1 and set(calls) == {"blender"} and old.exists()
    town.fails = set()
    assert town.run("--buildings", "blender", "--blender", "x", "--only", "blender")[0] == 0
    assert not old.exists()      # this run made others


def test_detailed_buildings_are_the_default(town, monkeypatch):
    code, calls = town.run("--blender", "x", "--jobs", "1")
    assert code == 0 and "district" in calls and calls.index("blender") < calls.index("terrain")
    made = [c for s, c in town.calls if s == "blender"][-1]
    assert "--district" not in made and all("--detail" in c for s, c in town.calls if s in LAYERS)
    # single steps go on with what the tileset has
    town.run("--only", "roads")
    assert "--detail" in town.calls[0][1]
    town.run("--jobs", "1")
    town.run("--only", "roads")
    assert "--detail" not in town.calls[0][1]


def test_a_missing_blender_is_said_before_anything_is_fetched(town, monkeypatch, capsys):
    monkeypatch.setattr(pipeline.shutil, "which", lambda n: None)
    monkeypatch.setenv("ProgramFiles", str(town.root))
    town.calls = []
    assert pipeline.main(["--name", "town"]) == 1 and not town.calls
    assert "--buildings simple" in capsys.readouterr().err


def test_the_generator_is_the_recorded_one(town):
    take = lambda *a: [c[c.index("--take") + 1] for _, c in (town.run("--buildings", "blender", "--blender", "x", "--only", "blender", *a), town.calls)[1] if "--take" in c]
    assert take() == ["recorded"] and take("--generator", "newest") == ["newest"] and take("--generator", "as-is") == []


def test_simple_buildings_take_the_district_out(town):
    (town.out / "district").mkdir(parents=True)
    town.run("--buildings", "simple", "--only", "assemble")
    assert not (town.out / "district").exists()


# ---- the program itself ----
def test_programs_that_fail_are_noticed(tmp_path, monkeypatch, capfd):
    """The real call(): output passed on, exit codes seen, the source at work noted."""
    monkeypatch.setattr(pipeline, "ROOT", tmp_path)
    monkeypatch.setattr(pipeline, "load_steps", lambda path=None: STEPS)
    run = pipeline.Run(pipeline.arguments(["--name", "town"]))
    run.status = pipeline.Status(tmp_path / "s.json", ["fetch"])
    run.call([sys.executable, "-c", "print('[pnoa]'); print('50 %')"], "fetch")
    assert "50 %" in capfd.readouterr().out and json.loads((tmp_path / "s.json").read_text())["steps"]["fetch"]["detail"] == "pnoa"
    with pytest.raises(pipeline.Failed, match=r"fetch failed \(7\)"):
        run.call([sys.executable, "-c", "raise SystemExit(7)"], "fetch")
    with pytest.raises(OSError):
        run.call(["/no/such/program"], "fetch")


def test_a_program_that_is_not_there(town, monkeypatch):
    def missing(run, cmd, step, *a, **k):
        raise FileNotFoundError(cmd[0])
    monkeypatch.setattr(pipeline.Run, "call", missing)
    assert town.run("--only", "terrain,assemble")[0] == 1 and town.status()["state"] == "failed"


def test_the_hash_is_the_tilers(tmp_path):
    (tmp_path / "f").write_bytes(b"a")
    assert pipeline.file_hash(tmp_path / "f") == "af63dc4c8601ec8c"      # tests/test_stage.cpp has the same
