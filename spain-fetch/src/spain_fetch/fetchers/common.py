from __future__ import annotations

import asyncio
from typing import Awaitable, Callable, Iterable


async def run_all(items: Iterable, job: Callable[[object], Awaitable[str]]) -> dict:
    """Runs jobs concurrently (the Http object limits per-host parallelism) and counts outcomes."""
    results = await asyncio.gather(*(job(i) for i in items), return_exceptions=True)
    summary: dict[str, int] = {}
    for r in results:
        key = r if isinstance(r, str) else f"error: {r!r}"[:120]
        summary[key] = summary.get(key, 0) + 1
    return summary
