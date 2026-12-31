// Sports grounds, playgrounds and building sites: every shape is sound and stays in its place, and the whole layers on a small invented place.
#include <gtest/gtest.h>

#include <cmath>

#include "commands.hpp"
#include "grounds.hpp"
#include "invented.hpp"
#include "landmarks.hpp"

using namespace st;
using namespace st::grounds;
using namespace st::invented;

namespace {

Thing thing(const char* kind, const char* design, double length, double width, double height, const char* content = "", double radius = 0) {
    Thing t;
    t.osmId = "w1"; t.kind = kind; t.design = design; t.group = "w1"; t.content = content; t.colour = "1";
    t.p = {500000, 4500000};
    t.length = length; t.width = width; t.height = height; t.radius = radius; t.ground = 50; t.heading = 30;
    return t;
}

// Finite, unit normals, triangles that wind the way their normals point. Returns {furthest from the foot, highest, lowest}.
std::array<double, 3> check(const Mesh& m, const std::string& what) {
    double far = 0, high = -1e9, low = 1e9;
    for (const auto& [mat, p] : m.parts()) {
        EXPECT_EQ(p.pos.size(), p.uv.size()) << what << " " << mat;
        size_t wrong = 0;
        for (size_t i = 0; i < p.pos.size(); ++i) {
            const V3 &q = p.pos[i], &n = p.nrm[i];
            if (!std::isfinite(q[0] + q[1] + q[2] + n[0] + n[1] + n[2])) { ADD_FAILURE() << what << " " << mat << ": not a number"; break; }
            EXPECT_NEAR(std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1, 1e-3) << what << " " << mat;
            far = std::max(far, std::hypot(q[0] - 500000, q[1] - 4500000));
            high = std::max(high, q[2] - 50);
            low = std::min(low, q[2] - 50);
        }
        for (size_t i = 0; i + 2 < p.idx.size(); i += 3) {
            const auto a = p.idx[i], b = p.idx[i + 1], c = p.idx[i + 2];
            const V3 n = obj::cross(obj::sub(p.pos[b], p.pos[a]), obj::sub(p.pos[c], p.pos[a])), s = obj::add(p.nrm[a], obj::add(p.nrm[b], p.nrm[c]));
            wrong += n[0] * s[0] + n[1] * s[1] + n[2] * s[2] < -1e-9;
        }
        EXPECT_LE(wrong, p.idx.size() / 3 / 200) << what << " " << mat;
    }
    return {far, high, low};
}

TEST(Grounds, EverySportsShapeIsSoundAndInItsPlace) {
    const std::vector<Thing> all = {
        thing("court", "football", 104, 66, 0, "turf"), thing("court", "football", 60, 40, 0, "grass"), thing("court", "rugby", 100, 68, 0), thing("court", "futsal", 38, 19, 0),
        thing("court", "handball", 40, 20, 0), thing("court", "multi", 40, 20, 0), thing("court", "basketball", 28, 15, 0), thing("court", "tennis", 23.77, 10.97, 18),
        thing("court", "padel", 20, 10, 0), thing("court", "volleyball", 18, 9, 0), thing("court", "beach_volleyball", 16, 8, 0), thing("court", "fronton", 30, 10, 0),
        thing("light_mast", "floodlight", 6, 0, 18), thing("light_mast", "floodlight", 2, 0, 9), thing("dugout", "", 6, 1.6, 2.2), thing("stand", "open", 40, 6.4, 3.4),
        thing("stand", "roofed", 40, 6.4, 3.4), thing("play", "tower", 0, 0, 0), thing("play", "swings", 0, 0, 0), thing("play", "springer", 0, 0, 0), thing("play", "seesaw", 0, 0, 0),
        thing("play", "net", 0, 0, 0), thing("play", "carousel", 0, 0, 0), thing("play", "slide", 0, 0, 0), thing("play", "bars", 0, 0, 0), thing("play", "house", 0, 0, 0),
        thing("play", "table_tennis", 0, 0, 0), thing("gym", "cross", 0, 0, 0), thing("gym", "press", 0, 0, 0), thing("gym", "bars", 0, 0, 0), thing("gym", "bench", 0, 0, 0),
        thing("gym", "wheel", 0, 0, 0), thing("skate", "quarter", 3, 8, 1.5), thing("skate", "rail", 4, 0.4, 0.5), thing("skate", "box", 3, 1, 0.5), thing("skate", "funbox", 6, 3, 0.7),
        thing("skate", "bank", 3, 3, 0.5), thing("golf", "flag", 0, 0, 2.2), thing("golf", "marker", 0, 0, 0), thing("camp", "tent", 3.2, 2.4, 0), thing("camp", "big_tent", 5.4, 3.4, 0),
        thing("camp", "caravan", 6.6, 5, 0), thing("camp", "motorhome", 6.8, 2.6, 0), thing("camp", "bungalow", 7, 5, 0), thing("bullring", "stands", 25, 0, 15, "", 45),
        thing("bullring", "ring", 18, 0, 1.6, "", 20)};
    for (const Thing& t : all) {
        Mesh far, near;
        emitSports(far, near, t);
        const std::string what = t.kind + " " + t.design;
        EXPECT_FALSE(far.empty()) << what;
        const auto a = check(far, what), b = check(near, what + " close up");
        const double reach = std::max({std::hypot(t.length, t.width) / 2 + 3.6, t.radius + 1.0, 5.0});
        EXPECT_LE(std::max(a[0], b[0]), reach) << what;
        EXPECT_LE(std::max(a[1], b[1]), std::max(topOf(t), 3.6) + 1.2) << what;
        EXPECT_GE(std::min(a[2], b[2]), -1.05) << what;
    }
}

TEST(Grounds, EveryShapeOfABuildingSiteIsSoundAndInItsPlace) {
    for (const Thing& t : {thing("hut", "hut", 6.1, 2.5, 2.6), thing("container", "container", 6.1, 2.44, 0), thing("toilet", "toilet", 1.2, 1.2, 0), thing("skip", "skip", 3.6, 1.8, 0),
                           thing("heap", "earth", 8, 6, 2.2), thing("heap", "sand", 5, 4, 1.4), thing("stack", "bricks", 3.4, 1.4, 0), thing("stack", "blocks", 3, 2.6, 0),
                           thing("stack", "bags", 2.6, 1.3, 0), thing("stack", "pipes", 6.2, 2.2, 0), thing("stack", "rebar", 8, 1.6, 0), thing("stack", "timber", 4.2, 1.6, 0),
                           thing("stack", "formwork", 3, 1.6, 0), thing("machine", "excavator", 7.6, 3, 0), thing("machine", "dumper", 4.6, 2.2, 0), thing("machine", "mixer", 8.6, 2.6, 0)}) {
        Mesh far, near;
        emitSite(far, near, t);
        const std::string what = t.kind + " " + t.design;
        EXPECT_FALSE(far.empty()) << what;
        const auto a = check(far, what), b = check(near, what + " close up");
        EXPECT_LE(std::max(a[0], b[0]), std::hypot(t.length, t.width) / 2 + 2.4) << what;
        EXPECT_LE(std::max(a[1], b[1]), 5) << what;
    }
}

TEST(Grounds, AHalfBuiltHouseStandsOnItsOutline) {
    Frame f;
    f.osmId = "w7"; f.ground = 50; f.heading = 0;
    f.ring = {{499990, 4499980}, {500010, 4499980}, {500010, 4500000}, {500000, 4500000}, {500000, 4500020}, {499990, 4500020}};  // an L
    for (const auto& [floors, planned, design, pose] : {std::tuple{2, 6, "bare", 0.2}, {6, 6, "scaffold", 0.9}, {6, 6, "bare", 0.6}}) {
        f.floors = floors; f.planned = planned; f.design = design; f.pose = pose;
        Mesh far, near;
        emitFrame(far, near, f);
        const auto a = check(far, design), b = check(near, "close up");
        EXPECT_LE(std::max(a[0], b[0]), std::hypot(10, 20) + 2.5);
        EXPECT_GT(a[1], f.height() - 0.5);
        EXPECT_LT(a[1], f.height() + 4.5);
        // nothing stands in the notch of the L, but for its scaffolding
        for (const Mesh* m : {&far, &near}) for (const auto& [mat, p] : m->parts()) for (const V3& q : p.pos) EXPECT_FALSE(q[0] > 500002 && q[1] > 4500002) << mat;
    }
}

TEST(Grounds, LayersOfAnInventedPlace) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_grounds", out = fs::temp_directory_path() / "tiler_test_grounds_out";
    makeWorkspace(ws, out);
    const fs::path database = Workspace::load(ws).db();
    fs::create_directories(database.parent_path());
    GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(database.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    auto point = [](double x, double y) { char b[80]; std::snprintf(b, sizeof b, "POINT(%f %f)", X0 + x, Y0 + y); return std::string(b); };
    addLayer(db, "grounds_objects",
             {{{{"layer", "sports"}, {"osm_id", "w1"}, {"kind", "court"}, {"design", "tennis"}, {"length", "23.77"}, {"width", "10.97"}, {"height", "18"}, {"heading", "0"}, {"grp", "w1"}}, point(100, 200)},
              {{{"layer", "sports"}, {"kind", "light_mast"}, {"design", "floodlight"}, {"length", "2"}, {"height", "9"}, {"heading", "90"}, {"grp", "w1"}, {"estimated", "1"}}, point(90, 200)},
              {{{"layer", "sites"}, {"kind", "crane"}, {"design", "tower"}, {"length", "40"}, {"height", "38"}, {"heading", "90"}, {"grp", "w2"}, {"estimated", "1"}}, point(120, 520)},
              {{{"layer", "sites"}, {"kind", "machine"}, {"design", "excavator"}, {"length", "7.6"}, {"width", "3"}, {"grp", "w2"}, {"estimated", "1"}}, point(150, 530)}});
    addLayer(db, "grounds_lines", {{{{"layer", "sports"}, {"kind", "chain"}, {"height", "3.6"}, {"grp", "w1"}}, line(91, 182, 91, 218)},
                                   {{{"layer", "sites"}, {"kind", "hoarding"}, {"height", "2"}, {"grp", "w2"}, {"colour", "0"}}, line(80, 480, 180, 480)}});
    addLayer(db, "grounds_areas",
             {{{{"layer", "sports"}, {"kind", "ground"}, {"design", "rubber"}, {"drop", "trees,furniture"}, {"flat", "1"}, {"level", "51"}, {"heading", "0"}}, "POLYGON" + box(91, 182, 109, 218)},
              {{{"layer", "sites"}, {"kind", "ground"}, {"design", "earth"}, {"drop", "trees"}, {"heading", "0"}}, "POLYGON" + box(80, 480, 180, 560)},
              {{{"layer", "sites"}, {"kind", "frame"}, {"design", "scaffold"}, {"drop", "buildings"}, {"floors", "4"}, {"planned", "4"}, {"pose", "0.8"}, {"heading", "90"}, {"osm_id", "w9"}}, "POLYGON" + box(90, 490, 115, 505)}});
    GDALClose(db);
    GroundsOptions o;
    o.ws = ws; o.out = out; o.textures = "";
    ASSERT_EQ(runSports(o), 0);
    ASSERT_EQ(runSites(o), 0);
    const std::string sports = glbText(out / "sports"), sites = glbText(out / "sites");
    for (const char* it : {"w1", "tennis", "floodlight", "sports/apron", "rubber#floor", "road_paint", "wire_mesh#chain"}) EXPECT_NE(sports.find(it), std::string::npos) << it;
    for (const char* it : {"half_built_house", "excavator", "soil#site", "scaffold"}) EXPECT_NE(sites.find(it), std::string::npos) << it;
    EXPECT_EQ(sports.find("w9"), std::string::npos);
    EXPECT_TRUE(fs::exists(out / "sites" / "lamps"));                       // the red light of the crane
    const Workspace w = Workspace::load(ws);
    const auto buildings = LandmarkFootprints::load(w, "buildings"), trees = LandmarkFootprints::load(w, "trees");
    EXPECT_TRUE(buildings.covers({X0 + 100, Y0 + 500}));
    EXPECT_FALSE(buildings.covers({X0 + 100, Y0 + 200}));
    EXPECT_TRUE(trees.covers({X0 + 100, Y0 + 200}));
    EXPECT_EQ(pavedPlaces(w).size(), 2u);
    fs::remove_all(ws);
    fs::remove_all(out);
}

}  // namespace
