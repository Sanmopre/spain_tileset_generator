"""spain-fetch's own build steps (national sources); the generic ones (sea, osm, airport, landmarks, heights) are
fetch_core's."""


def steps() -> dict:
    from . import around, catastro, countryside, crops, dem, floods, forest, hydro, landcover, ortho
    return {"around": around.run, "dem": dem.run, "ortho": ortho.run, "catastro": catastro.run, "hydro": hydro.run,
            "landcover": landcover.run, "forest": forest.run, "crops": crops.run, "countryside": countryside.run,
            "floods": floods.run}
