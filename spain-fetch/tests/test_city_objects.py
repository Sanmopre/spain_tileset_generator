"""Street lamps, signs, traffic lights and furniture that Madrid lists: how its tables are read, and how they join the map."""
import asyncio
import json

import numpy as np
import shapely
from pyproj import Transformer

from fetch_core.build import osm
from spain_fetch.fetchers import city_objects as co

BBOX = [-3.70, 40.40, -3.67, 40.43]
LAMPS = "tipo_bloqu,C,50;TIPOL,C,254;X_UTM,N,19,11;Y_UTM,N,19,11\nPost;LED;441900,5;4474000,5\nFV1;DESCARGA;441920,5;4474000,5\nPost;LED;100,5;200,5\n"
SIGNS = """Gis_X;Gis_Y;Fecha de Baja;Código;Descripción
441900,0;4474010,0;31-12-9999;R-308;Estacionamiento prohibido
441900,1;4474010,1;31-12-9999;CYD360CAJ;Horario
441900,2;4474010,0;31-12-9999;R-308;Estacionamiento prohibido
441900,0;4474010,0;01-02-2015;R-2;Stop
441950,0;4474010,0;31-12-9999;R-301_30;Velocidad
441960,0;4474010,0;31-12-9999;;Orientación
"""
HEADS = "id;tipo_elem;utm_x;utm_y\n1;V;441900.0;4474030.0\n2;P;441900.5;4474030.0\n3;V;441930.0;4474030.0\n"
BENCHES = '"ID";"COORD_GIS_X";"COORD_GIS_Y";"ESTADO";"MODELO"\n"7";"441905,2";"4474040,1";"OPERATIVO";"MU-16"\n"8";"441906";"4474040";"FUERA_DE_SERVICIO";""\n'


def read(name, text, encoding="utf-8-sig"):
    return co.objects(name, co.table(text.encode(encoding)), BBOX)


def test_lamps_have_their_light_and_lantern():
    got = read("300573-0-unidades-luminosas-farolas", LAMPS)
    assert [f["properties"]["tags"] for f in got] == [{"lamp_type": "led"}, {"lamp_type": "high_pressure_sodium", "lamp_mount": "lantern"}]    # (the third is elsewhere)
    assert got[0]["properties"]["kind"] == "highway=street_lamp"


def test_signs_of_one_post_hang_together():
    got = read("300273-0-senales-verticales", SIGNS, "cp1252")
    assert [f["properties"]["tags"]["plates"] for f in got] == ["no_parking;hours", "limit_30"]       # the sign of 2015 is gone, the nameless one has no picture
    assert got[0]["properties"]["tags"]["plates:back"] == "no_parking"                                 # the same sign for the other direction


def test_every_plate_has_a_model():
    models = json.loads((co.__file__ and __import__("pathlib").Path(co.__file__).parents[4] / "assets/models/models.json").read_text(encoding="utf-8"))["models"]
    wanted = {n for _, n in co.PLATES} | {co.plate(f"R-301_{v}") for v in (10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 120)}
    assert not [n for n in wanted if f"plate_{n}" not in models]
    assert co.plate("R-301_33") == "" and co.plate("S-13Old") == "crossing" and co.plate("") == ""


def test_heads_of_one_mast_and_furniture():
    assert [f["properties"]["tags"]["heads"] for f in read("207240-0-trafico-cabezas-semaforos", HEADS)] == ["2", "1"]
    bench, = read("300095-0-mobiliario-bancos", BENCHES)
    assert bench["properties"]["kind"] == "amenity=bench" and bench["properties"]["ref"] == "madrid:300095:7"


def test_the_newest_file_is_taken():
    files = [{"format": "CSV", "url": f"https://x/bancos_{d}_0658.csv"} for d in ("20250101", "20270101", "20260101")] + [{"format": "XLSX", "url": "https://x/b_20280101.xlsx"}]
    assert co.newest({"resources": files}).endswith("20270101_0658.csv")


class Ws:
    crs = "EPSG:25830"

    def __init__(self, root): self.root, self.manifest, self.failed = root, {}, []
    def p(self, *a): return self.root.joinpath(*a)
    def raw(self, s): self.p("raw", s).mkdir(parents=True, exist_ok=True); return self.p("raw", s)
    def entry(self, p): return None
    def record_file(self, *a, **k): pass
    def record_failure(self, *a, **k): self.failed.append(a)
    def set_vintage(self, *a): pass


class Http:
    async def get_bytes(self, url, params=None):
        if params:
            return json.dumps({"result": {"resources": [{"format": "CSV", "url": params["id"]}]}}).encode()
        if url == "300051-0-fuentes":
            raise OSError("down")
        return {"300573-0-unidades-luminosas-farolas": LAMPS, "300273-0-senales-verticales": SIGNS}.get(url, BENCHES if "mobiliario" in url or "bicis" in url else HEADS).encode()


def test_they_join_the_map(tmp_path, monkeypatch):
    ws = Ws(tmp_path)
    monkeypatch.setattr(co, "aoi_bbox", lambda ws, margin: BBOX)
    report = asyncio.run(co.fetch(ws, Http(), lambda s: None))
    assert report == {"downloaded": 1, "failed": 1} and ws.failed                  # one list is down: the others are there, and it is said
    mapped = [shapely.to_wkb(shapely.Point(x, y)) for x, y in ((441905, 4474001), (442100, 4474001), (441903, 4474030))]
    cols = {"osm_id": ["n1", "n2", "n3"], "kind": ["highway=street_lamp", "highway=street_lamp", "highway=traffic_signals"], "name": [""] * 3, "tags": ["{}"] * 3}
    geoms, cols = osm.listed_objects(ws, list(mapped), cols, lambda s: None)
    assert cols["listed"][:3] == ["twice", "", "twice"] and set(cols["listed"][3:]) == {"city"}       # a lamp of the map far from any listed one stays
    assert len(geoms) == len(cols["kind"]) == len(cols["listed"]) and "Ayuntamiento de Madrid" in ws.manifest["attribution"][0]


def test_without_lists_the_map_is_as_it_was(tmp_path):
    geoms, cols = osm.listed_objects(Ws(tmp_path), [b"x"], {"kind": ["amenity=bench"]}, print)
    assert geoms == [b"x"] and cols == {"kind": ["amenity=bench"], "listed": [""]}
