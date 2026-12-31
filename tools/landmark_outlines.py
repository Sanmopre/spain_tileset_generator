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
# name -> workspace, anchor lon, lat, radius in metres, area below which a part is left out[, only parts of this name]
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
        meta, _, geoms, data = pyogrio.raw.read(db[0], layer="osm_buildings_osm",
                                                bbox=(x - radius, y - radius, x + radius, y + radius))
        col = dict(zip(meta["fields"], data))
        parts, seen = [], set()
        for i, wkb in enumerate(geoms):
            g = shapely.transform(shapely.from_wkb(wkb), lambda p: np.column_stack(local.transform(p[:, 0], p[:, 1])))
            for p in shapely.get_parts(g):
                key = (round(p.centroid.x, 1), round(p.centroid.y, 1), round(p.area), str(col["height"][i]))
                if p.area < least or p.distance(shapely.Point(0, 0)) > radius or key in seen:
                    continue
                if only and only[0] not in str(col["name"][i] or ""):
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
