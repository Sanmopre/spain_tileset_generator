import math

from spain_fetch.build.osm import barrier_row, energy_row, railway_row


def test_railways():
    r = railway_row({"railway": "rail", "gauge": "1668", "electrified": "contact_line", "voltage": "3000",
                     "bridge": "viaduct"})
    assert r["gauge"] == 1668 and r["voltage"] == 3000 and r["bridge"] == "viaduct" and r["tunnel"] == ""
    assert railway_row({"railway": "abandoned"}) is None
    assert railway_row({"railway": "subway"}) is None                        # metro: underground by default
    assert railway_row({"railway": "subway", "bridge": "yes"})["railway"] == "subway"
    assert railway_row({"railway": "rail", "location": "underground"})["tunnel"] == "yes"


def test_barriers():
    assert barrier_row({"barrier": "wall"})["height"] == 1.8
    assert barrier_row({"barrier": "fence", "height": "2.5 m"})["height"] == 2.5
    assert barrier_row({"barrier": "hedge", "height": "300"})["height"] == 1.4  # nonsense height: the default
    assert barrier_row({"barrier": "kerb"}) is None


def test_energy():
    e = energy_row({"power": "generator", "generator:source": "wind", "rotor:diameter": "90", "height": "80"})
    assert e["source"] == "wind" and e["rotor_diameter"] == 90 and e["height"] == 80
    s = energy_row({"power": "substation", "substation": "transmission", "voltage": "220000;66000"})
    assert s["voltage"] == 220000 and math.isnan(s["height"])
    assert energy_row({"power": "tower"}) is None
