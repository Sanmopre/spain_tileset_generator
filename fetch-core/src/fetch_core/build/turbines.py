"""How large the wind turbines are whose size the map does not say: from the name of the model ("G 58 - 0.85 MW": a rotor of 58 m), from the
rated power, from the nearest turbine whose size is known (a wind farm buys one kind), in this order. The tables are medians of the 25,000
turbines of Spain in OpenStreetMap (2027-01): where a turbine has both, the model's number is the rotor's diameter in more than 95 of 100."""
from __future__ import annotations

import math
import re

import numpy as np
import shapely

POWER = ((0.5, 30), (0.7, 47), (0.95, 52), (1.4, 61), (1.9, 77), (2.2, 87), (2.8, 90), (3.3, 112), (4.2, 130), (5.2, 149), (20, 158))     # up to MW: m of rotor
HUB = ((45, 50), (50, 55), (55, 65), (65, 74), (75, 80), (85, 85), (95, 80), (110, 90), (125, 93), (140, 95), (400, 115))                  # up to m of rotor: m to the hub
SAME_FARM = 3000.0          # m


def rated(tags: dict) -> float | None:
    """MW"""
    m = re.match(r"\s*([\d.,]+)\s*(MW|kW|W)?", tags.get("generator:output:electricity") or "", re.I)
    try:
        v = float(m[1].replace(",", ".")) if m else 0.0
    except ValueError:
        return None
    unit = (m[2] or ("kW" if v > 50 else "MW")).lower() if m else ""
    v /= {"mw": 1, "kw": 1e3, "w": 1e6}.get(unit, 1)
    return v if 0.1 <= v <= 20 else None


def rotor_of(tags: dict) -> float | None:
    """m, from the model or the rated power"""
    for k in ("model", "manufacturer:type", "generator:model"):
        for n in re.findall(r"(?<![\d.,])(\d{2,3}(?:\.\d)?)(?!\d|[.,]\d)", tags.get(k) or ""):
            if 20 <= float(n) <= 180:
                return float(n)
    mw = rated(tags)
    return None if mw is None else float(next(r for most, r in POWER if mw <= most))


def hub_of(rotor: float) -> float:
    return max(float(next(h for most, h in HUB if rotor <= most)), rotor / 2 + 15)


def complete(points: list, tags: list, rotor: list, hub: list, height: list) -> int:
    """Fills rotor and hub (NaN: not in the map; height: what the map calls the turbine's height, for the tiler as good as the hub's) in
    place; returns for how many it found something."""
    known = lambda v: v is not None and math.isfinite(v)
    done = set()
    for i, t in enumerate(tags):
        if not known(rotor[i]) and (r := rotor_of(t)):
            rotor[i] = r
            done.add(i)
    sized = [i for i in range(len(points)) if known(rotor[i])]
    if sized:
        tree, lost = shapely.STRtree([points[i] for i in sized]), [i for i in range(len(points)) if not known(rotor[i])]
        if lost:
            a, b = tree.query_nearest([points[i] for i in lost], max_distance=SAME_FARM, all_matches=False)
            for k, n in zip(a, b):
                rotor[lost[k]] = rotor[sized[n]]
                done.add(lost[k])
    said = [i for i in range(len(points)) if known(hub[i]) or known(height[i])]
    need = [i for i in range(len(points)) if not known(hub[i]) and not known(height[i]) and known(rotor[i])]
    if said and need:
        tree = shapely.STRtree([points[i] for i in said])
        for k, i in enumerate(need):
            near = [said[n] for n in tree.query(points[i], predicate="dwithin", distance=SAME_FARM)]
            near = [n for n in near if known(rotor[n]) and abs(rotor[n] - rotor[i]) < 0.1 * rotor[i]]         # the same kind in the same farm
            if near:
                hub[i] = float(np.median([hub[n] if known(hub[n]) else height[n] for n in near]))
    for i in need:
        if not known(hub[i]):
            hub[i] = hub_of(rotor[i])
        done.add(i)
    return len(done)
