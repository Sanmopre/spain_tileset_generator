# Next steps

Open work for the tileset generator as it stood on 2026-12-07, after the water sources (journal decision 57) and the distant
building boxes (decision 58). **Not kept up since then**: much was built in December 2026 (districts from Blender, airports,
ports and industry, rivers and lakes, farmland, lidar, pools and fences, the query layer), and some rows below are done.
Look at the guide (`docs/guide/`) before starting one. Effort is a rough guess: **S** under a day, **M** a few days, **L** a
week or more.

## 1. Follow-ups to recent work

| # | What | Why | Effort |
|---|---|---|---|
| 1.1 | **Simplified footprints for distant buildings** instead of leaving out the pieces that do not fit a rectangle | Since decision 58 about 20 % of building pieces (courtyard blocks, L shapes) are not drawn beyond ~3 km. A footprint simplified to a few metres would fill those gaps without the old slabs | M |
| 1.2 | **Spillways, gates and intake towers of dams** | Dams, weirs, piers and breakwaters are drawn (layer `waterworks`), but a dam is a plain wall with a road on it | M |
| 1.3 | **Real kinds of refinery units** | Process units are found in the aerial photo, but which unit stands where is a guess; ships are those of the day of the photo and do not move | S |
| 1.4 | **Terrain from EMODnet where the MDT has no data** (open sea) | Open-sea chunks outside MDT coverage still have no terrain at all; the sea floor only reaches where the MDT reaches | S |
| 1.5 | **Check the water rules in other regions** (Doñana, Ebro delta, Tablas de Daimiel, a Pyrenean lake) | The GSW / WorldCover / IGN thresholds were measured only in Manzanares and Huelva | S |
| 1.6 | **Width of small rivers** (under ~14 m) | Wide rivers have their real width, slope and weirs now; WorldCover's 10 m pixels cannot measure narrower ones, which stay ribbons with OSM's or a typical width. The 2 m lidar ground or the aerial photo could | M |
| 1.7 | **Surveyed depth of reservoirs and lakes** | Beds are estimates (dam height, river width, slopes around); the build step hydro takes surveys from `raw/bathymetry/inland`, but no open download for Spanish reservoirs was found | M |
| 1.8 | **PNOA near-infrared water and vegetation index** | Water edges that match the draped photo exactly, and a better grass / bare / shrub split. There is no WMS: it needs the CNIG downloads, so a new bulk fetcher | L |

## 2. Content not in the database yet

| # | Feature | Source | Effort |
|---|---|---|---|
| 2.1 | Measured roof shapes without a manual download (heights are done: build step `lidar`) | PNOA-LiDAR 0.5 m surface models, if the IGN serves them | L |
| 2.2 | Street trees with species and height | City open data (e.g. Madrid's tree inventory) | M |
| 2.3 | Tree species from the forest map | Mapa Forestal de España (MFE) (improvements §2.2) | M |
| 2.4 | Place names and labels | IGN Nomenclátor Geográfico (NGBE) | S |
| 2.5 | Addresses and street names on road features | CartoCiudad (IGN) | S |
| 2.6 | Administrative boundaries (municipality, province per feature) | IGN boundary lines | S |
| 2.7 | Geology and soil, feeding the sensor materials | IGME MAGNA 50, ESDAC soil maps | M |
| 2.8 | Seasonal snow for the `snow_ice` class | Copernicus High-Resolution Snow & Ice | M |
| 2.9 | Beaches and coastal promenades | MITECO beach guide, OSM | S |
| 2.10 | Land-cover fallback better than WorldCover where SIOSE has none | Copernicus CLC+ Backbone (10 m) | S |

Check each licence before adding a source: IGN, CNIG and Copernicus are generally CC BY 4.0; MITECO's terms vary by
dataset. Add every new source to the table in docs/guide/licences.md and to the manifest attribution.

## 3. Geometry and look

* Straight-skeleton roofs for complex footprints, and roof overhangs (improvements §3.2).
* Tree impostors for the far levels and per-instance tint (`_TINT`, improvements §2.3).
* Water LOD: water has no levels while the terrain does, so far away the coarse terrain can poke through or leave
  steps at tile borders.
* Sidewalks (`-Sidewalks`) are off by default: check them in more towns and turn them on.

## 4. Pipeline and scale

| # | What | Why | Effort |
|---|---|---|---|
| 4.1 | **Skip tiles whose inputs did not change** | `--only changed` leaves out layers that are up to date, but a layer that is not is made whole; huelva50's terrain alone takes ~45 min | M |
| 4.2 | **Implicit tiling** (3D Tiles 1.1 subtrees) | Smaller tileset.json for province-size areas (nothing of it exists; the option that announced it was removed) | M |
| 4.3 | **A province run** | The largest full-detail area so far is 2,500 km² (huelva50) | L |
| 4.4 | Shared downloads between overlapping workspaces | Overlapping areas download the same chunks again (decision 15) | M |
| 4.5 | Memory of large areas | Every layer reads its whole area before it draws; reading by tile would let province-size areas run on small computers | L |
| 4.6 | AOIs in UTM zone 29 (Huelva) | The rotated AOI leaves grid cells outside the buffered area without DEM; check the margins | S |

## 5. Not verified yet

* The Godot loader with the new water metadata (`source`, `level_source`, `occurrence_pct`, `persistence`) and with
  KTX2 / meshopt tiles.
* Cesium World Terrain overlay (needs an ion token); Unreal and Godot class-colour debug shaders.
* The DEM against a published IGN geodetic vertex.
