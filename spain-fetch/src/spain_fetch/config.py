"""Endpoints, limits and constants. Everything that a remote service could change lives here."""
from __future__ import annotations

USER_AGENT = "spain-digital-twin/0.1 (spain-fetch prototype; +https://github.com/ local project)"

WORK_CRS = "EPSG:25830"          # ETRS89 / UTM 30N, v1 scope (mainland + Balearics)
GEO_CRS = "EPSG:4326"
CHUNK_SIZE_M = 2500.0            # chunk grid step in EPSG:25830
DEFAULT_BUFFER_M = 1000.0

# Per-host concurrency (plan: 2 to 4 parallel requests per host)
MAX_PER_HOST = 3
MAX_JOBS = 2 * MAX_PER_HOST    # chunk jobs in flight per source (memory, and chunks finish in order)
MAX_RETRIES = 6
HTTP_TIMEOUT_S = 180.0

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
PNOA_DEFAULT_RES_M = 0.5

# --- Workspace profiles ------------------------------------------------------------------
# "full": everything (terrain at 0.5 m imagery, buildings, trees, roads, furniture).
# "lowres": a cheap background for large areas: terrain only, MDT25 elevation, 4 m imagery and land cover from
# ESA WorldCover at 10 m (no OSM, no SIOSE). The tiler builds it with --leaf-level 14 --geom-level 12.
ALL_SOURCES = ["mdt", "pnoa", "osm", "siose", "worldcover", "geoid", "coastline", "catastro", "hydro", "gsw",
               "bathymetry"]
# airport grades the DEM under pavement, landmarks levels it under placed models (and must precede landcover);
# hydro fuses the water sources into water_bodies / water_courses, which landcover paints
ALL_BUILD_STEPS = ["sea", "dem", "ortho", "osm", "catastro", "airport", "landmarks", "hydro", "landcover", "heights",
                   "forest"]
LANDCOVER_RES_M = 1.0
PROFILES = {
    "full": {"pnoa_res_m": 0.5, "dem_res_m": 5.0, "landcover_res_m": 1.0,
             "sources": ALL_SOURCES, "build_steps": ALL_BUILD_STEPS},
    "lowres": {"pnoa_res_m": 4.0, "dem_res_m": 25.0, "landcover_res_m": 10.0,
               "sources": ["mdt", "pnoa", "worldcover", "geoid", "coastline", "bathymetry"],
               "build_steps": ["sea", "dem", "ortho", "landmarks", "landcover"]},
}

# --- Sea (OSM coastline from Overpass, see fetchers/coastline.py and build/sea.py) -------------------------
OVERPASS_URL = "https://overpass-api.de/api/interpreter"
OVERPASS_TIMEOUT_S = 180
SEA_FLOOR_M = -5.0          # orthometric DEM height under the sea without bathymetry: the water surface (0 m) covers it
SEA_FLOOR_MAX_M = -1.0      # with bathymetry: the sea floor is never above this (EMODnet calls tidal flats land)
SEA_RGB = (24, 50, 72)      # replaces the PNOA "no coverage" white over the sea

# --- Catastro INSPIRE Buildings (fetchers/catastro.py, build/catastro.py) ---------------------------------------
CATASTRO_BU_FEED = "https://www.catastro.hacienda.gob.es/INSPIRE/buildings/ES.SDGC.BU.atom.xml"
CATASTRO_ATTRIBUTION = ("Buildings: Dirección General del Catastro (Ministerio de Hacienda), INSPIRE Buildings, "
                        "free reuse with attribution")

# --- OSM (Geofabrik) ---------------------------------------------------------------
GEOFABRIK_INDEX_URL = "https://download.geofabrik.de/index-v1.json"
GEOFABRIK_MIN_AGE_S = 24 * 3600           # download Geofabrik files at most once per day

# --- SIOSE AR / IGN land cover (INSPIRE WFS) ------------------------------------------
LANDCOVER_WFS_URL = "https://servicios.idee.es/wfs-inspire/ocupacion-suelo"
LANDCOVER_TYPENAME = "lcv:LandCoverUnit"
LANDCOVER_PAGE = 1000

# --- Water: IGN hydrography, JRC Global Surface Water, EMODnet bathymetry (fetchers hydro, gsw, bathymetry) ----
# IGN "Hidrografía" (INSPIRE HY-P, the BTN25 water) over OGC API Features, GeoJSON in WGS84 (CRS84).
HYDRO_API_URL = "https://api-features.idee.es/collections/{collection}/items"
HYDRO_COLLECTIONS = ["standingwater", "watercourse", "wetland", "damorweir"]
HYDRO_PAGE = 1000
HYDRO_ATTRIBUTION = ("Hydrography (lakes, reservoirs, watercourses, wetlands, dams): "
                     "© Instituto Geográfico Nacional de España, CC BY 4.0, scne.es")
# JRC Global Surface Water 1984-2021 v1.4, occurrence (% of valid observations that saw water), 10x10 degree tiles
# named by their north-west corner; tiled GeoTIFFs read by window like WorldCover.
GSW_URL = ("https://storage.googleapis.com/global-surface-water/downloads2021/occurrence/"
           "occurrence_{tile}v1_4_2021.tif")
GSW_ATTRIBUTION = ("Surface water occurrence: EC JRC / Google, Global Surface Water 1984-2021 v1.4 (Copernicus "
                   "Programme, free of charge without restriction of use); Pekel et al. (2016), Nature 540, 418-422")
# EMODnet Digital Bathymetry (DTM), mean depth, 1/16 arc minute (~115 m), WCS 2.0.1 (metres, negative below sea level)
BATHY_WCS_URL = "https://ows.emodnet-bathymetry.eu/wcs"
BATHY_COVERAGE = "emodnet__mean"
BATHY_ATTRIBUTION = "Bathymetry: EMODnet Bathymetry Consortium, EMODnet Digital Bathymetry (DTM), CC BY 4.0"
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

# --- ESA WorldCover --------------------------------------------------------------------
WORLDCOVER_URL = (
    "https://esa-worldcover.s3.eu-central-1.amazonaws.com/v200/2021/map/"
    "ESA_WorldCover_10m_2021_v200_{tile}_Map.tif"
)

# --- Geoid grid (EGM08-REDNAP), from the PROJ CDN ------------------------------------
GEOID_URL = "https://cdn.proj.org/es_ign_egm08-rednap.tif"
GEOID_NAME = "EGM08-REDNAP (es_ign_egm08-rednap.tif)"

CANOPY_ATTRIBUTION = ("Canopy height: Meta and World Resources Institute (WRI), Global Canopy Height Map v2, CC BY 4.0")
MFE_ATTRIBUTION = ("Forest species and cover: Mapa Forestal de España 1:25.000 (MFE25), "
                   "© Ministerio para la Transición Ecológica y el Reto Demográfico (MITECO), CC BY 4.0")

ATTRIBUTION = [
    "Elevation (MDT05) and orthophotos (PNOA): © Instituto Geográfico Nacional de España, CC BY 4.0, scne.es",
    "Land cover (SIOSE AR / CODIIGE): © Instituto Geográfico Nacional de España, CC BY 4.0",
    "ESA WorldCover 2021 v200: © ESA WorldCover project 2021 / Contains modified Copernicus Sentinel data (2021) processed by ESA WorldCover consortium, CC BY 4.0",
    "OpenStreetMap: © OpenStreetMap contributors, ODbL 1.0 (https://www.openstreetmap.org/copyright)",
    CATASTRO_ATTRIBUTION,
    "Geoid EGM08-REDNAP: © Instituto Geográfico Nacional de España, via PROJ-data (CC BY 4.0)",
]
# HYDRO_ATTRIBUTION, GSW_ATTRIBUTION and BATHY_ATTRIBUTION are added to a workspace's list by the build steps that
# use them (hydro, dem), like the canopy and MFE credits (forest).
