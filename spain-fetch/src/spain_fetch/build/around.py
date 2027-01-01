"""Towns and woods around the area (fetch_core/build/around.py), with the trees that grow in that part of Spain (native_trees.py)."""
from __future__ import annotations

import numpy as np

from fetch_core.build import around

from .forest import SPECIES_GROUPS
from .native_trees import Palette, native


def species(lon: np.ndarray, lat: np.ndarray, height: np.ndarray, town: np.ndarray) -> tuple[np.ndarray, dict]:
    palette, out = Palette(SPECIES_GROUPS), np.zeros(lon.shape, dtype="uint8")
    for i in np.ndindex(lon.shape):
        mix = native(float(lon[i]), float(lat[i]), float(height[i]), bool(town[i]))
        most = max(mix, key=mix.get)
        out[i] = palette.number(mix, 1 if most.startswith(("pinus", "abies")) else 4 if most.startswith("quercus ilex") else 10)
    return out, {str(k): v for k, v in palette.entries.items()}


def run(ws, log) -> dict:
    return around.run(ws, log, species)
