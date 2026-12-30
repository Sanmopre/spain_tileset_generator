# The query layer (version 1)

`tiler query --out <tileset>` writes `<tileset>/query/`; a client answers rays from it (heights, lines of sight) without
drawing anything. The writer is `tiler/src/query.cpp`, a reader is `cesium_godot/Models/TerrainQueryLayer.cpp` of
godot_twin. Both check the version: raise it (`kQueryVersion`, `QUERY_VERSION`) when an old reader would read a new file
wrongly.

## index.json

| Key | |
|---|---|
| `format`, `version` | `"terrain-query"`, `1` |
| `level` | level of the tiles in the geographic tiling scheme of the tileset (2 x 1 roots, y from the south): 15, about 500 m |
| `surfaces` | list of `{material, class, color}`: the surface material of the tiles (`materials.json`), what it counts as, and its colour (linear, 0 to 1) |
| `landcover` | the land-cover classes: `{id, name, material}` |
| `tiles` | rows `[x, y, height, lo east, lo north, lo up, hi east, hi north, hi up, bytes]`: the file `<level>/<x>/<y>.bin`, the ellipsoid height of its frame, and its box |
| `areas` | only in the index of a world (`tiler world`): the `index.json` of each area, relative to this one, instead of `surfaces` and `tiles` |

`class`: 0 ground (terrain, roads, airports), 1 water, 2 building (also greenhouses and landmarks), 3 object (barriers,
railways, power, energy, masts, bridge parts, dams and piers, tanks, silos and cranes), 4 tree (trunks and branches that are triangles).

## A tile

The frame stands at the middle of the tile in longitude and latitude, at `height`: east, north, up, in metres. The
file is `IRQ1`, the size of the data as uint32, and the data compressed with zlib. Everything is little endian, and every
block starts at a multiple of 8 bytes:

| Block | Type | |
|---|---|---|
| header | uint32 x 10 | version, vertices V, triangles T, nodes N, foliage F, foliage nodes M, names, side of the class grid G (0: none), bytes per index (2 or 4), 0 |
| origin | float64 x 3 | longitude, latitude (degrees) and height of the frame |
| box | float32 x 6 | lowest corner, and the size of a step along each axis |
| vertices | uint16 x 3V | in steps from the lowest corner |
| indices | uint16 or uint32 x 3T | triangles in the order of the nodes' leaves; not oriented: both sides count |
| surfaces | uint8 x T | index in `surfaces` |
| objects | uint16 x T | index in the names; 65535: none |
| nodes | 16 bytes x N | box as uint16 lo x 3, hi x 3 (steps), then uint32 `first << 4 | count`. Count 0: the children are `first` and `first + 1`; else a leaf with that many triangles |
| foliage | 32 bytes x F | float32 x, y of the trunk, height of its foot, bottom and top of the crown, radius of the crown, radius of the trunk (0: none); uint32 shape |
| foliage nodes | 16 bytes x M | as above, for the foliage |
| classes | uint8 x G x G | land-cover class; row 0 is the north edge |
| names | text | each ends with a zero byte: the reference of a building (`ref` in a district, else its OpenStreetMap id) |

Shape: 0 ellipsoid, 1 cone with the tip up, 2 column (a square of 2 x radius); plus 16 for a bush.

## What it leaves out

Street furniture and parked cars, the small parts of buildings (balconies, signs, details that are tiles of their own). Edges and vertices may move by a few centimetres.
