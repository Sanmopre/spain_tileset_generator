# Spain Digital Twin: source downloader and tileset generator

Command-line apps for Windows and Linux turn an area (today: of Spain) into one self-contained **3D Tiles 1.1** folder that loads from disk
in any 3D Tiles client. They implement the plan in
`Spain Digital Twin — Source Downloader & Tileset Generator Plan.pdf` (made from [docs/plan/plan.typ](docs/plan/plan.typ)
with `tools/make_plan_pdf.sh`). Where this prototype departs from the plan,
and why, is recorded in the project journal (kept outside the repository). Open work, ranked, is in
[NEXT_STEPS.md](NEXT_STEPS.md).

| app | language | what it does |
|---|---|---|
| [fetch-core](fetch-core/) | Python 3.13 | the country-independent half of a fetcher: AOI → chunk grid in the provider's CRS, workspace and manifest, the `init / fetch / build / status / upgrade` CLI, the global sources (OSM, coastline, ESA WorldCover, JRC GSW, EMODnet bathymetry) and the generic build steps (sea, osm, airport, landmarks, heights) |
| [spain-fetch](spain-fetch/) | Python 3.13 | the Spanish provider for fetch-core: downloads MDT05, PNOA, OSM (Geofabrik), SIOSE AR, ESA WorldCover, IGN hydrography, JRC Global Surface Water, EMODnet bathymetry and the EGM08-REDNAP geoid → normalized COGs, fused water and land cover, GeoPackage database, `manifest.json` |
| [tiler](tiler/) | C++23 (CMake) | workspace → ECEF/RTC terrain with baked PNOA and land-cover class maps, textured OSM buildings with pitched roofs, instanced trees, water surfaces, draped textured roads with markings and bridges, instanced street furniture, power lines (pylons, poles, sagging conductors), root `tileset.json`, viewer, validation |

The fetcher and the tiler never call each other. The workspace contract ([docs/guide/workspace.md](docs/guide/workspace.md):
the workspace folder layout, `manifest.json` and the database) is the only interface between them. The tiler knows
no country: the workspace states its CRS (any projected CRS in metres), its regional facts (driving side, vertical
datum, rail gauge, cadastre and hydrography names, default wall material), its forest species table and its
attribution. Everything national (endpoints, national grids, the CRS choice, regional inputs in
[regions/es/](regions/es/)) lives in the country's fetcher. See [Adding a country](docs/guide/adding-a-country.md).

![Huelva, 10 x 10 km, in Godot](docs/images/huelva_city.jpg)

| | |
|---|---|
| ![Manzanares el Real town](docs/images/manzanares_town.jpg) | ![Junction with zebra crossing, bus shelter and signs](docs/images/manzanares_junction.jpg) |

*Rendered in Godot with the 3D-Tiles-For-Godot extension (cesium-native). Top: Huelva city, 10 x 10 km area.
Bottom: Manzanares el Real, the textured buildings with pitched roofs, and a junction with road markings, a zebra
crossing, a bus shelter and traffic signs placed from OSM.*

## Quick start

Install as in [Getting started](docs/guide/getting-started.md), then:

```powershell
.\run_pipeline.ps1 -Buildings simple                   # Windows; on Linux: .venv/bin/python tools/pipeline.py --buildings simple
python -m http.server 8000 --directory tiles\manzanares # then http://localhost:8000/viewer/
```

This makes the test area, Manzanares el Real, with the simple buildings. The [detailed ones](docs/guide/detailed-buildings.md) are the default and need Blender. For your own, give a GeoJSON polygon (`-Aoi my_area.geojson -Name my_area`), or draw
it on the map of [atlas](docs/guide/atlas.md).

## Guide

| | |
|---|---|
| **Use it** | |
| [Getting started](docs/guide/getting-started.md) | install, run, options, what to do after a change or a failure, tests |
| [atlas](docs/guide/atlas.md) | the web page to look at areas, start, pause and resume runs, and draw area types |
| [Low-resolution backgrounds](docs/guide/low-resolution.md) | the space around the detailed areas |
| [Detailed buildings](docs/guide/detailed-buildings.md) | whole districts made with Blender |
| [Areas generated so far](docs/guide/results.md) | sizes, times and counts |
| **Understand it** | |
| [How it works](docs/guide/how-it-works.md) | fetcher, tiler, levels of detail, coordinates |
| [Water](docs/guide/water.md) | sea, rivers, lakes, their beds |
| [Buildings, plots and landmarks](docs/guide/buildings.md) | sources, looks by zone, pools and walls, your own models |
| [Infrastructure](docs/guide/infrastructure.md) | power, rail, bridges, energy, airports, lights |
| [Sports and building sites](docs/guide/sports-and-building-sites.md) | pitches, playgrounds, golf, camping, bullrings, cranes |
| [The aerial photo](docs/guide/aerial-photo.md) | how shadows and cars are taken out of it |
| [Trees and farmland](docs/guide/vegetation.md) | trees, olive groves, vineyards, fields |
| [The countryside and its birds](docs/guide/countryside.md) | farmyards, bales, irrigation booms, quarries, pastures, birds |
| [Cemeteries, beaches, mills and lifts](docs/guide/places.md) | tombs, parasols, salt pans, landfills, windmills, ski lifts, cable cars |
| [Measured with lidar](docs/guide/lidar.md) | ground, heights, trees and bridges from lidar |
| [Compression, materials and queries](docs/guide/tiles.md) | what the tiles carry for clients and sensors |
| [Things that move](docs/guide/moving.md) | flags, turbines, wires, water, traffic lights and smoke: what the tiles say about them |
| [False objects](docs/guide/false-objects.md) | what is no house, and the report of what floats, overlaps or has a wrong height |
| [Names](contract/names.md) | towns, streets and house numbers for clients |
| **Build on it** | |
| [The workspace](docs/guide/workspace.md) | the interface between fetcher and tiler |
| [Adding a country](docs/guide/adding-a-country.md) | what a new fetcher needs |
| [Query layer format](contract/query.md) | height and line of sight without loaded tiles |
| [Seasons format](contract/seasons.md) | how green the ground is in every month |

## Licences

By [Sanmopre](https://github.com/Sanmopre). The code is under the [Apache License 2.0](LICENSE): you may use, change and share it, also in
products you sell, if you keep the file [NOTICE](NOTICE), which names the author, with every copy and changed version.

Every data source allows commercial use with attribution, and the assets in this repository are CC0 or MIT. OpenStreetMap data is share-alike.
Ship the `ATTRIBUTION.txt` that lies next to every tileset. All sources and conditions:
[Sources, licences and attribution](docs/guide/licences.md).
