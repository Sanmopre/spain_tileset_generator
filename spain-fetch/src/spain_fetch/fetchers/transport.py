"""IGN transport networks (INSPIRE TN) from the IGN OGC API Features: kilometre posts of roads and railways, and which railways are electrified.

Saved in the words of the build steps `stations` and `motorway` (fetch_core/build), GeoJSON in WGS84:
  raw/transport/km_posts.geojson   points: network ("road" or "rail"), line (id of the road or railway), km
  raw/transport/railways.geojson   lines: electrified ("yes", "no"), gauge (mm)
What the source does not say is left out of the properties."""
from __future__ import annotations

import json

from fetch_core.fetchers.common import aoi_bbox

from .. import config
from .hydro import fetch_collection


def km_post(p: dict) -> dict | None:
    line = p.get("localid_vial") or ""
    network = "road" if line.startswith("VIAL") else "rail" if line.startswith("FFCC") else None
    return {"network": network, "line": line, "km": int(p["numero"])} if network and p.get("numero") is not None else None


def railway(p: dict) -> dict | None:
    if p.get("fictitious") == "true":
        return None
    out = {}
    if p.get("electrified") in ("true", "false"):
        out["electrified"] = "yes" if p["electrified"] == "true" else "no"
    if p.get("nominalgauge"):
        out["gauge"] = float(p["nominalgauge"])
    return out or None


FILES = {"km_posts": ("markerpost", km_post), "railways": ("railwaylink", railway)}


async def fetch(ws, http, log) -> dict:
    out, bbox, summary, counts = ws.raw("transport"), aoi_bbox(ws), {}, {}
    for name, (collection, read) in FILES.items():
        dest = out / f"{name}.geojson"
        entry = ws.entry(dest)
        if entry and entry.get("bbox") == bbox and ws.is_done(dest):
            summary["cached"] = summary.get("cached", 0) + 1
            counts[name] = entry.get("features", 0)
            continue
        url = config.HYDRO_API_URL.format(collection=collection)
        try:
            feats = []
            for f in await fetch_collection(http, collection, bbox):
                p = read(f.get("properties") or {})
                if p:
                    feats.append({"type": "Feature", "id": f.get("id"), "properties": p, "geometry": f["geometry"]})
            part = dest.with_name(dest.name + ".part")
            part.write_text(json.dumps({"type": "FeatureCollection", "bbox": bbox, "features": feats}, ensure_ascii=False), encoding="utf-8")
            part.replace(dest)
        except Exception as ex:
            ws.record_failure(dest, "transport", None, repr(ex))
            log(f"  transport {name}: FAILED {ex}")
            summary["failed"] = summary.get("failed", 0) + 1
            continue
        ws.record_file(dest, source="transport", url=url, chunk=None, crs="OGC:CRS84", vintage=None, extra={"bbox": bbox, "features": len(feats), "collection": collection})
        counts[name] = len(feats)
        log(f"  transport {name}: {len(feats)} features")
        summary["downloaded"] = summary.get("downloaded", 0) + 1
    ws.set_vintage("transport", {"source": "IGN Redes de Transporte (INSPIRE TN), OGC API Features", "features": counts})
    if any(counts.values()):
        credits = ws.manifest.setdefault("attribution", [])
        if config.TRANSPORT_ATTRIBUTION not in credits:
            credits.append(config.TRANSPORT_ATTRIBUTION)
    return summary
