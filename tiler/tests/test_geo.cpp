#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

#include "tile_journal.hpp"

#include "geo.hpp"

using namespace st;

TEST(Geo, EcefRoundTrip) {
    for (auto [lon, lat, h] : {std::tuple{-3.87, 40.72, 950.0}, std::tuple{2.65, 39.57, 30.0}, std::tuple{0.0, 0.0, 0.0}}) {
        const Vec3 p = geodeticToEcef(lon, lat, h);
        const Vec3 g = ecefToGeodetic(p);
        EXPECT_NEAR(g[0], lon, 1e-9);
        EXPECT_NEAR(g[1], lat, 1e-9);
        EXPECT_NEAR(g[2], h, 1e-4);
    }
}

TEST(Geo, EcefKnownValue) {
    // Equator / prime meridian at the ellipsoid: (a, 0, 0)
    const Vec3 p = geodeticToEcef(0, 0, 0);
    EXPECT_NEAR(p[0], 6378137.0, 1e-6);
    EXPECT_NEAR(p[1], 0.0, 1e-6);
    // North pole: semi-minor axis
    EXPECT_NEAR(geodeticToEcef(0, 90, 0)[2], 6356752.314245, 1e-3);
}

TEST(Geo, EnuIsOrthonormal) {
    const Enu f = enuFrame(-3.87, 40.72, 900);
    EXPECT_NEAR(norm(f.east), 1, 1e-12);
    EXPECT_NEAR(dot(f.east, f.north), 0, 1e-12);
    EXPECT_NEAR(dot(f.east, f.up), 0, 1e-12);
    const Vec3 c = cross(f.east, f.north);
    EXPECT_NEAR(c[0], f.up[0], 1e-12);
    EXPECT_NEAR(c[2], f.up[2], 1e-12);
}

TEST(Geo, YUpConversionIsRotation) {
    // (x,y,z) -> (x,z,-y) then the client's +90deg X rotation (x,y,z) -> (x,-z,y) gives the identity
    const Vec3 v{1, 2, 3};
    const Vec3 y = toYUp(v);
    const Vec3 back{y[0], -y[2], y[1]};
    EXPECT_EQ(back, v);
}

TEST(Quadtree, Level0HasTwoTiles) {
    EXPECT_EQ(tileAt(0, -90, 0).x, 0);
    EXPECT_EQ(tileAt(0, 90, 0).x, 1);
    const GeoRect r = tileRect({0, 1, 0});
    EXPECT_DOUBLE_EQ(r.west, 0);
    EXPECT_DOUBLE_EQ(r.east, 180);
    EXPECT_DOUBLE_EQ(r.south, -90);
    EXPECT_DOUBLE_EQ(r.north, 90);
}

TEST(Quadtree, ChildrenTileTheParent) {
    const TileId t = tileAt(14, -3.87, 40.72);
    const GeoRect p = tileRect(t);
    double area = 0;
    for (auto& c : t.children()) {
        const GeoRect r = tileRect(c);
        EXPECT_GE(r.west, p.west);
        EXPECT_LE(r.east, p.east);
        EXPECT_EQ(c.parent(), t);
        area += r.width() * r.height();
    }
    EXPECT_NEAR(area, p.width() * p.height(), 1e-15);
}

TEST(Quadtree, Level17SizeNearMadrid) {
    // plan: about 117 x 152 m at Madrid's latitude
    EXPECT_NEAR(tileWidthM(17, 40.4), 117, 3);
    EXPECT_NEAR(tileHeightM(17), 152, 2);
}

TEST(Polygon, ContainsAndIntersects) {
    MultiPolygon mp;
    mp.polys.push_back({{{{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}}});
    EXPECT_TRUE(mp.contains(5, 5));
    EXPECT_FALSE(mp.contains(15, 5));
    EXPECT_TRUE(mp.intersects({9, 9, 20, 20}));
    EXPECT_TRUE(mp.intersects({-5, -5, 20, 20}));  // rect contains polygon
    EXPECT_TRUE(mp.intersects({2, 2, 3, 3}));      // polygon contains rect
    EXPECT_FALSE(mp.intersects({11, 11, 20, 20}));
}

TEST(TileJournal, KeepsOnlyWholeTilesOfTheSameRun) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "tiler_test_journal";
    fs::remove_all(dir);
    const fs::path file = dir / "unfinished.txt", tile = dir / "a.glb", cut = dir / "b.glb";
    const st::Region region{-0.123456789012345678, 0.65, -0.12, 0.66, -3.25, 101.5};
    {
        st::TileJournal j(file, "k1", false);
        st::writeFile(tile, std::vector<uint8_t>(10));
        j.add("a", {region, 4, 2, 10});
        st::writeFile(cut, std::vector<uint8_t>(3));  // the disk has less than was noted
        j.add("b", {region, 4, 2, 10});
        j.add("empty", {});
    }
    std::ofstream(file, std::ios::app) << "c 10 4 2 -0.1";  // stopped in the middle of a line
    {
        st::TileJournal j(file, "k1", true);
        ASSERT_NE(j.find("a", tile), nullptr);
        EXPECT_EQ(j.find("a", tile)->region.w, region.w);  // to the last bit
        EXPECT_EQ(j.find("a", tile)->region.hi, region.hi);
        EXPECT_EQ(j.find("b", cut), nullptr);
        EXPECT_EQ(j.find("c", dir / "c.glb"), nullptr);
        ASSERT_NE(j.find("empty", dir / "empty.glb"), nullptr);
        EXPECT_FALSE(j.find("empty", dir / "empty.glb")->region.valid());
        j.add("d", {region, 1, 1, 10});
    }
    st::writeFile(dir / "d.glb", std::vector<uint8_t>(10));
    EXPECT_NE(st::TileJournal(file, "k1", true).find("d", dir / "d.glb"), nullptr);  // stopped twice
    EXPECT_EQ(st::TileJournal(file, "k2", true).size(), 0u);                          // other options
    fs::remove_all(dir);
}
