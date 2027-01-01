"""The ground beside the ramps of road tunnels.

An elevation model of a few metres a cell shows a ramp as a dent with soft edges: pavements and streets beside it would lean into the
cutting, and its walls would end in the slope. The dent is closed here: under a ramp and for some metres around it the ground is laid
between the heights around. The ramp itself keeps the depth that was measured (Solver in roads/tunnels.py gets both grounds).

norm/tunnel_ground.npz remembers the cells that were changed, so that the step starts from the measured ground when it runs again."""
from __future__ import annotations

import numpy as np
import rasterio
import rasterio.features
import rasterio.fill
import shapely

from .heights import NODATA
from .rasters import write_array_cog

SOFT = 4.5        # metres beside a ramp that the dent reaches
BACK = 14.0       # metres behind the mouth, over the tunnel
GRIDS = ("orthometric", "ellipsoidal")


def _write(ws, k, a, like):
    write_array_cog(a, ws.norm(f"dem_{k}.tif"), like["transform"], like["crs"], nodata=NODATA, compress="DEFLATE", predictor=3, overview_resampling="average")


def _read(ws):
    out = {}
    for k in GRIDS:
        with rasterio.open(ws.norm(f"dem_{k}.tif")) as ds:
            out[k], like = ds.read(1), {"transform": ds.transform, "crs": ds.crs}
    return out, like


def undo(ws) -> None:
    """The measured ground again, wherever no other step has changed it since."""
    memo = ws.norm("tunnel_ground.npz")
    if not memo.exists():
        return
    with np.load(memo) as m:
        cells, rise, new, shape = m["cells"], m["rise"], m["new"], tuple(m["shape"])
    grids, like = _read(ws)
    now = grids["orthometric"]
    if now.shape == shape:
        mine = np.abs(now.flat[cells] - new) < 1e-3
        if mine.any():
            for k in GRIDS:
                grids[k].flat[cells[mine]] -= rise[mine]
                _write(ws, k, grids[k], like)
    memo.unlink()


def fill(ws, open_, covered) -> int:
    """Closes the dents of the ramps (polygons) in the elevation models. How many cells were raised."""
    if not len(open_) or not ws.norm("dem_orthometric.tif").exists():
        return 0
    ramps = shapely.union_all(list(open_))
    around = ramps.buffer(SOFT)
    if len(covered):
        around = around.union(shapely.union_all(list(covered)).intersection(ramps.buffer(BACK)).buffer(SOFT))
    grids, like = _read(ws)
    z = grids["orthometric"]
    inside = rasterio.features.rasterize([around], z.shape, transform=like["transform"], all_touched=True).astype(bool)
    known = ~inside & (z != NODATA)
    laid = rasterio.fill.fillnodata(z.astype("float32").copy(), mask=known.astype("uint8"), max_search_distance=80, smoothing_iterations=3)
    rise = np.where(inside & (z != NODATA) & (laid != NODATA) & np.isfinite(laid), laid - z, 0.0).astype("float32")
    cells = np.flatnonzero(rise > 0.02)
    if not len(cells):
        return 0
    for k in GRIDS:
        grids[k].flat[cells] += rise.flat[cells]
        _write(ws, k, grids[k], like)
    np.savez_compressed(ws.norm("tunnel_ground.npz"), cells=cells, rise=rise.flat[cells], new=grids["orthometric"].flat[cells], shape=np.array(z.shape))
    return len(cells)
