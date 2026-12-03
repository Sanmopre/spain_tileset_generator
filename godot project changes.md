# Godot project changes (3D-Tiles-For-Godot)

Notes from getting `tiles/manzanares` to show in `C:\Repos\3D-Tiles-For-Godot\test_project`.
Nothing in that repository was modified. Every change below is a suggestion.

## Why the Manzanares terrain did not show (fixed in the tiler, no Godot change needed)

The CDB export (`Desktop\database\output\tileset.json`) gives every tile, including every tile that only links to
another tileset JSON, a `geometricError` of 300000. The Manzanares tileset gave its contentless terrain root 38 m,
under an assembled root of 2000 m.

cesium-native, which the extension uses, reads a tile with **no content** and a **smaller** `geometricError` than its
parent as "nothing to draw here at this LOD". When the camera is far enough to meet the screen-space error for that tile,
it draws nothing and does not refine. See `cesium_godot/native/Cesium3DTilesSelection/src/TilesetContentManager.cpp`,
`updateContentLoadedState`, the `isEmptyContent()` branch. With 38 m, that meant any camera more than about 1 km away. Only
the building boxes appeared. No error was printed, because the tiles never failed: they were never selected.
CesiumJS always traverses such tiles, so the browser viewer worked.

The fix is in `spain-tiler` (`terrain.cpp`): the terrain root's error is now the size of the area (12.3 km). The
tileset has been regenerated, and the validator reports 0 errors and 0 warnings. Checked in Godot 4.7.2 with
`cdb_tileset.tscn`: terrain, buildings and trees render.

## Suggested changes in the Godot project

### 1. Start the camera at the tileset (scene setting)

`scenes/cdb_tileset.tscn` loads the Manzanares tileset, but `GeoFlyCamera` starts at the `GeoCamera` defaults,
lat 43.263, lon -2.935 (Bilbao), about 300 km away. At that distance nothing of a 5 km tileset is selected, and
`tiles 0 / 0` is the expected result. Set on the `GeoFlyCamera` node:

```
latitude = 40.71
longitude = -3.86
height = 1800.0
pitch = -35.0
```

You can also pass `-- --lat=40.71 --lon=-3.86 --height=1800 --pitch=-35` on the command line.

It would help to have an option that flies to the root bounding volume of the first tileset once it has loaded.

### 2. Vertex colours come out washed out (bug in `CesiumGDModelLoader.cpp`)

`build_tile_data` converts glTF `COLOR_0` (linear) to sRGB (`linear_to_srgb()`, around line 576). `create_material` then
enables `FLAG_ALBEDO_FROM_VERTEX_COLOR` but not `FLAG_SRGB_VERTEX_COLOR`. Godot then reads the sRGB values as linear,
so they are gamma-corrected twice. Trees and buildings (per-vertex colours) look pale grey instead of green and beige.

Fix, either one:

```cpp
// create_material(), next to FLAG_ALBEDO_FROM_VERTEX_COLOR
if (useVertexColors) {
    material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    material->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true); // colours were converted to sRGB above
}
```

or drop the `linear_to_srgb()` calls and pass the linear colours through unchanged.

The loader also accepts `COLOR_0` only as FLOAT. Normalized UNSIGNED_BYTE and UNSIGNED_SHORT colours, which glTF also
allows, are silently ignored. `AccessorView<VEC4<uint8_t>>` and the `uint16_t` variant, divided by 255 or 65535, would
cover them.

### 3. Warning spam: "The metadata vector type is not yet implemented" (`TileMetadata.h:231`)

The terrain tiles carry an `EXT_structural_metadata` property table with a `VEC3 UINT8` column (`color`). Every tile load
prints this warning, with a GDScript backtrace. Either implement `VECn` (map it to `Vector2/3/4` or `Color`), or warn
once per property instead of once per tile.

### 4. Optional: say why tiles are not shown

When the camera is far from every tile, `update_tileset` gives no feedback. A debug print of
`ViewUpdateResult::tilesVisited`, `tilesCulled` and `tilesToRenderThisFrame.size()` would make problems like the one above
quick to diagnose.

### 5. Water layer

The tileset now has a water layer (`water/tileset.json`). How to give it a water shader, either with no extension change or with three small ones, is in [water.md](water.md).

### 6. Textured tree models

The trees layer now uses textured models close up (level-17 tiles, `EXT_mesh_gpu_instancing`, external `.bin` and `.png`
files shared by every tile through relative URIs; see journal decision 29). They load and render with the extension as it is:
the external URIs resolve, and forest views run at 60 fps. Suggested improvements, none required:

* **MultiMesh for `EXT_mesh_gpu_instancing`.** `build_tile_data` copies the mesh once per instance. A level-17 tile has about 185
  trees of 1,600 to 4,000 triangles, so it becomes one mesh of about 0.5 M triangles, built on the CPU. A `MultiMeshInstance3D` per
  instanced mesh would cut tile load time and memory by roughly the instance count.
* **Share textures between tiles.** Every tile references the same 4 images. If the loader creates an `ImageTexture` per tile, the
  same texture is uploaded once per loaded tile (about 30 to 60 copies close up). A cache keyed by the image URI (or by the
  `CesiumGltf::Image` shared-asset pointer) would keep one copy.
* **Leaf-card lighting.** Leaves are double-sided alpha-masked cards (`alphaMode: MASK`, `doubleSided: true`). Seen from the
  back, Godot flips the normal, so back-lit cards go almost black when the camera is under a crown. Foliage usually uses
  `diffuse_mode = DIFFUSE_LAMBERT_WRAP`, a little `backlight`, or `SUBSURFACE_SCATTERING` for MASK materials whose name starts with
  `leaves`.
* **Vertex colours.** Bark carries baked AO in `COLOR_0` (normalized bytes). The sRGB issue in §2 makes trunks look a bit lighter.

### 7. Building textures

Buildings now use textured facades and roofs (journal decision 30): 10 JPEGs in `buildings/assets/`, referenced by relative
URI from every building tile, with sampler `REPEAT` and `LINEAR_MIPMAP_LINEAR`. They render with the extension as it is.
Possible improvements:

* **Shared textures** (`multimesh.md` §3.3 in the extension repo): today each tile uploads its own copy of the facade images.
* **Mipmaps:** check that `to_godot_image` / `ImageTexture` generates them. Window rows alias without them at grazing angles.
* **Anisotropic filtering** (`texture_filter = TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC`) for repeated wall and roof
  textures seen at grazing angles.

### 8. Road layer

`roads/tileset.json` (journal decision 32) is a layer group with `material: "road"`: textured ribbons 0.25 m above the DEM,
painted lines 3 cm above them, and bridge decks. It renders with the extension as it is. Possible improvements:

* **Depth bias for draped layers.** Where a coarse terrain tile is above the DEM by more than 0.25 m, the road dips under it.
  A material for the `road` group (set with `for_each_tile`, as for water) that pulls vertices a little towards the camera in the
  vertex shader would hide it:
  `VERTEX += normalize(-VERTEX) * 0.3;` in view space, i.e. after `MODELVIEW_MATRIX`, with `render_priority` above the terrain.
* **No shadows from roads:** `cast_shadow = OFF` for the road group, since ribbons 25 cm above the ground cast thin shadow lines.

### 9. Street furniture layer

`furniture/tileset.json` (journal decision 33) is a layer group with `material: "furniture"`. It uses the same features as
the textured trees (external buffers and images, `EXT_mesh_gpu_instancing`), so it renders with the extension as it is;
the instances are flattened by the loader, which is fine at ~200 objects. Notes:

* Per-object properties are in `EXT_instance_features` (feature ID per instance) + `EXT_structural_metadata`. The loader
  does not read instance feature IDs today; picking a lamp or a sign to show its OSM tags needs the instance index kept
  when instances are flattened (the same change as in multimesh.md, step 1).
* The bus shelter glass is `alphaMode: BLEND`. If the loader maps it to an opaque material it shows as solid grey-blue panes.

### 10. Tree billboards; the startup freeze

The trees layer now draws billboards (12-triangle crossed quads, alpha MASK, one shared `billboards.png`) beyond about
800 m and the low-poly models only inside it; at the Huelva 50 km start view this took the frame from 54 M to 8.9 M
triangles and from 25–30 ms to 8–10 ms of GPU. Nothing is needed in Godot for it. Optional:

* A Y-axis billboard shader on the billboard material (name `tree_billboard`, set with `for_each_tile` as for water)
  would turn the quads to face the camera; at their distances the crossed quads are hard to tell from it.
* The ~7 s "Not responding" at every start is the `VolumetricClouds` node building its 3D noise textures with
  `FastNoiseLite` in `_ready()` on the main thread (without the node the first frame comes at 1.7 s instead of 8.5 s).
  Build the noise once and save it as a resource to load afterwards, or build it on a `WorkerThreadPool` task and
  enable the clouds when it is done.
