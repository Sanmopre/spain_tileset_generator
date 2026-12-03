# Improvements: better trees and buildings

Today the trees are three procedural low-poly shapes (cone, sphere crown, shrub) with vertex colours. Buildings are
flat-roofed extrusions with one vertex colour per OSM `building=*` type. This note proposes an `assets/` folder of tree
models and a `textures/` set for building walls and roofs. It covers what the tiler, the tileset and the Godot loader
would each need.

**Status (journal decision 29):** trees are implemented: §1 as `assets/trees` with `trees.json`, written by
`tools/import_tree_assets.py`; §2.1 option 1 (REPLACE); §2.4 shared assets by external URI, verified in Godot.
Building textures (§3.1) are implemented too (journal decision 30): `assets/textures/textures.json`, written by
`tools/import_textures.py`, shared by external URI.
Pitched roofs (§3.2) as well (decision 31): a plane envelope over the minimum-area rectangle, not a straight skeleton.
A road layer (decision 32) and a street furniture layer (decision 33) were added too.
Still open: species from MFE (§2.2), LiDAR positions, `_TINT` (§2.3), impostors, straight-skeleton roofs for complex
footprints, roof overhangs, Catastro (§3.3).

## 1. Assets folder (input to `spain-tiler`)

```
assets/
├── LICENSES.md                      # source, author and licence of every file; copied into ATTRIBUTION.txt
├── trees/
│   ├── trees.yaml                   # species -> models, size, where it grows
│   ├── pinus_sylvestris/
│   │   ├── lod0.glb                 # ~1,500–3,000 tris, alpha-masked leaf cards
│   │   ├── lod1.glb                 # ~150–300 tris
│   │   └── impostor.glb             # 2–3 crossed quads with a baked texture
│   ├── quercus_ilex/ ...            # encina
│   ├── quercus_pyrenaica/ ...       # rebollo
│   ├── juniperus_oxycedrus/ ...     # enebro
│   └── shrubs/cistus/ ...           # jara, retama, cantueso
└── textures/
    ├── textures.yaml                # texture set -> real size in metres, building types, wall/roof
    ├── facades/
    │   ├── plaster_white_2f/        # albedo.jpg, normal.jpg, orm.jpg (occlusion, roughness, metallic)
    │   ├── granite_village/         # typical of the Sierra de Guadarrama
    │   ├── brick_apartments/
    │   └── metal_industrial/
    └── roofs/
        ├── clay_tile_arabic/        # teja árabe, the usual roof in the area
        ├── concrete_flat/
        └── metal_sheet/
```

* **Sources with clear licences**: CC0 packs (Quaternius, Kenney, Poly Haven, ambientCG) are enough for a first set.
  Species-correct Mediterranean trees may need to be commissioned or made with a tree generator (Blender Sapling, EZ-Tree).
  The tileset already has to carry attribution (ODbL, CC BY), and `LICENSES.md` would add the asset lines to it.
* **Manifests, not code**: the tiler reads the YAML, like `classes.yaml`. Adding a species or a facade is then a data change.
  Example:

```yaml
# assets/trees/trees.yaml
species:
  pinus_sylvestris:
    models: { lod0: pinus_sylvestris/lod0.glb, lod1: pinus_sylvestris/lod1.glb, impostor: pinus_sylvestris/impostor.glb }
    model_height_m: 18          # the height the model is built at; instances scale from it
    height_range_m: [10, 25]
    classes: [forest]           # land-cover classes where it can be placed
    weight: 0.5                 # share within those classes when no species data exists
```

```yaml
# assets/textures/textures.yaml
facades:
  plaster_white_2f:
    size_m: [4.0, 6.0]          # one texture repeat covers 4 m of wall by 2 floors of 3 m
    floor_height_m: 3.0
    building: [house, residential, detached, terrace, yes]
roofs:
  clay_tile_arabic:
    size_m: [3.0, 3.0]
    building: [house, residential, detached, terrace, church, yes]
```

## 2. Trees

### 2.1 Models and LOD

The distance LOD added in journal decision 28 (levels 11, 13 and 15, refine ADD) maps naturally onto model LODs:

| tile level | share of trees | drawn from | model |
|---|---|---|---|
| 11 | 1/16 | ~20 km | `impostor` (crossed quads, about 4–8 tris) |
| 13 | 3/16 | ~7 km | `lod1` (low poly) |
| 15 | the rest | ~2.5 km | `lod0` (full model) |

One catch: with ADD, a tree in the level-11 tile is drawn as an impostor even when the camera is right next to it. The
fixes, from simplest:

1. **Swap with REPLACE.** Every tile holds *all* its trees, coarse levels with cheaper models, and the children replace them.
   This is a clean switch, but the coarse tiles get heavy (a level-11 tile holds every tree in about 100 km²). A per-level share
   keeps it bounded: level 11 still holds only 1/16 of the trees, and its children hold those same trees again at full detail.
2. **Shader crossfade.** Keep ADD, and have each coarse model fade out under its children's distance (per-instance distance fade in
   the material). This needs the client's help.

Option 1 is the portable one, because any 3D Tiles client handles it correctly. It is the recommended choice.

### 2.2 Where trees stand and how tall they are: real data instead of random scattering

Today positions are Poisson-disc samples weighted by the land-cover density. Two public datasets would make the forest
match the real one:

* **Mapa Forestal de España (MFE25 / MFE50, MITECO)**: forest polygons with the dominant species and their share. They
  drive `trees.yaml` species directly (planned as v2 in the journal).
* **PNOA-LiDAR (CNIG)**: a canopy height model (surface model minus terrain) gives tree heights, and local maxima give
  **individual tree positions**. Each tree would stand where it really is and be as tall as it really is. CNIG publishes the
  point clouds and surface models (MDS). This is the biggest realism gain, and it fits `spain-fetch` as one more source.

### 2.3 Variation

* Random yaw and scale already exist. Add **per-instance tint** as a custom `EXT_mesh_gpu_instancing` attribute
  (`_TINT`, a small colour shift, for example drier crowns on south-facing slopes) and **lean** on steep slopes.
* Pick the species and model variant from a hash of the position, so it stays deterministic between runs, like the current seed.

### 2.4 File size: share models between tiles

Each tile `.glb` now embeds its own copy of the model meshes. With real models (about 100 KB each with textures), that multiplies by
thousands of tiles. glTF allows **external URIs** for buffers and images. Write the tree models once to
`tiles/<name>/assets/trees/` and reference them from each tile (`"uri": "../../../assets/trees/pinus_sylvestris/lod0.bin"`). The
tile then holds only the instance attributes.
*To verify*: that cesium-native and the Godot loader resolve relative external buffers and images inside tile content.
cesium-native's glTF reader supports external data, but our Godot file accessor has not been tested with it. Otherwise keep
the models embedded and accept the size, or use KTX2 and meshopt compression (M7).

## 3. Buildings

### 3.1 Repeating textures on the extrusions

The extrusion code (`extrude()` in `buildings.cpp`) knows every wall's length and height in metres, so UVs in metres are
straightforward:

* **Walls**: `u` = distance along the ring from its first vertex, `v` = height above the base, both divided by the
  texture's `size_m`. Each ring restarts `u` at 0, so textures don't stretch. `v` starts at **ground level** (ground_mean),
  not at the sunk base, so floors and windows line up with the terrain.
* **Floor alignment**: snap building heights to whole floors (`levels × floor_height_m`). Window rows then end at the top
  instead of being cut through. The OSM `building:levels` tag is used where present.
* **Roofs**: planar UVs in metres (east, north), rotated to the building's longest side (the minimum-area rectangle code
  already exists) so tile rows run along the ridge.
* **Sampler `REPEAT`** with mipmaps. One material per texture set, and walls and roof as separate primitives so they get different
  materials. A tile will usually use only 3–6 materials.
* **Picking a facade**: from `building=*`, then the land-cover context (village core vs industrial estate) and a hash of
  `osm_id` for variety within a type. The chosen set goes into the feature metadata (`facade`, `roof`) for picking and debugging.
* **Coarse boxes**: keep them untextured, coloured with each set's average colour (computed once from the texture), so
  the switch to textured footprints at about 3 km is not a colour jump.

Textures would be shared the same way as tree models (section 2.4): `tiles/<name>/assets/textures/...`, referenced by
relative URI, or embedded per tile if external URIs turn out not to work.

### 3.2 Roof shapes

Flat roofs are the main reason the town looks wrong. In this part of Spain almost all houses have gabled or hipped clay-tile roofs.

* **Hipped roofs from the straight skeleton** of each footprint (CGAL has `create_interior_straight_skeleton_2`). It
  works for any polygon, including L shapes and courtyards.
* **Gabled roofs** for simple rectangles (from the minimum-area rectangle), with the ridge along the long side.
* Use OSM `roof:shape` and `roof:height` when tagged. Otherwise choose by type and size: houses get hipped or gabled,
  industrial buildings flat or a low gable, apartments flat.
* With LiDAR (section 2.2), the surface model gives the real roof height and ridge direction per building.

### 3.3 Better footprints and heights

OSM has 358 buildings here, while the orthophoto shows many more. The **Catastro INSPIRE Buildings** service (WFS or ATOM
download) has every building in Spain, with footprints split into building parts and `numberOfFloorsAboveGround`. That gives
floors, and so heights, for almost all of them. This is the single biggest improvement to the town. It is noted as v2 in the journal.

## 4. What the Godot loader needs (3D-Tiles-For-Godot)

Checked in `CesiumGDModelLoader.cpp`: some of the above would not render well, or at all, without loader changes.

| need | today | change |
|---|---|---|
| Instanced trees | `EXT_mesh_gpu_instancing` is **flattened**: every instance is copied into one merged mesh (`build_tile_data` pushes one primitive per instance). Fine for 50-triangle trees, too heavy for real models (1,700 trees × 2,000 tris = 3.4M tris per tile) | create a `MultiMeshInstance3D` per instanced mesh, with transforms from the extension. Custom attributes (`_TINT`) go to MultiMesh custom data |
| Leaves (alpha mask) | `alphaMode: MASK` → alpha scissor: supported | none |
| Repeating textures | base-colour sampler wrap is honoured (`baseColorRepeat`), and `KHR_texture_transform` is baked into the UVs | none |
| Normal / roughness / occlusion maps | **not read**: `TileMaterialData` has only base colour and emissive | read `normalTexture`, `occlusionTexture` and `metallicRoughnessTexture`, and generate tangents (`SurfaceTool.generate_tangents`) when `TANGENT` is missing |
| Shared external buffers and images | untested | test relative URIs inside tile `.glb`s through `GodotFileAssetAccessor`, and cache shared images so one texture is uploaded once, not once per tile |
| Vertex colours | double sRGB conversion (see `godot project changes.md` §2) | set `FLAG_SRGB_VERTEX_COLOR` |
| Distance fade between tree LODs | n/a | only needed with ADD (section 2.1 option 2) |

## 5. Suggested order

| step | what | where | effort |
|---|---|---|---|
| 1 | Godot: MultiMesh for `EXT_mesh_gpu_instancing`, normal and ORM maps, the sRGB fix | Godot extension | medium |
| 2 | Wall and roof UVs in metres, `textures.yaml`, 4–6 facade and 3 roof sets, embedded per tile | `buildings.cpp` | small to medium |
| 3 | Hipped and gabled roofs (straight skeleton) | `buildings.cpp` + CGAL dependency | medium |
| 4 | `trees.yaml` + external models, 3 LODs, REPLACE switching per level | `trees.cpp` | medium |
| 5 | Shared assets by external URI (after verifying both clients) | tiler + Godot | small |
| 6 | Catastro buildings and MFE species as new `spain-fetch` sources | `spain-fetch` | medium |
| 7 | LiDAR canopy model: real tree positions and heights, roof heights | `spain-fetch` + tiler | large |

Steps 1 and 2 give the most visible change for the least work. Step 6 changes the town and forests more than any
model quality could, because it fixes *what* is there, not only how it looks.
