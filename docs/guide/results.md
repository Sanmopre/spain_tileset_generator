# Areas generated so far

Sizes, times and counts of real runs.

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
