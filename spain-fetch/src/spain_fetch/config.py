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
ALL_SOURCES = ["mdt", "pnoa", "osm", "siose", "worldcover", "geoid", "coastline", "catastro"]
# airport grades the DEM under pavement, landmarks levels it under placed models (and must precede landcover)
ALL_BUILD_STEPS = ["sea", "dem", "ortho", "osm", "catastro", "airport", "landmarks", "landcover", "heights", "forest"]
LANDCOVER_RES_M = 1.0
PROFILES = {
    "full": {"pnoa_res_m": 0.5, "dem_res_m": 5.0, "landcover_res_m": 1.0,
             "sources": ALL_SOURCES, "build_steps": ALL_BUILD_STEPS},
    "lowres": {"pnoa_res_m": 4.0, "dem_res_m": 25.0, "landcover_res_m": 10.0,
               "sources": ["mdt", "pnoa", "worldcover", "geoid", "coastline"],
               "build_steps": ["sea", "dem", "ortho", "landmarks", "landcover"]},
}

# --- Sea (OSM coastline from Overpass, see fetchers/coastline.py and build/sea.py) -------------------------
OVERPASS_URL = "https://overpass-api.de/api/interpreter"
OVERPASS_TIMEOUT_S = 180
SEA_FLOOR_M = -5.0          # orthometric DEM height under the sea: the water surface (0 m) always covers it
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
