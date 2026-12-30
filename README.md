# Spain Digital Twin: source downloader and tileset generator

Command-line apps turn an area (today: of Spain) into one self-contained **3D Tiles 1.1** folder that loads from disk
in any 3D Tiles client. They implement the plan in
`Spain Digital Twin — Source Downloader & Tileset Generator Plan.pdf` (made from [docs/plan/plan.typ](docs/plan/plan.typ)
with `tools/make_plan_pdf.sh`). Where this prototype departs from the plan,
and why, is recorded in the project journal (kept outside the repository). Open work, ranked, is in
[NEXT_STEPS.md](NEXT_STEPS.md).

| app | language | what it does |
|---|---|---|
| [fetch-core](fetch-core/) | Python 3.13 | the country-independent half of a fetcher: AOI → chunk grid in the provider's CRS, workspace and manifest, the `init / fetch / build / status / upgrade` CLI, the global sources (OSM, coastline, ESA WorldCover, JRC GSW, EMODnet bathymetry) and the generic build steps (sea, osm, airport, landmarks, heights) |
| [spain-fetch](spain-fetch/) | Python 3.13 | the Spanish provider for fetch-core: downloads MDT05, PNOA, OSM (Geofabrik), SIOSE AR, ESA WorldCover, IGN hydrography, JRC Global Surface Water, EMODnet bathymetry and the EGM08-REDNAP geoid → normalized COGs, fused water and land cover, GeoPackage database, `manifest.json` |
| [tiler](tiler/) | C++23 (CMake + vcpkg) | workspace → ECEF/RTC terrain with baked PNOA and land-cover class maps, textured OSM buildings with pitched roofs, instanced trees, water surfaces, draped textured roads with markings and bridges, instanced street furniture, power lines (pylons, poles, sagging conductors), root `tileset.json`, viewer, validation |

The fetcher and the tiler never call each other. The workspace contract ([contract/workspace.md](contract/workspace.md):
the workspace folder layout, `manifest.json` and the database) is the only interface between them. The tiler knows
no country: the workspace states its CRS (any projected CRS in metres), its regional facts (driving side, vertical
datum, rail gauge, cadastre and hydrography names, default wall material), its forest species table and its
attribution. Everything national (endpoints, national grids, the CRS choice, regional inputs in
[regions/es/](regions/es/)) lives in the country's fetcher. See [Adding a country](#adding-a-country).

![Huelva, 10 x 10 km, in Godot](docs/images/huelva_city.jpg)

| | |
|---|---|
| ![Manzanares el Real town](docs/images/manzanares_town.jpg) | ![Junction with zebra crossing, bus shelter and signs](docs/images/manzanares_junction.jpg) |

*Rendered in Godot with the 3D-Tiles-For-Godot extension (cesium-native). Top: Huelva city, 10 x 10 km area.
Bottom: Manzanares el Real, the textured buildings with pitched roofs, and a junction with road markings, a zebra
crossing, a bus shelter and traffic signs placed from OSM.*

## How it works

### Overview

```mermaid
flowchart LR
    subgraph SRC["Open data sources"]
        MDT["IGN MDT05<br/>5 m elevation"]
        PNOA["IGN PNOA<br/>0.5 m orthophoto"]
        OSM["OpenStreetMap<br/>(Geofabrik extract)"]
        SIOSE["SIOSE AR<br/>land cover"]
        SIGPAC["SIGPAC<br/>declared crops"]
        WC["ESA WorldCover"]
        HY["IGN hydrography<br/>lakes, rivers, dams"]
        GSW["JRC Global<br/>Surface Water"]
        EMOD["EMODnet<br/>bathymetry"]
        GEOID["EGM08-REDNAP<br/>geoid"]
    end
    AOI["AOI polygon<br/>(GeoJSON)"] --> FETCH
    SRC --> FETCH["fetch-core +<br/>spain-fetch<br/>(Python)"]
    REG["regions/es/<br/>zones, landmarks,<br/>overrides"] --> FETCH
    FETCH --> WS[("Workspace<br/>rasters, GeoPackage,<br/>manifest.json")]
    ASSETS["assets/<br/>textures, tree and<br/>furniture models"] --> TILER
    WS --> TILER["tiler<br/>(C++)"]
    TILER --> TS[("3D Tiles 1.1 folder<br/>tileset.json + .glb")]
    TS --> GODOT["Godot<br/>(cesium-native)"]
    TS --> CESIUM["CesiumJS viewer"]
    TS --> OTHER["Unreal / Unity /<br/>any 3D Tiles client"]
```

An area of interest (AOI) goes in. The fetcher (`spain-fetch`, built on `fetch-core`) downloads every source for it, aligns them and writes a
**workspace**. `tiler` reads only that workspace and the `assets/` folder and writes a self-contained
3D Tiles folder. It runs offline and is fast (seconds to minutes), so the tileset can be regenerated as often as needed
without downloading again.

### The fetcher (fetch-core + spain-fetch): download and normalise

```mermaid
flowchart TB
    AOI["AOI"] --> INIT["init<br/>buffer 1 km, snap to a<br/>2.5 km chunk grid in the<br/>provider's CRS (Spain: EPSG:25830)"]
    INIT --> FETCH
    subgraph FETCH["fetch (per source, per chunk, cached)"]
        direction LR
        F1["mdt"] ~~~ F2["pnoa"] ~~~ F3["osm"] ~~~ F4["siose,<br/>sigpac"] ~~~ F5["worldcover"] ~~~ F6["geoid"] ~~~ F7["catastro,<br/>parcels"] ~~~ F8["hydro, gsw,<br/>bathymetry,<br/>lidar_grids"]
    end
    FETCH --> RAW[("raw/<br/>one file per chunk")]
    RAW --> BUILD
    subgraph BUILD["build"]
        direction LR
        B1["dem<br/>orthometric + ellipsoidal<br/>(geoid applied, sea floor<br/>from EMODnet)"] ~~~ B2["ortho<br/>JPEG COG mosaic"] ~~~ B3["osm<br/>buildings, roads, water,<br/>trees, street furniture"] ~~~ B8["roadnet<br/>curated streets: lanes,<br/>junctions, roundabouts;<br/>XML and SUMO network"] ~~~ B9["plots<br/>swimming pools; walls, fences<br/>and gates along plot lines"] ~~~ B7["hydro<br/>OSM + IGN + satellite<br/>water fused"] ~~~ B4["landcover<br/>SIOSE + OSM + WorldCover<br/>fused to classes"] ~~~ B5["catastro<br/>Catastro + OSM buildings"] ~~~ B6["heights<br/>building ground heights"]
    end
    BUILD --> NORM[("norm/*.tif<br/>db/ws_*.gpkg<br/>manifest.json")]
```

Every downloaded file is recorded in `manifest.json` with its checksum, URL and data vintage. A chunk counts as
done only when its file exists, matches the checksum and opens, so the download can be stopped and resumed at
any time:

```mermaid
sequenceDiagram
    participant U as run_pipeline.ps1 / spain-fetch fetch
    participant M as manifest.json
    participant S as Remote service
    loop every chunk of every source
        U->>M: done? (file exists, checksum matches)
        alt done
            M-->>U: skip (0 requests)
        else missing or failed
            U->>S: request the chunk (retries, splits large requests)
            S-->>U: data
            U->>U: validate (CRS, size, nodata share, value range)
            U->>M: record file, URL, vintage (or the failure)
        end
    end
```

### Curated streets, and the network for traffic simulations

The build step `roadnet` turns the streets of the map into one network with real junctions, round roundabouts, lanes and
permitted turns, medians and islands between them. The `roads`, `structures` and `furniture` layers and the Blender districts are drawn from it, and it is
exported to `<ws>/roads/`:

* `roads.xml`: streets, lanes, junctions, turns, right of way, crossings and roundabouts, with heights. The format is described in
  [contract/roads.md](contract/roads.md), its schema is [contract/roads.xsd](contract/roads.xsd).
* `sumo/network.net.xml`: the same network for [SUMO](https://eclipse.dev/sumo/), with the same lane ids and the same lines.

The vehicles of a simulation therefore drive on the lanes that are drawn. Coordinates are metres from the origin given in both
files, heights above sea level; the road surface is drawn about 0.35 m above the terrain model. For an existing workspace:
`spain-fetch build --ws <ws> --steps osm,roadnet,landcover`, then the tiler's layers again. Workspaces without the step are drawn
from the lines of the map, as before.

### tiler: one command per layer

```mermaid
flowchart LR
    WS[("Workspace")] --> T["terrain"] & B["buildings"] & TR["trees"] & W["water"] & R["roads"] & F["furniture"]
    T --> LT["terrain/tileset.json<br/>quadtree, REPLACE<br/>mesh + baked PNOA<br/>+ class map"]
    B --> LB["buildings/tileset.json<br/>extruded footprints,<br/>facade + roof textures"]
    WS --> CR["crops"] --> LCR["crops/tileset.json<br/>olive groves, vineyards,<br/>orchards, arable fields"]
    LCR --> A
    LCR --> Q
    TR --> LTR["trees/tileset.json<br/>instanced models,<br/>nested LOD subsets"]
    W --> LW["water/tileset.json<br/>sea, lakes and rivers,<br/>material = water"]
    R --> LRO["roads/tileset.json<br/>draped ribbons, markings,<br/>zebras, bridges"]
    F --> LF["furniture/tileset.json<br/>instanced signs, lamps,<br/>bins, shelters, gates"]
    LT & LB & LTR & LW & LRO & LF --> A["assemble"]
    LT & LB & LTR & LW & LRO & LF --> Q["query/<br/>ground, buildings and trees<br/>for height and sight questions"]
    A --> ROOT["tileset.json (root)<br/>+ ATTRIBUTION.txt<br/>+ viewer/ + validation"]
```

Each layer is its own tileset, so one layer can be rebuilt without touching the others. `assemble` writes the root
`tileset.json`, which points at every layer as an external tileset and tags each one with a 3D Tiles 1.1 **group**
(`layer` class: `name`, `material`, `is_water`), so a client knows what each content is and how to shade it
(e.g. water gets the engine's water material). Every feature carries metadata (`EXT_mesh_features` /
`EXT_instance_features` + `EXT_structural_metadata`): OSM ids, building type and height, road class and surface,
furniture kind and tags, land-cover class.

### Tileset structure and level of detail

```mermaid
flowchart TB
    ROOT["root tileset.json<br/>refine ADD"] --> TER["terrain"] & BLD["buildings"] & TRE["trees"] & WAT["water"] & ROA["roads"] & FUR["furniture"]
    TER --> T12["level 12 tiles<br/>coarse mesh, ~19 m imagery"] --> T14["level 14 ..."] --> T17["level 17 tiles<br/>full mesh, ~0.6 m imagery"]
    TRE --> TR11["level 11: 1/16 of the trees,<br/>billboards"] --> TR13["level 13: 1/4, billboards"] --> TR14["level 14: all, billboards"] --> TR15["level 15: all trees,<br/>low-poly models"]
    ROA --> RP["per-tile placeholder<br/>(no content, error 40)"] --> RC["road tile, level 16"]
    FUR --> FP["per-tile placeholder<br/>(no content, error 20)"] --> FC["furniture tile, level 16"]
```

Clients refine a tile when its geometric error, projected to the screen, exceeds the screen-space error (16 by
default in cesium-native). The errors are tuned so each layer appears at a sensible distance (720 px viewport):

| layer | appears within | how |
|---|---|---|
| terrain | always; full detail near the camera | quadtree, REPLACE |
| buildings | ~3 km with textures, boxes further out (one per footprint piece, and only for pieces that fill at least 70 % of their box: courtyard blocks and L shapes get a simplified footprint instead, `--box-min-fill`, `--far-simplify`, `--no-far-footprints`); city details (balconies, shops, rooftop clutter) ~600 m | REPLACE; details ADD below a content tile with error 20 |
| trees | billboards: 1/16 of them to ~12 km, 1/4 to ~6 km, all within ~2 km; low-poly models within ~800 m (at 1080 px) | nested random subsets, REPLACE |
| crops | trees as pictures on cards: a third of them to ~5 km, all within ~1.3 km (vines and hedges from there on), models within ~200 m, the detailed ones within ~40 m; standing crops within ~400 m (at 1080 px) | nested levels, REPLACE; the fields are a tree of their own |
| water | always | surface meshes |
| roads | ~1.2 km (the orthophoto shows them further out) | contentless parent with error 40 |
| street furniture | ~600 m | contentless parent with error 20 |
| power lines | ~2.3 km | contentless parent with error 80 |
| warning lights of tall structures | ~20 km | coarse tiles of their own (`<layer>/lamps`), error 700 |
| walls, fences and gates of plots; swimming pools | ~1.5 km; bars, wires, leaves, ladders and sunloungers ~150 m | contentless parent with error 50, then ADD |
| airport | pavement and runway markings ~9 km; lines, signs and lights ~1 km | contentless parent with error 300, then ADD |
| district | whole city blocks made with Blender, with four levels of detail that change at about 70, 180 and 500 m: 32 m tiles near the camera, up to 100 m further out; the closest trees cast the shadows of simpler ones | quadtree, REPLACE, one origin for the whole district |

Shared resources (tree and furniture models, facade, roof and road textures) are stored once per layer under
`<layer>/assets/` and referenced by relative URI from every tile, not copied into each `.glb`.

### Detailed buildings made with Blender (optional)

The buildings come in two kinds, chosen with an argument (and in atlas):

```
.\run_pipeline.ps1 ... -Buildings simple     # the default: extruded footprints with facade textures, no Blender
.\run_pipeline.ps1 ... -Buildings blender -District regions\es\districts\madrid_latina.json
```

With `blender`, a **district** of the area (everything within some distance of a point) gets the buildings, streets and ground of
[blender_procedural_generation](https://github.com/Sanmopre/blender_procedural_generation); everything around it keeps
the simple buildings. A district may be as large as a city: it is planned as a whole and built in blocks of 100 m, several at
a time, so every building exists once and a stop loses nothing that is finished. Without `-District` it is the middle of the area. It needs Blender 5.3 (`-Blender <exe>` if it is not found).

```mermaid
flowchart LR
    WS[("Workspace")] --> D["tools/district.py"] --> G["generator<br/>(submodule, Blender)"] --> P[("ws/.../detail/&lt;name&gt;/<br/>district.json, blocks/*.glb,<br/>blocks/textures")]
    P --> T["tiler district"] --> L["district/tileset.json"]
```

- The step `blender` writes a package into the workspace, and `tiler district` cuts it into tiles. The global option `--detail all`
  (or a list of names) makes the other layers leave the district's buildings, roads, trees and furniture out and lower the
  terrain below it. Without the option the packages are ignored, so both kinds can be made from one workspace.
- A district file has `name`, `center` (CRS metres or `[lon, lat]`), `radius`, and optionally `middle`: the width in metres of a ring
  around it that is built the same way but without the closest level of detail, so that the change to the simple buildings lies
  farther away (default 150, 0 for none). Also optional is `style`: a style of the generator
  or a file such as `regions/es/styles/madrid_centro.json`. Without a style the area types drawn in atlas are used.
- What the map says about a building goes along: height, roof height, shape, material and colour, courtyards, its name, and what
  it is (church, market, town hall, palace, theatre...), from its type or its name. The generator gives those a fitting design on
  their real outline, not a copy of the real building. Stairs, bridges and roof shapes come from the same map data.
- The geometry of a district is always packed (`EXT_meshopt_compression`, rounded to half a millimetre), and larger pieces that
  repeat (plants, air conditioners, cars) lie once in `district/assets/`, for all tiles that show them.
- **Every building keeps its identity.** The tiles carry a feature id per building (`EXT_mesh_features`, `EXT_instance_features`) with its
  properties (`EXT_structural_metadata`: `ref`, `state`, `name`, `use`, `height`, `levels`, `year_built`), and `district/buildings.json` lists all
  of them with their outlines. `asset.extras.digital_twin.buildings` in the root `tileset.json` names the lists.
- **Damaged and collapsed buildings**: `district/states/<ref>_<state>.json` is a small tileset with one building after an explosion. The main
  tileset does not refer to them, so they cost nothing until a client such as Iris leaves the intact building out and loads one instead. They take disk
  space (La Latina, 103 buildings: 600 MB, the rest of the district 210 MB). `"states": false` in the district file leaves them out.
- `--ktx2` is recommended: a district has a few hundred pictures and they take four times less video memory compressed. The first run
  encodes them (minutes), later runs reuse them.
- The generator is the submodule `external/blender_procedural_generation`. The step moves it to the newest version of its main
  branch. Both sides carry a **contract number** (`scripts/district.py --contract`): if the new version speaks another one, the
  step goes back to the version recorded here, which is the one that was tested. `-PinnedGenerator` always uses that one. To
  record a newer version: `git submodule update --remote`, run `pytest tools/tests`, commit.

### Coordinates and heights

All processing is in the workspace CRS (`manifest.workspace.crs`; Spain: **EPSG:25830**, ETRS89 / UTM 30N; the tiler
takes any projected CRS in metres). Tiles are written in ECEF with a local (RTC) origin per tile.
MDT05 heights are orthometric (REDNAP); `spain-fetch` adds the EGM08-REDNAP geoid undulation (about 50 m in
peninsular Spain) to get the **ellipsoidal heights** that 3D Tiles needs, and copies the geoid grid to
`norm/geoid.tif`, which the tiler uses for water levels. Godot views and camera positions in this
repository use ellipsoidal heights.

## Quick start (Windows, as built here)

```powershell
# 1. Python apps (the core, then the country's provider)
python -m venv .venv
.venv\Scripts\pip install -e "fetch-core[test]" -e "spain-fetch[test]"

# 2. C++ app (Visual Studio with C++ tools; uses the vcpkg bundled with VS, deps from vcpkg.json)
tiler\build.cmd test

# 3. Validator (Node.js required)
cd tools; npm install --ignore-scripts 3d-tiles-validator; npm rebuild sharp; cd ..

# 4. Everything for the test AOI (Manzanares el Real: Santillana reservoir, town, La Pedriza, forest)
.\run_pipeline.ps1
python -m http.server 8000 --directory tiles\manzanares   # open http://localhost:8000/viewer/
```

On Linux `run_pipeline.ps1` runs with PowerShell 7 (`pwsh`), with the Python apps in `.venv/bin` and the tiler from
`cmake --preset linux && cmake --build --preset linux` in `tiler/` (distribution packages, plus KTX-Software and `earcut.hpp`).

When Geofabrik cannot be reached, `spain-fetch fetch --ws <ws> --only overture` (after `pip install -e "fetch-core[overture]"`)
reads the same OpenStreetMap buildings and streets for the area from Overture Maps, and the build step `osm` uses them.

Individual commands:

```
spain-fetch init   --aoi regions/es/examples/test_aoi.geojson --buffer 1000 --ws ws/manzanares
spain-fetch fetch  --ws ws/manzanares [--only mdt,pnoa,osm,siose,sigpac,worldcover,geoid,coastline,catastro,parcels,hydro,gsw,bathymetry,lidar_grids]
spain-fetch build  --ws ws/manzanares [--steps sea,dem,ortho,osm,catastro,lidar,airport,landmarks,roadnet,lidar_streets,hydro,landcover,heights,forest,industry,plots] [--landmarks regions/es/landmarks/landmarks.yaml]
spain-fetch status --ws ws/manzanares
spain-fetch upgrade --ws ws/manzanares   # a workspace written by an older fetcher -> the current contract (2.x)

tiler terrain   --ws ws/manzanares --out tiles/manzanares --leaf-level 17 --tex 256 [--unlit]
tiler buildings --ws ws/manzanares --out tiles/manzanares [--textures assets/textures]
                      [--profiles regions/es/zones/profiles.json --zones regions/es/zones/zones.geojson] [--profile metropolis]
tiler trees     --ws ws/manzanares --out tiles/manzanares [--assets assets/trees] [--textured] [--no-instancing]
tiler crops     --ws ws/manzanares --out tiles/manzanares [--assets assets/crops] [--no-fields]
tiler water     --ws ws/manzanares --out tiles/manzanares [--waterways river canal stream] [--surface-offset 0.3]
                      [--seasonal] [--max-level-raise 10]
tiler roads     --ws ws/manzanares --out tiles/manzanares [--textures assets/textures] [--view-error 40]
tiler furniture --ws ws/manzanares --out tiles/manzanares [--assets assets/furniture] [--view-error 20]
tiler power     --ws ws/huelva --out tiles/huelva [--view-error 80]
tiler waterworks --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--detail-error 18]
tiler plots     --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--view-error 50] [--detail-error 5]
tiler pools     --ws ws/huelva --out tiles/huelva [--textures assets/textures]   (then terrain: it is cut out over the pools)
tiler industry --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--detail-error 18]
tiler ships    --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--detail-error 18]
tiler airport   --ws ws/barajas --out tiles/barajas [--textures assets/textures] [--texture-scale 2]
tiler masts     --ws ws/huelva --out tiles/huelva [--view-error 200]
tiler landmarks --ws ws/bernabeu --out tiles/bernabeu [--clip <polygon>] [--exclude <polygon or ws>]
tiler district  --ws ws/madrid --out tiles/madrid --detail all [--ktx2] [--meshopt]
tiler query     --out tiles/manzanares
tiler assemble  --out tiles/manzanares [--validator <cmd>] [--no-validate]
tiler world     --out tiles/world --tileset tiles/madrid_lowres --tileset tiles/manzanares [...]
```

### atlas: a map of the project, and a launcher

```powershell
.venv\Scripts\python.exe tools\atlas\atlas.py          # opens http://127.0.0.1:8765/
```

A local web page (Python standard library server, Leaflet map on OpenStreetMap, the PNOA orthophoto or the IGN
base map) that shows what the project holds:

* every workspace under `ws\`: full areas (the high-resolution insets) and lowres backgrounds, with their buffered
  extent, and on demand the chunk grid coloured by download state (done, partial, missing, failed: the sea chunks
  the elevation and imagery services do not cover show as failed);
* per workspace: chunks fetched per source, build steps done, the tiler layers written (with their object counts),
  the validator result, the database contents, and a link to the tileset's 3D viewer (served by atlas);
* the building zones, the landmarks, the airports and power lines of all workspace databases, and the hand-drawn
  aeroway overrides.

The look of the page, and of the tileset's 3D viewer, is [talos-style](https://github.com/Sanmopre/talos-style), the submodule
`external/talos-style`; nothing of it is copied into this repository. atlas moves it to the newest version of its main branch each
time it starts (one with changes of your own is left alone), and `run_pipeline.ps1` gives it to `tiler assemble --style`.

Draw a rectangle or a polygon (or load a GeoJSON), name it and pick the profile (full, or lowres with the full areas
to cut out): atlas estimates the buffered area, the chunks and the download size (from the MB per chunk of the
workspaces fetched so far), saves the AOI as `regions/es/examples/<name>_aoi.geojson` and runs `run_pipeline.ps1` on it. An
existing workspace can be updated or rebuilt step by step (`-Only`). Jobs run one at a time; the Jobs tab follows
each one: the step it is on, the chunks fetched per source, the build step, the files written by the current tiler
layer and the end of the log. Jobs and logs are kept in `ws\_atlas\jobs\`. `#ws=<name>` (and `&tab=jobs`) in the URL
opens an area.

**Pause and resume.** A job can be paused in the download and in the generation, and resumed another day, also after closing
atlas or switching the computer off: it is saved in `ws\_atlas\jobs\`. "Pause" stops at once; "Pause after this step" lets the
step finish first. Closing atlas with Ctrl+C pauses the running job. A failed, cancelled or interrupted job has the same
"Resume" button. What is kept when a step was stopped halfway:

| stopped in | goes on with |
|---|---|
| fetch | the files still missing (one that was half downloaded starts again) |
| build | the build part it was in |
| terrain | the tiles still missing; the result is the same as without a pause |
| any other layer | the start of that layer |

![A paused job in atlas](docs/images/atlas_paused_job.jpg)

atlas answers only the page it serves itself: a request from another website that is open in the browser is refused.

A step that cannot write one of its files (a full disk, say), or a terrain tile that cannot be made, fails the run and says why;
no half-written file is left under a tile's name. The finished terrain tiles stay, and `-Resume` makes only the missing ones.

Without atlas: `run_pipeline.ps1 ... -Only terrain,water,... -Resume`, with the step that was stopped first in the list.

**Area types.** This tab draws which kind of town goes where. Draw a rectangle or a polygon (corners snap to the zones next
to it), pick one of the styles of the Blender generator (Andalusian centre, urban, business district, suburb, village,
medieval, industrial, seaside), and set how the zone meets its neighbours: the width of the transition, how strongly the
two types mix inside it, and whether buildings keep their real floors or take those of the type. Zoomed in on a fetched
workspace, the map colours every building with the type it will get, while the sliders move; elsewhere dots show the mix.
"Save" writes `regions/es/zones/zones.geojson`, which the next build reads.

![The Area types tab: two zones and the buildings of their transition](docs/images/atlas_area_types.jpg)

**Simple or detailed buildings.** When `run_pipeline.ps1` has the `-Buildings` argument, "New area" and "Update / rebuild"
offer both: the simple ones made by the tiler, or a district made in Blender with simple ones around it. The spot of the
district is marked on the map, and is the middle of the area otherwise. Two sliders set its radius (up to 1 km) and the ring
around it.

### Water: OSM, IGN hydrography, satellites and bathymetry

OSM alone misses water (unmapped ponds, salt pans, marsh lagoons, river stretches), draws dry stream beds as water,
and the DEM's water level is the one the LiDAR saw, often a low reservoir. Three more sources fix this:

| source | fetch | what it adds |
|---|---|---|
| IGN Hidrografía (INSPIRE HY-P, the BTN25 water), OGC API Features | `hydro` | lakes, reservoirs and ponds with name, type, permanence (permanent / seasonal / sporadic) and mapped water level; permanent and seasonal watercourses; wetlands (marshes); dams with crest height |
| JRC Global Surface Water 1984-2021 (Landsat, 30 m) | `gsw` | how often each place was water (occurrence %) |
| EMODnet Digital Bathymetry (~115 m) | `bathymetry` | the sea floor (only where the coastline download found a coast) |

The build step `hydro` (after `osm`, before `landcover`) fuses them with OSM into `water_bodies` and
`water_courses` (see [contract/workspace.md](contract/workspace.md) and `build/hydro.py`):

* **Matching.** An OSM water polygon that overlaps an IGN body takes IGN's name (if OSM has none), type,
  permanence and level, and the crest of a dam touching it. IGN bodies OSM lacks are added.
* **Satellite water.** Places that GSW saw as water at least half the time *and* that ESA WorldCover 2021 classes
  as water, away from all mapped water, become water bodies (salt pans, marsh lagoons). Requiring both keeps out
  land reclaimed since 1984 and one-off floods.
* **Permanence.** Water that is mostly not there gets `draw = 0`: OSM `intermittent=yes` / `seasonal=*`,
  IGN sporadic or seasonal bodies (unless GSW saw them wet at least 40 % of the time), and OSM streams that run
  along IGN seasonal watercourses. The land cover leaves it to SIOSE, and the water layer leaves it out
  (`--seasonal` draws it anyway).
* **Watercourses.** IGN permanent natural watercourses with no OSM water within 40 m (150 m for the same river
  name) are added as rivers, 5 m wide (IGN's class for permanent axes is 5-20 m), turned to run downhill.
* **Rivers with their real width.** A river that is only a line, and that no water area covers, becomes an area where
  WorldCover sees its water (about 14 m and wider); narrower ones stay ribbons. Stretches up to 400 m that
  bridges or trees hide keep the width beside them. Checked on 10 km of the Tajo at Toledo, which OSM also maps as an area:
  the measured river has 95 % of the mapped one's area.
* **Rivers that run downhill.** Pieces of rivers mapped as areas (`water_bodies.river = 1`) have a surface that follows the
  course: every cross-section takes a level from the DEM, never rising downstream, smoothed except at weirs and dams, where
  the water falls. They were flat like lakes before: up to 9 m wrong on the 10 km of the Tajo around Toledo.
* **Beds.** Rivers, lakes and reservoirs have a bed in the terrain, `norm/water.tif` (level, depth under the DEM, flow; see
  `fetch_core/build/waterbed.py`). The DEM keeps the water surface, and only the drawn ground goes down to the bed. The
  depths are **estimates** (`depth_source` in the metadata): of rivers from their width; of reservoirs from the height of the
  water over the valley floor behind the dam, rising to nothing at the end of every arm; of lakes from their size and the slopes
  around them. A survey replaces them: put GeoTIFFs with the height of the bed (metres above sea level, any CRS) in
  `<ws>/raw/bathymetry/inland/` and run `spain-fetch build --steps hydro` again.
* **Wetlands.** IGN wetlands are painted as wetland where SIOSE says bare ground or sand (tidal mud flats).

In the tiler, a standing body whose IGN level is above the DEM's median, by at most `--max-level-raise` (10 m)
and not above its dam's crest, is drawn at the IGN level: the water reaches the mapped shore instead of the
drought-time one in the photo. Each water feature's metadata says `source` (osm, ign, osm+ign, gsw, coastline),
`persistence`, `level_source` (dem, ign, sea, course, channel), `occurrence_pct`, `depth_max` and `depth_source`
(survey, dam, width, shore). Vertices of water with a bed carry in `COLOR_0` alpha how much of the bed the water hides; the
flow direction in `TEXCOORD_1` is longer than 1 where the river falls (white water). Under the sea the DEM is EMODnet's
sea floor (never above -1 m) instead of a flat -5 m, so depth-based water shading has real depths there.
Workspaces built before this step still work: the tiler and the land cover fall back to the OSM layers, and without
`norm/water.tif` water is flat and has no bed (run the build steps `hydro` and `landcover` again, then the tiler's `terrain`, `water`,
`waterworks`, `structures`, `rail` and `query`).

Results (December 2026), inside each buffered AOI (what the tiles hold):

| area | before (OSM) | after |
|---|---|---|
| Manzanares | 22 standing, 4 rivers | 21 standing (+1 IGN reservoir, La Garganta; -2 OSM ponds tagged intermittent), the same 4 rivers; Santillana, La Garganta and one pond at their IGN level (Santillana 895 m instead of 892 m, dam crest 897 m). Land cover: 29 km of OSM streams that are intermittent (OSM tag) or seasonal (IGN) are no longer painted as water. The 5 IGN river pieces OSM lacks (1.7 km) lie in the chunk margin, outside the AOI |
| Huelva 10 x 10 km | 66 standing (24.1 km2), 14 rivers (98.5 km) | 92 standing: +27 satellite pieces (+6.0 km2, +25 %: the Bacuta salt pans and lagoons in the Odiel marshes, which SIOSE calls built-up or wetland), +1 IGN pond, -2 OSM ponds tagged intermittent and seen wet under 30 % of the time; 5 sporadic IGN ponds not added. 37 rivers: +23 IGN marsh channels (caños, esteros) and streams, +21.9 km. IGN wetland repaints 0.7 % of the area (mud flats SIOSE calls bare) |
| Huelva low resolution (100 km) | sea floor flat at -5 m | sea floor from EMODnet: mean -12.6 m, -4.8 m near the coast at 37.15 N to -22.7 m 10 km out |

### Power lines

The osm build step keeps overhead power lines (`power=line`, `minor_line`, and `cable` tagged overhead) as
`osm_power_lines` with voltage, cables and circuits, and the tower, pole, portal and terminal nodes on them as
`osm_power_supports` (those are no longer street furniture). `tiler power` draws them by voltage: lattice
towers with suspension insulator strings for 110 kV and up (single circuit in a triangle, double circuit with three
arms a side when `circuits=2` or six cables) and for 30-110 kV lines, concrete poles with a cross-arm and pin
insulators for distribution lines, and wooden poles with a bundled cable below 1 kV. Towers stand on the mapped
nodes and the line ends, with `height=*` when tagged (else 28-46 m by voltage, 22 m, 12 m, 8 m). Where the mapping
leaves gaps longer than the class's span, the line's other vertices and evenly spaced towers fill them. Cross-arms
bisect bends. Conductors and the earth wire hang as parabolas with each class's sag, kept clear of the ground at
mid-span. Every triangle carries its line's OSM id, voltage, circuits, name and operator. Huelva: 102 lines, 620
supports (472 mapped), 579 spans, 0.67 M triangles in 129 tiles, in 0.5 s.

### Railways, bridges and tunnels, barriers, greenhouses, energy

The osm build step also writes `osm_railways`, `osm_barriers`, `osm_greenhouses`, `osm_energy` (plant, generator and
substation areas, closed ways included) and `osm_energy_points` (generators such as wind turbines, and transformers).
A building tagged `building=greenhouse` now goes to `osm_greenhouses` only. Each layer has its own command. All of
them are procedural meshes with one property-table row per OSM way or area, plus the material tagging below.

| command | draws |
|---|---|
| `rail` | ballast bed, concrete sleepers every 0.6 m and steel rails at the tagged gauge (Iberian 1668 mm by default for `railway=rail`), one track per `tracks=*`, 4.3 m apart. Electrified lines get the contact wire and catenary with masts and cantilevers every 50 m. Bridges are straight decks with piers. Tunnels get portals at their ends. Underground subway lines are left out. |
| `structures` | road bridges: concrete parapets on both edges and piers every ~30 m where the deck is 2.5 m above the ground (the deck itself stays in `roads`). Road tunnels: a concrete headwall with splayed wing walls and a dark arched mouth. |
| `waterworks` | dams, weirs, piers, breakwaters, groynes and quays (OSM, plus the crest heights and missing dams of the national hydrography), see below |
| `industry` | ports and industry: storage tanks, silos, cooling towers, cranes, container yards, conveyors and pipes above the ground, refinery units and flares, see below |
| `ships` | the ships and boats that lie in ports, marinas and at anchor in the aerial photo, see below |
| `barriers` | walls by `material=*` (brick, stone, concrete, whitewashed plaster by default), city walls with crenels, retaining walls, hedges, fences (posts every 2.5 m and wire mesh, or wooden rails), guard rails (posts every 2 m with a W-beam), jersey barriers. Heights come from `height=*` or the type. |
| `greenhouses` | greenhouse farmland (`landuse=greenhouse_horticulture`) as rows of 8 m plastic tunnels, 3.5 m high, along the field's long axis, following the ground. Greenhouse buildings as film walls with arched roof bays and steel gutters. |
| `energy` | solar fields as tables of modules tilted 25° to the south on posts, 9 m apart, cut to the area, with a perimeter fence (a plant with mapped arrays draws only the arrays, and panels on a mapped building are rooftop panels, left out). Wind turbines: tapered tower, nacelle and three blades (`hub_height`, `rotor:diameter`, else 80 m and 90 m). Substations: gravel pad, fence, transformers and (45 kV and up) steel gantries with insulators. |

| `masts` | communication towers and masts, chimneys and water towers (`man_made=*`, table `osm_masts`), and the warning lights of tall buildings. Lattice towers with four braced legs, guyed masts, poles, all with panel antennas and dishes; tapered chimneys. Masts mapped on a building are left out. |

**Dams, piers and breakwaters** (`tiler waterworks`, build tables `osm_waterworks` and `osm_waterworks_areas`):

* Dams. Where the elevation model holds the dam, its faces follow the ground level by level, smoothed along the crest, so an arch
  dam keeps its curve and no terrain sticks out. Where it does not, they get the slope of their kind (`dam:type`, `material`).
  The crest is level, at the height of the IGN or of the ground, with parapets, lamps and joints between the blocks; the road on
  it lies on the slab (`tiler roads` takes the crest from the same code). The reservoir is drawn up to its face, and
  `tiler terrain` lowers the smeared ground there. An embankment keeps its grown-over side and gets rock armour
  towards the water. Spillways, gates and intake towers are not drawn.
* Breakwaters, groynes, quays. Each stretch of the outline is land, a quay wall (kerb, slabs, bollards, fenders, ladders) or
  a slope of rock armour, chosen by the height behind it and how open the water in front is. Nearby, every stone is an
  instance of 16 broken blocks.
* Piers. `floating=yes`: pontoons with guide piles, cleats, posts and a gangway; otherwise a timber or concrete deck on piles down
  to the sea floor.
* Tagged `height`, `width` and `material` win over the defaults. Workspaces built before this layer need `spain-fetch build` again.
* Pictures: `assets/textures/waterworks`, written by `tools/import_waterworks_textures.py`.

**Ports and industry** (`tiler industry`, build step `industry`, tables `industry_objects`, `industry_lines` and `industry_areas`):

* The build step reads what OSM has (`man_made=storage_tank / silo / gasometer / crane / goods_conveyor`, `man_made=pipeline` with
  `location=overground` or `overhead`, cooling towers, light masts, and round buildings on industrial ground, which are tanks too),
  and decides what each one looks like from its size, `content=*`, `height=*` and `colour=*`. The tiler only draws what the
  tables say, so a table can be corrected by hand.
* It adds what belongs there and the map leaves out, marked `estimated = 1` (also in the tiles): dykes and walkways between tanks,
  the conveyor over a row of silos, and in container terminals (`industrial=container_terminal` and the like) the cranes along the
  quay, the stacks with their yard cranes, high masts and paving. The direction of the stacks comes from the aerial photo. Nothing
  stands on a street, a railway, a building, or on another of its kind.
* Tanks: cone, dome or floating roof, gas spheres, lying gas tanks, LNG, stainless steel, concrete, open basins, gas holders,
  digesters. Silos: corrugated steel (flat or on a hopper) and batteries of concrete cells with their head house. Cranes:
  ship-to-shore (some with the boom up), yard gantries on tyres, portal jib cranes, mobile harbour cranes, shipyard gantries,
  travel lifts, tower and pillar cranes. Containers are instances of 18 boxes, without the marks of real companies.
* Close up a second mesh adds stairs, ladders, railings, wheels, valves and the frames and doors of the containers.
* The floodlights of high masts (light group `port/apron`: clients light the ground under groups that end in `apron`) and the
  lamps of cranes (`port/cranes`, which only glow) are lit at night. `tiler terrain` lies 0.5 m lower under the paving, so that it never shows through. What is over 100 m, or near a runway, gets red warning lights.
* `buildings`, `trees` and `furniture` leave the places of `industry_areas` empty (their `drop` column). In container yards that
  includes small buildings that Overture found in satellite pictures: those are stacks of containers.
* Refineries: the map has their tanks but hardly ever their process units. The build step looks for these in the aerial photo (ground
  that is neither green nor plain, with hard shadows and bright steel) on the ground of refineries and chemical works, and fills it
  with units: distillation columns, reactors, furnaces, heat exchangers, compressor sheds, a catalytic cracker, air coolers and pipe
  racks between them, plus cooling cells and a chimney. All of it is `estimated`: the place is real, the kind of unit is not.
* Flares (`man_made=flare`): guyed, lattice or plain stacks with a pilot flame at the tip. The flame is one still shape of surface
  `flame` (its thermal backing `fire` is at 1300 K), with the flare's number in the red vertex colour and `v` running up the flame, so
  that a client can move it. Iris does, and lights the surroundings with it.
* Overture, the source used without a Geofabrik extract, has no `man_made=crane`:
  there all the cranes are estimated ones.
* Pictures: `assets/textures/industry`, drawn by `tools/make_industry_textures.py`. Examples: `tarragona_port_aoi.geojson`,
  `algeciras_port_aoi.geojson`, `san_roque_refinery_aoi.geojson` (refinery and tanker jetties). Workspaces built before this layer need `spain-fetch build` again.

**Ships** (`tiler ships`, table `ships`, made by build step `industry`):

* The build step finds the ships that lie in the aerial photo, at quays, at jetties, in marinas and at anchor, and measures the
  place, direction, length and beam of each. The kind (container ship, tanker, gas carrier, bulk carrier, cargo ship, car carrier,
  ferry, fast ferry, cruise ship, tug, trawler, yacht, motor boat, open boat) comes from its size and from what stands at that quay.
  Long rows of small boats become pontoons with boats at them. Ships are moored clear of quays, piers and each other.
* Without a photo, some quays get ships that fit them (`estimated = 1`).
* The hull reaches below the water, which clients draw at sea level. Container ships carry instances of the same 18 boxes as the
  yards. Names, flags and company marks are left out.
* The ships do not move, and they stand as they were on the day of the photo.

A tunnel way only gets a portal at an end where it leaves the ground. That means a surface way (not a tunnel, layer
0 or above) continues it there, and no other tunnel way does: OSM splits long tunnels into several ways, and
underground stations are not portals. Bernabéu: 101 railway ways (46 portals), 64 road bridges and 163 road tunnel
portals, 2,635 barriers (0.97 M triangles), 1 solar field (23 rooftop arrays skipped) and 5 substations.

### Trees from the canopy: height, density and species

`spain-fetch build --steps forest` (also part of a full build; skipped for low-res workspaces) writes
`norm/forest.tif`, 2 m on the workspace grid, with three bands:

1. **Canopy height**, from the Meta / WRI global canopy height map v2 (~1.2 m, CC BY 4.0). Cloud-optimised GeoTIFFs
   in a public AWS bucket, read in windows: nothing to download by hand. Each 2 m cell takes the tallest sample in
   it, and the canopy over buildings is cleared, since the model takes some roofs for crowns. So is the canopy
   inside a hand-drawn land-cover override of a class other than forest or shrub (`regions/es/overrides/landcover/`, such as
   the cleared sand at CEUS), or the canopy would put back the trees the override removed.
2. **Species group** of the stand's dominant species (SP1), from the Mapa Forestal de España 1:25.000 (MFE25,
   MITECO, CC BY 4.0). The groups are pine, other conifer, juniper, evergreen oak, deciduous oak, eucalyptus,
   riparian, small Mediterranean (olive, carob, strawberry tree), palm and other broadleaf.
3. **Canopy cover** of the stand (MFE25 `FCCARB`, %).

MFE25 has no scriptable download (the MITECO download page asks for an ALTCHA anti-bot check; one zip per
region: `mfe_madrid.zip`, `mfe_andalucia.zip`...). Download the province files from the
[MITECO download page](https://www.miteco.gob.es/es/cartografia-y-sig/ide/descargas/biodiversidad/mfe.html) (zip,
shapefile or geopackage, kept as downloaded) into `data/mfe25/`, or point `SPAIN_MFE_DIR` at them. The step reads
every file there, clips it to the workspace, and also writes the stands to the database as `forest_stands`.

How `tiler trees` uses `forest.tif` (turn it off with `--no-canopy`):

- **Canopy pixels of 3 m or more** become trees at the canopy's height. They are spaced by crown size (0.3 × height,
  1.5–6 m), at most `--canopy-max-density` (400) trees per hectare. Pixels on water, roads or snow never do.
- **Canopy pixels under 3 m** get no trees (shrubland keeps its bushes). This removes the trees that the land-cover
  densities used to scatter over open ground.
- **Species:** the MFE group chooses the model group (conifer or broadleaf), and gives a height where the canopy
  map has no data.
- **Where the canopy map has a gap,** the class density is scaled by the MFE cover.

In Bernabéu, 115,800 of the 128,554 trees came from the canopy map.

### Farmland: olive groves, vineyards, orchards and arable fields

The build step `crops` finds out what grows on every field and where each plant stands, and `tiler crops` draws it:

1. **Which crop.** Farmers declare what they grow for the EU farm payments; SIGPAC publishes it field by field (source `sigpac`),
   and it counts most. SIOSE AR names the crop of the other plots (codes 210 and 231 to 260), OpenStreetMap those where SIOSE maps
   no farmland. In the land cover, olive groves, vineyards and orchards have classes of their own (12, 13 and 14).
2. **Which plants.** The orthophoto is searched field by field (`fetch_core/build/planting.py`). Dark round spots are crowns:
   every olive, almond or fruit tree and every bush vine becomes a point with its own crown radius. Where a 32 m piece of the
   photo is one strong wave, the plants form rows (vines on wires, olive hedges); the rows are followed as lines, also where
   they bend, and end at tracks and gaps. So the plants of the tileset stand on the ones of the photo on the terrain.
3. **Heights** come from the crown radius and, per grove, from the canopy map (`forest.tif`).
4. **Arable land** gets its state from the photo's mean colour (green, ripe or bare), rows along its longest side, and one of
   the likely crops of that state: maize, sunflowers or alfalfa; wheat, barley or stubble; ploughed ground. The plants are
   tinted with the colour the field has in the photo.
   The ground of groves and vineyards gets clods, stones and dry grass close to the camera, in the colour of that ground.

The database gets the layers `crop_fields`, `crop_trees` and `crop_rows`. `tiler trees` leaves the ground of these plants alone
and puts no tree lower than 6 m of the canopy map on a grove.

Limits:

- The photo tells a green field from a ripe one, not wheat from barley: where nobody declared a crop, or the declared one does not
  fit the photo (they can be of different years), the species of arable land is a guess (always the same one for the same field). It shows the crop of the day of the flight.
- No plants are invented: a field of the map whose plants have been pulled out, or are too young to be seen, stays empty.
  Arable land of the map with trees or vines at even distances in the photo becomes a grove or a vineyard.
- When the WFS of SIOSE does not answer (its GetFeature has given error 503 for days), the fetcher reads the same polygons from
  the map service of the same data.

The models in `assets/crops` are made by `tools/make_crop_assets.py`: the trees with the tree maker of the Blender generator, in
the shapes trees have on farms, the vines and field crops there. Leaf and bark scans are from Poly Haven (CC0).
A 5 km2 area near Montilla (Córdoba, `regions/es/examples/montilla_aoi.geojson`) has 115,000 olive trees, 50,000 bush vines, 485 km
of vine rows and hedges, and 640 arable fields: 190 MB, 12 seconds of tiling after 4 minutes of reading the photo.

### Realistic trees from EZ-Tree (test)

`run_pipeline.ps1 -Trees ez` draws the trees close up with models generated by
[EZ-Tree](https://github.com/dgreenheck/ez-tree) (MIT) instead of the stylized set: real branching, bark textures
and photographed leaf cards. `tools/import_ez_trees.py` makes them, once, into `assets/trees_ez` (same
`trees.json` format as `assets/trees`, so the tiler needs nothing new; Node.js and `cd tools && npm install` first):

* `tools/ez_trees/species.json` lists the models: an EZ-Tree preset, overrides (seed, where the branches start,
  leaf type) and a leaf tint. Now 3 pines, 2 oaks, 1 ash and 1 bush.
* Each model is cut to a triangle budget (2,500; 900 for bushes) by a search over cylinder detail, twig count and
  leaf cards per twig. The leaf area of the full preset is kept (fewer, larger cards), and the variant with the
  most cards wins. The presets themselves have about 3,500–22,000 triangles.
* Leaf cards are written once per side with normals pointing out of the crown, so a crown shades as one volume;
  COLOR_0 adds the tint and a simple occlusion (inner and lower leaves darker).
* Further out nothing changes: the low-poly proxies and billboards take their size and colours from these models.

Manzanares (437,251 trees): the trees layer is 103 MB, 64 MB of it the 2,514 level-17 tiles of textured models
(within about 350 m, `--asset-error 12`). Close up this costs about 2,500 triangles per tree, against 110 for the
proxies: in dense forest (400 trees/ha) that is tens of millions of triangles within 350 m, so lower
`--asset-error` (e.g. 6, about 175 m) if the frame rate suffers. The Godot extension flattens instanced meshes (see
below), so the textured trees are slower there than in CesiumJS.

### Compression, terrain normal maps and sensor materials

- **`--meshopt`** (global option, before the command; `run_pipeline.ps1 -Compress` passes it to every step).
  Every vertex and index buffer is written with `EXT_meshopt_compression`, which is lossless and a required
  extension. Barriers in Bernabéu went from 55 MB to 20 MB.
- **`--ktx2`** (same; terrain also has its own `--ktx2`). The baked terrain imagery is written as KTX2 / Basis
  Universal ETC1S with a full mip chain (`KHR_texture_basisu`, required), and the normal maps as UASTC + zstd. The
  files are about the size of the JPEGs, but they stay compressed on the GPU (about 6× less video memory). The
  class map stays PNG, since it holds ids. 3d-tiles-validator reports `image/ktx2` as an unknown image type, as a
  warning: its glTF checker predates the extension.
- CesiumJS and cesium-native read both extensions. Godot is untested, so both stay opt-in.

**Normal maps (default on; `--normal-px 0` turns them off, `--unlit` leaves them out).** Every terrain tile gets a
128 px tangent-space normal map baked from the DEM (JPEG), and a TANGENT attribute pointing east. Slopes then shade
with the light even where the mesh is coarse.

**Close to the ground on farmland (`--field-clearance`, default 0.05 m; 0 turns it off).** Furrows, stubble, stones and trunks
stand on the DEM. Over the farmland classes the mesh of near tiles keeps this close to it, above and below, so that it neither
hides them nor leaves them in the air.

**Room for the roads (`--road-clearance`, default 0.15 m; 0 turns it off).** Roads are draped 0.25 m above the DEM.
The simplified terrain may pass up to its mesh error (0.5 m) above the DEM, bridging over streets that lie a little
lower than their surroundings, and the imagery then covers the road.

- Over the land-cover `road` class, dilated by one grid cell, the mesh may rise at most `--road-clearance` above the
  DEM. This applies to tiles with a geometric error up to `--road-max-error` (80 m), which are those drawn while the
  roads layer is loaded.
- Bridge decks never dip below the ground across them, so they no longer sink into the embankments near the abutments.
- Bernabéu: road surface under the terrain went from 4.9% of the road vertices to 0.08%.
- Cost: terrain triangles went from 1.14M to 1.92M (101 to 125 MB). Only tiles near the camera carry the extra
  triangles.

**Sensor materials.** Every glTF material in every layer carries `extras.surface_material`, an id from the catalogue in
`materials.json`, plus the catalogue values. `assemble` writes the catalogue next to `tileset.json`. Each id has:

- thermal emissivity and solar albedo
- LiDAR reflectivity at 905 and 1550 nm
- radar relative permittivity, or "conductor" for metals
- friction and roughness

The ids are asphalt, concrete, road_paint, stone_paving, gravel, soil, sand, rock, vegetation, grass, wetland, water,
snow, brick, stone, plaster, roof_tile, metal_sheet, painted_metal, steel, wire_mesh, aluminium, glass, porcelain, wood,
plastic_film, plastic, solar_panel, rubber, light, skin, clothing, terrain and generic. In detailed districts they come from the
generator (`blender/surfaces.py`, by the name of each Blender material), through `materials` of `district.json`. The values are typical figures from the
literature, for simulation, not measurements. Terrain pixels reach a material through their land-cover class:
`landcover_classes.json` and the terrain property table have a `material` column.

### Buildings from Catastro and OSM

OSM buildings are traced by volunteers: Huelva city has 4,091 of Catastro's 10,210, and 11 % of them have a
height. The Catastro (INSPIRE Buildings, Dirección General del Catastro) has every building, split into parts with
their own floor count. `spain-fetch fetch` gets the zip of every municipality whose box meets the AOI (one per
municipality, found from the service's ATOM feeds; Madrid is 117 MB) and the build step `catastro` combines the two
into `osm_buildings`:

* **Geometry and floors from Catastro.** The parts of a building with the same floor count become one volume, so a
  6-floor block with a 2-floor wing is two prisms. Underground parts are left out; over 60 floors is a data error.
* **Names and types from OSM.** An OSM building at least half covered by Catastro is merged into the Catastro
  building it overlaps most: its name, its type when it says more than `yes` (church, school, stadium), its
  `height` and `roof:shape` when the Catastro building is a single volume (towers, churches: floors say little).
* **Both kept where only one has it.** OSM buildings Catastro lacks stay (new buildings; Navarra and the Basque
  Country have their own cadastres and are not in this service); Catastro buildings OSM lacks are added, typed from
  their use (residential with one dwelling → house, more → apartments, industrial, office, retail, public).

The building metadata gains `source` (osm, catastro, catastro+osm), `cadastre_ref`, `cadastre_use`, `cadastre_condition`,
`year_built`, `dwellings`, `floors_below`, `osm_ref`, and `height_source` = `catastro`. Around the Bernabéu:
37,500 Catastro buildings (248,469 parts) became 108,728 volumes; 21,134 OSM buildings were merged, 572 kept, and
only 465 heights still come from the profile (before: about 17,000). Without Catastro files the step leaves the
OSM buildings as they are.

### Swimming pools, walls and fences

The build step `plots` places swimming pools and closes plots; `tiler pools` and `tiler plots` draw them.

* **Pools are measured.** Catastro's buildings zip also lists every open-air pool it knows (`otherconstruction`), and OSM adds the ones only it has
  (`leisure=swimming_pool`). Indoor pools and those on a roof are left out. The terrain is cut out over each one, so it is a real basin: a
  mosaic floor that falls to the deep end, water above it, edge stones, and a paved terrace that is level on a slope, with a ladder,
  sunloungers and parasols where there is room. Depths, tiles and paving are invented.
* **The plot lines are real, what stands on them is a guess.** The source `parcels` (Catastro INSPIRE Cadastral Parcels, one zip per municipality)
  has the lines. No source says whether a plot is closed or how, so rules decide it from the buildings on it: houses with a
  garden, newer blocks of flats and any with a pool, workshops, schools, and farms with a pool are closed; town houses that fill their plot, old
  estates on open lawns, empty plots and fields stay open. Neighbours in the same block often look alike.
* **Kinds.** Low walls with railings or a hedge, plastered and stone walls, blockwork with mesh, welded mesh with or without a hedge, steel sheet,
  timber posts with wire; car gates and doors on the street side, where a drive comes in if the map has one.
* **Nothing overlaps.** Borders keep clear of buildings, streets, water, pools and the barriers mapped in OSM (`tiler barriers`). A service road
  or track gets a gate as wide as itself where it ends in a plot, and stays open where it passes through or along one. A border
  between two closed plots is drawn once, and trees and street furniture keep off all of them.

The rules and the mix of kinds are the tables `STYLES` and `use_of` in [plots.py](fetch-core/src/fetch_core/build/plots.py). Another country gets the same by
writing the layers `parcels` (`ref`) and `cadastre_pools` (`id`, `ref`) in a build step of its own; without them there are OSM's pools and no estimated borders.
For an existing workspace: `spain-fetch fetch --ws <ws> --only catastro,parcels`, `spain-fetch build --ws <ws> --steps osm`, then the tiler's layers
`plots`, `pools`, `terrain`, `trees`, `furniture`, `query` and `assemble`.
Detailed districts made with Blender bring their own ground and keep neither.

### Measured with lidar: ground, buildings, trees, bridge decks

The build step `lidar` (fetch-core, for any country) replaces guesses by measurements. It works by itself with the heights that the IGN
made from its first lidar survey (2008-2015) and serves without a login (source `lidar_grids`), and better with classified lidar points,
which have to be downloaded by hand:

| | by itself, from grids (2 m ground, 2.5 m for the rest) | with point files |
|---|---|---|
| ground (`norm/dem_*.tif`, the old one stays as `norm/dem_*_map.tif`) | 2 m instead of 5 m; under mapped bridges the old model, because the grid runs over some of them | 1 m, with a soft edge (12 m) to the old one; under buildings it goes on from the ground beside them |
| buildings (`osm_buildings`: `height`, `levels`, `height_source` = `lidar`; the values of the map stay in `map_*`) | the height that 70 % of the roof stays under. The shape of the roof stays a guess, 2.5 m are too coarse for it. A mapped height stays, and so does a building from 2008 or later (Catastro) | height of the ridge, height and shape of the roof (flat, one slope, gabled, hipped) |
| trees (`osm_trees`: `height`, `crown_diameter`, `source`; the mapped ones stay in `osm_trees_map`) | one per crown outside woods; in a dense row two crowns can become one | one per crown |
| bridges (step `lidar_streets`; `road_segments`: `lift0`, `lift1`) | the decks that the grid of the ground runs over | the points on the deck |

A mapped tree gives its species to the crown above it. A trunk that would stand on a roadway, because its crown hangs over it, goes to the
edge (`lidar_streets`), and no tree is scattered at random where the trees were measured. The mapped floors
only stay where they fit the measured walls. The Blender districts take the same measurements. The grids are 10 years old and more: what was
built, felled or planted since is not in them.

A workspace from before this step gets it with

```
spain-fetch fetch --ws ws/<name> --only lidar_grids
spain-fetch build --ws ws/<name> --steps lidar
```

and the tiler's layers again.

**Getting the points.** The [third lidar survey of the IGN](https://centrodedescargas.cnig.es/CentroDescargas/lidar-tercera-cobertura)
has 5 points per m², in LAZ files of 1 x 1 km. Its download button asks for a reCAPTCHA, so there is no fetcher: download the squares
of the area by hand and put them in `data/lidar/` (or `SPAIN_LIDAR_DIR`, or `ws/<name>/raw/lidar/`), then

```
pip install -e "fetch-core[lidar]"
spain-fetch build --ws ws/<name> --steps lidar
```

and the tiler's layers again. Any other cloud works that is LAS or LAZ in the CRS of the workspace, with heights above sea level and ASPRS
classes; one with ellipsoidal heights is refused. To go back to the map: take the files (and `raw/lidar_grids`) away and run `--steps dem,osm`.

Not measured: kerbs, thin fences, lamps, facades, species. Buildings newer than the flight keep the values of the map. The exported
`roads.xml` and SUMO network keep the bridge heights they had before `lidar_streets`.

### Building profiles: rural, town, metropolis

Most OSM buildings in Spain have no height: 90 % in Huelva, 80 % around the Bernabéu. How they are filled in, and
how much detail they get, depends on the kind of area, set by polygons in [regions/es/zones/zones.geojson](regions/es/zones/zones.geojson)
(`"profile": "metropolis"`; later polygons win; edit it in any GeoJSON editor) and defined in
[regions/es/zones/profiles.json](regions/es/zones/profiles.json). Outside every polygon the `default_profile` applies (`town`), or
`--profile` (`run_pipeline.ps1 -BuildingProfile metropolis` for a whole area). Without `--profiles` the layer is
built as before.

| profile | untagged buildings | details |
|---|---|---|
| `rural` | 1-2 floors (sheds, barns, farm buildings 1) | none |
| `town` | 6 m, as before | none |
| `metropolis` | 5-8 floors (similar within a block); offices, hotels, hospitals 6-10; free-standing houses under 220 m², `house`, `terrace` 2-3; schools, stations and malls 2-4; kiosks and sheds 1 | flat roofs with a parapet and coping, cornices, stair and lift housings, solar panels; balconies (4 patterns, 4 railing styles), an entrance with portal, door, canopy and step, shopfronts with awnings or signs, AC units, water tanks and antennas |

A zone can also carry a `style`, a type of town drawn in atlas under "Area types". The detailed Blender buildings use the style
itself; the simple ones of this layer use the profile that `styles` in `profiles.json` gives it, unless the zone names a `profile`.
`transition_m` and `mix` blend both sides of a border: each building is looked up at a point displaced by a hash of its
`osm_id`, up to half the transition, so buildings of both types stand side by side and every tile agrees. The rule is the same
in `tiler/src/building_profiles.cpp`, `tools/atlas/style_zones.js` and `scripts/style_map.py` of the generator, and the shared cases in
`tools/atlas/tests/style_map_vectors.json` test it in each (`node --test tools/atlas/style_zones.test.js`, `ctest`).
Zones with only a `profile` keep their hard border, as before.

Floors come from the first matching rule (OSM type, footprint area, free-standing or not). OSM `height` and
`building:levels` always win, and the metadata says which was used (`height_source`, `profile`). Balconies, doors
and shops go only on walls with no building in front of them (no balconies on party walls), centred on the
facade texture's windows. Facades and roofs per profile: the `profiles` key of the rules in
`assets/textures/textures.json` (metropolis: brick and plaster blocks of flats with flat roofs, even when large).
The rooftop parts seen from afar are in the building tiles. Balconies and the other small parts are in level-16
detail tiles, added within about 600 m (`--details-error 20`): 9.4 M triangles for the 16,500 detailed buildings
around the Bernabéu, about 1 M loaded at a time.

![Madrid, Chamberí, with the metropolis profile: a render of the generated building tiles](docs/images/madrid_metropolis.jpg)

### Airports

Where OSM maps an airport (`aeroway=*`), a full run adds an `airport` layer: runways, taxiways (with curved fillets at junctions) and aprons as
textured pavement with ICAO Annex 14 markings, yellow taxiway centrelines, holding positions, mandatory signs,
stand lead-in lines, lights and windsocks. The geometry is OSM's; the markings are drawn from the ICAO rules
(threshold stripes by runway width, designators from `ref`, touchdown zone by landing distance), so any airport
OSM maps with runway `ref`s and `width`s gets them. Runways and wide taxiways have paved shoulders, taxiways a double
yellow edge line, and the pavement is worn: rubber where wheels touch down, tyre tracks, sealed cracks
(`assets/textures/airport`, drawn by the generator's `scripts/airport_textures.py`). Before that, `spain-fetch build` grades the DEM under the
pavement (the `airport` step), so runways are smooth along and level across, and the terrain, the pavement and
building ground heights agree.

Most airports have no lights, holding positions or signs in OSM. What the map lacks is worked out from the ICAO layout,
each kind on its own ([airport_lights.hpp](tiler/src/airport_lights.hpp)): edge, threshold and runway end lights; centreline, touchdown zone and
900 m of approach lights for runways 45 m wide and 1,800 m long or more, 420 m of simple ones for smaller ones; a PAPI at each end; blue
taxiway edge lights; holding positions with their red signs where a taxiway comes near a runway; direction signs before the junctions of
taxiways with a `ref`; windsocks. Posts and signs keep clear of roads, railways and buildings.

**Airports in full detail (optional).** The buildings and aprons can be made with Blender, like the detailed districts:

```powershell
.\run_pipeline.ps1 -Aoi regions\es\examples\sevilla_airport_aoi.geojson -Name sevilla -Buildings blender -District regions\es\districts\sevilla_airport.json
```

A district file with `"kind": "airport"` makes the whole airport of the workspace ([tools/airport.py](tools/airport.py)): terminals with their halls behind
glass, passenger bridges, control tower, hangars, cargo sheds, car parks, stands with markings and equipment, floodlights, fences. What
each building is follows from its type, name and place on the map; stands are worked out from the gates, the terminal's
walls and the taxi lines. `aircraft` is the share of the stands with a parked aircraft (default 0.5; 0 leaves all of them empty for your own
traffic); nothing ever stands on a runway, a taxiway or a road. `center` and `radius` limit it to a part of a large airport, `lettering` is
the name on the terminal, `look` its roof and colours. In the atlas it is the choice "detailed airport". The airport layer
ends exactly where the detailed ground begins.

Airports OSM lacks or maps wrongly can be drawn by hand: a GeoJSON per airport in
[regions/es/overrides/aeroways/](regions/es/overrides/aeroways/) with the same OSM tags as properties (`aeroway=runway` with `ref`,
`width`, `surface`; `taxiway`; `apron` polygons; `threshold`, `holding_position`, `windsock` points), plus polygons
with `"role": "replace"` that clear the OSM aeroways inside them. The osm build step merges them (osm_id
`override:<file>:<n>`), and everything after it (grading, markings, lights, land cover) treats them like OSM. Example:
[ceus.geojson](regions/es/overrides/aeroways/ceus.geojson), the CEUS test centre near Moguer, which OSM still tags as under
construction, traced from the 0.5 m orthophoto (decision 41).

A runway in an override file can also be graded straight: `"grade": "straight"` makes it one constant slope from
end to end, level across, without the 2 m limit of the normal grading, so no bump of the DEM survives. The ends sit
on the ground unless `"ele:start"` / `"ele:end"` give their heights (orthometric metres; start is the line's first
vertex). Changing these needs only `spain-fetch build --ws ws/<name> --steps airport` (building heights follow), then
the tile layers. CEUS uses it: 50.97 m to 59.04 m over 1,996 m, +0.40 % (decision 47).

Land cover can be corrected the same way: polygons in [regions/es/overrides/landcover/](regions/es/overrides/landcover/) with a `class`
(a name or id from classes.yaml, e.g. `"sand"`) replace SIOSE, OSM land and WorldCover inside them, under buildings,
roads, aeroways and water. The class decides the generated trees, so a `sand` or `grass` polygon clears them and a
`forest` one plants them. Rebuild with `spain-fetch build --steps landcover`, then the `trees` and `terrain` layers
(the terrain carries the class per pixel). Example: [ceus.geojson](regions/es/overrides/landcover/ceus.geojson), the cleared sand
along the CEUS runway, which SIOSE maps as forest (decision 45).

![Barajas, runway 36L threshold: a top-down render of the generated airport geometry (approach from the right)](docs/images/barajas_threshold.png)

### Lights: directional, flashing, switchable

A lamp is a small mesh whose material has `extras.light: true` and an emissive strength. Any glTF viewer shows it as
a glowing surface. More extras say how it behaves, for a client that reads them
([Godot Digital Twin](https://github.com/Sanmopre/godot_twin) does):

| extra | meaning |
|---|---|
| `light_group` | the path the lamp is switched by, see below |
| `light_beam` | [horizontal, vertical] half angles in degrees. The lamp is a flat lens that shines along its normal; without a beam it shines to all sides |
| `light_below` | [r, g, b], the colour seen from below the axis of the beam: a PAPI unit is white above and red below |
| `light_flash` | [period, on, phase] in seconds of UTC, so lamps with the same numbers flash together |
| `light_hours` | `"night"` or `"day"`: lit only then |
| `light_intensity` | its light compared with an ordinary runway lamp: how far it is seen |

Groups are paths, and switching one switches everything under it:

| group | lamps |
|---|---|
| `airport/<code>/<runway>/papi`, `edge`, `threshold`, `approach`, `centreline`, `touchdown` | one runway, e.g. `airport/SVQ/09-27/papi`. The code is the aerodrome's `ref`, or `airport` when OSM has none |
| `airport/<code>/taxiway`, `airport/<code>/apron` | the rest of the airport |
| `industry/flares` | the flames of refinery flares |
| `industry/plant`, `industry/apron` | lamps on platforms of refinery units (they only glow), and the floodlights that light the ground there |
| `port/apron`, `port/cranes` | floodlights of high masts and lamps of cranes in ports (at night) |
| `obstruction/<kind>` | warning lights: `wind_turbine`, `power_line`, `building`, and the masts by their OSM kind (`mast`, `tower`, `communications_tower`, `chimney`, `water_tower`) |
| `district/<name>` | street lamps, signs and lit rooms of a district made with Blender (also on materials without `light`) |

**Runway lights.** Each lens points the way the real one does. Edge lights are white, and yellow over the last 600 m
or third of the runway. Threshold lights are green towards the approach and red from the runway. Centreline lights turn
red and white over the last 900 m, and red over the last 300 m. Lights are drawn where OSM maps them, and worked out where it does not (see Airports).

**PAPI.** A bar of four units 9 m apart, the nearest one 15 m from the runway's edge. They are set to 3.5°, 3.17°,
2.83° and 2.5°, the nearest to the runway the steepest, so on a 3° slope the pilot sees two white and two red,
and four red or four white when too low or too high.

**Warning lights.** Up to 45 m a structure has a steady red lamp on top. Above that the lamp on top flashes red 40
times a minute, all of them together, with steady red lamps every 50 m or less below it. Wind turbines carry theirs on
the nacelle, and a white flash by day. Lit is what stands 100 m or more above the ground, and what comes near the
surfaces kept free around a runway: from 30 m high within 4 km, rising 5 % beyond, lower in line with the runway and beside
it (at least 10 m). The rule for the 4 km around a runway is stricter than ICAO Annex 14 (45 m), to allow for ground
higher than the runway, and there every line of 110 kV or more is lit on all its towers. It is meant to look right, not
to be a survey of which obstacles are lit in reality.

### Landmarks: your own 3D models

Hand-made models (a stadium, a monument, a photogrammetry capture) can replace what the pipeline generates at a
spot. List them in [regions/es/landmarks/landmarks.yaml](regions/es/landmarks/landmarks.yaml), with the model files beside it:

```yaml
landmarks:
  - id: bernabeu
    name: Estadio Santiago Bernabéu
    model: models/bernabeu.glb        # .glb / .gltf; .blend / .fbx / .obj / .dae are converted with Blender
    anchor: {lon: -3.688273, lat: 40.453055}
    heading_deg: 4                    # turns the model clockwise
    scale: 1.0                        # or fit_length_m: 240
    origin: base_centre               # the middle of the model's base goes on the anchor (or: model)
    ground: terrain                   # or {ortho: 693.0} / {ellipsoidal: 744.1}
    height_offset_m: 0
    replace:
      footprint: auto                 # the model's outline grown by buffer_m, or a GeoJSON file
      buffer_m: 5
      drop: [buildings, trees, furniture, roads]
      terrain: flatten                # level the ground under it (or none)
    visible_from_m: 4000
    license: CC-BY-4.0
    attribution: "Model by ..."
```

Model with X east, Y north, Z up, in metres (Blender's glTF export then writes the axes 3D Tiles expects), or
fix the scale and heading here. Every area takes the landmarks anchored inside it: `spain-fetch build` (step
`landmarks`) converts and measures the models, levels the ground under the footprint and records them in the
workspace database; the land cover paints the footprint built-up (no trees); `tiler landmarks` copies each
model unchanged into a `landmarks` layer, placed by its tile's transform, with its name and licence as tile
metadata (shown on click in the viewer) and its credit in `ATTRIBUTION.txt`; buildings, trees, furniture and
roads leave out what lies in the footprint. After editing the file: `spain-fetch build --ws <ws> --steps
landmarks` (land cover and building heights follow), then the tiler layers. Low-resolution areas leave out
landmarks inside the full areas they exclude.

### Heights and lines of sight anywhere: the query layer

A client can only ask the tiles it has loaded, and it loads what its cameras look at. `tiler query` makes a small extra
layer, `query/`, that answers "how high is the ground here?" and "does A see B?" anywhere in the area with no camera
there: the ground, water, buildings and other built things as plain triangles, trees and bushes as crowns with a trunk,
and the land-cover classes. [Iris](https://github.com/Sanmopre/Iris) reads it through `TerrainQueryLayer` of its tile
loader. The format is in [contract/query.md](contract/query.md).

It is made from the finished layers, so it answers with the surfaces a client draws up close (points move by a few
centimetres at most), and it is quick: the La Latina district and the ground around it, 906 MB of tiles, give 9 MB in
a few seconds. The pipeline does it before `assemble`; run it again when a layer was rebuilt on its own
(`-Only roads,query`). `tiler world` joins the query layers of its areas.

Not in it: street furniture (lamps, signs, benches, parked cars), balconies and other small parts of buildings.

### Low-resolution background areas

To fill the space around the detailed areas, a workspace can use the `lowres` profile: terrain only, with MDT25
elevation (25 m), 4 m PNOA imagery and ESA WorldCover land cover (10 m). There are no buildings, trees, roads or
furniture, and no OSM or SIOSE downloads; the sea is drawn as water (from the OSM coastline, via the Overpass API). A 100 x 100 km area downloads in about an hour and gives a few hundred MB
of tiles.

```powershell
.\run_pipeline.ps1 -Aoi regions\es\examples\madrid_lowres_aoi.geojson -Name madrid_lowres -LowRes -Exclude manzanares,barajas,bernabeu
```

`-Exclude` lists the detailed areas (workspace names) inside the background: they are cut out of the low-resolution
terrain (`tiler terrain --exclude ws/manzanares`). A full run clips its own terrain to the same polygon (its
buffered AOI, `--clip`), so the two terrains meet along one line, with skirts under the seam, and never overlap.
Adding a detailed area later means rebuilding only the background's terrain (a few minutes; no downloads).

`tiler world` writes one root `tileset.json` that loads several areas (detailed and background) as
external tilesets: point a client at `tiles/world/tileset.json` to see them all. The area folders must stay next
to each other (the references are relative).

## Areas generated so far

| area | AOI file | size | result |
|---|---|---|---|
| Manzanares el Real (test AOI) | `regions/es/examples/test_aoi.geojson` | 5 x 5 km | `tiles/manzanares`, see below |
| Huelva | `regions/es/examples/huelva_aoi.geojson` | 10 x 10 km | 427 MB: 10.9k terrain tiles, 4,446 buildings, 268k trees, 4,769 roads (1,340 zebra crossings), 1,604 furniture objects; about 45 min, 36 of them downloads |
| Huelva, large | `regions/es/examples/huelva50_aoi.geojson` | 50 x 50 km | 6.0 GB: 169k terrain tiles (4.6 GB), 18 M trees, 16,990 roads, 3,307 furniture objects; downloads 2.5 h, build and tiles 1.5 h. |
| Madrid-Barajas airport | `regions/es/examples/barajas_aoi.geojson` | 10 x 10 km | 743 MB: airport layer (4 runways, 756 taxiways, 42 aprons, 293 holding positions, 40 signs, 4,154 lights; 573k triangles, 48 MB, 309 junction fillets), 11.1k terrain tiles, 16,305 buildings, 137k trees, 11,135 roads (312 bridges, 3,808 zebra crossings), 7,607 furniture objects, 175 water bodies; about 35 min, 24 of them downloads (SIOSE 19) |
| Estadio Santiago Bernabéu | `regions/es/examples/bernabeu_aoi.geojson` | 3 x 3 km | 287 MB: landmark layer (a placeholder stadium model placed from `regions/es/landmarks/landmarks.yaml`), 2,015 terrain tiles, 21,705 buildings (the OSM stadium replaced by the model), 18,159 trees, 6,635 roads (4,229 zebra crossings), 9,608 furniture objects; about 6 min (SIOSE was down: land cover from OSM and WorldCover) |
| Madrid, low resolution | `regions/es/examples/madrid_lowres_aoi.geojson` | 100 x 100 km | 797 MB, 12,314 terrain tiles (`--mesh-error 2`), Manzanares, Barajas and Bernabéu cut out |
| Huelva, low resolution | `regions/es/examples/huelva_lowres_aoi.geojson` | 100 x 100 km | 520 MB: 6,585 terrain tiles and the sea (3,921 km2, 59 water tiles) around Huelva 50 km (cut out); about 20 min |
| World | `tiler world` | – | `tiles/world/tileset.json`: Huelva low-res + Huelva 50 km + Madrid low-res + Manzanares + Barajas + Bernabéu + Sabadell 50 km |

Any other area: write a GeoJSON polygon in WGS84 and run `.\run_pipeline.ps1 -Aoi <file> -Name <name>`.
The area has to be in peninsular Spain or the Balearics (the IGN services used here).

## Test-AOI result (5 × 5 km, buffered to 48.9 km²)

* fetch: 12 chunks, about 210 MB downloaded. A second run makes 0 requests. Deleting one chunk re-downloads only that chunk.
* build: about 60 s. Geoid N is 52.2 to 53.1 m, and the PROJ cross-check differs by 0.4 mm. WorldCover fallback share is 0 %, because SIOSE AR covers the whole area.
* terrain: 3,867 tiles (levels 12 to 17) in about 47 s on 8 threads, 171 MB.
* buildings: 358 footprints, textured within about 3 km with 7 facade and 3 roof sets (`assets/textures`, CC0 ambientCG
  materials with windows drawn by `tools/import_textures.py`). Facades and roofs are chosen per building from
  the OSM type and area. Roofs are pitched: 208 gabled and 99 hipped clay roofs, and 51 flat (apartments, and footprints
  that aren't rectangular enough). The layer is 3.3 MB.
* trees: about 258,000 instances as low-poly proxies shaped and sized after the CC0 models in `assets/trees` (Quaternius
  Stylized Nature MegaKit) within about 800 m, and textured billboards (crossed quads, 12 triangles, from an atlas
  drawn by the tiler in `trees/billboards.png`) further out, thinned with distance; levels 11, 13, 14 and 15. `--textured` adds the textured models within
  about 350 m (1,392 level-17 tiles, 45 MB). It is off by default: the Godot extension flattens instanced meshes, so the
  textured trees lag there until the plan in the extension's `multimesh.md` is done. To re-import or change the models,
  see `tools/import_tree_assets.py`.
* View distances (terrain imagery, building detail, tree density) are tuned for the default screen-space error of 16.
* roads: 707 OSM ways (18 bridges) as textured ribbons draped on the DEM: asphalt 516, dirt tracks 166, setts 13,
  concrete 12, with painted edge and centre lines on secondary roads. 185k triangles in 307 level-16 tiles (7.3 MB), loaded
  within about 1.2 km. Textures are from `assets/textures/roads`, written by `tools/import_textures.py`. 57 OSM crossings
  with markings get zebra stripes.
  * Each surface has a colour map at 128 px/m with ambient occlusion baked in, and a tangent-space normal map at half
    that resolution, with a TANGENT attribute on the mesh. Asphalt (ambientCG Asphalt015, visible aggregate) is one
    8 x 8 m image (1024 px). It blends mirrored copies of the material with soft mottling, so no 2 m repeat shows.
  * The images are shared by every tile: about 0.8 MB of JPEGs and about 16 MB of video memory in all, for clients that
    cache images by URI (cesium-native, CesiumJS).
  * With `--ktx2` they are converted once to KTX2 (colour ETC1S, normals UASTC) and stay compressed on the GPU.
  * The tangents add about 30% to the layer (Bernabéu with sidewalks: 80 to 104 MB, 44 to 57 MB with `--meshopt`).
    `--no-normal-maps` leaves them out.
* sidewalks (optional: `run_pipeline.ps1 -Sidewalks`, or `tiler roads --sidewalks`): raised paving with a
  kerb along town streets (residential to primary), on each side that has a building within 12 m of the road edge
  (`--sidewalk-reach`). 2 m wide at most (`--sidewalk-width`), narrower where a building is closer, 15 cm above the
  road (`--kerb-height`); gaps between buildings up to about 12 m are bridged, junctions are left open, and runs
  under 8 m are dropped. The top is pale 40 cm concrete slabs (`roads/sidewalk.jpg`), the kerb and outer faces
  `roads/kerb.jpg`. Manzanares: 27.3 km of sidewalk, +47k triangles (186k → 233k).
* furniture: 190 street objects from OSM nodes: STOP and give-way signs, bus stops and shelters, recycling and waste
  containers (Spanish colour code), benches, bins, post boxes, fountains, farm gates and lift gates across tracks, guideposts,
  power poles, street lamps... 30 models in `assets/furniture` (`tools/import_furniture.py`: 3 Poly Haven CC0 models, the
  rest built from simple shapes), instanced, with OSM tags as metadata. Loaded within about 600 m.
* water: 21 standing bodies (Embalse de Santillana at its IGN level, the IGN reservoir of La Garganta, ponds) and 4 river lines, 55,631 triangles in 65 tiles, 0.3 s (before the hydro step: 22 standing, 4 river lines).
* `3d-tiles-validator`: **0 errors, 0 warnings**. The 4 infos say the validator cannot check `EXT_mesh_gpu_instancing`, `EXT_mesh_features` and `EXT_structural_metadata`.

## Adding a country

The tiler and `fetch-core` are shared; a country is one more Python package (say `germany-fetch`) that depends on
`fetch-core` and builds a `Provider` ([fetch-core/src/fetch_core/provider.py](fetch-core/src/fetch_core/provider.py);
[spain-fetch/src/spain_fetch/provider.py](spain-fetch/src/spain_fetch/provider.py) is the worked example):

| Provider field | Spain | what to give for a new country |
|---|---|---|
| `crs` | `EPSG:25830` | a projected CRS in metres covering the country (Germany: EPSG:25832) |
| `region` | ES, right, REDNAP, 1.668 m, plaster, Catastro, IGN | `country`, `driving_side`, `vertical_datum`, `rail_gauge_m`, `wall_material`, `cadastre {id, name, use_codes}`, `hydrography {id, name}`: written to `manifest.workspace.region` |
| `fetchers` | mdt, pnoa, siose, sigpac, catastro, parcels, hydro, geoid, heights (lidar_grids) + the core's | one module per national source (`async def fetch(ws, http, log) -> dict`); the core adds osm, coastline, worldcover, gsw, bathymetry |
| `build_steps` / `build_funcs` | dem, ortho, catastro, hydro, landcover, forest + the core's | at least `dem` (writes `norm/dem_orthometric.tif`, `dem_ellipsoidal.tif` and `geoid.tif`), `ortho` and `landcover`; the rest are optional (the tiler reads what is there) |
| `profiles`, `attribution`, `classes_extra` | full / lowres, IGN credits, SIOSE code table | workspace profiles (sources and steps), the credit lines, extra class mappings for national land cover |
| `region_dir` | `regions/es/` | building zones, landmarks, aeroway and land-cover overrides, example AOIs |
| `upgrade` | v1 → v2 migration | how to bring old workspaces of this fetcher to the current contract |

Then `app = make_app(PROVIDER)` is the whole CLI, and `run_pipeline.ps1 -Country de` picks it up once `de` is added
to its fetcher table. Nothing in `tiler/` changes. A forest step, if there is one, also writes
`build.forest.species_groups` (code → name, `model_group`, height range) and `build.forest.credits` to the manifest.

## Tests

```
.venv\Scripts\python -m pytest fetch-core/tests spain-fetch/tests tools/tests   # 96 tests (one with a non-Spanish provider in EPSG:25832)
tiler\build.cmd test                                                # 88 GoogleTest tests (one with a German workspace)
```

## Sources, licences and attribution

Every source the pipeline reads, its licence and the credit it asks for. The data credits are written to
`ATTRIBUTION.txt` next to the root `tileset.json` and to the root tileset's `asset.extras` (from the workspace
manifest, so only the sources a workspace actually used are listed); landmark models add their own credit lines.

| Source | Used for | Provider / access | Licence | Attribution to show | Commercial use |
|---|---|---|---|---|---|
| MDT05 / MDT25 / MDT200 | terrain elevation | IGN / CNIG, API-Coverages (`api-coverages.idee.es`) | CC BY 4.0 | © Instituto Geográfico Nacional de España (scne.es) | yes, with attribution |
| PNOA orthophotos (0.5 m; 4 m in low-res areas) | terrain imagery | IGN, WMS `www.ign.es/wms-inspire/pnoa-ma` | CC BY 4.0 | PNOA © Instituto Geográfico Nacional de España (scne.es) | yes, with attribution |
| SIOSE AR (CODIIGE land cover) | land-cover classes, tree density | IGN, WFS `servicios.idee.es/wfs-inspire/ocupacion-suelo` | CC BY 4.0 | SIOSE © Instituto Geográfico Nacional de España | yes, with attribution |
| SIGPAC declared crops | crop of each field (build step crops) | FEGA, OGC API Features `sigpac-hubcloud.es/ogcapi` | CC BY 4.0 | SIGPAC © Fondo Español de Garantía Agraria (FEGA) | yes, with attribution |
| EGM08-REDNAP geoid | ellipsoidal ↔ orthometric heights | IGN, via PROJ-data (`cdn.proj.org`) | CC BY 4.0 | © Instituto Geográfico Nacional de España | yes, with attribution |
| ESA WorldCover 2021 v200 | land cover where SIOSE has none; low-res areas | ESA, public S3 bucket | CC BY 4.0 | © ESA WorldCover project 2021 / Contains modified Copernicus Sentinel data (2021) processed by ESA WorldCover consortium | yes, with attribution |
| OpenStreetMap | buildings, roads, water, rail, power, aeroways, barriers, furniture, coastline | Geofabrik extracts, Overpass API (coastline) | ODbL 1.0 | © OpenStreetMap contributors (openstreetmap.org/copyright) | yes, with attribution; **share-alike** on derived databases (see below) |
| Catastro INSPIRE Cadastral Parcels | plot lines | Dirección General del Catastro, ATOM feeds (`catastro.hacienda.gob.es/INSPIRE`) | as the buildings below | Fuente: Dirección General del Catastro | yes, with attribution |
| Catastro INSPIRE Buildings | building footprints, floors, use, year, open-air pools | Dirección General del Catastro, ATOM feeds (`catastro.hacienda.gob.es/INSPIRE`) | Catastro free reuse terms (open reuse, citing the source) | Fuente: Dirección General del Catastro (Ministerio de Hacienda) | yes, with attribution, without altering the meaning of the data |
| IGN Hidrografía (INSPIRE HY-P, BTN25 water network) | lakes, reservoirs, watercourses, wetlands, dams (build step hydro) | IGN, OGC API Features `api-features.idee.es` | CC BY 4.0 | Hydrography: © Instituto Geográfico Nacional de España (scne.es) | yes, with attribution |
| JRC Global Surface Water 1984-2021 v1.4 (occurrence) | how often each place was water: permanence, unmapped water (with WorldCover) | EC JRC / Google, public bucket `storage.googleapis.com/global-surface-water` | Copernicus programme data: free of charge, without restriction of use; cite the source and Pekel et al. (2016) | EC JRC / Google, Global Surface Water; Pekel et al. (2016), Nature 540, 418-422 | yes, with the citation |
| EMODnet Digital Bathymetry (DTM) | sea floor under the sea | EMODnet, WCS `ows.emodnet-bathymetry.eu` | CC BY 4.0 | EMODnet Bathymetry Consortium, EMODnet Digital Bathymetry (DTM) | yes, with attribution; not for navigation |
| Global Canopy Height Map v2 | tree positions and heights | Meta and World Resources Institute, public S3 bucket `dataforgood-fb-data` | CC BY 4.0 | Meta and World Resources Institute (WRI), Global Canopy Height Map v2 | yes, with attribution |
| PNOA-LiDAR, first survey, as grids (MDT02, MDSnE, MDSnV) | ground, building heights, trees, bridge decks | IGN, WCS `servicios.idee.es` and `wcs-mds.idee.es` | CC BY 4.0 | © Instituto Geográfico Nacional de España, scne.es | yes, with attribution |
| PNOA-LiDAR, third survey | ground, building heights and roofs, trees, bridge decks (when files are in `data/lidar/`) | IGN, manual download | CC BY 4.0 | © Instituto Geográfico Nacional de España, scne.es | yes, with attribution |
| Mapa Forestal de España 1:25.000 (MFE25) | tree species and cover (when files are in `data/mfe25/`) | MITECO, manual download | CC BY 4.0 | © MITECO, Mapa Forestal de España 1:25.000 | yes, with attribution |
| ambientCG materials | facade, roof, road, sidewalk textures (`assets/textures`) | ambientcg.com | CC0 1.0 | none required (credited in `assets/textures/LICENSE.txt`) | yes |
| Poly Haven materials | concrete, rock and timber of dams, breakwaters and piers (`assets/textures/waterworks`); plaster, stone and blockwork of plot walls (`assets/textures/plots`) | polyhaven.com | CC0 1.0 | none required | yes |
| Poly Haven models | street lamp, picnic table, utility box (`assets/furniture`) | polyhaven.com | CC0 1.0 | none required | yes |
| Stylized Nature MegaKit (Quaternius) | tree models (`assets/trees`) | quaternius.com | CC0 1.0 | none required | yes |
| EZ-Tree (Daniel Greenheck) | realistic tree models with `-Trees ez` (`assets/trees_ez`), generated by `tools/import_ez_trees.py`; bark textures from TextureCan and Poly Haven, leaf cards from the package | npm `@dgreenheck/ez-tree` | MIT (bark textures CC0) | keep the MIT notice (copied to `assets/trees_ez/LICENSE.txt`) | yes |
| Hand-drawn overrides (`regions/es/overrides/`) | land cover and aeroway fixes | this project | project's own | – | yes |
| Landmark models (`landmarks/`) | placed 3D models, per entry | per entry in `landmarks.yaml` | per entry (the Bernabéu placeholder: "Camp Nou Stadium" by farhad.Guli, Sketchfab, CC BY 4.0) | per entry, written to `ATTRIBUTION.txt` | depends on the model; see below |

### Can the output be used commercially?

Yes, as far as the licences go: every data source allows commercial use, and the bundled assets are public domain
(CC0). The conditions that come with it:

* **Attribution.** CC BY 4.0, ODbL and the Catastro terms all require the credit to be shown where the tiles are
  used or distributed (an about box, credits screen or map corner), with a note that the data were modified. Ship
  `ATTRIBUTION.txt` with the tileset and show its lines in the product.
* **OpenStreetMap share-alike (ODbL).** Rendered output (images, video, a game scene) is a *Produced Work*: only
  attribution is needed. The tileset itself carries OSM-derived data as per-feature metadata (`osm_id`, names,
  tags, geometry), so distributing the tiles, or the workspace GeoPackage, publicly is most safely treated as
  distributing a *derivative database*: that database (not the rest of the product) must then be offered under the
  ODbL. Keeping the tiles inside your own service, or showing only rendered views, does not trigger this. Mixing
  OSM with Catastro buildings does not remove the obligation for the OSM part.
* **Catastro.** Free reuse, commercial included, citing the Dirección General del Catastro as the source and the
  date of the data, and without presenting the result as official cadastral information.
* **No endorsement.** CC BY does not allow implying that IGN, ESA, Meta / WRI, MITECO or EMODnet endorse the
  product, and the JRC Global Surface Water terms ask for the source to be cited, not for an endorsement to be
  implied either.
* **Landmark models** are not covered by the above: each one has its own licence and source in `landmarks.yaml`.
  The Bernabéu entry is a placeholder (a Camp Nou model) and, being a model of a real, branded building, should be
  replaced or cleared before any commercial release.

This is a reading of the licences, not legal advice; check the current terms of each provider before a release.
