import math

from spain_fetch.build.osm import parse_voltage, power_line_row


def test_parse_voltage():
    assert parse_voltage("400000") == 400000
    assert parse_voltage("220000;66000") == 220000
    assert parse_voltage("15 kV") == 15000
    assert parse_voltage("20kv;400") == 20000
    assert math.isnan(parse_voltage(None))
    assert math.isnan(parse_voltage("medium"))


def test_power_line_row():
    row = power_line_row({"power": "line", "voltage": "132000", "cables": "6", "circuits": "2", "name": "L1"})
    assert row["power"] == "line" and row["voltage"] == 132000 and row["cables"] == 6 and row["circuits"] == 2
    assert power_line_row({"power": "minor_line"})["power"] == "minor_line"
    assert math.isnan(power_line_row({"power": "minor_line"})["voltage"])
    # underground and non-power ways are left out; power=cable only when overhead
    assert power_line_row({"power": "line", "location": "underground"}) is None
    assert power_line_row({"power": "cable", "voltage": "66000"}) is None
    assert power_line_row({"power": "cable", "location": "overhead"})["power"] == "cable"
    assert power_line_row({"highway": "primary"}) is None
