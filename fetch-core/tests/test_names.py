"""The step names: what places are called.   pytest fetch-core/tests/test_names.py"""
import json

import numpy as np
import pytest
import shapely
from fetch_core.build import names
from pyproj import Transformer

X, Y = 439700.0, 4473200.0


def test_the_register_and_the_map_mean_the_same_street():
    assert names.key("CALLE RIBERA CURTIDORES") == names.key("Calle de la Ribera de Curtidores")
    assert names.key("PASEO PONTONES") == names.key("Paseo de los Pontones") != names.key("Calle de los Pontones")
    assert names.key("AVDA. CATALUÑA") == names.key("Avenida de Cataluña")
    assert names.spelled("CALLE MESON DE PAREDES") == "Calle Meson de Paredes" and names.spelled("Gran Vía") == "Gran Vía"


def test_an_address_takes_the_spelling_of_the_street_beside_it():
    streets = {"Calle de Toledo": shapely.LineString([(X, Y), (X, Y + 300)]), "Calle Toledo": shapely.LineString([(X + 5000, Y), (X + 5000, Y + 300)])}
    points = [shapely.Point(X + 12, Y + 100), shapely.Point(X + 4990, Y + 50), shapely.Point(X, Y + 900)]
    rows = [{"street": "CALLE TOLEDO"}, {"street": "CALLE TOLEDO"}, {"street": "CALLE SIN MAPA"}]
    assert names.match_addresses(points, rows, streets) == ["Calle de Toledo", "Calle Toledo", "Calle Sin Mapa"]


def test_districts_are_parts_of_the_town():
    def row(subtype, name, size, country="ES", cls="land"):
        return {"subtype": subtype, "class": cls, "country": country, "names": {"primary": name}, "geometry": shapely.to_wkb(shapely.Point(0, 0).buffer(size))}
    rows = [row("country", "España", 50), row("country", "United States", 90, "US"), row("locality", "Madrid", 5), row("neighborhood", "Comunidad de Ciudad y Tierra de Segovia", 20),
            row("macrohood", "Arganzuela", 2), row("neighborhood", "Colonia", 0.5), row("microhood", "Calle Ministriles", 0.5), row("microhood", "Imperial", 1), row("microhood", "Plaza de Cascorro", 0.1), row("region", "Comunidad de Madrid", 20), row("country", "España", 60, cls="maritime")]
    found = [(a["kind"], a["name"]) for a in names.areas_of(rows, shapely.box(-1, -1, 1, 1))]
    assert found == [("country", "España"), ("town", "Madrid"), ("district", "Arganzuela"), ("neighbourhood", "Colonia"), ("neighbourhood", "Imperial"), ("region", "Comunidad de Madrid")]


def test_a_cell_answers_for_its_points(tmp_path):
    back = Transformer.from_crs(25830, 4326, always_xy=True)
    lon, lat = back.transform(X, Y)
    street = shapely.LineString([(X - 2000, Y), (X + 2000, Y)])
    report = names.write(tmp_path / "names", "EPSG:25830", (lon - 0.006, lat - 0.006, lon + 0.006, lat + 0.006), {"Calle Mayor": street}, [(shapely.Point(X + 5, Y + 8), "Calle Mayor", "7", "28013")],
                         [{"kind": "town", "name": "Madrid", "country": "ES", "geometry": shapely.box(lon - 1, lat - 1, lon + 1, lat + 1)}],
                         [{"name": "Plaza Mayor", "kind": "square", "geometry": shapely.box(X, Y, X + 60, Y + 60)}], ["somebody"])
    index = json.loads((tmp_path / "names" / "index.json").read_text())
    ix, iy = int(np.floor(lon / index["cell"])), int(np.floor(lat / index["cell"]))
    assert report["cells"] == len(index["cells"]) >= 2 and [ix, iy] in index["cells"] and index["areas"][0]["name"] == "Madrid"
    cell = json.loads((tmp_path / "names" / f"{ix}_{iy}.json").read_text())
    x, y, s, number, code = cell["addresses"][0]
    assert cell["streets"][s]["name"] == "Calle Mayor" and (number, code) == ("7", "28013") and abs(x - lon) < 1e-3
    assert cell["places"][0]["kind"] == "square" and cell["places"][0]["area_m2"] == 3600
    along = np.array(cell["streets"][s]["lines"][0])
    assert along[:, 0].min() >= ix * 0.01 - 0.003 and along[:, 0].max() <= (ix + 1) * 0.01 + 0.003          # only the piece of this cell
    with pytest.raises(FileNotFoundError):
        (tmp_path / "names" / "0_0.json").read_text()
