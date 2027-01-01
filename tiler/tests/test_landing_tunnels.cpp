// Road tunnels, helicopter landing places, and the street objects that a city has listed, on an invented place.
#include <gtest/gtest.h>

#include <cmath>
#include <cstring>

#include <meshoptimizer.h>

#include "commands.hpp"
#include "district.hpp"
#include "invented.hpp"
#include "landmarks.hpp"
#include "tunnels.hpp"

using namespace st;
using namespace st::invented;

namespace {

std::string at(double x, double y) { return "POINT(" + std::to_string(X0 + x) + " " + std::to_string(Y0 + y) + ")"; }
bool has(const std::string& all, const std::string& what) { return all.find(what) != std::string::npos; }
std::string rowOf(double x, double y, double low, double high, double s) {
    char b[120];
    std::snprintf(b, sizeof b, "%.2f,%.2f,%.2f,%.2f,%.2f", X0 + x, Y0 + y, low, high, s);
    return b;
}

GDALDataset* database(const fs::path& ws, const fs::path& out) {
    makeWorkspace(ws, out);
    const fs::path p = Workspace::load(ws).db();
    fs::create_directories(p.parent_path());
    return GetGDALDriverManager()->GetDriverByName("GPKG")->Create(p.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
}

TEST(Tunnels, HeightsAlongAStreetAndOfAJunction) {
    const auto p = tunnels::profileOf("0,100;0.5,95;1,97");
    EXPECT_DOUBLE_EQ(p.at(0.25), 97.5);
    EXPECT_DOUBLE_EQ(p.at(-1), 100);
    EXPECT_DOUBLE_EQ(p.at(2), 97);
    EXPECT_TRUE(tunnels::profileOf("").empty());
    const auto f = tunnels::fieldOf("0,0,10;20,0,12");
    EXPECT_NEAR(f.at({0, 0}), 10, 1e-6);
    EXPECT_NEAR(f.at({20, 0}), 12, 1e-6);
    EXPECT_NEAR(f.at({10, 0}), 11, 1e-6);
}

// A detailed district over a ramp: its ground is cut open there, along the edge, and the layers roads and tunnels are at home in the opening.
TEST(Tunnels, ADistrictIsOpenOverTheRamps) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_tunnel_district", out = fs::temp_directory_path() / "tiler_test_tunnel_district_out";
    GDALDataset* db = database(ws, out);
    addLayer(db, "tunnel_areas", {{{{"kind", "open"}, {"heights", ""}}, "POLYGON" + box(20, 196, 80, 204)}, {{{"kind", "covered"}, {"heights", ""}}, "POLYGON" + box(80, 196, 120, 204)}});
    GDALClose(db);
    const fs::path dir = ws / "detail" / "town";
    fs::create_directories(dir);
    json g = {{"asset", {{"version", "2.0"}}}, {"scene", 0}, {"scenes", {{{"nodes", {0, 1, 2, 3, 4}}}}},
              // the ground, and two things of 4 x 4 m: one reaches half a metre over the ramp, one stands beside it
              {"nodes", {{{"mesh", 0}, {"name", "ground"}},
                         {{"mesh", 0}, {"name", "near"}, {"scale", {0.04, 1, 0.04}}, {"translation", {48, 0, -53.5}}, {"extras", {{"lod_group", "Vehicles"}, {"lod", 0}}}},
                         {{"mesh", 0}, {"name", "clear"}, {"scale", {0.04, 1, 0.04}}, {"translation", {48, 0, -58}}, {"extras", {{"lod_group", "Vehicles"}, {"lod", 0}}}},
                         // a house: its roof of 20 x 20 m 12 m up, a hut of 2 x 2 m that is 3 m higher, and what is left of it after a fire
                         {{"name", "B_w1"}, {"children", {5, 6}}},
                         {{"mesh", 0}, {"name", "B_w1_collapsed"}, {"scale", {0.2, 1, 0.2}}, {"translation", {10, 30, -5}}, {"extras", {{"lod_group", "Buildings"}, {"lod", 0}, {"state", "collapsed"}}}},
                         {{"mesh", 0}, {"scale", {0.2, 1, 0.2}}, {"translation", {10, 12, -5}}, {"extras", {{"lod_group", "Buildings"}, {"lod", 0}}}},
                         {{"mesh", 0}, {"scale", {0.02, 1, 0.02}}, {"translation", {15, 15, -10}}, {"extras", {{"lod_group", "Buildings"}, {"lod", 0}}}}}},
              {"materials", {{{"name", "asphalt"}}}},
              {"accessors", {{{"bufferView", 0}, {"componentType", 5126}, {"count", 4}, {"type", "VEC3"}, {"min", {0, 0, -100}}, {"max", {100, 0, 0}}},
                             {{"bufferView", 1}, {"componentType", 5126}, {"count", 4}, {"type", "VEC3"}}, {{"bufferView", 2}, {"componentType", 5125}, {"count", 6}, {"type", "SCALAR"}}}},
              {"bufferViews", {{{"buffer", 0}, {"byteOffset", 0}, {"byteLength", 48}}, {{"buffer", 0}, {"byteOffset", 48}, {"byteLength", 48}}, {{"buffer", 0}, {"byteOffset", 96}, {"byteLength", 24}}}},
              {"buffers", {{{"byteLength", 120}}}}};
    g["meshes"] = json::array({{{"primitives", json::array({{{"attributes", {{"POSITION", 0}, {"NORMAL", 1}}}, {"indices", 2}, {"material", 0}}})}}});
    const std::vector<float> v{0, 0, 0, 100, 0, 0, 100, 0, -100, 0, 0, -100, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0};
    const std::vector<uint32_t> tri{0, 1, 2, 0, 2, 3};
    std::string text = g.dump();
    while (text.size() % 4) text += ' ';
    std::ofstream f(dir / "b.glb", std::ios::binary);
    auto u32 = [&](uint32_t n) { f.write(reinterpret_cast<const char*>(&n), 4); };
    u32(0x46546C67); u32(2); u32(uint32_t(12 + 8 + text.size() + 8 + 120)); u32(uint32_t(text.size())); u32(0x4E4F534A);
    f << text;
    u32(120); u32(0x004E4942);
    f.write(reinterpret_cast<const char*>(v.data()), 96);
    f.write(reinterpret_cast<const char*>(tri.data()), 24);
    f.close();
    const double x = X0, y = Y0 + 150;
    std::ofstream(dir / "district.json") << json{{"contract", 3}, {"name", "town"}, {"crs", "EPSG:25832"}, {"origin", {x, y, 3.0}}, {"lod_ranges", json::object()}, {"buildings", json::array()},
        {"footprints", {{{x, y}, {x + 100, y}, {x + 100, y + 100}, {x, y + 100}}}}, {"blocks", {{{"id", "a"}, {"uri", "b.glb"}, {"box", {x, y, x + 100, y + 100}}}}}}.dump();
    struct Names { Names() { Detail::names = {"all"}; } ~Names() { Detail::names.clear(); } } all;
    {
        const Workspace w = Workspace::load(ws);
        const auto roads = LandmarkFootprints::load(w, "roads"), trees = LandmarkFootprints::load(w, "trees");
        EXPECT_FALSE(roads.covers({X0 + 50, Y0 + 200}));
        EXPECT_TRUE(roads.covers({X0 + 50, Y0 + 210}) && roads.covers({X0 + 90, Y0 + 200}) && trees.covers({X0 + 50, Y0 + 200}));
    }
    {   // how high a deck over that house has to be
        const auto districts = loadDistricts(Workspace::load(ws));
        const Built on = builtUnder(districts, {{x + 12, y + 7}, {x + 22, y + 7}, {x + 22, y + 17}, {x + 12, y + 17}});
        EXPECT_NEAR(on.roof, 15, 1e-3);
        EXPECT_NEAR(on.top, 18, 1e-3);
        EXPECT_NEAR(on.share, 1, 1e-6);
        EXPECT_NEAR(builtUnder(districts, {{x + 25, y + 7}, {x + 35, y + 7}, {x + 35, y + 17}, {x + 25, y + 17}}).share, 0.5, 0.05);
        EXPECT_EQ(builtUnder(districts, {{x + 60, y + 7}, {x + 70, y + 7}, {x + 70, y + 17}, {x + 60, y + 17}}).share, 0);
    }
    DistrictOptions o;
    o.ws = ws;
    o.out = out;
    ASSERT_EQ(runDistrict(o), 0);
    double area = 0, things = 0, walls = 0;
    for (const auto& e : fs::recursive_directory_iterator(out / "district")) {
        if (e.path().extension() != ".glb") continue;
        double& sum = e.path().filename().string().find("ground") == std::string::npos ? things : area;
        if (e.path().string().find("building") != std::string::npos) continue;
        const GlbFile q = GlbFile::read(e.path());
        for (const json& p : q.doc["meshes"][0]["primitives"]) {
            auto packed = [&](int accessor) {  // (the tiles of districts are always compressed)
                const json &c = q.doc["accessors"][accessor], &v = q.doc["bufferViews"][c["bufferView"].get<int>()]["extensions"]["EXT_meshopt_compression"];
                const size_t count = v["count"], stride = v["byteStride"];
                std::vector<uint8_t> raw(count * stride);
                const uint8_t* from = q.bin.data() + v.value("byteOffset", 0);
                EXPECT_EQ(v["mode"] == "ATTRIBUTES" ? meshopt_decodeVertexBuffer(raw.data(), count, stride, from, v["byteLength"])
                                                    : meshopt_decodeIndexBuffer(raw.data(), count, stride, from, v["byteLength"]), 0);
                if (v.value("filter", "") == "EXPONENTIAL") meshopt_decodeFilterExp(raw.data(), count, stride);
                return std::pair{raw, stride};
            };
            const auto raw = packed(p["attributes"]["POSITION"]).first;
            const float* pos = reinterpret_cast<const float*>(raw.data());
            const auto [list, wide] = packed(p["indices"]);
            std::vector<uint32_t> idx(list.size() / wide);
            for (size_t i = 0; i < idx.size(); ++i) std::memcpy(&idx[i], &list[i * wide], wide);
            for (size_t i = 0; i + 2 < idx.size(); i += 3) {
                const float *A = pos + 3 * size_t(idx[i]), *B = pos + 3 * size_t(idx[i + 1]), *C = pos + 3 * size_t(idx[i + 2]);
                sum += std::abs((B[0] - A[0]) * (C[2] - A[2]) - (B[2] - A[2]) * (C[0] - A[0])) / 2;
                const double ux = B[0] - A[0], uy = B[1] - A[1], uz = B[2] - A[2], vx = C[0] - A[0], vy = C[1] - A[1], vz = C[2] - A[2];
                walls += std::hypot(uy * vz - uz * vy, ux * vy - uy * vx) / 2;
            }
        }
    }
    EXPECT_NEAR(area, 100 * 100 - 60.3 * 8.3, 1.0);
    EXPECT_NEAR(things, 16, 0.1);
    EXPECT_LT(walls, 3 * 400 - 2.8 * 8);  // the walls down the edge do not hang into the tunnel that goes on under it
    EXPECT_GT(walls, 3 * 300);
}

TEST(Tunnels, TheLayerAndTheHolesInTheGround) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_tunnels", out = fs::temp_directory_path() / "tiler_test_tunnels_out";
    GDALDataset* db = database(ws, out);
    const std::string tube = rowOf(20, 200, -5, 0.2, 0) + ";" + rowOf(60, 200, -6, -0.8, 40) + ";" + rowOf(120, 200, -6, -0.8, 100);
    addLayer(db, "tunnel_parts", {{{{"kind", "wall"}, {"road", "w1"}, {"half", "0"}, {"points", tube}}, line(20, 200, 120, 200)},
                                  {{{"kind", "ceiling"}, {"road", "w1"}, {"half", "4"}, {"points", tube}}, line(20, 200, 120, 200)},
                                  {{{"kind", "mouth"}, {"road", "w1"}, {"half", "4"}, {"points", rowOf(20, 196, 0.2, 1.0, -5) + ";" + rowOf(20, 204, 0.2, 1.0, -5)}}, line(20, 196, 20, 204)},
                                  {{{"kind", "cutting"}, {"road", "w2"}, {"half", "0"}, {"points", rowOf(0, 200, 2.5, 3, 0) + ";" + rowOf(20, 200, -5, 3, 20)}}, line(0, 200, 20, 200)}});
    addLayer(db, "tunnel_areas", {{{{"kind", "open"}, {"heights", ""}}, "POLYGON" + box(0, 196, 20, 204)}, {{{"kind", "covered"}, {"heights", ""}}, "POLYGON" + box(20, 196, 120, 204)}});
    addLayer(db, "tunnel_objects", {{{{"kind", "lamp"}, {"road", "w1"}, {"z", "-6"}, {"top", "-0.8"}, {"angle", "0"}}, at(70, 200)},
                                    {{{"kind", "exit_sign"}, {"road", "w1"}, {"z", "-6"}, {"top", "-0.8"}, {"angle", "0"}}, at(80, 204)},
                                    {{{"kind", "door"}, {"road", "w1"}, {"z", "-6"}, {"top", "-0.8"}, {"angle", "0"}}, at(90, 204)}});
    GDALClose(db);
    ObjectLayerOptions o;
    o.ws = ws;
    o.out = out;
    o.textures = fs::path(ASSETS_DIR) / "textures";
    o.threads = 1;
    ASSERT_EQ(runTunnels(o), 0);
    const std::string all = glbText(out / "tunnels");
    EXPECT_TRUE(has(all, "tunnel_lamp") && has(all, "tunnel_exit_sign") && has(all, "tunnel/lamps"));
    EXPECT_FALSE(has(all, "null"));
    const auto places = tunnels::Places::load(Workspace::load(ws));
    ASSERT_EQ(places.open.size(), 1u);
    EXPECT_EQ(places.covered.size(), 1u);
    const auto keep = LandmarkFootprints::load(Workspace::load(ws), "trees"), roads = LandmarkFootprints::load(Workspace::load(ws), "roads");
    EXPECT_TRUE(keep.covers({X0 + 10, Y0 + 200}));     // no tree hangs over the ramp
    EXPECT_FALSE(keep.covers({X0 + 70, Y0 + 200}));    // over the tube the ground is as it was
    EXPECT_FALSE(roads.covers({X0 + 10, Y0 + 200}));
    fs::remove_all(ws);
    fs::remove_all(out);
}

TEST(Helipads, RoofGroundFieldAndSea) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_helipads", out = fs::temp_directory_path() / "tiler_test_helipads_out";
    GDALDataset* db = database(ws, out);
    auto pad = [&](const char* id, const char* place, double x, double y, const char* hospital, const char* lit, const char* deck, const char* roof) {
        return std::pair<std::map<std::string, std::string>, std::string>{
            {{"osm_id", id}, {"place", place}, {"x", std::to_string(X0 + x)}, {"y", std::to_string(Y0 + y)}, {"half", "9"}, {"angle", "0"}, {"inward", "90"}, {"hospital", hospital}, {"lit", lit}, {"deck", deck}, {"roof", roof}},
            "POLYGON" + box(x - 9, y - 9, x + 9, y + 9)};
    };
    addLayer(db, "helipads", {pad("w1", "roof", 100, 200, "0", "1", "60", "57"), pad("w2", "ground", 100, 400, "1", "1", "", ""), pad("w3", "field", 100, 600, "0", "0", "", "")});
    addLayer(db, "helipad_areas", {{{{"drop", "trees,furniture"}}, "POLYGON" + box(85, 385, 115, 415)}});
    addLayer(db, "sea_platforms", {{{{"id", "rig"}, {"name", "RIG"}, {"heading", "0"}, {"length", "50"}, {"width", "30"}, {"deck", "18"}, {"pad", "11"}}, at(700, 700)}});
    GDALClose(db);
    ObjectLayerOptions o;
    o.ws = ws;
    o.out = out;
    o.textures = fs::path(ASSETS_DIR) / "textures";
    o.threads = 1;
    ASSERT_EQ(runHelipads(o), 0);
    const std::string all = glbText(out / "helipads");
    EXPECT_TRUE(has(all, "heliport/w1/perimeter") && has(all, "heliport/w2/perimeter") && has(all, "heliport/rig/perimeter"));
    EXPECT_FALSE(has(all, "heliport/w3/"));            // a clearing has no lights
    EXPECT_TRUE(has(all, "windsock") && has(all, "platform/rig/lights"));
    EXPECT_FALSE(has(all, "null"));
    const auto trees = LandmarkFootprints::load(Workspace::load(ws), "trees"), roads = LandmarkFootprints::load(Workspace::load(ws), "roads");
    EXPECT_TRUE(trees.covers({X0 + 100, Y0 + 400}));
    EXPECT_FALSE(roads.covers({X0 + 100, Y0 + 400}));
    fs::remove_all(ws);
    fs::remove_all(out);
}

TEST(Furniture, WhatTheCityHasListed) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_listed", out = fs::temp_directory_path() / "tiler_test_listed_out";
    GDALDataset* db = database(ws, out);
    addLayer(db, "osm_roads", {{{{"osm_id", "w1"}, {"highway", "residential"}, {"width", "8"}, {"name", "Calle"}}, line(20, 300, 180, 300)}});
    addLayer(db, "osm_street_furniture",
             {{{{"osm_id", "a"}, {"kind", "traffic_sign"}, {"listed", "city"}, {"tags", R"({"plates": "no_parking;hours", "plates:back": "no_entry"})"}}, at(60, 306)},
              {{{"osm_id", "b"}, {"kind", "highway=street_lamp"}, {"listed", "city"}, {"tags", R"({"lamp_type": "high_pressure_sodium", "lamp_mount": "lantern"})"}}, at(80, 306)},
              {{{"osm_id", "c"}, {"kind", "amenity=bench"}, {"listed", "city"}, {"tags", "{}"}}, at(100, 301)},        // on the carriageway: moved to its edge
              {{{"osm_id", "d"}, {"kind", "amenity=waste_basket"}, {"listed", "twice"}, {"tags", "{}"}}, at(120, 306)}});
    GDALClose(db);
    FurnitureOptions o;
    o.ws = ws;
    o.out = out;
    o.assets = fs::path(ASSETS_DIR) / "models";
    o.threads = 1;
    o.streetLamps = false;
    ASSERT_EQ(runFurniture(o), 0);
    const std::string all = glbText(out / "furniture");
    EXPECT_TRUE(has(all, "plate_no_parking") && has(all, "plate_hours") && has(all, "plate_no_entry") && has(all, "sign_post"));
    EXPECT_TRUE(has(all, "street_lamp_old") && has(all, "bench"));
    EXPECT_FALSE(has(all, "waste_basket"));
    fs::remove_all(ws);
    fs::remove_all(out);
}

}  // namespace
