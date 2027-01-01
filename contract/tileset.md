# The tileset format (number 1)

The tiler writes 3D Tiles 1.1. Beyond that standard a client has to know a few things to show a tileset right; together
they are "the format", and they carry a number: `asset.extras.digital_twin.format` in every `tileset.json` the tiler
writes (an area's, a layer's, the world's). Tilesets made before the number existed have none.

| What | Where |
|---|---|
| Surface material of every glTF material | `extras.surface_material`, an id of `materials.json` (the list: `contract/surface_materials.json`) |
| Land-cover class of the ground | the class map of each terrain tile, ids of `landcover_classes.json` |
| Buildings and their states | `district/buildings.json`, the property table `ref` of the tiles |
| Lights and their groups | the names of the light nodes |
| The query layer | `query/`, with a version of its own: `contract/query.md` |
| The sea's colours and the floods | `sea/sea.json`, `flood/flood.json` (only where there are any): `docs/guide/water.md` |
| What moves | `extras.motion`, `extras.motion_values`: `docs/guide/moving.md` |
| What places are called | `names/`, with a version of its own: `contract/names.md` |
| False objects that were found | `report/objects.geojson` and `objects.md` (`tools/check_objects.py`); for people, no client needs it |
| Who made it | `asset.generator`: `tiler <version>` |

**When the number changes.** Raise `kTilesetFormat` (`tiler/src/common.hpp`) and `contract/tileset.json` together when a
client written for the previous number would show a new tileset wrongly: a name it relies on is renamed or removed, a
value changes its meaning or unit. Something that is only added (a new material id, a new key that old clients ignore)
does not change it; a new material id goes into `contract/surface_materials.json`, where the clients' own checks find
it.

**What a client does.** Iris reads the number when it opens a tileset and warns when it is higher than the one it was
written for (`IrisTilesetFormat.KNOWN`); a tileset without a number is shown as before. Iris' checks also fetch
`contract/surface_materials.json` of this repository and fail when it names a material that Iris has no code for.
