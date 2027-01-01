"""spain-fetch as a fetch_core provider: Spanish sources (IGN MDT / PNOA / SIOSE / hydrography, Catastro, MFE25),
the Spanish workspace CRS and the regional facts the tiler needs (written to manifest workspace.region)."""
from __future__ import annotations

import os
import shutil
import sqlite3
from pathlib import Path

from fetch_core.provider import Provider

from . import __version__, config

REGION = {
    "country": "ES",
    "driving_side": "right",
    "vertical_datum": "REDNAP",          # orthometric heights of MDT05 / the water levels (EPSG:5782, Alicante)
    "rail_gauge_m": 1.668,               # Iberian gauge (untagged main lines)
    "wall_material": "plaster",          # whitewashed or rendered: the common Spanish wall
    "cadastre": {"id": "catastro", "name": "Catastro",
                 "use_codes": "1_residential, 2_agriculture, 3_industrial, 4_1_office, 4_2_retail, 4_3_publicServices"},
    "hydrography": {"id": "ign", "name": "IGN"},
}

# A rebuilt step makes these stale (they run again after it if the workspace had them), in this order.
FOLLOWUPS = [
    (("dem", "osm", "catastro"), ("lidar",), "what the points correct is rebuilt"),
    (("osm", "catastro", "lidar", "dem"), ("forms",), "the buildings are new: what is no house has to leave them again"),
    (("forms",), ("city_roofs", "heights"), "towers are buildings of their own"),
    (("osm", "catastro", "lidar", "dem"), ("city_roofs",), "the measured roofs divide the buildings again"),
    (("city_roofs",), ("landmarks", "grounds", "heights", "plots"), "the buildings are divided at the levels of their roofs"),
    (("lidar",), ("airport", "landmarks", "grounds", "roadnet", "landcover", "heights", "forest", "crops"), "the points changed the ground, buildings and trees"),
    (("dem",), ("airport", "landmarks", "grounds"), "dem is rebuilt"),
    (("osm",), ("catastro", "landmarks", "grounds", "roadnet", "hydro", "landcover", "heights", "forest", "crops", "industry", "stations", "motorway", "plots"), "osm rebuilds the database"),
    (("catastro",), ("grounds", "roadnet", "landcover", "heights", "forest", "crops", "industry", "stations", "motorway", "plots"), "catastro changed the buildings"),
    (("roadnet",), ("lidar_streets", "landcover", "heights", "stations", "motorway", "plots"), "the streets changed"),
    (("dem", "lidar"), ("hydro",), "the water's surfaces and beds are measured from the ground"),
    (("sea", "hydro", "ortho"), ("industry", "stations", "motorway", "plots"), "the water or the photo changed"),
    (("industry",), ("stations", "motorway", "plots"), "nothing stands on tanks, yards and cranes"),
    (("dem", "lidar", "airport"), ("stations", "motorway"), "the ground changed"),
    (("stations",), ("motorway", "plots"), "the platforms changed"),
    (("motorway",), ("plots",), "walls keep off petrol stations"),
    (("airport",), ("heights",), "airport grading changes the ground"),
    (("landmarks",), ("grounds", "landcover", "heights"), "landmarks changed"),
    (("ortho",), ("grounds",), "courts take their colour from the photo"),
    (("osm", "catastro", "lidar", "airport", "heights", "sea"), ("helipads",), "the buildings or the ground under helipads changed"),
    (("grounds",), ("landcover", "heights", "stations", "motorway", "plots"), "the ground under courts is levelled, and walls keep off them"),
    (("heights", "ortho"), ("roofs",), "the buildings or the photo changed"),
    (("hydro", "sea"), ("hydro", "landcover"), "the water changed"),
    (("ortho",), ("crops",), "the orthophoto changed"),
    (("ortho", "dem", "osm", "catastro", "lidar", "city_roofs", "landcover"), ("clean_photo",), "the photo, or what throws the shadows in it, changed"),
    (("dem", "lidar", "airport", "landmarks", "ortho"), ("horizon",), "the horizon joins the area's ground and photo"),
    (("horizon",), ("around",), "towns and woods stand on the horizon's ground"),
    (("osm", "forms", "landmarks"), ("names",), "the names come from the map"),
    (("osm", "catastro", "lidar", "roadnet", "hydro", "crops", "industry", "stations", "motorway", "plots"), ("countryside",), "what fences, heaps and machines keep off has changed"),
    (("sea", "dem", "osm", "landmarks", "grounds", "countryside"), ("places",), "what tombs, parasols and lifts keep off or stand on has changed"),
    (("sea", "dem", "lidar", "airport", "landmarks", "landcover", "ortho", "horizon"), ("shore",), "the sea floor and the wet sand lie in the ground and the photo"),
    (("dem", "lidar"), ("floods",), "a flood is as deep over the ground as the maps say"),
]


def _check(settings: dict) -> None:
    if float(settings["dem_res_m"]) not in config.MDT_PRODUCTS:
        raise ValueError(f"--dem-res must be one of {list(config.MDT_PRODUCTS)}")


def _build_funcs() -> dict:
    from .build import steps
    return steps()


def _fetchers() -> dict:
    from .fetchers import fetchers
    return fetchers()


def _rename_columns(db: Path, layer: str, names: dict, log) -> None:
    if not db.exists():
        return
    con = sqlite3.connect(db)
    try:
        if not con.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name=?", (layer,)).fetchone():
            return
        cols = {r[1] for r in con.execute(f'PRAGMA table_info("{layer}")')}
        has_dc = con.execute("SELECT 1 FROM sqlite_master WHERE name='gpkg_data_columns'").fetchone() is not None
        for old, new in names.items():
            if old in cols and new not in cols:
                con.execute(f'ALTER TABLE "{layer}" RENAME COLUMN "{old}" TO "{new}"')
                if has_dc:
                    con.execute("UPDATE gpkg_data_columns SET column_name=? WHERE table_name=? AND column_name=?",
                                (new, layer, old))
                log(f"  {layer}.{old} -> {new}")
        con.commit()
    finally:
        con.close()


def upgrade(ws, log) -> None:
    """Schema 1 -> 2: the geoid grid at norm/geoid.tif, neutral column names, the forest step's credits."""
    build = ws.manifest.setdefault("build", {})
    raw_geoid = ws.p("raw", "geoid", "es_ign_egm08-rednap.tif")
    if "dem" in build and raw_geoid.exists():
        shutil.copyfile(raw_geoid, ws.norm("geoid.tif"))
        build["dem"].setdefault("geoid", {})["grid"] = "norm/geoid.tif"
        log("  norm/geoid.tif written")
    _rename_columns(ws.db_path, "osm_buildings",
                    {f"cat_{k}": f"cadastre_{k}" for k in ("ref", "use", "year", "dwellings", "units", "condition")},
                    log)
    _rename_columns(ws.db_path, "water_bodies", {"ign_level": "mapped_level"}, log)
    # woody crops have classes of their own (olive groves, vineyards, orchards)
    table, text = ws.p("classes.yaml"), ws.p("classes.yaml").read_text(encoding="utf-8")
    if "olive_grove" not in text:
        table.with_name("classes_old.yaml").write_text(text, encoding="utf-8")
        table.write_text(ws.default_classes(PROVIDER), encoding="utf-8")
        ws.write_classes_json()
        log("  classes.yaml: olive groves, vineyards and orchards added (the old one is classes_old.yaml); build landcover again")
    f = build.get("forest")
    if f is not None and "credits" not in f:
        from .build.forest import CANOPY_CREDIT, MFE_CREDIT
        f["credits"] = [c for c, on in ((CANOPY_CREDIT, bool(f.get("canopy_tiles"))),
                                        (MFE_CREDIT, bool(f.get("mfe25_stands")))) if on]


PROVIDER = Provider(
    name="spain-fetch",
    version=__version__,
    description="Download and align Spanish open geodata for one AOI into a workspace.",
    crs=config.WORK_CRS,
    region=REGION,
    attribution=config.ATTRIBUTION,
    profiles=config.PROFILES,
    sources=config.ALL_SOURCES + config.EXTRA_SOURCES,
    fetchers=_fetchers,
    build_steps=config.ALL_BUILD_STEPS,
    build_funcs=_build_funcs,
    build_followups=FOLLOWUPS,
    setting_keys={"ortho_res": "pnoa_res_m", "dem_res": "dem_res_m", "landcover_res": "landcover_res_m"},
    check_settings=_check,
    classes_extra=(Path(__file__).parent / "data" / "siose_classes.yaml").read_text(encoding="utf-8"),
    region_dir=Path(__file__).resolve().parents[3] / "regions" / "es",
    lidar_dir=Path(os.environ.get("SPAIN_LIDAR_DIR") or Path(__file__).resolve().parents[3] / "data" / "lidar"),
    lidar_credit=config.LIDAR_ATTRIBUTION,
    lidar_grid_year=config.LIDAR_GRID_YEAR,
    chunked_sources=(("mdt", "tif"), ("pnoa", "tif"), ("siose", "gpkg")),
    upgrade=upgrade,
)
