"""spain-fetch's own sources (one module each, `async def fetch(ws, http, log) -> dict`), plus the core's global ones."""


def fetchers() -> dict:
    from fetch_core.fetchers import around, bathymetry, coastline, gsw, horizon, names, osm, overture, sentinel2, worldcover

    from . import catastro, city_objects, city_roofs, city_trees, floods, geoid, heights, hydro, mdt, mfe, pnoa, sigpac, siose, transport
    return {
        "mdt": mdt.fetch,
        "pnoa": pnoa.fetch,
        "osm": osm.fetch,
        "overture": overture.fetch,
        "siose": siose.fetch,
        "sigpac": sigpac.fetch,
        "mfe": mfe.fetch,
        "city_trees": city_trees.fetch,
        "city_objects": city_objects.fetch,
        "city_roofs": city_roofs.fetch,
        "worldcover": worldcover.fetch,
        "geoid": geoid.fetch,
        "coastline": coastline.fetch,
        "catastro": catastro.fetch,
        "parcels": catastro.fetch_parcels,
        "hydro": hydro.fetch,
        "transport": transport.fetch,
        "lidar_grids": heights.fetch,
        "gsw": gsw.fetch,
        "bathymetry": bathymetry.fetch,
        "horizon": horizon.fetch,
        "around": around.fetch,
        "sentinel2": sentinel2.fetch,
        "names": names.fetch,
        "floods": floods.fetch,
    }
