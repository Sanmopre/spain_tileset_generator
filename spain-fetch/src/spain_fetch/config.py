"""spain-fetch: Spanish endpoints, limits and constants. Everything that a remote service could change lives here.
The shared core's constants (limits, global sources) are re-exported, so `config.X` reaches both."""
from __future__ import annotations

from fetch_core.config import *  # noqa: F401,F403  (limits and global sources)
from fetch_core.config import OSM_ATTRIBUTION, WORLDCOVER_ATTRIBUTION


WORK_CRS = "EPSG:25830"          # ETRS89 / UTM 30N, v1 scope (mainland + Balearics): the workspace CRS


# --- MDT05 (OGC API - Coverages) ------------------------------------------------
# One collection per grid step: MDT05 (5 m, LiDAR), MDT25 (25 m), MDT200 (200 m), all in EPSG:25830.
MDT_COVERAGE_URL = "https://api-coverages.idee.es/collections/EL.ElevationGridCoverage_25830_{res}_PB/coverage"
MDT_FORMAT = "COG"               # the service rejects f=GTiff (see journal)
MDT_RES_M = 5.0                  # default (full profile)
MDT_PRODUCTS = {5.0: "MDT05", 25.0: "MDT25", 200.0: "MDT200"}
MDT_VALID_RANGE = (-100.0, 3500.0)
MDT_MAX_NODATA_SHARE = 0.98      # a chunk that is (almost) all nodata is out of coverage
MDT_VINTAGE = "MDT05 1st LiDAR coverage (PNOA-LiDAR 2008-2015)"
MDT_VINTAGES = {5.0: MDT_VINTAGE, 25.0: "MDT25 (IGN, derived from PNOA-LiDAR)", 200.0: "MDT200 (IGN)"}
MDT_VERTICAL_DATUM = "EPSG:5782 (Alicante / REDNAP orthometric heights)"

# --- PNOA orthophoto (WMS) -------------------------------------------------------
PNOA_WMS_URL = "https://www.ign.es/wms-inspire/pnoa-ma"
PNOA_LAYER = "OI.OrthoimageCoverage"
PNOA_INFO_LAYER = "OI.MosaicElement"      # GetFeatureInfo gives the flight year
PNOA_MAX_PX = 4096                        # from GetCapabilities MaxWidth/MaxHeight
PNOA_DEFAULT_RES_M = 0.25               # what the flights have since 2017; coarser asks for less

# --- Workspace profiles ------------------------------------------------------------------
# "full": everything (terrain at 0.25 m imagery, buildings, trees, roads, furniture).
# "lowres": a cheap background for large areas: terrain only, MDT25 elevation, 4 m imagery and land cover from
# ESA WorldCover at 10 m (no OSM, no SIOSE). The tiler builds it with --leaf-level 14 --geom-level 12.
ALL_SOURCES = ["mdt", "pnoa", "osm", "siose", "sigpac", "mfe", "city_trees", "city_objects", "city_roofs", "worldcover", "geoid", "coastline", "catastro", "parcels",
               "hydro", "transport", "gsw", "bathymetry", "lidar_grids", "sentinel2", "names", "horizon", "around", "floods"]
# only on request (fetch --only overture): used by the build step osm when there is no Geofabrik extract
EXTRA_SOURCES = ["overture"]
# lidar measures ground, buildings and trees where there are point clouds (fetch_core/build/lidar.py), lidar_streets the decks;
# city_roofs divides the buildings at the levels of their roofs that a city has measured;
# airport grades the DEM under pavement, landmarks levels it under placed models (and must precede landcover);
# grounds lays out sports grounds, playgrounds and building sites and levels the DEM under courts (before the streets are laid on it);
# roadnet makes the curated streets (needs the final ground and buildings), which landcover paints;
# hydro fuses the water sources into water_bodies / water_courses, which landcover paints;
# roofs reads the colour and the material of every roof off the photo and gives it its slopes (needs the final heights);
# helipads finds the places where helicopters land: on roofs (needs their heights), on the ground, at sea
# crops reads the farmland off the orthophoto (after the streets, the water and the canopy heights);
# industry places tanks, cranes and container stacks between all of that, so it comes after them;
# clean_photo takes the shadows and cars out of the photo (it computes the shadows from buildings and trees; landcover says what is paved);
# horizon fits the land around the area to its ground and photo; around puts towns and woods on it;
# stations places platforms, signals and parked trains, motorway the signs, tolls and petrol stations: both between all of that too;
# plots closes the plots (walls, fences) clear of everything above, and places the pools;
# names gathers what places and streets are called, and the house numbers;
# seasons makes the monthly greenness that clients tint the ground with;
# shore gives the sea a floor up to the beach and wet sand on it, in the DEM and the photo, and the picture of the water's colour: last of
# what reads those; floods makes the surfaces of the 10, 100 and 500 year floods
ALL_BUILD_STEPS = ["sea", "dem", "ortho", "osm", "catastro", "lidar", "forms", "city_roofs", "airport", "landmarks", "grounds", "roadnet", "lidar_streets",
                   "hydro", "landcover", "heights", "roofs", "helipads", "clean_photo", "forest", "crops", "industry", "stations",
                   "motorway", "plots", "countryside", "places", "names", "seasons", "horizon", "around", "shore", "floods"]
PROFILES = {
    "full": {"pnoa_res_m": 0.25, "dem_res_m": 5.0, "landcover_res_m": 1.0,
             "sources": ALL_SOURCES, "build_steps": ALL_BUILD_STEPS},
    "lowres": {"pnoa_res_m": 4.0, "dem_res_m": 25.0, "landcover_res_m": 10.0,
               "sources": ["mdt", "pnoa", "worldcover", "geoid", "coastline", "bathymetry", "sentinel2", "horizon"],
               "build_steps": ["sea", "dem", "ortho", "landmarks", "landcover", "seasons", "horizon", "shore"]},
}

# --- Catastro INSPIRE Buildings (fetchers/catastro.py, build/catastro.py) ---------------------------------------
CATASTRO_BU_FEED = "https://www.catastro.hacienda.gob.es/INSPIRE/buildings/ES.SDGC.BU.atom.xml"
CATASTRO_CP_FEED = "https://www.catastro.hacienda.gob.es/INSPIRE/CadastralParcels/ES.SDGC.CP.atom.xml"
PARCELS_ATTRIBUTION = ("Plots: Dirección General del Catastro (Ministerio de Hacienda), INSPIRE Cadastral Parcels, "
                       "free reuse with attribution")
CATASTRO_ATTRIBUTION = ("Buildings: Dirección General del Catastro (Ministerio de Hacienda), INSPIRE Buildings, "
                        "free reuse with attribution")

# --- SIOSE AR / IGN land cover (INSPIRE WFS) ------------------------------------------
LANDCOVER_WFS_URL = "https://servicios.idee.es/wfs-inspire/ocupacion-suelo"
LANDCOVER_TYPENAME = "lcv:LandCoverUnit"
LANDCOVER_PAGE = 1000
LANDCOVER_WMS_URL = "https://servicios.idee.es/wms-inspire/ocupacion-suelo"   # when the WFS is down
LANDCOVER_WMS_LAYER = "LC.LandCoverSurfaces"

# --- Declared crops (SIGPAC, FEGA) over OGC API Features (fetcher sigpac, build step crops) -----
SIGPAC_API_URL = "https://sigpac-hubcloud.es/ogcapi/collections/{collection}/items"
SIGPAC_PAGE = 250                # the service gives no more at a time
SIGPAC_ATTRIBUTION = "Declared crops: SIGPAC © Fondo Español de Garantía Agraria (FEGA), CC BY 4.0"

# --- Water: IGN hydrography (fetcher hydro); GSW and EMODnet bathymetry are in the core ----
# IGN "Hidrografía" (INSPIRE HY-P, the BTN25 water) over OGC API Features, GeoJSON in WGS84 (CRS84).
HYDRO_API_URL = "https://api-features.idee.es/collections/{collection}/items"
HYDRO_COLLECTIONS = ["standingwater", "watercourse", "wetland", "damorweir"]
HYDRO_PAGE = 1000
# --- Flood hazard maps of the rivers (SNCZI, through the same OGC API - Coverages as the elevation model) -----------
FLOOD_COVERAGE_URL = "https://api-coverages.idee.es/collections/NZ.HazardAreaRiversFloodT{years}_25830/coverage"
FLOOD_YEARS = (10, 100, 500)
FLOOD_RES_M = 25.0
FLOOD_ATTRIBUTION = ("Flood depths: Sistema Nacional de Cartografía de Zonas Inundables (MITECO), CC BY 4.0 scne.es")

HYDRO_ATTRIBUTION = ("Hydrography (lakes, reservoirs, watercourses, wetlands, dams): "
                     "© Instituto Geográfico Nacional de España, CC BY 4.0, scne.es")
TRANSPORT_ATTRIBUTION = "Kilometre posts and railways: Redes de Transporte CC BY 4.0 ign.es (Instituto Geográfico Nacional, Spain)"
# Fusion thresholds (build step hydro, see build/hydro.py)
HYDRO_MATCH_SHARE = 0.3        # an IGN body overlapping OSM water by this share of the smaller one is the same body
HYDRO_NEW_SHARE = 0.5          # an IGN body is new when less than this share of it is OSM water already
GSW_MIN_PX = 10                # fewer GSW pixels (~600 m2 each) inside a body: its occurrence is not measured
GSW_DRAW_MIN_PCT = 40          # a sporadic (IGN) body is drawn only when water this often
GSW_GAP_MIN_PCT = 50           # unmapped water: GSW occurrence at least this ...
GSW_GAP_MIN_M2 = 3000          # ... and WorldCover 2021 water too, in pieces of at least this area
IGN_COURSE_MATCH_M = 40        # an IGN watercourse within this distance of OSM water is already mapped (the two
                               # often draw the same river 30 m apart)
IGN_COURSE_NAME_MATCH_M = 150  # ... or within this distance of an OSM waterway with the same name
IGN_COURSE_MIN_M = 100         # shorter unmapped pieces are dropped
IGN_COURSE_WIDTH_M = 5.0       # IGN permanent centre lines are 5-20 m wide (ancho_min 5, ancho_max 20)

# --- Geoid grid (EGM08-REDNAP), from the PROJ CDN ------------------------------------
GEOID_URL = "https://cdn.proj.org/es_ign_egm08-rednap.tif"
GEOID_NAME = "EGM08-REDNAP (es_ign_egm08-rednap.tif)"

# --- PNOA-LiDAR point clouds ----------------------------------------------------------
# https://centrodedescargas.cnig.es/CentroDescargas/lidar-tercera-cobertura: LAZ, 1 x 1 km, 5 points / m2, classified, EPSG:25830,
# heights above sea level. The site checks that a person asks for each file, so there is no fetcher: download the squares
# of the area by hand into data/lidar (or SPAIN_LIDAR_DIR). The build step lidar reads what touches the workspace.
# The same survey's first flight as grids, without that check (fetcher lidar_grids): layer -> service, coverage, cell, believable values.
_MDS = "https://wcs-mds.idee.es/mds"
LIDAR_GRIDS = {"ground": ("https://servicios.idee.es/wcs-inspire/mdt", "Elevacion25830_2", 2.0, (-100.0, 3800.0)),
               "buildings": (_MDS, "mdsn_e025", 2.5, (0.0, 400.0)),
               "plants": (_MDS, "mdsn_v025", 2.5, (0.0, 80.0))}
LIDAR_GRID_VINTAGE = "PNOA-LiDAR 1st coverage (2008-2015): MDT02, MDSnE and MDSnV 2.5 m"
LIDAR_GRID_YEAR = 2008           # the earliest flight: a building of that year or later may not be in them
LIDAR_ATTRIBUTION = "Lidar (PNOA-LiDAR): © Instituto Geográfico Nacional de España, CC BY 4.0, scne.es"

CANOPY_ATTRIBUTION = ("Canopy height: Meta and World Resources Institute (WRI), Global Canopy Height Map v2, CC BY 4.0")
MFE_ATTRIBUTION = ("Forest species and cover: Mapa Forestal de España 1:25.000 (MFE25), "
                   "© Ministerio para la Transición Ecológica y el Reto Demográfico (MITECO), CC BY 4.0")

# The map service of the ministry with the stands of the forest map (fetcher mfe, build step forest); all kinds of forest are in this layer.
MFE_WFS_URL = "https://iepnb.gob.es/geoserver/wfs"
MFE_TYPENAME = "foto_fija_mfe:ff_uso"
MFE_PAGE = 1000

# --- Trees counted one by one (fetcher city_trees, build step osm) ------------------------------------------------
# https://datos.madrid.es/dataset/300761-0-arbolado-especies: a new table every July
MADRID_TREES_URL = "https://datos.madrid.es/dataset/300761-0-arbolado-especies/resource/300761-8-arbolado-especies/download/300761-6-arbolado-especies.csv"
MADRID_BOUNDS = (-3.89, 40.31, -3.51, 40.65)
MADRID_TREES_ATTRIBUTION = "Trees of Madrid: © Ayuntamiento de Madrid (datos.madrid.es), CC BY 4.0"
# --- Lamps, signs, benches... listed by the city (fetcher city_objects, build step osm) ---------------------------
MADRID_CATALOGUE_URL = "https://datos.madrid.es/api/3/action/package_show"
MADRID_OBJECTS_ATTRIBUTION = "Street lamps, signs and furniture of Madrid: © Ayuntamiento de Madrid (datos.madrid.es), CC BY 4.0"

# --- Roof pieces measured by a city (fetcher city_roofs, build step city_roofs) -------------------------------------
# https://datos.madrid.es/dataset/213565-0-cartografia-distritos-1-1000: one zip per district, from the flight of 2013. Number in the address ->
# district and the box of its buildings (EPSG:25830), so that only the districts of the area are downloaded.
MADRID_MAP_URL = ("https://datos.madrid.es/dataset/213565-0-cartografia-distritos-1-1000/resource/213565-{n}-cartografia-distritos-1-1000-zip/"
                  "download/213565-{n}-cartografia-distritos-1-1000-zip.zip")
MADRID_MAP_YEAR = 2013
MADRID_MAP_ATTRIBUTION = "Roof outlines and heights of Madrid (map 1:1000, 2013): © Ayuntamiento de Madrid (datos.madrid.es), CC BY 4.0"
MADRID_MAP_DISTRICTS = {
    2: ("Arganzuela", (438704, 4470602, 442775, 4473934)),
    3: ("Retiro", (441219, 4471860, 443887, 4474773)),
    4: ("Chamartín", (441388, 4476541, 443866, 4481622)),
    5: ("Chamberí", (438960, 4475227, 441554, 4477610)),
    6: ("Moncloa-Aravaca", (429026, 4472358, 439919, 4481292)),
    7: ("Latina", (430165, 4467957, 438698, 4474222)),
    8: ("Carabanchel", (434780, 4467770, 440104, 4473007)),
    9: ("Usera", (438875, 4468273, 442044, 4471707)),
    10: ("Puente de Vallecas", (441649, 4468160, 447181, 4472965)),
    11: ("Moratalaz", (443774, 4471709, 446995, 4474234)),
    12: ("Hortaleza", (442995, 4477881, 448741, 4484847)),
    13: ("Villa de Vallecas", (442813, 4463180, 452930, 4471135)),
    14: ("Barajas", (446860, 4477494, 455252, 4484653)),
    15: ("San Blas-Canillejas", (445076, 4473646, 454613, 4477859)),
    16: ("Villaverde", (438490, 4463600, 444072, 4468380)),
    17: ("Fuencarral-El Pardo", (425193, 4480150, 448700, 4498654)),
    18: ("Centro", (438781, 4472987, 441374, 4475783)),
    19: ("Tetuán", (439538, 4477546, 441707, 4480650)),
    20: ("Vicálvaro", (446802, 4467503, 455899, 4475126)),
    21: ("Ciudad Lineal", (442914, 4473907, 447224, 4481643)),
    22: ("Salamanca", (441267, 4474569, 444027, 4477192)),
}

ATTRIBUTION = [
    "Elevation (MDT05) and orthophotos (PNOA): © Instituto Geográfico Nacional de España, CC BY 4.0, scne.es",
    "Land cover (SIOSE AR / CODIIGE): © Instituto Geográfico Nacional de España, CC BY 4.0",
    WORLDCOVER_ATTRIBUTION,
    OSM_ATTRIBUTION,
    CATASTRO_ATTRIBUTION,
    "Geoid EGM08-REDNAP: © Instituto Geográfico Nacional de España, via PROJ-data (CC BY 4.0)",
]
# HYDRO_ATTRIBUTION, GSW_ATTRIBUTION and BATHY_ATTRIBUTION are added to a workspace's list by the build steps that
# use them (hydro, dem), like the canopy and MFE credits (forest).
