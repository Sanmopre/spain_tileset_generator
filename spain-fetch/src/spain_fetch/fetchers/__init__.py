"""One module per source. Each exposes `async def fetch(ws, http, log) -> dict` (a summary)."""
from . import bathymetry, catastro, coastline, geoid, gsw, hydro, mdt, osm, pnoa, siose, worldcover

FETCHERS = {
    "mdt": mdt.fetch,
    "pnoa": pnoa.fetch,
    "osm": osm.fetch,
    "siose": siose.fetch,
    "worldcover": worldcover.fetch,
    "geoid": geoid.fetch,
    "coastline": coastline.fetch,
    "catastro": catastro.fetch,
    "hydro": hydro.fetch,
    "gsw": gsw.fetch,
    "bathymetry": bathymetry.fetch,
}
