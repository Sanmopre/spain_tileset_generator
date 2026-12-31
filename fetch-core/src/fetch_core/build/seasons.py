"""How green the ground is in every month (from fetcher sentinel2), as a client reads it: norm/seasons/seasons.json with
twelve 8-bit pictures beside it. `tiler assemble` puts the folder into the tileset (contract/seasons.md).

0 is dry or bare ground, 255 a full green cover. A month that clouds hid takes the values of the months around it."""
from __future__ import annotations

import json
import shutil

import numpy as np
import rasterio
from PIL import Image

from .. import config

BARE, LUSH = 0.28, 0.68        # NDVI of dry or bare ground, and of a closed green cover


def fill_year(ndvi: np.ndarray) -> np.ndarray:
    """(12, h, w): NaN is filled between the seen months before and after, around the turn of the year."""
    year = np.concatenate([ndvi, ndvi, ndvi])
    n = len(year)
    before, after = np.empty_like(year), np.empty_like(year)
    to_before, to_after = np.empty_like(year), np.empty_like(year)
    last, away = np.full(ndvi.shape[1:], np.nan, "float32"), np.full(ndvi.shape[1:], 99.0, "float32")
    for order, value, distance in ((range(n), before, to_before), (range(n - 1, -1, -1), after, to_after)):
        last, away = last * np.nan, away * 0 + 99.0
        for i in order:
            seen = np.isfinite(year[i])
            last = np.where(seen, year[i], last)
            away = np.where(seen, 0.0, away + 1)
            value[i], distance[i] = last, away
    total = np.maximum(to_before + to_after, 1e-6)
    mixed = np.where(to_before == 0, before, (before * to_after + after * to_before) / total)
    mixed = np.where(np.isfinite(mixed), mixed, np.where(np.isfinite(before), before, after))
    return mixed[12:24]


def run(ws, log) -> dict:
    files = [ws.p("raw", "sentinel2", f"ndvi_{m:02d}.tif") for m in range(1, 13)]
    out = ws.norm("seasons")
    have = [f for f in files if f.exists()]
    if len(have) < 6:
        shutil.rmtree(out, ignore_errors=True)
        log("  no monthly pictures (fetch --only sentinel2): clients go by the calendar alone")
        return {"months": len(have)}
    with rasterio.open(have[0]) as ds:
        shape = ds.shape
    ndvi = np.full((12, *shape), np.nan, "float32")
    for m, f in enumerate(files):
        if f.exists():
            with rasterio.open(f) as ds:
                raw = ds.read(1).astype("float32")
            ndvi[m] = np.where(raw > 0, (raw - 20) / 200, np.nan)
    seen = float(np.isfinite(ndvi).mean())
    green = np.clip((np.nan_to_num(fill_year(ndvi), nan=BARE) - BARE) / (LUSH - BARE), 0, 1)
    out.mkdir(exist_ok=True)
    names = [f"{m:02d}.png" for m in range(1, 13)]
    for m, name in enumerate(names):
        Image.fromarray((green[m] * 255 + 0.5).astype("uint8")).save(out / name, optimize=True)
    entry = ws.entry(have[0])
    (out / "seasons.json").write_text(json.dumps({
        "version": 1, "about": "Greenness of the ground (0..255) in each month, January first. East is right, north is up, in the plane that touches the Earth in the middle.",
        "months": names, "middle": entry["middle"], "size_m": entry["size_m"], "attribution": config.S2_ATTRIBUTION}, indent=1), encoding="utf-8")
    if config.S2_ATTRIBUTION not in ws.manifest["attribution"]:
        ws.manifest["attribution"].append(config.S2_ATTRIBUTION)
    log("  green, month by month (%): " + " ".join(f"{green[m].mean() * 100:.0f}" for m in range(12)))
    return {"months": len(have), "seen": round(seen, 3), "size": list(shape), "outputs": ["norm/seasons/seasons.json"]}
