# The workspace

The folder `ws/<name>` that a fetcher writes and the tiler reads: the only interface between them. The tiler reads nothing about a
country from anywhere else.

| path | what |
|---|---|
| `manifest.json` | [contract/manifest.schema.json](../../contract/manifest.schema.json): name, CRS, buffer and regional facts (`workspace`), the chunks, every downloaded file with checksum, URL and vintage (`files`), what failed (`failures`, `fetch_log`), and per build step when it ran and its report (`build`) |
| `aoi.geojson` | the area, `original` and `buffered`, in WGS84 |
| `classes.json` | the land-cover classes and how the codes of the sources map to them |
| `raw/<source>/` | downloads, one file per chunk or source; only the fetcher reads them |
| `norm/*.tif` | rasters in the CRS of the workspace: `dem_orthometric`, `dem_ellipsoidal`, `geoid`, `ortho`, `landcover`, and optional ones (`ortho_clean`: the [photo without shadows and cars](aerial-photo.md), `water`: beds of rivers and lakes, `forest`, `lidar_cover`) |
| `norm/horizon/<n>_{height,photo,classes,water}.tif` | the land around the area in WGS84, grid 0 the finest and nearest: heights above the ellipsoid, photo in the area's colours, land-cover classes, water (1 sea, 2 lake, 3 river) |
| `norm/around/` | the towns and woods around the area as a workspace of their own (`aoi.geojson`, `db/ws_around.gpkg`, `norm/`), for the layers `horizon_towns`, `horizon_trees` and `horizon_woods` |
| `db/ws_<name>.gpkg` | the vector data, one table per kind (`osm_buildings`, `osm_trees`, `water_bodies`, `road_segments`, `pools`...). A table that a build step did not write is simply missing, and its layer is not drawn |
| `roads/` | the street network as `roads.xml` ([contract/roads.xsd](../../contract/roads.xsd)) and for SUMO |
| `detail/<district>/` | packages of detailed districts made with Blender (`district.json`, `blocks/`) |

A build step notes `built_at` in the manifest when it is done. `tiler/layers.json` lists for every
layer which steps it reads (`reads`): the tiler refuses to start when a file that such a step reports is missing, and a layer made
before a step ran again counts as out of date. Changes that break readers raise the major number of `schema_version`;
`spain-fetch upgrade --ws <ws>` brings an older workspace up to date.
