#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

#include "building_details.hpp"
#include "building_profiles.hpp"
#include "mask.hpp"
#include "commands.hpp"
#include "district.hpp"
#include "geo.hpp"
#include "invented.hpp"

using namespace st;
using bdetail::Obb;
using bdetail::Pt;
using bdetail::Ring;

namespace {

BuildingProfile metropolis() {
    BuildingProfile p;
    p.name = "metropolis";
    LevelRule small;
    small.types = {"*"};
    small.maxArea = 40;
    small.lo = small.hi = 1;
    LevelRule house;
    house.types = {"yes"};
    house.maxArea = 200;
    house.detached = 1;
    house.lo = 2;
    house.hi = 3;
    LevelRule flats;
    flats.types = {"yes", "apartments"};
    flats.lo = 5;
    flats.hi = 8;
    p.levels = {small, house, flats};
    p.details.enabled = true;
    p.details.types = {"*"};
    p.details.balconyTypes = {"*"};
    p.details.shopTypes = {"*"};
    return p;
}

Ring rect(double x0, double y0, double x1, double y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }

}  // namespace

TEST(BuildingProfiles, DefaultLevelsFollowTheRules) {
    const BuildingProfile p = metropolis();
    for (uint64_t cell = 0; cell < 50; ++cell)
        for (uint64_t own = 0; own < 12; ++own) {
            const int flats = defaultLevels(p, "apartments", 400, false, cell, own);
            EXPECT_GE(flats, 5);
            EXPECT_LE(flats, 8);
            const int house = defaultLevels(p, "yes", 150, true, cell, own);  // small and free-standing
            EXPECT_GE(house, 2);
            EXPECT_LE(house, 3);
        }
    EXPECT_GE(defaultLevels(p, "yes", 150, false, 3, 3), 5);  // small, but in a block
    EXPECT_EQ(defaultLevels(p, "kiosk", 20, false, 0, 0), 1);
    EXPECT_EQ(defaultLevels(p, "church", 400, false, 0, 0), 0);  // no rule: the caller's default
    // the same cell gives the same floors, give or take one
    for (uint64_t own = 0; own < 12; ++own)
        EXPECT_LE(std::abs(defaultLevels(p, "yes", 400, false, 9, own) - defaultLevels(p, "yes", 400, false, 9, 2)), 1);
}

TEST(BuildingProfiles, LoadFile) {
    const auto path = std::filesystem::temp_directory_path() / "tiler_test_profiles.json";
    std::ofstream(path) << R"({"default_profile": "town", "profiles": {
        "town": {},
        "metropolis": {"default_levels": [{"types": ["*"], "max_area_m2": 40, "levels": [1, 1]},
                                          {"types": ["yes"], "detached": false, "levels": [5, 8]}],
                       "details": {"types": ["yes"], "balcony_share": 0.5, "parapet_m": 1.2}}}})";
    const BuildingProfiles p = BuildingProfiles::load(path);
    std::filesystem::remove(path);
    ASSERT_EQ(p.size(), 2u);
    EXPECT_EQ(p[p.fallback].name, "town");
    const BuildingProfile& m = p[p.index("metropolis")];
    ASSERT_EQ(m.levels.size(), 2u);
    EXPECT_EQ(m.levels[1].detached, 0);
    EXPECT_EQ(m.levels[1].lo, 5);
    EXPECT_TRUE(m.details.enabled);
    EXPECT_DOUBLE_EQ(m.details.balconyShare, 0.5);
    EXPECT_DOUBLE_EQ(m.details.parapetM, 1.2);
    EXPECT_FALSE(p[p.index("town")].details.enabled);
    EXPECT_THROW(p.index("suburb"), std::runtime_error);
}

TEST(BuildingProfiles, LaterZonesWin) {
    ZoneMap z;
    MultiPolygon big, small;
    big.polys.push_back({{{{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}}});
    small.polys.push_back({{{{4, 4}, {6, 4}, {6, 6}, {4, 6}, {4, 4}}}});
    z.add(big, 1, "city");
    z.add(small, 2, "park");
    EXPECT_EQ(z.profileAt(1, 1, 0), 1);
    EXPECT_EQ(z.profileAt(5, 5, 0), 2);
    EXPECT_EQ(z.profileAt(20, 5, 0), 0);
}

// The vectors come from scripts/style_map.py of blender_procedural_generation: both give a building the same zone.
TEST(BuildingProfiles, TransitionsAsInTheGenerator) {
    std::ifstream f(std::filesystem::path(ATLAS_TESTS_DIR) / "style_map_vectors.json");
    ASSERT_TRUE(f.good());
    const auto v = nlohmann::json::parse(f);
    for (auto& h : v["hashes"]) EXPECT_EQ(styleHash(h[0].get<std::string>(), h[1].get<uint32_t>()), h[2].get<uint32_t>());
    ZoneMap z;
    const auto& d = v["zones"]["style_defaults"];
    for (auto& ft : v["zones"]["features"]) {
        const auto& p = ft["properties"];
        if (p.contains("style"))
            z.add(parseGeoJsonGeometry(ft["geometry"]), 1, "", p.value("transition_m", d["transition_m"].get<double>()), p.value("mix", d["mix"].get<double>()));
    }
    for (auto& q : v["picks"]) EXPECT_EQ(z.zoneOf(q[0].get<std::string>(), q[1].get<double>(), q[2].get<double>()), q[3].get<int>()) << q[0];
}

TEST(BuildingProfiles, StyleZonesUseTheProfileOfTheStyle) {
    const auto dir = std::filesystem::temp_directory_path();
    std::ofstream(dir / "style_profiles.json") << R"({"default_profile": "town", "styles": {"business": "city"}, "profiles": {"town": {}, "city": {}}})";
    std::ofstream(dir / "style_zones.geojson") << R"({"type": "FeatureCollection", "features": [{"type": "Feature", "properties": {"style": "business", "transition_m": 0},
        "geometry": {"type": "Polygon", "coordinates": [[[0, 0], [1, 0], [1, 1], [0, 1], [0, 0]]]}}]})";
    const auto p = BuildingProfiles::load(dir / "style_profiles.json");
    ZoneMap z;
    z.load(dir / "style_zones.geojson", p);
    EXPECT_EQ(z.profileOf("a", 0.5, 0.5, p.fallback), p.index("city"));
    EXPECT_EQ(z.profileOf("a", 2, 0.5, p.fallback), p.index("town"));
}

TEST(BuildingProfiles, SharedOutline) {
    FootprintIndex idx;
    const std::vector<Ring> a{rect(0, 0, 10, 10)}, b{rect(10, 0, 20, 10)}, c{rect(50, 0, 60, 10)};
    idx.add(0, a);
    idx.add(1, b);
    idx.add(2, c);
    EXPECT_EQ(idx.at({5, 5}), 0);
    EXPECT_EQ(idx.at({5, 5}, 0), -1);
    EXPECT_NEAR(sharedOutline(idx, 0, {a}), 0.25, 1e-9);  // the east wall
    EXPECT_NEAR(sharedOutline(idx, 2, {c}), 0.0, 1e-9);
}

TEST(BuildingDetails, MiddleOfASmallFootprintFarFromTheOrigin) {
    bdetail::Ring silo;  // the footprint of a silo, in map coordinates
    for (int i = 0; i <= 24; ++i) silo.push_back({856202.36 + 0.9 * std::cos(i * 0.2617993878), 4558718.91 + 0.9 * std::sin(i * 0.2617993878)});
    const auto c = bdetail::centroidOf({&silo});
    EXPECT_NEAR(c[0], 856202.36, 1e-3);
    EXPECT_NEAR(c[1], 4558718.91, 1e-3);
}

TEST(BuildingDetails, Fits) {
    // L shape: 20 x 20 with the north-east 10 x 10 quarter missing
    const std::vector<Ring> l{{{0, 0}, {20, 0}, {20, 10}, {10, 10}, {10, 20}, {0, 20}}};
    EXPECT_TRUE(bdetail::fits(l, Obb{{5, 5}, {1, 0}, 2, 2}, 1.0));
    EXPECT_FALSE(bdetail::fits(l, Obb{{15, 15}, {1, 0}, 2, 2}, 1.0));  // in the notch
    EXPECT_FALSE(bdetail::fits(l, Obb{{10, 10}, {1, 0}, 2, 2}, 0.5));  // across the inner corner
    EXPECT_FALSE(bdetail::fits(l, Obb{{1.2, 5}, {1, 0}, 1, 1}, 0.5));  // too close to the west wall
}

TEST(BuildingDetails, ObbOverlap) {
    EXPECT_TRUE(bdetail::obbOverlap({{0, 0}, {1, 0}, 2, 1}, {{3, 0}, {1, 0}, 1.5, 1}));
    EXPECT_FALSE(bdetail::obbOverlap({{0, 0}, {1, 0}, 2, 1}, {{4, 0}, {1, 0}, 1.5, 1}));
    const double s = std::sqrt(0.5);
    EXPECT_FALSE(bdetail::obbOverlap({{0, 0}, {1, 0}, 1, 1}, {{2.5, 2.5}, {s, s}, 1, 1}));
}

TEST(BuildingDetails, PartsStayOffPartyWalls) {
    // 24 x 12 m block, 6 floors (eave 18 m), with a neighbour against its east wall (x = 24)
    bdetail::Request r;
    r.rings = {rect(0, 0, 24, 12)};
    r.ground = 0;
    r.eave = 18;
    r.floorM = 3;
    r.bayM = 4;
    r.balconies = r.shops = true;
    r.open = [](Pt p) { return !(p[0] > 24 && p[0] < 40 && p[1] > -5 && p[1] < 17); };
    DetailParams p;
    p.enabled = true;
    p.balconyShare = p.shopShare = p.entranceShare = p.clutterShare = p.antennaShare = p.housingShare = 1.0;
    p.facadeAcShare = 0.3;
    size_t total = 0;
    for (uint64_t seed = 0; seed < 20; ++seed) {
        r.seed = seed;
        bdetail::Parts close, roof;
        bdetail::closeParts(r, p, close);
        bdetail::roofParts(r, p, roof);
        total += close.solid.triangles() + close.thin.triangles();
        for (const bdetail::Mesh* m : {&close.solid, &close.thin, &roof.solid, &roof.thin})
            for (size_t i = 0; i < m->pos.size(); i += 3) {
                EXPECT_LE(m->pos[i], 24.0 + 1e-6) << "seed " << seed;  // nothing in front of the party wall
                EXPECT_GE(m->pos[i + 2], -0.5);                        // nothing far below the ground floor
                EXPECT_LE(m->pos[i + 2], 18 + bdetail::kMaxRise + 1e-6);
            }
        // the rooftop parts stand on the roof, inside the footprint
        for (const bdetail::Mesh* m : {&roof.solid, &roof.thin})
            for (size_t i = 0; i < m->pos.size(); i += 3) {
                EXPECT_GE(m->pos[i + 2], 18 - 0.4 - 1e-6);
                EXPECT_GE(m->pos[i + 1], -0.3 - 1e-6);  // cornices stand 0.3 m out at most
            }
    }
    EXPECT_GT(total, 0u);  // balconies, shopfronts and an entrance on the open walls
}

TEST(BuildingDetails, ShopsShowRoomsAndShine) {
    bdetail::Request r;
    r.rings = {{{0, 0}, {24, 0}, {24, 12}, {0, 12}}};
    r.eave = 18;
    r.shops = r.shopPictures = true;
    DetailParams p;
    p.enabled = true;
    p.shopShare = 1.0;
    size_t lights = 0;
    for (uint64_t seed = 0; seed < 20; ++seed) {
        r.seed = seed;
        bdetail::Parts parts;
        bdetail::closeParts(r, p, parts);
        for (const bdetail::Mesh& m : parts.shops) {
            ASSERT_EQ(m.uv.size() / 2, m.pos.size() / 3);
            for (float c : m.uv) { EXPECT_GE(c, 0.f); EXPECT_LE(c, 1.f); }
        }
        for (const bdetail::ShopLight& l : parts.shopLights) {
            EXPECT_GE(l.kind, 0);
            EXPECT_LT(l.kind, 8);
            EXPECT_FALSE(inRings(r.rings, l.at[0], l.at[1]));  // in the street
            EXPECT_NEAR(l.at[2], 2.6, 1e-9);
        }
        lights += parts.shopLights.size();
    }
    EXPECT_GT(lights, 40u);
    r.shopPictures = false;  // without the pictures: glass, as before
    bdetail::Parts plain;
    bdetail::closeParts(r, p, plain);
    EXPECT_TRUE(plain.shopLights.empty());
}

TEST(BuildingDetails, SimplifyRingKeepsCornersDropsNoise) {
    using st::bdetail::Ring;
    // An L of 40 x 40 m with a 20 x 20 m notch, its edges jittered by 0.5 m and closed with a repeated point.
    Ring l = {{0, 0}, {20, 0.4}, {40, 0}, {39.6, 10}, {40, 20}, {20, 20}, {20.5, 30}, {20, 40}, {10, 39.5}, {0, 40}, {0.3, 20}, {0, 0}};
    const Ring s = st::bdetail::simplifyRing(l, 1.0);
    ASSERT_EQ(s.size(), 6u);  // the six corners
    EXPECT_NEAR(std::abs(st::ringArea(s)), 1200.0, 1e-9);
    EXPECT_EQ(st::bdetail::simplifyRing(l, 0.1).size(), 11u);  // nothing within 0.1 m: all points stay
    EXPECT_TRUE(st::bdetail::simplifyRing({{0, 0}, {10, 0}, {20, 0.1}}, 1.0).empty());  // collapses to a line
}

// Houses, sheds, halls and churches: the parts keep off party walls and near the walls, and every face looks where its normal does.
TEST(BuildingDetails, TrimOfEveryKind) {
    bdetail::Request r;
    r.rings = {rect(0, 0, 24, 14)};
    r.ground = 0;
    r.eave = 9;
    r.floorM = 3;
    r.bayM = 4;
    r.overhang = 0.42;
    r.drop = 0.2;
    r.roof = [](Pt p) { return std::max(0.0, 0.5 * std::min(p[1], 14 - p[1])); };
    r.open = [](Pt p) { return !(p[0] > 24 && p[0] < 40 && p[1] > -5 && p[1] < 19); };
    for (const auto kind : {bdetail::Trim::House, bdetail::Trim::Shed, bdetail::Trim::Hall, bdetail::Trim::Church})
        for (uint64_t seed = 0; seed < 30; ++seed) {
            r.seed = seed;
            bdetail::Parts parts;
            bdetail::trimParts(r, kind, parts);
            EXPECT_GT(parts.solid.triangles(), 20u);
            EXPECT_LT(parts.solid.triangles() + parts.thin.triangles(), 2500u);
            for (const bdetail::Mesh* m : {&parts.solid, &parts.thin})
                for (size_t i = 0; i < m->pos.size(); i += 3) {
                    EXPECT_LE(m->pos[i], 24 + 1e-6) << "kind " << int(kind) << " seed " << seed;
                    EXPECT_GE(m->pos[i], -1.3);
                    EXPECT_GE(m->pos[i + 1], -1.3);
                    EXPECT_LE(m->pos[i + 1], 15.3);
                    EXPECT_LE(m->pos[i + 2], 9 + 3.5 + bdetail::kMaxRise);
                }
            const bdetail::Mesh& m = parts.solid;
            for (size_t i = 0; i + 2 < m.idx.size(); i += 3) {
                double p[3][3];
                for (int k = 0; k < 3; ++k)
                    for (int c = 0; c < 3; ++c) p[k][c] = m.pos[3 * m.idx[i + k] + c];
                const double u[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, v[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
                const double n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                const float* q = &m.nrm[3 * m.idx[i]];
                EXPECT_GT(n[0] * q[0] + n[1] * q[1] + n[2] * q[2], 0) << "kind " << int(kind) << " seed " << seed;
            }
        }
}

TEST(BuildingDetails, ABellTowerOpensOnlyUnderItsRoof) {
    bdetail::Request r;
    r.rings = {rect(0, 0, 6, 6)};
    r.ground = 100;
    r.eave = 130;
    r.roof = [](Pt p) { return std::max(0.0, std::min({p[0], 6 - p[0], p[1], 6 - p[1]})); };
    r.open = [](Pt) { return true; };
    bdetail::Parts parts;
    bdetail::trimParts(r, bdetail::Trim::Tower, parts);
    EXPECT_GT(parts.solid.triangles(), 200u);
    size_t dark = 0;
    const bdetail::Mesh& m = parts.solid;
    for (size_t i = 0; i < m.pos.size(); i += 3) {
        EXPECT_GE(m.pos[i + 2], 103);
        EXPECT_LE(m.pos[i + 2], 130);
        if (m.col[i] < 0.03f) {  // the openings
            ++dark;
            EXPECT_GT(m.pos[i + 2], 124);
        }
    }
    EXPECT_GE(dark, 4 * 2 * 4u);  // two on each side
}

// A building whose roof the workspace drew: two slopes and two gables, 8 m walls and 3 m of roof.
TEST(Buildings, RoofsAreDrawnAsTheWorkspaceHasThem) {
    using namespace st::invented;
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_roofs", out = fs::temp_directory_path() / "tiler_test_roofs_out";
    makeWorkspace(ws, out);
    auto face = [](std::vector<std::array<double, 3>> q) {
        q.push_back(q[0]);
        std::string s = "POLYGON Z((";
        for (size_t i = 0; i < q.size(); ++i) s += (i ? "," : "") + std::to_string(X0 + 100 + q[i][0]) + " " + std::to_string(Y0 + 500 + q[i][1]) + " " + std::to_string(q[i][2]);
        return s + "))";
    };
    const fs::path database = st::Workspace::load(ws).db();
    GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(database.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    addLayer(db, "osm_buildings", {{{{"osm_id", "way/1"}, {"building", "house"}, {"height", "11"}, {"area_m2", "240"}, {"ground_min", "3"}, {"ground_max", "3"}, {"ground_mean", "3"},
                                     {"roof_eave", "8"}, {"roof_rise", "3"}, {"roof_kind", "clay_tile"}, {"roof_rgb", "#a06040"}}, "POLYGON" + box(100, 500, 120, 512)}});
    auto slope = [&](const char* rgb, const std::string& g) { return std::pair<std::map<std::string, std::string>, std::string>{{{"osm_id", "way/1"}, {"part", "0"}, {"role", "slope"}, {"kind", "clay_tile"}, {"rgb", rgb}}, g}; };
    auto gable = [&](const std::string& g) { return std::pair<std::map<std::string, std::string>, std::string>{{{"osm_id", "way/1"}, {"part", "0"}, {"role", "gable"}}, g}; };
    addLayer(db, "roof_faces", {slope("#a06040", face({{0, 0, 0}, {20, 0, 0}, {20, 6, 3}, {0, 6, 3}})), slope("#905030", face({{0, 6, 3}, {20, 6, 3}, {20, 12, 0}, {0, 12, 0}})),
                                gable(face({{20, 0, 0}, {20, 12, 0}, {20, 6, 3}})), gable(face({{0, 12, 0}, {0, 0, 0}, {0, 6, 3}}))});
    GDALClose(db);

    st::BuildingsOptions o;
    o.ws = ws;
    o.out = out;
    o.textures = fs::path(ASSETS_DIR) / "textures";
    o.threads = 1;
    ASSERT_EQ(st::runBuildings(o), 0);

    double roofArea = 0, top = -1e9, low = 1e9;
    for (auto& e : fs::recursive_directory_iterator(out)) {
        if (e.path().extension() != ".glb") continue;
        const st::GlbFile g = st::GlbFile::read(e.path());
        for (const json& node : g.doc["nodes"]) {
            if (!node.contains("mesh")) continue;
            const auto t = node["translation"].get<std::array<double, 3>>();
            for (const json& p : g.doc["meshes"][node["mesh"].get<int>()]["primitives"]) {
                if (g.doc["materials"][p["material"].get<int>()].value("name", "").rfind("roof_photo_clay_tile", 0)) continue;
                const auto pos = g.floats(p["attributes"]["POSITION"], 3);
                const auto idx = g.indices(p["indices"]);
                const auto up = st::toYUp(st::normalize(st::geodeticToEcef(9.0015, 50.005, 0)));
                for (size_t i = 0; i + 2 < idx.size(); i += 3) {
                    st::Vec3 q[3];
                    for (int k = 0; k < 3; ++k) {
                        for (int c = 0; c < 3; ++c) q[k][c] = pos[3 * idx[i + k] + c] + t[c];
                        const double h = st::ecefToGeodetic({q[k][0], -q[k][2], q[k][1]})[2];
                        top = std::max(top, h);
                        low = std::min(low, h);
                    }
                    const st::Vec3 n = st::cross(q[1] - q[0], q[2] - q[0]);
                    EXPECT_GT(st::dot(n, up), 0);  // they look upwards
                    roofArea += st::dot(n, up) / 2;
                }
            }
        }
    }
    EXPECT_NEAR(top, 3 + 8 + 3, 0.05);
    EXPECT_NEAR(low, 3 + 8, 0.05);
    EXPECT_NEAR(roofArea, 240, 2);  // seen from above it covers the building once
    EXPECT_NE(glbText(out).find("complex"), std::string::npos);
    fs::remove_all(ws);
    fs::remove_all(out);
}

// A stone bridge that the map lists with the buildings: a deck at 12 m over ground at 0 m, on arches that one can look through.
TEST(Structures, AStoneBridgeHasArches) {
    using namespace st::invented;
    GDALAllRegister();
    const fs::path ws = fs::temp_directory_path() / "tiler_test_arches", out = fs::temp_directory_path() / "tiler_test_arches_out";
    makeWorkspace(ws, out);
    GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(st::Workspace::load(ws).db().string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    addLayer(db, "bridges", {{{{"osm_id", "way/7"}, {"name", "Puente"}, {"width", "9"}, {"material", "stone"}, {"deck", "12.0 12.0 12.0"}}, line(450, 200, 570, 200)}});
    GDALClose(db);
    st::ObjectLayerOptions o;
    o.ws = ws;
    o.out = out;
    o.textures = fs::path(ASSETS_DIR) / "textures";
    o.threads = 1;
    ASSERT_EQ(st::runStructures(o), 0);

    double top = -1e9;
    size_t downwards = 0, wrong = 0, all = 0;
    const auto up = st::toYUp(st::normalize(st::geodeticToEcef(9.007, 50.0015, 0)));
    for (auto& e : fs::recursive_directory_iterator(out)) {
        if (e.path().extension() != ".glb") continue;
        const st::GlbFile g = st::GlbFile::read(e.path());
        for (const json& node : g.doc["nodes"]) {
            if (!node.contains("mesh")) continue;
            const auto t = node["translation"].get<std::array<double, 3>>();
            for (const json& p : g.doc["meshes"][node["mesh"].get<int>()]["primitives"]) {
                const auto pos = g.floats(p["attributes"]["POSITION"], 3), nrm = g.floats(p["attributes"]["NORMAL"], 3);
                const auto idx = g.indices(p["indices"]);
                for (size_t i = 0; i + 2 < idx.size(); i += 3, ++all) {
                    st::Vec3 q[3], n{};
                    for (int k = 0; k < 3; ++k)
                        for (int c = 0; c < 3; ++c) q[k][c] = pos[3 * idx[i + k] + c] + t[c], n[c] += nrm[3 * idx[i + k] + c];
                    top = std::max(top, st::ecefToGeodetic({q[0][0], -q[0][2], q[0][1]})[2]);
                    const st::Vec3 f = st::cross(q[1] - q[0], q[2] - q[0]);
                    if (st::dot(f, n) <= 0) ++wrong;
                    if (st::dot(st::normalize(f), up) < -0.5) ++downwards;
                }
            }
        }
    }
    EXPECT_GT(all, 500u);
    EXPECT_EQ(wrong, 0u);         // every face looks the way its normals say
    EXPECT_GT(downwards, 30u);    // the vaults
    EXPECT_NEAR(top, 13.27, 0.1);  // the parapet
}
