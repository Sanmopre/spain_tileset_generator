// The query layer: simplification, the tree over the triangles, crowns, and the file.
#include <gtest/gtest.h>

#include <cpl_conv.h>
#include <cpl_vsi.h>

#include <cstring>

#include "query.hpp"

using namespace st::query;

namespace {

// A flat square of n x n quads of `size` metres at height z.
std::vector<Triangle> flat(int n, float size, float z, uint8_t surface = 0) {
    std::vector<Triangle> out;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const float a = x * size, b = y * size, c = a + size, d = b + size;
            out.push_back({{{{a, b, z}, {c, b, z}, {c, d, z}}}, surface});
            out.push_back({{{{a, b, z}, {c, d, z}, {a, d, z}}}, surface});
        }
    return out;
}

double area(const std::vector<Triangle>& t) {
    double a = 0;
    for (const Triangle& k : t)
        a += std::abs((k.p[1][0] - k.p[0][0]) * (k.p[2][1] - k.p[0][1]) - (k.p[2][0] - k.p[0][0]) * (k.p[1][1] - k.p[0][1])) / 2;
    return a;
}

}  // namespace

TEST(Query, SimplifyKeepsTheSurface) {
    std::vector<Triangle> t = flat(20, 1.f, 5.f);
    const size_t before = t.size();
    simplify(t, 0.02f);
    EXPECT_LT(t.size(), before / 4);
    EXPECT_NEAR(area(t), 400.0, 0.01);
    for (const Triangle& k : t)
        for (const auto& v : k.p) EXPECT_FLOAT_EQ(v[2], 5.f);
}

TEST(Query, SimplifyKeepsSurfacesAndBuildingsApart) {
    std::vector<Triangle> t = flat(4, 1.f, 0.f, 1), roof = flat(4, 1.f, 9.f, 2);
    for (Triangle& k : roof) k.object = 3;
    t.insert(t.end(), roof.begin(), roof.end());
    simplify(t, 0.02f);
    for (const Triangle& k : t) {
        EXPECT_EQ(k.object, k.surface == 2 ? 3 : 0xFFFF);
        EXPECT_FLOAT_EQ(k.p[0][2], k.surface == 2 ? 9.f : 0.f);
    }
}

TEST(Query, TreeHoldsEveryElementOnceInsideItsParents) {
    std::vector<std::array<uint16_t, 6>> b;
    for (uint32_t i = 0; i < 1000; ++i) {
        const uint16_t x = uint16_t(i * 7919u % 60000u), y = uint16_t(i * 104729u % 60000u), z = uint16_t(i % 100);
        b.push_back({x, y, z, uint16_t(x + 50), uint16_t(y + 50), uint16_t(z + 5)});
    }
    std::vector<uint32_t> order;
    const std::vector<Node> n = buildTree(b, order);
    std::vector<int> seen(b.size(), 0);
    for (const Node& k : n) {
        const uint32_t first = k.link >> 4, count = k.link & 15;
        if (count == 0) {
            for (uint32_t c : {first, first + 1})
                for (int a = 0; a < 3; ++a) {
                    ASSERT_LT(c, n.size());
                    EXPECT_GE(n[c].lo[a], k.lo[a]);
                    EXPECT_LE(n[c].hi[a], k.hi[a]);
                }
            continue;
        }
        for (uint32_t i = first; i < first + count; ++i) {
            ++seen[order[i]];
            for (int a = 0; a < 3; ++a) {
                EXPECT_GE(b[order[i]][a], k.lo[a]);
                EXPECT_LE(b[order[i]][a + 3], k.hi[a]);
            }
        }
    }
    for (int s : seen) EXPECT_EQ(s, 1);
    EXPECT_TRUE(buildTree({}, order).empty());
}

TEST(Query, CrownOfAModel) {
    // trunk 0..2 m, radius 0.2; a cone from 2 to 10 m, radius 3 at its foot
    std::vector<float> cone{0.2f, 0, 0, -0.2f, 0, 0, 0.2f, 1.9f, 0, 3, 2, 0, -3, 2, 0, 0, 2, 3, 0, 10, 0};
    Foliage f = crownOf(cone);
    EXPECT_EQ(f.shape, Foliage::kCone);
    EXPECT_FLOAT_EQ(f.bottom, 2.f);
    EXPECT_FLOAT_EQ(f.top, 10.f);
    EXPECT_FLOAT_EQ(f.radius, 3.f);
    EXPECT_FLOAT_EQ(f.trunk, 0.2f);
    std::vector<float> ball{0.2f, 0, 0, 0, 2, 0, 2, 3, 0, -2, 3, 0, 3, 5, 0, -3, 5, 0, 2, 7, 0, 0, 8, 0};
    f = crownOf(ball);
    EXPECT_EQ(f.shape, Foliage::kEllipsoid);
    EXPECT_FLOAT_EQ(f.bottom, 3.f);
}

TEST(Query, LedgesGo) {
    // a wall 10 m long and high, a balcony of 3 x 1.1 m standing out of it, and a flat roof; turned by 30 degrees
    std::vector<Triangle> t;
    auto quad = [&](std::array<std::array<float, 3>, 4> q) {
        for (auto& p : q) p = {p[0] * 0.866f - p[1] * 0.5f, p[0] * 0.5f + p[1] * 0.866f, p[2]};
        for (auto c : {std::array{0, 1, 2}, std::array{0, 2, 3}}) t.push_back({{q[c[0]], q[c[1]], q[c[2]]}, 0, 0});
    };
    quad({{{0, 0, 0}, {10, 0, 0}, {10, 0, 10}, {0, 0, 10}}});
    quad({{{0, 0.1f, 10.1f}, {10, 0.1f, 10.1f}, {10, 8, 10.1f}, {0, 8, 10.1f}}});
    for (float z : {4.f, 4.16f}) quad({{{3, -1.1f, z}, {6, -1.1f, z}, {6, -0.01f, z}, {3, -0.01f, z}}});
    dropLedges(t);
    ASSERT_EQ(t.size(), 4u);
    for (const Triangle& k : t)
        for (const auto& p : k.p) EXPECT_TRUE(p[2] < 0.1f || p[2] > 9.9f);
}

TEST(Query, FileHoldsWhatWasPacked) {
    TileData t;
    t.triangles = flat(3, 10.f, 1.f);
    t.triangles[0].object = 0;
    t.names = {"way/1"};
    Foliage f;
    f.x = f.y = 50; f.top = 12; f.bottom = 4; f.radius = 3;
    t.foliage = {f};
    const Packed p = pack(t, {-3.7, 40.4, 650});
    EXPECT_LE(p.lo[0], 0.f);
    EXPECT_GE(p.hi[0], 53.f);
    EXPECT_GE(p.hi[2], 12.f);
    ASSERT_EQ(std::memcmp(p.bytes.data(), "IRQ1", 4), 0);
    uint32_t raw;
    std::memcpy(&raw, p.bytes.data() + 4, 4);
    size_t got = 0;
    uint8_t* d = static_cast<uint8_t*>(CPLZLibInflate(p.bytes.data() + 8, p.bytes.size() - 8, nullptr, 0, &got));
    ASSERT_TRUE(d);
    ASSERT_EQ(got, raw);
    uint32_t head[10];
    std::memcpy(head, d, sizeof head);
    EXPECT_EQ(head[0], uint32_t(kQueryVersion));
    EXPECT_EQ(head[1], 16u);  // vertices, joined
    EXPECT_EQ(head[2], 18u);
    EXPECT_EQ(head[4], 1u);
    EXPECT_EQ(head[6], 1u);
    double origin[3];
    std::memcpy(origin, d + 40, 24);
    EXPECT_DOUBLE_EQ(origin[2], 650.0);
    EXPECT_EQ(std::string(reinterpret_cast<char*>(d + got - 8)), "way/1");
    VSIFree(d);
}
