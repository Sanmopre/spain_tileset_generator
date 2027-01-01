# Adding a country

What a new country needs.

The tiler and `fetch-core` are shared; a country is one more Python package (say `germany-fetch`) that depends on
`fetch-core` and builds a `Provider` ([fetch-core/src/fetch_core/provider.py](../../fetch-core/src/fetch_core/provider.py);
[spain-fetch/src/spain_fetch/provider.py](../../spain-fetch/src/spain_fetch/provider.py) is the worked example):

| Provider field | Spain | what to give for a new country |
|---|---|---|
| `crs` | `EPSG:25830` | a projected CRS in metres covering the country (Germany: EPSG:25832) |
| `region` | ES, right, REDNAP, 1.668 m, plaster, Catastro, IGN | `country`, `driving_side`, `vertical_datum`, `rail_gauge_m`, `wall_material`, `cadastre {id, name, use_codes}`, `hydrography {id, name}`: written to `manifest.workspace.region` |
| `fetchers` | mdt, pnoa, siose, sigpac, catastro, parcels, hydro, geoid, heights (lidar_grids) + the core's | one module per national source (`async def fetch(ws, http, log) -> dict`); the core adds osm, coastline, worldcover, gsw, bathymetry |
| `build_steps` / `build_funcs` | dem, ortho, catastro, hydro, landcover, forest + the core's | at least `dem` (writes `norm/dem_orthometric.tif`, `dem_ellipsoidal.tif` and `geoid.tif`), `ortho` and `landcover`; the rest are optional (the tiler reads what is there). The core step `clean_photo` takes [shadows and cars](aerial-photo.md) out of any sharp orthophoto: list it after `landcover`; the month of the flight in the manifest (`files[].flight.date`) helps it |
| `profiles`, `attribution`, `classes_extra` | full / lowres, IGN credits, SIOSE code table | workspace profiles (sources and steps), the credit lines, extra class mappings for national land cover |
| `region_dir` | `regions/es/` | building zones, landmarks, aeroway and land-cover overrides, example AOIs |
| `upgrade` | v1 → v2 migration | how to bring old workspaces of this fetcher to the current contract |

Then `app = make_app(PROVIDER)` is the whole CLI, and `tools/pipeline.py --country de` picks it up once `de` is added
to its `FETCHERS`. Nothing in `tiler/` changes. A forest step, if there is one, also writes
`build.forest.species_groups` (code → name, `model_group`, height range) and `build.forest.credits` to the manifest.
