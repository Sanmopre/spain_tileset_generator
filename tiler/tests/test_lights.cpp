#include <gtest/gtest.h>

#include "lights.hpp"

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
