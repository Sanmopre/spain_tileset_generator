# Compression, materials and queries

What the tiles carry besides their pictures: compression, normal maps, sensor materials, and the layer that answers height and line of sight.

## Compression, terrain normal maps and sensor materials

- **`--meshopt`** (global option, before the command; `run_pipeline.ps1` passes it to every step unless `-NoPack` is given).
  Every vertex and index buffer is written with `EXT_meshopt_compression`, a required extension. Positions are rounded to half a
  millimetre and directions to a tenth of a degree first, which is what lets them pack well.
- **`--ktx2`** (global option too, `run_pipeline.ps1 -Compress`; terrain also has its own `--ktx2`). The baked terrain imagery is written as KTX2 / Basis
  Universal ETC1S with a full mip chain (`KHR_texture_basisu`, required), and the normal maps as UASTC + zstd. The
  files are about the size of the JPEGs, but they stay compressed on the GPU (about 6× less video memory). The
  class map stays PNG, since it holds ids. 3d-tiles-validator reports `image/ktx2` as an unknown image type, as a
  warning: its glTF checker predates the extension.
- CesiumJS, cesium-native and Iris read both extensions.
- Far from the camera the layers of lines (fences, rail, plot walls) and of shared models draw several tiles as one, and tree tiles
  keep only the commonest kinds: fewer things to draw, the same picture.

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

## Heights and lines of sight anywhere: the query layer

A client can only ask the tiles it has loaded, and it loads what its cameras look at. `tiler query` makes a small extra
layer, `query/`, that answers "how high is the ground here?" and "does A see B?" anywhere in the area with no camera
there: the ground, water, buildings and other built things as plain triangles, trees and bushes as crowns with a trunk,
and the land-cover classes. [Iris](https://github.com/Sanmopre/Iris) reads it through `TerrainQueryLayer` of its tile
loader. The format is in [contract/query.md](../../contract/query.md).

It is made from the finished layers, so it answers with the surfaces a client draws up close (points move by a few
centimetres at most), and it is quick: the La Latina district and the ground around it, 906 MB of tiles, give 9 MB in
a few seconds. The pipeline does it before `assemble`; run it again when a layer was rebuilt on its own
(`--only roads,query`). `tiler world` joins the query layers of its areas.

Not in it: street furniture (lamps, signs, benches, parked cars), balconies and other small parts of buildings.
