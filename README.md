# Spain Digital Twin: source downloader and tileset generator

Two command-line apps turn an area of Spain into one self-contained **3D Tiles 1.1** folder that loads from disk
in any 3D Tiles client. They implement the plan in
`Spain Digital Twin — Source Downloader & Tileset Generator Plan.pdf`. Where this prototype departs from the plan,
and why, is recorded in the project journal (kept outside the repository).

| app | language | what it does |
|---|---|---|
| [spain-fetch](spain-fetch/) | Python 3.13 | AOI → chunk grid → downloads MDT05, PNOA, OSM (Geofabrik), SIOSE AR, ESA WorldCover and the EGM08-REDNAP geoid → normalized COGs, fused land cover, GeoPackage database, `manifest.json` |
| [spain-tiler](spain-tiler/) | C++23 (CMake + vcpkg) | workspace → ECEF/RTC terrain with baked PNOA and land-cover class maps, textured OSM buildings with pitched roofs, instanced trees, water surfaces, draped textured roads with markings and bridges, instanced street furniture, root `tileset.json`, viewer, validation |

The two apps never call each other. The workspace contract (the workspace folder layout and `manifest.json`) is the only interface
between them.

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
        WC["ESA WorldCover"]
        GEOID["EGM08-REDNAP<br/>geoid"]
    end
    AOI["AOI polygon<br/>(GeoJSON)"] --> FETCH
    SRC --> FETCH["spain-fetch<br/>(Python)"]
    FETCH --> WS[("Workspace<br/>rasters, GeoPackage,<br/>manifest.json")]
    ASSETS["assets/<br/>textures, tree and<br/>furniture models"] --> TILER
    WS --> TILER["spain-tiler<br/>(C++)"]
    TILER --> TS[("3D Tiles 1.1 folder<br/>tileset.json + .glb")]
    TS --> GODOT["Godot<br/>(cesium-native)"]
    TS --> CESIUM["CesiumJS viewer"]
    TS --> OTHER["Unreal / Unity /<br/>any 3D Tiles client"]
```

An area of interest (AOI) goes in. `spain-fetch` downloads every source for it, aligns them and writes a
**workspace**. `spain-tiler` reads only that workspace and the `assets/` folder and writes a self-contained
3D Tiles folder. It runs offline and is fast (seconds to minutes), so the tileset can be regenerated as often as needed
without downloading again.

### spain-fetch: download and normalise

```mermaid
flowchart TB
    AOI["AOI"] --> INIT["init<br/>buffer 1 km, snap to a<br/>2.5 km EPSG:25830 chunk grid"]
    INIT --> FETCH
    subgraph FETCH["fetch (per source, per chunk, cached)"]
        direction LR
        F1["mdt"] ~~~ F2["pnoa"] ~~~ F3["osm"] ~~~ F4["siose"] ~~~ F5["worldcover"] ~~~ F6["geoid"]
    end
    FETCH --> RAW[("raw/<br/>one file per chunk")]
    RAW --> BUILD
    subgraph BUILD["build"]
        direction LR
        B1["dem<br/>orthometric + ellipsoidal<br/>(geoid applied)"] ~~~ B2["ortho<br/>JPEG COG mosaic"] ~~~ B3["osm<br/>buildings, roads, water,<br/>trees, street furniture"] ~~~ B4["landcover<br/>SIOSE + OSM + WorldCover<br/>fused to classes"] ~~~ B5["heights<br/>building ground heights"]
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

### spain-tiler: one command per layer

```mermaid
flowchart LR
    WS[("Workspace")] --> T["terrain"] & B["buildings"] & TR["trees"] & W["water"] & R["roads"] & F["furniture"]
    T --> LT["terrain/tileset.json<br/>quadtree, REPLACE<br/>mesh + baked PNOA<br/>+ class map"]
    B --> LB["buildings/tileset.json<br/>extruded footprints,<br/>facade + roof textures"]
    TR --> LTR["trees/tileset.json<br/>instanced models,<br/>nested LOD subsets"]
    W --> LW["water/tileset.json<br/>lakes and rivers,<br/>material = water"]
    R --> LRO["roads/tileset.json<br/>draped ribbons, markings,<br/>zebras, bridges"]
    F --> LF["furniture/tileset.json<br/>instanced signs, lamps,<br/>bins, shelters, gates"]
    LT & LB & LTR & LW & LRO & LF --> A["assemble"]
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
| buildings | ~3 km with textures, boxes further out | REPLACE |
| trees | billboards: 1/16 of them to ~12 km, 1/4 to ~6 km, all within ~2 km; low-poly models within ~800 m (at 1080 px) | nested random subsets, REPLACE |
| water | always | surface meshes |
| roads | ~1.2 km (the orthophoto shows them further out) | contentless parent with error 40 |
| street furniture | ~600 m | contentless parent with error 20 |
| airport | pavement and runway markings ~9 km; lines, signs and lights ~1 km | contentless parent with error 300, then ADD |

Shared resources (tree and furniture models, facade, roof and road textures) are stored once per layer under
`<layer>/assets/` and referenced by relative URI from every tile, not copied into each `.glb`.

### Coordinates and heights

All processing is in **EPSG:25830** (ETRS89 / UTM 30N). Tiles are written in ECEF with a local (RTC) origin per tile.
MDT05 heights are orthometric (REDNAP); `spain-fetch` adds the EGM08-REDNAP geoid undulation (about 50 m in
peninsular Spain) to get the **ellipsoidal heights** that 3D Tiles needs. Godot views and camera positions in this
repository use ellipsoidal heights.

## Quick start (Windows, as built here)

```powershell
# 1. Python app
python -m venv .venv
.venv\Scripts\pip install -e "spain-fetch[test]"

# 2. C++ app (Visual Studio with C++ tools; uses the vcpkg bundled with VS, deps from vcpkg.json)
spain-tiler\build.cmd test

# 3. Validator (Node.js required)
cd tools; npm install --ignore-scripts 3d-tiles-validator; npm rebuild sharp; cd ..

# 4. Everything for the test AOI (Manzanares el Real: Santillana reservoir, town, La Pedriza, forest)
.\run_pipeline.ps1
python -m http.server 8000 --directory tiles\manzanares   # open http://localhost:8000/viewer/
```

Individual commands:

```
spain-fetch init   --aoi examples/test_aoi.geojson --buffer 1000 --ws ws/manzanares
spain-fetch fetch  --ws ws/manzanares [--only mdt,pnoa,osm,siose,worldcover,geoid]
spain-fetch build  --ws ws/manzanares [--steps sea,dem,ortho,osm,airport,landcover,heights]
spain-fetch status --ws ws/manzanares

spain-tiler terrain   --ws ws/manzanares --out tiles/manzanares --leaf-level 17 --tex 256 [--unlit]
spain-tiler buildings --ws ws/manzanares --out tiles/manzanares [--textures assets/textures]
spain-tiler trees     --ws ws/manzanares --out tiles/manzanares [--assets assets/trees] [--textured] [--no-instancing]
spain-tiler water     --ws ws/manzanares --out tiles/manzanares [--waterways river canal stream] [--surface-offset 0.3]
spain-tiler roads     --ws ws/manzanares --out tiles/manzanares [--textures assets/textures] [--view-error 40]
spain-tiler furniture --ws ws/manzanares --out tiles/manzanares [--assets assets/furniture] [--view-error 20]
spain-tiler airport   --ws ws/barajas --out tiles/barajas [--textures assets/textures] [--texture-scale 2]
spain-tiler assemble  --out tiles/manzanares [--validator <cmd>] [--no-validate]
spain-tiler world     --out tiles/world --tileset tiles/madrid_lowres --tileset tiles/manzanares [...]
```

### Airports

Where OSM maps an airport (`aeroway=*`), a full run adds an `airport` layer: runways, taxiways and aprons as
textured pavement with ICAO Annex 14 markings, yellow taxiway centrelines, holding positions, mandatory signs,
stand lead-in lines, lights and windsocks. The geometry is OSM's; the markings are drawn from the ICAO rules
(threshold stripes by runway width, designators from `ref`, touchdown zone by landing distance), so any airport
OSM maps with runway `ref`s and `width`s gets them. Before that, `spain-fetch build` grades the DEM under the
pavement (the `airport` step), so runways are smooth along and level across, and the terrain, the pavement and
building ground heights agree.

![Barajas, runway 36L threshold: a top-down render of the generated airport geometry (approach from the right)](docs/images/barajas_threshold.png)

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

### Low-resolution background areas

To fill the space around the detailed areas, a workspace can use the `lowres` profile: terrain only, with MDT25
elevation (25 m), 4 m PNOA imagery and ESA WorldCover land cover (10 m). There are no buildings, trees, roads or
furniture, and no OSM or SIOSE downloads; the sea is drawn as water (from the OSM coastline, via the Overpass API). A 100 x 100 km area downloads in about an hour and gives a few hundred MB
of tiles.

```powershell
.\run_pipeline.ps1 -Aoi examples\madrid_lowres_aoi.geojson -Name madrid_lowres -LowRes -Exclude manzanares
```

`-Exclude` lists the detailed areas (workspace names) inside the background: they are cut out of the low-resolution
terrain (`spain-tiler terrain --exclude ws/manzanares`). A full run clips its own terrain to the same polygon (its
buffered AOI, `--clip`), so the two terrains meet along one line, with skirts under the seam, and never overlap.
Adding a detailed area later means rebuilding only the background's terrain (a few minutes; no downloads).

`spain-tiler world` writes one root `tileset.json` that loads several areas (detailed and background) as
external tilesets: point a client at `tiles/world/tileset.json` to see them all. The area folders must stay next
to each other (the references are relative).

## Areas generated so far

| area | AOI file | size | result |
|---|---|---|---|
| Manzanares el Real (test AOI) | `examples/test_aoi.geojson` | 5 x 5 km | `tiles/manzanares`, see below |
| Huelva | `examples/huelva_aoi.geojson` | 10 x 10 km | 427 MB: 10.9k terrain tiles, 4,446 buildings, 268k trees, 4,769 roads (1,340 zebra crossings), 1,604 furniture objects; about 45 min, 36 of them downloads |
| Huelva, large | `examples/huelva50_aoi.geojson` | 50 x 50 km | 6.0 GB: 169k terrain tiles (4.6 GB), 18 M trees, 16,990 roads, 3,307 furniture objects; downloads 2.5 h, build and tiles 1.5 h. |
| Madrid-Barajas airport | `examples/barajas_aoi.geojson` | 10 x 10 km | 743 MB: airport layer (4 runways, 756 taxiways, 42 aprons, 293 holding positions, 40 signs, 4,154 lights; 546k triangles, 45 MB), 11.1k terrain tiles, 16,305 buildings, 137k trees, 11,135 roads (312 bridges, 3,808 zebra crossings), 7,607 furniture objects, 175 water bodies; about 35 min, 24 of them downloads (SIOSE 19) |
| Madrid, low resolution | `examples/madrid_lowres_aoi.geojson` | 100 x 100 km | 797 MB, 12,314 terrain tiles (`--mesh-error 2`), Manzanares and Barajas cut out |
| Huelva, low resolution | `examples/huelva_lowres_aoi.geojson` | 100 x 100 km | 520 MB: 6,585 terrain tiles and the sea (3,921 km2, 59 water tiles) around Huelva 50 km (cut out); about 20 min |
| World | `spain-tiler world` | – | `tiles/world/tileset.json`: Huelva low-res + Huelva 50 km + Madrid low-res + Manzanares + Barajas |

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
* furniture: 190 street objects from OSM nodes: STOP and give-way signs, bus stops and shelters, recycling and waste
  containers (Spanish colour code), benches, bins, post boxes, fountains, farm gates and lift gates across tracks, guideposts,
  power poles, street lamps... 30 models in `assets/furniture` (`tools/import_furniture.py`: 3 Poly Haven CC0 models, the
  rest built from simple shapes), instanced, with OSM tags as metadata. Loaded within about 600 m.
* water: 22 standing bodies (Embalse de Santillana and ponds) and 4 river lines, 54,817 triangles in 66 tiles, 0.2 s.
* `3d-tiles-validator`: **0 errors, 0 warnings**. The 4 infos say the validator cannot check `EXT_mesh_gpu_instancing`, `EXT_mesh_features` and `EXT_structural_metadata`.

## Tests

```
cd spain-fetch && ..\.venv\Scripts\python -m pytest     # 17 tests
spain-tiler\build.cmd test                              # 20 GoogleTest tests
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
| EGM08-REDNAP geoid | ellipsoidal ↔ orthometric heights | IGN, via PROJ-data (`cdn.proj.org`) | CC BY 4.0 | © Instituto Geográfico Nacional de España | yes, with attribution |
| ESA WorldCover 2021 v200 | land cover where SIOSE has none; low-res areas | ESA, public S3 bucket | CC BY 4.0 | © ESA WorldCover project 2021 / Contains modified Copernicus Sentinel data (2021) processed by ESA WorldCover consortium | yes, with attribution |
| OpenStreetMap | buildings, roads, water, rail, power, aeroways, barriers, furniture, coastline | Geofabrik extracts, Overpass API (coastline) | ODbL 1.0 | © OpenStreetMap contributors (openstreetmap.org/copyright) | yes, with attribution; **share-alike** on derived databases (see below) |
| Catastro INSPIRE Buildings | building footprints, floors, use, year | Dirección General del Catastro, ATOM feeds (`catastro.hacienda.gob.es/INSPIRE`) | Catastro free reuse terms (open reuse, citing the source) | Fuente: Dirección General del Catastro (Ministerio de Hacienda) | yes, with attribution, without altering the meaning of the data |
| Global Canopy Height Map v2 | tree positions and heights | Meta and World Resources Institute, public S3 bucket `dataforgood-fb-data` | CC BY 4.0 | Meta and World Resources Institute (WRI), Global Canopy Height Map v2 | yes, with attribution |
| Mapa Forestal de España 1:25.000 (MFE25) | tree species and cover (when files are in `data/mfe25/`) | MITECO, manual download | CC BY 4.0 | © MITECO, Mapa Forestal de España 1:25.000 | yes, with attribution |
| ambientCG materials | facade, roof, road, sidewalk textures (`assets/textures`) | ambientcg.com | CC0 1.0 | none required (credited in `assets/textures/LICENSE.txt`) | yes |
| Poly Haven models | street lamp, picnic table, utility box (`assets/furniture`) | polyhaven.com | CC0 1.0 | none required | yes |
| Stylized Nature MegaKit (Quaternius) | tree models (`assets/trees`) | quaternius.com | CC0 1.0 | none required | yes |
| EZ-Tree (Daniel Greenheck) | realistic tree models with `-Trees ez` (`assets/trees_ez`), generated by `tools/import_ez_trees.py`; bark textures from TextureCan and Poly Haven, leaf cards from the package | npm `@dgreenheck/ez-tree` | MIT (bark textures CC0) | keep the MIT notice (copied to `assets/trees_ez/LICENSE.txt`) | yes |
| Hand-drawn overrides (`overrides/`) | land cover and aeroway fixes | this project | project's own | – | yes |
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
* **No endorsement.** CC BY does not allow implying that IGN, ESA, Meta / WRI or MITECO endorse the product.
* **Landmark models** are not covered by the above: each one has its own licence and source in `landmarks.yaml`.
  The Bernabéu entry is a placeholder (a Camp Nou model) and, being a model of a real, branded building, should be
  replaced or cleared before any commercial release.

This is a reading of the licences, not legal advice; check the current terms of each provider before a release.
