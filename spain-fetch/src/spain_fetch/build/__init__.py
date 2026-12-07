"""spain-fetch build: normalize rasters, load vectors, fuse land cover, ground heights."""
from __future__ import annotations

import time

from ..workspace import now_iso

from .. import config

STEPS = config.ALL_BUILD_STEPS


def run_build(ws, steps, log) -> None:
    from . import airport, catastro, dem, forest, heights, hydro, landcover, landmarks, ortho, osm, sea

    funcs = {"sea": sea.run, "dem": dem.run, "ortho": ortho.run, "osm": osm.run, "airport": airport.run,
             "landmarks": landmarks.run, "hydro": hydro.run, "landcover": landcover.run, "heights": heights.run, "forest": forest.run, "catastro": catastro.run}
    steps = steps or STEPS
    for s in steps:
        if s not in funcs:
            raise ValueError(f"unknown build step {s}; choose from {STEPS}")
    built = ws.manifest.get("build", {})
    steps = list(steps)
    # A rebuilt DEM loses the airport grading and the landmark levelling: redo them when the workspace had them.
    for s in ("airport", "landmarks"):
        if "dem" in steps and s not in steps and s in built:
            steps.append(s)
            log(f"  (dem is rebuilt: the {s} step runs again after it)")
    # The osm step writes the database anew: the layers and fields later steps add to it go with it.
    if "osm" in steps:
        for s in ("catastro", "landmarks", "hydro", "landcover", "heights", "forest"):
            if s not in steps and s in built:
                steps.append(s)
                log(f"  (osm rebuilds the database: the {s} step runs again after it)")
    # Catastro replaces the buildings: their land cover, ground heights and the canopy mask follow.
    if "catastro" in steps:
        for s in ("landcover", "heights", "forest"):
            if s not in steps and s in built:
                steps.append(s)
                log(f"  (catastro changed the buildings: the {s} step runs again after it)")
    # Grading moves the ground under the buildings near the airport.
    if "airport" in steps and "heights" not in steps and "heights" in built:
        steps.append("heights")
        log("  (airport grading changes the ground: the heights step runs again after it)")
    # Landmarks change the land cover (footprints) and the ground under buildings: those follow.
    if "landmarks" in steps:
        for s in ("landcover", "heights"):
            if s not in steps and s in built:
                steps.append(s)
                log(f"  (landmarks changed: the {s} step runs again after it)")
    # The water fusion is painted by the land cover (and a new sea changes it).
    if any(s in steps for s in ("hydro", "sea")):
        for s in ("hydro", "landcover"):
            if s not in steps and s in built:
                steps.append(s)
                log(f"  (the water changed: the {s} step runs again after it)")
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
