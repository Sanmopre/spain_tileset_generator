# Trees and farmland

Where the trees and crops come from and how they are drawn.

## Trees from the canopy: height, density and species

`spain-fetch build --steps forest` (also part of a full build; skipped for low-res workspaces) writes
`norm/forest.tif`, 2 m on the workspace grid, with three bands:

1. **Canopy height**, from the Meta / WRI global canopy height map v2 (~1.2 m, CC BY 4.0). Cloud-optimised GeoTIFFs
   in a public AWS bucket, read in windows: nothing to download by hand. Each 2 m cell takes the tallest sample in
   it, and the canopy over buildings is cleared, since the model takes some roofs for crowns. So is the canopy
   inside a hand-drawn land-cover override of a class other than forest or shrub (`regions/es/overrides/landcover/`, such as
   the cleared sand at CEUS), or the canopy would put back the trees the override removed.
2. **Species** of the stand: the number of a group or of a mix, from the Mapa Forestal de España 1:25.000 (MFE25,
   MITECO, CC BY 4.0). The groups are pine, other conifer, juniper, evergreen oak, deciduous oak, eucalyptus,
   riparian, small Mediterranean (olive, carob, strawberry tree), palm and other broadleaf.
3. **Canopy cover** of the stand (MFE25 `FCCARB`, %).

The stands come from the ministry's map service (source `mfe`: the forest map as of 2021, `iepnb.gob.es`) with up to three species each and
their shares. For work without network, or for another edition, the province files do too: download them from the
[MITECO download page](https://www.miteco.gob.es/es/cartografia-y-sig/ide/descargas/biodiversidad/mfe.html) (it asks for an anti-bot
check) into `data/mfe25/`, or point `SPAIN_MFE_DIR` at them. The step also writes the stands to the database as `forest_stands`.

How `tiler trees` uses `forest.tif` (turn it off with `--no-canopy`):

- **Canopy pixels of 3 m or more** become trees at the canopy's height. They are spaced by crown size (0.3 × height,
  1.5–6 m), at most `--canopy-max-density` (400) trees per hectare. Pixels on water, roads or snow never do.
- **Canopy pixels under 3 m** get no trees (shrubland keeps its bushes). This removes the trees that the land-cover
  densities used to scatter over open ground.
- **Species:** the MFE group chooses the model group (conifer or broadleaf), and gives a height where the canopy
  map has no data.
- **Which tree of the group:** a tree whose species is known gets a model of that species, else the closest one of its genus.
  For the others band 2 has a number that stands for a mix of species (`norm/forest.tif` in `manifest.json`, `species_groups`): the
  species of the forest map's stand by their shares, or, where there is no map, what is usual there
  (`spain_fetch/build/native_trees.py`: planes, limes and Japanese pagoda trees in the streets of Madrid, orange trees and
  jacarandas in Seville, holm and cork oaks in Extremadura, eucalyptus and oaks in Galicia). Neighbours are mostly of one species
  (120 m), and a species is only used at heights it grows to.
- **Where the canopy map has a gap,** the class density is scaled by the MFE cover.

In Bernabéu, 115,800 of the 128,554 trees came from the canopy map.

### Trees at a distance

From about 100 to 170 m on a tree is a picture. `tools/make_tree_assets.py` takes 64 of them, from all over the upper half of the sky
(hemi-octahedral, `scripts/tree_views.py` in the Blender generator): colour and cover in one file, and in another which way the leaves face and
how far they stand out. Iris draws a single card that turns to the camera, blends the three pictures nearest to its direction, and lights
them with the sun of the moment (its node `TreeViews`). For this a material has `extras.tree_views` and the card's corners in `TEXCOORD_1`:

| Key | Meaning |
|---|---|
| `grid` | pictures along a side (8) |
| `centre`, `radius` | the ball that every picture shows, in the coordinates of the model (glTF, Y up) |
| `colour`, `normal` | indices of the two textures; alpha of `colour`: how much the tree covers; `normal`: normals in the model's axes, alpha: height over the middle |

Other programs ignore that and show what the mesh is: three crossed cards with one of the pictures each.

In tiles that are only seen from 400 m on these materials are called `..._distant`: Iris then leaves out the exact depth of each tree, which
would cost much in a wood where hundreds of cards stand behind each other.

### Trees counted one by one

Madrid publishes each of the 800,000 trees of its streets and parks with place, species and height (source `city_trees`, a table of 75 MB
of which only the trees in the area are kept, in `raw/city_trees/madrid.geojson`). The build step `osm` puts them into `osm_trees`
(`counted` = 1) in place of the map's trees within 4 m, and the step `lidar` takes the crowns it sees between them for theirs. 99.7 % of
them have a model of their species or genus. Another city's list works too: points in WGS84 with `species`, `height` and `ref`, and a
`credit` at the top, as `raw/city_trees/<city>.geojson`; then `--steps osm`.

## Farmland: olive groves, vineyards, orchards and arable fields

The build step `crops` finds out what grows on every field and where each plant stands, and `tiler crops` draws it:

1. **Which crop.** Farmers declare what they grow for the EU farm payments; SIGPAC publishes it field by field (source `sigpac`),
   and it counts most. SIOSE AR names the crop of the other plots (codes 210 and 231 to 260), OpenStreetMap those where SIOSE maps
   no farmland. In the land cover, olive groves, vineyards and orchards have classes of their own (12, 13 and 14).
2. **Which plants.** The orthophoto is searched field by field (`fetch_core/build/planting.py`). Dark round spots are crowns:
   every olive, almond or fruit tree and every bush vine becomes a point with its own crown radius. Where a 32 m piece of the
   photo is one strong wave, the plants form rows (vines on wires, olive hedges); the rows are followed as lines, also where
   they bend, and end at tracks and gaps. So the plants of the tileset stand on the ones of the photo on the terrain.
3. **Heights** come from the crown radius and, per grove, from the canopy map (`forest.tif`).
4. **Arable land** gets its state from the photo's mean colour (green, ripe or bare), rows along its longest side, and one of
   the likely crops of that state: maize, sunflowers or alfalfa; wheat, barley or stubble; ploughed ground. The plants are
   tinted with the colour the field has in the photo.
   The ground of groves and vineyards gets clods, stones and dry grass close to the camera, in the colour of that ground.

The database gets the layers `crop_fields`, `crop_trees` and `crop_rows`. `tiler trees` leaves the ground of these plants alone
and puts no tree lower than 6 m of the canopy map on a grove.

Limits:

- The photo tells a green field from a ripe one, not wheat from barley: where nobody declared a crop, or the declared one does not
  fit the photo (they can be of different years), the species of arable land is a guess (always the same one for the same field). It shows the crop of the day of the flight.
- No plants are invented: a field of the map whose plants have been pulled out, or are too young to be seen, stays empty.
  Arable land of the map with trees or vines at even distances in the photo becomes a grove or a vineyard.
- When the WFS of SIOSE does not answer (its GetFeature has given error 503 for days), the fetcher reads the same polygons from
  the map service of the same data.

The models in `assets/crops` are made by `tools/make_crop_assets.py`: the trees with the tree maker of the Blender generator, in
the shapes trees have on farms, the vines and field crops there. Leaf and bark scans are from Poly Haven (CC0).
A 5 km2 area near Montilla (Córdoba, `regions/es/examples/montilla_aoi.geojson`) has 115,000 olive trees, 50,000 bush vines, 485 km
of vine rows and hedges, and 640 arable fields: 190 MB, 12 seconds of tiling after 4 minutes of reading the photo.

## The shared models: street furniture, trees, power, energy, masts, rail

`assets/models` (131 models) and `assets/trees` (34 trees and shrubs) are written by scripts, with every model at three levels of
detail. Level 0 is for a few tens of metres, level 1 keeps the outline, level 2 is a handful of faces. Faces that can never be
seen are left out, and small parts cast no shadow.

* `tools/make_model_assets.py [--only street,rail]` (1 min) draws them with the parts in `tools/models/`: `street.py`, `power.py`,
  `energy.py`, `masts.py`, `rail.py` and `farm.py`. `assets/models/furniture.json` says which model stands for which OSM tags, and how large it is.
* `tools/make_tree_assets.py` grows the trees: branches with sprays of scanned leaves, then coarser sprays, then two crossed pictures.
* A tile names the model and where its copies stand (`EXT_mesh_gpu_instancing`), so a model is stored and loaded once per layer.
  `tiler/src/models.hpp` reads the sets, `tiler/src/objmesh.hpp` puts the copies in the tiles.
* `tools/import_plot_textures.py` and `tools/import_textures.py` write the surfaces (scans of Poly Haven and ambientCG, CC0), with relief
  and, for walls, how shiny each part is.
