# Water layer: what it contains and how to render it (Godot)

`spain-tiler water` writes a separate layer of water surfaces, `water/tileset.json`, next to terrain, buildings and
trees. It is there so an engine can draw water with its own material (waves, reflections, flow) instead of the
orthophoto baked into the terrain.

```
spain-tiler water --ws ws/manzanares --out tiles/manzanares [--waterways river canal stream] [--surface-offset 0.3]
spain-tiler assemble --out tiles/manzanares      # adds the layer to the root tileset.json
```

`run_pipeline.ps1` runs it between `trees` and `assemble`.
For Manzanares: 22 standing bodies (Embalse de Santillana and 21 ponds) and 4 river lines, 54,817 triangles in 66 tiles.

## 1. What is in the tileset

### Root `tileset.json`: every layer says what it is

Each layer is a 3D Tiles 1.1 *group*. Its content points at the group, and the group says which material family to use:

```json
"schema": { "id": "spain_layers", "classes": { "layer": { "properties": {
    "name": { "type": "STRING" }, "material": { "type": "STRING" }, "is_water": { "type": "BOOLEAN" } } } } },
"groups": [
  { "class": "layer", "properties": { "name": "terrain",   "material": "terrain",  "is_water": false } },
  { "class": "layer", "properties": { "name": "buildings", "material": "building", "is_water": false } },
  { "class": "layer", "properties": { "name": "trees",     "material": "tree",     "is_water": false } },
  { "class": "layer", "properties": { "name": "water",     "material": "water",    "is_water": true } }
],
"root": { "children": [ ..., { "content": { "uri": "water/tileset.json", "group": 3 }, ... } ] }
```

### `water/tileset.json`

* Tileset metadata (class `water_layer`): `material = "water"`, `surface_offset_m`, `uv_origin`, and the number of standing
  and flowing bodies. `asset.extras` repeats these values for clients that ignore 3D Tiles metadata.
* One contentless root with leaf tiles at level 15 (about 600 × 470 m). Water has no LOD: a tile is the full-detail surface.

### Each water `.glb`

| what | content |
|---|---|
| `POSITION` | the water surface, RTC: node translation = tile centre (glTF y-up, as in the other layers) |
| `NORMAL` | ellipsoid up at the vertex (the surface is level) |
| `TEXCOORD_0` → Godot `UV` | **metres east, north** of `uv_origin` (EPSG:25830, `[423000, 4506000]` for Manzanares). The same origin is used in every tile, so wave patterns continue across tile borders. *v grows northward* (it is not image space) |
| `TEXCOORD_1` → Godot `UV2` | **unit flow direction** (east, north) on rivers, `(0, 0)` on lakes and reservoirs |
| `_FEATURE_ID_0` + `EXT_mesh_features` (label `water`) | one feature per water body |
| `EXT_structural_metadata` table, class `water` | `osm_id`, `name`, `water_type` (`standing` / `flowing`), `waterway` (OSM `waterway=*`), `level_orthometric` (m above REDNAP; mean along the channel for rivers), `width` (rivers, else −1), `area_m2` (lakes, else −1) |
| materials | `water_standing` and/or `water_flowing`, only those the tile uses. Semi-transparent dark blue PBR (`alphaMode: BLEND`) so plain clients still show water, plus `extras: { "water": true, "water_type": ..., "surface_offset_m": 0.3 }` |

### Heights

* **Standing water** is flat at the body's level: the median of the DEM inside the polygon (MDT05 is hydro-flattened
  over water, so this is the water level at LiDAR time). It is level in orthometric heights, so it follows the geoid,
  not the ellipsoid.
* **Rivers** follow the channel downhill: each 10 m cross-section takes the lowest DEM height across the river's width
  and is never higher than the section upstream.
* Every surface sits **0.3 m above** that level (`surface_offset_m`); otherwise it would z-fight the terrain, which is flat at
  the same height. Banks that rise above the level cover the water, **so the shoreline comes from the terrain**.
* **There is no bathymetry.** Under the water, the terrain *is* the water surface, 0.3 m below. Depth-based effects
  (shore foam from the depth buffer, colour by depth, refraction) see 0.3 m of water everywhere and will not work. Use a
  fixed water colour and keep the opacity high (≥ 0.85): the photo under the water is from a 2023 drought and shows dry shore.

## 2. Godot: give water tiles a water shader

The loader in `3D-Tiles-For-Godot` turns every glTF material into a `StandardMaterial3D`. It passes `TEXCOORD_0` to `UV`
and `TEXCOORD_1` to `UV2` unchanged, and copies each tile's property table into the `Cesium3DTile` node. That is
enough to find water tiles and swap their material **without changing the extension**.

### Option A: no extension change (tested)

Only water tiles have a `water_type` column in their property table, and a water tile holds nothing but water,
so the whole tile can take the material override:

```gdscript
# on any node, e.g. next to the CesiumGeoreference
@export var tileset: Cesium3DTileset
@export var water_material: ShaderMaterial   # with water.gdshader below

func _ready() -> void:
	tileset.set_for_each_tile_func(_on_tile)   # called for every rendered tile, each frame

func _on_tile(tile: Cesium3DTile) -> void:
	if tile.material_override == water_material:
		return
	if tile.get_table_count() > 0 and tile.get_structural_metadata().has("water_type"):
		tile.material_override = water_material
```

This works with the single root `tileset.json`, so you need no extra `Cesium3DTileset` node. It was checked in Godot 4.7.2 with
`scenes/cdb_tileset.tscn`: the water tiles get the shader, and terrain, buildings and trees are left alone.

Alternative: use a second `Cesium3DTileset` whose `url` is `water/tileset.json` and override every tile it spawns. Then the
root tileset must not also load water: load the layers as separate tilesets, or remove the water child from the root.

### Option B: small extension changes (cleaner, for later)

1. Keep the glTF material name and `extras` on the Godot material: `material->set_name(gltfMaterial.name)` and
   `set_meta("extras", …)` in `create_material`. A material named `water*` can then be swapped per surface, which also
   works for mixed tiles.
2. Expose 3D Tiles metadata: group and tileset metadata from cesium-native (`TilesetMetadata`, content `group`). Then
   `is_water` / `material` from the root `tileset.json` can drive the choice per layer, with no table lookups.
3. Generate tangents for meshes with `TEXCOORD_0` (`SurfaceTool.generate_tangents`), so water shaders can use
   `NORMAL_MAP` instead of the derivative frame below.

### Example shader (`water.gdshader`)

Procedural waves in metres, flow along `UV2` on rivers (two-phase flow map), and waves fading out with distance so there is
no moiré. It needs no textures. Swap `wave_slope` for normal-map samples at `UV / tile_size` if you have water normal maps.

```glsl
// Water for the spain-tiler water layer.
// UV  = metres east/north from the layer's uv_origin (continuous across tiles)
// UV2 = unit flow direction (east, north); (0, 0) on lakes and reservoirs
shader_type spatial;
render_mode blend_mix, cull_back, depth_draw_always, specular_schlick_ggx;

uniform vec3 water_color : source_color = vec3(0.05, 0.17, 0.21);
uniform float opacity : hint_range(0.0, 1.0) = 0.9;
uniform float roughness_value : hint_range(0.0, 1.0) = 0.04;
uniform float wave_strength = 0.12;  // slope of the waves
uniform float wave_length = 9.0;     // metres
uniform float flow_speed = 0.8;      // m/s along UV2 on rivers
uniform float flow_cycle = 4.0;      // s, flow-map phase length

varying vec2 flow;

void vertex() {
	flow = UV2;
}

// Slope (d height / d east, d height / d north) of a few directional sine waves, p in metres.
vec2 wave_slope(vec2 p, float t) {
	const vec2 dirs[4] = vec2[4](vec2(1.0, 0.25), vec2(-0.6, 1.0), vec2(0.35, -1.0), vec2(-1.0, -0.4));
	const float scales[4] = float[4](1.0, 0.63, 0.41, 0.27);
	vec2 s = vec2(0.0);
	for (int i = 0; i < 4; i++) {
		vec2 d = normalize(dirs[i]);
		float k = 6.2831853 / (wave_length * scales[i]);
		float w = sqrt(9.81 * k);  // deep-water dispersion
		s += d * k * scales[i] * cos(dot(d, p) * k - w * t);
	}
	return s * wave_strength * 0.25;
}

void fragment() {
	vec2 p = UV;
	vec2 slope;
	if (dot(flow, flow) > 0.25) {
		// rivers: two-phase flow map so the pattern moves downstream without stretching
		float t0 = fract(TIME / flow_cycle);
		float t1 = fract(TIME / flow_cycle + 0.5);
		vec2 s0 = wave_slope(p - flow * flow_speed * t0 * flow_cycle, TIME);
		vec2 s1 = wave_slope(p - flow * flow_speed * t1 * flow_cycle + vec2(17.0, 31.0), TIME);
		slope = mix(s0, s1, abs(t0 * 2.0 - 1.0));
	} else {
		slope = wave_slope(p, TIME);
	}
	// Fade the waves out where a pixel covers a large part of a wavelength (no moire in the distance).
	float footprint = length(fwidth(UV));
	slope *= 1.0 - smoothstep(wave_length * 0.08, wave_length * 0.35, footprint);
	// Tangent frame from screen-space derivatives (the tiles carry no tangents).
	vec3 n = normalize(NORMAL);
	vec3 dp1 = dFdx(VERTEX), dp2 = dFdy(VERTEX);
	vec2 du1 = dFdx(UV), du2 = dFdy(UV);
	vec3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
	vec3 east = dp2perp * du1.x + dp1perp * du2.x;
	vec3 north = dp2perp * du1.y + dp1perp * du2.y;
	float inv = inversesqrt(max(max(dot(east, east), dot(north, north)), 1e-20));
	NORMAL = normalize(n - (slope.x * east + slope.y * north) * inv);

	ALBEDO = water_color;
	METALLIC = 0.0;
	ROUGHNESS = roughness_value;
	SPECULAR = 0.5;
	ALPHA = opacity;
}
```

## 3. Known limits

* **Far shoreline**: water has no LOD, but terrain does. Far away the terrain is coarser (up to 2 m mesh error at
  level 12), so low banks can drop under the water plane and the edge looks stepped along terrain tile borders. Since
  the terrain errors were retuned (journal decision 28), this only shows several kilometres away. A lower
  `maximum_screen_space_error` on the tileset pushes it further out.
* **Sources**: only OSM. Standing water comes from `natural=water` polygons. Rivers and canals are included by default;
  streams are not, because most in La Pedriza are dry, narrow, and under tree canopy (`--waterways river canal stream` adds them).
  OSM widths are defaults where untagged (river 15 m, canal 8 m, stream 3 m).
* **Water level** is the LiDAR-time level (PNOA-LiDAR 2008 to 2015), not the current reservoir level.
* The terrain's land-cover class texture still marks water pixels (class `water`, `is_water = true`). Use it if you also want
  to shade the terrain under or along the water differently.
