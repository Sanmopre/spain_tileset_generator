#include "geo.hpp"

#include <algorithm>
#include <limits>

namespace st {

Vec3 ecefToGeodetic(const Vec3& p) {
    const double x = p[0], y = p[1], z = p[2];
    const double lon = std::atan2(y, x);
    const double r = std::hypot(x, y);
    double lat = std::atan2(z, r * (1.0 - kE2));
    double h = 0;
    for (int i = 0; i < 8; ++i) {
        const double s = std::sin(lat);
        const double n = kA / std::sqrt(1.0 - kE2 * s * s);
        h = r / std::cos(lat) - n;
        lat = std::atan2(z, r * (1.0 - kE2 * n / (n + h)));
    }
    return {lon / kDeg, lat / kDeg, h};
}

Enu enuFrame(double lonDeg, double latDeg, double h) {
    const double lon = lonDeg * kDeg, lat = latDeg * kDeg;
    Enu f;
    f.origin = geodeticToEcef(lonDeg, latDeg, h);
    f.east = {-std::sin(lon), std::cos(lon), 0.0};
    f.north = {-std::sin(lat) * std::cos(lon), -std::sin(lat) * std::sin(lon), std::cos(lat)};
    f.up = {std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
    return f;
}

std::vector<TileId> tilesCovering(int z, const GeoRect& r) {
    const TileId a = tileAt(z, r.west, r.south);
    // nudge the max corner inwards so a rect ending exactly on a tile edge does not pull in a neighbour
    const double eps = tileSizeDeg(z) * 1e-9;
    const TileId b = tileAt(z, r.east - eps, r.north - eps);
    std::vector<TileId> out;
    for (int y = a.y; y <= b.y; ++y)
        for (int x = a.x; x <= b.x; ++x) out.push_back({z, x, y});
    return out;
}

GeoRect MultiPolygon::bounds() const {
    GeoRect b{1e9, 1e9, -1e9, -1e9};
    for (auto& p : polys)
        for (auto& pt : p.rings.at(0)) {
            b.west = std::min(b.west, pt[0]);
            b.east = std::max(b.east, pt[0]);
            b.south = std::min(b.south, pt[1]);
            b.north = std::max(b.north, pt[1]);
        }
    return b;
}

static bool ringContains(const std::vector<std::array<double, 2>>& ring, double x, double y) {
    bool in = false;
    for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        const auto& a = ring[i];
        const auto& b = ring[j];
        if ((a[1] > y) != (b[1] > y) && x < (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) + a[0]) in = !in;
    }
    return in;
}

bool MultiPolygon::contains(double lon, double lat) const {
    for (auto& p : polys) {
        if (!ringContains(p.rings[0], lon, lat)) continue;
        bool hole = false;
        for (size_t i = 1; i < p.rings.size() && !hole; ++i) hole = ringContains(p.rings[i], lon, lat);
        if (!hole) return true;
    }
    return false;
}

static bool segIntersect(std::array<double, 2> p1, std::array<double, 2> p2, std::array<double, 2> q1,
                         std::array<double, 2> q2) {
    auto orient = [](std::array<double, 2> a, std::array<double, 2> b, std::array<double, 2> c) {
        const double v = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        return (v > 0) - (v < 0);
    };
    const int o1 = orient(p1, p2, q1), o2 = orient(p1, p2, q2), o3 = orient(q1, q2, p1), o4 = orient(q1, q2, p2);
    return o1 != o2 && o3 != o4;
}

bool MultiPolygon::intersects(const GeoRect& r) const {
    if (!bounds().intersects(r)) return false;
    // rect corner inside polygon, polygon vertex inside rect, or edges crossing
    const std::array<std::array<double, 2>, 4> c{{{r.west, r.south}, {r.east, r.south}, {r.east, r.north}, {r.west, r.north}}};
    for (auto& p : c)
        if (contains(p[0], p[1])) return true;
    for (auto& p : polys)
        for (auto& ring : p.rings) {
            for (auto& v : ring)
                if (v[0] >= r.west && v[0] <= r.east && v[1] >= r.south && v[1] <= r.north) return true;
            for (size_t i = 0; i + 1 < ring.size(); ++i)
                for (int k = 0; k < 4; ++k)
                    if (segIntersect(ring[i], ring[i + 1], c[k], c[(k + 1) % 4])) return true;
        }
    return false;
}

}  // namespace st
