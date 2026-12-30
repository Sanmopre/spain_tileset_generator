// Ports and industry: every shape is sound and stays in its place, and the whole layer on a small invented quay.
#include <gtest/gtest.h>

#include <cmath>

#include "commands.hpp"
#include "industry_pen.hpp"
#include "invented.hpp"
#include "landmarks.hpp"

using namespace st;
using namespace st::industry;
using namespace st::invented;

namespace {

Thing thing(const char* kind, const char* design, double radius, double length, double width, double height, double pose = 0) {
    Thing t;
    t.kind = kind; t.design = design; t.group = "way_1";
    t.p = {500000, 4500000};
    t.radius = radius; t.length = length; t.width = width; t.height = height; t.pose = pose; t.ground = 50; t.heading = 30;
    return t;
}
const std::vector<Thing>& things() {
    static const std::vector<Thing> all = {
        thing("storage_tank", "steel_cone", 12, 0, 0, 14), thing("storage_tank", "steel_dome", 2.5, 0, 0, 9), thing("storage_tank", "floating_roof", 35, 0, 0, 18),
        thing("storage_tank", "sphere", 9, 0, 0, 20), thing("storage_tank", "bullet", 1.6, 14, 0, 4.4), thing("storage_tank", "lng", 38, 0, 0, 48),
        thing("storage_tank", "stainless", 1.8, 0, 0, 7), thing("storage_tank", "concrete", 8, 0, 0, 6), thing("storage_tank", "open", 10, 0, 0, 4),
        thing("gasometer", "gas_holder", 20, 0, 0, 40), thing("gasometer", "membrane", 9, 0, 0, 11), thing("cooling_tower", "hyperboloid", 45, 0, 0, 120),
        thing("cooling_tower", "fan", 4, 0, 0, 9), thing("silo", "steel_silo", 7, 0, 0, 22), thing("silo", "hopper_silo", 1.6, 0, 0, 9),
        thing("silo", "concrete_silo", 4, 0, 0, 38), thing("elevator", "bucket", 1.5, 0, 0, 30), thing("light_mast", "high_mast", 0.5, 0, 0, 30),
        thing("crane", "ship_to_shore", 0, 30, 18, 42), thing("crane", "ship_to_shore", 0, 18, 18, 38, 80), thing("crane", "yard_gantry", 0, 24, 7.2, 21.5),
        thing("crane", "gantry", 0, 40, 14, 25), thing("crane", "travel_lift", 0, 9, 10, 9), thing("crane", "portal", 0, 32, 0, 14),
        thing("crane", "harbour_mobile", 0, 40, 0, 24), thing("crane", "tower", 0, 45, 0, 40), thing("crane", "pillar", 0, 5, 0, 5),
        thing("container_block", "stack", 0, 6 * 12.65, 16.74, 10.4)};
    return all;
}

// Triangles wind the way their normals point, nothing is broken; (but for a sliver in the sharp bend of a thin pipe); returns the furthest point from the foot and the highest.
std::array<double, 3> check(const obj::Mesh& m, const Pt& foot, double ground, const std::string& what) {
    double far = 0, high = -1e9, low = 1e9;
    for (const auto& [mat, p] : m.parts()) {
        EXPECT_EQ(p.pos.size(), p.uv.size()) << what;
        size_t wrong = 0;
        for (size_t i = 0; i < p.pos.size(); ++i) {
            const obj::V3 &q = p.pos[i], &n = p.nrm[i];
            if (!std::isfinite(q[0] + q[1] + q[2] + n[0] + n[1] + n[2] + p.uv[i][0] + p.uv[i][1])) {
                ADD_FAILURE() << what << " " << mat << ": not a number";
                break;
            }
            EXPECT_NEAR(std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1, 1e-3) << what << " " << mat;
            far = std::max(far, std::hypot(q[0] - foot[0], q[1] - foot[1]));
            high = std::max(high, q[2] - ground);
            low = std::min(low, q[2] - ground);
        }
        for (size_t i = 0; i + 2 < p.idx.size(); i += 3) {
            const auto a = p.idx[i], b = p.idx[i + 1], c = p.idx[i + 2];
            const obj::V3 n = obj::cross(obj::sub(p.pos[b], p.pos[a]), obj::sub(p.pos[c], p.pos[a])), s = obj::add(p.nrm[a], obj::add(p.nrm[b], p.nrm[c]));
            if (n[0] * s[0] + n[1] * s[1] + n[2] * s[2] < -1e-9) ++wrong;
        }
        EXPECT_LE(wrong, 3u) << what << " " << mat << " of " << p.idx.size() / 3;
    }
    return {far, high, low};
}

}  // namespace

TEST(Industry, EveryShapeIsSoundAndStaysInItsPlace) {
    for (const Thing& t : things()) {
        obj::Mesh far, near;
        emit(far, near, t);
        EXPECT_FALSE(far.empty() && far.placed.empty()) << t.design;
        const double reach = t.design == "ship_to_shore" ? 75 : t.kind == "crane" ? t.length + 12 : t.design == "lng" ? t.radius + 11 : t.kind == "container_block" ? t.length / 2 + 12 : std::max(t.radius, t.length / 2) + 3.5;
        for (const obj::Mesh* m : {&far, &near}) {
            const auto [out, high, low] = check(*m, t.p, t.ground, t.design);
            EXPECT_LT(out, reach) << t.design;
            EXPECT_LT(high, t.top() + 4.5) << t.design;
            EXPECT_GT(low, -2.5) << t.design;
        }
        EXPECT_LT(far.triangles(), 6000u) << t.design;
        EXPECT_LT(near.triangles(), 60000u) << t.design;
    }
    obj::Mesh a, b;
    EXPECT_THROW(emit(a, b, thing("crane", "of_the_future", 1, 1, 1, 1)), std::runtime_error);
}

TEST(Industry, LinesAreSound) {
    for (const char* kind : {"dyke", "walkway", "gallery", "conveyor", "silo_house", "pipes", "pipe_bridge", "crane_rail"}) {
        Line l;
        l.kind = kind; l.group = "way_1"; l.width = 2.2; l.height = 6;
        l.p = {{500000, 4500000}, {500040, 4500010}};
        if (l.kind != "walkway" && l.kind != "silo_house") l.p.push_back({500060, 4500050});
        if (l.kind == "dyke") l.width = 0.3, l.height = 1.5, l.p.push_back(l.p[0]);
        l.ground.assign(l.p.size(), 50.0);
        obj::Mesh far, near;
        emit(far, near, l);
        EXPECT_FALSE(far.empty()) << kind;
        for (const obj::Mesh* m : {&far, &near}) check(*m, l.p[0], 50, kind);
    }
}

TEST(Industry, ContainersFillTheirBlockAndAllModelsExist) {
    const Thing t = thing("container_block", "stack", 0, 10 * 12.65, 16.74, 10.4);
    const auto s = stacking(t);
    ASSERT_EQ(s.size(), 10u);
    size_t n = 0;
    for (const auto& bay : s) for (int k : bay) { EXPECT_GE(k, 0); EXPECT_LE(k, 4); n += size_t(k); }
    EXPECT_GT(n, 60u);
    obj::Mesh far, near;
    emit(far, near, t);
    const auto models = containerModels();
    size_t boxes = 0;
    for (const obj::Mesh* m : {&far, &near})
        for (const auto& [i, list] : m->placed) {
            ASSERT_LT(size_t(i), models.size());
            if (m == &far) boxes += list.size();
        }
    // (what lies inside the pile is left out, everything on its outside is there)
    EXPECT_LE(boxes, 2 * n);
    EXPECT_GE(boxes, n / 2);
}

TEST(Industry, SmallPartsGoToTheClosestLevel) {
    for (const char* design : {"ship_to_shore", "yard_gantry", "steel_cone", "stack"}) {
        const auto t = *std::find_if(things().begin(), things().end(), [&](const Thing& q) { return q.design == design; });
        obj::Mesh far, all, far2, near, close;
        emit(far, all, t);
        near.close = &close;
        emit(far2, near, t);
        const auto count = [](const obj::Mesh& m) { size_t n = m.triangles(); for (const auto& [i, list] : m.placed) n += list.size() * containerModels()[size_t(i)].part.idx.size() / 3; return n; };
        EXPECT_EQ(count(near) + count(close), count(all)) << design;
        EXPECT_GT(count(close), count(near) / 2) << design;
        EXPECT_EQ(count(far), count(far2)) << design;
    }
    // every kind of box has its lettering
    const auto models = containerModels();
    for (int k = 0; k < 18; ++k) EXPECT_NE(models.at(size_t(containerLettering(k))).name.find(k < 9 ? "40_letters" : "20_letters"), std::string::npos) << k;
}

TEST(Industry, FloodlightsShineDownAndLightTheGround) {
    const json m = lampMaterial(kFlood);
    EXPECT_EQ(m["extras"]["surface_material"], "light");
    EXPECT_EQ(m["extras"]["light_hours"], "night");
    const std::string group = m["extras"]["light_group"];
    EXPECT_TRUE(group.ends_with("/apron")) << group;
    EXPECT_EQ(lampMaterial(kCraneLamp)["extras"]["light_group"], "port/cranes");  // those only glow
    obj::Mesh far, near;
    emit(far, near, thing("light_mast", "high_mast", 0.5, 0, 0, 30));
    for (const auto& n : far.parts().at(kFlood).nrm) EXPECT_LT(n[2], -0.5);
}

TEST(Industry, QuayLayer) {
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_quay", out = fs::temp_directory_path() / "tiler_test_quay_out";
    makeWorkspace(ws, out);
    const fs::path database = Workspace::load(ws).db();
    fs::create_directories(database.parent_path());
    GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(database.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    auto point = [](double x, double y) { char b[80]; std::snprintf(b, sizeof b, "POINT(%f %f)", X0 + x, Y0 + y); return std::string(b); };
    addLayer(db, "industry_objects",
             {{{{"osm_id", "node_1"}, {"kind", "crane"}, {"design", "ship_to_shore"}, {"length", "30"}, {"width", "18"}, {"height", "42"}, {"heading", "90"}, {"pose", "0"}, {"grp", "a"}}, point(195, 500)},
              {{{"osm_id", "way_2"}, {"kind", "storage_tank"}, {"design", "steel_dome"}, {"radius", "12"}, {"height", "14"}, {"grp", "b"}, {"content", "oil"}}, point(100, 200)},
              {{{"osm_id", "way_far"}, {"kind", "storage_tank"}, {"design", "steel_dome"}, {"radius", "12"}, {"height", "14"}, {"grp", "b"}}, point(9000, 200)},  // no ground there
              {{{"kind", "container_block"}, {"design", "stack"}, {"length", "75.9"}, {"width", "16.74"}, {"height", "10.4"}, {"heading", "0"}, {"grp", "a"}, {"estimated", "1"}}, point(120, 500)}});
    addLayer(db, "industry_lines", {{{{"kind", "pipes"}, {"width", "2.2"}, {"height", "0.7"}, {"grp", "b"}}, line(20, 150, 150, 150)}});
    addLayer(db, "industry_areas", {{{{"kind", "yard"}, {"drop", "trees"}, {"heading", "0"}}, "POLYGON" + box(60, 420, 190, 580)},
                                    {{{"kind", "tank"}, {"drop", "buildings,trees,furniture"}}, "POLYGON" + box(88, 188, 112, 212)}});
    GDALClose(db);
    IndustryOptions o;
    o.ws = ws;
    o.out = out;
    o.textures = "";
    ASSERT_EQ(runIndustry(o), 0);
    const std::string all = glbText(out / "industry");
    EXPECT_TRUE(std::any_of(fs::recursive_directory_iterator(out / "industry"), {}, [](const auto& f) { return f.path().string().ends_with("_close.glb"); }));
    for (const char* it : {"node_1", "way_2", "ship_to_shore", "EXT_mesh_gpu_instancing", "port/cranes", "concrete#yard"}) EXPECT_NE(all.find(it), std::string::npos) << it;
    EXPECT_EQ(all.find("way_far"), std::string::npos);
    // the other layers leave the tank's place empty, the yard only of trees
    const Workspace w = Workspace::load(ws);
    const auto buildings = LandmarkFootprints::load(w, "buildings"), trees = LandmarkFootprints::load(w, "trees");
    EXPECT_TRUE(buildings.covers({X0 + 100, Y0 + 200}));
    EXPECT_FALSE(buildings.covers({X0 + 120, Y0 + 500}));
    EXPECT_TRUE(trees.covers({X0 + 120, Y0 + 500}));
    // the terrain keeps clear of the paving
    const auto yards = pavedYards(w);
    ASSERT_EQ(yards.size(), 1u);
    ASSERT_EQ(yards[0].size(), 1u);
    EXPECT_EQ(yards[0][0].size(), 4u);
    fs::remove_all(ws);
    fs::remove_all(out);
}

TEST(Industry, ThePenDrawsShapesFromOutside) {
    // the volume inside the faces is positive when they look outwards, and as large as it should be
    const auto volume = [](const std::function<void(Pen&)>& draw) {
        obj::Mesh m;
        Pen p(m, {0, 0}, 0, 30);
        draw(p);
        double v = 0;
        for (const auto& [mat, q] : m.parts())
            for (size_t i = 0; i + 2 < q.idx.size(); i += 3) {
                const obj::V3 &a = q.pos[q.idx[i]], &b = q.pos[q.idx[i + 1]], &c = q.pos[q.idx[i + 2]], n = obj::cross(b, c);
                v += (a[0] * n[0] + a[1] * n[1] + a[2] * n[2]) / 6;
            }
        return v;
    };
    const obj::Rgb c{1, 1, 1};
    EXPECT_NEAR(volume([&](Pen& p) { p.box("steel", 1, 2, 3, 2, 3, 4, c); }), 24, 1e-6);
    EXPECT_NEAR(volume([&](Pen& p) { p.bar("steel", {1, 2, 3}, {5, 2, 3}, 2, 1, c); }), 8, 1e-6);
    EXPECT_NEAR(volume([&](Pen& p) { p.bar("steel", {1, 2, 3}, {1, 2, 7}, 2, 1, c, {0, 1, 0}); }), 8, 1e-6);
    EXPECT_NEAR(volume([&](Pen& p) { p.wheel("steel", {0, 0, 1}, {2, 0, 1}, 1, c, 64); }), 2 * 3.1416, 0.02);
    EXPECT_NEAR(volume([&](Pen& p) { p.revolve("steel", {1, 1, 1}, {0, 1, 0}, {{0, 0}, {0, 1}, {2, 1}, {2, 0}}, c, 64); }), 2 * 3.1416, 0.02);
    EXPECT_NEAR(volume([&](Pen& p) { p.vessel("steel", {0, 0, 0}, {0, 6, 0}, 1, c, 48); }), 3.1416 * 6, 2.0);
    EXPECT_NEAR(volume([&](Pen& p) { p.lathe("steel", 1, 1, {{0, 0}, {1, 0}, {1, 2}, {0, 2}}, c, 64); }), 2 * 3.1416, 0.02);
    EXPECT_GT(volume([&](Pen& p) { p.rod("steel", {1, 1, 1}, {1, 1, 9}, 0.5, c, 12); }), 0);
    // the shapes of the other layers (obj::Mesh); those without ends lie about the origin here
    EXPECT_NEAR(volume([&](Pen& p) { p.m.box("steel", {0, 0, 0}, {0.6, 0.8}, 2, 1, 3, c, true); }), 24, 1e-6);
    EXPECT_NEAR(volume([&](Pen& p) { p.m.column("steel", {0, 0, 0}, {0, 0, 3}, 1, 1, c, 64); }), 3 * 3.1416, 0.03);
    EXPECT_GT(volume([&](Pen& p) { p.m.beam("steel", {-2, 0, 0}, {2, 0, 0}, 0.5, 0.5, c); }), 0);
    EXPECT_GT(volume([&](Pen& p) { p.m.tube("steel", {{0, -2, 0}, {0, 2, 0}}, 0.5, c, 8); }), 0);
}
