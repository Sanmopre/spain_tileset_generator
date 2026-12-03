#include <gtest/gtest.h>

#include <cmath>

#include "mask.hpp"

using namespace st;

namespace {

double area(const std::vector<MaskVertex>& vs, const std::vector<uint32_t>& t) {
    double a = 0;
    for (size_t i = 0; i < t.size(); i += 3) {
        const auto &p = vs[t[i]], &q = vs[t[i + 1]], &r = vs[t[i + 2]];
        a += std::abs((q.lon - p.lon) * (r.lat - p.lat) - (r.lon - p.lon) * (q.lat - p.lat)) / 2;
    }
    return a;
}

// A 4x4 grid of unit cells (2 triangles each) over [0,4]x[0,4], height = lon + 2 lat (a plane).
void grid(std::vector<MaskVertex>& vs, std::vector<uint32_t>& t) {
    for (int y = 0; y <= 4; ++y)
        for (int x = 0; x <= 4; ++x) vs.push_back({double(x), double(y), x + 2.0 * y});
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            const uint32_t a = y * 5 + x, b = a + 1, c = a + 5, d = a + 6;
            t.insert(t.end(), {a, b, d, a, d, c});
        }
}

MultiPolygon square(double x0, double y0, double x1, double y1) {
    MultiPolygon mp;
    mp.polys.push_back({{{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, {x0, y0}}}});
    return mp;
}

MultiPolygon diamond(double cx, double cy, double r) {
    MultiPolygon mp;
    mp.polys.push_back({{{{cx - r, cy}, {cx, cy - r}, {cx + r, cy}, {cx, cy + r}, {cx - r, cy}}}});
    return mp;
}

}  // namespace

TEST(Mask, ExcludeAndClipArePartitions) {
    const GeoRect tile{0, 0, 4, 4};
    for (const auto& poly : {square(1.3, 0.7, 2.9, 5.0), diamond(2.1, 1.9, 1.37)}) {
        AreaMask ex, cl;
        ex.drop.push_back(poly);
        cl.keep = poly;
        std::vector<MaskVertex> v1, v2;
        std::vector<uint32_t> t1, t2;
        grid(v1, t1);
        grid(v2, t2);
        clipMesh(ex, ex.edgesNear(tile), v1, t1);
        clipMesh(cl, cl.edgesNear(tile), v2, t2);
        EXPECT_NEAR(area(v1, t1) + area(v2, t2), 16.0, 1e-9);
        // heights stay on the plane
        for (auto& v : v1) EXPECT_NEAR(v.h, v.lon + 2 * v.lat, 1e-9);
        for (auto& v : v2) EXPECT_NEAR(v.h, v.lon + 2 * v.lat, 1e-9);
        // no kept triangle has its centroid inside the excluded polygon
        for (size_t i = 0; i < t1.size(); i += 3) {
            const double cx = (v1[t1[i]].lon + v1[t1[i + 1]].lon + v1[t1[i + 2]].lon) / 3;
            const double cy = (v1[t1[i]].lat + v1[t1[i + 1]].lat + v1[t1[i + 2]].lat) / 3;
            EXPECT_FALSE(poly.contains(cx, cy));
        }
    }
}

TEST(Mask, SquareAreaExact) {
    AreaMask ex;
    ex.drop.push_back(square(1.3, 0.7, 2.9, 5.0));
    std::vector<MaskVertex> v;
    std::vector<uint32_t> t;
    grid(v, t);
    clipMesh(ex, ex.edgesNear({0, 0, 4, 4}), v, t);
    EXPECT_NEAR(area(v, t), 16.0 - 1.6 * 3.3, 1e-9);
    // cut vertices lie on the polygon edges
    const auto segs = ex.edgesNear({0, 0, 4, 4});
    int onCut = 0;
    for (auto& p : v) onCut += onSegments(segs, p.lon, p.lat);
    EXPECT_GT(onCut, 4);
}
