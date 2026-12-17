from __future__ import annotations

import asyncio
import json
from typing import Awaitable, Callable, Iterable

from shapely.geometry import shape

from .. import config


def aoi_bbox(ws, margin: float = 0.01) -> list[float]:
    """Buffered AOI bounds in WGS84 (west, south, east, north) plus a margin in degrees."""
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    buffered = shape(next(f for f in aoi["features"] if f["properties"].get("role") == "buffered")["geometry"])
    w, s, e, n = buffered.bounds
    return [round(v, 5) for v in (w - margin, s - margin, e + margin, n + margin)]


async def run_all(items: Iterable, job: Callable[[object], Awaitable[str]],
                  limit: int = config.MAX_JOBS) -> dict:
    """Runs jobs concurrently and counts outcomes.

    At most `limit` jobs run at once, started in order. The Http object limits requests per host, but a job also
    holds memory (an orthophoto chunk is a 75 MB image) and only writes its file when it is complete: starting every chunk
    at once made memory grow with the area (36 GB for 477 chunks) and no chunk finished until the very end, so an
    interrupted run saved nothing. With a small limit, chunks finish one after another and are recorded as they go.
    """
    sem = asyncio.Semaphore(max(1, limit))

    async def bounded(item):
        async with sem:
            return await job(item)

    results = await asyncio.gather(*(bounded(i) for i in items), return_exceptions=True)
    summary: dict[str, int] = {}
    for r in results:
        key = r if isinstance(r, str) else f"error: {r!r}"[:120]
        summary[key] = summary.get(key, 0) + 1
    return summary
