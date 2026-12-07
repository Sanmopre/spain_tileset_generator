"""spain-fetch: download and align the sources for one AOI into a workspace."""
from __future__ import annotations

import asyncio
import json
import os
import sys
import time
from pathlib import Path
from typing import Optional

import typer

from . import config
from .grid import buffer_aoi, chunks_for, geojson_fc, read_aoi
from .workspace import Workspace, now_iso

app = typer.Typer(add_completion=False, no_args_is_help=True,
                  help="Download and align Spanish open geodata for one AOI into a workspace.")

ALL_SOURCES = config.ALL_SOURCES


def log(msg: str) -> None:
    # a console in a legacy code page (cp1252) cannot print every character: replace those rather than fail
    enc = getattr(sys.stdout, "encoding", None) or "utf-8"
    typer.echo(msg.encode(enc, "replace").decode(enc))


@app.command()
def init(aoi: Path = typer.Option(..., exists=True, help="AOI polygon, GeoJSON in WGS84"),
         ws: Path = typer.Option(..., help="workspace directory"),
         buffer: float = typer.Option(config.DEFAULT_BUFFER_M, help="buffer in metres"),
         profile: str = typer.Option("full", help="full (everything) or lowres (terrain only: MDT25, 4 m "
                                                  "imagery, WorldCover land cover)"),
         pnoa_res: Optional[float] = typer.Option(None, help="orthophoto resolution, m/px (default: profile)"),
         dem_res: Optional[float] = typer.Option(None, help="elevation grid, m: 5, 25 or 200 (default: profile)"),
         landcover_res: Optional[float] = typer.Option(None, help="land-cover raster, m/px (default: profile)")):
    """Buffer the AOI, snap it to the chunk grid and write the workspace skeleton."""
    if profile not in config.PROFILES:
        raise typer.BadParameter(f"unknown profile {profile!r}; choose from {list(config.PROFILES)}")
    prof = config.PROFILES[profile]
    dem_res = float(dem_res or prof["dem_res_m"])
    if dem_res not in config.MDT_PRODUCTS:
        raise typer.BadParameter(f"--dem-res must be one of {list(config.MDT_PRODUCTS)}")
    w = Workspace(ws)
    geom = read_aoi(json.loads(aoi.read_text(encoding="utf-8")))
    aoi_w, buf_w, buf_geo = buffer_aoi(geom, buffer)
    chunks = chunks_for(buf_w)
    fc = geojson_fc([({"role": "original"}, geom), ({"role": "buffered", "buffer_m": buffer}, buf_geo)])
    old = set(w.manifest["chunks"]) if w.manifest_path.exists() else set()
    w.create(fc, chunks, buffer)
    w.manifest["workspace"].update({
        "profile": profile, "pnoa_res_m": pnoa_res or prof["pnoa_res_m"], "dem_res_m": dem_res,
        "landcover_res_m": landcover_res or prof["landcover_res_m"],
        "sources": prof["sources"], "build_steps": prof["build_steps"]})
    w.manifest["workspace"]["aoi_area_km2"] = round(aoi_w.area / 1e6, 3)
    w.save()
    new = [c for c in chunks if c.id not in old]
    log(f"workspace {w.root} (profile {profile})")
    log(f"AOI {aoi_w.area / 1e6:.2f} km2, buffered {buf_w.area / 1e6:.2f} km2 -> {len(chunks)} chunks "
        f"of {config.CHUNK_SIZE_M:.0f} m ({len(new)} new)")


@app.command()
def fetch(ws: Path = typer.Option(..., help="workspace directory"),
          only: Optional[str] = typer.Option(None, help="comma list: " + ",".join(ALL_SOURCES)),
          max_per_host: int = typer.Option(config.MAX_PER_HOST, help="parallel requests per host (2-4)")):
    """Download every source (cached chunks are skipped)."""
    from .fetchers import FETCHERS
    from .http import Http

    w = Workspace(ws)
    if only:
        sources = [s.strip() for s in only.split(",")]
    else:
        # the profile's current source list (workspaces made before a source was added get it too)
        prof = config.PROFILES.get(w.manifest["workspace"].get("profile", "full"))
        sources = prof["sources"] if prof else w.manifest["workspace"].get("sources", ALL_SOURCES)
    bad = [s for s in sources if s not in FETCHERS]
    if bad:
        raise typer.BadParameter(f"unknown sources {bad}")
    w.clean_parts()

    async def run():
        async with Http(max_per_host=max(1, min(4, max_per_host))) as http:
            for s in sources:
                t0 = time.time()
                log(f"[{s}]")
                try:
                    summary = await FETCHERS[s](w, http, log)
                except Exception as e:
                    summary = {"error": repr(e)}
                    log(f"  {s}: ERROR {e!r}")
                w.manifest.setdefault("fetch_log", []).append(
                    {"source": s, "at": now_iso(), "summary": summary, "seconds": round(time.time() - t0, 1)})
                w.save()
                log(f"  {s}: {summary} in {time.time() - t0:.1f}s")
            log(f"{http.requests} requests, {http.bytes / 1e6:.1f} MB")

    asyncio.run(run())


@app.command()
def build(ws: Path = typer.Option(..., help="workspace directory"),
          steps: Optional[str] = typer.Option(None, help="comma list: " + ",".join(config.ALL_BUILD_STEPS)),
          landmarks: Optional[Path] = typer.Option(None, exists=True, help="landmarks YAML (default: the one used "
                                                    "last, else landmarks/landmarks.yaml in the repository)")):
    """Normalize rasters, load vectors into the workspace database, fuse land cover."""
    from .build import run_build
    if landmarks:
        os.environ["SPAIN_LANDMARKS"] = str(landmarks.resolve())
    w = Workspace(ws)
    if steps:
        step_list = steps.split(",")
    else:
        # the profile's current step list (workspaces made before a step was added get it too)
        prof = config.PROFILES.get(w.manifest["workspace"].get("profile", "full"))
        step_list = prof["build_steps"] if prof else w.manifest["workspace"].get("build_steps")
    run_build(w, step_list, log)


@app.command()
def status(ws: Path = typer.Option(..., help="workspace directory")):
    """Chunks done / missing / failed per source."""
    w = Workspace(ws)
    m = w.manifest
    chunks = w.chunks
    log(f"workspace {w.root}: {len(chunks)} chunks")
    sources = m["workspace"].get("sources", ALL_SOURCES)
    log(f"profile {m['workspace'].get('profile', 'full')}: {', '.join(sources)}")
    for src, ext in (("mdt", "tif"), ("pnoa", "tif"), ("siose", "gpkg")):
        if src not in sources:
            continue
        done = missing = failed = 0
        for c in chunks:
            p = w.p("raw", src, f"{c.id}.{ext}")
            rel = w.rel(p)
            if rel in m["files"] and p.exists() and p.stat().st_size == m["files"][rel]["bytes"]:
                done += 1
            elif rel in m["failures"]:
                failed += 1
            else:
                missing += 1
        log(f"  {src:<11} done {done:>4}  missing {missing:>4}  failed {failed:>4}")
    for src in (s for s in ("osm", "worldcover", "geoid", "coastline", "catastro", "hydro", "gsw", "bathymetry")
                if s in sources):
        files = [k for k, v in m["files"].items() if v["source"] == src]
        fails = [k for k, v in m["failures"].items() if v["source"] == src]
        log(f"  {src:<11} files {len(files):>3}  failed {len(fails):>3}")
    for k, v in m.get("build", {}).items():
        log(f"  build.{k}: {v.get('built_at', '?')}")
    if m["failures"]:
        log("failures:")
        for k, v in list(m["failures"].items())[:20]:
            log(f"  {k}: {v['error'][:160]}")


def main():
    app()


if __name__ == "__main__":
    main()
