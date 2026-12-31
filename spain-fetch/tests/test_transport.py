from spain_fetch.config import ALL_BUILD_STEPS, ALL_SOURCES
from spain_fetch.fetchers.transport import km_post, railway


def test_kilometre_posts():
    assert km_post({"localid_vial": "VIAL_1", "numero": "39"}) == {"network": "road", "line": "VIAL_1", "km": 39}
    assert km_post({"localid_vial": "FFCC_2", "numero": 7})["network"] == "rail"
    assert km_post({"localid_vial": "VIAL_1"}) is None and km_post({"numero": 3}) is None


def test_railways():
    assert railway({"electrified": "true", "nominalgauge": "1668"}) == {"electrified": "yes", "gauge": 1668.0}
    assert railway({"fictitious": "true", "electrified": "true"}) is None and railway({}) is None


def test_the_steps_run_after_what_they_read():
    assert "transport" in ALL_SOURCES
    at = ALL_BUILD_STEPS.index
    assert at("osm") < at("stations") < at("motorway") < at("plots") and at("roadnet") < at("motorway")
