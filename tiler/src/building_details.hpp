// Architectural details for flat-roofed city buildings (profiles with "details", zones/profiles.json): parapet
// cornices, stair and lift housings, solar panels, balconies, entrances, shopfronts with awnings, AC units, water tanks
// and antennas. Geometry is made in a local frame (x, y metres along the workspace CRS axes from the footprint origin,
// z absolute height); buildings.cpp places it on the globe.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

#include "building_profiles.hpp"
#include "geo.hpp"

namespace st::bdetail {

using Pt = std::array<double, 2>;
using Ring = std::vector<Pt>;

// Area-weighted middle of some rings. Reckoned from the first corner: with whole map coordinates (millions of metres)
// the products lose so many digits that the middle of a small footprint lands metres beside it.
inline Pt centroidOf(const std::vector<const Ring*>& rings) {
    if (rings.empty() || rings[0]->empty()) return {0, 0};
    const Pt o = (*rings[0])[0];
    double cx = 0, cy = 0, aw = 0;
    for (const Ring* r : rings)
        for (size_t i = 0, j = r->size() - 1; i < r->size(); j = i++) {
            const double ax = (*r)[j][0] - o[0], ay = (*r)[j][1] - o[1], bx = (*r)[i][0] - o[0], by = (*r)[i][1] - o[1];
            const double c = ax * by - bx * ay;
            cx += (ax + bx) * c;
            cy += (ay + by) * c;
            aw += c;
        }
    return std::abs(aw) > 1e-9 ? Pt{o[0] + cx / (3 * aw), o[1] + cy / (3 * aw)} : o;
}
using Rgb = std::array<float, 3>;

double signedArea(const Ring& r);  // > 0 for counter-clockwise
// Minimum-area enclosing rectangle (rotating calipers over the convex hull).
Ring minAreaRect(const Ring& pts);
bool insideRings(const std::vector<Ring>& rings, Pt p);  // even-odd over all rings
// Douglas-Peucker on a closed ring (no repeated closing point in the result): every dropped vertex lies within `tol`
// of the kept outline. Empty when fewer than 3 points or no area are left.
Ring simplifyRing(const Ring& r, double tol);
double distToRings(const std::vector<Ring>& rings, Pt p);

// Oriented rectangle on the ground: centre, unit axis u (v is u turned left), half sizes.
struct Obb {
    Pt c, u;
    double hu, hv;
    std::array<Pt, 4> corners() const;
};
bool obbOverlap(const Obb& a, const Obb& b, double gap = 0.0);
// The rectangle lies inside the footprint, at least `margin` metres from every wall, and no wall cuts through it.
bool fits(const std::vector<Ring>& rings, const Obb& o, double margin);

struct Mesh {
    std::vector<double> pos;  // local frame
    std::vector<float> nrm, col;
    std::vector<uint32_t> idx;
    std::vector<float> uv;  // of Parts::rails only
    size_t triangles() const { return idx.size() / 3; }
    bool empty() const { return idx.empty(); }
    // The same with a picture on it: u from 0 (a, d) to u1 (b, c), v from 1 (a, b) to 0.
    void picture(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Rgb& color, float u1);
    // Quad a-b-c-d, counter-clockwise seen from the side it faces; flat normal.
    void quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Rgb& color);
    enum Face : unsigned { PosU = 1, NegU = 2, PosV = 4, NegV = 8, Top = 16, Bottom = 32, All = 63 };
    void box(const Obb& o, double z0, double z1, const Rgb& color, unsigned faces = All);
};

struct Parts {
    Mesh solid;  // single-sided
    Mesh thin;   // double-sided: awnings, solar panels
    Mesh rails;  // double-sided, with the picture of 1 m of railing (textures.json "railing")
};

// What the close-up parts of a building outside the city blocks are: see trimParts.
enum class Trim { None, House, Shed, Hall, Church };

struct Request {
    std::vector<Ring> rings;  // local metres; exterior counter-clockwise first, holes clockwise; no closing duplicate
    double ground = 0;        // facade texture origin: floor k starts at ground + k * floorM
    double eave = 0;          // flat roof level (the parapet stands on it)
    double parapet = 1.0;
    bool glass = false;                 // a curtain wall: nothing hangs on it
    double floorM = 3.0, bayM = 4.0;  // facade texture layout: windows centred in whole bays on each wall
    Rgb wall{0.8f, 0.78f, 0.74f};     // wall colour, for housings and cornices
    uint64_t seed = 0;
    bool balconies = false, shops = false;
    std::function<double(Pt)> roof;     // a pitched roof's height above the eaves; null: flat
    double overhang = 0, drop = 0;      // of the eaves: how far they stand out, how much lower their edge is
    std::function<bool(Pt)> open;       // nothing built at this local point; null: open everywhere
    std::function<double(Pt)> terrain;  // terrain height at a local point; null or NaN: `ground`
};

// Seen from afar, in the footprint tiles: cornice, stair / lift housing, solar panels.
void roofParts(const Request& r, const DetailParams& p, Parts& out);
// Seen close up, in the detail tiles: balconies, entrance, shopfronts and awnings, AC units, water tanks, antennas.
void closeParts(const Request& r, const DetailParams& p, Parts& out);
// Seen close up, for buildings with a pitched roof and halls: doors, gutters, downpipes, chimneys; roller doors, plinths and
// rooflights; portals, windows, buttresses and bell gables.
void trimParts(const Request& r, Trim kind, Parts& out);
// Height of the tallest part above the eaves (for bounding volumes).
constexpr double kMaxRise = 7.0;

}  // namespace st::bdetail
