"""build: normalize rasters, load vectors, fuse land cover, ground heights.

The core has the country-independent steps (CORE_STEPS); a provider adds its own and gives the run order and the
follow-up rules (a rebuilt step makes some others stale).
"""
from __future__ import annotations

import time

from ..workspace import now_iso


def core_steps() -> dict:
    """The generic build steps, by name."""
    from . import airport, city_roofs, cleanphoto, countryside, forms, grounds, heights, helipads, horizon, industry, landmarks, lidar, motorway, names, osm, places, plots, roadnet, roofs, sea, seasons, shore, stations
    return {"sea": sea.run, "osm": osm.run, "airport": airport.run, "landmarks": landmarks.run, "grounds": grounds.run,
            "roadnet": roadnet.run, "forms": forms.run, "heights": heights.run, "roofs": roofs.run, "helipads": helipads.run, "lidar": lidar.run, "city_roofs": city_roofs.run, "lidar_streets": lidar.run_streets,
            "industry": industry.run, "stations": stations.run, "motorway": motorway.run, "plots": plots.run,
            "countryside": countryside.run, "places": places.run, "clean_photo": cleanphoto.run,
            "names": names.run, "seasons": seasons.run, "horizon": horizon.run, "shore": shore.run}


def run_build(ws, steps, log, provider, resume: bool = False) -> None:
    """resume: continue the build that was stopped in this workspace, with the steps it had left."""
    funcs = {**core_steps(), **provider.build_funcs()}
    order = provider.build_steps
    left = ws.manifest.get("build_left")
    if resume and left:
        steps = left
        log(f"continuing the stopped build: {', '.join(left)}")
    steps = list(steps or order)
    for s in steps:
        if s not in funcs or s not in order:
            raise ValueError(f"unknown build step {s}; choose from {order}")
    built = ws.manifest.get("build", {})
    # A step that runs makes its followers stale: they run again after it when the workspace had them.
    for triggers, followers, why in provider.build_followups:
        if any(t in steps for t in triggers):
            for s in followers:
                if s not in steps and s in built:
                    steps.append(s)
                    log(f"  ({why}: the {s} step runs again after it)")
    ws.write_classes_json()
    run = [s for s in order if s in steps]
    for i, s in enumerate(run):
        ws.manifest["build_left"] = run[i:]
        ws.save()
        t0 = time.time()
        log(f"[build {s}]")
        report = funcs[s](ws, log) or {}
        report["built_at"] = now_iso()
        report["seconds"] = round(time.time() - t0, 1)
        ws.manifest["build"][s] = report
        if i + 1 == len(run):
            ws.manifest.pop("build_left")
        ws.save()
        log(f"  {s} done in {report['seconds']}s")
