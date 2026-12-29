"""What a country fetcher gives the shared core: its sources, build steps, CRS, profiles and regional facts.

The core (workspace, chunk grid, HTTP, the global sources and the generic build steps) knows nothing about any
country. A country package (one per country) builds one Provider and starts the CLI with it:

    from fetch_core.cli import make_app
    app = make_app(PROVIDER)

Everything the tiler needs to know about the region goes into the workspace manifest (workspace.region, see
contract/manifest.schema.json): the tiler reads no country-specific constant.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Awaitable, Callable

# A fetcher: async fetch(ws, http, log) -> summary dict. A build step: run(ws, log) -> report dict.
Fetcher = Callable[..., Awaitable[dict]]
BuildStep = Callable[..., dict]


@dataclass
class Provider:
    name: str                          # CLI and generator name, e.g. "<country>-fetch"
    version: str
    description: str                   # CLI help
    crs: str                           # workspace CRS: projected, metres (e.g. a UTM zone of the national datum)
    # manifest workspace.region: country (ISO 3166-1 alpha-2), driving_side, vertical_datum, rail_gauge_m,
    # wall_material, cadastre {id, name, use_codes}, hydrography {id, name}
    region: dict
    attribution: list[str]             # initial attribution list (build steps add the sources they use)
    profiles: dict                     # name -> {sources, build_steps, ...settings written to manifest.workspace}
    sources: list[str]                 # every source, in fetch order
    fetchers: Callable[[], dict[str, Fetcher]]   # lazy: name -> fetcher
    build_steps: list[str]             # every build step, in run order
    build_funcs: Callable[[], dict[str, BuildStep]]  # lazy: name -> step
    # When a step runs, these follow if the workspace already had them: [(triggers, followers, why), ...],
    # applied in order (see fetch_core.build.run_build).
    build_followups: list[tuple[tuple[str, ...], tuple[str, ...], str]] = field(default_factory=list)
    # init --ortho-res / --dem-res / --landcover-res: the manifest.workspace keys they set, and a check of the
    # finished settings (raise ValueError)
    setting_keys: dict[str, str] = field(default_factory=dict)
    check_settings: Callable[[dict], None] | None = None
    classes_extra: str = ""            # YAML text appended to the core classes.yaml (national class mappings)
    region_dir: Path | None = None     # regional inputs: landmarks/landmarks.yaml, overrides/aeroways, overrides/landcover
    lidar_dir: Path | None = None      # classified point clouds (LAS / LAZ) that people put there: build step lidar
    lidar_credit: str = ""             # attribution when they are used
    lidar_grid_year: int = 0           # first year of the flights behind raw/lidar_grids: buildings from then on keep their mapped height
    chunked_sources: tuple[tuple[str, str], ...] = ()  # (source, file extension) of per-chunk raw files, for status
    upgrade: Callable | None = None    # upgrade(ws, log): bring an older workspace's own files to the contract


_current: Provider | None = None


def use(p: Provider) -> None:
    global _current
    _current = p


def current() -> Provider | None:
    """The provider of the running CLI (None in tests that call core steps directly)."""
    return _current


def region_path(*parts: str) -> Path | None:
    """A path under the current provider's region directory, or None without one."""
    p = current()
    return p.region_dir.joinpath(*parts) if p and p.region_dir else None
