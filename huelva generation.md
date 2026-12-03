# Huelva 50 x 50 km generation

Plan, progress and how to resume the generation of the 50 x 50 km Huelva tileset. Everything needed to pick it up
later is here; the pipeline itself is resumable (see "Resuming").

## What is being generated

| | |
|---|---|
| AOI file | `examples/huelva50_aoi.geojson` |
| Area | 37.0368 – 37.4860 N, 7.2269 – 6.6625 W (50 x 50 km, centred on 37.2614 N, 6.9447 W) |
| With the 1 km buffer | 54.2 x 54.0 km, **477 chunks** of 2.5 km (EPSG:25830 grid; the buffer has rounded corners) |
| Contents | Huelva, Punta Umbría, Aljaraque, Gibraleón, Moguer, Palos, Cartaya, San Juan del Puerto, Odiel and Tinto estuary; about 25 % sea |
| Workspace (sources) | `ws/huelva50` |
| Tileset (output) | `tiles/huelva50` (root: `tiles/huelva50/tileset.json`) |
| Log | `logs/huelva50.log` (appended on every run) |
| Command | `.\run_pipeline.ps1 -Aoi examples\huelva50_aoi.geojson -Name huelva50 *>> logs\huelva50.log` |
| Parameters | the `run_pipeline.ps1` defaults: terrain `--leaf-level 17 --tex 256` (0.5 m PNOA), textured buildings and roads, low-poly trees, street furniture, validation on |
| Started | 2026-12-03 13:54 (commit a81b35a + this file) |

The 10 x 10 km run (`ws/huelva`, `tiles/huelva`, `examples/huelva_aoi.geojson`) is separate and stays as it is.

## Pipeline steps and estimates

Estimates are the measured 10 x 10 km Huelva run (32 chunks) scaled to 477 chunks and to the OSM / land-cover
content of the big box.

| # | Step (log header `== name`) | What it does | Estimated time | Estimated size |
|---|---|---|---|---|
| 1 | init | workspace skeleton, chunk list | seconds | – |
| 2 | fetch: mdt | MDT05 elevation, 477 chunks (sea chunks fail as "out of coverage": expected) | ~1 min | ~0.25 GB |
| 3 | fetch: pnoa | PNOA orthophotos 0.5 m, 477 chunks (~37 s each) | **~5 h** | ~3.2 GB |
| 4 | fetch: osm | Geofabrik Andalucía extract | ~5 min | 0.2 GB |
| 5 | fetch: siose | SIOSE land cover WFS, 477 chunks (~21 s each) | **~3 h** | ~0.6 GB |
| 6 | fetch: worldcover, geoid | ESA WorldCover tile, geoid grid | ~1 min | small |
| 7 | status | chunks done / missing / failed per source | seconds | – |
| 8 | build | DEM, ortho mosaic (COG), OSM database, land cover | ~35 min | ~5.3 GB (`norm/`, `db/`) |
| 9 | terrain | terrain tiles with baked PNOA | ~40 min | 3.8 – 5.3 GB, 160–220k tiles |
| 10 | buildings | ~11k OSM buildings | < 1 min | ~85 MB |
| 11 | trees | 7–12 M trees, low-poly | ~2 min | 0.6 – 1.0 GB |
| 12 | water | estuaries, marshes, reservoirs | < 1 min | 30 – 60 MB |
| 13 | roads | ~23k OSM ways | < 1 min | 150 – 250 MB |
| 14 | furniture | ~8k OSM nodes | < 1 min | ~13 MB |
| 15 | assemble | root tileset.json, viewer, validation | 25 – 40 min | validation report ~0.8 GB |

Totals: about **10 h**, **~10 GB** of sources in `ws/huelva50`, **~5–7 GB** of tiles in `tiles/huelva50`
(~16 GB of disk with the validation report; 162 GB were free at the start).

## Checking progress

* Step reached: the last `== name` line of `logs/huelva50.log`, e.g. `Select-String "^== " logs\huelva50.log`.
  Each finished step prints its duration on the next `   123,4s` line.
* Chunks downloaded per source, at any time (also while it runs):
  `.venv\Scripts\spain-fetch.exe status --ws ws\huelva50`
  (`done` = downloaded and verified, `missing` = not yet, `failed` = tried and failed; failed chunks are retried
  by the next `fetch`).
* Files on disk: `ws/huelva50/raw/pnoa` (one `.tif` per finished chunk), `ws/huelva50/raw/siose`.

## Progress log

Update this table when checking in (date, step reached, chunks done, notes).

| Date | Step | PNOA done | SIOSE done | Notes |
|---|---|---|---|---|
| 2026-12-03 13:54 | started | 0 / 477 | 0 / 477 | full run started in the background |
| 2026-12-03 14:35 | fetch: pnoa | 0 / 477 | 0 / 477 | stopped: the PNOA fetcher started all 477 chunk jobs at once (15 GB RAM and growing, ~36 GB needed of 32 GB; no chunk finished before the end). Fixed in `fetchers/common.py` (at most 6 chunk jobs at a time, `config.MAX_JOBS`) and restarted with the same command |
| 2026-12-03 ~17:35 | terrain | 379 / 477 | 477 / 477 | downloads complete in 2 h 27 min (PNOA 98 and MDT 58 failures are all sea: "out of coverage"); build 24 min (ortho 110000 x 115000 px, 346k SIOSE polygons). Terrain (195,613 tiles) was killed by mistake at 47,750 tiles while stopping another run |
| 2026-12-03 ~17:40 | terrain | – | – | resumed from the terrain step (no downloads or build redone), now with `--clip ws\huelva50` so the area can sit inside a low-resolution background |
| 2026-12-03 18:41 | done (validation separate) | 379 / 477 | 477 / 477 | **built, 6.0 GB**: terrain 168,892 tiles / 4.6 GB (40 min); trees 18.0 M / 1.1 GB; roads 16,990 ways (295 bridges, 2,185 zebras) / 319 MB; buildings 76 MB; water 581 bodies / 19 MB; furniture 3,307 objects / 12 MB. The validator did not start from `assemble` (exit 1 at this size); run by hand with a larger Node heap, report in `logs/huelva50_validate.log` |
| 2026-12-03 21:38 | sea rebuild | – | – | coastline from Overpass (18 ways) → 921 km2 of sea; sea floor at -5 m under 429 km2; white PNOA repainted in 36 coastal chunks; terrain rebuilt (195,613 tiles, 35 min) and water with the sea (500 standing + 82 flowing bodies, 1,251 tiles); 5.6 GB; `validate_counts`: 0 errors, 0 warnings |

## Resuming

Every download is cached per chunk and checked against the manifest, so **re-running the same command resumes**:
`init` keeps the existing manifest and chunk records, and `fetch` skips every chunk that is already done
(only missing and failed chunks are requested). The OSM extract is reused for a day, then re-downloaded only if
Geofabrik has a newer one.

Caveat for the run started at 14:36: until 2026-12-03 ~17:10 the manifest was written only when a whole source
had finished (each chunk was in the manifest in memory only). That run uses the old code, so if it is stopped in the
middle of a source (SIOSE), the chunks of that source fetched so far are downloaded again; finished sources (MDT,
PNOA) are kept. Runs started later save the manifest every 10 s while downloading.

1. If a run is still going (look for `powershell` / `spain-fetch` / `spain-tiler` processes), wait or stop it.
   Stopping in the middle of a download is safe: an unfinished chunk is not recorded as done and is fetched again.
2. Run the same command again from the repository root:
   ```powershell
   .\run_pipeline.ps1 -Aoi examples\huelva50_aoi.geojson -Name huelva50 *>> logs\huelva50.log
   ```
   It redoes the cheap steps after the fetch (build ~35 min, terrain ~40 min, layers, assemble), which is fine.

Resuming only a later stage, when the downloads are complete (`spain-fetch status` shows 0 missing):

```powershell
$ws = "ws\huelva50"; $out = "tiles\huelva50"; $t = ".\spain-tiler\build\release\spain-tiler.exe"
.venv\Scripts\spain-fetch.exe build --ws $ws                       # all build steps (dem,ortho,osm,landcover,heights)
& $t terrain   --ws $ws --out $out --leaf-level 17 --tex 256
& $t buildings --ws $ws --out $out --textures assets\textures
& $t trees     --ws $ws --out $out --assets assets\trees
& $t water     --ws $ws --out $out
& $t roads     --ws $ws --out $out --textures assets\textures
& $t furniture --ws $ws --out $out --assets assets\furniture
$env:Path = "C:\Program Files\nodejs;" + $env:Path
& $t assemble  --out $out --validator tools\node_modules\.bin\3d-tiles-validator.cmd   # leave out --validator to skip validation
```

### When some chunks failed

The fetch step does not stop the pipeline when chunks fail (the 10 km run had 2 PNOA failures out of 32, from WMS
timeouts). After the run, check `spain-fetch status --ws ws\huelva50`:

* **MDT failures** on sea chunks are expected ("nodata share ... out of coverage"): there is no land to show.
* **PNOA or SIOSE failures** on land leave holes (no imagery / no land-cover detail). Fix them with:
  ```powershell
  .venv\Scripts\spain-fetch.exe fetch --ws ws\huelva50              # retries only the failed / missing chunks
  .venv\Scripts\spain-fetch.exe build --ws ws\huelva50 --steps ortho        # PNOA fixed
  .venv\Scripts\spain-fetch.exe build --ws ws\huelva50 --steps landcover    # SIOSE fixed
  ```
  then re-run `terrain` (and `trees` after a land-cover change) and `assemble` as above.
  The failure reasons are in `ws/huelva50/manifest.json` (failures section).

## Viewing in Godot

The test scene `C:\Repos\3D-Tiles-For-Godot\test_project\scenes\cdb_tileset.tscn` loads the tileset in its `url`;
set it to `C:/Repos/spain_tileset_generator/tiles/huelva50/tileset.json`. Start views (ellipsoidal heights; the
geoid is ~52 m above the ellipsoid here, ground in the city is ~55–80 m):

* `--lat=37.2480 --lon=-6.9530 --height=330 --pitch=-18 --heading=30`: over Huelva city
* `--lat=37.15 --lon=-6.95 --height=3000 --pitch=-25 --heading=0`: the whole estuary from the south

## If it is too big

Most of the output is the terrain imagery at 0.5 m. Rebuilding only the terrain with `--leaf-level 16` (~1 m imagery)
cuts it to roughly 1–1.5 GB and the tile count by ~4; no new downloads are needed.
