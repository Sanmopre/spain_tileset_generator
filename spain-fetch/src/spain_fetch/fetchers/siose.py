"""SIOSE AR land cover (INSPIRE LandCoverUnit, CODIIGE codes) from the IGN WFS, per chunk.

When the WFS is down (its GetFeature answers 503 for days at times), the same polygons are read from the map service of
the same data: GetFeatureInfo gives the whole polygons around a point, so points are asked until the chunk is covered."""
from __future__ import annotations

import asyncio
import json
import xml.etree.ElementTree as ET

import numpy as np
import pyogrio
import shapely
from shapely import to_wkb
from shapely.geometry import MultiPolygon, Polygon, box, shape

from .. import config
from fetch_core.fetchers.common import run_all

NS = {
    "wfs": "http://www.opengis.net/wfs/2.0",
    "gml": "http://www.opengis.net/gml/3.2",
    "lcv": "http://inspire.ec.europa.eu/schemas/lcv/4.0",
    "base": "http://inspire.ec.europa.eu/schemas/base/3.3",
    "xlink": "http://www.w3.org/1999/xlink",
}
HREF = "{http://www.w3.org/1999/xlink}href"


def _ring(el) -> list[tuple[float, float]]:
    pl = el.find(".//gml:posList", NS)
    if pl is not None:
        v = np.array(pl.text.split(), dtype=float)
        dim = int(pl.get("srsDimension", "2"))
        v = v.reshape(-1, dim)[:, :2]
        return [tuple(p) for p in v]
    return [tuple(map(float, p.text.split()[:2])) for p in el.findall(".//gml:pos", NS)]


def _polygons(geom_el) -> list[Polygon]:
    polys = []
    for patch in list(geom_el.iter("{%s}PolygonPatch" % NS["gml"])) + list(geom_el.iter("{%s}Polygon" % NS["gml"])):
        ext = patch.find("gml:exterior", NS)
        if ext is None:
            continue
        holes = [_ring(i) for i in patch.findall("gml:interior", NS)]
        p = Polygon(_ring(ext), [h for h in holes if len(h) >= 4])
        if not p.is_valid:
            p = p.buffer(0)
        if not p.is_empty:
            polys.append(p)
    return polys


def parse_page(xml: bytes) -> tuple[list[dict], int]:
    root = ET.fromstring(xml)
    if root.tag.endswith("ExceptionReport"):
        raise ValueError(xml[:400].decode("utf-8", "replace"))
    feats = []
    for unit in root.iter("{%s}LandCoverUnit" % NS["lcv"]):
        lid = unit.findtext(".//base:localId", default="", namespaces=NS)
        geom_el = unit.find("lcv:geometry", NS)
        obs = unit.find(".//lcv:LandCoverObservation", NS)
        if geom_el is None or obs is None:
            continue
        cls = obs.find("lcv:class", NS)
        code = cls.get(HREF, "").rstrip("/").split("/")[-1] if cls is not None else ""
        pct = 100
        for mv in obs.findall("lcv:mosaic/lcv:LandCoverValue", NS):
            c = mv.find("lcv:class", NS)
            if c is not None and c.get(HREF, "").endswith("/" + code):
                pct = int(float(mv.findtext("lcv:coveredPercentage", default="100", namespaces=NS)))
        date = obs.findtext("lcv:observationDate", default="", namespaces=NS)
        polys = _polygons(geom_el)
        if not polys:
            continue
        g = polys[0] if len(polys) == 1 else MultiPolygon([q for p in polys for q in getattr(p, "geoms", [p])])
        feats.append({"local_id": lid, "codiige": code, "dominant_pct": pct, "obs_date": date[:10], "geom": g})
    returned = int(root.get("numberReturned", len(feats)))
    return feats, returned


def parse_info(data: bytes) -> list[dict]:
    """GetFeatureInfo (GeoJSON) -> the same rows as parse_page. Other layers of the map (CORINE, far out) are left out."""
    out = []
    for f in json.loads(data).get("features", []):
        p = f.get("properties") or {}
        if not p.get("codiige") or not f.get("geometry"):
            continue
        g = shape(f["geometry"])
        if not g.is_valid:
            g = g.buffer(0)
        out.append({"local_id": p.get("id_polygon") or f.get("id", ""), "codiige": str(p["codiige"]), "dominant_pct": 100,
                    "obs_date": str(p.get("fecha_observacion") or "")[:10], "geom": g})
    return out


def open_points(area, step: float = 120.0, min_m2: float = 250.0) -> list[tuple[float, float]]:
    """Where to ask next: a point inside every uncovered piece, and a grid of them over the large ones."""
    pts = []
    for g in getattr(area, "geoms", [area]):
        if g.geom_type != "Polygon" or g.area < min_m2:
            continue
        x0, y0, x1, y1 = g.bounds
        if g.area > 4 * step * step:
            xs, ys = np.meshgrid(np.arange(x0 + step / 2, x1, step), np.arange(y0 + step / 2, y1, step))
            inside = shapely.contains_xy(g, xs.ravel(), ys.ravel())
            pts += list(zip(xs.ravel()[inside].tolist(), ys.ravel()[inside].tolist()))
        p = g.representative_point()
        pts.append((p.x, p.y))
    return pts


async def by_points(http, bounds, rounds: int = 40) -> list[dict]:
    """Every polygon that touches `bounds`, from the map service."""
    left = box(*bounds)
    found: dict[str, dict] = {}

    async def ask(x, y):
        data = await http.get_bytes(config.LANDCOVER_WMS_URL, {
            "SERVICE": "WMS", "VERSION": "1.3.0", "REQUEST": "GetFeatureInfo", "CRS": config.WORK_CRS,
            "LAYERS": config.LANDCOVER_WMS_LAYER, "QUERY_LAYERS": config.LANDCOVER_WMS_LAYER, "STYLES": "",
            # (2 m a pixel: further out the map changes to the coarser SIOSE 2014; BUFFER, in pixels, ends at 50)
            "BBOX": f"{x - 100},{y - 100},{x + 100},{y + 100}", "WIDTH": "100", "HEIGHT": "100", "I": "50", "J": "50",
            "INFO_FORMAT": "application/json", "BUFFER": "50", "FEATURE_COUNT": "1000"})
        return x, y, parse_info(data)

    for _ in range(rounds):
        pts = open_points(left)
        if not pts:
            break
        new, blank = [], []
        for x, y, feats in await asyncio.gather(*(ask(*p) for p in pts[:400])):
            for f in feats:
                if f["local_id"] not in found:
                    found[f["local_id"]] = f
                    new.append(f["geom"])
            if not any(f["geom"].buffer(0.5).covers(shapely.Point(x, y)) for f in feats):
                blank.append(box(x - 8, y - 8, x + 8, y + 8))  # nothing mapped here: do not ask again
        # (grown a little, so that no slivers stay between neighbours)
        seen = [shapely.buffer(g, 0.4) for g in new] + blank
        left = left.difference(shapely.union_all(seen))
    return list(found.values())


def write_gpkg(path, feats: list[dict]) -> None:
    geoms = np.array([to_wkb(f["geom"].buffer(0) if not f["geom"].is_valid else f["geom"]) for f in feats], dtype=object)
    fields = ["local_id", "codiige", "dominant_pct", "obs_date"]
    data = [np.array([f[k] for f in feats], dtype=object if k != "dominant_pct" else np.int32) for k in fields]
    pyogrio.raw.write(path, geometry=geoms, field_data=data, fields=fields, layer="landcover", driver="GPKG",
                  geometry_type="MultiPolygon", crs=config.WORK_CRS, promote_to_multi=True)


def opener(path):
    pyogrio.read_info(path)


async def fetch(ws, http, log) -> dict:
    out = ws.raw("siose")
    years: dict[str, int] = {}
    wfs_down = False

    async def wfs(x0, y0, x1, y1) -> list[dict]:
        feats: list[dict] = []
        start = 0
        while True:
            params = {
                "SERVICE": "WFS", "VERSION": "2.0.0", "REQUEST": "GetFeature",
                "TYPENAMES": config.LANDCOVER_TYPENAME, "SRSNAME": config.WORK_CRS,
                "BBOX": f"{x0},{y0},{x1},{y1},urn:ogc:def:crs:EPSG::25830",
                "COUNT": str(config.LANDCOVER_PAGE), "STARTINDEX": str(start),
            }
            page, returned = parse_page(await http.get_bytes(config.LANDCOVER_WFS_URL, params, attempts=3))
            feats.extend(page)
            if returned < config.LANDCOVER_PAGE:
                return feats
            start += returned

    async def job(chunk) -> str:
        dest = out / f"{chunk.id}.gpkg"
        if ws.is_done(dest, opener):
            return "cached"
        x0, y0, x1, y1 = chunk.bounds()
        nonlocal wfs_down
        url = f"{config.LANDCOVER_WFS_URL} {config.LANDCOVER_TYPENAME}"
        try:
            feats = None
            if not wfs_down:
                try:
                    feats = await wfs(x0, y0, x1, y1)
                except Exception as e:
                    wfs_down = True
                    log(f"  siose: the WFS does not answer ({str(e)[:80]}), reading the polygons from the map service")
            if feats is None:
                feats = await by_points(http, (x0, y0, x1, y1))
                url = f"{config.LANDCOVER_WMS_URL} {config.LANDCOVER_WMS_LAYER}"
            part = dest.with_name(dest.stem + ".part.gpkg")
            part.unlink(missing_ok=True)
            write_gpkg(part, feats)
            part.replace(dest)
        except Exception as e:
            ws.record_failure(dest, "siose", chunk.id, repr(e))
            log(f"  siose {chunk.id}: FAILED {e}")
            return "failed"
        file_years: dict[str, int] = {}
        for f in feats:
            y = f["obs_date"][:4]
            file_years[y] = file_years.get(y, 0) + 1
        ws.record_file(dest, source="siose", url=url,
                       chunk=chunk.id, crs=config.WORK_CRS,
                       vintage=",".join(sorted(file_years)) or None,
                       extra={"features": len(feats), "observation_years": file_years})
        log(f"  siose {chunk.id}: {len(feats)} polygons")
        return "downloaded"

    summary = await run_all(ws.chunks, job)
    # aggregate from the per-file entries so re-runs never double count
    for e in ws.manifest["files"].values():
        if e["source"] == "siose":
            per_year = e.get("observation_years") or ({e["vintage"]: e.get("features", 0)} if e.get("vintage") else {})
            for k, v in per_year.items():
                years[k] = years.get(k, 0) + v
    ws.set_vintage("siose", {"observation_years (polygons per chunk file)": years})
    return summary
