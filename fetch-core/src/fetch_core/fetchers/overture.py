"""Overture Maps: a second way to OpenStreetMap's buildings, streets, land use and street furniture, read by bounding
box from the public GeoParquet files on Amazon S3 (only the row groups that touch the AOI are downloaded).

For places where Geofabrik cannot be reached, or where a whole regional extract is too much. The build step osm uses these
files when the workspace has no .osm.pbf (build/overture.py turns them back into OSM tags). Needs pyarrow
(pip install fetch-core[overture])."""
from __future__ import annotations

import asyncio
import os
import re

from .. import config
from .common import aoi_bbox

# file name -> theme/type of the release
TYPES = {
    "segment": "transportation/type=segment",
    "infrastructure": "base/type=infrastructure",
    "land_use": "base/type=land_use",
    "land": "base/type=land",
    "water": "base/type=water",
    "building_part": "buildings/type=building_part",
    "building": "buildings/type=building",
}


def _filesystem():
    try:
        import pyarrow.fs as pafs
    except ImportError as e:
        raise RuntimeError("the overture source needs pyarrow: pip install fetch-core[overture]") from e
    opts = {"anonymous": True, "region": config.OVERTURE_REGION}
    proxy = os.environ.get("HTTPS_PROXY") or os.environ.get("https_proxy")
    if proxy:
        opts["proxy_options"] = proxy
    ca = os.environ.get("AWS_CA_BUNDLE") or os.environ.get("SSL_CERT_FILE")
    if ca:
        opts["tls_ca_file_path"] = ca
    return pafs.S3FileSystem(**opts)


def latest_release(fs) -> str:
    import pyarrow.fs as pafs
    names = [os.path.basename(f.path) for f in fs.get_file_info(pafs.FileSelector(f"{config.OVERTURE_BUCKET}/release"))]
    names = sorted(n for n in names if re.fullmatch(r"\d{4}-\d\d-\d\d\.\d+", n))
    if not names:
        raise RuntimeError("no Overture release found")
    return names[-1]


def _read(fs, release: str, kind: str, bbox, dest, path: str = "") -> int:
    import pyarrow.compute as pc
    import pyarrow.dataset as ds
    import pyarrow.parquet as pq
    d = ds.dataset(f"{config.OVERTURE_BUCKET}/release/{release}/theme={path or TYPES[kind]}/", filesystem=fs, format="parquet")
    w, s, e, n = bbox
    f = pc.field
    t = d.to_table(filter=(f("bbox", "xmin") <= e) & (f("bbox", "xmax") >= w)
                   & (f("bbox", "ymin") <= n) & (f("bbox", "ymax") >= s))
    part = dest.with_name(dest.name + ".part")
    pq.write_table(t, part)
    part.replace(dest)
    return t.num_rows


async def fetch(ws, http, log, force: bool = False) -> dict:
    out = ws.raw("overture")
    bbox = aoi_bbox(ws, margin=0.002)
    todo = []
    for kind in TYPES:
        dest = out / f"{kind}.parquet"
        entry = ws.entry(dest)
        if force or not (entry and ws.is_done(dest) and entry.get("bbox") == bbox):
            todo.append((kind, dest))
    if not todo:
        return {"cached": len(TYPES)}
    fs = await asyncio.to_thread(_filesystem)
    release = await asyncio.to_thread(latest_release, fs)
    for kind, dest in todo:
        rows = await asyncio.to_thread(_read, fs, release, kind, bbox, dest)
        ws.record_file(dest, source="overture", url=f"s3://{config.OVERTURE_BUCKET}/release/{release}/theme={TYPES[kind]}/",
                       chunk=None, crs="EPSG:4326", vintage=f"Overture Maps {release}", extra={"bbox": bbox, "rows": rows})
        log(f"  overture {kind}: {rows} features")
    ws.set_vintage("overture", release)
    return {"downloaded": len(todo), "release": release}
