"""The fetcher command line (init / fetch / status / build / upgrade), the same for every country: a country
package calls make_app(provider) and runs the result."""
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
from .provider import Provider, use
from .workspace import SCHEMA_VERSION, Workspace, now_iso


def log(msg: str) -> None:
    # a console in a legacy code page (cp1252) cannot print every character: replace those rather than fail
    enc = getattr(sys.stdout, "encoding", None) or "utf-8"
    typer.echo(msg.encode(enc, "replace").decode(enc))


def make_app(provider: Provider) -> typer.Typer:
    use(provider)
    app = typer.Typer(add_completion=False, no_args_is_help=True, help=provider.description)
    profiles = list(provider.profiles)

    @app.command()
    def init(aoi: Path = typer.Option(..., exists=True, help="AOI polygon, GeoJSON in WGS84"),
             ws: Path = typer.Option(..., help="workspace directory"),
             buffer: float = typer.Option(config.DEFAULT_BUFFER_M, help="buffer in metres"),
             profile: str = typer.Option(profiles[0], help=f"workspace profile: {', '.join(profiles)}"),
             ortho_res: Optional[float] = typer.Option(None, help="orthophoto resolution, m/px (default: profile)"),
             dem_res: Optional[float] = typer.Option(None, help="elevation grid, m (default: profile)"),
             landcover_res: Optional[float] = typer.Option(None, help="land-cover raster, m/px (default: profile)"),
             horizon: Optional[float] = typer.Option(None, min=0.0, help="how far the land around the area goes, km (default 200; 0: none)"),
             around: Optional[float] = typer.Option(None, min=0.0, help="how far towns and woods stand on that land, km (default 25; 0: none)")):
        """Buffer the AOI, snap it to the chunk grid and write the workspace skeleton."""
        if profile not in provider.profiles:
            raise typer.BadParameter(f"unknown profile {profile!r}; choose from {profiles}")
        prof = provider.profiles[profile]
        settings = {k: v for k, v in prof.items() if k not in ("sources", "build_steps")}
        for opt, val in (("ortho_res", ortho_res), ("dem_res", dem_res), ("landcover_res", landcover_res)):
            if val is not None and opt in provider.setting_keys:
                settings[provider.setting_keys[opt]] = float(val)
        if horizon is not None:
            settings["horizon_m"] = horizon * 1000.0
        if around is not None:
            settings["around_m"] = around * 1000.0
        if provider.check_settings:
            try:
                provider.check_settings(settings)
            except ValueError as e:
                raise typer.BadParameter(str(e))
        w = Workspace(ws)
        geom = read_aoi(json.loads(aoi.read_text(encoding="utf-8")))
        aoi_w, buf_w, buf_geo = buffer_aoi(geom, buffer, provider.crs)
        chunks = chunks_for(buf_w)
        fc = geojson_fc([({"role": "original"}, geom), ({"role": "buffered", "buffer_m": buffer}, buf_geo)])
        old = set(w.manifest["chunks"]) if w.manifest_path.exists() else set()
        w.create(fc, chunks, buffer, provider)
        w.manifest["workspace"].update({"profile": profile, **settings,
                                        "sources": prof["sources"], "build_steps": prof["build_steps"]})
        w.manifest["workspace"]["aoi_area_km2"] = round(aoi_w.area / 1e6, 3)
        w.save()
        new = [c for c in chunks if c.id not in old]
        log(f"workspace {w.root} (profile {profile})")
        log(f"AOI {aoi_w.area / 1e6:.2f} km2, buffered {buf_w.area / 1e6:.2f} km2 -> {len(chunks)} chunks "
            f"of {config.CHUNK_SIZE_M:.0f} m ({len(new)} new)")

    @app.command()
    def fetch(ws: Path = typer.Option(..., help="workspace directory"),
              only: Optional[str] = typer.Option(None, help="comma list: " + ",".join(provider.sources)),
              max_per_host: int = typer.Option(config.MAX_PER_HOST, help="parallel requests per host (2-4)")):
        """Download every source (cached chunks are skipped)."""
        from .http import Http

        fetchers = provider.fetchers()
        w = Workspace(ws)
        _require_current(w)
        if only:
            sources = [s.strip() for s in only.split(",")]
        else:
            # the profile's current source list (workspaces made before a source was added get it too)
            prof = provider.profiles.get(w.manifest["workspace"].get("profile", profiles[0]))
            sources = prof["sources"] if prof else w.manifest["workspace"].get("sources", provider.sources)
        bad = [s for s in sources if s not in fetchers]
        if bad:
            raise typer.BadParameter(f"unknown sources {bad}")
        w.clean_parts()

        async def run():
            async with Http(max_per_host=max(1, min(4, max_per_host))) as http:
                for s in sources:
                    t0 = time.time()
                    log(f"[{s}]")
                    try:
                        summary = await fetchers[s](w, http, log)
                    except Exception as e:
                        summary = {"error": repr(e)}
                        log(f"  {s}: ERROR {e!r}")
                    w.manifest.setdefault("fetch_log", []).append(
                        {"source": s, "at": now_iso(), "summary": summary, "seconds": round(time.time() - t0, 1)})
                    w.save()
                    log(f"  {s}: {summary} in {time.time() - t0:.1f}s")
                log(f"{http.requests} requests, {http.bytes / 1e6:.1f} MB")

        asyncio.run(run())
        last = {e["source"]: e["summary"] for e in w.manifest["fetch_log"]}
        bad = [f"{s} ({last[s].get('error') or str(last[s]['failed']) + ' failed'})" for s in sources if last[s].get("error") or last[s].get("failed")]
        if bad:     # not an error: the rest of the workspace can be built, and a second fetch asks only for what is missing
            log(f"WARNING {len(bad)} of {len(sources)} sources are not whole: {', '.join(bad)}. Run fetch again before you trust the result")

    @app.command()
    def build(ws: Path = typer.Option(..., help="workspace directory"),
              steps: Optional[str] = typer.Option(None, help="comma list: " + ",".join(provider.build_steps)),
              landmarks: Optional[Path] = typer.Option(None, exists=True, help="landmarks YAML (default: the one "
                                                        "used last, else the region's landmarks/landmarks.yaml)"),
              resume: bool = typer.Option(False, "--resume", help="continue a build that was stopped, with the steps it had left")):
        """Normalize rasters, load vectors into the workspace database, fuse land cover."""
        from .build import run_build
        if landmarks:
            os.environ["FETCH_LANDMARKS"] = str(landmarks.resolve())
        w = Workspace(ws)
        _require_current(w)
        if steps:
            step_list = steps.split(",")
        else:
            # the profile's current step list (workspaces made before a step was added get it too)
            prof = provider.profiles.get(w.manifest["workspace"].get("profile", profiles[0]))
            step_list = prof["build_steps"] if prof else w.manifest["workspace"].get("build_steps")
        run_build(w, step_list, log, provider, resume)

    @app.command()
    def status(ws: Path = typer.Option(..., help="workspace directory")):
        """Chunks done / missing / failed per source."""
        w = Workspace(ws)
        m = w.manifest
        chunks = w.chunks
        log(f"workspace {w.root}: {len(chunks)} chunks, schema {m.get('schema_version')}, {m['workspace'].get('crs')}")
        sources = m["workspace"].get("sources", provider.sources)
        log(f"profile {m['workspace'].get('profile', profiles[0])}: {', '.join(sources)}")
        chunked = dict(provider.chunked_sources)
        for src, ext in provider.chunked_sources:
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
        for src in (s for s in provider.sources if s in sources and s not in chunked):
            files = [k for k, v in m["files"].items() if v["source"] == src]
            fails = [k for k, v in m["failures"].items() if v["source"] == src]
            log(f"  {src:<11} files {len(files):>3}  failed {len(fails):>3}")
        for k, v in m.get("build", {}).items():
            log(f"  build.{k}: {v.get('built_at', '?')}")
        if m["failures"]:
            log("failures:")
            for k, v in list(m["failures"].items())[:20]:
                log(f"  {k}: {v['error'][:160]}")

    @app.command()
    def upgrade(ws: Path = typer.Option(..., help="workspace directory")):
        """Bring a workspace written by an older fetcher to the current contract (schema 2): region facts in the
        manifest, the provider's own files (geoid grid, attribute names). No download, no rebuild."""
        w = Workspace(ws)
        m = w.manifest
        old = m.get("schema_version", "?")
        if m["workspace"].get("crs") != provider.crs:
            raise typer.BadParameter(f"the workspace is in {m['workspace'].get('crs')}, {provider.name} works in "
                                     f"{provider.crs}")
        m["workspace"]["region"] = provider.region
        if provider.upgrade:
            provider.upgrade(w, log)
        m["schema_version"] = SCHEMA_VERSION
        m["generator"] = f"{provider.name} {provider.version}"
        w.save()
        log(f"workspace {w.root}: schema {old} -> {SCHEMA_VERSION}")

    def _require_current(w: Workspace) -> None:
        if w.manifest_path.exists() and not str(w.manifest.get("schema_version", "")).startswith("2."):
            raise typer.BadParameter(f"workspace schema {w.manifest.get('schema_version')}: run "
                                     f"`{provider.name} upgrade --ws {w.root}` first")

    return app
