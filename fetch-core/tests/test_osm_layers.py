import math

from fetch_core.build.osm import barrier_row, energy_row, mast_row, railway_row, waterworks_row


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


def test_masts():
    m = mast_row({"man_made": "tower", "tower:type": "communication", "height": "85 m", "tower:construction": "lattice"})
    assert (m["kind"], m["height"], m["construction"]) == ("tower", 85.0, "lattice")
    assert mast_row({"man_made": "chimney"})["kind"] == "chimney"
    assert mast_row({"man_made": "tower", "tower:type": "bell_tower"}) is None
    assert mast_row({"man_made": "chimney", "building": "yes"})["kind"] == "chimney"  # not drawn as a house (forms)
    assert mast_row({"man_made": "crane"}) is None


def test_waterworks():
    dam = waterworks_row({"waterway": "dam", "height": "134 m", "ele": "873", "dam:type": "arch;gravity", "name": "El Atazar"})
    assert dam["kind"] == "dam" and dam["height"] == 134 and dam["crest_m"] == 873 and dam["dam_type"] == "arch"
    pier = waterworks_row({"man_made": "pier", "floating": "yes", "highway": "footway", "surface": "wood"})
    assert pier["kind"] == "pier" and pier["floating"] == "yes" and pier["highway"] == "footway"
    assert math.isnan(pier["height"]) and math.isnan(pier["width"]) and math.isnan(pier["crest_m"])
    assert math.isnan(waterworks_row({"man_made": "breakwater", "width": "9999"})["width"])  # nonsense width: the default
    assert waterworks_row({"waterway": "weir"})["kind"] == "weir"
    assert waterworks_row({"man_made": "pier", "location": "underground"}) is None
    assert waterworks_row({"waterway": "river"}) is None
