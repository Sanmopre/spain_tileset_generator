// The plan of 2 December 2026, in the TALOS style (external/talos-style). Made with tools/make_plan_pdf.sh.
#import "/external/talos-style/pdf/talos.typ": colour, cover, panel, round, talos, weight-title

#let doc-title = "Spain Digital Twin"
#let doc-subtitle = "Source Downloader & Tileset Generator Plan"
#set document(title: doc-title + " — " + doc-subtitle, author: "Santiago Moliner")
#show: talos.with(title: doc-title, subtitle: doc-subtitle, size: 10pt)
#show table: set text(8.6pt)
#show raw.where(block: true): set block(breakable: false)

// ---- The diagram ----
#let card(title, note: none, fill: colour.list, stroke: colour.line, width: 100%, body: none) = block(
  width: width, inset: 8pt, radius: round, fill: fill, stroke: 0.7pt + stroke, {
    set align(left)
    set par(leading: 0.5em)
    text(8.6pt, weight: weight-title, title)
    if note != none { linebreak(); text(7.4pt, fill: colour.soft, note) }
    if body != none { v(2pt); body }
  },
)
#let arrow(note: none) = block(above: 3pt, below: 3pt, height: 15pt, width: 100%, {
  place(top + center, line(angle: 90deg, length: 11pt, stroke: 0.8pt + colour.soft))
  place(top + center, dy: 10pt, polygon(fill: colour.soft, (0pt, 0pt), (5pt, 0pt), (2.5pt, 5pt)))
  if note != none { place(top + left, dx: 50% + 8pt, dy: 3pt, text(7.4pt, fill: colour.soft, note)) }
})
#let row-of(..cards) = grid(columns: (1fr,) * cards.pos().len(), gutter: 10pt, ..cards)
#let dark = colour.back.mix((colour.list, 45%))

#cover(doc-title, subtitle: doc-subtitle, facts: text(fill: colour.soft)[Dec 2, 2026 · Santiago Moliner], note: [
  #set text(10pt, fill: colour.ink)
  Two command-line apps turn any area of Spain into one self-contained 3D Tiles 1.1 folder that any 3D Tiles client loads
  from disk: CesiumJS, Cesium for Unreal, or your own Godot loader. *spain-fetch* downloads and aligns the sources.
  *spain-tiler* turns them into textured terrain that carries land-cover classes, plus OSM features.
])

= Goals and constraints

- *Fully local output.* The finished folder has no network references: no WMTS overlay, no ion token, no runtime streaming.
  You can copy it to another machine and it works.
- *Imagery baked in.* PNOA orthophotos are written into each terrain tile's glTF as a texture, matched to that tile's level
  of detail.
- *Land cover baked in.* Every terrain texel carries a class (water, forest, shrub, grass, crop, bare rock, sand, wetland,
  built-up, road) plus material properties. Any engine can pick shaders, physics and sensor behaviour from it.
- *Curved Earth.* All tile geometry is in ECEF (EPSG:4978) with an RTC centre per tile, heights above the WGS84 ellipsoid.
  Cesium places it on the globe with no flat-Earth shortcuts.
- *Engine-agnostic.* The output uses core 3D Tiles 1.1 and glTF 2.0 only. Anything a simple loader may not handle (implicit
  tiling, meshopt, KTX2) is an opt-in flag, off by default, so the default output is an explicit `tileset.json` with plain
  glb files.
- *One area at a time, repeatable.* Input is an AOI polygon. Re-running with the same AOI reuses cached downloads; a bigger
  AOI fetches only what is missing.
- *Test clients:* CesiumJS as the reference viewer, plus Cesium for Unreal and your Godot project's loader. The output must
  pass the 3d-tiles-validator.
- *Scope v1:* mainland Spain and the Balearics (UTM 30N). The Canary Islands (UTM 28N, separate collections) come later.
- *Out of scope v1:* a tile server, automatic updates when OSM changes, photogrammetry or 3D building models beyond extruded
  footprints.

#pagebreak(weak: true)
= Architecture

The two apps never call each other. spain-fetch writes a versioned workspace, and spain-tiler only reads it. From the
workspace onward, nothing needs the network.

#block(above: 16pt, below: 12pt, width: 100%, {
  set block(spacing: 0pt)
  text(9.5pt, weight: weight-title)[Two apps meet at one workspace: fetch once, tile offline]
  v(9pt)
  row-of(
    card([IGN API-Coverages], note: [MDT05 elevation, 5 m]),
    card([IGN WMS pnoa-ma], note: [PNOA orthophoto]),
    card([Geofabrik + osmium], note: [OSM, clipped to AOI]),
    card([Land cover], note: [SIOSE AR + WorldCover]),
  )
  row-of(arrow(), arrow(), arrow(), arrow())
  card([spain-fetch (Python)], fill: dark, body: { v(4pt); row-of(
    card([Chunk grid + cache], note: [2.5 km chunks, retries]),
    card([Normalize rasters], note: [geoid fix, COG mosaic]),
    card([Vectors + land cover], note: [PostGIS, class fusion]),
  ) })
  arrow()
  align(center, card([Workspace (shared contract)], width: 58%, stroke: colour.cyan,
    note: [dem_ellipsoidal · ortho · landcover (COGs)\ PostGIS schema · manifest.json with vintages]))
  arrow(note: [no network needed from here on])
  card([spain-tiler (C++23)], fill: dark, body: { v(4pt); row-of(
    card([Terrain + baked imagery], note: [ECEF mesh, photo + class map]),
    card([Buildings], note: [extruded OSM, metadata]),
    card([Trees], note: [scattered from land cover]),
  ) })
  arrow()
  align(center, card([tiles/madrid-norte/tileset.json], width: 58%, stroke: colour.amber,
    note: [3D Tiles 1.1 in ECEF, fully local, validated]))
  arrow()
  align(center, card([Any 3D Tiles client · CesiumJS, Unreal, Godot], width: 58%))
})
#text(8pt, fill: colour.soft)[pipeline · 2 apps, 1 shared workspace]

The workspace is the only contract between the apps: its file layout, `manifest.json` and the PostGIS schema. Downloads can
be re-run while tiles are rebuilt, and the tiler can be rewritten without touching the fetcher.

#pagebreak(weak: true)
= App 1: spain-fetch (source downloader)

spain-fetch takes an AOI and produces a *workspace*: aligned, clipped rasters plus a PostGIS database, with a manifest that
records where each byte came from.

```sh
spain-fetch init   --aoi aoi.geojson --buffer 1000 --ws ./ws/madrid-norte
spain-fetch fetch  --ws ./ws/madrid-norte [--only mdt,pnoa,osm]
spain-fetch build  --ws ./ws/madrid-norte      # normalize + load PostGIS
spain-fetch status --ws ./ws/madrid-norte      # chunks done / missing / failed
```

== AOI and chunk grid

+ Read the AOI (GeoJSON in WGS84), buffer it by 1 km, and transform it to EPSG:25830.
+ Snap its bounds to a fixed *chunk grid* in EPSG:25830, for example 2.5 km squares aligned to multiples of 2500 m. The same
  chunk always has the same id (`E440000_N4472500`) in every AOI, so overlapping AOIs share the cache.
+ Keep only the chunks that intersect the buffered AOI.

== Fetchers

#table(
  columns: (2.3cm, 1.25fr, 1.2fr, 1.15fr),
  table.header([Source], [Endpoint], [Request per chunk], [Output]),
  [MDT05 (elevation)], [OGC API-Coverages, collection `EL.ElevationGrid`#sym.zws`Coverage_25830_5_PB`], [`/coverage?`#sym.zws`subset=x(a:b),y(c:d)`#sym.zws`&f=GTiff`], [`raw/mdt/<chunk>.tif`, Float32, 5 m],
  [MDT02 (optional, newer, 2 m)], [CNIG download centre, MTN50 sheets], [per sheet, bulk], [`raw/mdt02/<sheet>.tif`],
  [PNOA orthophoto], [IGN WMS `pnoa-ma` (GetMap), or ECW sheets from the CNIG for big areas], [GetMap in EPSG:25830 at 0.25 or 0.5 m/px, split into sub-tiles under the service's max image size], [`raw/pnoa/<chunk>.tif`, RGB, JPEG-compressed GeoTIFF],
  [OSM], [Geofabrik regional `.osm.pbf`, chosen with `index-v1.json`], [one download per region, then `osmium extract -p aoi.geojson`], [`raw/osm/aoi.osm.pbf`],
  [SIOSE AR (land cover)], [IGN WFS for ocupación del suelo, or CNIG download centre per province], [WFS GetFeature with a BBOX per chunk; province files for large AOIs], [`raw/siose/<chunk>.gpkg`],
  [ESA WorldCover 2021], [public S3 bucket `esa-worldcover` (no account)], [the 3° × 3° COG tiles that touch the AOI, read as windowed COG ranges], [`raw/worldcover/`#sym.zws`<tile>.tif`, uint8 classes, 10 m],
)

Common rules for every fetcher:

- *Idempotent:* a chunk is done only when its file exists, opens in GDAL and matches the checksum in the manifest. Partial
  downloads go to `*.part` and are renamed at the end.
- *Polite:* at most 2 to 4 parallel requests per host, exponential backoff on 429/5xx, and a `User-Agent` naming the project.
  Download Geofabrik files at most once per day.
- *Validated:* every MDT chunk is checked for size, CRS, nodata share and value range (-100 to 3500 m). PNOA chunks are
  checked for blank (all-white or all-black) tiles, which usually mean the request was out of coverage.

== Manifest

`ws/manifest.json` holds one entry per file: source, URL, chunk id, CRS, bytes, sha256, fetch time and *data vintage* (MDT05
coverage years, PNOA flight year, OSM extract date). The tiler copies this into the tileset's `asset.extras`, so you always
know what a tileset was built from.

== Build step (normalize)

+ *Elevation:* `gdalbuildvrt` over the chunks, fill small nodata holes (`gdal_fillnodata`), then write one COG in EPSG:25830.
+ *Geoid → ellipsoid:* convert orthometric heights to WGS84 ellipsoidal heights with PROJ and the Spanish geoid grid
  (EGM08-REDNAP, about +50 m). Store the result as `dem_ellipsoidal.tif` and keep the original. Check the exact source
  vertical datum in the MDT05 metadata first.
+ *Imagery:* `gdalbuildvrt` → one RGB COG with overviews (`gdaladdo`), same extent as the DEM.
+ *OSM → PostGIS:* `osm2pgsql` with a flex style that loads only what the tiler needs: buildings (footprint, `height`,
  `building:levels`, `roof:*`), roads (class, width, lanes), land polygons (`natural`, `landuse`, `water`, `waterway`),
  trees. All geometries in EPSG:25830.
+ *Land cover:* load SIOSE AR, map every source to the canonical classes and rasterize `landcover.tif` (see Land cover and
  materials).
+ *Ground heights for features:* in PostGIS, sample the DEM under each building footprint (min, max, mean) and store it, so
  the tiler never needs to resample.

Workspace layout:

```
ws/madrid-norte/
├── aoi.geojson            # original + buffered
├── manifest.json
├── classes.yaml           # canonical land-cover classes + material properties
├── raw/{mdt,pnoa,osm,siose,worldcover}/   # untouched downloads, per chunk
├── norm/
│   ├── dem_orthometric.tif
│   ├── dem_ellipsoidal.tif   # COG, EPSG:25830
│   ├── ortho.tif             # COG + overviews
│   └── landcover.tif         # uint8 class ids, 1 m
└── db → PostGIS schema ws_madrid_norte (osm_*, landcover, buildings)
```

= Land cover and materials

OSM does map land cover (water, forests, scrub, farmland, rock, sand, wetlands), but coverage in rural Spain is patchy and
tagging is uneven. Use *SIOSE AR as the base*, *OSM as the fresh overlay* and *ESA WorldCover to fill gaps*, fused into one
class map that the tiler bakes into every terrain tile.

== Sources

#table(
  columns: (1.1fr, 1.2fr, 1.2fr, 1.6cm, 1fr),
  table.header([Source], [What it gives], [Form], [Vintage], [Role]),
  [#link("https://datos.gob.es/gl/catalogo/e0dat0002-sistema-de-informacion-de-ocupacion-del-suelo-en-espana-de-alta-resolucion-siose-ar-2016-2018")[SIOSE AR] (IGN/CNIG)], [Official land cover and land use for all of Spain], [Vector polygons, 1:1,000 to 1:5,000, CNIG download centre or WFS], [2016 to 2018], [Base layer],
  [OSM `natural=*`, `landuse=*`, `water=*`, `waterway=*`], [Water bodies, rivers, forest, scrub, grass, farmland, rock, sand, wetland, plus roads and buildings], [Vector polygons and lines, uneven coverage], [Current], [Overlay: water, roads, buildings, recent changes],
  [#link("https://worldcover2021.esa.int/")[ESA WorldCover 2021]], [11 global classes], [10 m raster COGs in 3° × 3° tiles; public S3 bucket `esa-worldcover`, no account needed], [2021], [Gap filler and sanity check],
)

The Mapa Forestal de España (MITECO) adds tree species and canopy cover, which could drive tree models later. That's a v2
option.

== Canonical classes

One small, fixed class table is the contract for every engine. Mappings from each source live in `classes.yaml`.

#table(
  columns: (1cm, 2.8cm, 1fr, 2.4cm),
  table.header([id], [Class], [OSM tags (examples)], [WorldCover code]),
  [0], [Unknown], [none], [none],
  [1], [Water], [`natural=water`, `waterway=*`, `landuse=reservoir`], [80],
  [2], [Wetland], [`natural=wetland`], [90],
  [3], [Forest], [`landuse=forest`, `natural=wood`], [10],
  [4], [Shrub], [`natural=scrub`, `natural=heath`], [20],
  [5], [Grass], [`natural=grassland`, `landuse=meadow`], [30],
  [6], [Cropland], [`landuse=farmland`, `orchard`, `vineyard`], [40],
  [7], [Built-up], [`landuse=residential/industrial/commercial`, `building=*`], [50],
  [8], [Road / paved], [`highway=*` buffered to width, `amenity=parking`], [50],
  [9], [Bare rock], [`natural=bare_rock`, `scree`, `cliff`], [60],
  [10], [Sand], [`natural=sand`, `natural=beach`], [60],
  [11], [Snow / ice], [`natural=glacier`], [70],
)

Each class also has material properties in the same YAML: display colour, roughness, friction, `is_water`, tree density per
hectare, and a free `extras` map for engine-specific needs.

== Fusion (in spain-fetch build)

+ Load SIOSE AR polygons and OSM land polygons into PostGIS table `landcover` (`geom`, `class_id`, `source`, `vintage`).
+ Rasterize to `norm/landcover.tif`: uint8, 1 m, EPSG:25830, same extent as the DEM. Priority from highest to lowest: OSM
  water and buffered waterways → OSM roads (buffered to width) → OSM buildings → SIOSE AR → OSM other land polygons →
  WorldCover.
+ Clean up: a 3 × 3 majority filter removes single-pixel noise, but never touches water edges.
+ Report: per-class area and the share of each source in `manifest.json`, so you can see how much fell back to WorldCover.

== How it reaches the engine

- *Class texture per terrain tile:* an 8-bit class map, nearest-sampled, with the same UVs as the orthophoto, declared as a
  feature ID texture with `EXT_mesh_features`.
- *Material table:* the class properties go in an `EXT_structural_metadata` property table inside each glb, so a client can
  look up "texel → class 3 → forest, friction 0.6".
- *Plain fallback:* the same table is written as `landcover_classes.json` at the tileset root. In glTF the class map is an
  ordinary image, so a simple Godot loader can use it in a shader without supporting the extensions.
- *Uses:* splat or detail shaders per class, footstep and wheel friction, water surfaces, sensor models (thermal or LiDAR
  reflectivity per class), and tree scattering driven by class 3 instead of OSM alone.

= App 2: spain-tiler (tileset generator)

spain-tiler reads a workspace and writes one folder of 3D Tiles 1.1: textured terrain with land-cover classes (REPLACE
refinement), building meshes and tree instances (ADD refinement), all in ECEF.

```sh
spain-tiler terrain   --ws ./ws/madrid-norte --out ./tiles/madrid-norte --leaf-level 17 --tex 256
spain-tiler buildings --ws ./ws/madrid-norte --out ./tiles/madrid-norte
spain-tiler trees     --ws ./ws/madrid-norte --out ./tiles/madrid-norte
spain-tiler assemble  --out ./tiles/madrid-norte    # root tileset.json + validation
```

== Tiling scheme

- *Geographic quadtree* (EPSG:4326): level 0 is two 180° tiles, each level splits a tile into four. This is the scheme
  Cesium's own terrain uses, so tile bounds are simple lat/lon `region` bounding volumes.
- *Terrain levels:* the root is the smallest tile that covers the AOI (around level 9 to 10 for a province). Geometry stops
  gaining detail at *level 14* (a tile is about 0.7 × 1.2 km, roughly 150 to 240 MDT05 samples across). Deeper levels exist
  only for imagery.
- *Imagery leaf:* at *level 17* a tile is about 117 × 152 m at Madrid's latitude, so a 256 px texture gives about 0.5 m/px,
  close to PNOA's resolution. Levels 15 to 17 reuse their level-14 ancestor's geometry, subdivided and clipped, with sharper
  textures.
- *Explicit by default:* a plain `tileset.json` per layer, split into external tilesets at each level-12 subtree so no single
  JSON file gets huge. Any 3D Tiles 1.0/1.1 loader can read this. *Implicit tiling* (`QUADTREE`, 5-level subtrees) is an
  opt-in flag (`--implicit`) for clients that support it.

== Terrain tile pipeline (per tile, run in parallel)

+ *Sample heights:* read `dem_ellipsoidal.tif` through a warped window in EPSG:4326 over the tile bounds plus a one-sample
  border, so neighbouring tiles share edge values exactly.
+ *Mesh:* an RTIN (Martini-style) or regular grid on a 2^k+1 sample grid, simplified to the level's max error (for example
  8 m at level 10, 0.5 m at level 14). That max error becomes the tile's `geometricError`.
+ *Skirts:* a 5 to 20 m downward skirt on all four edges hides cracks between tiles at different levels.
+ *To ECEF:* lon/lat/height → ECEF in double precision, subtract the tile centre (RTC), store Float32 positions. The tile
  centre goes in the glTF node translation. Compute vertex normals on the ellipsoid.
+ *Bake imagery:* warp `ortho.tif` to the tile bounds at 256 × 256 px (bilinear, from the matching COG overview). UVs come
  straight from lon/lat inside the tile. JPEG by default, KTX2/Basis (`KHR_texture_basisu`) as an opt-in flag.
+ *Bake land cover:* warp `landcover.tif` to the same bounds with *nearest* sampling (mode for coarse levels, so small
  classes don't vanish into averages). Write a lossless PNG at 128 or 256 px with the same UVs, declared as an
  `EXT_mesh_features` feature ID texture and linked to the class property table (`EXT_structural_metadata`).
+ *Write glb:* one mesh with two textures (colour + class map) and a PBR material with roughness 1.
  `EXT_meshopt_compression` only behind `--meshopt`. Path `terrain/{level}/{x}/{y}.glb`.

== Buildings

+ Query PostGIS per content tile (level 15, about 470 × 610 m) for footprints with their stored ground height.
+ Height = `height` tag, else `building:levels` × 3 m + 1 m, else 6 m. Base = the lowest DEM point under the footprint, so no
  building floats.
+ Extrude: walls plus a flat roof triangulated with earcut. Gabled and hipped roofs from `roof:shape` are a v2 feature.
+ ECEF + RTC as above. Per-building metadata through `EXT_mesh_features` and `EXT_structural_metadata`: `osm_id`, `building`,
  `height`, `levels`, `name`. Any client that reads metadata can then pick a building and read its OSM id.
+ Colour: a flat colour by building type for v1. Facade textures are out of scope.
+ Coarser levels: level 13 shows only buildings over 500 m² as boxes, so cities still read from altitude.

The alternative is to build the extruded polyhedral surfaces in SQL and run *pg2b3dm*. That gets buildings working on day one
and can be replaced by the native writer later.

== Trees and other features

- *Trees:* OSM `natural=tree` points, plus Poisson-disc scattering wherever `landcover.tif` says forest (class 3) or shrub
  (class 4), with the density from `classes.yaml`. Written as glTF with `EXT_mesh_gpu_instancing` (3 to 4 tree models, random
  scale and rotation, sampled ground height). The `--no-instancing` flag writes merged meshes for loaders without instancing.
- *Water:* v1 marks water through the class map. In v2, water polygons become flat meshes at the water level, for reflective
  water shaders.
- *Roads:* v1 relies on the baked orthophoto and the road class (8) in the class map. In v2, roads are buffered to their
  width in EPSG:25830, draped onto the terrain at +0.2 m and carry metadata (class, name, lanes) for simulation logic.

== Assemble

The root `tileset.json` (`asset.version` 1.1) holds three external tilesets: `terrain/`, `buildings/` and `trees/`. Its
`asset.extras` carries the manifest summary (sources, vintages, licence lines). After assembly the tiler runs
*3d-tiles-validator* and writes a small CesiumJS viewer `index.html` for checks. Output:

```
tiles/madrid-norte/
├── tileset.json              # root, refs the three below
├── landcover_classes.json    # class id → name, colour, material properties
├── terrain/   tileset.json (+ external sub-tilesets) + {level}/{x}/{y}.glb
├── buildings/ tileset.json + {level}/{x}/{y}.glb
├── trees/     tileset.json + {level}/{x}/{y}.glb
├── ATTRIBUTION.txt           # IGN/CNIG CC BY 4.0, ESA WorldCover, © OpenStreetMap contributors (ODbL)
└── viewer/index.html         # CesiumJS reference viewer
```

*Rough size:* a 20 × 20 km AOI is about 22,000 level-17 tiles plus a third more ancestors, around 30,000 glb files and 1 to
1.5 GB with JPEG textures.

= Tech stack

Write spain-fetch in *Python* (it spends its time waiting on HTTP and calling GDAL/osmium tools) and spain-tiler in *C++23*
(it is CPU-bound: meshing, warping and encoding tens of thousands of tiles).

#table(
  columns: (2.6cm, 1fr, 1.2fr),
  table.header([Area], [spain-fetch (Python 3.12)], [spain-tiler (C++23, CMake + vcpkg)]),
  [CLI], [`typer`], [`CLI11`],
  [HTTP / IO], [`httpx` (async, retries), `tenacity`], [not needed],
  [Raster], [GDAL CLI + `rasterio`], [GDAL C++ API (warped VRT reads)],
  [CRS / geoid], [`pyproj`], [PROJ (ECEF via `+proj=cart`, or a hand-written WGS84 formula)],
  [OSM], [`osmium` CLI, `osm2pgsql` (flex Lua style)], [not needed],
  [Database], [PostgreSQL 16 + PostGIS 3, `psycopg`], [`libpqxx`],
  [Mesh], [not needed], [own RTIN, `earcut.hpp`, `meshoptimizer`],
  [glTF / 3D Tiles], [not needed], [`fastgltf` or `tinygltf` writer, `nlohmann/json`, own subtree writer],
  [Textures], [not needed], [`libjpeg-turbo`; KTX-Software for KTX2 in v2],
  [Parallelism], [`asyncio` with per-host limits], [`std::jthread` pool or oneTBB, one task per tile],
  [Checks], [`pytest`], [GoogleTest; 3d-tiles-validator (Node) in CI],
)

Shared contract between the two apps: the workspace layout, `manifest.json` (with a JSON Schema) and the PostGIS schema.
Version all three, so either app can change on its own.

Package PostGIS and the toolchain with *Docker Compose* (`db`, `fetch`, `tiler`), so a workspace builds the same on your Arch
box and anywhere else.

= Milestones

Each milestone ends with something you can load in the CesiumJS reference viewer and in your own engines (Unreal, Godot). Use
one fixed *test AOI* throughout (for example a 5 × 5 km box with hills, a town and a forest) and grow the area only at M6.

+ *M0 Skeleton.* Repos, Docker Compose with PostGIS, the workspace and manifest schemas, `classes.yaml` v0, an empty `init` /
  `status`. _Done when:_ `spain-fetch init` writes a buffered AOI and its chunk list.
+ *M1 Fetch everything for the test AOI.* MDT05, PNOA, OSM, SIOSE AR and WorldCover, with cache, retries and manifest. _Done
  when:_ a second run downloads nothing, and deleting one chunk re-downloads only that chunk.
+ *M2 Normalize.* DEM mosaic, geoid correction, ortho COG with overviews, OSM in PostGIS with ground heights. _Done when:_ a
  known benchmark point (an IGN geodetic vertex in the AOI) matches its published ellipsoidal height to within 1 to 2 m.
+ *M3 Land cover fusion.* Source-to-class mappings, priority rasterization, majority filter, per-source report. _Done when:_
  `landcover.tif` laid over the orthophoto in QGIS puts water, forest and roads where the photo shows them, and the fallback
  share to WorldCover is reported.
+ *M4 Terrain, untextured.* Quadtree, RTIN meshing, skirts, ECEF/RTC, explicit `tileset.json`. _Done when:_ it loads in
  CesiumJS with no cracks or seams, sits where Cesium World Terrain sits, passes the validator, and also loads in the Godot
  loader.
+ *M5 Baked imagery and class maps.* Colour texture and class-map texture per tile, imagery-only levels 15 to 17,
  `landcover_classes.json`. _Done when:_ at 50 m altitude the view shows sharp PNOA with no visible tile edges, fully
  offline, and a debug shader in Unreal and in Godot colours the terrain by class.
+ *M6 Buildings and trees.* pg2b3dm first, then the native writer with metadata; trees scattered from the forest and shrub
  classes. _Done when:_ building bases touch the terrain everywhere in the test AOI, and picking a building shows its `osm_id`.
+ *M7 Scale and polish.* A whole province (Madrid, about 8,000 km²), the opt-in flags (implicit tiling, KTX2, meshopt),
  resumable tiler runs, timing per stage. _Done when:_ a full province builds overnight on your machine and the folder copies
  to another PC and works.
+ *M8 Extras (v2).* MDT02 where available, water meshes, draped roads with metadata, roof shapes, Mapa Forestal species, the
  Canary Islands.

= Risks, open questions and licensing

#table(
  columns: (1fr, 1fr, 1.3fr),
  table.header([Risk], [Effect], [Mitigation]),
  [Wrong vertical datum], [Everything floats or sinks by about 50 m], [M2 benchmark check against an IGN vertex; keep both DEMs],
  [API-Coverages / WMS / WFS size limits or rate limits change], [Fetch fails part-way], [Chunk size and request rate in config; resumable cache; province and sheet bulk downloads as fallback],
  [Data from different years], [A new road or reservoir sits on old terrain or old land cover], [Record vintages in the manifest; OSM overrides SIOSE AR for water, roads and buildings; offer MDT02 where newer],
  [Land-cover sources disagree], [Forest edge in the class map doesn't match the photo], [Fixed priority order; per-source report; spot-check against the orthophoto at M3],
  [Custom loaders lack extensions], [Godot loader ignores metadata or instancing], [Default output uses only core features; class map is also a plain image; extensions behind flags],
  [Cracks between tiles], [Visible gaps from the camera], [Shared edge samples + skirts; a visual test at M4],
  [Tile count explodes at province scale], [Slow builds, millions of files], [External sub-tilesets; clip to the AOI; implicit tiling or a 3D Tiles archive (`.3tz`) as opt-in],
  [Collision only on loaded tiles (true in most streaming clients)], [Raycasts miss terrain away from the camera], [Force-load tiles around the vehicle, or keep a low-res collision layer],
  [PNOA colour differences between flights], [Visible patchwork], [Accept for v1; colour balancing in v2],
)

== Open questions

#[
  #set list(marker: box(width: 7pt, height: 7pt, radius: 2pt, stroke: 0.8pt + colour.soft), body-indent: 6pt)
  - Which test AOI? A 5 × 5 km box you know well, with a reservoir and a forest edge, makes the land-cover checks easy.
  - Does the WMS `pnoa-ma` have a max image size per GetMap, and does the land-use WFS cap features per request? Check
    GetCapabilities at M1 and size requests to fit.
  - Exact vertical datum and geoid grid for MDT05: confirm in the IGN metadata before M2.
  - Exact SIOSE AR cover codes for `classes.yaml`: take them from the SIOSE AR data model document at M3.
  - Which 3D Tiles features does the Godot loader support today (external tilesets, `EXT_mesh_features`, instancing)? That
    sets the default flags.
  - Unlit or lit terrain material? Baked orthos already contain sun shadows.
  - Write the native building writer, or stay on pg2b3dm if it covers your needs?
]

*Licensing:* IGN/CNIG data (MDT, PNOA, SIOSE AR) is CC BY 4.0, so credit © Instituto Geográfico Nacional. ESA WorldCover is
CC BY 4.0 and asks for its own attribution line. OSM is ODbL: credit © OpenStreetMap contributors, and if you share a tileset
built from OSM, the derived database terms apply. The tiler writes both into `ATTRIBUTION.txt` and `asset.extras`. Use the
downloads politely: cache, limit parallel requests, and don't re-download Geofabrik files more than once a day.
