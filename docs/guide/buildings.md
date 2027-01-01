# Buildings, plots and landmarks

The simple buildings of the tiler, their looks, what stands on the plots, and your own models.

## Buildings from Catastro and OSM

OSM buildings are traced by volunteers: Huelva city has 4,091 of Catastro's 10,210, and 11 % of them have a
height. The Catastro (INSPIRE Buildings, Dirección General del Catastro) has every building, split into parts with
their own floor count. `spain-fetch fetch` gets the zip of every municipality whose box meets the AOI (one per
municipality, found from the service's ATOM feeds; Madrid is 117 MB) and the build step `catastro` combines the two
into `osm_buildings`:

* **Geometry and floors from Catastro.** The parts of a building with the same floor count become one volume, so a
  6-floor block with a 2-floor wing is two prisms. Underground parts are left out; over 60 floors is a data error.
* **Names and types from OSM.** An OSM building at least half covered by Catastro is merged into the Catastro
  building it overlaps most: its name, its type when it says more than `yes` (church, school, stadium), its
  `height` and `roof:shape` when the Catastro building is a single volume (towers, churches: floors say little).
* **Both kept where only one has it.** OSM buildings Catastro lacks stay (new buildings; Navarra and the Basque
  Country have their own cadastres and are not in this service); Catastro buildings OSM lacks are added, typed from
  their use (residential with one dwelling → house, more → apartments, industrial, office, retail, public).

The building metadata gains `source` (osm, catastro, catastro+osm), `cadastre_ref`, `cadastre_use`, `cadastre_condition`,
`year_built`, `dwellings`, `floors_below`, `osm_ref`, and `height_source` = `catastro`. Around the Bernabéu:
37,500 Catastro buildings (248,469 parts) became 108,728 volumes; 21,134 OSM buildings were merged, 572 kept, and
only 465 heights still come from the profile (before: about 17,000). Without Catastro files the step leaves the
OSM buildings as they are.

## Building profiles: rural, town, metropolis

Most OSM buildings in Spain have no height: 90 % in Huelva, 80 % around the Bernabéu. How they are filled in, and
how much detail they get, depends on the kind of area, set by polygons in [regions/es/zones/zones.geojson](../../regions/es/zones/zones.geojson)
(`"profile": "metropolis"`; later polygons win; edit it in any GeoJSON editor) and defined in
[regions/es/zones/profiles.json](../../regions/es/zones/profiles.json). Outside every polygon the `default_profile` applies (`town`), or
`--profile` (`run_pipeline.ps1 -BuildingProfile metropolis` for a whole area). Without `--profiles` the layer is
built as before.

| profile | untagged buildings | details |
|---|---|---|
| `rural` | 1-2 floors (sheds, barns, farm buildings 1) | none |
| `town` | 6 m, as before | the same on blocks of flats, shops, offices and hotels of two floors and more, with fewer shops and AC units |
| `metropolis` | 5-8 floors (similar within a block); offices, hotels, hospitals 6-10; free-standing houses under 220 m², `house`, `terrace` 2-3; schools, stations and malls 2-4; kiosks and sheds 1 | flat roofs with a parapet and coping, cornices, stair and lift housings, solar panels; balconies (4 patterns, 4 railing styles), an entrance with portal, door, canopy and step, shopfronts with awnings or signs, AC units, water tanks and antennas |

A zone can also carry a `style`, a type of town drawn in atlas under "Area types". The detailed Blender buildings use the style
itself; the simple ones of this layer use the profile that `styles` in `profiles.json` gives it, unless the zone names a `profile`.
It gets the detailed buildings unless it says `"buildings": "simple"` ([which ground is detailed](detailed-buildings.md)).
`transition_m` and `mix` blend both sides of a border: each building is looked up at a point displaced by a hash of its
`osm_id`, up to half the transition, so buildings of both types stand side by side and every tile agrees. The rule is the same
in `tiler/src/building_profiles.cpp`, `tools/atlas/style_zones.js` and `scripts/style_map.py` of the generator, and the shared cases in
`tools/atlas/tests/style_map_vectors.json` test it in each (`node --test tools/atlas/style_zones.test.js`, `ctest`).
Zones with only a `profile` keep their hard border, as before.

Every other building gets the parts of its kind close up. Houses: a door between the windows, sometimes a small roof over it, chimneys, an
aerial. Halls: roller doors, a side door, a concrete foot, rooflights and vents. Churches: a portal with steps, a round window, buttresses,
narrow windows and a bell gable; their towers are closed up to the bells ([false objects](false-objects.md)). All have gutters and downpipes. Pitched roofs stand out 0.4 m over the walls, except where another
building touches them.

### Façades by age

A façade is a picture with its relief and its roughness (`assets/textures/facades`, 37 of them, made by `tools/facades.py` from CC0 materials
of Poly Haven). The rules of `textures.json` choose it by use, profile and **year of construction**: up to 1900 rendered walls with tall windows,
then carved stone and neo-Mudéjar brick, plain post-war brick, the brick and ceramic blocks of the sixties and seventies, corner windows and
awnings of the eighties and nineties, and white, stone or ceramic cladding of today; offices go from stone to ribbon windows to curtain walls; villages
have whitewash, granite or rubble. The year comes from the Catastro (`year_built`); without it a year is guessed from the profile, the same for neighbours.
Each wall gets its own paint within what is usual for its façade, dirt under the sills and at the foot, and some windows an awning or a glazed balcony.

The material carries `extras.facade`: `[windows across, storeys, sill, head, width, metres across, metres up, rooms]` of its picture (sill, head and width as parts
of a bay and a storey). A client can put a room behind each window with it; Iris does.

Floors come from the first matching rule (OSM type, footprint area, free-standing or not). OSM `height` and
`building:levels` always win, and the metadata says which was used (`height_source`, `profile`). Balconies, doors
and shops go only on walls with no building in front of them (no balconies on party walls), centred on the
facade texture's windows. Facades and roofs per profile: the `profiles` key of the rules in
`assets/textures/textures.json` (metropolis: brick and plaster blocks of flats with flat roofs, even when large).
The rooftop parts seen from afar are in the building tiles. Balconies and the other small parts are in level-16
detail tiles, added within about 440 m at 1080 px (`--details-error 10`): 9.4 M triangles for the 16,500 detailed buildings
around the Bernabéu, about 1 M loaded at a time.

![Madrid, Chamberí, with the metropolis profile: a render of the generated building tiles](../images/madrid_metropolis.jpg)

### Roofs as they are

The build step `roofs` looks at every roof in the aerial photo and writes what it sees into the workspace; the simple buildings and the Blender
districts both use it.

* **Where the roof is in the picture.** In a photo that is not a true orthophoto, roofs stand beside their outline on the map, farther the higher they are. The
  step measures that slant for each place, by moving the outlines until they fit edges in the photo, and reads every roof at its own spot.
* **Colour and cover** (`roof_kind`, `roof_rgb`). Shadows are left out. A roof with several colours is divided, so a tiled roof keeps its grey terrace. The kinds are clay
  tiles, slate, metal sheet, concrete, gravel, red terrace, white and green; each is drawn with the picture of that material in the colour of the photo.
* **Shape** (`roof_eave`, `roof_rise`, table `roof_faces`). Tiles and slates slope, and so do steel roofs over halls, unless lidar or the map says otherwise. The slopes follow the real
  outline, with courtyards, wings and party walls, and metadata calls them `complex`. Ridges are worked out from the outline, not seen: with lidar points the
  pitch is measured, without them it is usual for the cover.
* **Levels in Madrid.** The city's 1:1000 map has an outline and a height for every level of every roof. The source `city_roofs` gets the districts that the area
  touches, and the build step of the same name makes one piece per level: setbacks, lift houses and courtyards are where they are. The map is from
  2013; buildings that are newer, or that changed since, keep the cadastre's. Another city gets the same with a file `raw/city_roofs/<city>.gpkg`, layer `pieces`, with `z` in metres above the sea.

A roof that lies in the shade altogether, or that the photo does not have, gets the roof that its use and age suggest, as before. For an existing
workspace: `spain-fetch fetch --ws <ws> --only city_roofs`, `spain-fetch build --ws <ws> --steps osm`, and the tiler's layer `buildings`.

## Swimming pools, walls and fences

The build step `plots` places swimming pools and closes plots; `tiler pools` and `tiler plots` draw them.

* **Pools are measured.** Catastro's buildings zip also lists every open-air pool it knows (`otherconstruction`), and OSM adds the ones only it has
  (`leisure=swimming_pool`). Indoor pools and those on a roof are left out. The terrain is cut out over each one, so it is a real basin: a
  mosaic floor that falls to the deep end, water above it, edge stones, and a paved terrace that is level on a slope, with a ladder,
  sunloungers and parasols where there is room. Depths, tiles and paving are invented.
* **The plot lines are real, what stands on them is a guess.** The source `parcels` (Catastro INSPIRE Cadastral Parcels, one zip per municipality)
  has the lines. No source says whether a plot is closed or how, so rules decide it from the buildings on it: houses with a
  garden, newer blocks of flats and any with a pool, workshops, schools, and farms with a pool are closed; town houses that fill their plot, old
  estates on open lawns, empty plots and fields stay open. Neighbours in the same block often look alike.
* **Kinds.** Low walls with railings or a hedge, plastered and stone walls, blockwork with mesh, welded mesh with or without a hedge, steel sheet,
  timber posts with wire; car gates and doors on the street side, where a drive comes in if the map has one.
* **Nothing overlaps.** Borders keep clear of buildings, streets, water, pools and the barriers mapped in OSM (`tiler barriers`). A service road
  or track gets a gate as wide as itself where it ends in a plot, and stays open where it passes through or along one. A border
  between two closed plots is drawn once, and trees and street furniture keep off all of them.

The rules and the mix of kinds are the tables `STYLES` and `use_of` in [plots.py](../../fetch-core/src/fetch_core/build/plots.py). Another country gets the same by
writing the layers `parcels` (`ref`) and `cadastre_pools` (`id`, `ref`) in a build step of its own; without them there are OSM's pools and no estimated borders.
For an existing workspace: `spain-fetch fetch --ws <ws> --only catastro,parcels`, `spain-fetch build --ws <ws> --steps osm`, then the tiler's layers
`plots`, `pools`, `terrain`, `trees`, `furniture`, `query` and `assemble`.
Detailed districts made with Blender bring their own ground and keep neither.

## Landmarks

Famous buildings replace what the pipeline generates at their spot. [regions/es/landmarks/landmarks.yaml](../../regions/es/landmarks/landmarks.yaml) lists them:

| where | landmarks |
|---|---|
| Madrid | Santiago Bernabéu, Metropolitano, Las Ventas; the towers Moeve, PwC, Cristal, Emperador and Caleido, Puerta de Europa, Torre Picasso, Torrespaña, Faro de Moncloa; Palacio Real, Almudena, San Francisco el Grande, Puerta de Alcalá, Palacio de Cibeles, Metrópolis |
| Manzanares el Real | Castillo de los Mendoza |
| Seville | Cathedral and Giralda, Torre del Oro, Plaza de España, Setas, Torre Sevilla |
| Huelva | Monumento a la Fe Descubridora |
| Toledo | Alcázar, Cathedral, San Juan de los Reyes, Puerta de Bisagra |
| Granada | Alcazaba, Nasrid palaces and palace of Charles V in the Alhambra, Cathedral |
| Córdoba | Mosque-Cathedral, Torre de la Calahorra |
| Valencia | Cathedral with the Micalet, Torres de Serranos, Torres de Quart, Lonja de la Seda; Palau de les Arts, Hemisfèric, Museu de les Ciències, Umbracle and Àgora |
| Barcelona | Sagrada Família, Torre Glòries, Arc de Triomf, W hotel, Hotel Arts, Torre Mapfre, Columbus monument, the two towers of the port's cable car |
| Bilbao | Guggenheim Museum, Torre Iberdrola, San Mamés |

They are not files but **drawings**: each has a script in `regions/es/landmarks/models/` that builds it from walls with real openings, columns, roofs and domes
(the kit is [modelkit.py](../../fetch-core/src/fetch_core/build/modelkit.py)) over the outlines and heights that OpenStreetMap has of it (`outlines.json`, written by
`tools/landmark_outlines.py`). They show the shape and the character of the building, not every detail, and no logos. A new one is a function:

```python
from fetch_core.build.modelkit import *

def make(m):
    ring = m.outline("my_tower")["parts"][0]["rings"][0]           # or any ring of (x, y) in metres, x east, y north
    window = Window(1.2, 2.4, "round", reveal="stone", hood="cornice")
    m.fronts("brick", ring, 0, 12, [(1.0, window, 3.0), (6.0, window, 3.0)])     # two rows, a window every 3 m
    m.pitched("tile", ring, 12, 25, eaves=0.5)
```

### Your own 3D models

A model made by hand (or a photogrammetry capture) goes into the same list, with its file beside it:

```yaml
landmarks:
  - id: stadium
    name: My stadium
    model: models/stadium.glb         # .glb / .gltf; .blend / .fbx / .obj / .dae are converted with Blender; .py draws it
    anchor: {lon: -3.688273, lat: 40.453055}
    heading_deg: 4                    # turns the model clockwise
    scale: 1.0                        # or fit_length_m: 240
    origin: base_centre               # the middle of the model's base goes on the anchor (or: model)
    ground: terrain                   # or {ortho: 693.0} / {ellipsoidal: 744.1}
    height_offset_m: 0
    replace:
      footprint: auto                 # the model's outline (a script may set m.footprint) grown by buffer_m, or a GeoJSON file
      buffer_m: 5
      drop: [buildings, trees, furniture, roads]   # also barriers, plots, pools
      terrain: flatten                # level the ground under it (or none)
    visible_from_m: 4000
    license: CC-BY-4.0
    attribution: "Model by ..."
```

Model with X east, Y north, Z up, in metres (Blender's glTF export then writes the axes 3D Tiles expects), or
fix the scale and heading here. Every area takes the landmarks anchored inside it: `spain-fetch build` (step
`landmarks`) converts and measures the models, levels the ground under the footprint and records them in the
workspace database; the land cover paints the footprint built-up (no trees); `tiler landmarks` copies each
model into a `landmarks` layer, placed by its tile's transform, with its name and licence as tile
metadata (shown on click in the viewer) and its credit in `ATTRIBUTION.txt`; buildings, trees, furniture and
roads leave out what lies in the footprint. After editing the file: `spain-fetch build --ws <ws> --steps
landmarks` (land cover and building heights follow), then the tiler layers. Low-resolution areas leave out
landmarks inside the full areas they exclude.
