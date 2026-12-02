#include <gtest/gtest.h>

#include <cmath>
#include <set>

#include "rtin.hpp"

using namespace st;

TEST(Rtin, FlatGridCollapsesToTwoTriangles) {
    Rtin r(33);
    std::vector<float> h(33 * 33, 100.f);
    const auto m = r.build(h, 0.1f);
    EXPECT_EQ(m.triangles.size(), 6u);
    EXPECT_EQ(m.vertices.size(), 8u);
}

TEST(Rtin, ZeroErrorKeepsFullResolution) {
    const int n = 17;
    Rtin r(n);
    std::vector<float> h(n * n);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) h[y * n + x] = float(std::sin(x * 0.7) * 10 + std::cos(y * 0.9) * 7);
    const auto m = r.build(h, 0.f);
    EXPECT_EQ(m.triangles.size() / 3, size_t(2 * (n - 1) * (n - 1)));
    EXPECT_EQ(m.vertices.size() / 2, size_t(n * n));
}

TEST(Rtin, ErrorBoundHolds) {
    // Every grid sample must be within maxError of the mesh surface: check via barycentric interpolation.
    const int n = 65;
    Rtin r(n);
    std::vector<float> h(n * n);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) h[y * n + x] = float(50 * std::exp(-((x - 30) * (x - 30) + (y - 20) * (y - 20)) / 200.0));
    const float maxErr = 1.0f;
    const auto m = r.build(h, maxErr);
    std::vector<float> interp(n * n, NAN);
    for (size_t i = 0; i < m.triangles.size(); i += 3) {
        int ax = m.vertices[2 * m.triangles[i]], ay = m.vertices[2 * m.triangles[i] + 1];
        int bx = m.vertices[2 * m.triangles[i + 1]], by = m.vertices[2 * m.triangles[i + 1] + 1];
        int cx = m.vertices[2 * m.triangles[i + 2]], cy = m.vertices[2 * m.triangles[i + 2] + 1];
        const double det = double(by - cy) * (ax - cx) + double(cx - bx) * (ay - cy);
        for (int y = std::min({ay, by, cy}); y <= std::max({ay, by, cy}); ++y)
            for (int x = std::min({ax, bx, cx}); x <= std::max({ax, bx, cx}); ++x) {
                const double l1 = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / det;
                const double l2 = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / det;
                const double l3 = 1 - l1 - l2;
                if (l1 < -1e-9 || l2 < -1e-9 || l3 < -1e-9) continue;
                interp[y * n + x] = float(l1 * h[ay * n + ax] + l2 * h[by * n + bx] + l3 * h[cy * n + cx]);
            }
    }
    for (int i = 0; i < n * n; ++i) {
        ASSERT_FALSE(std::isnan(interp[i])) << "sample not covered " << i;
        EXPECT_LE(std::abs(interp[i] - h[i]), maxErr + 1e-3f);
    }
    EXPECT_LT(m.triangles.size() / 3, size_t(2 * (n - 1) * (n - 1)));
}

TEST(Rtin, RejectsBadGridSize) { EXPECT_THROW(Rtin(100), std::invalid_argument); }
