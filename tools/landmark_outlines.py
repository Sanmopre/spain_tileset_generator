"""Outlines of the modelled landmarks from OpenStreetMap, in metres east and north of each landmark's anchor.

    python tools/landmark_outlines.py <folder of workspaces>

Writes regions/es/landmarks/models/outlines.json, which the landmark models (regions/es/landmarks/models/*.py) read:
their walls stand where the real ones do. Needs workspaces that hold the landmarks with their building layers.
© OpenStreetMap contributors, ODbL.
"""
import glob
import json
import sys
from pathlib import Path

import numpy as np
import pyogrio
import shapely
from pyproj import Transformer

OUT = Path(__file__).resolve().parents[1] / "regions/es/landmarks/models/outlines.json"
# name -> workspace, anchor lon, lat, radius in metres, area below which a part is left out[, only parts of this name; or words,
# of which one has to be in the name or be the id, with | for a space]
PLACES = {
    "bernabeu": ("norte", -3.688273, 40.453055, 60, 5000),
    "puerta_europa_oeste": ("norte", -3.689850, 40.466980, 60, 600, "Puerta de Europa Oeste"),
    "puerta_europa_este": ("norte", -3.688200, 40.466710, 60, 600, "Puerta de Europa Este"),
    "torre_picasso": ("norte", -3.693017, 40.450295, 20, 1500),
    "torre_moeve": ("torres", -3.687750, 40.475730, 60, 20, "Torre Moeve"),
    "torre_pwc": ("torres", -3.687945, 40.476698, 60, 200, "Torre PwC"),
    "torre_cristal": ("torres", -3.687510, 40.478207, 60, 200, "Torre de Cristal"),
    "torre_emperador": ("torres", -3.686821, 40.479104, 60, 200, "Torre Emperador"),
    "torre_caleido": ("torres", -3.689110, 40.477660, 100, 20, "Torre Caleido"),
    "las_ventas": ("ventas", -3.663190, 40.432080, 75, 15),
    "palacio_real": ("centro", -3.714300, 40.417900, 130, 15),
    "almudena": ("centro", -3.714550, 40.415700, 75, 8),
    "san_francisco": ("centro", -3.714450, 40.410400, 55, 200),
    "manzanares": ("manza", -3.861850, 40.727220, 30, 100),
    "catedral_sevilla": ("sevilla", -5.993050, 37.385900, 110, 8),
    "torre_del_oro": ("sevilla", -5.996316, 37.382403, 15, 10),
    "plaza_espana": ("sevilla", -5.986700, 37.377100, 190, 25),
    "setas": ("sevilla", -5.991770, 37.393227, 60, 1000),
    "puerta_alcala": ("alcala", -3.688680, 40.419980, 30, 5),
    "cibeles": ("alcala", -3.692000, 40.418900, 90, 10),
    "metropolis": ("alcala", -3.697200, 40.418850, 35, 10),
    "metropolitano": ("metro", -3.599500, 40.436200, 120, 5000),
    "torre_sevilla": ("torresev", -6.010297, 37.391322, 60, 200, "Torre Sevilla"),
    "alcazar_toledo": ("toledo", -4.020600, 39.858000, 90, 20, "w1173930255 w1552568906 w1173930256 w1552568907 w1552568908 w1173930253 w1173930254 w1552572679 w1552572682"),
    "catedral_toledo": ("toledo", -4.023700, 39.857100, 70, 20, "Catedral"),
    "san_juan_reyes": ("toledo", -4.031700, 39.857700, 50, 20, "San Juan de los Reyes"),
    "puerta_bisagra": ("toledo", -4.025000, 39.862700, 50, 20, "Puerta de Bisagra"),
    "carlos_v": ("granada", -3.589940, 37.176760, 60, 20, "Carlos V"),
    "alcazaba": ("granada", -3.591760, 37.177080, 80, 20, "Alcazaba"),
    "nazaries": ("granada", -3.589680, 37.177560, 90, 20, "w1227822815 w1484416229 w1484416226 w197859973 w1484408899 w1484408902 w1484408898 w1484408904 w1484408905 w197859974 Comares"),
    "catedral_granada": ("granada", -3.599100, 37.176500, 95, 20, "Catedral Torre|San|Miguel Sagrario Capilla|Real"),
    "mezquita": ("cordoba", -4.779400, 37.878900, 140, 20, "Mezquita"),
    "calahorra": ("cordoba", -4.776620, 37.875640, 30, 20, "Calahorra"),
    "palau_arts": ("valencia_cac", -0.355900, 39.458000, 90, 2000, "Arts"),
    "museu_ciencies": ("valencia_cac", -0.351850, 39.455600, 150, 2000, "Museu"),
    "umbracle": ("valencia_cac", -0.353760, 39.455360, 150, 2000, "Umbracle w1103809345"),
    "hemisferic": ("valencia_cac", -0.353870, 39.456690, 70, 2000, "Hemisf"),
    "agora": ("valencia_cac", -0.349740, 39.453920, 60, 2000, "gora"),
    "catedral_valencia": ("valencia", -0.375200, 39.475300, 90, 20, "Catedral"),
    "serranos": ("valencia", -0.375900, 39.479200, 50, 20, "Serrans"),
    "quart": ("valencia", -0.383900, 39.475800, 50, 20, "Quart"),
    "lonja_seda": ("valencia", -0.378400, 39.474400, 50, 20, "Llotja"),
    "sagrada_familia": ("sagrada", 2.174400, 41.403600, 90, 1000, "Sagrada"),
    "torre_glories": ("sagrada", 2.189515, 41.403514, 60, 500, "Gl"),
    "arc_triomf": ("sagrada", 2.180650, 41.391010, 30, 20, "Arc"),
    "hotel_w": ("barceloneta", 2.190000, 41.368400, 90, 2000, "W|Barcelona"),
    "hotel_arts": ("barceloneta", 2.196220, 41.386890, 60, 500, "Hotel|Arts"),
    "torre_mapfre": ("barceloneta", 2.197350, 41.387780, 60, 500, "Torre|Mapfre"),
    "colom": ("barceloneta", 2.177770, 41.375800, 30, 10, "Monument|a|Colom"),
    "guggenheim": ("bilbao", -2.934000, 43.268700, 110, 50, "Guggenheim w118506112"),
    "torre_iberdrola": ("bilbao", -2.938650, 43.267980, 60, 500, "Torre|Iberdrola"),
    "san_mames": ("bilbao", -2.949400, 43.264200, 130, 5000, "r4005431"),
}


def main(root: Path) -> None:
    out = {k: v for k, v in json.loads(OUT.read_text(encoding="utf-8")).items() if k in PLACES} if OUT.exists() else {}
    for name, (ws, lon, lat, radius, least, *only) in PLACES.items():
        db = glob.glob(str(root / ws / "db" / "*.gpkg"))
        if not db:
            print(f"{name}: no workspace {ws}, kept as it was")
            continue
        crs = json.loads((root / ws / "manifest.json").read_text())["workspace"]["crs"]
        here = f"+proj=aeqd +lat_0={lat} +lon_0={lon} +datum=WGS84"
        x, y = Transformer.from_crs("EPSG:4326", crs, always_xy=True).transform(lon, lat)
        local = Transformer.from_crs(crs, here, always_xy=True)
        layer = next(k for k in ("osm_buildings_osm", "osm_buildings") if k in set(pyogrio.list_layers(db[0])[:, 0]))
        meta, _, geoms, data = pyogrio.raw.read(db[0], layer=layer,
                                                bbox=(x - radius, y - radius, x + radius, y + radius))
        col = dict(zip(meta["fields"], data))
        parts, seen = [], set()
        for i, wkb in enumerate(geoms):
            g = shapely.transform(shapely.from_wkb(wkb), lambda p: np.column_stack(local.transform(p[:, 0], p[:, 1])))
            for p in shapely.get_parts(g):
                key = (round(p.centroid.x, 1), round(p.centroid.y, 1), round(p.area), str(col["height"][i]))
                if p.area < least or p.distance(shapely.Point(0, 0)) > radius or key in seen:
                    continue
                called = str(col["name"][i] or "")
                if only and only[0] not in called and not any(w == str(col["osm_id"][i]) or w.replace("|", " ") in called for w in only[0].split(" ")):
                    continue
                seen.add(key)
                p = shapely.simplify(p, 0.05)
                num = lambda k: None if col[k][i] != col[k][i] or col[k][i] is None else round(float(col[k][i]), 2)
                parts.append({"id": str(col["osm_id"][i]), "name": str(col["name"][i] or ""), "height": num("height"),
                              "min_height": num("min_height"), "roof": str(col["roof_shape"][i] or ""),
                              "rings": [np.round(shapely.get_coordinates(r)[:-1], 2).tolist()
                                        for r in (p.exterior, *p.interiors)]})
        out[name] = {"lon": lon, "lat": lat, "parts": parts}
        print(f"{name}: {len(parts)} outlines")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    rows = ",\n".join(f' {json.dumps(k)}: {json.dumps(v, ensure_ascii=False, separators=(",", ":"))}' for k, v in sorted(out.items()))
    OUT.write_text('{\n' + rows + '\n}\n', encoding="utf-8")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
