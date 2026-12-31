#include <cmath>

#include <gtest/gtest.h>

#include "landmarks.hpp"

using st::LandmarkFootprints;

namespace {
LandmarkFootprints square() {  // 100 x 100 m with a 20 m hole in the middle
    LandmarkFootprints f;
    f.add({{{0, 0}, {100, 0}, {100, 100}, {0, 100}}, {{40, 40}, {60, 40}, {60, 60}, {40, 60}}});
    return f;
}
}  // namespace

TEST(Landmarks, Covers) {
    const auto f = square();
    EXPECT_TRUE(f.covers({10, 10}));
    EXPECT_FALSE(f.covers({50, 50}));  // the hole
    EXPECT_FALSE(f.covers({150, 50}));
    EXPECT_FALSE(LandmarkFootprints().covers({10, 10}));
}

TEST(Landmarks, LinesAreCutAtFootprints) {
    const auto f = square();
    // through the footprint west to east along y = 20: two pieces, ending within 1 m of the edges
    auto pieces = f.outside({{-50, 20}, {150, 20}});
    ASSERT_EQ(pieces.size(), 2u);
    EXPECT_DOUBLE_EQ(pieces[0].front()[0], -50);
    EXPECT_NEAR(pieces[0].back()[0], 0, 1.0);
    EXPECT_LE(pieces[0].back()[0], 0);
    EXPECT_NEAR(pieces[1].front()[0], 100, 1.0);
    EXPECT_GE(pieces[1].front()[0], 100);
    EXPECT_DOUBLE_EQ(pieces[1].back()[0], 150);
    // entirely outside: unchanged; entirely inside: nothing
    pieces = f.outside({{-50, -10}, {150, -10}, {150, 150}});
    ASSERT_EQ(pieces.size(), 1u);
    EXPECT_EQ(pieces[0].size(), 3u);
    EXPECT_TRUE(f.outside({{10, 10}, {30, 10}}).empty());
}

TEST(LandmarkFootprints, ACrescentWhoseMiddleIsOutsideOfItselfIsCovered) {
    auto crescent = [](double grow) {
        std::vector<std::array<double, 2>> r;
        for (int i = 0; i <= 20; ++i) { const double a = 3.14159 * i / 20; r.push_back({(100 + grow) * std::cos(a), (100 + grow) * std::sin(a)}); }
        for (int i = 20; i >= 0; --i) { const double a = 3.14159 * i / 20; r.push_back({(80 - grow) * std::cos(a), (80 - grow) * std::sin(a) - grow}); }
        return r;
    };
    st::LandmarkFootprints f;
    EXPECT_FALSE(f.coversMost(crescent(0)));
    f.add({crescent(1.5)});
    EXPECT_FALSE(f.covers({0, 57}));
    EXPECT_TRUE(f.coversMost(crescent(0)));
    EXPECT_FALSE(f.coversMost({{-20, 0}, {20, 0}, {20, 40}, {-20, 40}}));
    EXPECT_FALSE(f.coversMost({{95, 5}, {195, 5}, {195, 105}, {95, 105}}));  // a neighbour that touches it
}
