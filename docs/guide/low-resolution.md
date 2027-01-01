# The horizon, and low-resolution background areas

The space around the detailed areas.

## The horizon

Every area gets the land around it, 200 km far: enough to stand on a mountain or to fly without seeing where the tiles end. It is
made of free data that covers the whole Earth, so it goes on past the coast and into Portugal, France and Morocco:

* **Heights** of the Copernicus DEM (30 m near the area, coarser grids further out), moved to the ellipsoid with EGM2008. Next to
  the area they are bent to its own ground, so the two meet without a step.
* **A photo**: the yearly Sentinel-2 composite of ESA WorldCover (10 m near the area). Its colours are fitted to the area's own
  aerial photo, and what is left of the difference fades out past the edge.
* **Land cover** of ESA WorldCover, for the materials of the infrared camera.
* **Water**: the sea around the area is the same water as the sea in it (layer `horizon_water`), so no line shows where the
  area's sea ends. Large lakes are water in the finer tiles, and rivers near the area.

The steps are `horizon` of `spain-fetch fetch` and `build` (`raw/horizon`, `norm/horizon`), and the layers `horizon` and
`horizon_water`. It takes some 100 to 200 MB of downloads and a few minutes. `--horizon 50` (`-Horizon 50`) sets another distance in km,
and `--horizon 0` leaves it out. In a world of several areas, only one may have a horizon: make the others with `--horizon 0`,
and cut them out of the land of the first with `tiler horizon --exclude ws/other` and `tiler horizon_water --exclude ws/other`.

An existing workspace gets it with `spain-fetch fetch --only horizon`, `spain-fetch build --steps horizon`, `tiler horizon`,
`tiler horizon_water` and `tiler assemble`.

### Towns and woods around the area

The first 25 km of that land have buildings and trees, so a town on the next hill is a town and not its photo:

* **Towns** (layer `horizon_towns`): the buildings of Overture Maps in their true outlines, drawn by the same code as those of the area,
  with roofs and windows but without what is only seen close up. Overture knows the floors of a part of them; the others take those of their
  neighbours of the same size. There are no streets, walls or street furniture, only the photo of the ground.
* **Trees** (layer `horizon_trees`): in the first 1.2 km each tree stands for itself, by the canopy height map, as in the area.
* **Woods** (layer `horizon_woods`): beyond that a wood is made of pieces 24 m wide, each a card with pictures of some 15 trees from 64
  directions ([trees at a distance](vegetation.md#trees-at-a-distance)). Where the canopy map has less, a piece has three or four trees, or there
  is none. Further out fewer and larger pieces stand for the same wood, and towards the outer edge woods get thinner, so that they don't end in a line. The species are those that are native there.

`--around 40` (`-Around 40`) sets another distance in km, and `--around 0` leaves all of it out. The step `around` of `fetch` takes some 50 to
300 MB (`raw/around`), and that of `build` writes a small workspace of its own, `norm/around`, which the three layers read. An existing
workspace with a horizon gets them with `spain-fetch fetch --only around`, `spain-fetch build --steps around`, the three layers and `tiler assemble`. With
several areas, give the three layers the same `--exclude` as the horizon.

## Low-resolution areas

To fill the space around the detailed areas, a workspace can use the `lowres` profile: terrain only, with MDT25
elevation (25 m), 4 m PNOA imagery and ESA WorldCover land cover (10 m). There are no buildings, trees, roads or
furniture, and no OSM or SIOSE downloads; the sea is drawn as water (from the OSM coastline, via the Overpass API). A 100 x 100 km area downloads in about an hour and gives a few hundred MB
of tiles.

```powershell
.\run_pipeline.ps1 -Aoi regions\es\examples\madrid_lowres_aoi.geojson -Name madrid_lowres -LowRes -Exclude manzanares,barajas,bernabeu
```

`-Exclude` lists the detailed areas (workspace names) inside the background: they are cut out of the low-resolution
terrain (`tiler terrain --exclude ws/manzanares`). A full run clips its own terrain to the same polygon (its
buffered AOI, `--clip`), so the two terrains meet along one line, with skirts under the seam, and never overlap.
Adding a detailed area later means rebuilding only the background's terrain (a few minutes; no downloads).

`tiler world` writes one root `tileset.json` that loads several areas (detailed and background) as
external tilesets: point a client at `tiles/world/tileset.json` to see them all. The area folders must stay next
to each other (the references are relative).
