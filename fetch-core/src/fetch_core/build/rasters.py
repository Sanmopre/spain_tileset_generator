"""Small raster helpers: VRT mosaics (the gdalbuildvrt equivalent) and COG writing; reading a database layer."""
from __future__ import annotations

import os
from pathlib import Path
from xml.sax.saxutils import escape

import rasterio
import rasterio.shutil
from rasterio.transform import Affine

from ..grid import chunks_extent


def workspace_grid(ws, res: float):
    """The common grid every normalized raster shares: the chunk extent at `res`."""
    x0, y0, x1, y1 = chunks_extent(ws.chunks)
    w = int(round((x1 - x0) / res))
    h = int(round((y1 - y0) / res))
    return Affine(res, 0, x0, 0, -res, y1), w, h, (x0, y0, x1, y1)


def build_vrt(files: list[Path], out: Path, transform: Affine, width: int, height: int, crs_wkt: str,
              dtype: str, bands: int, nodata=None, color_interp=None) -> Path:
    """Mosaic VRT of rasters that share the grid's resolution."""
    gdt = {"uint8": "Byte", "float32": "Float32", "int16": "Int16"}[dtype]
    res = transform.a
    parts = [f'<VRTDataset rasterXSize="{width}" rasterYSize="{height}">',
             f"<SRS>{escape(crs_wkt)}</SRS>",
             "<GeoTransform>" + ", ".join(repr(v) for v in transform.to_gdal()) + "</GeoTransform>"]
    infos = []
    for f in files:
        with rasterio.open(f) as ds:
            infos.append((f, ds.width, ds.height, ds.bounds, ds.res))
    for b in range(1, bands + 1):
        parts.append(f'<VRTRasterBand dataType="{gdt}" band="{b}">')
        if nodata is not None:
            parts.append(f"<NoDataValue>{nodata}</NoDataValue>")
        if color_interp:
            parts.append(f"<ColorInterp>{color_interp[b - 1]}</ColorInterp>")
        for f, w, h, bnd, r in infos:
            xoff = (bnd.left - transform.c) / res
            yoff = (transform.f - bnd.top) / res
            xs = (bnd.right - bnd.left) / res
            ys = (bnd.top - bnd.bottom) / res
            src = "ComplexSource" if nodata is not None else "SimpleSource"
            parts.append(
                f"<{src}><SourceFilename relativeToVRT=\"0\">{escape(str(Path(f).resolve()))}</SourceFilename>"
                f"<SourceBand>{b}</SourceBand>"
                f'<SrcRect xOff="0" yOff="0" xSize="{w}" ySize="{h}"/>'
                f'<DstRect xOff="{xoff:.6f}" yOff="{yoff:.6f}" xSize="{xs:.6f}" ySize="{ys:.6f}"/>'
                + (f"<NODATA>{nodata}</NODATA>" if nodata is not None else "")
                + f"</{src}>")
        parts.append("</VRTRasterBand>")
    parts.append("</VRTDataset>")
    out.write_text("\n".join(parts), encoding="utf-8")
    return out


def write_cog(src_path: Path, out: Path, **opts) -> Path:
    tmp = out.with_name(out.stem + ".part.tif")
    if tmp.exists():
        tmp.unlink()
    rasterio.shutil.copy(str(src_path), str(tmp), driver="COG", **opts)
    os.replace(tmp, out)
    return out


def write_array_cog(arr, out: Path, transform, crs, nodata=None, **opts) -> Path:
    """Writes a 2-D or 3-D array to a temporary GTiff, then converts it to a COG."""
    if arr.ndim == 2:
        arr = arr[None]
    tmp = out.with_name(out.stem + ".tmp.tif")
    prof = dict(driver="GTiff", width=arr.shape[2], height=arr.shape[1], count=arr.shape[0],
                dtype=arr.dtype.name, crs=crs, transform=transform, nodata=nodata, tiled=True,
                compress="DEFLATE", BIGTIFF="IF_SAFER")
    with rasterio.open(tmp, "w", **prof) as dst:
        dst.write(arr)
    write_cog(tmp, out, **opts)
    tmp.unlink(missing_ok=True)
    return out


def load_layer(path, layer):
    """(shapely geometries, {field: values}) of a GeoPackage layer; empty when the file or the layer is missing."""
    import numpy as np
    import pyogrio
    import pyogrio.raw as R
    import shapely
    if not Path(path).exists() or layer not in {l[0] for l in pyogrio.list_layers(path)}:
        return np.array([], dtype=object), {}
    meta, _, geoms, data = R.read(path, layer=layer)
    return shapely.from_wkb(geoms), {f: data[i] for i, f in enumerate(meta["fields"])}
