"""Constants of the shared fetcher core: limits, global sources and their endpoints. A country fetcher adds its
own (national endpoints, profiles, attribution) in its config module, which re-exports these."""
from __future__ import annotations

USER_AGENT = "digital-twin-fetch/0.1 (prototype; +https://github.com/ local project)"

GEO_CRS = "EPSG:4326"
CHUNK_SIZE_M = 2500.0            # chunk grid step, in the workspace CRS (projected, metres)
DEFAULT_BUFFER_M = 1000.0

# Per-host concurrency (plan: 2 to 4 parallel requests per host)
MAX_PER_HOST = 3
MAX_JOBS = 2 * MAX_PER_HOST    # chunk jobs in flight per source (memory, and chunks finish in order)
MAX_RETRIES = 6
HTTP_TIMEOUT_S = 180.0

LANDCOVER_RES_M = 1.0

# --- Sea (OSM coastline from Overpass, see fetchers/coastline.py and build/sea.py) -------------------------
OVERPASS_URL = "https://overpass-api.de/api/interpreter"
OVERPASS_TIMEOUT_S = 180
SEA_FLOOR_M = -5.0          # orthometric DEM height under the sea without bathymetry: the water surface (0 m) covers it
SEA_FLOOR_MAX_M = -1.0      # with bathymetry: the sea floor is never above this (EMODnet calls tidal flats land)
SEA_RGB = (24, 50, 72)      # replaces an orthophoto's "no coverage" white over the sea

# --- OSM (Geofabrik) ---------------------------------------------------------------
GEOFABRIK_INDEX_URL = "https://download.geofabrik.de/index-v1.json"
GEOFABRIK_MIN_AGE_S = 24 * 3600           # download Geofabrik files at most once per day

# --- Overture Maps (fetchers/overture.py): OpenStreetMap-derived layers by bounding box, for when Geofabrik is out of reach
OVERTURE_BUCKET = "overturemaps-us-west-2"
OVERTURE_REGION = "us-west-2"
OVERTURE_ATTRIBUTION = ("Overture Maps Foundation (overturemaps.org), from OpenStreetMap (ODbL 1.0), "
                        "Microsoft ML Buildings (ODbL) and others")

# --- Global water: JRC Global Surface Water, EMODnet bathymetry (fetchers gsw, bathymetry) -----------------------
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

# --- ESA WorldCover --------------------------------------------------------------------
WORLDCOVER_URL = (
    "https://esa-worldcover.s3.eu-central-1.amazonaws.com/v200/2021/map/"
    "ESA_WorldCover_10m_2021_v200_{tile}_Map.tif"
)

WORLDCOVER_ATTRIBUTION = ("ESA WorldCover 2021 v200: © ESA WorldCover project 2021 / Contains modified Copernicus "
                          "Sentinel data (2021) processed by ESA WorldCover consortium, CC BY 4.0")
# --- Sentinel-2 L2A as Cloud Optimized GeoTIFFs (AWS open data, no account): fetcher sentinel2, build step seasons -----
S2_URL = "https://sentinel-cogs.s3.us-west-2.amazonaws.com"
S2_YEARS = (2023, 2024)
S2_ATTRIBUTION = "Seasons of the ground: contains modified Copernicus Sentinel data (2023-2024)"

OSM_ATTRIBUTION = "OpenStreetMap: © OpenStreetMap contributors, ODbL 1.0 (https://www.openstreetmap.org/copyright)"

# --- The horizon: the land around the area (fetcher and build step horizon) -----------------------------------------
HORIZON_M = 200_000.0       # how far past the area it goes; 0: none (init --horizon)
# (reach past the area, cell of photo and classes, cell of heights and water), all metres; the last one goes to HORIZON_M
HORIZON_LEVELS = [(12_000.0, 10.0, 30.0), (60_000.0, 40.0, 60.0), (1e9, 120.0, 120.0)]
HORIZON_MAX_PX = 6000       # along a side of a grid: larger areas get larger cells
HORIZON_JOBS = 8
COP_DEM_URL = ("https://copernicus-dem-30m.s3.amazonaws.com/Copernicus_DSM_COG_10_{ns}_00_{ew}_00_DEM/"
               "Copernicus_DSM_COG_10_{ns}_00_{ew}_00_DEM.tif")
COP_WBM_URL = ("https://copernicus-dem-30m.s3.amazonaws.com/Copernicus_DSM_COG_10_{ns}_00_{ew}_00_DEM/AUXFILES/"
               "Copernicus_DSM_COG_10_{ns}_00_{ew}_00_WBM.tif")
S2_COMPOSITE_URL = ("https://esa-worldcover-s2.s3.eu-central-1.amazonaws.com/rgbnir/2021/{ns}/"
                    "ESA_WorldCover_10m_2021_v200_{ns}{ew}_S2RGBNIR.tif")
EGM2008_URL = "https://cdn.proj.org/us_nga_egm08_25.tif"
# Towns and woods around the area, standing on the horizon (fetcher and build step around)
AROUND_M = 25_000.0         # how far past the area they go; 0: none (init --around)
AROUND_TREES_M = 1200.0    # single trees up to here, pieces of wood beyond
AROUND_CANOPY_M = 6.0       # cell of the canopy heights
AROUND_DEM_M = 30.0
HORIZON_ATTRIBUTION = [
    "Horizon heights: Copernicus DEM GLO-30, © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under "
    "COPERNICUS by the European Union and ESA; all rights reserved",
    "Horizon colours and land cover: © ESA WorldCover project / Contains modified Copernicus Sentinel data (2021) processed by "
    "ESA WorldCover consortium, CC BY 4.0"]
