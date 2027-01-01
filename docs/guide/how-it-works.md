# How it works

From the open data to the tiles: what the fetcher and the tiler do, how the tiles are arranged, coordinates.

## Overview

```mermaid
flowchart LR
    subgraph SRC["Open data sources"]
        MDT["IGN MDT05<br/>5 m elevation"]
        PNOA["IGN PNOA<br/>0.25 m orthophoto"]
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

## The fetcher (fetch-core + spain-fetch): download and normalise

```mermaid
flowchart TB
    AOI["AOI"] --> INIT["init<br/>buffer 1 km, snap to a<br/>2.5 km chunk grid in the<br/>provider's CRS (Spain: EPSG:25830)"]
    INIT --> FETCH
    subgraph FETCH["fetch (per source, per chunk, cached)"]
        direction LR
        F1["mdt"] ~~~ F2["pnoa"] ~~~ F3["osm"] ~~~ F4["siose,<br/>sigpac"] ~~~ F5["worldcover"] ~~~ F6["geoid"] ~~~ F7["catastro,<br/>parcels"] ~~~ F8["hydro, gsw,<br/>bathymetry,<br/>lidar_grids,<br/>sentinel2"]
    end
    FETCH --> RAW[("raw/<br/>one file per chunk")]
    RAW --> BUILD
    subgraph BUILD["build"]
        direction LR
        B1["dem<br/>orthometric + ellipsoidal<br/>(geoid applied, sea floor<br/>from EMODnet)"] ~~~ B2["ortho<br/>JPEG COG mosaic"] ~~~ B3["osm<br/>buildings, roads, water,<br/>trees, street furniture"] ~~~ B8["roadnet<br/>curated streets: lanes,<br/>junctions, roundabouts;<br/>XML and SUMO network"] ~~~ B9["plots<br/>swimming pools; walls, fences<br/>and gates along plot lines"] ~~~ B7["hydro<br/>OSM + IGN + satellite<br/>water fused"] ~~~ B4["landcover<br/>SIOSE + OSM + WorldCover<br/>fused to classes"] ~~~ B5["catastro<br/>Catastro + OSM buildings"] ~~~ B6["heights<br/>building ground heights"] ~~~ B10["clean_photo<br/>orthophoto without<br/>shadows and cars"]
    end
    BUILD --> NORM[("norm/*.tif<br/>db/ws_*.gpkg<br/>manifest.json")]
```

Every downloaded file is recorded in `manifest.json` with its checksum, URL and data vintage. A chunk counts as
done only when its file exists, matches the checksum and opens, so the download can be stopped and resumed at
any time:

```mermaid
sequenceDiagram
    participant U as pipeline / spain-fetch fetch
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

## Curated streets, and the network for traffic simulations

The build step `roadnet` turns the streets of the map into one network with real junctions, round roundabouts, lanes and
permitted turns, medians and islands between them. The `roads`, `structures` and `furniture` layers and the Blender districts are drawn from it, and it is
exported to `<ws>/roads/`:

* `roads.xml`: streets, lanes, junctions, turns, right of way, crossings and roundabouts, with heights. Its schema, with the
  meaning of every element, is [contract/roads.xsd](../../contract/roads.xsd).
* `sumo/network.net.xml`: the same network for [SUMO](https://eclipse.dev/sumo/), with the same lane ids and the same lines.

The vehicles of a simulation therefore drive on the lanes that are drawn. Coordinates are metres from the origin given in both
files, heights above sea level; the road surface is drawn about 0.35 m above the terrain model. For an existing workspace:
`spain-fetch build --ws <ws> --steps osm,roadnet,landcover`, then the tiler's layers again. Workspaces without the step are drawn
from the lines of the map, as before.

The source and build step `names` gather what places are called: streets with their house numbers, towns, districts, squares. The pipeline puts them
into the tileset as `names/` ([contract/names.md](../../contract/names.md)); Iris answers questions and writes labels from them. For an existing
workspace: `spain-fetch fetch --ws <ws> --only names`, `spain-fetch build --ws <ws> --steps names`, then `tools/pipeline.py --name <name> --only assemble`.

## tiler: one command per layer

```mermaid
flowchart LR
    WS[("Workspace")] --> T["terrain"] & B["buildings"] & TR["trees"] & W["water"] & R["roads"] & F["furniture"]
    T --> LT["terrain/tileset.json<br/>quadtree, REPLACE<br/>mesh + baked PNOA<br/>+ class map"]
    B --> LB["buildings/tileset.json<br/>extruded footprints,<br/>facade + roof textures"]
    WS --> CR["crops"] --> LCR["crops/tileset.json<br/>olive groves, vineyards,<br/>orchards, arable fields"]
    LCR --> A
    LCR --> Q
    WS --> CO["countryside"] --> LCO["countryside/tileset.json<br/>farmyards, bales, booms,<br/>quarries, pasture fences<br/>+ birds.json"]
    LCO --> A
    WS --> PL["places"] --> LPL["places/tileset.json<br/>cemeteries, beaches, salt pans,<br/>landfills, windmills, lifts"]
    LPL --> A
    LCO --> Q
    TR --> LTR["trees/tileset.json<br/>instanced models,<br/>nested LOD subsets"]
    W --> LW["water/tileset.json<br/>sea, lakes and rivers,<br/>material = water"]
    R --> LRO["roads/tileset.json<br/>draped ribbons, markings,<br/>zebras, bridges"]
    F --> LF["furniture/tileset.json<br/>instanced signs, lamps,<br/>bins, shelters, gates"]
    LT & LB & LTR & LW & LRO & LF --> A["assemble"]
    LT & LB & LTR & LW & LRO & LF --> Q["query/<br/>ground, buildings and trees<br/>for height and sight questions"]
    A --> ROOT["tileset.json (root)<br/>+ ATTRIBUTION.txt<br/>+ viewer/ + validation"]
```

The steps, their order and their options are listed once, in [tiler/layers.json](../../tiler/layers.json): `tools/pipeline.py`,
atlas, the tiler and the viewer all read it, so a new layer is one entry there and one command in `tiler/src/main.cpp`.

Each layer is its own tileset, so one layer can be rebuilt without touching the others. It is made in `<out>/.building/<layer>`
and takes the place of the last good one only when it is complete: a failed or stopped run leaves the tileset as it was. During
the change both take disk space. `<out>/.built/<layer>.json` notes the map data, the districts and the options it was made
from; by these `--only changed` finds what is out of date. `assemble` writes the root
`tileset.json`, which points at every layer as an external tileset and tags each one with a 3D Tiles 1.1 **group**
(`layer` class: `name`, `material`, `is_water`), so a client knows what each content is and how to shade it
(e.g. water gets the engine's water material). Every feature carries metadata (`EXT_mesh_features` /
`EXT_instance_features` + `EXT_structural_metadata`): OSM ids, building type and height, road class and surface,
furniture kind and tags, land-cover class.

## Tileset structure and level of detail

```mermaid
flowchart TB
    ROOT["root tileset.json<br/>refine ADD"] --> TER["terrain"] & BLD["buildings"] & TRE["trees"] & WAT["water"] & ROA["roads"] & FUR["furniture"]
    TER --> T12["level 12 tiles<br/>coarse mesh, ~19 m imagery"] --> T14["level 14 ..."] --> T17["level 17 tiles<br/>full mesh, ~0.6 m imagery"]
    TRE --> TR11["level 11: 1/16 of the trees,<br/>billboards"] --> TR13["level 13: 1/4, billboards"] --> TR14["level 14: all, pictures"] --> TR17["level 17, then 18: light,<br/>then full models"]
    ROA --> RP["per-tile placeholder<br/>(no content, error 40)"] --> RC["road tile, level 16"]
    FUR --> FP["per-tile placeholder<br/>(no content, error 20)"] --> FC["furniture tile, level 16"]
```

Clients refine a tile when its geometric error, projected to the screen, exceeds the screen-space error (16 by
default in cesium-native). The errors are tuned so each layer appears at a sensible distance (720 px viewport):

| layer | appears within | how |
|---|---|---|
| terrain | always; full detail near the camera | quadtree, REPLACE |
| buildings | ~3 km with textures, boxes further out (one per footprint piece, and only for pieces that fill at least 70 % of their box: courtyard blocks and L shapes get a simplified footprint instead, `--box-min-fill`, `--far-simplify`, `--no-far-footprints`); balconies, doors, gutters, chimneys, shops ~440 m at 1080 px | REPLACE; details ADD below a content tile with error 10 |
| trees | crossed pictures: 1/16 of them to ~12 km, 1/4 to ~6 km, all within ~2 km; light models within ~110 m, the full ones within ~33 m (at 1080 px). Neighbours are of a few kinds, and tiles get smaller only near the camera, which keeps the number of things to draw low | nested random subsets, REPLACE |
| crops | trees as pictures on cards: a third of them to ~5 km, all within ~1.3 km (vines and hedges from there on), models within ~200 m, the detailed ones within ~40 m; standing crops within ~400 m (at 1080 px) | nested levels, REPLACE; the fields are a tree of their own |
| water | always | surface meshes |
| roads | ~1.2 km (the orthophoto shows them further out) | contentless parent with error 40 |
| street furniture | three levels: full within ~40 m, light to ~130 m, a few faces to ~600 m | contentless parent, REPLACE |
| power lines | ~2.3 km | contentless parent with error 80 |
| warning lights of tall structures | ~20 km | coarse tiles of their own (`<layer>/lamps`), error 700 |
| walls, fences and gates of plots; swimming pools | ~1.5 km; bars, wires, leaves, ladders and sunloungers ~150 m | contentless parent with error 50, then ADD |
| airport | pavement and runway markings ~9 km; lines, signs and lights ~1 km | contentless parent with error 300, then ADD |
| district | whole city blocks made with Blender, with four levels of detail that change at about 70, 180 and 500 m: 32 m tiles near the camera, up to 100 m further out; the closest trees cast the shadows of simpler ones | quadtree, REPLACE, one origin for the whole district |

Shared resources (tree and furniture models, facade, roof and road textures) are stored once per layer under
`<layer>/assets/` and referenced by relative URI from every tile, not copied into each `.glb`.

## Coordinates and heights

All processing is in the workspace CRS (`manifest.workspace.crs`; Spain: **EPSG:25830**, ETRS89 / UTM 30N; the tiler
takes any projected CRS in metres). Tiles are written in ECEF with a local (RTC) origin per tile.
MDT05 heights are orthometric (REDNAP); `spain-fetch` adds the EGM08-REDNAP geoid undulation (about 50 m in
peninsular Spain) to get the **ellipsoidal heights** that 3D Tiles needs, and copies the geoid grid to
`norm/geoid.tif`, which the tiler uses for water levels. Godot views and camera positions in this
repository use ellipsoidal heights.
