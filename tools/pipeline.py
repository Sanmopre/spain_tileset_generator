"""The pipeline: an area of the map -> a 3D Tiles folder. run_pipeline.ps1 calls it on Windows; on Linux call it directly:

    .venv/bin/python tools/pipeline.py --aoi regions/es/examples/test_aoi.geojson --name manzanares

It runs the steps of tiler/layers.json, each after the ones it needs: fetcher (init ... build), Blender (not with
--buildings simple), the layers of the tiler, the query layer, assemble with the validation, and a report of false
objects (<out>/report/objects.md). A step that fails stops the
run. Every layer is made beside the last good one and replaces it only when it is complete, so a failure costs no layer.

--buildings simple       without the detailed districts. They are the default: every zone drawn on the map gets them unless it says simple
                         (regions/<country>/zones/zones.geojson, the tab "Area types" of atlas); an area without zones gets one (tools/district.py)
--only terrain,roads     just these steps, on a workspace that is already fetched
--only changed           the layers that are out of date: made from older map data, other districts or other options than now
--resume                 go on with a run that was stopped: the first of the steps (give the remaining ones with --only) picks
                         up where it was. fetch always does; build goes on with its unfinished part, terrain keeps the tiles
                         it wrote; every other layer starts over
--jobs 2                 layers made at the same time (default: what the processors and the memory allow)
--status file.json       where to write how far the run is (the atlas app reads it); default ws/_status/<name>.json. While a file
                         <status>.stop exists no further step begins: the run ends after the ones at work (exit code 3)

Only the standard library, so that it starts everywhere; the work is done by the programs it calls.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import submodule  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
WINDOWS = os.name == "nt"
FETCHERS = {"es": "spain-fetch"}   # country -> its fetcher in .venv (add new countries here)
IGNORED = ("--ws", "--out", "--threads")   # options that do not change how a layer looks (stage.cpp: lookOptions)


# ---- the list of steps -------------------------------------------------------------------------------------------------
def load_steps(path: Path | None = None) -> dict[str, dict]:
    """name -> step of tiler/layers.json, in order."""
    doc = json.loads((path or ROOT / "tiler" / "layers.json").read_text(encoding="utf-8"))
    return {s["name"]: s for s in doc["steps"]}


# Metres of a pixel of the aerial photo in a new workspace
PHOTO_RES = 0.25


def steps_of(profile: str, blender: bool, steps: dict[str, dict] | None = None) -> list[str]:
    """The steps of a whole run."""
    steps = steps or load_steps()
    return [n for n, s in steps.items() if profile in s["profiles"] and (blender or n not in ("blender", "district"))]


def needs(name: str, chosen: list[str], steps: dict[str, dict]) -> set[str]:
    """The steps among `chosen` that have to be done before this one, directly or through steps that are not chosen."""
    out, seen, todo = set(), set(), [name]
    while todo:
        for a in steps[todo.pop()]["after"]:
            for b in [n for n, s in steps.items() if s["kind"] == "layer"] if a == "layers" else [a]:
                if b in seen:
                    continue
                seen.add(b)
                if b in chosen:
                    out.add(b)
                else:
                    todo.append(b)
    return out


# ---- what is out of date -----------------------------------------------------------------------------------------------
def file_hash(p: Path) -> str:
    h = 0xCBF29CE484222325     # FNV-1a, as in tiler/src/stage.cpp
    for b in p.read_bytes():
        h = (h ^ b) * 0x100000001B3 & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


def look(command: list[str]) -> list[str]:
    """The options of a tiler command that decide how the layer looks."""
    out, skip = [], False
    for a in command:
        if skip:
            skip = False
        elif a in IGNORED:
            skip = True
        elif a != "--resume":
            out.append(a)
    return out


def why_outdated(layer: dict, out: Path, build: dict, districts: dict, command: list[str]) -> str:
    """Why the layer in the tileset is not what would be made now; "" when it is up to date."""
    try:
        note = json.loads((out / ".built" / f"{layer['name']}.json").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return "never made"
    if note["drawn"] and not (out / layer["name"] / "tileset.json").exists():
        return "it is gone"
    newer = [s for s in layer["reads"] if s in build and note["build"].get(s) != build[s].get("built_at", "")]
    if newer:
        return "newer map data: " + ", ".join(newer)
    if note["districts"] != districts:
        return "other detailed districts"
    if note["options"] != look(command):
        return "other options"
    return ""


# ---- status file -------------------------------------------------------------------------------------------------------
class Status:
    """How far the run is, for other programs: {"state": running, done, failed or stopped, "pid", "started", "ended", "steps": {name: {"state": pending, running,
    done or failed, "started", "seconds", "detail"}}, "warnings"}. Always a whole file."""

    def __init__(self, path: Path, steps: list[str]):
        self.path, self.lock = path, threading.RLock()
        self.doc = {"state": "running", "pid": os.getpid(), "started": time.time(), "ended": None,
                    "steps": {s: {"state": "pending"} for s in steps}, "warnings": []}
        path.parent.mkdir(parents=True, exist_ok=True)
        self.save()

    def save(self):
        with self.lock:
            tmp = self.path.with_name(self.path.name + ".part")
            tmp.write_text(json.dumps(self.doc, indent=1), encoding="utf-8")
            for attempt in range(20):     # (Windows: somebody may be reading it)
                try:
                    os.replace(tmp, self.path)
                    return
                except PermissionError:
                    time.sleep(0.05)

    def step(self, name: str, **values):
        with self.lock:
            if any(self.doc["steps"][name].get(k) != v for k, v in values.items()):
                self.doc["steps"][name].update(values)
                self.save()

    def end(self, state: str, warnings: list[str]):
        with self.lock:
            self.doc.update(state=state, ended=time.time(), warnings=warnings)
            self.save()


# ---- the run -----------------------------------------------------------------------------------------------------------
class Failed(Exception):
    pass


def memory_gb() -> float:
    try:
        if WINDOWS:
            import ctypes

            class Memory(ctypes.Structure):
                _fields_ = [("length", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [(n, ctypes.c_ulonglong) for n in "abcdefg"]
            m = Memory(length=ctypes.sizeof(Memory))
            ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m))
            return m.a / 2**30
        return os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") / 2**30
    except (OSError, ValueError, AttributeError):
        return 8.0


def default_jobs() -> int:
    """Every layer uses all processors for its tiles, but reads the map and writes the lists with one: two at a time keep four
    processors busy. Each one holds its whole area in memory."""
    return max(1, min(4, (os.cpu_count() or 4) // 2, int(memory_gb() // 7)))


class Run:
    def __init__(self, a: argparse.Namespace):
        self.a = a
        self.steps = load_steps()
        self.bin = ROOT / ".venv" / ("Scripts" if WINDOWS else "bin")
        exe = ".exe" if WINDOWS else ""
        self.python = str(self.bin / f"python{exe}")
        self.fetch = str(self.bin / f"{FETCHERS[a.country]}{exe}")
        self.tiler = a.tiler or str(ROOT / "tiler" / "build" / ("release/tiler.exe" if WINDOWS else "linux/tiler"))
        self.region = ROOT / "regions" / a.country
        self.ws, self.out = ROOT / "ws" / a.name, ROOT / "tiles" / a.name
        self.profile = "lowres" if a.low_res else "full"
        self.blender = self.detailed()
        self.env = dict(os.environ, PYTHONUNBUFFERED="1", PYTHONIOENCODING="utf-8")
        # the validator holds the whole tile tree: large areas (~200k tiles) run out of Node's default heap
        self.env.setdefault("NODE_OPTIONS", "--max-old-space-size=12288")
        if WINDOWS:
            self.env["PATH"] = r"C:\Program Files\nodejs;" + self.env.get("PATH", "")
        self.print_lock = threading.Lock()
        self.status: Status | None = None
        self.running: list[subprocess.Popen] = []

    def detailed(self) -> bool:
        """Whether this tileset has detailed districts. Single steps of a tileset that is there go on with what it has: a new terrain with holes for
        districts that it does not show, or the other way round, would spoil it."""
        if self.a.low_res or self.a.buildings:
            return self.a.buildings == "detailed" and not self.a.low_res
        if self.a.only and not self.a.district and not {"blender", "district"} & {s for x in self.a.only for s in x.split(",")}:
            for p in (self.out / ".built").glob("*.json"):
                try:
                    return "--detail" in json.loads(p.read_text(encoding="utf-8"))["options"]
                except (OSError, ValueError, KeyError):
                    pass
        return True

    # -- commands --
    def words(self) -> dict[str, list[str]]:
        """What the words in capitals in tiler/layers.json stand for."""
        a, assets = self.a, ROOT / "assets"
        mask = [x for e in a.exclude for x in ("--exclude", str(ROOT / "ws" / e))] if a.low_res else ["--clip", str(self.ws)]
        # mesh grid close to the DEM step: ~19 m (25 m DEM) or ~5 m (5 m DEM); a 25 m DEM does not need 0.5 m of mesh tolerance
        leaf = a.leaf_level or (14 if a.low_res else 18 if self.photo_res() < 0.4 else 17)
        terrain = ["--leaf-level", str(leaf), "--geom-level", "12" if a.low_res else "14",
                   "--mesh-error", "2" if a.low_res else "0.5", "--tex", "256", *mask]
        if a.raw_photo:
            terrain += ["--raw-photo"]
        if a.low_res:
            terrain += ["--road-clearance", "0"]    # no roads layer: no extra detail kept under roads
        zones, profiles = self.region / "zones" / "zones.geojson", self.region / "zones" / "profiles.json"
        looks = (["--profiles", str(profiles)] if profiles.exists() else []) + (["--zones", str(zones)] if zones.exists() else []) + \
            (["--profile", a.building_profile] if a.building_profile else [])
        return {"MASK": mask, "LOWRES_MASK": mask if a.low_res else [], "TERRAIN": terrain, "PROFILES": looks, "PROFILES_ONLY": looks[:2] if profiles.exists() else [],
                "EXCLUDE": [x for e in a.exclude for x in ("--exclude", str(ROOT / "ws" / e))],
                "SIDEWALKS": ["--sidewalks"] if a.sidewalks else []}

    def photo_res(self) -> float:
        """Metres of a pixel of the aerial photo: what the workspace was made with, or what it will be made with."""
        manifest = self.ws / "manifest.json"
        if not self.a.photo_res and manifest.exists():
            said = json.loads(manifest.read_text(encoding="utf-8")).get("workspace", {}).get("pnoa_res_m")
            if said:
                return float(said)
        return self.a.photo_res or PHOTO_RES

    def common(self, layer: str = "") -> list[str]:
        """Options that every layer gets; the few hundred pictures of a district always stay compressed on the graphics card."""
        out = ([] if self.a.no_pack else ["--meshopt"]) + (["--ktx2"] if self.a.compress or layer == "district" else [])
        return out + (["--detail", "all"] if self.blender else [])    # every layer leaves the districts' ground free

    def layer_command(self, name: str) -> list[str]:
        words, args = self.words(), []
        for x in self.steps[name]["args"]:
            args += words[x[1:-1]] if re.fullmatch(r"\{[A-Z_]+\}", x) else [str(Path(x.replace("{assets}", str(ROOT / "assets"))))]
        return [self.tiler, *self.common(name), name, "--ws", str(self.ws), "--out", str(self.out), *args]

    # -- running --
    def say(self, text: str, step: str = "", together: bool = False):
        with self.print_lock:
            print(f"{step + ' | ' if together else ''}{text}", flush=True)

    def call(self, cmd: list[str], step: str, together: bool = False, check: bool = True) -> int:
        """Runs a program, passes its output on and keeps the last line that says what it is at."""
        p = subprocess.Popen(cmd, cwd=ROOT, env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace")
        self.running.append(p)
        try:
            for line in p.stdout:
                line = line.rstrip()
                self.say(line, step, together)
                m = re.match(r"^\[(?:build )?(\w+)\]\s*$", line)     # the source or build step of the fetcher
                if m and self.status:
                    self.status.step(step, detail=m.group(1))
            code = p.wait()
        finally:
            self.running.remove(p)
        if code and check:
            raise Failed(f"{step} failed ({code})")
        return code

    def do(self, name: str, resume: bool, together: bool):
        kind = self.steps[name]["kind"]
        again = ["--resume"] if resume else []
        if kind == "fetch":
            if name == "init":
                self.call([self.fetch, "init", "--aoi", str(ROOT / self.a.aoi), "--ws", str(self.ws), "--profile", self.profile,
                           *([] if self.a.low_res else ["--ortho-res", str(self.photo_res())]),
                           *([] if self.a.horizon is None else ["--horizon", str(self.a.horizon)]),
                           *([] if self.a.around is None else ["--around", str(self.a.around)])], name)
            else:
                self.call([self.fetch, name, "--ws", str(self.ws), *(again if name == "build" else [])], name)
        elif name == "blender":
            self.make_districts()
        elif name == "query":     # after every change of a layer (contract/query.md)
            self.call([self.tiler, "query", "--out", str(self.out)], name)
        elif name == "assemble":
            self.assemble()
        elif name == "check":     # a list of places to look at, never a reason to stop
            self.call([self.python, str(ROOT / "tools" / "check_objects.py"), "--ws", str(self.ws), "--out", str(self.out)], name, check=False)
        else:
            self.call(self.layer_command(name) + (again if name == "terrain" else []), name, together)

    def find_blender(self) -> list[str]:
        """How the generator is told where Blender is; nothing when it is the package bpy in our own Python."""
        blender = self.a.blender or shutil.which("blender")
        if not blender and WINDOWS:
            found = Path(os.environ.get("ProgramFiles", r"C:\Program Files"), "Blender Foundation").glob("*/blender.exe")
            blender = max(found, key=lambda p: [int(n) for n in re.findall(r"\d+", p.parent.name)], default=None)
        if blender:
            return ["--blender", str(blender)]
        if any(self.bin.parent.glob("**/site-packages/bpy")):
            return []
        raise Failed("the detailed buildings need Blender 5.3: install it from blender.org, or say where it is (--blender <executable>). "
                     "Without it: --buildings simple")

    def make_districts(self):
        blender = self.find_blender()
        generator = ROOT / "external" / "blender_procedural_generation"
        tool = [self.python, str(ROOT / "tools" / "district.py")]
        if self.a.generator != "as-is":
            self.call([*tool, "--take", self.a.generator], "blender")
        # what the generator needs besides Blender (quick when it is already there)
        self.call([self.python, "-m", "pip", "install", "--quiet", "--disable-pip-version-check", "-r", str(generator / "requirements.txt")], "blender")
        zones = self.region / "zones" / "zones.geojson"
        common = [*tool, "--ws", str(self.ws), *blender, *(["--zones", str(zones)] if zones.exists() else [])]
        kept = self.ws / "detail" / "districts_of_run.txt"
        kept.parent.mkdir(parents=True, exist_ok=True)
        kept.write_text("", encoding="utf-8")
        for d in self.a.district or [None]:     # (none named: the drawn zones, or the area itself)
            self.call([*common, "--made", str(kept), *(["--district", str(ROOT / d)] if d else [])], "blender")
        # the districts of this run are the ones in the tileset. Only now: a failure above leaves the earlier ones as they were
        names = set(kept.read_text(encoding="utf-8").split("\n"))
        for p in (self.ws / "detail").glob("*/district.json"):
            if p.parent.name not in names:
                p.unlink()
        kept.unlink()

    def assemble(self):
        if not self.blender and (self.out / "district").exists():     # of an earlier run with detailed buildings
            shutil.rmtree(self.out / "district")
            (self.out / ".built" / "district.json").unlink(missing_ok=True)
        self.take_along()
        # the look of the viewer: github.com/Sanmopre/talos-style. Not worth stopping for: without it the viewer only looks bare
        style = ROOT / "external" / "talos-style" / "web"
        self.say(f"style: {submodule.take(style.parent)[1]}")
        validator = f'"{ROOT / "tools" / "node_modules" / ".bin" / ("3d-tiles-validator" + (".cmd" if WINDOWS else ""))}"' \
            f' --optionsFile "{ROOT / "tools" / "validator_options.json"}"'    # (without the notes per tile: ~200k tiles overflow the report)
        self.call([self.tiler, *self.common(), "assemble", "--out", str(self.out), "--validator", validator,
                   *(["--style", str(style)] if (style / "talos.css").exists() else [])], "assemble")

    def take_along(self):
        """What a client reads beside the tiles: the greenness of every month (norm/seasons), what places and streets are called (contract/names.md),
        the sea's colours and the floods (docs/guide/water.md)."""
        for name, index in (("seasons", "seasons.json"), ("names", "index.json"), ("sea", "sea.json"), ("flood", "flood.json")):
            made, there = self.ws / "norm" / name, self.out / name
            if there.exists():
                shutil.rmtree(there)
            if (made / index).exists():
                shutil.copytree(made, there)

    # -- what to run --
    def workspace(self) -> dict:
        try:
            return json.loads((self.ws / "manifest.json").read_text(encoding="utf-8"))
        except OSError:
            return {}

    def outdated(self) -> dict[str, str]:
        """The layers of this run that are out of date, and why."""
        build = self.workspace().get("build", {})
        districts = {p.parent.name: file_hash(p) for p in sorted((self.ws / "detail").glob("*/district.json"))} if self.blender else {}
        out = {}
        for n in steps_of(self.profile, self.blender, self.steps):
            if self.steps[n]["kind"] == "layer":
                why = why_outdated(self.steps[n], self.out, build, districts, self.layer_command(n)[1:])
                if why:
                    out[n] = why
        return out

    def choose(self) -> list[str]:
        every = steps_of(self.profile, self.blender, self.steps)
        only = [s for x in self.a.only for s in x.split(",") if s]
        if not only:
            return every
        if only == ["changed"]:
            old = self.outdated()
            for n, why in old.items():
                self.say(f"out of date: {n} ({why})")
            if not old and (self.out / "tileset.json").exists():
                return []
            return [n for n in every if n in old or n in ("query", "assemble", "check")]
        unknown = [s for s in only if s not in self.steps]
        if unknown:
            raise Failed(f"unknown steps: {', '.join(unknown)} (known: {', '.join(self.steps)})")
        return [n for n in every if n in only]

    def warnings(self) -> list[str]:
        out = []
        m = self.workspace()
        last = {l["source"]: l["summary"] for l in m.get("fetch_log", [])}
        bad = [s for s, r in last.items() if isinstance(r, dict) and (r.get("error") or r.get("failed"))]
        if bad:
            out.append(f"these sources could not be downloaded, or not whole: {', '.join(bad)}. Run the step fetch again, then build and --only changed")
        if self.out.exists() and (self.out / ".built").exists():
            old = {n: w for n, w in self.outdated().items() if w != "never made"}
            if old:
                why = {w: ", ".join(n for n in old if old[n] == w) for w in dict.fromkeys(old.values())}
                out.append("layers that are out of date: " + "; ".join(f"{names} ({w})" for w, names in why.items()) + ". --only changed makes them again")
        return out

    def run(self) -> int:
        chosen = self.choose()
        if "blender" in chosen:
            self.find_blender()     # (says at once when it is missing, not after an hour of downloads)
        if not chosen:
            self.say("everything is up to date")
            return 0
        self.status = Status(Path(self.a.status) if self.a.status else self.ws.parent / "_status" / f"{self.a.name}.json", chosen)
        jobs, first = self.a.jobs or default_jobs(), chosen[0]
        left, busy, done, error = list(chosen), {}, set(), None
        stop = self.status.path.with_name(self.status.path.name + ".stop")
        with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
            try:
                while left or busy:
                    for n in list(left) if not error and not stop.exists() else []:
                        if len(busy) < jobs and needs(n, chosen, self.steps) <= done:
                            left.remove(n)
                            busy[pool.submit(self.timed, n, self.a.resume and n == first, jobs > 1 and self.steps[n]["kind"] == "layer")] = n
                    if not busy:
                        break
                    for f in wait(busy, return_when=FIRST_COMPLETED).done:
                        n = busy.pop(f)
                        if f.exception():
                            error = error or f.exception()
                            self.say(f"!! {f.exception()}")
                        else:
                            done.add(n)
            except KeyboardInterrupt:
                for p in list(self.running):     # (the pool waits for its threads, and they for these)
                    p.terminate()
                self.status.end("failed", [])
                raise
        notes = self.warnings()
        for w in notes:
            self.say(f"WARNING {w}")
        self.status.end("failed" if error else "stopped" if left else "done", notes)
        if error:
            self.say(f"stopped: {error}. The layers made before are as they were; not done: {', '.join(n for n in chosen if n not in done)}")
            return 1
        if left:
            self.say(f"stopped as asked. Left: {', '.join(left)}")
            return 3
        self.say(f'view: python -m http.server 8000 --directory "{self.out}"  ->  http://localhost:8000/viewer/')
        return 0

    def timed(self, name: str, resume: bool, together: bool):
        t = time.time()
        self.say(f"== {name}")
        self.status.step(name, state="running", started=t)
        try:
            self.do(name, resume, together)
        except BaseException as e:
            self.status.step(name, state="failed", seconds=round(time.time() - t, 1), error=str(e))
            raise
        self.status.step(name, state="done", seconds=round(time.time() - t, 1))
        self.say(f"   {time.time() - t:.1f}s", name, together)


def arguments(argv=None) -> argparse.Namespace:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    split = lambda s: [x for x in s.split(",") if x]
    p.add_argument("--country", default="es", choices=list(FETCHERS), help="the fetcher and the regional inputs, regions/<country>/")
    p.add_argument("--aoi", default="", help="GeoJSON polygon in WGS84 (default: test_aoi.geojson of the country)")
    p.add_argument("--name", default="manzanares", help="name of the workspace (ws/) and the tileset (tiles/)")
    p.add_argument("--only", type=split, default=[], help="just these steps, or: changed")
    p.add_argument("--resume", action="store_true")
    p.add_argument("--jobs", type=int, default=0)
    p.add_argument("--status")
    p.add_argument("--low-res", action="store_true", help="background terrain for large areas: ~25 m elevation, ~4 m imagery, no assets")
    p.add_argument("--exclude", type=split, default=[], help="with --low-res: workspaces whose area is cut out of the terrain")
    p.add_argument("--horizon", type=float, default=None, metavar="KM",
                   help="how far the land around the area goes (default 200); 0: none, for an area inside another one's land")
    p.add_argument("--around", type=float, default=None, metavar="KM",
                   help="how far towns and woods stand on that land (default 25); 0: none")
    p.add_argument("--leaf-level", type=int, default=0, help="deepest imagery level (default: what the photo is good for, "
                   "18 at 0.25 m, 17 at 0.5 m; 14 with --low-res)")
    p.add_argument("--photo-res", type=float, default=0.0, metavar="M",
                   help="metres of a pixel of the aerial photo: 0.25 (default) is what PNOA has, 0.5 takes a quarter of the space; "
                        "a workspace that is there keeps its own")
    p.add_argument("--raw-photo", action="store_true", help="the aerial photo as it was taken, with its own shadows and cars")
    p.add_argument("--building-profile", default="", help="profile outside the zones (regions/<country>/zones/profiles.json)")
    p.add_argument("--compress", action="store_true", help="pictures as KTX2: much less memory on the graphics card")
    p.add_argument("--no-pack", action="store_true", help="geometry as plain numbers, twice the size: for clients without EXT_meshopt_compression")
    p.add_argument("--sidewalks", action="store_true", help="raised sidewalks along town streets")
    p.add_argument("--buildings", choices=["detailed", "simple", "blender"], default="",
                   help="detailed (the default; blender is its old name): the zones drawn on the map are made with Blender, and simple buildings stand around them; "
                        "simple: only those")
    p.add_argument("--district", type=split, default=[], help="regions/<country>/districts/*.json (default: the zones drawn on the map, or the area itself)")
    p.add_argument("--blender", default="", help="the Blender executable")
    p.add_argument("--generator", choices=["recorded", "newest", "as-is"], default="recorded",
                   help="version of the Blender generator: the one recorded in this repository (tested, makes the same again), the newest, or the one that is there")
    p.add_argument("--tiler", default="", help=argparse.SUPPRESS)
    a = p.parse_args(argv)
    a.buildings = "detailed" if a.buildings == "blender" else a.buildings
    a.aoi = a.aoi or f"regions/{a.country}/examples/test_aoi.geojson"
    if WINDOWS is False:
        a.aoi, a.district = a.aoi.replace("\\", "/"), [d.replace("\\", "/") for d in a.district]
    return a


def main(argv=None) -> int:
    for s in (sys.stdout, sys.stderr):
        s.reconfigure(encoding="utf-8", errors="replace")
    try:
        return Run(arguments(argv)).run()
    except Failed as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
