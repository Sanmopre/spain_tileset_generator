// Swimming pools and the borders of plots: a small invented workspace with one pool on a slope and one plot.
#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>

#include <gdal_priv.h>
#include <nlohmann/json.hpp>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "plots.hpp"

using namespace st;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr double X0 = 500000, Y0 = 5538700;

double ground(double x, double) { return 100 + 0.05 * x; }  // 5 % uphill to the east

std::string poly(const std::vector<obj::Pt>& r, const std::vector<obj::Pt>& hole = {}) {
    auto ring = [](const std::vector<obj::Pt>& p) {
        std::string s = "(";
        for (size_t i = 0; i <= p.size(); ++i) s += (i ? "," : "") + std::to_string(X0 + p[i % p.size()][0]) + " " + std::to_string(Y0 + p[i % p.size()][1]);
        return s + ")";
    };
    return "(" + ring(r) + (hole.empty() ? "" : "," + ring(hole)) + ")";
}
std::vector<obj::Pt> rect(double x0, double y0, double x1, double y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }
std::string line(double x0, double y0, double x1, double y1) {
    return "LINESTRING(" + std::to_string(X0 + x0) + " " + std::to_string(Y0 + y0) + "," + std::to_string(X0 + x1) + " " + std::to_string(Y0 + y1) + ")";
}

void addLayer(GDALDataset* db, const char* name, const std::vector<std::pair<std::map<std::string, std::string>, std::string>>& rows) {
    OGRSpatialReference s;
    s.importFromEPSG(25832);
    OGRLayer* l = db->CreateLayer(name, &s, wkbUnknown, nullptr);
    for (auto& [k, v] : rows[0].first) {
        OGRFieldDefn f(k.c_str(), OFTString);
        ASSERT_EQ(l->CreateField(&f), OGRERR_NONE);
    }
    for (auto& [fields, wkt] : rows) {
        OGRFeature f(l->GetLayerDefn());
        for (auto& [k, v] : fields) f.SetField(k.c_str(), v.c_str());
        OGRGeometry* g = nullptr;
        ASSERT_EQ(OGRGeometryFactory::createFromWkt(wkt.c_str(), &s, &g), OGRERR_NONE);
        f.SetGeometryDirectly(g);
        ASSERT_EQ(l->CreateFeature(&f), OGRERR_NONE);
    }
}

class PlotsTest : public testing::Test {
protected:
    // (a folder of its own per test: ctest -j runs them side by side)
    const std::string own = std::string("tiler_test_plots_") + testing::UnitTest::GetInstance()->current_test_info()->name();
    fs::path ws = fs::temp_directory_path() / own, out = fs::temp_directory_path() / (own + "_out");

    void SetUp() override {
        GDALAllRegister();
        TearDown();
        fs::create_directories(ws / "norm");
        std::ofstream(ws / "manifest.json") << json{{"schema_version", "2.0.0"}, {"workspace", {{"name", "plots"}, {"crs", "EPSG:25832"}, {"region", {{"country", "DE"}}}}}}.dump();
        std::ofstream(ws / "classes.json") << json{{"version", 1}, {"classes", json::array({{{"id", 0}, {"name", "unknown"}, {"color", {1, 2, 3}}}})}}.dump();
        const json ring = json::array({json::array({{8.999, 49.9995}, {9.004, 49.9995}, {9.004, 50.003}, {8.999, 50.003}, {8.999, 49.9995}})});
        std::ofstream(ws / "aoi.geojson") << json{{"type", "FeatureCollection"}, {"features", json::array({{{"type", "Feature"}, {"properties", {{"role", "buffered"}}}, {"geometry", {{"type", "Polygon"}, {"coordinates", ring}}}}})}}.dump();
        for (const char* name : {"dem_ellipsoidal.tif", "dem_orthometric.tif"}) writeDem(ws / "norm" / name);
        const fs::path database = Workspace::load(ws).db();
        fs::create_directories(database.parent_path());
        GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(database.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
        addLayer(db, "pools", {{{{"id", "cat:1"}, {"ref", "PLOT"}, {"source", "cadastre"}, {"ground", "0"}, {"area_m2", "32"}, {"depth0", "1"}, {"depth1", "1.6"}, {"axis", "0"}, {"tint", "0.1"}},
                                "POLYGON" + poly(rect(100, 100, 108, 104))}});
        addLayer(db, "pool_ground", {{{{"part", "coping"}, {"ground", "0"}}, "POLYGON" + poly(rect(99.7, 99.7, 108.3, 104.3), rect(100, 100, 108, 104))},
                                     {{{"part", "terrace"}, {"ground", "0"}}, "POLYGON" + poly(rect(98, 98, 110, 106), rect(99.7, 99.7, 108.3, 104.3))},
                                     {{{"part", "hole"}, {"ground", "0"}}, "POLYGON" + poly(rect(99.86, 99.86, 108.14, 104.14))}});
        addLayer(db, "pool_items", {{{{"kind", "ladder"}, {"heading", "0"}, {"pool", "cat:1"}, {"ground", "0"}}, "POINT(" + std::to_string(X0 + 107) + " " + std::to_string(Y0 + 100) + ")"}});
        std::vector<std::pair<std::map<std::string, std::string>, std::string>> rows;
        auto add = [&](const char* style, const char* piece, const char* kind, const std::string& l) {
            rows.push_back({{{"id", "plot:PLOT"}, {"ref", "PLOT"}, {"side", "front"}, {"use", "house"}, {"barrier", kind}, {"style", style}, {"height", "1.8"}, {"piece", piece}, {"tint", "0.4"}}, l});
        };
        double y = 60;
        for (const char* style : {"wall", "wall_railing", "wall_hedge", "wall_mesh", "railing", "mesh", "sheet", "stone", "wood_mesh"}) add(style, "run", "wall", line(80, y, 130, y)), y -= 4;
        add("wall_railing", "car_gate", "gate", line(140, 60, 143.2, 60));
        add("wall", "door", "gate", line(144, 60, 145, 60));
        add("wall_hedge", "hedge", "hedge", line(80, 61, 130, 61));
        addLayer(db, "plot_borders", rows);
        GDALClose(db);
    }
    void TearDown() override {
        fs::remove_all(ws);
        fs::remove_all(out);
    }
    static void writeDem(const fs::path& p) {
        const int n = 200;
        GDALDataset* d = GetGDALDriverManager()->GetDriverByName("GTiff")->Create(p.string().c_str(), n, n, 1, GDT_Float32, nullptr);
        double gt[6] = {X0 - 300, 5, 0, Y0 + 700, 0, -5};
        d->SetGeoTransform(gt);
        OGRSpatialReference s;
        s.importFromEPSG(25832);
        d->SetSpatialRef(&s);
        std::vector<float> v(size_t(n) * n);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) v[size_t(j) * n + i] = float(ground(i * 5 + 2.5 - 300, 0));
        ASSERT_EQ(d->GetRasterBand(1)->RasterIO(GF_Write, 0, 0, n, n, v.data(), n, n, GDT_Float32, 0, 0), CE_None);
        GDALClose(d);
    }
    std::string text(const char* layer) {
        std::string all;
        for (auto& e : fs::recursive_directory_iterator(out / layer))
            if (e.path().extension() == ".glb") {
                std::ifstream f(e.path(), std::ios::binary);
                all.append(std::istreambuf_iterator<char>(f), {});
            }
        return all;
    }
};

}  // namespace

TEST_F(PlotsTest, TheTerraceLiesOnTheHighestGround) {
    const Workspace w = Workspace::load(ws);
    Sampler sampler(w);
    DemCache dem(sampler);
    const plots::Pools p = plots::Pools::load(w, dem);
    ASSERT_EQ(p.pools.size(), 1u);
    ASSERT_EQ(p.holes.size(), 1u);
    EXPECT_NEAR(p.grounds.at(0).level, ground(110, 0) + 0.10, 0.02);
    EXPECT_NEAR(p.grounds.at(0).lowest, ground(98, 0), 0.02);
    EXPECT_EQ(p.items.size(), 1u);
}

TEST_F(PlotsTest, NothingElseStandsOnAPoolOrInAWall) {
    const plots::KeepOut k = plots::KeepOut::load(Workspace::load(ws), 0.6);
    EXPECT_TRUE(k.covers({X0 + 104, Y0 + 102}));   // in the water
    EXPECT_TRUE(k.covers({X0 + 98.5, Y0 + 98.5}));  // on the terrace
    EXPECT_TRUE(k.covers({X0 + 97.5, Y0 + 102}));  // beside it
    EXPECT_FALSE(k.covers({X0 + 97, Y0 + 102}));
    EXPECT_TRUE(k.covers({X0 + 100, Y0 + 60.5}));  // at a wall
    EXPECT_FALSE(k.covers({X0 + 100, Y0 + 63}));
}

TEST_F(PlotsTest, LayersHaveEveryPart) {
    PlotsOptions o;
    o.ws = ws; o.out = out; o.textures = "";
    ASSERT_EQ(runPools(o), 0);
    ASSERT_EQ(runPlots(o), 0);
    const std::string pools = text("pools"), borders = text("plots");
    for (const char* m : {"cat:1", "\"water\"", "\"porcelain\"", "\"stone_paving\"", "\"steel\""}) EXPECT_NE(pools.find(m), std::string::npos) << m;
    for (const char* m : {"wall_railing", "wood_mesh", "\"vegetation\"", "\"wire_mesh\"", "\"painted_metal\"", "\"metal_sheet\"", "\"stone\"", "sprig"})
        EXPECT_NE(borders.find(m), std::string::npos) << m;
}

TEST_F(PlotsTest, FlatFacesLookUpAndLeaveTheirHolesOpen) {
    obj::Mesh m;
    for (const bool turned : {false, true}) {
        plots::Polygon p{rect(X0, Y0, X0 + 10, Y0 + 10), rect(X0 + 2, Y0 + 2, X0 + 8, Y0 + 8)};
        if (turned)
            for (auto& r : p) std::reverse(r.begin(), r.end());
        plots::flat(m, turned ? "b" : "a", p, 5, {1, 1, 1});
    }
    for (auto& [name, part] : m.parts()) {
        double area = 0;
        for (size_t i = 0; i < part.idx.size(); i += 3) {
            const obj::V3 c = obj::cross(obj::sub(part.pos[part.idx[i + 1]], part.pos[part.idx[i]]), obj::sub(part.pos[part.idx[i + 2]], part.pos[part.idx[i]]));
            EXPECT_GT(c[2], 0);
            area += c[2] / 2;
        }
        EXPECT_NEAR(area, 64, 1e-6) << name;
    }
}
