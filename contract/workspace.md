# Workspace contract (v1)

The workspace is the only interface between **spain-fetch** (writer) and **spain-tiler** (reader).
Three things are versioned together: the file layout below, `manifest.json`
([manifest.schema.json](manifest.schema.json), `schema_version` 1.x) and the database schema.
spain-tiler refuses a workspace whose `schema_version` major is not `1`.

```
ws/<name>/
├── aoi.geojson            # FeatureCollection: role=original (input AOI) + role=buffered (WGS84)
├── manifest.json          # files, checksums, vintages, failures, build reports (schema: manifest.schema.json)
├── classes.yaml           # canonical land-cover classes + material properties + source mappings
├── classes.json           # JSON mirror of classes.yaml, written by spain-fetch (the C++ tiler reads this)
├── raw/
│   ├── mdt/<chunk>.tif        # MDT05 Float32 5 m, as served (EPSG:3042 tag = EPSG:25830 coordinates)
│   ├── pnoa/<chunk>.tif       # RGB JPEG-compressed GeoTIFF, EPSG:25830, 0.5 m by default
│   ├── osm/<region>-latest.osm.pbf  + geofabrik-index-v1.json
│   ├── siose/<chunk>.gpkg     # layer landcover: local_id, codiige, dominant_pct, obs_date (EPSG:25830)
│   ├── worldcover/<tile>.tif  # uint8 WorldCover codes, window of the 3x3 deg tile covering the AOI
│   ├── coastline/coastline.json # OSM natural=coastline ways from Overpass: {bbox_swne, osm_base, ways:[{id, coords:[[lon,lat]...]}]}
│   └── geoid/es_ign_egm08-rednap.tif
├── norm/
│   ├── dem_orthometric.tif    # COG Float32, EPSG:25830, 5 m (25 m low-res), nodata -9999, REDNAP heights; -5 m under the sea; graded under airport pavement (build step airport)
│   ├── dem_ellipsoidal.tif    # COG Float32, EPSG:25830, 5 m, nodata -9999, WGS84/ETRS89 ellipsoidal heights
│   ├── sea.gpkg               # layer sea: MultiPolygon, area_m2 (water side of the coastline, cut to the chunk extent; absent if no sea)
│   ├── pnoa_sea/<chunk>.tif   # coastal PNOA chunks with the white "no coverage" pixels over the sea repainted (ortho reads these)
│   ├── ortho.tif              # COG RGB JPEG + overviews, same extent as the DEM
│   └── landcover.tif          # COG uint8 class ids, 1 m, same extent as the DEM, mode overviews
└── db/ws_<name>.gpkg          # stands in for the PostGIS schema ws_<name> (see journal.md)
```

Chunk ids are the lower-left corner of a 2500 m cell in EPSG:25830: `E{x}_N{y}`, e.g. `E425000_N4507500`.
All normalized rasters share one grid: the union of the chunk cells, so their extents are identical.

## Database (GeoPackage, EPSG:25830)

| layer | geometry | fields |
|---|---|---|
| `osm_buildings` | MultiPolygon | osm_id (prefixed: n…, w…, r…), building, name, height (m, NaN if untagged), levels, min_height, roof_shape, area_m2, **ground_min, ground_max, ground_mean** (ellipsoidal, sampled from dem_ellipsoidal.tif) |
| `osm_roads` | LineString | osm_id, highway, name, width (m, from tags or class default), lanes, surface, bridge / tunnel ("" or the OSM value, e.g. yes, viaduct, culvert), layer (NaN when untagged), oneway |
| `osm_waterways` | LineString | osm_id, waterway, name, width |
| `osm_land` | MultiPolygon | osm_id, class_id, grp (water / road / land: rasterization priority group), tag, name, area_m2 |
| `osm_trees` | Point | osm_id, leaf_type, species, height |
| `osm_street_furniture` | Point | osm_id, kind (first matching `key=value` of the furniture list in `build/osm.py`, e.g. `highway=street_lamp`, `amenity=bench`, `barrier=gate`; plain `traffic_sign` for any traffic_sign=*), name, tags (all OSM tags of the node as a JSON object) |
| `osm_aeroways` | LineString | osm_id, aeroway (runway, stopway, taxiway, taxilane, parking_position), ref (e.g. 18R/36L, taxiway name, stand number), name, surface, runway (e.g. displaced_threshold), width (m, tagged or 45 runway/stopway, 23 taxiway, 15 taxilane, 0 parking_position) |
| `osm_aeroway_areas` | MultiPolygon | osm_id, aeroway (apron, helipad, aerodrome, runway, taxiway), ref, name, surface |
| `osm_aeroway_points` | Point | osm_id, aeroway (threshold, holding_position, navigationaid, windsock, parking_position), ref, kind (navigationaid=* such as rwc, rwe, txc, txe, rwt, als, papi; or holding_position:type such as runway, ILS, intermediate), colour (light:colour), tags (JSON) |
| `landcover` | MultiPolygon | class_id, source (siose / osm_land), vintage |

Missing numeric values are stored as NaN (pyogrio writes NaN, not NULL); readers must treat both as missing.

## Land-cover fusion

Paint order (later overwrites earlier): WorldCover → OSM other land polygons → SIOSE AR → OSM buildings →
OSM roads buffered to width, airport runways / taxiways buffered to width, aprons and helipads (class road) →
OSM water polygons + buffered waterways. Then a 3×3 majority filter that never
changes a pixel with water in its 3×3 window. The per-class area and per-source share are in
`manifest.json` → `build.landcover`.

## Tileset output (spain-tiler)

```
tiles/<name>/
├── tileset.json              # asset.version 1.1, refs the layers (each a 3D Tiles group: name, material, is_water), asset.extras = source summary
├── landcover_classes.json    # class id -> name, colour, material properties (plain fallback)
├── source_manifest.json      # manifest summary copied from the workspace
├── terrain/tileset.json + sub/12_<x>_<y>.json (external) + {z}/{x}/{y}.glb
├── buildings/tileset.json + {z}/{x}/{y}.glb
├── trees/tileset.json + {z}/{x}/{y}.glb
├── water/tileset.json + {z}/{x}/{y}.glb   # water surfaces, see water.md
├── roads/, furniture/          # tileset.json + {z}/{x}/{y}.glb + assets/
├── airport/tileset.json + {z}/{x}/{y}.glb + assets/   # runways, taxiways, aprons, markings, lights (only where OSM has aeroways)
├── ATTRIBUTION.txt
├── validation_report.json    # 3d-tiles-validator output
└── viewer/index.html
```

Terrain glb: one primitive (POSITION, NORMAL, TEXCOORD_0) with RTC centre in the node translation (glTF y-up),
`textures[0]` = JPEG colour (linear), `textures[1]` = 8-bit PNG class map (nearest, same UVs), declared as an
`EXT_mesh_features` feature ID texture (label `landcover`) linked to an `EXT_structural_metadata` property table
(`class_id, name, color, friction, roughness, is_water, tree_density_per_ha`). `material.extras.landcover_class_texture`
and `extras.class_texture` give the class texture index to loaders that ignore the extensions.
