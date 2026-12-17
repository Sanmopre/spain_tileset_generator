#include <gtest/gtest.h>

#include "power_layout.hpp"

using namespace st::power;

TEST(Power, Classify) {
    EXPECT_EQ(classify({"line", 400000}), Class::HV);
    EXPECT_EQ(classify({"line", 66000}), Class::MV);
    EXPECT_EQ(classify({"minor_line", 15000}), Class::Dist);
    EXPECT_EQ(classify({"minor_line", 400}), Class::LV);
    EXPECT_EQ(classify({"line"}), Class::MV);
    EXPECT_EQ(classify({"minor_line"}), Class::Dist);
    EXPECT_EQ(circuitsOf({"line", 220000, 6}, Class::HV), 2);
    EXPECT_EQ(circuitsOf({"line", 220000, 3}, Class::HV), 1);
    EXPECT_EQ(circuitsOf({"line", 15000, 6}, Class::Dist), 1);
}

TEST(Power, Layouts) {
    for (int c : {1, 2}) {
        const Layout L = layout(Class::HV, c, 36);
        EXPECT_EQ(L.wires.size(), size_t(3 * c + 1));
        EXPECT_TRUE(L.wires.back().earth);
        EXPECT_DOUBLE_EQ(L.wires.back().z, 36);
        for (auto& w : L.wires) EXPECT_LE(w.z, 36);
        for (auto& w : L.wires)
            if (!w.earth) EXPECT_LT(w.z, L.bodyTop);
    }
    EXPECT_EQ(layout(Class::Dist, 1, 12).wires.size(), 3u);
    EXPECT_EQ(layout(Class::LV, 1, 8).wires.size(), 1u);
}

TEST(Power, PlanUsesTaggedSupportsAndFillsGaps) {
    // 2 km straight HV line, towers mapped at 0, 400 and 2000 m: a gap of 1600 m gets evenly spaced towers
    std::vector<Pt> line = {{0, 0}, {400, 0}, {1000, 0}, {2000, 0}};
    std::vector<char> tagged = {1, 1, 0, 1};
    auto plan = planSupports(line, tagged, Class::HV);
    ASSERT_GE(plan.size(), 5u);
    EXPECT_EQ(plan.front().vertex, 0);
    EXPECT_EQ(plan.back().vertex, 3);
    for (size_t i = 1; i < plan.size(); ++i) {
        const double d = plan[i].p[0] - plan[i - 1].p[0];
        EXPECT_GT(d, 0);
        EXPECT_LE(d, maxSpan(Class::HV) + 1e-6);
    }
    // across points left of travel (+y for a line going east)
    for (auto& s : plan) EXPECT_NEAR(s.across[1], 1.0, 1e-9);
}

TEST(Power, PlanDropsCrowdedShapePoints) {
    std::vector<Pt> line = {{0, 0}, {5, 1}, {10, 0}, {100, 0}};
    auto plan = planSupports(line, std::vector<char>(4, 0), Class::Dist);
    EXPECT_EQ(plan.size(), 2u);  // 5 m and 10 m vertices are shape points of a 100 m span
}

TEST(Power, BisectorAtBend) {
    std::vector<Pt> line = {{0, 0}, {100, 0}, {100, 100}};
    auto plan = planSupports(line, std::vector<char>(3, 0), Class::Dist);
    ASSERT_EQ(plan.size(), 3u);
    const double r = std::sqrt(0.5);
    EXPECT_NEAR(plan[1].across[0], -r, 1e-9);
    EXPECT_NEAR(plan[1].across[1], r, 1e-9);
}

TEST(Power, Sag) {
    EXPECT_NEAR(sag(Class::HV, 400, 100), 400.0 * 400 / (8 * 1600), 1e-9);
    EXPECT_DOUBLE_EQ(sag(Class::HV, 800, 20), 11.0);  // limited by the 9 m clearance
    EXPECT_DOUBLE_EQ(sag(Class::LV, 40, 2), 0.0);
    EXPECT_DOUBLE_EQ(sagZ(10, 20, 4, 0.5), 15 - 4);
}
