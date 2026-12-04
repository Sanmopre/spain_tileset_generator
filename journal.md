# Implementation journal

This journal records where the prototype departs from the plan PDF, plus the roadblocks, dependencies and
complications hit while building it. The work was done on 2026-12-02, on one Windows 10 machine with 8 cores and 32 GB of RAM.

## 1. Environment and installed dependencies

The machine had Python 3.13, CMake 4.0, Visual Studio 2026 (MSVC 14.50) and OSGeo4W (GDAL 3.10 CLI, unused).
It had **no** Docker, PostgreSQL/PostGIS, osmium, osm2pgsql or Node.js.

| what | how | notes |
|---|---|---|
| Python venv `.venv` (Python **3.13.4**) | `python -m venv` + pip | typer, httpx, tenacity, rasterio 1.5.2 (bundles GDAL 3.12.2), pyogrio 0.13 (bundles GDAL 3.12.4, with the OSM and GPKG drivers), pyproj 3.8, shapely 2, numpy, pyyaml, pytest, jsonschema |
| C++ dependencies | vcpkg **bundled with VS 2026** (manifest mode, baseline `d7174ea7`) | gdal 3.12.4 `[core,jpeg,png,sqlite3,zstd,lerc]`, cli11, nlohmann-json, earcut-hpp, gtest. The first build took 16 min. |
| Ninja | the copy shipped with VS (via `vcvars64`) | `spain-tiler/build.cmd` wraps vcvars + presets |
| Node.js **v26.14.0** LTS | `winget install OpenJS.NodeJS.LTS` | only for 3d-tiles-validator |
| 3d-tiles-validator | `tools/` via `npm install --ignore-scripts` then `npm rebuild sharp` | see roadblock R6 |
| Google Chrome (already installed) | headless `--screenshot` with SwiftShader | visual checks of the CesiumJS viewer |

**Roadblock R0:** cloning a standalone vcpkg to `C:\vcpkg` was blocked by the session's permission policy,
because it is outside the project. I used the vcpkg that ships with Visual Studio instead, in manifest mode,
with `vcpkg-configuration.json` pinning the registry baseline. Its output goes to `spain-tiler/vcpkg_installed/` (git-ignored).

## 2. Decisions that differ from the plan

### Architecture and contract
1. **The workspace database is a GeoPackage, not PostGIS** (`ws/<name>/db/ws_<name>.gpkg`). There is no Docker or
   PostgreSQL here, and installing them means admin installers plus StackBuilder for PostGIS. The layer
   names and fields mirror the planned schema (`osm_*`, `landcover`, buildings with `ground_min/max/mean`); see
   [contract/workspace.md](contract/workspace.md). Consequences:
   * the tiler reads it through GDAL/OGR, so **libpqxx and psycopg are not used**;
   * a GeoPackage is a single file, so the workspace stays copyable;
   * moving to PostGIS later means swapping the writer in `build/osm.py`, `build/landcover.py` and `build/heights.py`
     and the OGR open string in the tiler (`PG:` connection strings work with the same OGR code).
2. **No Docker Compose.** Docker isn't installed, so I couldn't build or test `db/fetch/tiler` images, and I didn't
   ship untested files. Docker Compose is still to do.
3. **classes.json**: `spain-fetch` writes a JSON mirror of `classes.yaml` into the workspace, so the C++ tiler needs no
   YAML library. `classes.yaml` stays the source of truth.
4. **Python 3.13** instead of 3.12 (the installed interpreter). Nothing depends on 3.13-only features; `requires-python >= 3.12`.

### spain-fetch
5. **The MDT05 coverage format is `f=COG`, not `f=GTiff`.** The API answers `Invalid format: GTiff`; the collection's
   links list `f=COG` and `f=json`. Subset syntax `subset=x(a:b),y(c:d)` works as planned (axis names `E`/`N` are rejected).
6. **MDT05 chunks are tagged EPSG:3042** (ETRS89 / UTM 30N with northing-first axis order), not 25830. Same
   projection and coordinates, so validation accepts both. They are also **501×501 px on a grid offset by about 0.6 m**
   (origin 424999.399, 4510000.07), so the planned `gdalbuildvrt` mosaic would mis-register by a fraction of a cell. Instead each chunk is
   **resampled bilinearly onto the workspace 5 m grid** (rasterio `reproject`). Nodata is −32767 in the source and −9999 in `norm/`.
7. **GDAL CLI tools are replaced by rasterio equivalents**: `reproject` stands in for gdalbuildvrt/gdalwarp,
   `rasterio.fill.fillnodata` for gdal_fillnodata, and the GDAL COG driver builds overviews instead of gdaladdo. The ortho mosaic
   uses a hand-written VRT (`build/rasters.py`), streamed into the COG. This avoids depending on a second GDAL install
   (OSGeo4W) with its own environment variables.
8. **Geoid → ellipsoid**: the EGM08-REDNAP grid (`es_ign_egm08-rednap.tif`) is downloaded once from cdn.proj.org into
   `raw/geoid/` and bilinearly reprojected onto the DEM grid; `h_ell = H + N`. As an independent check, the same
   grid is applied through a PROJ `vgridshift` pipeline at the AOI centre. **Difference: −0.4 mm.** N = 52.16 to 53.05 m.
   The source datum (EPSG:5782, Alicante/REDNAP) comes from IGN documentation; I did not parse it from the CSW metadata.
9. **OSM: there is no osmium or osm2pgsql.** The Geofabrik index (`index-v1.json`) picks the smallest region whose polygon contains the
   buffered AOI (here `madrid`, 86 MB). The region `.osm.pbf` is kept in `raw/osm/`. In `build`, the
   **GDAL OSM driver** (via pyogrio) reads it with a bbox filter. **Whole features that intersect the buffered AOI**
   are kept, like `osmium extract -p`; they are not clipped. So `raw/osm/aoi.osm.pbf` does not exist. The once-a-day rule is enforced by file
   age plus a `Last-Modified` check.
10. **PNOA**: `GetMap` at 0.5 m, with 2500 px requests (2×2 per 2.5 km chunk) under the 4096 px limit that
    GetCapabilities reports. **Roadblock:** some 2500 px requests over the town returned **HTTP 502/504 repeatedly**, even
    with 6 retries and exponential backoff. I added an **adaptive fallback**: after 3 failed attempts a request is split into
    2×2 smaller ones, recursively, down to about 600 px. The **flight date** comes from `GetFeatureInfo` on `OI.MosaicElement`
    (JSON: `Fecha: 2023-07`, `Resolucion: 0.25`), is recorded per chunk, and is retried on cached chunks that lack it.
11. **SIOSE AR source**: the WFS that works is `https://servicios.idee.es/wfs-inspire/ocupacion-suelo`, type
    `lcv:LandCoverUnit` (INSPIRE). It carries CODIIGE codes (`xlink:href=.../CODIIGEValue/312`) and observation date
    2016. GDAL cannot flatten the nested INSPIRE GML (class plus mosaic percentages), so it is parsed with ElementTree
    into `raw/siose/<chunk>.gpkg`. Paging uses `STARTINDEX`, 1000 features per page. Polygons crossing chunk edges are
    de-duplicated by INSPIRE `localId` during fusion.
12. **CODIIGE → class mapping uses longest-prefix rules** in `classes.yaml`. **Roadblock:** the IDEE code-list registry
    (`registro.idee.es`) could not be reached, so code meanings come from the CODIIGE hierarchy
    (1 artificial, 2 agricultural, 3 forest/natural, 4 wetlands, 5 water). I checked them against ESA WorldCover over the test AOI.
    This **changed two mappings**: `24x` (67 % WorldCover grassland) and `26x` (51 % grass, 35 % tree: wooded pasture,
    dehesa) now map to **grass**, not cropland. Cropland had come out at 28 km² in a pasture landscape, and is now 0.26 km².
    The exact SIOSE AR data model is still to be checked, as the plan's open question says.
13. **Land-cover rasterization runs per chunk** (2.5 km at 1 m with a 1 px margin), so memory stays flat at province
    scale. The **3×3 majority filter** replaces a pixel only when another class strictly outnumbers it, and never when there is
    water anywhere in its window. Water edges stay exact.
14. Missing numeric OSM values are stored as **NaN rather than NULL** (pyogrio behaviour); the contract says readers
    treat both as missing.
15. The cache is **per workspace**. Re-running `init` with a bigger AOI on the same workspace reuses every existing chunk, and chunk ids
    are global. But two *different* workspaces do not share downloaded files yet (a shared `--cache` dir is easy to add).

### spain-tiler
16. **Root level** is the deepest level at which the buffered AOI is covered by at most 4 tiles, rather than the single
    smallest covering tile. A small AOI that straddles a tile edge would otherwise get a root many levels too coarse.
    For the test AOI that is level 12, with 4 roots. Each level-12 subtree is an **external tileset**
    (`terrain/sub/12_x_y.json`); the level-12 tile itself is referenced through that file.
17. **Geometry per level**: a 257×257 grid up to level 14. Levels 15 to 17 sample the DEM at 129/65/33 points, the same spacing as
    level 14, which is equivalent to subdividing and clipping the level-14 mesh. RTIN max error is
    `0.5 m × 2^(14−z)` (8 m at level 10, 0.5 m at level 14+). **geometricError** = max(mesh error, texel size) so that
    imagery-only levels still refine; leaves are 0. Skirt depth = clamp(2·err + 5, 5, 20) m.
18. **DEM holes** (outside data): samples are set 10 km below the lowest valid sample. RTIN therefore refines right up to the data
    border, and every triangle touching a hole is dropped. Tiles with no valid sample are not written.
19. **Edge sharing**: heights come from `GDALWarp` into a MEM dataset whose pixel centres sit exactly on the tile edges, with
    `-et 0` (exact transformer). Neighbours at the same level sample identical points with identical overviews.
20. **Textures are encoded with GDAL's JPEG and PNG drivers** into `/vsimem/`. These are backed by vcpkg libjpeg-turbo and libpng, instead of calling
    the libjpeg-turbo API directly.
21. **glTF writer**: a small in-house GLB writer on nlohmann/json (`src/gltf.cpp`) instead of fastgltf/tinygltf. It needs
    full control of `EXT_mesh_features` / `EXT_structural_metadata` buffer views (8-byte alignment, string offsets,
    boolean bitstreams). meshoptimizer is not used.
22. **Opt-in flags `--implicit`, `--ktx2`, `--meshopt` exist but are not implemented** (they print a warning). They are M7
    items. `--unlit` (KHR_materials_unlit) and `--no-metadata` are implemented.
23. **Terrain metadata**: the feature ID set is labelled `landcover`. **Roadblock found with the viewer:** CesiumJS exposes a
    labelled feature ID set in custom shaders *only* as `fsInput.featureIds.landcover`; `featureId_0` doesn't exist.
    The shader failed silently and the terrain disappeared in class mode. The viewer now uses the label.
    For loaders without extensions, the class texture index is also in `material.extras.landcover_class_texture`.
24. **Buildings: native writer from the start, with no pg2b3dm** (it needs PostGIS). Differences from the plan:
    * Refinement is **REPLACE** from the level-13 boxes to the level-15 detail (the plan says ADD). With ADD, large buildings would be drawn
      twice, once as a box and once in full detail.
    * "Boxes" are the minimum-area oriented rectangle of the footprint.
    * Base = `ground_min − 1 m`, sunk to absorb the terrain mesh's 0.5 m error. Roof = `max(ground_mean + height, ground_max + 1)`, so buildings
      on slopes are not shorter than their tag on the uphill side.
    * Colour is per vertex (`COLOR_0`) by `building=*` type.
    * Metadata: `osm_id, building, name, height, levels (noData −1), ground_height`. **Roadblock:** a string column whose
      values are all empty needs a zero-length buffer view, which glTF forbids. One byte of padding then fails the
      metadata length check instead, so all-empty optional columns are left out of the table.
    * **Roadblock:** the vcpkg GDAL has no GEOS, so `OGRGeometry::Centroid()` failed and put every building in tile 0/0.
      The area-weighted centroid is now computed in-house.
25. **Trees**: Bridson Poisson-disc sampling in EPSG:25830 per level-15 tile. A point is kept with probability
    `density(class)/generated density`, which hits `tree_density_per_ha` from `classes.yaml`. Forest is 50/50 conifer/broadleaf, and
    shrub land is 85 % shrub models (Mapa Forestal species is v2). There are 3 procedural low-poly models. Instances use
    `EXT_mesh_gpu_instancing` with a node matrix for the tile's ENU frame (local x east, y up, z south), so trees stand along the
    local vertical. Grouping nodes at level 13 have no content, and refinement is ADD.
26. **Viewer**: CesiumJS 1.120 is loaded from jsDelivr. Only the *viewer page* uses the network; the tileset has no
    network references (checked: the only URL in any JSON is the OSM copyright link in the attribution text). Opening it from
    disk needs an HTTP server (`python -m http.server`), because browsers block `fetch` on `file://`. There's no base imagery and no
    ion token. The terrain is unlit by default, since the orthos already contain shadows (a "lit" toggle answers the plan's open question).
    URL parameters `?lon&lat&h&heading&pitch&classes=1` support scripted screenshots.
27. **Water layer** (not in the plan; added so engines can render water with their own material, see [water.md](water.md)):
    * Sources: OSM water polygons (`osm_land`, group water) as standing water, and OSM waterways (`river`, `canal` by
      default; `--waterways` adds `stream` and others) buffered to their width as flowing water. SIOSE water is not used:
      it covers the same reservoir and has no names or ids.
    * Level: the median orthometric DEM height inside the polygon. MDT05 is hydro-flattened over water (Santillana:
      median 944.50 m, 5th to 95th percentile spread 0.26 m), so this is the water level at LiDAR time. The surface is level in
      orthometric heights and converted per vertex with N = DEM_ellipsoidal − DEM_orthometric. The geoid tilts about
      0.1 m/km here, so one ellipsoidal height would leave a 0.5 m step across the reservoir.
    * The surface sits 0.3 m above the level (`--surface-offset`); otherwise it z-fights the flat terrain under it.
      Banks inside the polygon that rise above the level hide it, so the shoreline comes from the terrain.
    * Rivers: cross-sections every 10 m. Each takes the lowest DEM height across its width and is never higher than the
      section upstream. Sections without DEM data and sections inside standing water are dropped.
    * Tiling without polygon clipping (GDAL here has no GEOS): earcut, then longest-edge bisection to 60 m edges, then each
      triangle goes to the level-15 tile that holds its centroid. Triangles outside the buffered AOI are dropped, because
      OSM rivers run past the workspace.
    * No bathymetry: the terrain under water is the water surface, so depth-based effects (shore fade, depth colour)
      do not work. water.md says so.
    * Root `tileset.json`: each layer is a 3D Tiles 1.1 group (`name`, `material`, `is_water`). `water/tileset.json`
      carries tileset metadata (class `water_layer`).
28. **View distances are tuned for a screen-space error of 16**, the cesium-native default that Godot, Unreal and Unity use.
    A client refines a tile at a distance of about `geometricError × screen height / (2·tan(vFOV/2)·SSE)`: about 29 × error at
    720 px with a 75° FOV, about 44 × at 1080 px. The first values made everything appear only close up in Godot:
    * **Terrain**: the imagery error was one texel, so tiles stayed until a texel covered 16 screen pixels (level 13 at
      560 m, sharpest at 35 m). It is now 16 texels (`--texel-error`), about one texel per pixel: level 13 from about 9 km,
      sharpest from about 560 m. Mesh error is unchanged and smaller, so it no longer decides.
    * **Buildings**: every footprint gets a box at level 13 (`--box-min-area 0`; it was 500 m², so small buildings
      vanished past 1.2 km). Boxes are replaced by footprints within about 3 km (`--detail-error 100`, was 40).
    * **Trees**: there is no tree model coarser than an instance, so distance LOD is density. Refinement is ADD with a random share
      of the trees per level: level 11 holds 1/16 (drawn to about 20 km, root error 700), level 13 another 3/16 (from about 7 km,
      error 240), and the level-15 tiles the rest (from about 2.5 km, error 85). Close up every level is drawn, so density
      and the total of 257,971 instances are unchanged and no tree is drawn twice. Before, there were no trees past 1.8 km.
    * The CesiumJS viewer now uses SSE 16 for the terrain as well (it was 8).
    Checked in Godot 4.7.2 at the default SSE of 16: sharp imagery at 1.8 km altitude, and trees to the far forests about 8 km away.
    The worst view had about 200 tiles at 60 fps (vsync).

29. **Tree models from assets** (`assets/trees`, imported by `tools/import_tree_assets.py`):
    * Source: Quaternius *Stylized Nature MegaKit* (Standard), **CC0**. Kept: 3 pines (conifer), 3 common trees (broadleaf),
      1 bush (shrub), 900 to 4,066 triangles each. Kenney's packs need a scripted download and Poly Haven's trees are 0.3 to 17 M
      triangles, so neither was used.
    * The importer keeps POSITION, NORMAL, TEXCOORD_0 and COLOR_0 (baked bark AO, clamped to 0..1, normalized bytes) plus indices, as
      one raw `.bin` per model. It shrinks the textures from 2048 px to 512 px (leaves) and 256 px (bark, JPEG), drops the normal maps,
      recolours the pack's red bush leaves to olive green, and darkens the broadleaf green. It measures each model (height, crown, trunk,
      average colours) into `trees.json`. The 7 models and 4 textures total 1.6 MB.
    * The tileset copies them once to `trees/assets/`. The level-17 tiles reference them by **relative external URI**
      (`../../assets/models/Pine_2.bin`, `../../assets/textures/leaves_pine.png`), so a tile holds only instance transforms. This
      was verified in both the validator and Godot (cesium-native resolves external buffers and images).
    * LOD switched from ADD to **REPLACE** (improvements.md §2.1, option 1): level 11 holds 1/16 of the trees, level 13 1/4, and
      level 15 all of them, all as low-poly proxies (a cone or ellipsoid with the model's size and average colours). Level 17 holds
      all of them as textured models, from about 350 m (`--asset-error 12`). The subsets are nested, so trees don't jump when tiles
      switch. Instance scale comes from a per-group real height range (pines 11 to 20 m, broadleaf 6 to 12 m, shrubs 0.7 to 1.8 m)
      or the OSM `height`.
    * Without `assets/trees/trees.json`, or with `--no-instancing`, the old procedural models are used.
    * Godot 4.7.2: forest views at 60 fps (vsync), with about 200 tiles. Known Godot-side issues are in `godot project changes.md` §6.

30. **Building textures** (`assets/textures`, written by `tools/import_textures.py`; improvements.md §3.1):
    * Source: ambientCG, **CC0**: Plaster002, Bricks051 (exposed brick), Bricks075A (granite rubble), CorrugatedSteel005,
      RoofingTiles014B and Concrete034, 1K JPG. The zips are cached in `.cache/ambientcg` (git-ignored). ambientCG's own
      *Facade* sets are office towers, so the facades are composed: wall material plus drawn windows (reveal shadow, frame,
      glass with a reflection, roller blinds or open shutters, sill, granite lintels, floor slabs). The Godot loader reads base
      colour only, so each material's normal map and AO are baked into the colour.
    * 7 facades (8 × 6 m or 7 × 6 m repeats of 2 bays × 2 floors; plain 4 × 4 m variants without windows) and 3 roofs (4 × 4 m),
      96 px/m, 570 KB in total. `textures.json` holds the sets, their real sizes, average colours and the selection rules.
      First matching rule wins: by OSM `building=*`, then footprint area (≥1,500 m² industrial, ≥600 m² apartments), then village
      houses (whitewash ×2, cream, granite). The pick is a hash of `osm_id`. Buildings under 3.5 m get the plain variant.
    * UVs in texture repeats: walls `u` along each wall, snapped to whole window bays so windows stay centred, restarting at
      every corner. `v` is measured from the building's mean ground height, so windows sit at the same height on every wall. Roofs are
      planar, along the long side of the minimum-area rectangle. One primitive per texture set, with sampler REPEAT. The images are
      copied once to `buildings/assets/` and referenced by relative URI, as with the trees. COLOR_0 adds a ±6 % brightness
      variation per building.
    * Distant boxes (level 13) stay untextured, in each set's average colour, so the switch at about 3 km doesn't jump. The
      metadata gains `facade` and `roof`.
    * There are no ground-floor shops or doors: the same texture repeats from the ground up.
31. **Pitched roofs** (improvements.md §3.2, without CGAL):
    * The roof is the **lower envelope of planes** rising inwards from the sides of the footprint's minimum-area rectangle at the
      roof set's pitch: 4 planes for hipped, the 2 long sides for gabled, 1 for skillion. For a rectangle this is the exact hipped or
      gabled roof. For other footprints it is that roof cut by the footprint, so L-shapes get one ridge, not a straight
      skeleton. Footprints whose area is under 60 % of their rectangle (`min_rectangularity`) keep a flat roof.
    * Meshing: earcut the footprint (holes included), then clip each triangle into the roof faces with Sutherland-Hodgman, since
      the triangles and each face's region are both convex. Every piece is planar, with a flat normal. Walls are split where the face
      above them changes, so their tops follow the roof, which also closes the gable ends. Roof UVs run along each face's eave
      and up the slope.
    * Shapes and pitch come from `textures.json` per roof set: clay `hipped, gabled, gabled` at 24° with ridges at most 5 m
      above the eaves (wider buildings get a lower pitch); metal `gabled` at 10°; concrete flat. OSM `roof:shape` overrides
      this when tagged (none in the test AOI). The pick is a hash of `osm_id`. The building height (OSM or levels × 3 + 1) is the eave
      height, and the roof sits on top. Bounding volumes include the ridge.
    * Distant boxes get the same roof on their rectangle. Metadata gains `roof_shape` (the shape built).
    * Result in the test AOI: 208 gabled, 99 hipped, 51 flat. The buildings layer grew from 1.8 MB to 3.3 MB (roof vertices are not
      shared, so each face has its own normal).

32. **Road layer** (`spain-tiler roads`, `roads/tileset.json`, layer group `roads` with material `road`):
    * Input: `osm_roads`, which now also keeps `bridge`, `tunnel`, `layer` and `oneway` (`spain-fetch build --steps osm`). The
      land-cover raster leaves tunnels out. The test AOI has 18 bridges and no tunnels. Tunnels are not drawn.
    * Geometry: each way is densified to 4 m stations with miter normals at bends. Surface heights come from the ellipsoidal DEM
      at 3 points across the road (5 when wider than 8 m), plus 0.25 m and 0.04 m × rank (track 0 ... motorway 7), so major roads
      win where ribbons overlap at junctions. Round caps close every end, so junctions have no gaps. Normals come from the surface
      slope. Bridges ignore the DEM: the deck runs straight between the heights at its two ends, with concrete sides and an underside
      1.2 m deep. `DemCache` moved from water.cpp to workspace.hpp, shared.
    * Look: four surfaces from ambientCG (CC0): Asphalt024A, PavingStones070 setts, Ground054 granitic sand, Concrete034. They
      are picked by OSM `surface=*`, then `highway=*` (`road_rules` in textures.json). UVs are in metres. Painted lines are
      geometry, not texture: 15 cm edge lines inset 0.3 m, and a 3.5 m on / 9 m off dashed centre line (not on one-way roads), on
      `secondary`, `tertiary` and higher. Links get edge lines only. Lines stop 5 m short of way ends to keep junctions clean.
      `import_building_textures.py` was renamed `tools/import_textures.py`.
    * Tiles: triangles go to level-16 tiles by centroid, inside the buffered AOI. Every content tile has a contentless parent with
      error 40. cesium-native treats a contentless tile whose error is below its parent's as a **hole** (see R14), so nothing is drawn or
      loaded until the camera is within about 1.2 km of that tile. Further out, the terrain imagery shows the roads. The root's error
      is the area diagonal, like the water layer.
    * Metadata per way: osm_id, highway, name, surface (OSM), surface_type (texture set), width, lanes, layer, bridge, oneway.
    * Known limits: ribbons are draped, not cut into the terrain. Where the terrain mesh is above the DEM by more than the 0.25 m
      lift (coarser terrain tiles at the edge of the 1.2 km range), the road can dip under the terrain. Junctions are overlaps, not
      merged polygons. Sharp bends can fold the inner side.

33. **Street furniture layer** (`spain-tiler furniture`, `furniture/tileset.json`, layer group `furniture`):
    * Input: OSM nodes with a street furniture tag (list `FURNITURE` in `build/osm.py`: street lamps, traffic signs,
      bus stops, benches, bins, recycling, fountains, post boxes, gates, bollards, poles, cabinets, ...) are kept in the
      new workspace layer `osm_street_furniture` with all their tags as JSON. 290 nodes in the test AOI.
    * Models: `assets/furniture` from `tools/import_furniture.py`. Poly Haven (CC0) street lamp, picnic table and utility
      cabinet (base colour only, 512 px, scaled to real size); the rest are simple procedural models in Spanish style
      (R-1 / R-2 signs drawn with Pillow, Correos post box, igloo and 1.5 m street containers, granite fountains,
      tubular farm gate, ...). `furniture.json` maps OSM kind + tag conditions to a model and a placement mode; a
      rule with no model drops the node on purpose (`amenity=shelter` + `shelter_type=rock_shelter`: the 19 shelters in
      La Pedriza are boulder overhangs, not buildings).
    * Placement: `free` (OSM `direction` or a hashed yaw), `face_road` (front to the nearest road, pushed off the
      carriageway), `road_edge` (signs on the right of the traffic they are for: `direction=forward/backward`, oneway,
      else the traffic driving to the nearer end of the way, i.e. into the junction), `across_road` (gates stretched to
      the road width, lift gate post at the side). Heights from the DEM, or from the straight bridge deck.
    * Tiles: level-16 content tiles under contentless parents with error 20 (loaded within ~600 m), like roads.
      Instances use `EXT_mesh_gpu_instancing`; per-object metadata (osm_id, kind, model, placement, name, tags) uses
      `EXT_instance_features` + `EXT_structural_metadata`. Models are stored once in `furniture/assets/`.
    * Zebra crossings (`highway=crossing` with markings, 57 of 81) are road paint, so the roads layer draws them:
      0.5 m bars, 4 m long, on the highest-ranked way through the node.

34. **Textured trees off by default.** In Godot the textured level-17 trees made the frame rate drop, because the loader
    flattens `EXT_mesh_gpu_instancing`. `spain-tiler trees` now writes only the low-poly proxies (still matched to the
    asset models' shapes, sizes and colours); `--textured` brings the textured level back. Trees layer 49 MB -> 17 MB.

35. **Low-resolution profile for large background areas.** `spain-fetch init --profile lowres` (or
    `run_pipeline.ps1 -LowRes`) records in the manifest what the workspace is for: MDT25 instead of MDT05 (same IGN
    API, collection `..._25830_25_PB`, 13 KB per chunk), PNOA at 4 m (one 625 px GetMap per chunk), land cover from
    ESA WorldCover alone at 10 m, and no OSM or SIOSE (SIOSE alone would be ~10 h for 100 x 100 km). `fetch`, `build`
    and `status` read the source and step lists from the manifest; `--pnoa-res`, `--dem-res` and `--landcover-res`
    override the profile. The tiler makes terrain only, with `--leaf-level 14` (~4 m texels) and `--geom-level 12`
    (~19 m grid, close to the 25 m DEM) and `--mesh-error 2`: with the default 0.5 m tolerance the Madrid terrain had
    88 M triangles (2.2 GB) of detail the 25 m DEM does not hold; 2 m gives 23 M (805 MB). Full workspaces are unchanged: without these keys the defaults are the old
    values.

36. **Areas of different resolution side by side: masks and a world root.** Two terrains in the same place fight
    (the 25 m and 5 m DEMs differ by metres) and blend 4 m and 0.5 m imagery. `spain-tiler terrain` takes
    `--exclude <polygon>` (repeatable) and `--clip <polygon>`, where a polygon is a GeoJSON file or a workspace
    (its buffered AOI). Tiles no mask edge comes near are kept or skipped whole; the others have each triangle
    split along the mask edges' lines (convex pieces, heights interpolated linearly, so the surface does not move)
    and the pieces kept by their centroid. A full run clips its terrain to its own buffered AOI, a low-resolution
    run excludes the same polygons, so the seam is the same line on both sides, at every level. Skirts now hang under
    every open edge on the tile border or on a mask edge (5-20 m), which hides the height step between the two
    DEMs. `spain-tiler world --out tiles/world --tileset <area> ...` writes one root tileset.json that references
    each area's tileset.json as an external tileset, so a client loads every area through one URL; each area is
    still built and rebuilt on its own.

37. **The sea, from the OSM coastline.** OSM has no sea polygons: the sea is the right-hand side of the
    `natural=coastline` ways, and the water layer only had OSM water polygons (rivers, estuaries, reservoirs), so the
    sea was bare terrain, and the PNOA WMS answers pure white where it has no imagery, which left white strips along
    the coastal chunks. A new source `coastline` fetches only those ways from the Overpass API (tens of KB; it works
    for low-resolution workspaces, which download no OSM extract, and across the border, where no single Geofabrik
    region fits). The build step `sea` nodes them with the workspace's extent border and keeps the faces on the
    water side of the coastline segments that bound them (`norm/sea.gpkg`). Then:
    * `dem`: the DEM under the sea goes to -5 m (`SEA_FLOOR_M`), below the water surface;
    * `ortho`: white "no coverage" pixels over the sea (grown by 15 m) are repainted dark blue in copies of the
      coastal chunks (`norm/pnoa_sea/`); the raw chunks stay as downloaded;
    * `landcover`: the sea is class water;
    * `spain-tiler water`: the sea is a standing body at 0 m orthometric, with heights from the geoid grid itself
      (no DEM over the open sea), 500 m triangles and level-11 content tiles (a 100 x 100 km sea is 59 tiles
      instead of 9,589). Water takes the terrain's `--clip` / `--exclude` and cuts standing water and the sea
      exactly along them, so a background's sea continues a detailed area's sea without overlap. Low-resolution runs
      now make a water layer too (the sea only).
    Godot gives the sea the water shader like any water tile (`water_type` in the tile metadata).

38. **Tree billboards, and models only close up.** Measured in Godot at the Huelva 50 km start view (1920 x 1080,
    RTX 2080 Ti): 54 M triangles a frame, 96% of them trees, about 920,000 low-poly models (~110 triangles each) out
    to 38 km, 25–30 ms of GPU. The level errors had been chosen for a 720 px screen; at 1080 px every distance is
    1.5 x longer, and the thinned coarse levels still drew full models where a tree is under a pixel. Now the
    coarse levels are billboards: two crossed vertical quads and a horizontal one, each with both windings
    (12 triangles, upward normals so they are lit like the canopy whatever the culling convention), textured from
    an RGBA atlas the tiler draws from each model's crown shape, size and colours (`trees/billboards.png`, shared by
    URI). Levels: 11 (1/16, to ~12 km), 13 (1/4, to ~6 km), 14 (all, to ~2 km) as billboards, and 15 (all) as the
    models within ~800 m; thinned billboards are scaled by (1/share)^0.2 so the far forest keeps its cover; they carry
    no rotation (24 bytes an instance). Transparent atlas pixels hold the leaf colour, otherwise mipmapping darkens
    the far trees. Same view: 8.9 M triangles, 8–10 ms. The tree layer grows from 1.1 to 1.4 GB (level 14 repeats
    every tree). `--lod-errors` and `--root-error` move the distances; `--no-billboards` restores the models.

39. **Airports** (`spain-fetch build --steps airport`, `spain-tiler airport`, layer group `airport`). The 0.5 m
    PNOA shows the runway markings blurred, with tyre marks and parked aircraft baked in. Sources considered:
    OSM `aeroway=*` (geometry, already in the extract; at Barajas: 4 runways with displaced thresholds and
    stopways, 756 taxiway ways, 422 stand lead-in lines, 8 threshold nodes, 293 holding positions and 4,154 mapped
    lights), the AIP (survey-grade thresholds; PDF), OurAirports (runway ends), the X-Plane Scenery Gateway (painted
    lines, but GPL-family licence) and higher-resolution PNOA over the airport (blurs close up). Chosen: OSM geometry
    with the markings drawn from the ICAO Annex 14 rules, which fix almost all of them from the width, the threshold
    and the landing distance (`airport_layout.hpp`, unit-tested).
    * `osm` step: three new tables (`osm_aeroways`, `osm_aeroway_areas`, `osm_aeroway_points`, see the contract);
      land cover paints runways, taxiways and aprons as class road, so no trees grow on them.
    * `airport` build step (after `osm`): grades the DEM under the pavement. MDT05 has decimetres of noise, and a
      60 m runway draped on it waves. Runways and taxiways get a centreline profile smoothed along the way (Gaussian,
      150 m and 15 m) and the same height across; aprons the DEM smoothed in 2D (25 m). Blended back over a margin,
      and never moving the ground by more than 2 m, so taxiway ramps, bridges in the DEM and road cuttings past a
      runway end keep their shape (unclamped, the grading moved one runway end by 10.7 m). Both DEMs are rewritten,
      so the terrain, the airport layer and building ground heights agree. Barajas: 9.9 km² changed, mean 0.25 m.
      A rebuilt `dem` re-runs `airport` when the workspace had it.
    * `spain-tiler airport`: the runway, displaced-threshold and stopway ways are chained end to end; thresholds
      from `aeroway=threshold`, designators from `ref` matched to the ends by heading. Markings: threshold stripes
      (16 on 60 m), designation (letter nearer the threshold), centreline 30/20 m, aiming point at 400 m, touchdown
      zone pairs (pattern A, none within 50 m of the aiming point), side stripes, displaced-threshold arrows and bar,
      yellow stopway chevrons. Taxiways: textured ribbons with round caps, yellow centrelines cut at runway edges,
      holding positions (pattern A at runway holds, B at ILS holds, a dashed line elsewhere) and red mandatory
      signs with both designators (stroke font) beside runway holds; stand lead-in lines; lights as small emissive
      fixtures (flush on pavement, on stalks or posts beside it), PAPI boxes, windsocks. Surfaces sit 0.40 (taxiway)
      / 0.45 (apron) / 0.50 (runway) / 0.55 m (paint) above the graded DEM, above the terrain mesh's 0.5 m error on
      smooth ground and each over the one it should cover, with sloped skirts to the ground along free edges.
      Tiles: pavement and runway markings in level-14 tiles under a contentless parent (error 300: ~9 km at 720 px);
      lines, holds, signs and lights in level-16 children (ADD, within ~1 km).
    * Not done: taxiway fillets at junctions (round caps only), runway shoulders, stand numbers, taxiway edge
      markings, approach-light bars between the mapped lights, and AIP threshold elevations (the graded DEM is used).

## 3. Roadblocks and complications (chronological)

| # | problem | resolution |
|---|---|---|
| R0 | vcpkg clone outside the project blocked by permissions | used VS-bundled vcpkg (manifest mode) |
| R1 | `f=GTiff` rejected by API-Coverages | `f=COG` |
| R2 | MDT chunks in EPSG:3042, offset grid, 501 px | accept 3042; bilinear resample onto the workspace grid |
| R3 | PNOA WMS 502/504 on some 2500 px requests | adaptive 2×2 split after 3 attempts |
| R4 | CODIIGE registry unreachable, so code meanings uncertain | prefix map, cross-tab with WorldCover, two codes remapped |
| R5 | circular import in the fetchers package; pyogrio's `write` lives in `pyogrio.raw` | fixed module layout |
| R6 | `npm install 3d-tiles-validator` fails: `better-sqlite3` has no prebuilt binary for Node 26, and node-gyp is not set up for VS 2026 | `--ignore-scripts` (sqlite is only used for packaged tilesets), then `npm rebuild sharp` for the image checks |
| R7 | GDAL without GEOS: `Centroid()` fails | own centroid |
| R8 | validator: zero-length buffer view for an all-empty `name` column | omit all-empty optional string columns |
| R9 | CesiumJS custom shader: `featureId_0` undefined for a labelled set | use `featureIds.landcover` |
| R10 | CMake 4.0 has no generator for Visual Studio 2026 | Ninja inside `vcvars64` (`build.cmd`) |
| R11 | SIOSE vintages counted again on every re-run | per-file years in the manifest, aggregated |
| R12 | stale glbs from an earlier run stayed in the layer folders (not referenced, but shipped) | each tiler layer command deletes its own folder first |
| R13 | GDAL's OSM driver gives relation ids in `osm_id` and closed-way ids in `osm_way_id` (ambiguous numbers) | ids are stored prefixed by type: `n…`, `w…`, `r…` |
| R14 | Terrain invisible in Godot (cesium-native) although fine in CesiumJS. cesium-native treats a **contentless** tile whose `geometricError` is below its nearest non-external ancestor's as "render nothing here at this LOD" (`TilesetContentManager::updateContentLoadedState`). The terrain root (no content, 38 m) sat under the assembled root (2000 m), so beyond about 1 km the whole terrain rendered as a hole. CesiumJS always traverses such tiles | the terrain root's error is now `max(2 × level-12 error, horizontal diagonal of the area)` (12.3 km here). assemble takes the largest layer error, so the terrain root is never below its parent. Buildings (1000 m) and trees (500 m, 60 m groups) keep the rule on purpose: they drop out with distance |
| R15 | Huelva 50 km: the PNOA fetch started all 477 chunk jobs at once; each holds its image until complete, so memory reached 15 GB (36 GB needed) and no chunk was saved before the end | `run_all` runs at most `MAX_JOBS` (6) chunk jobs at a time; chunks are saved as they finish. The manifest itself was still written only at the end of each source, so an interrupted source lost its records: `record_file` now saves it at most every 10 s |
| R16 | PNOA 502 / 500 on 625 px requests (low-res profile, busy areas around Madrid): the 2x2 fallback only handled even sizes and gave up | the split takes rectangular parts (312 / 313 px); the threshold for splitting is now 256 px |

## 4. Milestone status (test AOI: Manzanares el Real, 5 × 5 km + 1 km buffer)

| milestone | status |
|---|---|
| M0 skeleton | **done**, except Docker Compose (no Docker). `init` writes the buffered AOI and 12 chunks; manifest JSON Schema in `contract/` |
| M1 fetch everything | **done.** All 6 sources, cache and retries. A second run makes 0 requests; deleting one MDT and one SIOSE chunk re-downloads exactly those 2 files |
| M2 normalize | **done, partly verified.** DEM mosaic, geoid correction (PROJ cross-check 0.4 mm), ortho COG with overviews, OSM in the DB with ground heights. *Not done:* comparison against a published IGN geodetic vertex; no vertex dataset was fetched |
| M3 land-cover fusion | **done.** Visual overlay against the ortho checked (water, forest, roads, town and La Pedriza rock line up; the reservoir polygon is larger than the 2023 drought water line). WorldCover fallback share reported: 0 % here |
| M4 untextured terrain | **done for CesiumJS and the validator** (0 errors). No visible cracks in the screenshots. *Not checked:* Cesium World Terrain overlay (needs an ion token) and the Godot loader (not available here) |
| M5 imagery + class maps | **done in CesiumJS.** Sharp PNOA at about 80 m above ground with no visible seams, fully offline tiles, and class-colour debug shader working. *Not checked:* Unreal and Godot debug shaders |
| M6 buildings + trees | **done (native writer).** Bases are sunk 1 m below the lowest DEM point. Per-building metadata (`osm_id` such as `w255481357`, `building`, `height`…) was checked by decoding the glb property tables and passes the validator. The viewer's click handler prints `getPropertyIds()`, but clicking in a real browser was not automated |
| M7 scale and polish | **not done:** implicit tiling, KTX2, meshopt, resumable tiler, province run |
| M8 extras | not started (v2) |

Timings on the test AOI: fetch about 10 min from cold (PNOA dominates; Geofabrik 85 s), build about 60 s, terrain 47 s for
3,867 tiles on 8 threads, buildings 0.1 s, trees 1.1 s (258 k instances), validation about 35 s. Output: 199 MB, 4,061 glb files.

## 5. Known limitations and next steps

* **OSM buildings are sparse here**: 358 footprints in and around Manzanares el Real, against many more houses visible in the orthophoto.
  This is OSM coverage, not a pipeline fault. The Catastro INSPIRE Buildings WFS would be a natural v2 source.
* The tiler regenerates every tile on each run; it is not resumable yet (M7).
* Overlapping workspaces do not share downloads (decision 15).
* RTIN neighbours at the same level can simplify a shared edge differently (T-junctions). Skirts hide this, as the plan
  accepts; no crack was visible in the checks.
* Large AOIs: `spain-fetch build dem` and `heights` hold the 5 m DEM in memory (8,000 km² ≈ 1.3 GB), which is fine. The ortho and land cover
  are streamed or chunked.
* **Water at a distance**: water surfaces have no LOD, but the terrain does. Where the terrain is still coarse
  (several km away since decision 28), low banks inside a water polygon can drop below the surface, and the water shows a
  stepped edge along terrain tile borders. Up close the shoreline is clean. The reservoir polygon is larger than the 2023
  drought water line in the PNOA photo, so the water covers some exposed shore that the photo shows dry.
