#include <gtest/gtest.h>

#include <map>

#include "lights.hpp"
#include "street_lighting.hpp"

using namespace st;
using namespace st::lights;

TEST(Lights, MaterialExtras) {
    Light l{"light_papi_1", kWhite, 8.0, "airport/SVQ/09-27/papi", {10, 8}, kRed};
    l.intensity = 4.0;
    const json m = material(l, 0.5);
    EXPECT_EQ(m["extras"]["light"], true);
    EXPECT_EQ(m["extras"]["light_group"], "airport/SVQ/09-27/papi");
    EXPECT_EQ(m["extras"]["light_beam"], json::array({10.0, 8.0}));
    EXPECT_EQ(m["extras"]["light_below"].size(), 3u);
    EXPECT_EQ(m["extras"]["light_intensity"], 4.0);
    EXPECT_FALSE(m["extras"].contains("light_flash"));
    EXPECT_FALSE(m["extras"].contains("light_hours"));
    EXPECT_EQ(m["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"], 4.0);
    // an ordinary lamp says nothing more than that it is one
    EXPECT_EQ(material(Light{})["extras"].size(), 2u);
}

TEST(Lights, WhatIsLit) {
    EXPECT_EQ(minLitHeight(0), 30);
    EXPECT_EQ(minLitHeight(4000), 30);
    EXPECT_NEAR(minLitHeight(4600), 60, 1e-9);
    EXPECT_EQ(minLitHeight(1e9), 100);
    EXPECT_NEAR(minLitHeight(1060, 1060, 100), 20, 1e-9);   // under the approach
    EXPECT_EQ(minLitHeight(1560, 1560, 900), 30);           // beside it
    EXPECT_NEAR(minLitHeight(290, 0, 290), 20, 1e-9);       // beside the runway
    EXPECT_EQ(minLitHeight(100, 0, 100), 10);
}

TEST(Lights, WarningLampsByHeight) {
    auto on = [](double z) { return std::vector<std::array<double, 3>>{{0, 0, z}}; };
    std::vector<Lamp> low, mid, high, day;
    warningLamps(low, "mast", 40, false, on);
    ASSERT_EQ(low.size(), 1u);
    EXPECT_EQ(low[0].light.flash[0], 0);  // steady
    warningLamps(mid, "mast", 90, false, on);
    ASSERT_EQ(mid.size(), 2u);
    EXPECT_GT(mid[0].light.flash[0], 0);  // the top flashes, 20 to 60 times a minute
    EXPECT_GE(60 / mid[0].light.flash[0], 20);
    EXPECT_LE(60 / mid[0].light.flash[0], 60);
    EXPECT_EQ(mid[1].p[2], 45);
    EXPECT_EQ(mid[1].light.flash[0], 0);
    warningLamps(high, "mast", 210, false, on);
    double below = 0;
    for (double z : warningLevels(210)) { EXPECT_LE(z - below, 52.0); below = z; }
    EXPECT_LE(210 - below, 52.0);
    for (const Lamp& l : high) EXPECT_EQ(l.light.hours, "night");
    warningLamps(day, "wind_turbine", 90, true, on);
    EXPECT_EQ(day.size(), 3u);
    EXPECT_EQ(day[1].light.hours, "day");
}

// A street of a town 300 m long with houses on both sides, 9 m apart, and a road through fields.
namespace {
struct Town {
    lighting::Walls walls;
    std::vector<lighting::Street> streets;
    lighting::Around around;
    explicit Town(double houses = 9.0, double width = 6.0) {
        for (const double side : {1.0, -1.0})
            for (int k = 0; k < 15; ++k) {
                const double a = side * houses / 2, b = side * (houses / 2 + 10);
                walls.add({{{k * 20.0, a}, {k * 20.0 + 19.9, a}, {k * 20.0 + 19.9, b}, {k * 20.0, b}}});
            }
        streets.push_back({"w1", "Calle Mayor", "residential", "", {{0, 0}, {300, 0}}, width});
        streets.push_back({"w2", "", "residential", "", {{0, 900}, {300, 900}}, 6});
        around.walls = &walls;
    }
};
}  // namespace

TEST(StreetLighting, RowsAlongTheStreetsOfTowns) {
    const Town t;
    const auto posts = lighting::place(t.streets, t.around);
    ASSERT_EQ(posts.size(), 12u);  // every 25 m; none in the fields
    int right = 0;
    for (size_t i = 0; i < posts.size(); ++i) {
        EXPECT_EQ(posts[i].street, 0u);
        EXPECT_GT(std::abs(posts[i].foot[1]), 3.0);  // beside the road
        EXPECT_FALSE(t.walls.inside(posts[i].foot));
        EXPECT_LT(posts[i].front[1] * posts[i].foot[1], 0);  // looks at it
        right += posts[i].foot[1] < 0;
    }
    EXPECT_EQ(right, 6);  // on either side in turn
}

TEST(StreetLighting, NarrowStreetsHaveLanternsOnTheWalls) {
    const Town t(4.4, 3.6);
    const auto posts = lighting::place(t.streets, t.around);
    ASSERT_FALSE(posts.empty());
    for (const auto& p : posts) {
        EXPECT_EQ(p.mount, lighting::Mount::Wall);
        EXPECT_NEAR(std::abs(p.foot[1]), 2.2, 0.11);
    }
}

TEST(StreetLighting, KeepsAwayFromWhatIsThere) {
    Town t;
    for (int x = 0; x <= 300; x += 20) t.around.lamps.push_back({double(x), 3.5});
    EXPECT_TRUE(lighting::place(t.streets, t.around).empty());  // mapped lamps
    Town trees;
    for (int x = 0; x <= 300; x += 5) trees.around.things.push_back({double(x), 3.45});
    for (const auto& p : lighting::place(trees.streets, trees.around))
        for (const auto& q : trees.around.things) EXPECT_GE(std::hypot(p.foot[0] - q[0], p.foot[1] - q[1]), 1.2);
    Town railed(30.0, 8.0);  // a big road with a guard rail: the lamps stand behind it
    for (auto& s : railed.streets) s.highway = "primary";
    const size_t free = lighting::place(railed.streets, railed.around).size();
    for (const double side : {-1.0, 1.0}) railed.around.fences.push_back({{0, side * (railed.streets[0].width / 2 + 0.6)}, {300, side * (railed.streets[0].width / 2 + 0.6)}});
    const auto behind = lighting::place(railed.streets, railed.around);
    EXPECT_EQ(behind.size(), free);
    for (const auto& p : behind) EXPECT_GE(std::abs(p.foot[1]), railed.streets[0].width / 2 + 1.0);
    Town crossed;  // a wide road across: no post on it
    crossed.streets.push_back({"w3", "", "track", "", {{150, -50}, {150, 50}}, 60});
    for (const auto& p : lighting::place(crossed.streets, crossed.around)) EXPECT_GT(std::abs(p.foot[0] - 150), 30);
}

TEST(StreetLighting, OneColourForAStreetAndHeightInTheIntensity) {
    EXPECT_EQ(lighting::colourOf("Calle Mayor", "residential"), lighting::colourOf("Calle Mayor", "residential"));
    std::map<Colour, int> seen;
    for (int i = 0; i < 300; ++i) ++seen[lighting::colourOf("street " + std::to_string(i), "residential")];
    EXPECT_EQ(seen.size(), 3u);
    for (const auto& [c, n] : seen) EXPECT_GT(n, 20);
    const Light l = lighting::lamp(lighting::kWarm, 9.9);
    EXPECT_NEAR(8 * std::sqrt(l.intensity / 9), 10, 1e-9);
    EXPECT_EQ(l.group, "city/street_lamps");
}
