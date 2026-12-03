"""spain-fetch build: normalize rasters, load vectors, fuse land cover, ground heights."""
from __future__ import annotations

import time

from ..workspace import now_iso

from .. import config

STEPS = config.ALL_BUILD_STEPS


def run_build(ws, steps, log) -> None:
    from . import dem, heights, landcover, ortho, osm, sea

    funcs = {"sea": sea.run, "dem": dem.run, "ortho": ortho.run, "osm": osm.run, "landcover": landcover.run,
             "heights": heights.run}
    steps = steps or STEPS
    for s in steps:
        if s not in funcs:
            raise ValueError(f"unknown build step {s}; choose from {STEPS}")
    ws.write_classes_json()
    for s in STEPS:
        if s not in steps:
            continue
        t0 = time.time()
        log(f"[build {s}]")
        report = funcs[s](ws, log) or {}
        report["built_at"] = now_iso()
        report["seconds"] = round(time.time() - t0, 1)
        ws.manifest["build"][s] = report
        ws.save()
        log(f"  {s} done in {report['seconds']}s")
