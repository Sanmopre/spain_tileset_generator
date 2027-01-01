"""atlas: a local map of what the project holds, and a launcher for the pipeline.

    .venv\\Scripts\\python.exe tools\\atlas\\atlas.py [--port 8765] [--no-browser]      (Linux: .venv/bin/python tools/atlas/atlas.py)

Shows on a map (Leaflet, OSM or PNOA background): every workspace under ws\\ (full and lowres AOIs, buffered extent,
chunk grid with the download state of each chunk), the tilesets under tiles\\ and their layers, the building zones
(regions\\es\\zones\\zones.geojson), the landmarks (regions\\es\\landmarks\\landmarks.yaml), the airports and power lines of the workspace
databases, and the hand-drawn aeroway overrides. "Area types" draws the zones: which style of the Blender generator each
one gets and how it blends into its neighbours (zones.js; the rule is in style_zones.js). Draw or load an AOI to estimate it (buffer, chunks, download size from
the workspaces already fetched) and start tools/pipeline.py on it; or rebuild some steps of a workspace. Jobs run one
at a time, in order; they can be paused, and resumed later, also after a restart of atlas or of the computer; the page follows each one: the step it is on, the chunks fetched per source, the build step, the
files written by each tiler layer at work, and the end of the log. Jobs and their logs are kept in ws\\_atlas\\jobs.

Standard library HTTP server; reads the workspaces with the fetcher environment (pyogrio, shapely, pyproj, yaml).
"""
from __future__ import annotations

import argparse
import ipaddress
import json
import mimetypes
import os
import queue
import re
import signal
import socket
import subprocess
import sys
import threading
import time
import uuid
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, unquote, urlparse

import numpy as np
import pyogrio
import shapely
import yaml
from pyproj import Transformer

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "fetch-core" / "src"))
sys.path.insert(0, str(ROOT / "spain-fetch" / "src"))
sys.path.insert(0, str(ROOT / "tools"))
import district  # noqa: E402
import pipeline  # noqa: E402
import submodule  # noqa: E402
from fetch_core.grid import Chunk, buffer_aoi, chunks_for, read_aoi  # noqa: E402
from spain_fetch import config  # noqa: E402

REGION = ROOT / "regions" / "es"   # the Spanish fetcher's regional inputs: zones, landmarks, overrides, examples

WS_DIR, TILES_DIR = ROOT / "ws", ROOT / "tiles"
JOBS_DIR = WS_DIR / "_atlas" / "jobs"
HERE = Path(__file__).resolve().parent
STYLE = ROOT / "external" / "talos-style"   # how the page looks: github.com/Sanmopre/talos-style
TO_GEO = Transformer.from_crs(config.WORK_CRS, config.GEO_CRS, always_xy=True)
NAME_RE = re.compile(r"^[a-z0-9][a-z0-9_]{1,40}$")
CHUNK_SOURCES = {"mdt": "tif", "pnoa": "tif", "siose": "gpkg"}
STEPS = pipeline.load_steps()               # tiler/layers.json, the one list of steps
STEPS_FULL, STEPS_LOWRES = pipeline.steps_of("full", True, STEPS), pipeline.steps_of("lowres", False, STEPS)
STEPS_BLENDER = {"blender", "district"}     # only with detailed buildings
TILER_LAYERS = {n for n, s in STEPS.items() if s["kind"] == "layer"}
STOPPED = 3                                 # exit code of a pipeline that was asked to begin no further step
LOG_TAIL = 16384                            # bytes of the end of a log that the page shows


# ---- small caches --------------------------------------------------------------------------------------------------
_cache: dict = {}
_cache_lock = threading.Lock()


def cached(key, stamp, fn):
    """fn() once per (key, stamp): stamp is a file mtime or a time bucket."""
    with _cache_lock:
        hit = _cache.get(key)
        if hit and hit[0] == stamp:
            return hit[1]
    value = fn()
    with _cache_lock:
        _cache[key] = (stamp, value)
    return value


def mtime(p: Path) -> float:
    try:
        return p.stat().st_mtime
    except OSError:
        return 0.0


def read_json(p: Path):
    return cached(("json", str(p)), mtime(p), lambda: json.loads(p.read_text(encoding="utf-8")))


def to_geo(g):
    return shapely.transform(g, lambda xy: np.column_stack(TO_GEO.transform(xy[:, 0], xy[:, 1])))


def count_files(d: Path) -> int:
    def walk():
        n = 0
        stack = [d]
        while stack:
            try:
                with os.scandir(stack.pop()) as it:
                    for e in it:
                        if e.is_dir(follow_symlinks=False):
                            stack.append(Path(e.path))
                        else:
                            n += 1
            except OSError:
                pass
        return n
    return cached(("count", str(d)), int(time.time() / 4), walk)


# ---- workspaces and tilesets ---------------------------------------------------------------------------------------
def workspaces() -> list[Path]:
    return sorted(p for p in WS_DIR.iterdir() if (p / "manifest.json").exists()) if WS_DIR.exists() else []


def db_path(ws: Path) -> Path:
    return ws / "db" / f"ws_{ws.name.replace('-', '_')}.gpkg"


def db_layers(ws: Path) -> dict:
    db = db_path(ws)
    if not db.exists():
        return {}

    def read():
        out = {}
        for name, _ in pyogrio.list_layers(db):
            try:
                out[str(name)] = int(pyogrio.read_info(db, layer=name)["features"])
            except Exception:
                pass
        return out
    return cached(("layers", str(db)), mtime(db), read)


def source_progress(m: dict) -> dict:
    """Per source: chunks done / failed (from the manifest; the files themselves are not opened)."""
    chunks = set(m["chunks"])
    sources = m["workspace"].get("sources", config.ALL_SOURCES)
    out = {}
    for s in sources:
        done = {v.get("chunk") for v in m["files"].values() if v.get("source") == s}
        failed = {v.get("chunk") for v in m["failures"].values() if v.get("source") == s}
        if s in CHUNK_SOURCES:
            out[s] = {"done": len(done & chunks), "failed": len((failed - done) & chunks), "total": len(chunks)}
        else:
            out[s] = {"files": sum(1 for v in m["files"].values() if v.get("source") == s), "failed": len(failed)}
    return out


def tileset_info(name: str) -> dict | None:
    d = TILES_DIR / name
    if not d.is_dir():
        return None
    layers = {}
    for sub in sorted(d.iterdir()):
        t = sub / "tileset.json"
        if sub.is_dir() and t.exists():
            try:
                doc = read_json(t)
            except Exception:
                continue
            extras = doc.get("asset", {}).get("extras", {})
            stats = {k: v for k, v in extras.items() if isinstance(v, (int, float)) and not isinstance(v, bool)}
            layers[sub.name] = {"stats": stats, "built": mtime(t)}
    root = d / "tileset.json"
    info = {"name": name, "layers": layers, "assembled": root.exists(), "viewer": (d / "viewer" / "index.html").exists()}
    if root.exists():
        try:
            r = read_json(root)["root"]["boundingVolume"].get("region")
            if r:
                info["bounds"] = [np.degrees(r[0]), np.degrees(r[1]), np.degrees(r[2]), np.degrees(r[3])]
        except Exception:
            pass
        rep = d / "validation_report.json"
        if rep.exists():
            try:
                v = read_json(rep)
                info["validation"] = {k: v.get(k) for k in ("numErrors", "numWarnings", "numInfos")}
            except Exception:
                pass
        objects = d / "report" / "objects.geojson"          # false objects (tools/check_objects.py)
        if objects.exists():
            try:
                info["objects"] = read_json(objects)["counts"]
            except Exception:
                pass
    return info


def ws_info(ws: Path) -> dict:
    m = read_json(ws / "manifest.json")
    w = m["workspace"]
    aoi = read_json(ws / "aoi.geojson")
    files_bytes = sum(v.get("bytes", 0) for v in m["files"].values())
    return {
        "name": ws.name,
        "profile": w.get("profile", "full"),
        "aoi": aoi,
        "aoi_km2": w.get("aoi_area_km2"),
        "buffer_m": w.get("buffer_m"),
        "chunks": len(m["chunks"]),
        "pnoa_res_m": w.get("pnoa_res_m"),
        "dem_res_m": w.get("dem_res_m"),
        "sources": source_progress(m),
        "download_mb": round(files_bytes / 1e6, 1),
        "build": {k: {"at": v.get("built_at"), "seconds": v.get("seconds")} for k, v in m.get("build", {}).items()},
        "build_steps": (config.PROFILES.get(w.get("profile", "full")) or {}).get("build_steps", []),
        "db": db_layers(ws),
        "tiles": tileset_info(ws.name),
        "detailed": "--detail" in made_options(ws.name) if (TILES_DIR / ws.name / ".built").exists() else None,
    }


def state() -> dict:
    wss = [ws_info(p) for p in workspaces()]
    names = {w["name"] for w in wss}
    others = [tileset_info(p.name) for p in sorted(TILES_DIR.iterdir()) if p.is_dir() and p.name not in names] \
        if TILES_DIR.exists() else []
    return {"workspaces": wss, "tilesets": [t for t in others if t], "jobs": JOBS.list(),
            "steps": {"full": STEPS_FULL, "lowres": STEPS_LOWRES}, "layers": sorted(TILER_LAYERS, key=list(STEPS).index),
            "profiles": list(config.PROFILES), "building_profiles": building_profiles(), "detail_radius": MAX_DETAIL_M, "estimate_rates": rates()}


def made_options(name: str) -> set[str]:
    """Every option that a layer of a tileset was made with, but for the district's own."""
    seen = set()
    for p in (TILES_DIR / name / ".built").glob("*.json"):
        if p.stem == "district":    # always packed, and its pictures always compressed
            continue
        try:
            seen.update(json.loads(p.read_text(encoding="utf-8"))["options"])
        except (OSError, ValueError, KeyError):
            pass
    return seen


def made_with(name: str) -> list[str]:
    """The options that the layers of a tileset were made with and the page does not ask for: a rebuilt layer has to match the others."""
    seen = made_options(name)
    plain = ["--no-pack"] if seen and "--meshopt" not in seen else []
    return plain + [ours for theirs, ours in (("--ktx2", "--compress"), ("--sidewalks", "--sidewalks"), ("--raw-photo", "--raw-photo")) if theirs in seen]


def district_file(name: str, d: dict, aoi: dict) -> str:
    """Writes the district of detailed buildings of a workspace, for the pipeline (--district)."""
    p = REGION / "districts" / f"{name}.json"
    p.parent.mkdir(exist_ok=True)
    if d.get("airport"):                    # the whole airport in the area (tools/airport.py)
        share = float(d.get("aircraft", 0.5))
        if not 0 <= share <= 1:
            raise ValueError("airport: the share of the stands with an aircraft must be between 0 and 1")
        p = p.with_name(f"{name}_airport.json")
        p.write_text(json.dumps({"kind": "airport", "name": f"{name}_airport", "aircraft": share}, indent=1) + "\n", encoding="utf-8")
        return str(p.relative_to(ROOT))
    try:
        shape = read_aoi(aoi)
        c = shape.centroid if shape.contains(shape.centroid) else shape.representative_point()     # no spot marked: the middle
        (lon, lat), radius, middle = (float(v) for v in d.get("center") or (c.x, c.y)), float(d["radius"]), float(d.get("middle", 150))
    except (KeyError, TypeError, ValueError):
        raise ValueError("district: a center [lon, lat] and a radius are needed")
    if not 30 <= radius <= MAX_DETAIL_M:
        raise ValueError(f"district: the radius must be between 30 and {MAX_DETAIL_M} m")
    if not 0 <= middle <= MAX_MIDDLE_M:
        raise ValueError(f"district: the ring around it must be between 0 and {MAX_MIDDLE_M} m wide")
    if not shape.contains(shapely.Point(lon, lat)):
        raise ValueError("the spot of the detailed buildings is outside the area")
    p.write_text(json.dumps({"name": name, "center": [round(lon, 7), round(lat, 7)], "radius": radius, "middle": middle}, indent=1) + "\n", encoding="utf-8")
    return str(p.relative_to(ROOT))


def detailed_ground(shape) -> dict:
    """What tools/district.py will make of an area (lon/lat) without a marked spot: {"zones": names, "km2", "blocks" of 100 m}."""
    z = REGION / "zones" / "zones.geojson"
    whole = False
    drawn, outside = district.zones_of(shape, config.WORK_CRS, z if z.exists() else None)
    if drawn:
        ground = shapely.union_all([g for *_, g in drawn])
    elif outside:
        ground = buffer_aoi(shape, 0, config.WORK_CRS)[0]
        whole = ground.area <= district.WHOLE_KM2 * 1e6
        if not whole:      # its densest spot, with the ring around it
            ground = shapely.Point(0, 0).buffer(district.MIDDLE_RADIUS + 150)
    else:
        ground = shapely.Polygon()
    blocks = ground.buffer(50).area / 1e4 if not ground.is_empty else 0      # (they reach over the edge)
    return {"zones": [n for n, *_ in drawn], "km2": round(ground.area / 1e6, 2), "blocks": int(np.ceil(blocks)), "whole": whole}


def building_profiles() -> list[str]:
    p = REGION / "zones" / "profiles.json"
    try:
        return list(read_json(p).get("profiles", {}))
    except Exception:
        return []


def rates() -> dict:
    """Downloaded MB per chunk by workspace profile, from the workspaces fetched so far (for estimates)."""
    def compute():
        acc = {}
        for ws in workspaces():
            m = read_json(ws / "manifest.json")
            if not m["chunks"]:
                continue
            prof = m["workspace"].get("profile", "full")
            mb = sum(v.get("bytes", 0) for v in m["files"].values() if v.get("chunk")) / 1e6
            n = len({v.get("chunk") for v in m["files"].values() if v.get("chunk")})
            if n:
                a = acc.setdefault(prof, [0.0, 0])
                a[0] += mb
                a[1] += n
        return {k: round(v[0] / v[1], 2) for k, v in acc.items()}
    return cached("rates", int(time.time() / 60), compute)


def chunk_features(name: str) -> dict:
    ws = WS_DIR / name
    m = read_json(ws / "manifest.json")
    sources = [s for s in m["workspace"].get("sources", config.ALL_SOURCES) if s in CHUNK_SOURCES]
    by = {s: ({v.get("chunk") for v in m["files"].values() if v.get("source") == s},
              {v.get("chunk") for v in m["failures"].values() if v.get("source") == s}) for s in sources}
    feats = []
    for cid in m["chunks"]:
        x0, y0, x1, y1 = Chunk.parse(cid).bounds()
        st = {s: "done" if cid in by[s][0] else "failed" if cid in by[s][1] else "missing" for s in sources}
        vals = set(st.values())
        overall = "failed" if "failed" in vals else "done" if vals == {"done"} else "missing" if vals == {"missing"} \
            else "partial"
        g = to_geo(shapely.box(x0, y0, x1, y1))
        feats.append({"type": "Feature", "geometry": shapely.geometry.mapping(g),
                      "properties": {"id": cid, "state": overall, **st}})
    return {"type": "FeatureCollection", "features": feats}


# ---- database features (airports, power) ---------------------------------------------------------------------------
LAYER_SETS = {
    "airports": [("osm_aeroway_areas", ["osm_id", "aeroway", "ref", "name"]),
                 ("osm_aeroways", ["osm_id", "aeroway", "ref", "name", "width"]),
                 ("osm_aeroway_points", ["osm_id", "aeroway", "ref", "kind"])],
    "power": [("osm_power_lines", ["osm_id", "power", "voltage", "cables", "circuits", "name", "operator"]),
              ("osm_power_supports", ["osm_id", "power", "height"])],
    "infra": [("osm_railways", ["osm_id", "railway", "name", "electrified", "tracks", "bridge", "tunnel"]),
              ("osm_energy", ["osm_id", "power", "source", "voltage", "name", "operator"]),
              ("osm_greenhouses", ["osm_id", "kind", "name"])],
}


def db_features(kind: str) -> dict:
    """The layers of `kind` of every workspace database, merged by OSM id, in WGS84."""
    def read():
        seen, feats = set(), []
        for ws in workspaces():
            db = db_path(ws)
            have = db_layers(ws)
            for layer, cols in LAYER_SETS[kind]:
                if not have.get(layer):
                    continue
                meta, _, geoms, data = pyogrio.raw.read(db, layer=layer)
                fields = list(meta["fields"])
                idx = {c: fields.index(c) for c in cols if c in fields}
                gs = to_geo(shapely.from_wkb(geoms))
                if layer != "osm_power_supports" and layer != "osm_aeroway_points":
                    gs = shapely.simplify(gs, 0.00001)
                for i, g in enumerate(gs):
                    props = {"layer": layer, "ws": ws.name}
                    for c, j in idx.items():
                        v = data[j][i]
                        if isinstance(v, (float, np.floating)):
                            v = None if not np.isfinite(v) else float(v)
                        props[c] = v
                    k = (layer, props.get("osm_id"))
                    if k in seen:
                        continue
                    seen.add(k)
                    feats.append({"type": "Feature", "geometry": shapely.geometry.mapping(g), "properties": props})
        return {"type": "FeatureCollection", "features": feats}
    stamp = tuple(mtime(db_path(ws)) for ws in workspaces())
    return cached(("features", kind), stamp, read)


def overlays() -> dict:
    out = {"zones": None, "aeroway_overrides": [], "landmarks": []}
    z = REGION / "zones" / "zones.geojson"
    if z.exists():
        out["zones"] = read_json(z)
    for p in sorted((REGION / "overrides" / "aeroways").glob("*.geojson")):
        try:
            fc = read_json(p)
            out["aeroway_overrides"].append({"file": p.name, "description": fc.get("description", ""), "geojson": fc})
        except Exception:
            pass
    lm = REGION / "landmarks" / "landmarks.yaml"
    if lm.exists():
        doc = cached(("yaml", str(lm)), mtime(lm), lambda: yaml.safe_load(lm.read_text(encoding="utf-8")) or {})
        for e in doc.get("landmarks", []) or []:
            a = e.get("anchor") or {}
            if "lon" in a and "lat" in a:
                out["landmarks"].append({"id": e.get("id"), "name": e.get("name"), "model": e.get("model"),
                                         "lon": a["lon"], "lat": a["lat"], "visible_from_m": e.get("visible_from_m"),
                                         "attribution": e.get("attribution"), "license": e.get("license")})
    return out


# ---- area types (styles of the Blender generator) -------------------------------------------------------------------
STYLES = [("andalusian", "Andalusian city centre"), ("urban", "Urban area"), ("business", "Business district"),
          ("suburb", "Suburban zone"), ("village", "Village"), ("medieval", "Medieval old town"),
          ("industrial", "Industrial estate"), ("seaside", "Seaside promenade")]
MAX_DETAIL_M = 1000  # radius of a district of detailed buildings; a matter of patience (a block of 100 m takes Blender minutes)
MAX_MIDDLE_M = 500   # width of the ring around it without the closest level of detail
MAX_PREVIEW = 6000   # buildings coloured at once


def styles() -> dict:
    """The styles of the generator submodule (so new ones appear by themselves); the known eight without it."""
    found = {}
    for p in sorted(ROOT.glob("*/styles/*.json")) + sorted(ROOT.glob("*/*/styles/*.json")):
        try:
            d = read_json(p)
            if "buildings" in d:
                found.setdefault(p.stem, d.get("title", p.stem))
        except Exception:
            pass
    return {"styles": [{"name": k, "title": v} for k, v in (found.items() or STYLES)]}


def save_zones(doc: dict) -> dict:
    if doc.get("type") != "FeatureCollection" or not isinstance(doc.get("features"), list):
        raise ValueError("zones must be a GeoJSON FeatureCollection")
    known = {s["name"] for s in styles()["styles"]}
    for i, f in enumerate(doc["features"]):
        p = f.get("properties") or {}
        name = p.get("name") or f"zone {i + 1}"
        if not p.get("style") and not p.get("profile"):
            raise ValueError(f"{name}: choose a type")
        if p.get("buildings") not in (None, "detailed", "simple"):
            raise ValueError(f"{name}: buildings must be detailed or simple")
        if p.get("style") and p["style"] not in known:
            raise ValueError(f"{name}: unknown type {p['style']}")
        for k, hi in (("transition_m", 5000), ("mix", 1)):
            if k in p and not (isinstance(p[k], (int, float)) and 0 <= p[k] <= hi):
                raise ValueError(f"{name}: {k} must be between 0 and {hi}")
        g = shapely.geometry.shape(f.get("geometry") or {"type": "Polygon", "coordinates": []})
        if g.is_empty or g.geom_type not in ("Polygon", "MultiPolygon"):
            raise ValueError(f"{name}: not a polygon")
        if not g.is_valid:
            raise ValueError(f"{name}: its outline crosses itself")
    z = REGION / "zones" / "zones.geojson"
    tmp = z.with_suffix(".tmp")
    tmp.write_text(json.dumps(doc, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    os.replace(tmp, z)
    return {"saved": str(z.relative_to(ROOT)), "zones": len(doc["features"])}


def buildings_in(bbox: list[float]) -> dict:
    """Outlines of the workspaces' buildings in a lon/lat box, or null where nothing is fetched (or too much is in view)."""
    to_work = Transformer.from_crs(config.GEO_CRS, config.WORK_CRS, always_xy=True)
    x, y = to_work.transform([bbox[0], bbox[2], bbox[0], bbox[2]], [bbox[1], bbox[1], bbox[3], bbox[3]])
    box, out, seen = (min(x), min(y), max(x), max(y)), [], set()
    for ws in workspaces():
        if not db_layers(ws).get("osm_buildings"):
            continue
        # the reference of tools/district.py (building_ref): the cadastral one where there is one
        fields = [f for f in ("osm_id", "cadastre_ref") if f in pyogrio.read_info(db_path(ws), layer="osm_buildings")["fields"]]
        meta, _, geoms, data = pyogrio.raw.read(db_path(ws), layer="osm_buildings", columns=fields, bbox=box,
                                                max_features=MAX_PREVIEW + 1)
        named = dict(zip(meta["fields"], data))
        refs = [c if c not in (None, "") and c == c else o for o, c in zip(named["osm_id"], named.get("cadastre_ref", named["osm_id"]))]
        if len(geoms) > MAX_PREVIEW:
            return {"buildings": None}
        gs = shapely.from_wkb(geoms)
        at = to_geo(shapely.centroid(gs))
        for ref, g, c in zip(refs, to_geo(shapely.simplify(gs, 0.3)), at):
            if ref in seen or g is None or g.is_empty:
                continue
            seen.add(ref)
            for p in getattr(g, "geoms", [g]):
                out.append({"ref": str(ref), "x": c.x, "y": c.y,
                            "rings": [[[round(a, 6), round(b, 6)] for a, b in p.exterior.coords]]})
    return {"buildings": out or None}


def estimate(body: dict) -> dict:
    geom = read_aoi(body["aoi"])
    buf = float(body.get("buffer", config.DEFAULT_BUFFER_M))
    aoi_w, buf_w, buf_geo = buffer_aoi(geom, buf, config.WORK_CRS)
    chunks = chunks_for(buf_w)
    prof = body.get("profile", "full")
    rate = rates().get(prof)
    hits = []
    for ws in workspaces():
        try:
            aoi = read_aoi(read_json(ws / "aoi.geojson"))
            if aoi.intersects(geom):
                hits.append(ws.name)
        except Exception:
            pass
    return {"aoi_km2": round(aoi_w.area / 1e6, 2), "buffered_km2": round(buf_w.area / 1e6, 2), "chunks": len(chunks),
            "download_mb": round(rate * len(chunks)) if rate else None, "buffered": shapely.geometry.mapping(buf_geo),
            "overlaps": hits, "detailed": detailed_ground(geom)}


# ---- jobs -----------------------------------------------------------------------------------------------------------
class Jobs:
    """Runs of tools/pipeline.py, one at a time, in order.

    How far a run is stands in the status file that the pipeline writes; the steps done by earlier runs of the same job are kept
    in the job ("before"). A pause stops the running pipeline (its program and everything it started) and keeps the job: the
    files are in the workspace and the tileset. Resuming runs the steps that are left with --resume: downloaded chunks, finished
    build parts and written terrain tiles are kept, any other tiler layer that was being written starts over. "After this step"
    asks the pipeline to begin nothing new instead (the file <status>.stop), and loses nothing."""

    RESUMABLE = ("paused", "failed", "cancelled", "interrupted")

    def __init__(self):
        JOBS_DIR.mkdir(parents=True, exist_ok=True)
        self.lock, self.closing = threading.Lock(), False
        self.jobs: dict[str, dict] = {}
        self.procs: dict[str, subprocess.Popen] = {}
        self.q: queue.Queue = queue.Queue()
        for p in sorted(JOBS_DIR.glob("*.json")):
            try:
                j = json.loads(p.read_text(encoding="utf-8"))
            except Exception:
                continue
            if j["status"] == "running":   # atlas ended without closing: its pipeline may still be at work
                self._stop_leftover(j)
                j["status"], j["ended"] = "done" if self._complete(j) else "interrupted", j.get("ended") or time.time()
                self._save(j)
            elif j["status"] == "queued":
                j["status"] = "paused"
                self._save(j)
            self.jobs[j["id"]] = j
        self.worker = threading.Thread(target=self._worker, daemon=True)
        self.worker.start()

    def _save(self, j):
        p = JOBS_DIR / f"{j['id']}.json"
        tmp = p.with_suffix(".part")   # whole or not at all: a job must survive a power cut
        tmp.write_text(json.dumps(j, indent=1), encoding="utf-8")
        os.replace(tmp, p)

    @staticmethod
    def _status_file(j: dict) -> Path:
        return JOBS_DIR / f"{j['id']}.status"       # (not .json: those are the jobs)

    def _stop_file(self, j: dict) -> Path:
        return JOBS_DIR / f"{j['id']}.status.stop"

    def _status(self, j: dict) -> dict:
        """What the pipeline wrote about the last run of this job; {} before it says anything."""
        for _ in range(3):
            try:
                return json.loads(self._status_file(j).read_text(encoding="utf-8"))
            except FileNotFoundError:
                return {}
            except (OSError, ValueError):       # (Windows: it is being replaced)
                time.sleep(0.02)
        return {}

    @staticmethod
    def _command(cmd: list[str]) -> list[str]:
        """The command of a job. Jobs saved by an older atlas start run_pipeline.ps1: the same for tools/pipeline.py."""
        if len(cmd) < 6 or not cmd[5].endswith("run_pipeline.ps1"):
            return list(cmd)
        names = {"-Aoi": "--aoi", "-Name": "--name", "-LowRes": "--low-res", "-Exclude": "--exclude", "-BuildingProfile": "--building-profile",
                 "-Buildings": "--buildings", "-District": "--district", "-Only": "--only", "-Resume": "--resume"}
        return [sys.executable, str(ROOT / "tools" / "pipeline.py"), *(names.get(c, c) for c in cmd[6:])]

    @staticmethod
    def _stop(pid: int):
        """Ends a pipeline with everything it started."""
        if os.name == "nt":
            subprocess.run(["taskkill", "/PID", str(pid), "/T", "/F"], capture_output=True)
        else:
            try:
                os.killpg(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass

    def _stop_leftover(self, j: dict):
        pid = j.get("pid")
        if not pid:
            return
        try:    # the number may belong to another program by now
            if os.name == "nt":
                out = subprocess.run(["powershell.exe", "-NoProfile", "-Command", f"(Get-CimInstance Win32_Process -Filter 'ProcessId={int(pid)}').CommandLine"],
                                     capture_output=True, text=True, timeout=30).stdout
            else:
                out = Path(f"/proc/{int(pid)}/cmdline").read_text(errors="replace")
        except (OSError, subprocess.SubprocessError):
            return
        if "pipeline.py" in out or "run_pipeline.ps1" in out:
            self._stop(pid)

    def submit(self, body: dict) -> dict:
        name = body.get("name", "")
        if not NAME_RE.match(name):
            raise ValueError("name: lowercase letters, digits and _ (2-41 characters)")
        new = bool(body.get("aoi"))
        ws = WS_DIR / name
        if new and ws.exists():
            raise ValueError(f"workspace {name} exists: pick another name, or rebuild it from its card")
        if not new and not (ws / "manifest.json").exists():
            raise ValueError(f"no workspace {name}")
        if any(j["name"] == name and j["status"] in ("queued", "running") for j in self.jobs.values()):
            raise ValueError(f"{name} already has a job queued or running")
        if any(j["name"] == name and j["status"] == "paused" for j in self.jobs.values()):
            raise ValueError(f"{name} has a paused job: resume or cancel it first")
        profile = body.get("profile") or (read_json(ws / "manifest.json")["workspace"].get("profile", "full")
                                          if not new else "full")
        if profile not in config.PROFILES:
            raise ValueError(f"profile: {list(config.PROFILES)}")
        all_steps = STEPS_LOWRES if profile == "lowres" else STEPS_FULL
        made = made_options(name)       # of the layers that are there; without a word about them they keep their kind
        kind = body.get("buildings") or ("simple" if made and "--detail" not in made else "detailed")
        if kind not in ("detailed", "blender", "simple"):
            raise ValueError("buildings: detailed or simple")
        detailed = kind != "simple" and profile != "lowres"
        if not detailed:
            all_steps = [s for s in all_steps if s not in STEPS_BLENDER]
        wanted = body.get("steps")
        steps = [s for s in all_steps if s in set(all_steps if wanted is None else wanted)]
        if not new:
            steps = [s for s in steps if s not in ("init", "upgrade")]
        if not steps:
            raise ValueError("no steps selected")
        if not new:
            steps.insert(0, "upgrade")   # the other steps refuse a workspace of an older version (seconds, or nothing to do)
        aoi_rel = f"regions/es/examples/{name}_aoi.geojson"
        if new:
            read_aoi(body["aoi"])  # validates
            fc = body["aoi"] if body["aoi"].get("type") == "FeatureCollection" else \
                {"type": "FeatureCollection", "features": [{"type": "Feature", "properties": {"name": name},
                                                            "geometry": body["aoi"].get("geometry", body["aoi"])}]}
            (ROOT / aoi_rel).write_text(json.dumps(fc, indent=1), encoding="utf-8")
        cmd = [sys.executable, str(ROOT / "tools" / "pipeline.py"), "--aoi", aoi_rel, "--name", name]
        if profile == "lowres":
            cmd.append("--low-res")
            excl = [e for e in body.get("exclude") or [] if NAME_RE.match(e)]
            if excl:
                cmd += ["--exclude", ",".join(excl)]
        if not new:
            cmd += made_with(name)
        bp = body.get("building_profile") or ""
        if bp and bp in building_profiles():
            cmd += ["--building-profile", bp]
        if profile != "lowres":
            cmd += ["--buildings", "detailed" if detailed else "simple"]
        if detailed:
            if body.get("district"):
                cmd += ["--district", district_file(name, body["district"], body.get("aoi") or read_json(ws / "aoi.geojson"))]
        if steps != all_steps:
            cmd += ["--only", ",".join(steps)]
        jid = time.strftime("%Y%m%d-%H%M%S-") + uuid.uuid4().hex[:4]
        j = {"id": jid, "name": name, "profile": profile, "new": new, "steps": steps, "cmd": cmd, "status": "queued",
             "created": time.time(), "before": {}, "started": None, "ended": None, "returncode": None,
             "log": str((JOBS_DIR / f"{jid}.log").relative_to(ROOT))}
        with self.lock:
            self.jobs[jid] = j
            self._save(j)
        self.q.put(jid)
        return j

    def cancel(self, jid: str) -> dict:
        with self.lock:
            j = self.jobs[jid]
            if j["status"] in ("queued", "paused"):
                j["status"] = "cancelled"
                j["ended"] = j["ended"] or time.time()
                self._save(j)
            elif j["status"] == "running" and jid in self.procs:
                j["stop"] = "cancelled"
                self._stop(self.procs[jid].pid)
        return j

    def pause(self, jid: str, after_step: bool = False) -> dict:
        with self.lock:
            j = self.jobs[jid]
            if j["status"] == "queued":
                j["status"] = "paused"
                self._save(j)
            elif j["status"] == "running" and jid in self.procs:
                if after_step:
                    j["pause_after"] = not j.get("pause_after")
                    if j["pause_after"]:
                        self._stop_file(j).touch()
                    else:
                        self._stop_file(j).unlink(missing_ok=True)
                    self._save(j)
                else:
                    j["stop"] = "paused"
                    self._stop(self.procs[jid].pid)
            else:
                raise ValueError("this job is not running")
        return j

    def resume(self, jid: str) -> dict:
        with self.lock:
            j = self.jobs[jid]
            if j["status"] not in self.RESUMABLE:
                raise ValueError("this job is not paused")
            later = [o for o in self.jobs.values() if o["name"] == j["name"] and o["id"] != jid
                     and (o["status"] in ("queued", "running") or o["created"] > j["created"])]
            if later:
                raise ValueError(f"{j['name']} has a newer job")
            states = self.progress(j)["step_states"]
            left = [s for s in j["steps"] if states[s]["state"] != "done"]
            if not left:
                raise ValueError("every step of this job is done")
            cmd = self._command(j["cmd"])
            if "--only" in cmd:
                del cmd[cmd.index("--only"):cmd.index("--only") + 2]
            j["cmd"] = [c for c in cmd if c != "--resume"] + ["--only", ",".join(left), "--resume"]
            j["before"] = {s: v for s, v in states.items() if v["state"] == "done"}
            self._status_file(j).unlink(missing_ok=True)
            j["status"], j["ended"], j["returncode"] = "queued", None, None
            j.pop("stop", None)
            j.pop("pause_after", None)
            self._stop_file(j).unlink(missing_ok=True)
            self._save(j)
        self.q.put(jid)
        return j

    def _complete(self, j: dict) -> bool:
        return all(s["state"] == "done" for s in self.progress(j)["step_states"].values())

    def close(self):
        """atlas ends: the running job is saved as paused, to go on another day."""
        with self.lock:
            self.closing = True      # nothing starts from here on
            for jid, p in self.procs.items():
                self.jobs[jid]["stop"] = "paused"
                self._stop(p.pid)
        self.q.put(None)
        self.worker.join(10)

    def _worker(self):
        while True:
            jid = self.q.get()
            if jid is None or self.closing:
                return
            j = self.jobs[jid]
            if j["status"] != "queued":
                continue
            again = (ROOT / j["log"]).exists()
            env = dict(os.environ, PYTHONUNBUFFERED="1", PYTHONIOENCODING="utf-8")
            with open(ROOT / j["log"], "ab") as log:
                log.write((("\n" if again else "") + "$ " + " ".join(j["cmd"]) + "\n").encode())
                log.flush()
                with self.lock:
                    if j["status"] != "queued" or self.closing:   # paused or cancelled a moment ago
                        continue
                    p = subprocess.Popen([*j["cmd"], "--status", str(self._status_file(j))], cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, env=env, start_new_session=os.name != "nt",
                                         creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                    self.procs[jid] = p
                    t0 = time.time()
                    j["status"], j["started"], j["run_started"], j["pid"] = "running", j["started"] or t0, t0, p.pid
                    self._save(j)
                rc = p.wait()
            with self.lock:
                self.procs.pop(jid, None)
                j["returncode"], j["ended"], j["ran_s"] = rc, time.time(), j.get("ran_s", 0) + time.time() - t0
                # stopped just when its last step ended: there is nothing left to go on with
                stopped = j.get("stop") or ("paused" if rc == STOPPED and j.get("pause_after") else None)
                j["status"] = "done" if rc == 0 or stopped and self._complete(j) else stopped or "failed"
                self._stop_file(j).unlink(missing_ok=True)
                j["pid"] = None
                self._save(j)

    def list(self) -> list[dict]:
        with self.lock:
            jobs = sorted(self.jobs.values(), key=lambda j: j["created"], reverse=True)[:30]
        return [self.progress(j) for j in jobs]

    def progress(self, j: dict) -> dict:
        out = {k: j[k] for k in ("id", "name", "profile", "new", "steps", "status", "created", "started", "ended",
                                 "returncode", "log")}
        worked = j["ended"] - j["started"] if j["started"] and j["ended"] else 0   # jobs from before there was a pause
        out["ran_s"] = j.get("ran_s", 0 if j["status"] == "running" else worked) + \
            (time.time() - j.get("run_started", time.time()) if j["status"] == "running" else 0)
        out["pause_after"], out["stopping"] = bool(j.get("pause_after")), bool(j.get("stop"))
        out["resumable"] = j["status"] in self.RESUMABLE and not any(
            o["name"] == j["name"] and o["created"] > j["created"] for o in list(self.jobs.values()))
        out["cmd"] = " ".join(j["cmd"][2:])
        try:
            with open(ROOT / j["log"], "rb") as f:
                f.seek(max(0, f.seek(0, os.SEEK_END) - LOG_TAIL))
                text = f.read().decode("utf-8", errors="replace").replace("\r\n", "\n").replace("\r", "\n")
            out["log_tail"] = "\n".join(text.split("\n")[-60:])
        except OSError:
            out["log_tail"] = ""
        status = self._status(j)
        said = {**j.get("before", {}), **status.get("steps", {})}
        steps = {s: dict(said.get(s, {"state": "pending"})) for s in j["steps"]}
        if j["status"] == "done":
            for s in steps.values():
                s["state"] = "done"
        at = [s for s in j["steps"] if steps[s]["state"] in ("running", "failed")]
        if j["status"] != "running":        # what was at work when it was stopped
            for s in at:
                steps[s]["state"] = "paused" if j["status"] in ("paused", "queued") else "failed"
            if at:
                out["stopped_in"] = at[0]
        now = [s for s in at if steps[s]["state"] == "running"]
        out["step_states"], out["running"], out["current"] = steps, now, now[0] if now else None
        out["warnings"], out["errors"] = status.get("warnings", []), [v["error"] for v in steps.values() if v.get("error")]
        ws = WS_DIR / j["name"]
        if (out["current"] or out.get("stopped_in")) in ("fetch", "status") and (ws / "manifest.json").exists():
            try:
                out["fetch"] = {"source": steps["fetch"].get("detail") if "fetch" in steps else None, "sources": source_progress(read_json(ws / "manifest.json"))}
            except Exception:
                pass
        if out["current"] == "build":
            out["build_step"] = steps["build"].get("detail")
        out["files_written"] = {s: count_files(TILES_DIR / j["name"] / ".building" / s) for s in now if s in TILER_LAYERS}   # beside the last good one
        done = sum(1 for s in steps.values() if s["state"] == "done")
        out["percent"] = round(100 * done / max(1, len(steps)))
        return out


JOBS: Jobs


# ---- HTTP ------------------------------------------------------------------------------------------------------------
class Handler(BaseHTTPRequestHandler):
    server_version = "atlas/0.1"

    def log_message(self, fmt, *args):
        pass

    def send(self, code, body: bytes, ctype="application/json"):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def send_json(self, obj, code=200):
        self.send(code, json.dumps(obj, ensure_ascii=False, default=str).encode("utf-8"))

    def body(self) -> dict:
        n = int(self.headers.get("Content-Length") or 0)
        return json.loads(self.rfile.read(n) or b"{}")

    def refuse(self, why: str, code: int):
        """Answers without using the body, but takes it in: closing with unread bytes resets the connection, and the
        other side may then never see the answer (seen on Windows). Not for ever, nor for any size."""
        self.close_connection = True
        self.send_json({"error": why}, code)
        try:
            left = min(int(self.headers.get("Content-Length") or 0), 1 << 20)
            self.connection.settimeout(2)
            while left > 0 and (got := self.rfile.read1(min(left, 65536))):
                left -= len(got)
        except (OSError, ValueError):
            pass

    def trusted(self, writes: bool) -> bool:
        """Only the page atlas itself serves may ask. A browser sends requests here from any website that is open: those
        that change something carry the website as Origin, and one that made its own name point to this computer (DNS
        rebinding) carries that name as Host. Answers the others; False: go no further."""
        host = self.headers.get("Host") or ""
        try:
            name = urlparse("//" + host).hostname or ""
        except ValueError:
            name = ""
        if name not in ("localhost", (self.server.server_name or "").lower(), socket.gethostname().lower()):
            try:
                ipaddress.ip_address(name)   # an address is never someone else's name
            except ValueError:
                self.refuse(f"atlas does not answer to the name {name!r}", 403)
                return False
        if not writes:
            return True
        origin = self.headers.get("Origin")
        if origin is not None and origin.lower() != f"http://{host}".lower():
            self.refuse("this came from another website", 403)
            return False
        if (self.headers.get("Content-Type") or "").split(";")[0].strip().lower() != "application/json":
            self.refuse("Content-Type must be application/json", 415)
            return False
        return True

    def static(self, base: Path, rel: str):
        p = (base / unquote(rel)).resolve()
        if base.resolve() not in p.parents and p != base.resolve():
            return self.send(403, b"forbidden", "text/plain")
        if p.is_dir():
            p = p / "index.html"
        if not p.is_file():
            return self.send(404, b"not found", "text/plain")
        ctype = {".glb": "model/gltf-binary", ".json": "application/json", ".js": "text/javascript", ".css": "text/css", ".woff2": "font/woff2",
                 ".b3dm": "application/octet-stream", ".bin": "application/octet-stream"}.get(
            p.suffix.lower(), mimetypes.guess_type(p.name)[0] or "application/octet-stream")
        self.send(200, p.read_bytes(), ctype)

    def do_GET(self):
        u = urlparse(self.path)
        path, qs = u.path, parse_qs(u.query)
        if not self.trusted(writes=False):
            return
        try:
            if path in ("/", "/index.html"):
                return self.send(200, (HERE / "index.html").read_bytes(), "text/html; charset=utf-8")
            if path == "/api/state":
                return self.send_json(state())
            if path in ("/zones.js", "/style_zones.js"):
                return self.send(200, (HERE / path[1:]).read_bytes(), "text/javascript; charset=utf-8")
            if path == "/api/styles":
                return self.send_json(styles())
            if path == "/api/buildings":
                return self.send_json(buildings_in([float(v) for v in qs["bbox"][0].split(",")]))
            if path == "/api/overlays":
                return self.send_json(overlays())
            if path == "/api/jobs":
                return self.send_json(JOBS.list())
            m = re.match(r"^/api/features/(airports|power|infra)$", path)
            if m:
                return self.send_json(db_features(m.group(1)))
            m = re.match(r"^/api/ws/([\w-]+)/chunks$", path)
            if m and (WS_DIR / m.group(1) / "manifest.json").exists():
                return self.send_json(chunk_features(m.group(1)))
            if path.startswith("/style/"):
                return self.static(STYLE / "web", path[len("/style/"):])
            if path.startswith("/tiles/"):
                return self.static(TILES_DIR, path[len("/tiles/"):])
            self.send(404, b"not found", "text/plain")
        except Exception as e:  # report to the page
            self.send_json({"error": repr(e)}, 500)

    def do_POST(self):
        path = urlparse(self.path).path
        if not self.trusted(writes=True):
            return
        try:
            if path == "/api/estimate":
                return self.send_json(estimate(self.body()))
            if path == "/api/zones":
                return self.send_json(save_zones(self.body()))
            if path == "/api/jobs":
                return self.send_json(JOBS.progress(JOBS.submit(self.body())))
            m = re.match(r"^/api/jobs/([\w-]+)/(cancel|pause|resume)$", path)
            if m and m.group(1) in JOBS.jobs:
                jid, what = m.groups()
                j = JOBS.cancel(jid) if what == "cancel" else JOBS.resume(jid) if what == "resume" else \
                    JOBS.pause(jid, bool(self.body().get("after_step")))
                return self.send_json(JOBS.progress(j))
            self.send(404, b"not found", "text/plain")
        except ValueError as e:
            self.send_json({"error": str(e)}, 400)
        except Exception as e:
            self.send_json({"error": repr(e)}, 500)


def main():
    global JOBS
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--no-browser", action="store_true")
    a = ap.parse_args()
    JOBS = Jobs()
    srv = ThreadingHTTPServer((a.host, a.port), Handler)
    url = f"http://{a.host}:{a.port}/"
    print(f"atlas: {url}  (Ctrl+C to stop; jobs in {JOBS_DIR})")
    print(f"style: {submodule.take(STYLE)[1]}")      # the version recorded in this repository (a new one comes with git pull)
    if not a.no_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        JOBS.close()


if __name__ == "__main__":
    main()
