# Sources, licences and attribution

What may be done with the tiles, and whom to credit.

Every source the pipeline reads, its licence and the credit it asks for. The data credits are written to
`ATTRIBUTION.txt` next to the root `tileset.json` and to the root tileset's `asset.extras` (from the workspace
manifest, so only the sources a workspace actually used are listed); landmark models add their own credit lines.

| Source | Used for | Provider / access | Licence | Attribution to show | Commercial use |
|---|---|---|---|---|---|
| MDT05 / MDT25 / MDT200 | terrain elevation | IGN / CNIG, API-Coverages (`api-coverages.idee.es`) | CC BY 4.0 | © Instituto Geográfico Nacional de España (scne.es) | yes, with attribution |
| PNOA orthophotos (0.25 m; 4 m in low-res areas) | terrain imagery | IGN, WMS `www.ign.es/wms-inspire/pnoa-ma` | CC BY 4.0 | PNOA © Instituto Geográfico Nacional de España (scne.es) | yes, with attribution |
| SIOSE AR (CODIIGE land cover) | land-cover classes, tree density | IGN, WFS `servicios.idee.es/wfs-inspire/ocupacion-suelo` | CC BY 4.0 | SIOSE © Instituto Geográfico Nacional de España | yes, with attribution |
| SIGPAC declared crops | crop of each field (build step crops), pastures and irrigated fields (build step countryside) | FEGA, OGC API Features `sigpac-hubcloud.es/ogcapi` | CC BY 4.0 | SIGPAC © Fondo Español de Garantía Agraria (FEGA) | yes, with attribution |
| EGM08-REDNAP geoid | ellipsoidal ↔ orthometric heights | IGN, via PROJ-data (`cdn.proj.org`) | CC BY 4.0 | © Instituto Geográfico Nacional de España | yes, with attribution |
| ESA WorldCover 2021 v200 | land cover where SIOSE has none; low-res areas | ESA, public S3 bucket | CC BY 4.0 | © ESA WorldCover project 2021 / Contains modified Copernicus Sentinel data (2021) processed by ESA WorldCover consortium | yes, with attribution |
| OpenStreetMap | buildings, roads, water, rail, power, aeroways, barriers, furniture, coastline | Geofabrik extracts, Overpass API (coastline) | ODbL 1.0 | © OpenStreetMap contributors (openstreetmap.org/copyright) | yes, with attribution; **share-alike** on derived databases (see below) |
| Catastro INSPIRE Cadastral Parcels | plot lines | Dirección General del Catastro, ATOM feeds (`catastro.hacienda.gob.es/INSPIRE`) | as the buildings below | Fuente: Dirección General del Catastro | yes, with attribution |
| Catastro INSPIRE Buildings | building footprints, floors, use, year, open-air pools | Dirección General del Catastro, ATOM feeds (`catastro.hacienda.gob.es/INSPIRE`) | Catastro free reuse terms (open reuse, citing the source) | Fuente: Dirección General del Catastro (Ministerio de Hacienda) | yes, with attribution, without altering the meaning of the data |
| IGN Hidrografía (INSPIRE HY-P, BTN25 water network) | lakes, reservoirs, watercourses, wetlands, dams (build step hydro) | IGN, OGC API Features `api-features.idee.es` | CC BY 4.0 | Hydrography: © Instituto Geográfico Nacional de España (scne.es) | yes, with attribution |
| Madrid: street lamps, traffic signs, traffic lights, benches, bins | street objects where the city has listed them (fetcher city_objects) | Ayuntamiento de Madrid, `datos.madrid.es` | CC BY 4.0 | Street lamps, signs and furniture of Madrid: © Ayuntamiento de Madrid (datos.madrid.es), CC BY 4.0 | yes, with attribution |
| IGN Redes de Transporte (INSPIRE TN) | kilometre posts of roads and railways, electrified tracks (build steps stations and motorway) | IGN, OGC API Features `api-features.idee.es` | CC BY 4.0 | Kilometre posts and railways: Redes de Transporte CC BY 4.0 ign.es | yes, with attribution |
| JRC Global Surface Water 1984-2021 v1.4 (occurrence) | how often each place was water: permanence, unmapped water (with WorldCover) | EC JRC / Google, public bucket `storage.googleapis.com/global-surface-water` | Copernicus programme data: free of charge, without restriction of use; cite the source and Pekel et al. (2016) | EC JRC / Google, Global Surface Water; Pekel et al. (2016), Nature 540, 418-422 | yes, with the citation |
| Copernicus Sentinel-2 L2A, 2023 and 2024 | how green the ground is in every month (`seasons/`) | Cloud Optimized GeoTIFFs of Element 84, public AWS bucket `sentinel-cogs`, no account | Copernicus Sentinel data terms: free, full and open; say that it is modified | Contains modified Copernicus Sentinel data (2023-2024) | yes, with the notice |
| Copernicus DEM GLO-30 | heights of the land around the area (`horizon`) | public AWS bucket `copernicus-dem-30m`, no account | free of charge, also for commercial use, with the notice | © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018, provided under COPERNICUS by the European Union and ESA; all rights reserved | yes, with attribution |
| ESA WorldCover 2021, Sentinel-2 composite | photo of the land around the area | ESA, public S3 bucket | CC BY 4.0 | as ESA WorldCover above | yes, with attribution |
| EGM2008 geoid | heights of the land around the area | NGA, via PROJ-data (`cdn.proj.org`) | public domain | none required | yes |
| EMODnet Digital Bathymetry (DTM) | sea floor under the sea | EMODnet, WCS `ows.emodnet-bathymetry.eu` | CC BY 4.0 | EMODnet Bathymetry Consortium, EMODnet Digital Bathymetry (DTM) | yes, with attribution; not for navigation |
| Flood depths for 10, 100 and 500 years (SNCZI, INSPIRE NZ) | height of the water when rivers flood (`flood/`, build step floods) | MITECO, OGC API Coverages `api-coverages.idee.es` | CC BY 4.0 | Flood depths: Sistema Nacional de Cartografía de Zonas Inundables (MITECO), CC BY 4.0 scne.es | yes, with attribution |
| Global Canopy Height Map v2 | tree positions and heights, also of the woods around the area | Meta and World Resources Institute, public S3 bucket `dataforgood-fb-data` | CC BY 4.0 | Meta and World Resources Institute (WRI), Global Canopy Height Map v2 | yes, with attribution |
| PNOA-LiDAR, first survey, as grids (MDT02, MDSnE, MDSnV) | ground, building heights, trees, bridge decks | IGN, WCS `servicios.idee.es` and `wcs-mds.idee.es` | CC BY 4.0 | © Instituto Geográfico Nacional de España, scne.es | yes, with attribution |
| PNOA-LiDAR, third survey | ground, building heights and roofs, trees, bridge decks (when files are in `data/lidar/`) | IGN, manual download | CC BY 4.0 | © Instituto Geográfico Nacional de España, scne.es | yes, with attribution |
| Mapa Forestal de España 1:25.000 (MFE25) | tree species and cover (build step forest) | MITECO, WFS `iepnb.gob.es/geoserver`, or files in `data/mfe25/` | CC BY 4.0 | © MITECO, Mapa Forestal de España 1:25.000 | yes, with attribution |
| Trees of Madrid (streets and parks, one by one) | place, species and height of trees (build step osm) | Ayuntamiento de Madrid, `datos.madrid.es` (dataset 300761) | CC BY 4.0 | Trees of Madrid: © Ayuntamiento de Madrid (datos.madrid.es) | yes, with attribution, saying that the data were changed |
| Map of Madrid 1:1000 (buildings and their heights, 2013 flight) | outline and height of every level of every roof (build step city_roofs) | Ayuntamiento de Madrid, `datos.madrid.es` (dataset 213565) | CC BY 4.0 | Map 1:1000: © Ayuntamiento de Madrid (datos.madrid.es) | yes, with attribution, saying that the data were changed |
| ambientCG materials | road and sidewalk textures (`assets/textures`) | ambientcg.com | CC0 1.0 | none required (credited in `assets/textures/LICENSE.txt`) | yes |
| Poly Haven materials | concrete, rock and timber of dams, breakwaters and piers (`assets/textures/waterworks`); plaster, stone and blockwork, brick, wood, gravel of walls and fences (`assets/textures/plots`); facades and roofs; surfaces of `assets/models`; bark and leaves of `assets/trees` | polyhaven.com | CC0 1.0 | none required | yes |
| Reeds, rushes and river rocks (`assets/waterside`), falling water (`assets/textures/waterworks/falling_water.jpg`) | shores and spillways | made by `tools/make_waterside_assets.py` | CC0 1.0 (the rock's picture: Poly Haven, CC0) | none required | yes |
| Overpass typeface | letters of road and station signs (`assets/textures/transport`, font in `tools/models/fonts`) | Red Hat, github.com/RedHatOfficial/Overpass | SIL Open Font License 1.1 | none on what is drawn with it; the licence goes with the font file | yes |
| Shop windows and signs | `assets/textures/facades/shopfronts*.jpg` | drawn by `tools/make_shop_textures.py` | project's own | – | yes |
| Hand-drawn overrides (`regions/es/overrides/`) | land cover and aeroway fixes | this project | project's own | – | yes |
| Addresses and boundaries | street names, house numbers, postcodes; towns, districts, neighbourhoods (the folder `names/`) | Overture Maps: addresses of OpenAddresses (official registers), divisions of OpenStreetMap and geoBoundaries | addresses CC BY 4.0; divisions ODbL 1.0 | written to `ATTRIBUTION.txt` and `names/index.json` | yes, with attribution |
| Landmark models (`regions/es/landmarks/`) | placed 3D models | drawn by this project over outlines of OpenStreetMap | outlines ODbL 1.0; your own models: per entry in `landmarks.yaml` | per entry, written to `ATTRIBUTION.txt` | yes; see below |

## Can the output be used commercially?

Yes, as far as the licences go: every data source allows commercial use, and the bundled assets are public domain
(CC0). The conditions that come with it:

* **Attribution.** CC BY 4.0, ODbL and the Catastro terms all require the credit to be shown where the tiles are
  used or distributed (an about box, credits screen or map corner), with a note that the data were modified. Ship
  `ATTRIBUTION.txt` with the tileset and show its lines in the product.
* **OpenStreetMap share-alike (ODbL).** Rendered output (images, video, a game scene) is a *Produced Work*: only
  attribution is needed. The tileset itself carries OSM-derived data as per-feature metadata (`osm_id`, names,
  tags, geometry), so distributing the tiles, or the workspace GeoPackage, publicly is most safely treated as
  distributing a *derivative database*: that database (not the rest of the product) must then be offered under the
  ODbL. Keeping the tiles inside your own service, or showing only rendered views, does not trigger this. Mixing
  OSM with Catastro buildings does not remove the obligation for the OSM part.
* **Catastro.** Free reuse, commercial included, citing the Dirección General del Catastro as the source and the
  date of the data, and without presenting the result as official cadastral information.
* **No endorsement.** CC BY does not allow implying that IGN, ESA, Meta / WRI, MITECO or EMODnet endorse the
  product, and the JRC Global Surface Water terms ask for the source to be cited, not for an endorsement to be
  implied either.
* **Landmark models** are drawings of real buildings made for this project, without logos. Models you add have their own licence and source in
  `landmarks.yaml`. Names and images of some modern buildings are protected as trademarks: check that before a commercial release.

This is a reading of the licences, not legal advice; check the current terms of each provider before a release.
