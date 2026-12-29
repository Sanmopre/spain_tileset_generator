#include <cmath>

#include <gtest/gtest.h>

#include "crops.hpp"

using namespace st;

TEST(CropGround, KeepsOtherTreesAwayFromTheCrop) {
    CropGround g;
    EXPECT_TRUE(g.empty());
    EXPECT_FALSE(g.covers(353000, 4162000));
    g.add(353000, 4162000, 3.5);
    for (double a = 0; a < 6.28; a += 0.3) EXPECT_TRUE(g.covers(353000 + 3.4 * std::cos(a), 4162000 + 3.4 * std::sin(a))) << a;
    EXPECT_FALSE(g.covers(353009, 4162000));
    EXPECT_FALSE(g.covers(353000, 4161990));
}

TEST(CropGround, WorksWestAndSouthOfTheOrigin) {
    CropGround g;
    g.add(-10, -10, 0);
    EXPECT_TRUE(g.covers(-10, -10));
    EXPECT_FALSE(g.covers(10, -10));
    EXPECT_FALSE(g.covers(-10, 10));
}
