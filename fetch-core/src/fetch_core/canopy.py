"""The global canopy height map v2 of Meta and the World Resources Institute (~1.2 m, CC BY 4.0), read by window from the public AWS bucket:
cloud-optimised GeoTIFFs, one per quadkey tile of level 10, in EPSG:3857; metres, uint8."""
from __future__ import annotations

import math

CANOPY_CREDIT = "Canopy height: Meta and World Resources Institute, global canopy height map v2, CC BY 4.0"
CHM_URL = "s3://dataforgood-fb-data/forests/v2/global/dinov3_global_chm_v2_ml3/chm/{qk}.tif"
CHM_LEVEL = 10
CHM_ENV = {"AWS_NO_SIGN_REQUEST": "YES", "GDAL_DISABLE_READDIR_ON_OPEN": "EMPTY_DIR", "CPL_VSIL_CURL_ALLOWED_EXTENSIONS": ".tif",
           "GDAL_HTTP_MAX_RETRY": "4", "GDAL_HTTP_RETRY_DELAY": "2"}


def quadkey(tx: int, ty: int, z: int) -> str:
    return "".join(str((1 if tx >> (i - 1) & 1 else 0) + (2 if ty >> (i - 1) & 1 else 0)) for i in range(z, 0, -1))


def quadkeys_for(lon0, lat0, lon1, lat1, z=CHM_LEVEL) -> list[str]:
    def tile(lon, lat):
        x = (lon + 180) / 360
        s = math.sin(math.radians(lat))
        y = 0.5 - math.log((1 + s) / (1 - s)) / (4 * math.pi)
        n = 2 ** z
        return int(x * n), int(y * n)
    ax, ay = tile(lon0, lat1)
    bx, by = tile(lon1, lat0)
    return [quadkey(x, y, z) for y in range(ay, by + 1) for x in range(ax, bx + 1)]
