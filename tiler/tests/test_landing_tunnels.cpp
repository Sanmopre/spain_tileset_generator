// Road tunnels, helicopter landing places, and the street objects that a city has listed, on an invented place.
#include <gtest/gtest.h>

#include <cmath>

#include "commands.hpp"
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
