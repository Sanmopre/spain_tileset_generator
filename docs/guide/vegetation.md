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
2. **Species group** of the stand's dominant species (SP1), from the Mapa Forestal de España 1:25.000 (MFE25,
   MITECO, CC BY 4.0). The groups are pine, other conifer, juniper, evergreen oak, deciduous oak, eucalyptus,
   riparian, small Mediterranean (olive, carob, strawberry tree), palm and other broadleaf.
3. **Canopy cover** of the stand (MFE25 `FCCARB`, %).

MFE25 has no scriptable download (the MITECO download page asks for an ALTCHA anti-bot check; one zip per
region: `mfe_madrid.zip`, `mfe_andalucia.zip`...). Download the province files from the
[MITECO download page](https://www.miteco.gob.es/es/cartografia-y-sig/ide/descargas/biodiversidad/mfe.html) (zip,
shapefile or geopackage, kept as downloaded) into `data/mfe25/`, or point `SPAIN_MFE_DIR` at them. The step reads
every file there, clips it to the workspace, and also writes the stands to the database as `forest_stands`.

How `tiler trees` uses `forest.tif` (turn it off with `--no-canopy`):

- **Canopy pixels of 3 m or more** become trees at the canopy's height. They are spaced by crown size (0.3 × height,
  1.5–6 m), at most `--canopy-max-density` (400) trees per hectare. Pixels on water, roads or snow never do.
- **Canopy pixels under 3 m** get no trees (shrubland keeps its bushes). This removes the trees that the land-cover
  densities used to scatter over open ground.
- **Species:** the MFE group chooses the model group (conifer or broadleaf), and gives a height where the canopy
  map has no data.
- **Where the canopy map has a gap,** the class density is scaled by the MFE cover.

In Bernabéu, 115,800 of the 128,554 trees came from the canopy map.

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

## Realistic trees from EZ-Tree (test)

`run_pipeline.ps1 -Trees ez` draws the trees close up with models generated by
[EZ-Tree](https://github.com/dgreenheck/ez-tree) (MIT) instead of the stylized set: real branching, bark textures
and photographed leaf cards. `tools/import_ez_trees.py` makes them, once, into `assets/trees_ez` (same
`trees.json` format as `assets/trees`, so the tiler needs nothing new; Node.js and `cd tools && npm install` first):

* `tools/ez_trees/species.json` lists the models: an EZ-Tree preset, overrides (seed, where the branches start,
  leaf type) and a leaf tint. Now 3 pines, 2 oaks, 1 ash and 1 bush.
* Each model is cut to a triangle budget (2,500; 900 for bushes) by a search over cylinder detail, twig count and
  leaf cards per twig. The leaf area of the full preset is kept (fewer, larger cards), and the variant with the
  most cards wins. The presets themselves have about 3,500–22,000 triangles.
* Leaf cards are written once per side with normals pointing out of the crown, so a crown shades as one volume;
  COLOR_0 adds the tint and a simple occlusion (inner and lower leaves darker).
* Further out nothing changes: the low-poly proxies and billboards take their size and colours from these models.

Manzanares (437,251 trees): the trees layer is 103 MB, 64 MB of it the 2,514 level-17 tiles of textured models
(within about 350 m, `--asset-error 12`). Close up this costs about 2,500 triangles per tree, against 110 for the
proxies: in dense forest (400 trees/ha) that is tens of millions of triangles within 350 m, so lower
`--asset-error` (e.g. 6, about 175 m) if the frame rate suffers. The Godot extension flattens instanced meshes (see
below), so the textured trees are slower there than in CesiumJS.
