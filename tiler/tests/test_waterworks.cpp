// Dams, piers and breakwaters: the shapes, and the whole layer on a small invented harbour.
#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>

#include <gdal_priv.h>
#include <nlohmann/json.hpp>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "invented.hpp"
#include "waterworks.hpp"
#include "workspace.hpp"

using namespace st;
using namespace st::waterworks;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// A valley along x, 60 m deep, its floor 40 m wide; the reservoir (level 50) west of x = 0.
double valley(double, double y) { return std::clamp((std::abs(y) - 20) * 0.8, 0.0, 80.0); }

DamInput input() {
    DamInput in;
    for (double y = -95; y <= 95; y += 10) in.axis.push_back({0, y});
    in.water = 50;
    in.upstream = 1;  // (the axis runs north: left is west)
    return in;
}

// Nothing of the dam in the ground may stand out of its faces.
void expectCovers(const Dam& d, const std::function<double(double, double)>& ground) {
    for (size_t i = 8; i + 8 < d.c.size(); i += 5)
        for (size_t k = 1; k + 1 < d.z.size(); ++k)
            for (bool downstream : {true, false}) {
                const obj::V3 p = d.face(i, k, downstream);
                if (p[2] < d.z[k] - 1e-6 || p[2] < d.crest - 45 || (!downstream && p[2] < d.water)) continue;
                if (ground(p[0], p[1]) <= valley(p[0], p[1]) + 0.1) continue;  // (founded in the hillside)
                EXPECT_LT(ground(p[0], p[1]), p[2] + 0.6) << "station " << i << " level " << k;
            }
}

}  // namespace

TEST(Waterworks, DamMissingInTheElevationModel) {
    DamInput in = input();
    in.crest = 56;
    in.type = "gravity";
    in.ground = [](double x, double y) { return x < 0 ? std::max(50.0, valley(x, y)) : valley(x, y); };
    Dam d;
    ASSERT_TRUE(shapeDam(in, d));
    EXPECT_FALSE(d.inGround);
    EXPECT_EQ(d.body, Dam::Body::Concrete);
    EXPECT_NEAR(d.crest, 56, 1e-9);
    const size_t mid = d.c.size() / 2;
    EXPECT_GT(d.n[mid][0], 0.99);                               // downstream is east
    EXPECT_LT(d.bottomDown[mid], 0);                            // founded in the valley floor
    EXPECT_GT(d.down[mid].back(), 30);                          // 0.75 to 1 over 56 m
    for (auto& row : d.down)
        for (size_t k = 1; k < row.size(); ++k) EXPECT_GE(row[k], row[k - 1]);
    EXPECT_NEAR(d.crestAt({0, 10}), 56, 1e-9);
    EXPECT_TRUE(std::isnan(d.crestAt({30, 10})));
    EXPECT_TRUE(std::isnan(d.crestAt({0, 200})));
}

TEST(Waterworks, DamInTheElevationModelIsCoveredByItsFaces) {
    DamInput in = input();
    in.upstream = 0;  // found from the ground
    in.ground = [](double x, double y) {  // a wall 8 m thick, its downstream side smeared over 12 m
        const double g = valley(x, y);
        if (x < -4) return std::max(50.0, g);
        return std::max(g, x <= 4 ? 57.0 : 57.0 - (x - 4) * 5);
    };
    Dam d;
    ASSERT_TRUE(shapeDam(in, d));
    EXPECT_TRUE(d.inGround);
    EXPECT_EQ(d.body, Dam::Body::Concrete);
    EXPECT_NEAR(d.crest, 57, 0.5);
    EXPECT_GT(d.n[d.c.size() / 2][0], 0.99);
    expectCovers(d, in.ground);
}

TEST(Waterworks, GentleSlopesAreAnEmbankment) {
    DamInput in = input();
    in.ground = [](double x, double y) { return std::max(x < 0 ? std::max(50.0, valley(x, y)) : valley(x, y), 57 - std::max(0.0, std::abs(x) - 4) * 0.45); };
    Dam d;
    ASSERT_TRUE(shapeDam(in, d));
    EXPECT_EQ(d.body, Dam::Body::Embankment);
}

TEST(Waterworks, TheCrestFollowsItsRoad) {
    DamInput in = input();
    in.crest = 56;
    in.crestWidth = 8;
    in.road = {{{3, -120}, {3, 120}}};
    in.ground = [](double x, double y) { return x < 0 ? std::max(50.0, valley(x, y)) : valley(x, y); };
    Dam d;
    ASSERT_TRUE(shapeDam(in, d));
    EXPECT_NEAR(d.half, 4, 1e-9);
    for (auto& p : d.c) EXPECT_NEAR(p[0], 3, 1e-6);
}

TEST(Waterworks, WaterReachesTheDam) {
    DamInput in = input();
    in.crest = 56;
    in.ground = [](double x, double y) { return x < 0 ? std::max(50.0, valley(x, y)) : valley(x, y); };
    in.wet = [](double x, double y) { return x < -20 && std::abs(y) < 60; };  // mapped 20 m short
    Dam d;
    ASSERT_TRUE(shapeDam(in, d));
    const auto fill = waterAtDam(d);
    ASSERT_EQ(fill.size(), 1u);
    EXPECT_TRUE(inRings(fill, {-10, 0}));
    EXPECT_FALSE(inRings(fill, {-21, 0}));
    EXPECT_FALSE(inRings(fill, {0, 0}));  // not through the dam
    EXPECT_FALSE(inRings(fill, {-10, 80}));
    EXPECT_TRUE(inRings(groundInDam(d), {-10, 0}));
    EXPECT_FALSE(inRings(groundInDam(d), {5, 0}));  // the downstream side keeps its ground
    EXPECT_FALSE(inRings(groundInDam(d), {-10, 80}));
}

TEST(Waterworks, StonesAreClosedAndFaceOutward) {
    for (unsigned seed = 1; seed <= 16; ++seed) {
        const obj::Part p = stone(seed, {1, 1, 1});
        double volume = 0;
        std::map<std::array<std::array<long, 3>, 2>, int> edges;
        auto key = [&](uint32_t i) { return std::array<long, 3>{std::lround(p.pos[i][0] * 1e5), std::lround(p.pos[i][1] * 1e5), std::lround(p.pos[i][2] * 1e5)}; };
        for (size_t i = 0; i < p.idx.size(); i += 3) {
            const auto &a = p.pos[p.idx[i]], &b = p.pos[p.idx[i + 1]], &c = p.pos[p.idx[i + 2]];
            const obj::V3 n = obj::cross(b, c);
            volume += (a[0] * n[0] + a[1] * n[1] + a[2] * n[2]) / 6;
            for (size_t k = 0; k < 3; ++k) {
                const auto u = key(p.idx[i + k]), v = key(p.idx[i + (k + 1) % 3]);
                ++edges[{u, v}];
                --edges[{v, u}];
            }
        }
        EXPECT_GT(volume, 0.8) << seed;
        EXPECT_LT(volume, 5) << seed;
        for (auto& [e, n] : edges) EXPECT_EQ(n, 0) << seed;
    }
}

TEST(Waterworks, PlainGeometry) {
    const Ring r = ribbon({{0, 0}, {100, 0}}, 5);
    EXPECT_NEAR(ringArea(r), 1000 + 25 * 3.1, 20);  // counter-clockwise, round ends
    EXPECT_TRUE(inRings({r}, {50, 4.9}));
    EXPECT_FALSE(inRings({r}, {50, 5.1}));
    // the middle of a bent band
    Ring band;
    for (int a = 0; a <= 90; a += 5) band.push_back({110 * std::cos(a * 0.0174533), 110 * std::sin(a * 0.0174533)});
    for (int a = 90; a >= 0; a -= 5) band.push_back({90 * std::cos(a * 0.0174533), 90 * std::sin(a * 0.0174533)});
    const auto c = centreLine(band, 3);
    ASSERT_GT(c.size(), 20u);
    for (size_t i = c.size() / 4; i < c.size() * 3 / 4; ++i) EXPECT_NEAR(std::hypot(c[i][0], c[i][1]), 100, 2.5);
}

using namespace st::invented;

TEST(Waterworks, PiersStayDryAtHighTide) {
    using waterworks::springTide;
    EXPECT_GT(springTide(-5.66, 43.55), 2.2);  // Gijon
    EXPECT_GT(springTide(-8.72, 42.24), 2.2);  // Vigo
    EXPECT_NEAR(springTide(-6.29, 36.53), 2.0, 0.3);  // Cadiz
    EXPECT_LT(springTide(-0.33, 39.45), 0.5);  // Valencia
    EXPECT_LT(springTide(3.2, 42.3), 0.5);     // Cadaques
}

TEST(Waterworks, HarbourLayer) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_harbour", out = fs::temp_directory_path() / "tiler_test_harbour_out";
    makeWorkspace(ws, out);
    GDALDriver* gpkg = GetGDALDriverManager()->GetDriverByName("GPKG");
    ASSERT_NE(gpkg, nullptr);
    GDALDataset* sea = gpkg->Create((ws / "norm" / "sea.gpkg").string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    addLayer(sea, "sea", {{{}, "POLYGON" + box(200, 0, 1000, 1000)}});
    GDALClose(sea);
    const fs::path database = Workspace::load(ws).db();
    fs::create_directories(database.parent_path());
    GDALDataset* db = gpkg->Create(database.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    addLayer(db, "osm_waterworks_areas", {{{{"osm_id", "way_1"}, {"kind", "breakwater"}}, "MULTIPOLYGON(" + box(400, 485, 700, 515) + ")"}});
    addLayer(db, "osm_waterworks", {{{{"osm_id", "way_2"}, {"kind", "pier"}, {"floating", "yes"}}, line(195, 300, 260, 300)},
                                    {{{"osm_id", "way_3"}, {"kind", "pier"}, {"surface", "wood"}}, line(195, 700, 260, 700)},
                                    {{{"osm_id", "way_4"}, {"kind", "groyne"}}, line(190, 800, 270, 800)},
                                    {{{"osm_id", "way_5"}, {"kind", "pier"}}, line(20, 700, 90, 700)}});  // on land: not drawn
    GDALClose(db);
    WaterworksOptions o;
    o.ws = ws;
    o.out = out;
    o.textures = "";
    ASSERT_EQ(runWaterworks(o), 0);
    const std::string all = glbText(out / "waterworks");
    for (const char* id : {"way_1", "way_2", "way_3", "way_4"}) EXPECT_NE(all.find(id), std::string::npos) << id;
    EXPECT_EQ(all.find("way_5"), std::string::npos);
    for (const char* how : {"rubble", "floating", "timber"}) EXPECT_NE(all.find(how), std::string::npos) << how;
    // the pontoon goes with the tide, its piles and the pier stay
    EXPECT_NE(all.find("wood#afloat"), std::string::npos);
    EXPECT_NE(all.find("\"motion\":\"afloat\""), std::string::npos);
    EXPECT_EQ(all.find("rock#afloat"), std::string::npos);
    EXPECT_NE(all.find("EXT_mesh_gpu_instancing"), std::string::npos);  // the stones
    EXPECT_NE(all.find("solid_outline"), std::string::npos);  // what the waves of the sea stop at
    fs::remove_all(ws);
    fs::remove_all(out);
}

// A river 60 m wide along x that falls 1 m per 100 m, with a bed 2 m under the elevation model (norm/water.tif): the
// surface follows it, the ground goes down to the bed, and only that water tells how much of the bed it hides.
TEST(Water, RiversRunDownhillOverABed) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_river", out = fs::temp_directory_path() / "tiler_test_river_out";
    fs::remove_all(ws);
    fs::remove_all(out);
    fs::create_directories(ws / "norm");
    fs::create_directories(ws / "db");
    std::ofstream(ws / "manifest.json") << json{{"schema_version", "2.0.0"}, {"workspace", {{"name", "river"}, {"crs", "EPSG:25832"}, {"region", {{"country", "DE"}}}}}}.dump();
    std::ofstream(ws / "classes.json") << json{{"version", 1}, {"classes", json::array({{{"id", 0}, {"name", "unknown"}, {"color", {1, 2, 3}}}})}}.dump();
    const json ring = json::array({json::array({{9.0, 50.0}, {9.014, 50.0}, {9.014, 50.009}, {9.0, 50.009}, {9.0, 50.0}})});
    std::ofstream(ws / "aoi.geojson") << json{{"type", "FeatureCollection"}, {"features", json::array({{{"type", "Feature"}, {"properties", {{"role", "buffered"}}}, {"geometry", {{"type", "Polygon"}, {"coordinates", ring}}}}})}}.dump();
    writeDem(ws / "norm" / "dem_ellipsoidal.tif");
    writeDem(ws / "norm" / "dem_orthometric.tif");
    {
        const int n = 200;
        GDALDataset* d = GetGDALDriverManager()->GetDriverByName("GTiff")->Create((ws / "norm" / "water.tif").string().c_str(), n, n, 4, GDT_Float32, nullptr);
        double t[6] = {X0, 5, 0, Y0 + 1000, 0, -5};
        d->SetGeoTransform(t);
        OGRSpatialReference s;
        s.importFromEPSG(25832);
        d->SetSpatialRef(&s);
        for (int band = 1; band <= 4; ++band) {
            std::vector<float> v(size_t(n) * n, -9999.f);
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const double x = i * 5 + 2.5, y = 1000 - j * 5 - 2.5;
                    const bool wet = y > 200 && y < 260, near = y > 160 && y < 300;
                    float& c = v[size_t(j) * n + i];
                    if (band == 2) c = wet ? 2.f : 0.f;
                    else if (near) c = band == 1 ? float(10 - 0.01 * x) : band == 3 ? 1.f : 0.f;
                }
            d->GetRasterBand(band)->SetNoDataValue(-9999);
            ASSERT_EQ(d->GetRasterBand(band)->RasterIO(GF_Write, 0, 0, n, n, v.data(), n, n, GDT_Float32, 0, 0), CE_None);
        }
        GDALClose(d);
    }
    const Workspace w = Workspace::load(ws);
    fs::create_directories(w.db().parent_path());
    GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(w.db().string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    addLayer(db, "water_bodies", {{{{"id", "way_river"}, {"draw", "1"}, {"river", "1"}, {"depth_max", "2"}, {"depth_source", "width"}}, "POLYGON" + box(20, 200, 980, 260)},
                                  {{{"id", "way_lake"}, {"draw", "1"}, {"river", "0"}}, "POLYGON" + box(300, 700, 500, 800)}});
    GDALClose(db);

    {  // Windows cannot delete files that are still open
        Sampler sampler(w);
        DemCache dem(sampler);
        EXPECT_NEAR(dem.waterLevel(X0 + 500, Y0 + 230), 5.0, 0.03);
        EXPECT_NEAR(dem.ell(X0 + 500, Y0 + 230) - dem.bed(X0 + 500, Y0 + 230), 2.0, 1e-6);
        EXPECT_NEAR(dem.drop(X0 + 500, Y0 + 600), 0.0, 1e-6);
        EXPECT_NEAR(dem.flow(X0 + 500, Y0 + 230)[0], 1.0, 1e-6);
        EXPECT_TRUE(std::isnan(dem.waterLevel(X0 + 500, Y0 + 600)));
        std::vector<float> h;  // the ground of the terrain layer, one row across the river
        double lon = X0 + 500, lat = Y0 + 230;
        Projector(w).toGeo(lon, lat);
        ASSERT_TRUE(sampler.heights({lon - 1e-4, lat - 1e-4, lon + 1e-4, lat + 1e-4}, 3, h));
        EXPECT_NEAR(h[4], dem.ell(X0 + 500, Y0 + 230) - 2.0, 0.01);
    }

    WaterOptions o;
    o.ws = ws;
    o.out = out;
    ASSERT_EQ(runWater(o), 0);
    const json doc = json::parse(std::ifstream(out / "water" / "tileset.json"));
    EXPECT_EQ(doc["asset"]["extras"]["flowing_bodies"], 1);
    EXPECT_EQ(doc["asset"]["extras"]["standing_bodies"], 1);
    const std::string all = glbText(out / "water");
    EXPECT_NE(all.find("COLOR_0"), std::string::npos);
    EXPECT_NE(all.find("course"), std::string::npos);
    // the tiles' heights span the river's fall (8.6 m of its 9.6 m lie inside the area), not one level
    const auto region = doc["root"]["boundingVolume"]["region"];
    EXPECT_GT(region[5].get<double>() - region[4].get<double>(), 8.0);
    fs::remove_all(ws);
    fs::remove_all(out);
}
