# Low-resolution background areas

The space around the detailed areas.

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
