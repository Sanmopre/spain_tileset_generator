// WGS84 geodesy, ECEF / ENU frames, the geographic quadtree and glTF y-up conversion.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

namespace st {

using Vec3 = std::array<double, 3>;

constexpr double kA = 6378137.0;
constexpr double kF = 1.0 / 298.257223563;
constexpr double kE2 = kF * (2.0 - kF);
constexpr double kDeg = std::numbers::pi / 180.0;

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec3 operator*(const Vec3& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline double norm(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalize(const Vec3& a) { double n = norm(a); return n > 0 ? a * (1.0 / n) : a; }

// Geodetic (degrees, metres above the WGS84 ellipsoid) -> ECEF (EPSG:4978).
inline Vec3 geodeticToEcef(double lonDeg, double latDeg, double h) {
    const double lon = lonDeg * kDeg, lat = latDeg * kDeg;
    const double s = std::sin(lat), c = std::cos(lat);
    const double n = kA / std::sqrt(1.0 - kE2 * s * s);
    return {(n + h) * c * std::cos(lon), (n + h) * c * std::sin(lon), (n * (1.0 - kE2) + h) * s};
}

// ECEF -> geodetic (Bowring-style iteration, sub-millimetre for terrestrial heights).
Vec3 ecefToGeodetic(const Vec3& p);

// Ellipsoid surface normal ("up") at a geodetic position.
inline Vec3 ellipsoidNormal(double lonDeg, double latDeg) {
    const double lon = lonDeg * kDeg, lat = latDeg * kDeg;
    return {std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
}

struct Enu {
    Vec3 origin, east, north, up;
};
Enu enuFrame(double lonDeg, double latDeg, double h);

// 3D Tiles is z-up, glTF is y-up: clients rotate glTF content by +90 deg about X.
// So a z-up ECEF vector (x, y, z) is stored in glTF as (x, z, -y).
inline Vec3 toYUp(const Vec3& v) { return {v[0], v[2], -v[1]}; }

// ---------------------------------------------------------------------------------------
// Geographic quadtree (EPSG:4326): level 0 = two 180x180 deg tiles, x east from -180,
// y north from -90 (the scheme Cesium terrain uses).
struct TileId {
    int z = 0, x = 0, y = 0;
    auto operator<=>(const TileId&) const = default;
    TileId parent() const { return {z - 1, x >> 1, y >> 1}; }
    std::array<TileId, 4> children() const {
        return {TileId{z + 1, 2 * x, 2 * y}, TileId{z + 1, 2 * x + 1, 2 * y}, TileId{z + 1, 2 * x, 2 * y + 1},
                TileId{z + 1, 2 * x + 1, 2 * y + 1}};
    }
    TileId ancestor(int level) const { int d = z - level; return {level, x >> d, y >> d}; }
    std::string path() const { return std::to_string(z) + "/" + std::to_string(x) + "/" + std::to_string(y); }
    std::string key() const { return std::to_string(z) + "_" + std::to_string(x) + "_" + std::to_string(y); }
};

struct GeoRect {
    double west, south, east, north;  // degrees
    double width() const { return east - west; }
    double height() const { return north - south; }
    bool intersects(const GeoRect& o) const {
        return west < o.east && o.west < east && south < o.north && o.south < north;
    }
    bool contains(double lon, double lat) const { return lon >= west && lon < east && lat >= south && lat < north; }
};

inline double tileSizeDeg(int z) { return 180.0 / double(1u << z); }
inline GeoRect tileRect(const TileId& t) {
    const double s = tileSizeDeg(t.z);
    return {-180.0 + t.x * s, -90.0 + t.y * s, -180.0 + (t.x + 1) * s, -90.0 + (t.y + 1) * s};
}
inline TileId tileAt(int z, double lon, double lat) {
    const double s = tileSizeDeg(z);
    int x = int(std::floor((lon + 180.0) / s)), y = int(std::floor((lat + 90.0) / s));
    x = std::clamp(x, 0, int(2u << z) - 1);
    y = std::clamp(y, 0, int(1u << z) - 1);
    return {z, x, y};
}
std::vector<TileId> tilesCovering(int z, const GeoRect& r);

// Approximate metric size of a tile (for geometric errors and logging).
inline double tileHeightM(int z) { return tileSizeDeg(z) * 111320.0; }
inline double tileWidthM(int z, double latDeg) { return tileSizeDeg(z) * 111320.0 * std::cos(latDeg * kDeg); }

// Simple polygon (lon/lat rings) for AOI tests.
struct Polygon {
    std::vector<std::vector<std::array<double, 2>>> rings;  // ring 0 exterior, others holes
};
struct MultiPolygon {
    std::vector<Polygon> polys;
    GeoRect bounds() const;
    bool contains(double lon, double lat) const;
    bool intersects(const GeoRect& r) const;
};

}  // namespace st
