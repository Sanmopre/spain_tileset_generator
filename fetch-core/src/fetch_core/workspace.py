"""Workspace layout and manifest.json: the contract between the fetchers and the tiler
(contract/manifest.schema.json)."""
from __future__ import annotations

import datetime as dt
import hashlib
import json
import os
import shutil
import threading
import time
from importlib import resources
from pathlib import Path

import yaml

from . import config
from .grid import Chunk

SCHEMA_VERSION = "2.0.0"


def now_iso() -> str:
    return dt.datetime.now(dt.timezone.utc).replace(microsecond=0).isoformat()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


class Workspace:
    def __init__(self, root: str | os.PathLike):
        self.root = Path(root).resolve()
        self._lock = threading.Lock()
        self._saved_at = 0.0
        self._timer: threading.Timer | None = None
        self._manifest: dict | None = None

    # ---- paths -------------------------------------------------------------
    @property
    def name(self) -> str:
        return self.root.name

    def p(self, *parts: str) -> Path:
        return self.root.joinpath(*parts)

    @property
    def manifest_path(self) -> Path:
        return self.p("manifest.json")

    @property
    def db_path(self) -> Path:
        """GeoPackage standing in for the PostGIS schema ws_<name> (see journal)."""
        return self.p("db", f"ws_{self.name.replace('-', '_')}.gpkg")

    def raw(self, source: str) -> Path:
        d = self.p("raw", source)
        d.mkdir(parents=True, exist_ok=True)
        return d

    def norm(self, name: str = "") -> Path:
        d = self.p("norm")
        d.mkdir(parents=True, exist_ok=True)
        return d / name if name else d

    def rel(self, path: Path) -> str:
        return Path(path).resolve().relative_to(self.root).as_posix()

    @property
    def crs(self) -> str:
        """The workspace CRS (projected, metres): every raster and vector of the workspace is in it."""
        return self.manifest["workspace"]["crs"]

    # ---- creation ----------------------------------------------------------
    def create(self, aoi_fc: dict, chunks: list[Chunk], buffer_m: float, provider) -> None:
        self.root.mkdir(parents=True, exist_ok=True)
        for s in provider.sources:
            self.raw(s)
        self.norm()
        self.p("db").mkdir(exist_ok=True)
        (self.p("aoi.geojson")).write_text(json.dumps(aoi_fc, indent=1), encoding="utf-8")
        classes = self.p("classes.yaml")
        if not classes.exists():
            classes.write_text(self.default_classes(provider), encoding="utf-8")
        m = self.manifest if self.manifest_path.exists() else self._empty_manifest(provider)
        if m.get("workspace", {}).get("crs") not in (None, provider.crs):
            raise ValueError(f"the workspace is in {m['workspace']['crs']}, the fetcher works in {provider.crs}")
        m["workspace"].update(
            {
                "name": self.name,
                "crs": provider.crs,
                "region": provider.region,
                "chunk_size_m": config.CHUNK_SIZE_M,
                "buffer_m": buffer_m,
                "updated": now_iso(),
            }
        )
        m["chunks"] = [c.id for c in chunks]
        self._manifest = m
        self.save()
        self.write_classes_json()

    @staticmethod
    def default_classes(provider) -> str:
        src = resources.files("fetch_core").joinpath("data/classes.yaml").read_text(encoding="utf-8")
        return src.rstrip("\n") + "\n\n" + provider.classes_extra if provider.classes_extra else src

    def _empty_manifest(self, provider) -> dict:
        return {
            "schema_version": SCHEMA_VERSION,
            "generator": f"{provider.name} {provider.version}",
            "workspace": {"created": now_iso()},
            "chunks": [],
            "files": {},
            "failures": {},
            "vintages": {},
            "build": {},
            "attribution": list(provider.attribution),
        }

    # ---- manifest ----------------------------------------------------------
    @property
    def manifest(self) -> dict:
        if self._manifest is None:
            self._manifest = json.loads(self.manifest_path.read_text(encoding="utf-8"))
        return self._manifest

    def save(self) -> None:
        with self._lock:
            tmp = self.manifest_path.with_suffix(".json.part")
            tmp.write_text(json.dumps(self.manifest, indent=1, ensure_ascii=False), encoding="utf-8")
            os.replace(tmp, self.manifest_path)
            self._saved_at = time.monotonic()

    def save_soon(self, every_s: float = 3.0) -> None:
        """Saves the manifest, at most every `every_s`; a change that comes sooner is saved when that time is over.
        So finished chunks are in the manifest within seconds, also when no other chunk follows for a while, and an
        interrupted fetch goes on from them instead of downloading them again."""
        wait = every_s - (time.monotonic() - self._saved_at)
        if wait <= 0:
            self.save()
            return
        with self._lock:
            if self._timer is None or not self._timer.is_alive():
                self._timer = threading.Timer(wait, self._late_save)
                self._timer.daemon = True
                self._timer.start()

    def _late_save(self) -> None:
        try:
            self.save()
        except RuntimeError:
            pass  # the manifest changed while it was written out: the next save has it

    @property
    def chunks(self) -> list[Chunk]:
        return [Chunk.parse(c) for c in self.manifest["chunks"]]

    def record_file(self, path: Path, *, source: str, url: str | None, chunk: str | None,
                    crs: str | None, vintage: str | None, extra: dict | None = None) -> dict:
        entry = {
            "source": source,
            "url": url,
            "chunk": chunk,
            "crs": crs,
            "bytes": path.stat().st_size,
            "sha256": sha256_file(path),
            "fetched_at": now_iso(),
            "vintage": vintage,
        }
        if extra:
            entry.update(extra)
        with self._lock:
            self.manifest["files"][self.rel(path)] = entry
            self.manifest["failures"].pop(self.rel(path), None)
        self.save_soon()
        return entry

    def record_failure(self, path: Path, source: str, chunk: str | None, error: str) -> None:
        with self._lock:
            self.manifest["failures"][self.rel(path)] = {
                "source": source, "chunk": chunk, "error": error[:500], "at": now_iso()}

    def entry(self, path: Path) -> dict | None:
        return self.manifest["files"].get(self.rel(path))

    def is_done(self, path: Path, opener=None) -> bool:
        """Done = file exists, matches the manifest checksum and (optionally) opens."""
        e = self.entry(path)
        if e is None or not path.exists():
            return False
        if path.stat().st_size != e["bytes"] or sha256_file(path) != e["sha256"]:
            return False
        if opener is not None:
            try:
                opener(path)
            except Exception:
                return False
        return True

    def set_vintage(self, source: str, value) -> None:
        with self._lock:
            self.manifest["vintages"][source] = value

    # ---- classes ---------------------------------------------------------------
    def classes(self) -> dict:
        return yaml.safe_load(self.p("classes.yaml").read_text(encoding="utf-8"))

    def write_classes_json(self) -> None:
        """JSON mirror of classes.yaml so the C++ tiler needs no YAML parser."""
        c = self.classes()
        self.p("classes.json").write_text(json.dumps(c, indent=1), encoding="utf-8")

    def clean_parts(self) -> int:
        n = 0
        for p in self.p("raw").rglob("*.part"):
            p.unlink(missing_ok=True)
            n += 1
        return n


def remove_tree(p: Path) -> None:
    shutil.rmtree(p, ignore_errors=True)
