"""the answers of the WCS services with the lidar grids"""
import numpy as np
import pytest

from spain_fetch.fetchers.heights import parse

BODY = b"""--wcs\r
Content-Type: application/asc\r
\r
ncols        3
nrows        2
xllcorner    439000.000000000000
yllcorner    4472600.000000000000
cellsize     2.500000000000
NODATA_value -9999
 1.500 2.000 -9999
 4.000 5.000 6.250

PROJCS["ETRS89_UTM_zone_30N"]
--wcs--"""


def test_grid_out_of_the_multipart_answer():
    a, t = parse(BODY)
    np.testing.assert_array_equal(a, [[1.5, 2, np.nan], [4, 5, 6.25]])
    assert (t.c, t.f, t.a, t.e) == (439000, 4472605, 2.5, -2.5)


def test_errors_are_not_grids():
    with pytest.raises(ValueError, match="no grid"):
        parse(b"<ows:ExceptionReport>")
    with pytest.raises(ValueError, match="cut off"):
        parse(BODY[:BODY.index(b" 4.000")])
