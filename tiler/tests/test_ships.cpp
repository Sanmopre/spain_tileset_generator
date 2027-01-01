// Ships and refinery units: every shape is sound, has the size it says and stays in its place; the layer of ships on an invented sea.
#include <gtest/gtest.h>

#include <cmath>

#include "commands.hpp"
#include "industry.hpp"
#include "invented.hpp"
#include "ships.hpp"

using namespace st;
using namespace st::invented;

namespace {

struct Extent { double x = 0, y = 0, high = -1e9, low = 1e9; };

// Winding, normals and numbers of a mesh; how far it reaches to the sides (x) and to the ends (y) of something with this heading.
Extent check(const obj::Mesh& m, const obj::Pt& at, double ground, double heading, const std::string& what, const std::vector<std::string>& skip = {}) {
    Extent e;
    const double a = heading * 3.14159265358979 / 180;
    for (const auto& [mat, p] : m.parts()) {
        EXPECT_EQ(p.pos.size(), p.uv.size()) << what;
        EXPECT_EQ(p.pos.size(), p.col.size()) << what;
        const bool counts = std::find(skip.begin(), skip.end(), mat) == skip.end();
        for (size_t i = 0; i < p.pos.size(); ++i) {
            const obj::V3 &q = p.pos[i], &n = p.nrm[i];
            if (!std::isfinite(q[0] + q[1] + q[2] + n[0] + n[1] + n[2])) { ADD_FAILURE() << what << " " << mat << ": not a number"; break; }
            EXPECT_NEAR(std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1, 1e-3) << what << " " << mat;
            const double u = q[0] - at[0], v = q[1] - at[1];
            if (counts) e.x = std::max(e.x, std::abs(u * std::cos(a) - v * std::sin(a))), e.y = std::max(e.y, std::abs(u * std::sin(a) + v * std::cos(a)));
            e.high = std::max(e.high, q[2] - ground);
            e.low = std::min(e.low, q[2] - ground);
        }
        double wrong = 0;     // area; (the outer corner of a thick pipe's sharp bend is allowed)
        for (size_t i = 0; i + 2 < p.idx.size(); i += 3) {
            const auto j = p.idx[i], k = p.idx[i + 1], l = p.idx[i + 2];
            const obj::V3 n = obj::cross(obj::sub(p.pos[k], p.pos[j]), obj::sub(p.pos[l], p.pos[j])), s = obj::add(p.nrm[j], obj::add(p.nrm[k], p.nrm[l]));
            if (n[0] * s[0] + n[1] * s[1] + n[2] * s[2] < -1e-9) wrong += std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) / 2;
        }
        EXPECT_LT(wrong, 4.0) << what << " " << mat;
    }
    return e;
}

ships::Ship ship(const char* design, double length, double beam) {
    ships::Ship s;
    s.design = design; s.group = "ship_1"; s.p = {500000, 4500000}; s.length = length; s.beam = beam; s.heading = 30; s.side = 1; s.gap = 1.5; s.water = 50; s.quay = 3; s.tiers = 5;
    return s;
}

}  // namespace

TEST(Ships, EveryShipIsSoundAndAsLargeAsItSays) {
    const std::vector<ships::Ship> all = {ship("container", 366, 51), ship("container", 120, 19), ship("tanker", 245, 42), ship("tanker", 65, 11), ship("gas", 160, 26), ship("bulk", 190, 32),
                                          ship("cargo", 110, 16), ship("cargo", 48, 8), ship("ferry", 165, 26), ship("ferry", 70, 12), ship("cruise", 290, 37), ship("car_carrier", 200, 32),
                                          ship("fast_ferry", 92, 26), ship("tug", 30, 11), ship("trawler", 24, 7.5), ship("yacht", 12, 3.8), ship("motorboat", 10, 3.2), ship("open_boat", 6, 2.1), ship("pontoon", 100, 2.4)};
    for (auto s : all) {
        obj::Mesh tiedFar, tiedNear;    // ropes and the gangway reach further than the ship
        emit(tiedFar, tiedNear, s);
        check(tiedFar, s.p, s.water, s.heading, s.design);
        s.side = 0;
        obj::Mesh far, near;
        emit(far, near, s);
        EXPECT_FALSE(far.empty() && far.placed.empty()) << s.design;
        const auto e = check(far, s.p, s.water, s.heading, s.design);
        check(near, s.p, s.water, s.heading, s.design);
        // (bridge wings, lifeboats and ramps reach out a little; a pontoon has its piles beside it)
        EXPECT_LT(e.x, s.beam / 2 + (s.design == "pontoon" ? 0.5 : 2.5)) << s.design << " " << s.length;
        EXPECT_LT(e.y, s.length / 2 + 3.0) << s.design << " " << s.length;
        if (far.placed.empty()) EXPECT_GT(e.y, s.length / 2 - 2.5) << s.design << " " << s.length;
        EXPECT_LT(e.high, sizeOf(s).top + 12) << s.design << " " << s.length;
        EXPECT_LT(far.triangles(), 40000u) << s.design;
        EXPECT_LT(near.triangles(), 400000u) << s.design;
        for (const obj::Mesh* m : {&far, &near}) for (const auto& [i, list] : m->placed) EXPECT_LT(size_t(i), ships::models().size());
    }
    for (const obj::Model& m : ships::models()) EXPECT_FALSE(m.part.pos.empty()) << m.name;
    obj::Mesh a, b;
    EXPECT_THROW(emit(a, b, ship("of_the_future", 100, 15)), std::runtime_error);
}

TEST(Ships, UnitsOfARefineryStayOnTheirPlots) {
    using namespace industry;
    for (const char* d : {"column", "columns", "furnace", "round_heater", "reactors", "structure", "drums", "exchangers", "compressor", "cat_cracker", "cooling_cells", "flare", "chimney"})
        for (int variant = 0; variant < 6; ++variant) {
            Thing t;
            t.design = d; t.group = "works_" + std::to_string(variant);
            t.kind = t.design == "flare" || t.design == "chimney" ? d : t.design == "cooling_cells" ? "cooling" : "process";
            t.p = {500000, 4500000}; t.ground = 50; t.heading = 30; t.radius = 1.2 + 0.28 * variant; t.height = t.design == "flare" ? 95 : t.design == "chimney" ? 100 : t.design == "column" ? 30 + 4 * variant : 24;
            if (t.design == "cat_cracker") t.height = 54;
            if (t.design == "furnace" || t.design == "round_heater") t.height = 40;
            t.length = t.design == "cooling_cells" ? 50 : 0;
            obj::Mesh far, near;
            emit(far, near, t);
            for (const obj::Mesh* m : {&far, &near}) {
                const auto e = check(*m, t.p, t.ground, t.heading, d);
                if (t.kind == "process") {      // (pipes reach over to the rack)
                    EXPECT_LT(e.x, (t.design == "cat_cracker" ? kPlaceX : kPlaceX / 2) + 0.4) << d << variant;
                    EXPECT_LT(e.y, kPlaceY / 2 + 6.0) << d << variant;
                }
                EXPECT_GT(e.low, -2.5) << d;
            }
            EXPECT_LT(far.triangles(), 9000u) << d;
        }
    obj::Mesh far, near;
    Line l;
    l.kind = "rack"; l.content = "coolers"; l.group = "works_1"; l.width = 10; l.height = 10.6; l.p = {{500000, 4500000}, {500120, 4500000}}; l.ground = {50, 50};
    emit(far, near, l);
    for (const obj::Mesh* m : {&far, &near}) EXPECT_LT(check(*m, l.p[0], 50, 0, "rack").y, 5.9);
}

TEST(Ships, TheFlameIsItsOwnSurface) {
    const json m = industry::flameMaterial();
    EXPECT_EQ(m["extras"]["surface_material"], "flame");
    EXPECT_TRUE(m["extras"]["light_group"].get<std::string>().ends_with("/flares"));
}

TEST(Ships, LayerOfAnInventedPort) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_ships", out = fs::temp_directory_path() / "tiler_test_ships_out";
    makeWorkspace(ws, out);
    IndustryOptions o;
    o.ws = ws;
    o.out = out;
    o.textures = "";
    ASSERT_EQ(runShips(o), 0);          // a workspace without the table
    EXPECT_FALSE(fs::exists(out / "ships"));
    const fs::path database = Workspace::load(ws).db();
    fs::create_directories(database.parent_path());
    GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(database.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    auto point = [](double x, double y) { char b[80]; std::snprintf(b, sizeof b, "POINT(%f %f)", X0 + x, Y0 + y); return std::string(b); };
    addLayer(db, "ships", {{{{"design", "container"}, {"length", "200"}, {"beam", "30"}, {"heading", "10"}, {"side", "1"}, {"gap", "1.5"}, {"tiers", "4"}, {"sea", "0"}, {"estimated", "0"}, {"grp", "a"}}, point(500, 500)},
                           {{{"design", "yacht"}, {"length", "11"}, {"beam", "3.5"}, {"heading", "200"}, {"side", "0"}, {"gap", "0"}, {"tiers", "0"}, {"sea", "0"}, {"estimated", "1"}, {"grp", "b"}}, point(300, 500)}});
    GDALClose(db);
    ASSERT_EQ(runShips(o), 0);
    const std::string all = glbText(out / "ships");
    for (const char* it : {"container", "yacht", "EXT_mesh_gpu_instancing", "port/ships", "painted_metal#hull"}) EXPECT_NE(all.find(it), std::string::npos) << it;
    fs::remove_all(ws);
    fs::remove_all(out);
}

// A boat is a copy of a model and nothing else: a tile that holds only boats was once left out.
TEST(Ships, AMarinaWithoutShipsHasItsBoats) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_marina", out = fs::temp_directory_path() / "tiler_test_marina_out";
    makeWorkspace(ws, out);
    IndustryOptions o;
    o.ws = ws;
    o.out = out;
    o.textures = "";
    const fs::path database = Workspace::load(ws).db();
    fs::create_directories(database.parent_path());
    GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(database.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    char at[80];
    std::snprintf(at, sizeof at, "POINT(%f %f)", X0 + 300, Y0 + 500);
    addLayer(db, "ships", {{{{"design", "yacht"}, {"length", "11"}, {"beam", "3.5"}, {"heading", "200"}, {"side", "0"}, {"gap", "0"}, {"tiers", "0"}, {"sea", "0"}, {"estimated", "1"}, {"grp", "b"}}, at}});
    GDALClose(db);
    ASSERT_EQ(runShips(o), 0);
    ASSERT_TRUE(fs::exists(out / "ships" / "tileset.json"));
    const std::string lake = glbText(out / "ships");
    EXPECT_NE(lake.find("yacht"), std::string::npos);
    EXPECT_EQ(lake.find("afloat"), std::string::npos);  // no tide on a lake
    db = static_cast<GDALDataset*>(GDALOpenEx(database.string().c_str(), GDAL_OF_VECTOR | GDAL_OF_UPDATE, nullptr, nullptr, nullptr));
    ASSERT_NE(db, nullptr);
    db->ExecuteSQL("UPDATE ships SET sea = 1", nullptr, nullptr);
    GDALClose(db);
    ASSERT_EQ(runShips(o), 0);
    EXPECT_NE(glbText(out / "ships").find("\"motion\":\"afloat\""), std::string::npos);
    fs::remove_all(ws);
    fs::remove_all(out);
}
