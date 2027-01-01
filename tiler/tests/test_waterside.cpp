// Around the water, on invented ground: wet banks, reeds and rocks, the spillway of a dam, and the land and sea around an area.
#include <gtest/gtest.h>

#include <cmath>
#include <functional>
#include <set>

#include "commands.hpp"
#include "invented.hpp"
#include "waterside.hpp"

using namespace st;
using namespace st::invented;

namespace {

using Cells = std::function<double(int band, double x, double y)>;

// A raster over 1 km from X0, Y0 (metres east and north of there), or over degrees.
template <class T>
void raster(const fs::path& p, int n, int bands, const Cells& f, double x0 = X0, double y0 = Y0, double side = 1000, int epsg = 25832, bool empty = false) {
    fs::create_directories(p.parent_path());
    const bool real = std::is_same_v<T, float>;
    GDALDataset* d = GetGDALDriverManager()->GetDriverByName("GTiff")->Create(p.string().c_str(), n, n, bands, real ? GDT_Float32 : GDT_Byte, nullptr);
    const double c = side / n;
    double t[6] = {x0, c, 0, y0 + side, 0, -c};
    d->SetGeoTransform(t);
    OGRSpatialReference s;
    s.importFromEPSG(epsg);
    d->SetSpatialRef(&s);
    const bool metres = epsg != 4326;
    for (int band = 1; band <= bands; ++band) {
        std::vector<T> v(size_t(n) * n);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) v[size_t(j) * n + i] = T(f(band, (metres ? 0 : x0) + (i + 0.5) * c, (metres ? 0 : y0) + side - (j + 0.5) * c));
        if (empty) d->GetRasterBand(band)->SetNoDataValue(-9999);
        ASSERT_EQ(d->GetRasterBand(band)->RasterIO(GF_Write, 0, 0, n, n, v.data(), n, n, real ? GDT_Float32 : GDT_Byte, 0, 0), CE_None);
    }
    GDALClose(d);
}

// A river 60 m wide along x (y 470 to 530, level 10) in ground that rises 1 in 10 from its edges; its bed falls to 2 m.
double beside(double y) { return std::max(0.0, std::abs(y - 500) - 30); }
struct River {
    fs::path ws, out;
    explicit River(const std::string& name) : ws(fs::temp_directory_path() / ("tiler_test_" + name)), out(ws.string() + "_out") {
        GDALAllRegister();
        makeWorkspace(ws, out);
        for (const char* dem : {"dem_ellipsoidal.tif", "dem_orthometric.tif"}) raster<float>(ws / "norm" / dem, 1000, 1, [](int, double, double y) { return 10 + 0.1 * beside(y); });
        raster<float>(ws / "norm" / "water.tif", 1000, 4, [](int band, double, double y) {
            const double in = 30 - std::abs(y - 500);
            return band == 1 ? (in > 0 ? 10.0 : -9999.0) : band == 2 ? std::clamp(in * 0.12, 0.0, 2.0) : band == 3 ? 1.0 : 0.0;
        }, X0, Y0, 1000, 25832, true);
        const fs::path db = Workspace::load(ws).db();
        fs::create_directories(db.parent_path());
        GDALDataset* d = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(db.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
        addLayer(d, "water_bodies", {{{{"id", "way_river"}, {"draw", "1"}, {"river", "1"}}, "POLYGON" + box(20, 470, 980, 530)}});
        GDALClose(d);
    }
    ~River() { std::error_code e; fs::remove_all(ws, e); fs::remove_all(out, e); }
};

}  // namespace

TEST(Waterside, BanksAreWet) {
    const River r("banks");
    const Workspace w = Workspace::load(r.ws);
    Sampler sampler(w);
    const Projector proj(w);
    double lon0 = X0 + 450, lat0 = Y0 + 440, lon1 = X0 + 550, lat1 = Y0 + 560;
    ASSERT_TRUE(proj.toGeo(lon0, lat0) && proj.toGeo(lon1, lat1));
    const int px = 120;  // a texel is about a metre
    std::vector<uint8_t> rgb(size_t(px) * px * 3, 200);
    waterside::wetBanks(sampler, proj, {lon0, lat0, lon1, lat1}, px, rgb);
    auto at = [&](double y) {  // the mean of the row at y
        const int j = std::clamp(int((560 - y) / 120 * px), 0, px - 1);
        double sum = 0;
        for (int i = 0; i < px; ++i) sum += rgb[(size_t(j) * px + i) * 3 + 1];
        return sum / px;
    };
    EXPECT_LT(at(470), 150);           // at the water's edge
    EXPECT_NEAR(at(450), 200, 1e-9);   // 2 m above it
    EXPECT_NEAR(at(555), 200, 1e-9);
    EXPECT_GT(at(500), at(472) + 10);  // the deep bed keeps more of its photo
    std::vector<uint8_t> coarse(size_t(16) * 16 * 3, 200), same = coarse;  // texels of 7 m cannot show a bank
    waterside::wetBanks(sampler, proj, {lon0, lat0, lon1, lat1}, 16, coarse);
    EXPECT_EQ(coarse, same);
}

TEST(Waterside, ReedsAndRocks) {
    const River r("reeds");
    WatersideOptions o;
    o.ws = r.ws;
    o.out = r.out;
    o.assets = fs::path(ASSETS_DIR) / "waterside";
    ASSERT_EQ(runWaterside(o), 0);
    const json doc = json::parse(std::ifstream(r.out / "waterside" / "tileset.json"));
    const json& made = doc["asset"]["extras"];
    EXPECT_GT(made["reeds"].get<int>(), 200);
    EXPECT_GT(made["rocks"].get<int>(), 0);
    const std::string all = glbText(r.out / "waterside");
    EXPECT_NE(all.find("leaves_reed"), std::string::npos);  // the name that the wind moves in Iris
    EXPECT_NE(all.find("in_water"), std::string::npos);
    // the same again, whatever the threads do
    const std::string once = all;
    o.threads = 1;
    ASSERT_EQ(runWaterside(o), 0);
    EXPECT_EQ(once.size(), glbText(r.out / "waterside").size());
}

TEST(Waterside, WhatStandsInTheWater) {
    const River r("stands");
    const Workspace w = Workspace::load(r.ws);
    Sampler sampler(w);
    DemCache dem(sampler);
    const Projector proj(w);
    const std::string in = waterside::inWater({{X0 + 500, Y0 + 500, 1.5}, {X0 + 500, Y0 + 700, 1.5}}, dem, proj);  // the second stands on land
    double lon = 0, lat = 0, h = 0, radius = 0;
    ASSERT_EQ(std::sscanf(in.c_str(), "%lf %lf %lf %lf", &lon, &lat, &h, &radius), 4);
    EXPECT_EQ(in.find(';'), in.size() - 1);  // one thing, with its end
    ASSERT_TRUE(proj.toUtm(lon, lat));
    EXPECT_NEAR(lon, X0 + 500, 0.05);
    EXPECT_NEAR(lat, Y0 + 500, 0.05);
    EXPECT_NEAR(h, 10, 0.02);
    EXPECT_NEAR(radius, 1.5, 0.01);
}

// A valley 55 m deep across x, closed by a concrete dam at x = 500; the reservoir (level 50) lies west of it.
TEST(Waterworks, TheDamHasASpillwayAndAnIntake) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_spillway", out = ws.string() + "_out";
    makeWorkspace(ws, out);
    auto ground = [](int, double x, double y) {
        const double valley = std::clamp((std::abs(y - 500) - 30) * 0.6, 0.0, 90.0);
        return x < 497 ? std::max(valley, 50.0) : valley;
    };
    for (const char* dem : {"dem_ellipsoidal.tif", "dem_orthometric.tif"}) raster<float>(ws / "norm" / dem, 500, 1, ground);
    const fs::path database = Workspace::load(ws).db();
    fs::create_directories(database.parent_path());
    GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(database.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    addLayer(db, "osm_waterworks", {{{{"osm_id", "way_dam"}, {"kind", "dam"}, {"material", "concrete"}}, line(500, 380, 500, 620)}});
    addLayer(db, "water_bodies", {{{{"id", "way_lake"}, {"draw", "1"}, {"river", "0"}}, "POLYGON" + box(100, 390, 495, 610)}});
    GDALClose(db);
    WaterworksOptions o;
    o.ws = ws;
    o.out = out;
    o.textures = "";
    testing::internal::CaptureStdout();
    ASSERT_EQ(runWaterworks(o), 0);
    const std::string said = testing::internal::GetCapturedStdout();
    EXPECT_NE(said.find("1 spillways, 1 intake towers"), std::string::npos) << said;
    EXPECT_NE(glbText(out / "waterworks").find("\"falling_water\""), std::string::npos);
    fs::remove_all(ws);
    fs::remove_all(out);
}

// Two levels around the area: land in the north, sea in the south. Nothing is drawn inside the area, and the sea is the layer water's.
TEST(Horizon, GoesAroundTheArea) {
    const River r("horizon");
    const fs::path dir = r.ws / "norm" / "horizon";
    raster<float>(dir / "geoid.tif", 16, 1, [](int, double, double) { return 40.0; }, 7, 48, 4, 4326);
    const double sides[2] = {0.2, 1.0};
    for (int i = 0; i < 2; ++i) {
        const double s = sides[i], x0 = 9.007 - s / 2, y0 = 50.0045 - s / 2;
        const std::string n = std::to_string(i);
        auto sea = [](double lat) { return lat < 49.98; };
        raster<float>(dir / (n + "_height.tif"), 400, 1, [&](int, double, double lat) { return sea(lat) ? 32.0 : 60 + 500 * (lat - 49.98); }, x0, y0, s, 4326);
        raster<uint8_t>(dir / (n + "_water.tif"), 400, 1, [&](int, double, double lat) { return sea(lat) ? 1 : 0; }, x0, y0, s, 4326);
        raster<uint8_t>(dir / (n + "_photo.tif"), 400, 3, [](int b, double, double) { return 60 + 20 * b; }, x0, y0, s, 4326);
        raster<uint8_t>(dir / (n + "_classes.tif"), 400, 1, [](int, double, double) { return 0; }, x0, y0, s, 4326);
    }
    HorizonOptions o;
    o.ws = r.ws;
    o.out = r.out;
    ASSERT_EQ(runHorizon(o), 0);
    ASSERT_EQ(runHorizonWater(o), 0);
    const json land = json::parse(std::ifstream(r.out / "horizon" / "tileset.json"));
    const auto region = land["root"]["boundingVolume"]["region"];
    const double deg = 180 / 3.14159265358979323846;
    EXPECT_LT(region[0].get<double>() * deg, 8.6);  // as wide as the coarse level
    EXPECT_GT(region[2].get<double>() * deg, 9.4);
    const std::string water = glbText(r.out / "horizon_water");
    EXPECT_NE(water.find("coastline"), std::string::npos);  // one sea with the layer water
    EXPECT_GT(fs::file_size(r.out / "horizon_water" / "tileset.json"), 100u);
}

// Houses and woods in a ring of 1.5 km around an area of 1 km, without anything in the area or in another one that is left out.
TEST(Horizon, TownsAndWoodsStandAround) {
    const River r("around");
    const fs::path ws = r.ws / "norm" / "around";
    AroundOptions o;
    o.ws = r.ws;
    o.out = r.out;
    o.textures = "";
    o.assets = fs::path(ASSETS_DIR) / "trees";
    ASSERT_EQ(runHorizonTowns(o) + runHorizonTrees(o) + runHorizonWoods(o), 0);  // an older workspace: no layers
    EXPECT_FALSE(fs::exists(r.out / "horizon_towns" / "tileset.json"));

    makeWorkspace(ws, r.out);
    const auto ring = [](double in, double reach) {  // metres around the area's 1000 x 1000
        const Projector proj("EPSG:25832");
        json rings = json::array();
        for (const double d : {reach, in}) {
            json points = json::array();
            for (const auto& [x, y] : {std::pair{0, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 0}}) {
                double lon = X0 + (x ? 1000 + d : -d), lat = Y0 + (y ? 1000 + d : -d);
                EXPECT_TRUE(proj.toGeo(lon, lat));
                points.push_back({lon, lat});
            }
            rings.push_back(points);
        }
        return json{{"type", "Polygon"}, {"coordinates", rings}};
    };
    json features = json::array();
    for (const auto& [role, reach] : {std::pair{"buffered", 1500.0}, {"near", 300.0}}) features.push_back({{"type", "Feature"}, {"properties", {{"role", role}}}, {"geometry", ring(0, reach)}});
    std::ofstream(ws / "aoi.geojson") << json{{"type", "FeatureCollection"}, {"features", features}};
    json manifest = json::parse(std::ifstream(ws / "manifest.json"));
    manifest["build"]["forest"]["species_groups"] = {{"1", {{"name", "pine"}, {"model_group", "conifer"}, {"height_range_m", {8, 18}}, {"species", {{"pinus halepensis", 1.0}}}}}};
    std::ofstream(ws / "manifest.json") << manifest;
    raster<float>(ws / "norm" / "dem_ellipsoidal.tif", 200, 1, [](int, double x, double) { return 100 + 0.1 * x; }, X0 - 2000, Y0 - 2000, 5000, 25832, true);
    raster<uint8_t>(ws / "norm" / "landcover.tif", 200, 1, [](int, double, double) { return 0; }, X0 - 2000, Y0 - 2000, 5000);
    raster<uint8_t>(ws / "norm" / "forest.tif", 1000, 3, [](int band, double x, double) { return band == 1 ? (x < 2500 ? 12 : 0) : band == 2 ? 1 : 255; }, X0 - 2000, Y0 - 2000, 5000);  // the western half
    const fs::path db = Workspace::load(ws).db();
    fs::create_directories(db.parent_path());
    GDALDataset* d = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(db.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    std::map<std::string, std::string> house = {{"osm_id", "ov1"}, {"building", "house"}, {"ground_min", "50"}, {"height", "7"}, {"area_m2", "400"}};
    addLayer(d, "osm_buildings", {{house, "POLYGON" + box(-800, 500, -780, 520)}});
    GDALClose(d);

    testing::internal::CaptureStdout();
    ASSERT_EQ(runHorizonTowns(o) + runHorizonTrees(o) + runHorizonWoods(o), 0);
    const std::string said = testing::internal::GetCapturedStdout();
    EXPECT_NE(said.find("buildings: 1 footprints"), std::string::npos) << said;
    EXPECT_FALSE(fs::exists(r.out / "buildings"));  // (its own folder)
    const auto instances = [&](const char* layer) { return json::parse(std::ifstream(r.out / layer / "tileset.json"))["asset"]["extras"]["instances"].get<double>(); };
    // about 2.5 km x 4 km without the area and its first 300 m, 24 m each
    const double pieces = (2500 * 4000 - 800 * 1600) * 0.8 / (24 * 24);
    EXPECT_NEAR(instances("horizon_woods"), pieces, 0.35 * pieces) << said;
    EXPECT_GT(instances("horizon_trees"), 500) << said;
    const std::string woods = glbText(r.out / "horizon_woods");
    EXPECT_NE(woods.find("\"tree_views\""), std::string::npos);
    EXPECT_NE(woods.find("grove_pine"), std::string::npos);  // what grows there
    EXPECT_EQ(woods.find("grove_oak"), std::string::npos);

    std::ofstream(r.ws / "other.geojson") << json{{"type", "FeatureCollection"}, {"features", json::array({{{"type", "Feature"}, {"properties", json::object()}, {"geometry", ring(-400, 2000)}}})}};
    o.exclude = {r.ws / "other.geojson"};
    ASSERT_EQ(runHorizonWoods(o), 0);
    EXPECT_FALSE(fs::exists(r.out / "horizon_woods" / "tileset.json"));
}
