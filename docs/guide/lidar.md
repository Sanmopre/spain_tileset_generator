# Measured with lidar

Ground, building heights, trees and bridge decks from the lidar surveys of the IGN.

The build step `lidar` (fetch-core, for any country) replaces guesses by measurements. It works by itself with the heights that the IGN
made from its first lidar survey (2008-2015) and serves without a login (source `lidar_grids`), and better with classified lidar points,
which have to be downloaded by hand:

| | by itself, from grids (2 m ground, 2.5 m for the rest) | with point files |
|---|---|---|
| ground (`norm/dem_*.tif`, the old one stays as `norm/dem_*_map.tif`) | 2 m instead of 5 m; under mapped bridges the old model, because the grid runs over some of them | 1 m, with a soft edge (12 m) to the old one; under buildings it goes on from the ground beside them |
| buildings (`osm_buildings`: `height`, `levels`, `height_source` = `lidar`; the values of the map stay in `map_*`) | the height that 70 % of the roof stays under. The shape of the roof stays a guess, 2.5 m are too coarse for it. A mapped height stays, and so does a building from 2008 or later (Catastro) | height of the ridge, height and shape of the roof (flat, one slope, gabled, hipped) |
| trees (`osm_trees`: `height`, `crown_diameter`, `source`; the mapped ones stay in `osm_trees_map`) | one per crown outside woods; in a dense row two crowns can become one | one per crown |
| bridges (step `lidar_streets`; `road_segments`: `lift0`, `lift1`) | the decks that the grid of the ground runs over | the points on the deck |

A mapped tree gives its species to the crown above it. A trunk that would stand on a roadway, because its crown hangs over it, goes to the
edge (`lidar_streets`), and no tree is scattered at random where the trees were measured. The mapped floors
only stay where they fit the measured walls. The Blender districts take the same measurements. The grids are 10 years old and more: what was
built, felled or planted since is not in them.

A workspace from before this step gets it with

```
spain-fetch fetch --ws ws/<name> --only lidar_grids
spain-fetch build --ws ws/<name> --steps lidar
```

and the tiler's layers again.

**Getting the points.** The [third lidar survey of the IGN](https://centrodedescargas.cnig.es/CentroDescargas/lidar-tercera-cobertura)
has 5 points per m², in LAZ files of 1 x 1 km. Its download button asks for a reCAPTCHA, so there is no fetcher: download the squares
of the area by hand and put them in `data/lidar/` (or `SPAIN_LIDAR_DIR`, or `ws/<name>/raw/lidar/`), then

```
pip install -c constraints.txt -e "fetch-core[lidar]"
spain-fetch build --ws ws/<name> --steps lidar
```

and the tiler's layers again. Instead of the points you can put the two 50 cm grids made from them there, as they come (`MDT50cm-….tif`, the ground,
and `MDS50cm-….tif`, the surface with buildings and trees): they are smaller, need no extra package, and give the same things but for bridge decks. Both
are in the same download centre, behind the same button. Any other cloud works that is LAS or LAZ in the CRS of the workspace, with heights above sea level and ASPRS
classes; one with ellipsoidal heights is refused. To go back to the map: take the files (and `raw/lidar_grids`) away and run `--steps dem,osm`.

Not measured: kerbs, thin fences, lamps, facades, species. Buildings newer than the flight keep the values of the map. The exported
`roads.xml` and SUMO network keep the bridge heights they had before `lidar_streets`.
