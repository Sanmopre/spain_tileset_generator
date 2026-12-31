// Railway stations and motorways: heights beside tracks, lettering, and the layers stations and motorway on an invented place.
#include <gtest/gtest.h>

#include <cmath>

#include "commands.hpp"
#include "invented.hpp"
#include "landmarks.hpp"
#include "lettering.hpp"
#include "tracks.hpp"

using namespace st;
using namespace st::invented;

namespace {

tracks::Profile track(double y, double z0, double z1) {
    tracks::Profile p;
    for (int i = 0; i <= 50; ++i) p.c.push_back({i * 3.0, y}), p.z.push_back(z0 + (z1 - z0) * i / 50);
    return p;
}

TEST(Transport, HeightsBesideTracks) {
    tracks::Heads h;
    EXPECT_FALSE(std::isfinite(h.at({0, 0})));
    h.add(track(0, 100, 103), 0.6);
    h.add(track(10, 101, 104), 0.6);
    EXPECT_NEAR(h.at({75, 0}), 102.1, 1e-3);   // on a track: its own rails
    EXPECT_NEAR(h.at({75, 10}), 103.1, 1e-3);
    EXPECT_NEAR(h.at({75, 5}), 102.6, 0.02);   // in the middle: between them
    EXPECT_NEAR(h.at({75, 1.7}), 102.1, 0.02);  // at the edge of a platform: nearly its track's
    EXPECT_FALSE(std::isfinite(h.at({75, 60})));
    EXPECT_FALSE(std::isfinite(h.at({75, 14}, 3)));
}

TEST(Transport, PanelsHoldTheirText) {
    const auto letters = lettering::Letters::load(fs::path(ASSETS_DIR) / "textures");
    EXPECT_GT(letters.width("Collado Villalba", 0.3), letters.width("Villalba", 0.3) * 1.6);
    EXPECT_NEAR(letters.width("AP-6", 0.6), 2 * letters.width("AP-6", 0.3), 1e-9);
    const auto boards = lettering::boards(R"([{"x": 1, "z": 2, "w": 3, "h": 1.2, "cap": 0.3, "colour": "blue", "lines": ["<exit> 39 {red:N-6}", "A Coruña, Ávila y mucho más allá"]}])");
    ASSERT_EQ(boards.size(), 1u);
    for (const obj::Pt& front : {obj::Pt{0, 1}, obj::Pt{0.6, -0.8}}) {
        obj::Mesh m;
        letters.draw(m, {10, 20, 30}, front, boards[0]);
        const auto& p = m.parts().at(lettering::kPanel);
        const obj::Pt right{-front[1], front[0]};
        for (size_t i = 0; i < p.pos.size(); ++i) {
            const double x = (p.pos[i][0] - 10) * right[0] + (p.pos[i][1] - 20) * right[1], z = p.pos[i][2] - 30;
            EXPECT_TRUE(x > -0.51 && x < 2.51 && z > 1.99 && z < 3.21) << x << " " << z;  // the long line is made to fit
            EXPECT_TRUE(p.uv[i][0] >= 0 && p.uv[i][0] <= 1 && p.uv[i][1] >= 0 && p.uv[i][1] <= 1);
            EXPECT_NEAR(p.nrm[i][0] * front[0] + p.nrm[i][1] * front[1], 1, 1e-9);
        }
        for (size_t i = 0; i + 2 < p.idx.size(); i += 3) {
            const obj::V3 n = obj::cross(obj::sub(p.pos[p.idx[i + 1]], p.pos[p.idx[i]]), obj::sub(p.pos[p.idx[i + 2]], p.pos[p.idx[i]]));
            EXPECT_GT(n[0] * front[0] + n[1] * front[1], 0);
        }
    }
    EXPECT_TRUE(lettering::boards("").empty());
}

std::string at(double x, double y) { return "POINT(" + std::to_string(X0 + x) + " " + std::to_string(Y0 + y) + ")"; }

TEST(Transport, WholeLayers) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_transport", out = fs::temp_directory_path() / "tiler_test_transport_out";
    makeWorkspace(ws, out);
    const fs::path database = Workspace::load(ws).db();
    fs::create_directories(database.parent_path());
    GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(database.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    addLayer(db, "osm_railways", {{{{"osm_id", "w1"}, {"railway", "rail"}}, line(20, 200, 180, 200)}});
    const std::string platform = "POLYGON" + box(40, 201.72, 120, 206);
    addLayer(db, "station_areas", {{{{"osm_id", "w2"}, {"kind", "platform"}, {"name", "Villa del Rio"}, {"height", "0.68"}, {"drop", "trees,furniture"}}, platform}});
    addLayer(db, "station_lines", {{{{"osm_id", "w2"}, {"kind", "edge"}, {"height", "0.68"}, {"tram", "0"}}, line(40, 201.72, 120, 201.72)}});
    addLayer(db, "station_objects", {{{{"kind", "platform_bench"}, {"base", "platform"}, {"heading", "180"}}, at(60, 204)},
                                     {{{"kind", "platform_lamp"}, {"base", "platform"}, {"heading", "180"}}, at(70, 204)},
                                     {{{"kind", "name_sign"}, {"base", "platform"}, {"heading", "180"}, {"text", "Villa del Rio"}}, at(80, 204)},
                                     {{{"kind", "train_tank"}, {"base", "rail"}, {"heading", "90"}, {"ax", std::to_string(X0 + 145)}, {"ay", std::to_string(Y0 + 200)}, {"bx", std::to_string(X0 + 135)}, {"by", std::to_string(Y0 + 200)}}, at(140, 200)},
                                     {{{"kind", "no_such_model"}, {"base", "ground"}}, at(100, 100)}});
    addLayer(db, "motorway_objects", {{{{"kind", "gantry"}, {"base", "ground"}, {"heading", "90"}, {"long", "16"}, {"signs", R"([{"x": 0, "z": 5.6, "w": 5, "h": 1.3, "cap": 0.34, "colour": "blue", "lines": ["AP-6", "Segovia"]}])"}}, at(100, 500)},
                                      {{{"kind", "km_post"}, {"base", "ground"}, {"heading", "90"}, {"signs", R"([{"x": 0, "z": 1, "w": 0.7, "h": 0.5, "cap": 0.13, "colour": "blue", "lines": ["A-6", "km 39"]}])"}}, at(100, 520)},
                                      {{{"kind", "toll_column"}, {"base", "mid"}, {"ax", std::to_string(X0 + 100)}, {"ay", std::to_string(Y0 + 700)}}, at(95, 700)}});
    addLayer(db, "motorway_lines", {{{{"kind", "guard_rail"}, {"height", "0.75"}}, line(60, 510, 160, 510)}, {{{"kind", "noise_barrier"}, {"height", "4"}}, line(60, 530, 160, 530)}});
    addLayer(db, "motorway_areas", {{{{"kind", "toll_canopy"}, {"name", "PEAJE"}, {"colour", "toll"}, {"height", "6"}, {"drop", "buildings,trees"}}, "POLYGON" + box(80, 690, 120, 710)}});
    GDALClose(db);
    ObjectLayerOptions o;
    o.ws = ws; o.out = out; o.contentLevel = 17;
    o.assets = fs::path(ASSETS_DIR) / "transport";
    o.textures = "";
    ASSERT_EQ(runStations(o), 0);
    ASSERT_EQ(runMotorway(o), 0);
    const std::string stations = glbText(out / "stations"), motorway = glbText(out / "motorway");
    for (const char* it : {"platform", "Villa del Rio", "train", "EXT_mesh_gpu_instancing", "concrete#studs", "concrete#platform", "city/street_lamps"}) EXPECT_NE(stations.find(it), std::string::npos) << it;
    EXPECT_EQ(stations.find("no_such_model"), std::string::npos);
    for (const char* it : {"gantry", "AP-6 | Segovia", "guard_rail", "noise_barrier", "toll_canopy", "light#canopy", "city/street_lamps"}) EXPECT_NE(motorway.find(it), std::string::npos) << it;
    const Workspace w = Workspace::load(ws);
    EXPECT_TRUE(LandmarkFootprints::load(w, "trees").covers({X0 + 60, Y0 + 204}));
    EXPECT_FALSE(LandmarkFootprints::load(w, "buildings").covers({X0 + 60, Y0 + 204}));
    EXPECT_TRUE(LandmarkFootprints::load(w, "buildings").covers({X0 + 100, Y0 + 700}));
    fs::remove_all(ws);
    fs::remove_all(out);
}

}  // namespace
