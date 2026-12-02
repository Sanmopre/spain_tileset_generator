"""spain-fetch: download and align the sources for one AOI into a workspace."""
from __future__ import annotations

import asyncio
import json
import time
from pathlib import Path
from typing import Optional

import typer

from . import config
from .grid import buffer_aoi, chunks_for, geojson_fc, read_aoi
from .workspace import Workspace, now_iso

app = typer.Typer(add_completion=False, no_args_is_help=True,
                  help="Download and align Spanish open geodata for one AOI into a workspace.")

ALL_SOURCES = ["mdt", "pnoa", "osm", "siose", "worldcover", "geoid"]


def log(msg: str) -> None:
    typer.echo(msg)


@app.command()
def init(aoi: Path = typer.Option(..., exists=True, help="AOI polygon, GeoJSON in WGS84"),
         ws: Path = typer.Option(..., help="workspace directory"),
         buffer: float = typer.Option(config.DEFAULT_BUFFER_M, help="buffer in metres"),
         pnoa_res: float = typer.Option(config.PNOA_DEFAULT_RES_M, help="orthophoto resolution, m/px")):
    """Buffer the AOI, snap it to the chunk grid and write the workspace skeleton."""
    w = Workspace(ws)
    geom = read_aoi(json.loads(aoi.read_text(encoding="utf-8")))
    aoi_w, buf_w, buf_geo = buffer_aoi(geom, buffer)
    chunks = chunks_for(buf_w)
    fc = geojson_fc([({"role": "original"}, geom), ({"role": "buffered", "buffer_m": buffer}, buf_geo)])
    old = set(w.manifest["chunks"]) if w.manifest_path.exists() else set()
    w.create(fc, chunks, buffer)
    w.manifest["workspace"]["pnoa_res_m"] = pnoa_res
    w.manifest["workspace"]["aoi_area_km2"] = round(aoi_w.area / 1e6, 3)
    w.save()
    new = [c for c in chunks if c.id not in old]
    log(f"workspace {w.root}")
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
    sources = ALL_SOURCES if not only else [s.strip() for s in only.split(",")]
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
          steps: Optional[str] = typer.Option(None, help="comma list: dem,ortho,osm,landcover,heights")):
    """Normalize rasters, load vectors into the workspace database, fuse land cover."""
    from .build import run_build
    run_build(Workspace(ws), steps.split(",") if steps else None, log)


@app.command()
def status(ws: Path = typer.Option(..., help="workspace directory")):
    """Chunks done / missing / failed per source."""
    w = Workspace(ws)
    m = w.manifest
    chunks = w.chunks
    log(f"workspace {w.root}: {len(chunks)} chunks")
    for src, ext in (("mdt", "tif"), ("pnoa", "tif"), ("siose", "gpkg")):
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
    for src in ("osm", "worldcover", "geoid"):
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
