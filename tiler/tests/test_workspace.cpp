// The workspace contract (schema 2): everything regional comes from the manifest, nothing from the tiler.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "workspace.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// A minimal workspace: manifest, classes and AOI, in a temp folder.
fs::path makeWorkspace(const std::string& name, const json& manifest) {
    const fs::path dir = fs::temp_directory_path() / ("tiler_test_ws_" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::ofstream(dir / "manifest.json") << manifest.dump();
    const json classes = {{"version", 1},
                          {"classes", json::array({{{"id", 0}, {"name", "unknown"}, {"color", {1, 2, 3}}},
                                                   {{"id", 7}, {"name", "water"}, {"color", {0, 0, 255}}, {"is_water", true}},
                                                   {{"id", 9}, {"name", "shrub"}, {"color", {0, 128, 0}}}})}};
    std::ofstream(dir / "classes.json") << classes.dump();
    const json ring = json::array({json::array({{9.0, 50.0}, {9.1, 50.0}, {9.1, 50.1}, {9.0, 50.1}, {9.0, 50.0}})});
    const json aoi = {{"type", "FeatureCollection"},
                      {"features", json::array({{{"type", "Feature"},
                                                 {"properties", {{"role", "buffered"}}},
                                                 {"geometry", {{"type", "Polygon"}, {"coordinates", ring}}}}})}};
    std::ofstream(dir / "aoi.geojson") << aoi.dump();
    return dir;
}

json germanManifest() {
    return {{"schema_version", "2.0.0"},
            {"workspace",
             {{"name", "test"},
              {"crs", "EPSG:25832"},
              {"region",
               {{"country", "DE"},
                {"driving_side", "left"},  // not true for Germany: only to see that it is read
                {"vertical_datum", "DHHN2016"},
                {"rail_gauge_m", 1.435},
                {"wall_material", "brick"},
                {"cadastre", {{"id", "alkis"}, {"name", "ALKIS"}, {"use_codes", "a, b"}}},
                {"hydrography", {{"id", "bkg"}, {"name", "BKG"}}}}}}},
            {"build",
             {{"forest",
               {{"species_groups",
                 {{"2", {{"name", "spruce"}, {"model_group", "conifer"}, {"height_range_m", {20, 35}}}},
                  {"5", {{"name", "beech"}, {"model_group", "broadleaf"}, {"height_range_m", {18, 30}}}}}}}}}}};
}

}  // namespace

TEST(Workspace, ReadsCrsAndRegionFromTheManifest) {
    const auto ws = st::Workspace::load(makeWorkspace("de", germanManifest()));
    EXPECT_EQ(ws.crs, "EPSG:25832");
    EXPECT_EQ(ws.region.country, "DE");
    EXPECT_TRUE(ws.region.leftHandTraffic());
    EXPECT_EQ(ws.region.verticalDatum, "DHHN2016");
    EXPECT_DOUBLE_EQ(ws.region.railGaugeM, 1.435);
    EXPECT_EQ(ws.region.wallMaterial, "brick");
    EXPECT_EQ(ws.region.cadastreId, "alkis");
    EXPECT_EQ(ws.region.hydrographyName, "BKG");
    ASSERT_EQ(ws.species.size(), 6u);
    EXPECT_EQ(ws.species[2].name, "spruce");
    EXPECT_EQ(ws.species[2].modelGroup, "conifer");
    EXPECT_FLOAT_EQ(ws.species[5].h1, 30.f);
    EXPECT_TRUE(ws.species[3].name.empty());
    EXPECT_EQ(ws.classId("water"), 7);
    EXPECT_EQ(ws.classId("shrub"), 9);
    EXPECT_EQ(ws.classId("snow_ice"), -1);
}

TEST(Workspace, NeutralDefaultsWithoutRegion) {
    json m = germanManifest();
    m["workspace"].erase("region");
    m["build"] = json::object();
    const auto ws = st::Workspace::load(makeWorkspace("bare", m));
    EXPECT_FALSE(ws.region.leftHandTraffic());
    EXPECT_DOUBLE_EQ(ws.region.railGaugeM, 1.435);
    EXPECT_EQ(ws.region.wallMaterial, "plaster");
    EXPECT_TRUE(ws.species.empty());
}

TEST(Workspace, RejectsOldSchemaAndBadValues) {
    json m = germanManifest();
    m["schema_version"] = "1.0.0";
    EXPECT_THROW(st::Workspace::load(makeWorkspace("v1", m)), std::runtime_error);
    m = germanManifest();
    m["workspace"].erase("crs");
    EXPECT_THROW(st::Workspace::load(makeWorkspace("nocrs", m)), std::runtime_error);
    m = germanManifest();
    m["workspace"]["region"]["driving_side"] = "middle";
    EXPECT_THROW(st::Workspace::load(makeWorkspace("side", m)), std::runtime_error);
}

TEST(Projector, UsesTheWorkspaceCrs) {
    // PROJ's database sits next to the executables (copied there by CMake): point initGdal at this one
    const char* exe = nullptr;
#ifdef _WIN32
    char* pgm = nullptr;
    if (_get_pgmptr(&pgm) == 0) exe = pgm;
#endif
    st::initGdal(exe);
    // UTM 32N: Frankfurt am Main is near easting 477 km, northing 5553 km
    st::Projector p("EPSG:25832");
    double x = 8.6821, y = 50.1109;
    ASSERT_TRUE(p.toUtm(x, y));
    EXPECT_NEAR(x, 477100, 1500);
    EXPECT_NEAR(y, 5551500, 3000);
    const double e32 = x;
    ASSERT_TRUE(p.toGeo(x, y));
    EXPECT_NEAR(x, 8.6821, 1e-9);
    EXPECT_NEAR(y, 50.1109, 1e-9);
    // the same point in another zone gives other coordinates: nothing is fixed to one zone
    st::Projector q("EPSG:25830");
    double x2 = 8.6821, y2 = 50.1109;
    ASSERT_TRUE(q.toUtm(x2, y2));
    EXPECT_GT(std::abs(x2 - e32), 100000.0);
    // geographic CRSs are refused: the tiler works in projected metres
    EXPECT_THROW(st::Projector("EPSG:4326"), std::runtime_error);
}
