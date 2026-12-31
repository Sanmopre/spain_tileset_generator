"""Which trees grow where in Spain: the species of the national forest map (its numbers), and what is likely where no map says it.

A mix is {scientific name: share}. The tiler picks one of them for every tree whose species nobody recorded, mostly the same one within
120 m and one that grows to the measured height (tiler/src/trees.cpp; the names are those of tools/make_tree_assets.py KINDS, by genus
or by genus and species)."""
from __future__ import annotations

# the last two digits of SP1..SP3 of the forest map (the numbers of the national forest inventory)
MFE_SPECIES = {
    17: "cedrus atlantica", 21: "pinus sylvestris", 22: "pinus uncinata", 23: "pinus pinea", 24: "pinus halepensis", 25: "pinus nigra", 26: "pinus pinaster",
    27: "pinus canariensis", 28: "pinus radiata", 31: "abies alba", 32: "abies pinsapo", 33: "picea abies", 34: "pseudotsuga menziesii", 35: "larix",
    36: "cupressus sempervirens", 37: "juniperus communis", 38: "juniperus thurifera", 39: "juniperus phoenicea", 41: "quercus robur", 42: "quercus petraea",
    43: "quercus pyrenaica", 44: "quercus faginea", 45: "quercus ilex", 46: "quercus suber", 47: "quercus canariensis", 48: "quercus rubra", 51: "populus alba",
    52: "populus tremula", 53: "tamarix", 54: "alnus glutinosa", 55: "fraxinus angustifolia", 56: "ulmus minor", 57: "salix", 58: "populus nigra",
    61: "eucalyptus globulus", 62: "eucalyptus camaldulensis", 63: "eucalyptus", 64: "eucalyptus nitens", 65: "ilex aquifolium", 66: "olea europaea",
    67: "ceratonia siliqua", 68: "arbutus unedo", 69: "phoenix canariensis", 71: "fagus sylvatica", 72: "castanea sativa", 73: "betula", 74: "corylus avellana",
    75: "juglans regia", 76: "acer", 77: "tilia", 78: "sorbus", 79: "platanus", 92: "robinia pseudoacacia", 94: "laurus nobilis", 95: "prunus",
}

# in towns: the commonest of the inventories of street and park trees
INLAND_TOWN = {"platanus": .22, "ulmus": .14, "sophora": .11, "celtis": .10, "pinus pinea": .08, "robinia": .07, "prunus": .07, "cupressus": .05, "aesculus": .04,
               "tilia": .04, "acer": .04, "cedrus": .03, "populus": .03, "olea": .02, "ligustrum": .02}
MEDITERRANEAN_TOWN = {"platanus": .16, "phoenix": .11, "washingtonia": .07, "citrus": .11, "jacaranda": .08, "celtis": .09, "ficus": .08, "pinus halepensis": .08, "tipuana": .05,
                      "melia": .05, "cupressus": .04, "ceratonia": .03, "robinia": .03, "olea": .03, "populus": .02}
ANDALUSIAN_TOWN = {"citrus": .26, "platanus": .12, "jacaranda": .09, "phoenix": .09, "washingtonia": .05, "melia": .08, "celtis": .07, "ficus": .06, "tipuana": .05, "pinus pinea": .05,
                   "cupressus": .04, "robinia": .03, "ligustrum": .03}
ATLANTIC_TOWN = {"platanus": .28, "tilia": .16, "acer": .12, "betula": .08, "quercus robur": .08, "magnolia grandiflora": .06, "prunus": .06, "aesculus": .05, "cedrus": .04, "liquidambar": .04,
                 "populus": .03}
# in the country, from the forest map of Spain (what covers most of each region)
ATLANTIC = {"eucalyptus": .27, "quercus robur": .23, "castanea": .14, "pinus pinaster": .10, "pinus radiata": .08, "betula": .06, "alnus": .05, "fagus": .05, "salix": .02}
ATLANTIC_HIGH = {"fagus": .38, "quercus petraea": .18, "quercus pyrenaica": .16, "betula": .14, "pinus sylvestris": .14}
MOUNTAIN = {"pinus sylvestris": .48, "pinus nigra": .22, "quercus pyrenaica": .16, "fagus": .08, "juniperus thurifera": .06}
DEHESA = {"quercus ilex": .82, "quercus suber": .10, "quercus faginea": .02, "olea": .03, "fraxinus": .02, "pinus pinea": .01}
SOUTH_WEST = {"quercus ilex": .46, "quercus suber": .18, "eucalyptus camaldulensis": .10, "pinus pinea": .16, "olea": .06, "fraxinus": .02, "populus": .02}
MEDITERRANEAN = {"pinus halepensis": .60, "quercus ilex": .17, "ceratonia": .05, "olea": .06, "pinus pinea": .04, "populus": .03, "cupressus": .03, "phoenix": .02}
NORTH_EAST = {"pinus halepensis": .30, "quercus ilex": .28, "pinus sylvestris": .10, "pinus nigra": .10, "quercus faginea": .08, "quercus suber": .05, "platanus": .02, "populus": .04, "fagus": .03}
PLATEAU = {"quercus ilex": .44, "pinus pinea": .13, "pinus pinaster": .16, "quercus faginea": .09, "populus": .09, "pinus halepensis": .04, "juniperus thurifera": .03, "ulmus": .02}
CANARIES = {"pinus canariensis": .55, "phoenix": .18, "laurus": .15, "eucalyptus": .05, "ceratonia": .04, "tamarix": .03}
CANARIES_TOWN = {"phoenix": .24, "ficus": .16, "washingtonia": .12, "jacaranda": .10, "tipuana": .08, "pinus canariensis": .08, "melia": .06, "citrus": .06, "acacia": .05, "schinus": .05}


def coast_km(lon: float, lat: float) -> float:
    """roughly: the distance to the Mediterranean or to the Gulf of Cadiz"""
    import math
    shore = [(-7.4, 37.2), (-6.4, 36.8), (-5.6, 36.0), (-4.4, 36.7), (-3.0, 36.75), (-2.2, 36.75), (-1.6, 37.4), (-0.7, 37.65), (-0.4, 38.4), (0.2, 38.75), (-0.3, 39.5), (0.5, 40.5), (1.2, 41.1),
             (2.2, 41.4), (3.2, 41.9), (3.2, 42.4)]
    best = 1e9
    for (ax, ay), (bx, by) in zip(shore, shore[1:]):
        k = math.cos(math.radians(lat))
        px, py, qx, qy = (lon - ax) * k, lat - ay, (bx - ax) * k, by - ay
        t = min(1.0, max(0.0, (px * qx + py * qy) / (qx * qx + qy * qy)))
        best = min(best, math.hypot(px - t * qx, py - t * qy) * 111.2)
    return best


def atlantic(lon: float, lat: float) -> bool:
    """the green north: Galicia, and north of the Cantabrian range"""
    return lat > 41.85 and lon < -7.0 or lat > 42.95 and lon < -1.6


def native(lon: float, lat: float, height: float, town: bool) -> dict[str, float]:
    """the mix of a place: lon, lat (degrees), height above the sea (m), in a town or in the country"""
    if lat < 30:
        return CANARIES_TOWN if town else CANARIES
    sea = coast_km(lon, lat)
    if town:
        if atlantic(lon, lat):
            return ATLANTIC_TOWN
        if lat < 38.4 and lon < -1.9 and height < 750:
            return ANDALUSIAN_TOWN
        return MEDITERRANEAN_TOWN if sea < 45 and height < 350 or lon > 1.3 and lat < 40.2 else INLAND_TOWN
    if atlantic(lon, lat):
        return ATLANTIC if height < 650 else ATLANTIC_HIGH
    if height > 1250:
        return MOUNTAIN
    if lon > 1.2 and lat < 40.3 or lon > -2.6 and lat < 41 and height < 900 or sea < 35 and lon > -4.9 and lat < 41:
        return MEDITERRANEAN
    if lon > -0.8 and lat >= 41:
        return NORTH_EAST
    if lat < 40.4 and lon < -4.0:
        return SOUTH_WEST if sea < 90 and height < 250 else DEHESA
    return PLATEAU


def stand(codes, tenths) -> dict[str, float]:
    """The mix of a stand of the forest map: its species (up to three) and how many tenths of it each one covers."""
    out: dict[str, float] = {}
    for c, o in zip(codes, tenths):
        try:
            name = MFE_SPECIES.get(int(c) % 100)
            part = float(o) if o is not None and str(o) not in ("", "nan") else 0.0
        except (TypeError, ValueError):
            continue
        if name:
            out[name] = out.get(name, 0.0) + max(part, 1.0)
    total = sum(out.values())
    return {k: round(v / total, 1) or .1 for k, v in out.items()} if total else {}


class Palette:
    """Numbers for the mixes of a workspace, for band 2 of norm/forest.tif: the first ones are the groups of species, one byte in all."""

    def __init__(self, groups: dict[int, tuple]):
        self.groups = groups
        self.mixes: dict[tuple, int] = {}
        self.entries: dict[int, dict] = {k: {"name": v[0], "model_group": v[1], "height_range_m": list(v[2])} for k, v in groups.items()}

    def number(self, mix: dict[str, float], like: int) -> int:
        """the number of a mix; `like`: the group that gives the kind of model and the height where nothing was measured, and that stands
        for it when there are no numbers left"""
        if not mix:
            return like
        key = (like, *sorted(mix.items()))
        if key not in self.mixes:
            if max(self.entries) >= 250:
                return like
            n = max(self.entries) + 1
            self.mixes[key] = n
            self.entries[n] = {**self.entries[like], "name": " + ".join(k for k, _ in sorted(mix.items(), key=lambda kv: -kv[1])[:3]), "species": mix}
        return self.mixes[key]
