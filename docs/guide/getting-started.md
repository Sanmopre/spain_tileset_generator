# Getting started

## Install

**Windows** (Python 3.13, Visual Studio with the C++ tools, Node.js):

```powershell
git submodule update --init external/talos-style
python -m venv .venv
.venv\Scripts\pip install -c constraints.txt -e "fetch-core[test,overture]" -e "spain-fetch[test,assets]"
tiler\build.cmd test                                  # the tiler; its libraries come from vcpkg.json (an hour, the first time)
cd tools; npm ci --ignore-scripts; npm rebuild sharp; cd ..        # the validator
```

**Linux** (Ubuntu 24.04 or newer, Python 3.13, Node.js):

```bash
git submodule update --init external/talos-style
python3 -m venv .venv
.venv/bin/pip install -c constraints.txt -e "fetch-core[test,overture]" -e "spain-fetch[test,assets]"
tiler/build.sh deps test                              # installs the libraries, builds, tests (minutes)
(cd tools && npm ci --ignore-scripts && npm rebuild sharp)
```

The detailed buildings, which are the default, also need [Blender 5.3](https://www.blender.org/download/); with `-Buildings simple` it goes without.

## Make a tileset

```powershell
.\run_pipeline.ps1 -Buildings simple                  # the test area: Manzanares el Real, reservoir, town, rocks, forest
.\run_pipeline.ps1 -Aoi my_area.geojson -Name my_area # any polygon in WGS84, in peninsular Spain or the Balearics
python -m http.server 8000 --directory tiles\manzanares   # then http://localhost:8000/viewer/
```

`run_pipeline.ps1` only hands its arguments to `tools/pipeline.py`, which works the same on both systems:

```bash
.venv/bin/python tools/pipeline.py --aoi my_area.geojson --name my_area --compress
```

| run_pipeline.ps1 | tools/pipeline.py | |
|---|---|---|
| `-NoPack` | `--no-pack` | geometry as plain numbers, twice the size, for clients that cannot unpack it |
| `-PhotoRes 0.5` | `--photo-res 0.5` | metres of a pixel of the aerial photo. 0.25 is what the flights have; 0.5 takes a quarter of the space. A workspace keeps the one it was made with |
| `-RawPhoto` | `--raw-photo` | the aerial photo as it was taken, with its [shadows and cars](aerial-photo.md) |
| `-Compress` | `--compress` | pictures that take much less memory on the graphics card ([compression](tiles.md#compression-terrain-normal-maps-and-sensor-materials)) |
| `-Sidewalks` | `--sidewalks` | raised pavements along town streets |
| `-BuildingProfile metropolis` | `--building-profile metropolis` | the look of the buildings outside the [zones](buildings.md) |
| `-Horizon 200` | `--horizon 200` | km of [land around the area](low-resolution.md), 0: none |
| `-Around 25` | `--around 25` | km of [towns and woods on that land](low-resolution.md#towns-and-woods-around-the-area), 0: none |
| `-LowRes -Exclude a,b` | `--low-res --exclude a,b` | [background terrain](low-resolution.md) |
| `-Buildings simple` | `--buildings simple` | no [detailed districts](detailed-buildings.md): needs no Blender and is much faster |
| `-District f.json` | `--district f.json` | this detailed district instead of the zones drawn on the map |
| `-Blender blender.exe` | `--blender /opt/blender/blender` | where Blender is, when it is not found |
| `-UpdateGenerator` | `--generator newest` | the newest Blender generator instead of the recorded one |
| `-Only terrain,roads` | `--only terrain,roads` | just these steps |
| `-Only changed` | `--only changed` | the layers that are out of date |
| `-Resume` | `--resume` | go on with a stopped run |
| `-Jobs 2` | `--jobs 2` | layers made at the same time; the default follows the processors and the memory |

Or use [atlas](atlas.md), which does all of this from a map.

## After a change

`--only changed` makes the layers again whose map data, districts or options changed since they were made, then the query
layer and the root, and says why for each. Every run ends with a warning when other layers of the tileset are out of date, or when
a source could not be downloaded.

## When something fails

* The run stops with an error (exit code 1) and says which step failed: a file that cannot be written (a full disk), a tile that cannot be made, a
  missing or broken input. No half-written file stays under a tile's name.
* A layer is made beside the last good one and replaces it only when it is complete, so the tileset stays usable. This needs the
  disk space of the layer twice for a moment.
* Go on with `--resume` and the steps that are left, the one that was stopped first:
  `--only terrain,water,roads,query,assemble --resume`. The download goes on with the missing files, the build with its unfinished part, the
  terrain with the missing tiles; any other layer starts over.
* `ws/_status/<name>.json` tells other programs how far a run is.
* When Geofabrik cannot be reached: `spain-fetch fetch --ws <ws> --only overture` reads the same OpenStreetMap buildings and streets
  from Overture Maps, and the build step `osm` uses them.

## The single commands

The pipeline calls these; the [list of steps](../../tiler/layers.json) has the options it gives them.

```
spain-fetch init   --aoi regions/es/examples/test_aoi.geojson --buffer 1000 --ws ws/manzanares
spain-fetch fetch  --ws ws/manzanares [--only mdt,pnoa,osm,siose,sigpac,mfe,city_trees,city_objects,city_roofs,worldcover,geoid,coastline,catastro,parcels,hydro,transport,gsw,bathymetry,lidar_grids,sentinel2,names,horizon,around,floods]
spain-fetch build  --ws ws/manzanares [--steps sea,dem,ortho,osm,catastro,lidar,forms,city_roofs,airport,landmarks,grounds,roadnet,lidar_streets,hydro,landcover,heights,roofs,helipads,clean_photo,forest,crops,industry,stations,motorway,plots,countryside,places,names,seasons,horizon,around,shore,floods] [--landmarks regions/es/landmarks/landmarks.yaml]
spain-fetch status --ws ws/manzanares
spain-fetch upgrade --ws ws/manzanares   # a workspace written by an older fetcher -> the current contract (2.x)

tiler terrain   --ws ws/manzanares --out tiles/manzanares --leaf-level 17 --tex 256 [--unlit]
tiler buildings --ws ws/manzanares --out tiles/manzanares [--textures assets/textures]
                      [--profiles regions/es/zones/profiles.json --zones regions/es/zones/zones.geojson] [--profile metropolis]
tiler trees     --ws ws/manzanares --out tiles/manzanares [--assets assets/trees]
tiler crops     --ws ws/manzanares --out tiles/manzanares [--assets assets/crops] [--no-fields]
tiler water     --ws ws/manzanares --out tiles/manzanares [--waterways river canal stream] [--surface-offset 0.3]
                      [--seasonal] [--max-level-raise 10]
tiler roads     --ws ws/manzanares --out tiles/manzanares [--textures assets/textures] [--view-error 40]
tiler furniture --ws ws/manzanares --out tiles/manzanares [--assets assets/models] [--view-error 20]
tiler power     --ws ws/huelva --out tiles/huelva [--view-error 80]
tiler waterside --ws ws/huelva --out tiles/huelva [--assets assets/waterside]
tiler horizon   --ws ws/huelva --out tiles/huelva [--exclude <polygon or ws>]
tiler horizon_water --ws ws/huelva --out tiles/huelva [--exclude <polygon or ws>]
tiler horizon_towns --ws ws/huelva --out tiles/huelva [--exclude <polygon or ws>]
tiler horizon_trees --ws ws/huelva --out tiles/huelva [--exclude <polygon or ws>]
tiler horizon_woods --ws ws/huelva --out tiles/huelva [--exclude <polygon or ws>]
tiler waterworks --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--detail-error 18]
tiler plots     --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--view-error 50] [--detail-error 5]
tiler pools     --ws ws/huelva --out tiles/huelva [--textures assets/textures]   (then terrain: it is cut out over the pools)
tiler sports --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--detail-error 18]
tiler sites --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--detail-error 18]
tiler countryside --ws ws/pozoblanco --out tiles/pozoblanco [--assets assets/models]
tiler places --ws ws/consuegra --out tiles/consuegra [--assets assets/models]
tiler industry --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--detail-error 18]
tiler stations --ws ws/villalba --out tiles/villalba [--assets assets/transport] [--textures assets/textures]
tiler motorway --ws ws/villalba --out tiles/villalba [--assets assets/transport] [--textures assets/textures]
tiler ships    --ws ws/huelva --out tiles/huelva [--textures assets/textures] [--detail-error 18]
tiler airport   --ws ws/barajas --out tiles/barajas [--textures assets/textures] [--texture-scale 2]
tiler masts     --ws ws/huelva --out tiles/huelva [--view-error 200]
tiler landmarks --ws ws/bernabeu --out tiles/bernabeu [--clip <polygon>] [--exclude <polygon or ws>]
tiler district  --ws ws/madrid --out tiles/madrid --detail all [--ktx2] [--meshopt]
tiler query     --out tiles/manzanares
tiler assemble  --out tiles/manzanares [--validator <cmd>] [--no-validate]
tiler world     --out tiles/world --tileset tiles/madrid_lowres --tileset tiles/manzanares [...]
```

## Tests

```
.venv/bin/python -m pytest fetch-core/tests spain-fetch/tests tools/tests tools/atlas/tests      # (Windows: .venv\Scripts\python)
node --test tools/atlas/style_zones.test.js
tiler/build.sh test                                   # Windows: tiler\build.cmd test
```

GitHub runs all of them on Linux and Windows for every push, and the whole pipeline on Windows for `main`
([checks.yml](../../.github/workflows/checks.yml)).
