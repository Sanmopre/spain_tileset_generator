// The layer countryside, farm tracks and the species of trees, on a small invented place.
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include <gdal_priv.h>
#include <nlohmann/json.hpp>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "invented.hpp"
#include "workspace.hpp"

using namespace st;
using namespace st::invented;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::string at(double x, double y) { return "POINT(" + std::to_string(X0 + x) + " " + std::to_string(Y0 + y) + ")"; }

struct Place {
    fs::path ws, out;
    GDALDataset* db;
    explicit Place(const std::string& name) : ws(fs::temp_directory_path() / (name + "_ws")), out(fs::temp_directory_path() / (name + "_out")) {
        makeWorkspace(ws, out);
        db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(Workspace::load(ws).db().string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    }
    void done() { GDALClose(db); }
    ~Place() { fs::remove_all(ws); fs::remove_all(out); }
};

}  // namespace

TEST(Countryside, MachinesFencesAndAnimals) {
    GDALAllRegister();
    Place p("countryside");
    ASSERT_NE(p.db, nullptr);
    addLayer(p.db, "rural_things", {{{{"model", "tractor_red"}, {"heading", "30"}, {"size", "1"}, {"group", "farmyard"}, {"ref", "yard_1"}}, at(50, 500)},
                                    {{{"model", "heap_sand"}, {"heading", "0"}, {"size", "5"}, {"group", "quarry"}, {"ref", "pit_1"}}, at(90, 500)}});
    addLayer(p.db, "rural_lines", {{{{"kind", "cattle_fence"}, {"height", "1.25"}, {"ref", "field_1"}}, line(20, 400, 180, 400)},
                                   {{{"kind", "dry_stone_wall"}, {"height", "1.05"}, {"ref", "field_2"}}, line(20, 450, 180, 450)}});
    addLayer(p.db, "animal_paths", {{{{"species", "sheep"}, {"ref", "field_1"}}, line(40, 420, 60, 430)}, {{{"species", "sheep"}, {"ref", "field_1"}}, line(45, 420, 65, 430)},
                                    {{{"species", "cow"}, {"ref", "far"}}, line(40, -90000, 60, -90000)}});
    addLayer(p.db, "bird_places", {{{{"species", "pigeon"}, {"count", "12"}, {"ref", "square"}}, "POLYGON" + box(100, 300, 140, 340)}});
    p.done();
    ObjectLayerOptions o;
    o.ws = p.ws;
    o.out = p.out;
    o.assets = fs::path(ASSETS_DIR) / "models";
    o.textures = fs::path(ASSETS_DIR) / "textures";
    ASSERT_EQ(runCountryside(o), 0);
    const std::string all = glbText(p.out / "countryside");
    for (const char* id : {"yard_1", "pit_1", "field_1", "field_2"}) EXPECT_NE(all.find(id), std::string::npos) << id;
    const json j = json::parse(std::ifstream(p.out / "countryside" / "animals.json"));
    ASSERT_EQ(j["herds"].size(), 1u);  // (the cow lives outside the area)
    EXPECT_EQ(j["herds"][0]["paths"].size(), 2u);
    EXPECT_NEAR(j["herds"][0]["paths"][0][0][2].get<double>(), 3.0, 0.01);  // on the ground
    ASSERT_EQ(j["birds"].size(), 1u);
    EXPECT_EQ(j["birds"][0]["count"], 12);
    EXPECT_NEAR(j["birds"][0]["radius"].get<double>(), 28.3, 0.1);
}

TEST(Countryside, FarmTracksHaveRuts) {
    GDALAllRegister();
    Place p("track");
    ASSERT_NE(p.db, nullptr);
    addLayer(p.db, "osm_roads", {{{{"osm_id", "w1"}, {"highway", "track"}, {"width", "3"}, {"bridge", ""}, {"tunnel", ""}}, line(20, 500, 180, 500)},
                                 {{{"osm_id", "w2"}, {"highway", "path"}, {"width", "1.5"}, {"bridge", ""}, {"tunnel", ""}}, line(20, 600, 180, 600)}});
    p.done();
    RoadsOptions o;
    o.ws = p.ws;
    o.out = p.out;
    o.textures = fs::path(ASSETS_DIR) / "textures";
    ASSERT_EQ(runRoads(o), 0);
    const std::string all = glbText(p.out / "roads");
    EXPECT_NE(all.find("roads/track."), std::string::npos);  // the track
    EXPECT_NE(all.find("roads/dirt."), std::string::npos);   // the path stays plain earth
}

TEST(Trees, StandInTheModelsOfTheirSpecies) {
    GDALAllRegister();
    Place p("species");
    ASSERT_NE(p.db, nullptr);
    addLayer(p.db, "osm_trees", {{{{"species", "Phoenix canariensis"}, {"height", "9"}}, at(50, 500)}, {{{"species", "Quercus suber"}, {"height", "8"}}, at(80, 500)},
                                 {{{"species", "Platanus x hispanica"}, {"height", "13"}}, at(110, 500)}, {{{"species", "Unknownia"}, {"height", "8"}}, at(140, 500)}});
    p.done();
    TreesOptions o;
    o.ws = p.ws;
    o.out = p.out;
    o.assets = fs::path(ASSETS_DIR) / "trees";
    ASSERT_EQ(runTrees(o), 0);
    const std::string all = glbText(p.out / "trees");
    for (const char* m : {"date_palm_0", "cork_oak_0", "plane_"}) EXPECT_NE(all.find(m), std::string::npos) << m;
    EXPECT_EQ(all.find("fan_palm"), std::string::npos);
    EXPECT_EQ(all.find("holm_oak_a_0") != std::string::npos && all.find("eucalyptus") != std::string::npos, false);
    // every model that a tile names is there
    size_t n = 0;
    for (size_t i = all.find("models/"); i != std::string::npos; i = all.find("models/", i + 1)) {
        const std::string file = all.substr(i, all.find('"', i) - i);
        if (!file.ends_with(".bin")) continue;
        EXPECT_TRUE(fs::exists(p.out / "trees" / "assets" / file)) << file;
        ++n;
    }
    EXPECT_GT(n, 0u);
}
