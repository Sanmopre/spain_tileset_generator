# Spain Digital Twin: source downloader and tileset generator

Two command-line apps turn an area of Spain into one self-contained **3D Tiles 1.1** folder that loads from disk
in any 3D Tiles client. They implement the plan in
`Spain Digital Twin — Source Downloader & Tileset Generator Plan.pdf`. Where this prototype departs from the plan,
and why, is recorded in [journal.md](journal.md).

| app | language | what it does |
|---|---|---|
| [spain-fetch](spain-fetch/) | Python 3.13 | AOI → chunk grid → downloads MDT05, PNOA, OSM (Geofabrik), SIOSE AR, ESA WorldCover and the EGM08-REDNAP geoid → normalized COGs, fused land cover, GeoPackage database, `manifest.json` |
| [spain-tiler](spain-tiler/) | C++23 (CMake + vcpkg) | workspace → ECEF/RTC terrain with baked PNOA and land-cover class maps (REPLACE), extruded OSM buildings with metadata, instanced trees (ADD), water surfaces for engine water materials, root `tileset.json`, viewer, validation |

The two apps never call each other. The [workspace contract](contract/workspace.md) is the only interface
between them.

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
spain-fetch build  --ws ws/manzanares [--steps dem,ortho,osm,landcover,heights]
spain-fetch status --ws ws/manzanares

spain-tiler terrain   --ws ws/manzanares --out tiles/manzanares --leaf-level 17 --tex 256 [--unlit]
spain-tiler buildings --ws ws/manzanares --out tiles/manzanares [--textures assets/textures]
spain-tiler trees     --ws ws/manzanares --out tiles/manzanares [--assets assets/trees] [--textured] [--no-instancing]
spain-tiler water     --ws ws/manzanares --out tiles/manzanares [--waterways river canal stream] [--surface-offset 0.3]
spain-tiler roads     --ws ws/manzanares --out tiles/manzanares [--textures assets/textures] [--view-error 40]
spain-tiler furniture --ws ws/manzanares --out tiles/manzanares [--assets assets/furniture] [--view-error 20]
spain-tiler assemble  --out tiles/manzanares [--validator <cmd>] [--no-validate]
```

## Test-AOI result (5 × 5 km, buffered to 48.9 km²)

* fetch: 12 chunks, about 210 MB downloaded. A second run makes 0 requests. Deleting one chunk re-downloads only that chunk.
* build: about 60 s. Geoid N is 52.2 to 53.1 m, and the PROJ cross-check differs by 0.4 mm. WorldCover fallback share is 0 %, because SIOSE AR covers the whole area.
* terrain: 3,867 tiles (levels 12 to 17) in about 47 s on 8 threads, 171 MB.
* buildings: 358 footprints, textured within about 3 km with 7 facade and 3 roof sets (`assets/textures`, CC0 ambientCG
  materials with windows drawn by `tools/import_textures.py`). Facades and roofs are chosen per building from
  the OSM type and area. Roofs are pitched: 208 gabled and 99 hipped clay roofs, and 51 flat (apartments, and footprints
  that aren't rectangular enough). The layer is 3.3 MB.
* trees: about 258,000 instances as low-poly proxies shaped and sized after the CC0 models in `assets/trees` (Quaternius
  Stylized Nature MegaKit), in 162 tiles (levels 11, 13 and 15), 17 MB. `--textured` adds the textured models within
  about 350 m (1,392 level-17 tiles, 45 MB). It is off by default: the Godot extension flattens instanced meshes, so the
  textured trees lag there until the plan in the extension's `multimesh.md` is done. To re-import or change the models,
  see `tools/import_tree_assets.py`.
* View distances (terrain imagery, building detail, tree density) are tuned for the default screen-space error of 16: see decision 28 in the journal.
* roads: 707 OSM ways (18 bridges) as textured ribbons draped on the DEM: asphalt 516, dirt tracks 166, setts 13,
  concrete 12, with painted edge and centre lines on secondary roads. 185k triangles in 307 level-16 tiles (7.3 MB), loaded
  within about 1.2 km. Textures are from `assets/textures/roads`, written by `tools/import_textures.py`. 57 OSM crossings
  with markings get zebra stripes.
* furniture: 190 street objects from OSM nodes: STOP and give-way signs, bus stops and shelters, recycling and waste
  containers (Spanish colour code), benches, bins, post boxes, fountains, farm gates and lift gates across tracks, guideposts,
  power poles, street lamps... 30 models in `assets/furniture` (`tools/import_furniture.py`: 3 Poly Haven CC0 models, the
  rest built from simple shapes), instanced, with OSM tags as metadata. Loaded within about 600 m.
* water: 22 standing bodies (Embalse de Santillana and ponds) and 4 river lines, 54,817 triangles in 66 tiles, 0.2 s.
  How engines should render it: [water.md](water.md).
* `3d-tiles-validator`: **0 errors, 0 warnings**. The 4 infos say the validator cannot check `EXT_mesh_gpu_instancing`, `EXT_mesh_features` and `EXT_structural_metadata`.

## Tests

```
cd spain-fetch && ..\.venv\Scripts\python -m pytest     # 12 tests
spain-tiler\build.cmd test                              # 14 GoogleTest tests
```

## Attribution

IGN/CNIG data (MDT05, PNOA, SIOSE AR, EGM08-REDNAP) is CC BY 4.0, © Instituto Geográfico Nacional.
ESA WorldCover 2021 is CC BY 4.0. OSM data is © OpenStreetMap contributors, ODbL. `ATTRIBUTION.txt` and the root tileset's
`asset.extras` carry these lines.
