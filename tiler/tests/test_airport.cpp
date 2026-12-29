#include <gtest/gtest.h>

#include <map>

#include "airport_layout.hpp"
#include "airport_lights.hpp"

using namespace st::airport;

TEST(Airport, RunwayRefs) {
    auto r = parseRunwayRef("18R/36L");
    ASSERT_TRUE(r);
    EXPECT_EQ((*r)[0].text(), "18R");
    EXPECT_EQ((*r)[1].text(), "36L");
    EXPECT_DOUBLE_EQ((*r)[0].headingDeg(), 180.0);
    // a single designator gets its reciprocal
    r = parseRunwayRef("09");
    ASSERT_TRUE(r);
    EXPECT_EQ((*r)[1].text(), "27");
    r = parseRunwayRef("14L");
    ASSERT_TRUE(r);
    EXPECT_EQ((*r)[1].text(), "32R");
    EXPECT_FALSE(parseRunwayRef("H1"));
    EXPECT_FALSE(parseRunwayRef("40/22"));
}

TEST(Airport, ThresholdStripes) {
    EXPECT_EQ(thresholdStripes(60), 16);
    EXPECT_EQ(thresholdStripes(45), 12);
    EXPECT_EQ(thresholdStripes(30), 8);
    EXPECT_EQ(thresholdStripes(18), 4);
    // 60 m: 8 stripes a side, equal stripes and spaces, ending 3 m from the edge
    const auto s = thresholdStripeSpans(60);
    ASSERT_EQ(s.size(), 8u);
    const double w = s[0][1] - s[0][0];
    EXPECT_NEAR(s[0][0], w, 1e-9);  // half of the double centre space
    EXPECT_NEAR(s[1][0] - s[0][1], w, 1e-9);
    EXPECT_NEAR(s.back()[1], 27.0, 1e-9);
}

TEST(Airport, TouchdownZone) {
    const auto t = touchdownLayout(3500, 60);
    EXPECT_DOUBLE_EQ(t.aimingStart, 400);
    EXPECT_DOUBLE_EQ(t.aimingLength, 60);
    ASSERT_EQ(t.pairs.size(), 6u);
    for (const auto& p : t.pairs) {  // no pair over or within 50 m of the aiming point
        EXPECT_TRUE(p.start + 22.5 <= t.aimingStart - 50 || p.start >= t.aimingStart + t.aimingLength + 50) << p.start;
    }
    EXPECT_EQ(t.pairs[0].stripes, 3);
    EXPECT_TRUE(touchdownLayout(800, 30).pairs.empty());
}

TEST(Airport, JunctionFillet) {
    // a 23 m taxiway (d2, north) leaving a 60 m runway (d1, east) at right angles
    auto f = junctionFillet({0, 0}, {1, 0}, 30, {0, 1}, 11.5, 35, 1000, 1000);
    ASSERT_TRUE(f);
    EXPECT_NEAR(f->corner[0], 11.5, 1e-9);  // runway edge (y = 30) meets the taxiway's right edge (x = 11.5)
    EXPECT_NEAR(f->corner[1], 30, 1e-9);
    EXPECT_NEAR(f->radius, 35, 1e-9);
    EXPECT_NEAR(f->arc.front()[0], 46.5, 1e-9);  // tangent on the runway edge
    EXPECT_NEAR(f->arc.front()[1], 30, 1e-9);
    EXPECT_NEAR(f->arc.back()[0], 11.5, 1e-9);   // tangent on the taxiway edge
    EXPECT_NEAR(f->arc.back()[1], 65, 1e-9);
    for (const auto& p : f->arc) EXPECT_NEAR(std::hypot(p[0] - f->centre[0], p[1] - f->centre[1]), 35, 1e-9);
    // a short straight stretch shrinks the radius
    f = junctionFillet({0, 0}, {1, 0}, 30, {0, 1}, 11.5, 35, 1000, 50);
    ASSERT_TRUE(f);
    EXPECT_NEAR(f->radius, 20, 1e-9);
    // nearly straight on, or doubling back: no fillet
    EXPECT_FALSE(junctionFillet({0, 0}, {1, 0}, 10, {-1, 0.05}, 10, 35, 1000, 1000));
    EXPECT_FALSE(junctionFillet({0, 0}, {1, 0}, 10, {1, 0.1}, 10, 35, 1000, 1000));
}

TEST(Airport, Glyphs) {
    for (char c : std::string("0123456789LRC-H")) EXPECT_FALSE(glyph(c).empty()) << c;
    EXPECT_TRUE(glyph('?').empty());
    EXPECT_NEAR(headingDiff(355, 5), 10, 1e-9);
    EXPECT_NEAR(headingDiff(180, 0), 180, 1e-9);
}

TEST(Airport, WorkedOutLights) {
    RunwayFrame f{100, 3400, {160, 3400}, 45};
    ASSERT_TRUE(f.instrument());
    std::map<std::string, int> n;
    for (const Lamp& q : runwayLights(f)) {
        ++n[q.kind];
        if (std::string(q.kind) == "rwe") EXPECT_NEAR(std::fabs(q.t), 24, 1e-9);  // off the pavement
        if (std::string(q.kind) != "als") { EXPECT_GE(q.s, 100 - 2); EXPECT_LE(q.s, 3400 + 2); }
        else EXPECT_TRUE(q.s <= 130 || q.s >= 3430);  // before the thresholds, the displaced one too
    }
    EXPECT_EQ(n["rwe"], 2 * 54);
    EXPECT_EQ(n["rwt"], 2 * 16);
    EXPECT_EQ(n["als"], 2 * (30 * 5 + 16));
    EXPECT_EQ(n["tdz"], 2 * 21 * 6);
    // a small runway: edges and thresholds only
    n.clear();
    for (const Lamp& q : runwayLights({0, 900, {0, 900}, 18})) ++n[q.kind];
    EXPECT_EQ(n.size(), 2u);
    EXPECT_DOUBLE_EQ(holdDistance(f), 90);
    EXPECT_DOUBLE_EQ(holdDistance({0, 900, {0, 900}, 18}), 40);
}

TEST(Airport, DirectionSigns) {
    // left turns, then the taxiway one is on, then right turns; the same way is named once
    const auto s = directionSign("A", {{"B", -1.5}, {"C", 1.5}, {"C", 1.2}, {"D", 0.1}});
    ASSERT_EQ(s.size(), 4u);
    EXPECT_EQ(s[0].text, "<C");
    EXPECT_EQ(s[1].text, "^D");
    EXPECT_EQ(s[2].text, "A");
    EXPECT_EQ(s[2].look, 'L');
    EXPECT_EQ(s[3].text, "B>");
    for (const auto& p : s) for (char c : p.text) EXPECT_FALSE(glyph(c).empty()) << c;
    for (char c = 'A'; c <= 'Z'; ++c) EXPECT_FALSE(glyph(c).empty()) << c;
}
