"""Catastro INSPIRE Buildings and Cadastral Parcels (Dirección General del Catastro): one zip of GML per municipality.

The ATOM download service has a top feed with one entry per territorial office (province) and a feed per office with
one entry per municipality; every entry carries its bounding box (georss:polygon, lat lon). The municipalities whose
box meets the buffered AOI are downloaded to raw/catastro/<code>.zip (building, buildingpart and otherconstruction GML,
in the municipality's UTM zone), and their plots to raw/parcels/<code>.zip (source `parcels`, a service of its own with
the same layout). Navarra and the Basque Country keep their own cadastres and are not in this service.
"""
from __future__ import annotations

import json
import re
from urllib.parse import quote, urlsplit, urlunsplit

from shapely.geometry import box, shape

from .. import config

ENTRY_RE = re.compile(r"<entry>(.*?)</entry>", re.S)
TITLE_RE = re.compile(r"<title>\s*(.*?)\s*</title>", re.S)
LINK_RE = re.compile(r'<link[^>]*rel="enclosure"[^>]*href="([^"]+)"')
POLY_RE = re.compile(r"<georss:polygon>\s*(.*?)\s*</georss:polygon>", re.S)
UPDATED_RE = re.compile(r"<updated>\s*(.*?)\s*</updated>")


def parse_feed(xml: str) -> list[dict]:
    """Entries of an ATOM feed: title, href, updated, bbox (lon0, lat0, lon1, lat1) or None."""
    out = []
    for body in ENTRY_RE.findall(xml):
        link = LINK_RE.search(body)
        if not link:
            continue
        bbox = None
        poly = POLY_RE.search(body)
        if poly:
            v = [float(x) for x in poly.group(1).split()]
            lats, lons = v[0::2], v[1::2]
            bbox = (min(lons), min(lats), max(lons), max(lats))
        title = TITLE_RE.search(body)
        updated = UPDATED_RE.search(body)
        out.append({"title": title.group(1).strip() if title else "", "href": link.group(1).strip(), "bbox": bbox,
                    "updated": updated.group(1) if updated else None})
    return out


def decode(raw: bytes) -> str:
    """The feeds are ISO-8859-1 (municipality names with accents and Ñ): use the encoding the XML declares."""
    m = re.match(rb'<\?xml[^>]*encoding="([^"]+)"', raw.lstrip())
    try:
        return raw.decode(m.group(1).decode() if m else "utf-8")
    except (LookupError, UnicodeDecodeError):
        return raw.decode("latin-1")


def https(url: str) -> str:
    """The service lists http:// links and paths with spaces; fetch them over https, quoted."""
    p = urlsplit(url)
    return urlunsplit(("https", p.netloc, quote(p.path), p.query, p.fragment))


def municipality_code(href: str) -> str:
    m = re.search(r"A\.ES\.SDGC\.(?:BU|CP)\.(\d{5})\.zip", href)
    return m.group(1) if m else re.sub(r"\W", "_", href.rsplit("/", 1)[-1])


def town_name(title: str) -> str:
    return re.sub(r"\s*(buildings|cadastral ?parcels?)\s*$", "", title, flags=re.I)


async def fetch(ws, http, log) -> dict:
    return await _fetch(ws, http, log, "catastro", config.CATASTRO_BU_FEED, config.CATASTRO_ATTRIBUTION)


async def fetch_parcels(ws, http, log) -> dict:
    return await _fetch(ws, http, log, "parcels", config.CATASTRO_CP_FEED, config.PARCELS_ATTRIBUTION)


async def _fetch(ws, http, log, source: str, feed_url: str, credit: str) -> dict:
    out = ws.raw(source)
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    area = shape(next(f for f in aoi["features"] if f["properties"].get("role") == "buffered")["geometry"])
    hits = lambda e: e["bbox"] is not None and area.intersects(box(*e["bbox"]))  # noqa: E731

    top = parse_feed(decode(await http.get_bytes(https(feed_url))))
    offices = [e for e in top if hits(e)]
    log(f"  {source}: {len(offices)} territorial office(s): {', '.join(e['title'] for e in offices)}")
    towns = []
    for o in offices:
        feed = parse_feed(decode(await http.get_bytes(https(o["href"]))))
        towns += [e for e in feed if hits(e)]
    summary = {"municipalities": len(towns), "downloaded": 0, "cached": 0, "failed": 0}
    names = []
    for t in towns:
        code = municipality_code(t["href"])
        names.append(town_name(t["title"]))
        dest = out / f"{code}.zip"
        if ws.is_done(dest) and (ws.entry(dest) or {}).get("updated") == t["updated"]:
            summary["cached"] += 1
            continue
        url = https(t["href"])
        try:
            await http.download(url, dest)
        except Exception as ex:
            ws.record_failure(dest, source, None, repr(ex))
            log(f"  {source} {t['title']}: FAILED {ex}")
            summary["failed"] += 1
            continue
        ws.record_file(dest, source=source, url=url, chunk=None, crs=None, vintage=t["updated"],
                       extra={"municipality": town_name(t["title"]), "code": code,
                              "updated": t["updated"], "bbox": t["bbox"]})
        summary["downloaded"] += 1
        log(f"  {source} {t['title']}: ok ({dest.stat().st_size / 1e6:.1f} MB)")
    log(f"  {source}: {len(towns)} municipalities: {', '.join(names)}")
    ws.set_vintage(source, max((t["updated"] or "" for t in towns), default=None))
    att = ws.manifest.setdefault("attribution", [])
    if credit not in att:
        att.append(credit)
    return summary
