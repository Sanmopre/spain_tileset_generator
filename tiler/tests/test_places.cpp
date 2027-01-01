// The layer places (cemeteries, beaches, salt pans, landfills, windmills, lifts) on a small invented place.
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include <gdal_priv.h>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "invented.hpp"
#include "workspace.hpp"

using namespace st;
using namespace st::invented;
namespace fs = std::filesystem;

namespace {

std::string at(double x, double y) { return "POINT(" + std::to_string(X0 + x) + " " + std::to_string(Y0 + y) + ")"; }

struct Place {
    fs::path ws, out;
    GDALDataset* db;
    explicit Place(const std::string& name) : ws(fs::temp_directory_path() / (name + "_ws")), out(fs::temp_directory_path() / (name + "_out")) {
        GDALAllRegister();
        makeWorkspace(ws, out);
        db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(Workspace::load(ws).db().string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    }
    ~Place() { fs::remove_all(ws); fs::remove_all(out); }
    ObjectLayerOptions options() {
        GDALClose(db);
        ObjectLayerOptions o;
        o.ws = ws;
        o.out = out;
        o.assets = fs::path(ASSETS_DIR) / "models";
        o.textures = fs::path(ASSETS_DIR) / "textures";
        return o;
    }
};

}  // namespace

TEST(Places, ThingsWallsPondsAndLifts) {
    Place p("places");
    addLayer(p.db, "place_things", {{{{"model", "tomb_marble"}, {"heading", "30"}, {"size", "1"}, {"group", "cemetery"}, {"ref", "graves_1"}}, at(50, 500)},
                                    {{{"model", "windmill"}, {"heading", "200"}, {"size", "0.9"}, {"group", "windmill"}, {"ref", "mill_1"}}, at(90, 300)},
                                    {{{"model", "heap_salt"}, {"heading", "0"}, {"size", "5"}, {"group", "salt"}, {"ref", "salt_1"}}, at(90, 500)},
                                    {{{"model", "waste_tip"}, {"heading", "0"}, {"size", "12"}, {"group", "landfill"}, {"ref", "dump_1"}}, at(140, 500)},
                                    {{{"model", "tomb_dark"}, {"heading", "0"}, {"size", "1"}, {"group", "cemetery"}, {"ref", "beyond_the_area"}}, at(50, 980)}});
    addLayer(p.db, "place_lines", {{{{"kind", "cemetery_wall"}, {"height", "2.4"}, {"heights", ""}, {"ref", "graves_2"}}, line(20, 400, 180, 400)},
                                   {{{"kind", "litter_net"}, {"height", "5"}, {"heights", ""}, {"ref", "dump_2"}}, line(20, 450, 80, 450)},
                                   {{{"kind", "chair_lift"}, {"height", "11"}, {"heights", "4.60,4.60"}, {"supports", "station,station"}, {"spacing", "22"}, {"sag", "0.02"}, {"seats", "4"}, {"ref", "lift_1"}},
                                    line(20, 600, 180, 600)}});
    addLayer(p.db, "place_areas", {{{{"kind", "salt_pan"}, {"drop", ""}, {"ref", "pond_1"}}, "POLYGON" + box(100, 340, 140, 380)},
                                   {{{"kind", "cemetery"}, {"drop", ""}, {"ref", "only_an_outline"}}, "POLYGON" + box(20, 340, 60, 380)}});
    const ObjectLayerOptions o = p.options();
    ASSERT_EQ(runPlaces(o), 0);
    const std::string all = glbText(p.out / "places");
    for (const char* id : {"graves_1", "mill_1", "salt_1", "dump_1", "graves_2", "dump_2", "lift_1", "pond_1"}) EXPECT_NE(all.find(id), std::string::npos) << id;
    EXPECT_EQ(all.find("only_an_outline"), std::string::npos);
    EXPECT_EQ(all.find("beyond_the_area"), std::string::npos);
    EXPECT_TRUE(fs::exists(p.out / "places" / "tileset.json"));
}

TEST(Places, NothingThereNoLayer) {
    Place p("places_none");
    addLayer(p.db, "place_areas", {{{{"kind", "cemetery"}, {"drop", ""}, {"ref", "x"}}, "POLYGON" + box(20, 340, 60, 380)}});
    ASSERT_EQ(runPlaces(p.options()), 0);
    EXPECT_FALSE(fs::exists(p.out / "places"));
}
