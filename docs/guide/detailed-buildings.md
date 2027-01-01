# Detailed buildings made with Blender

Optional: a district of the area with the buildings, streets and ground of the Blender generator.

The buildings come in two kinds, chosen with an argument (and in atlas):

```
.\run_pipeline.ps1 ... -Buildings simple     # the default: extruded footprints with facade textures, no Blender
.\run_pipeline.ps1 ... -Buildings blender -District regions\es\districts\madrid_latina.json
```

With `blender`, a **district** of the area (everything within some distance of a point) gets the buildings, streets and ground of
[blender_procedural_generation](https://github.com/Sanmopre/blender_procedural_generation); everything around it keeps
the simple buildings. A district may be as large as a city: it is planned as a whole and built in blocks of 100 m, several at
a time, so every building exists once and a stop loses nothing that is finished. Without `-District` it is the middle of the area. It needs Blender 5.3 (`-Blender <exe>` if it is not found).

```mermaid
flowchart LR
    WS[("Workspace")] --> D["tools/district.py"] --> G["generator<br/>(submodule, Blender)"] --> P[("ws/.../detail/&lt;name&gt;/<br/>district.json, blocks/*.glb,<br/>blocks/textures")]
    P --> T["tiler district"] --> L["district/tileset.json"]
```

- The step `blender` writes a package into the workspace, and `tiler district` cuts it into tiles. The global option `--detail all`
  (or a list of names) makes the other layers leave the district's buildings, roads, trees and furniture out and lower the
  terrain below it. Without the option the packages are ignored, so both kinds can be made from one workspace.
- A district file has `name`, `center` (CRS metres or `[lon, lat]`), `radius`, and optionally `middle`: the width in metres of a ring
  around it that is built the same way but without the closest level of detail, so that the change to the simple buildings lies
  farther away (default 150, 0 for none). Also optional is `style`: a style of the generator
  or a file such as `regions/es/styles/madrid_centro.json`. Without a style the area types drawn in atlas are used.
- What the map says about a building goes along: height, roof height, shape, material and colour, courtyards, its name, and what
  it is (church, market, town hall, palace, theatre...), from its type or its name. The generator gives those a fitting design on
  their real outline, not a copy of the real building. Stairs, bridges and roof shapes come from the same map data.
- Roofs have the cover, the colour and the heights that the aerial photo and the city's map show ([Roofs as they are](buildings.md#roofs-as-they-are)),
  the same as the simple buildings around the district.
- The geometry of a district is always packed (`EXT_meshopt_compression`, rounded to half a millimetre), and larger pieces that
  repeat (plants, air conditioners, cars) lie once in `district/assets/`, for all tiles that show them.
- **Every building keeps its identity.** The tiles carry a feature id per building (`EXT_mesh_features`, `EXT_instance_features`) with its
  properties (`EXT_structural_metadata`: `ref`, `state`, `name`, `use`, `height`, `levels`, `year_built`), and `district/buildings.json` lists all
  of them with their outlines. `asset.extras.digital_twin.buildings` in the root `tileset.json` names the lists.
- **Damaged and collapsed buildings**: `district/states/<ref>_<state>.json` is a small tileset with one building after an explosion. The main
  tileset does not refer to them, so they cost nothing until a client such as Iris leaves the intact building out and loads one instead. They take disk
  space (La Latina, 103 buildings: 600 MB, the rest of the district 210 MB). `"states": false` in the district file leaves them out.
- `--ktx2` is recommended: a district has a few hundred pictures and they take four times less video memory compressed. The first run
  encodes them (minutes), later runs reuse them.
- The generator is the submodule `external/blender_procedural_generation`, used at the version recorded here: the same versions
  make the same district again. `-UpdateGenerator` (`--generator newest`) takes the newest one of its main branch instead. Both
  sides carry a **contract number** (here `contract/generator.json`, there `scripts/district.py --contract`): a version that speaks another one is not taken. To
  record a newer version: `git submodule update --remote`, run `pytest tools/tests`, commit.
