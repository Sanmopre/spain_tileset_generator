import shapely

from spain_fetch.build.sea import sea_polygons


def test_sea_is_on_the_right_of_the_coastline():
    box = shapely.box(0, 0, 10, 10)
    # going east: land (left) is north, sea (right) is south
    sea = sea_polygons([[(0, 5), (10, 5)]], box)
    assert abs(sum(p.area for p in sea) - 50) < 1e-9
    assert sea[0].centroid.y < 5
    # going west: the sea is north
    sea = sea_polygons([[(10, 5), (0, 5)]], box)
    assert sea[0].centroid.y > 5


def test_island_and_no_coastline():
    box = shapely.box(0, 0, 10, 10)
    # an island drawn counter-clockwise (land on the left = inside); everything around it is sea
    island = [(4, 4), (6, 4), (6, 6), (4, 6), (4, 4)]
    sea = sea_polygons([island], box)
    assert abs(sum(p.area for p in sea) - 96) < 1e-9
    assert sea_polygons([], box) == []
