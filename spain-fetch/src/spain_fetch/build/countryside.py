"""The countryside of Spain: pastures, dehesas and irrigated fields as the farmers declared them (SIGPAC), given to fetch_core's step."""
from __future__ import annotations

from fetch_core.build import countryside

from .crops import declared

PASTURE = {62, 63, 64, 65}           # cod_producto: permanent pasture, grassland, pasture with shrubs, pasture with trees
WOODED = {65}                        # the dehesa: oaks over grass


def run(ws, log) -> dict:
    c = countryside.Country(credits=["Declared pastures and irrigated fields: SIGPAC, Fondo Espanol de Garantia Agraria (FEGA)"])
    for g, p, i in declared(ws):
        if p["crop"] in PASTURE:
            c.pastures.append(countryside.Pasture(g, f"sigpac:{i}", p["crop"] in WOODED))
        elif p.get("irrigated") and g.area > 2e4:
            c.irrigated.append((g, f"sigpac:{i}"))
    log(f"  declared: {len(c.pastures)} pastures, {len(c.irrigated)} large irrigated fields")
    return countryside.run(ws, log, c)
