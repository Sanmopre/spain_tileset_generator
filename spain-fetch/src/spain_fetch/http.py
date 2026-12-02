"""Polite async HTTP: per-host concurrency limits, exponential backoff, *.part files."""
from __future__ import annotations

import asyncio
import os
from pathlib import Path
from urllib.parse import urlsplit

import httpx
from tenacity import (AsyncRetrying, retry_if_exception, stop_after_attempt,
                      wait_exponential_jitter)

from . import config


class RetryableHTTP(Exception):
    pass


def _retryable(exc: BaseException) -> bool:
    if isinstance(exc, RetryableHTTP):
        return True
    return isinstance(exc, (httpx.TransportError, httpx.TimeoutException))


class Http:
    def __init__(self, max_per_host: int = config.MAX_PER_HOST):
        self.max_per_host = max_per_host
        self._sems: dict[str, asyncio.Semaphore] = {}
        self.client = httpx.AsyncClient(
            headers={"User-Agent": config.USER_AGENT},
            timeout=httpx.Timeout(config.HTTP_TIMEOUT_S, connect=30.0),
            follow_redirects=True,
        )
        self.requests = 0
        self.bytes = 0

    async def __aenter__(self):
        return self

    async def __aexit__(self, *a):
        await self.client.aclose()

    def _sem(self, url: str) -> asyncio.Semaphore:
        host = urlsplit(url).netloc
        if host not in self._sems:
            self._sems[host] = asyncio.Semaphore(self.max_per_host)
        return self._sems[host]

    async def _attempts(self, attempts: int | None = None):
        async for attempt in AsyncRetrying(
            retry=retry_if_exception(_retryable),
            stop=stop_after_attempt(attempts or config.MAX_RETRIES),
            wait=wait_exponential_jitter(initial=2, max=60),
            reraise=True,
        ):
            yield attempt

    @staticmethod
    def _check(r: httpx.Response) -> None:
        if r.status_code == 429 or r.status_code >= 500:
            raise RetryableHTTP(f"HTTP {r.status_code} for {r.url}")
        if r.status_code >= 400:
            raise httpx.HTTPStatusError(
                f"HTTP {r.status_code} for {r.url}: {r.text[:300]}", request=r.request, response=r)

    async def get_bytes(self, url: str, params: dict | None = None, attempts: int | None = None) -> bytes:
        async for attempt in self._attempts(attempts):
            with attempt:
                async with self._sem(url):
                    r = await self.client.get(url, params=params)
                    self.requests += 1
                self._check(r)
                self.bytes += len(r.content)
                return r.content
        raise AssertionError("unreachable")

    async def download(self, url: str, dest: Path, params: dict | None = None,
                       expect_content_type: str | None = None) -> Path:
        """Streams to dest.part, then renames. Returns dest."""
        dest.parent.mkdir(parents=True, exist_ok=True)
        part = dest.with_name(dest.name + ".part")
        async for attempt in self._attempts():
            with attempt:
                async with self._sem(url):
                    async with self.client.stream("GET", url, params=params) as r:
                        self.requests += 1
                        if r.status_code >= 400:
                            await r.aread()
                        self._check(r)
                        ctype = r.headers.get("content-type", "")
                        if expect_content_type and expect_content_type not in ctype:
                            body = (await r.aread())[:300]
                            raise httpx.HTTPError(
                                f"unexpected content-type {ctype!r} from {r.url}: {body!r}")
                        with open(part, "wb") as f:
                            async for block in r.aiter_bytes(1 << 16):
                                f.write(block)
                                self.bytes += len(block)
        os.replace(part, dest)
        return dest
