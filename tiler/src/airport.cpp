// tiler airport: runways, taxiways and aprons from OSM aeroway=*, with ICAO markings, lights and signs.
//
// Inputs (workspace database, written by the build step osm):
//   osm_aeroways        runway / stopway / taxiway / taxilane / parking_position centrelines (width in metres)
//   osm_aeroway_areas   apron / helipad polygons
//   osm_aeroway_points  threshold, holding_position, navigationaid (lights: rwc, rwe, txc, txe, rwt, als, papi),
//                       windsock
// The DEM under the pavement was graded by the build step airport, so the surfaces here are draped on it at a
// constant lift (kLift*), each kind a little higher than the one it should cover (taxiway < apron < runway <
// paint), with sloped skirts down to the ground along the free edges.
//
// Runways: the runway, displaced-threshold and stopway ways of one runway are chained end to end; the thresholds
// come from aeroway=threshold nodes (else the ends of the runway proper) and the designators from ref=18R/36L,
// matched to the ends by heading. Markings follow ICAO Annex 14 (airport_layout.hpp): threshold stripes,
// designation numbers and letter, centreline, aiming point, touchdown zone, side stripes, displaced-threshold
// arrows and bar, yellow chevrons on stopways. Taxiways get a yellow centreline (cut at runway edges), holding
// position markings (pattern A at runway holds, pattern B at ILS holds, a dashed line at intermediate holds)
// and red mandatory signs with the runway designators; stand lead-in lines are yellow too. Lights are small
// emissive fixtures, flush on the pavement or on stalks beside it.
//
// Tiles: pavement and runway markings are visible from ~9 km (level-14 tiles under a contentless parent with
// error kFarError), with the lamps of the lights; lines, holds, signs and the light fixtures are added within ~1 km
// (level-16 tiles, ADD refinement).
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <set>

#include <mapbox/earcut.hpp>
#include <ogrsf_frmts.h>

#include "airport_layout.hpp"
#include "airport_lights.hpp"
#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "district.hpp"
#include "lights.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using Pt = std::array<double, 2>;  // workspace CRS
using Line = std::vector<Pt>;
namespace ap = airport;
using lights::Light;

// Heights above the (graded) DEM. The terrain mesh may sit up to its mesh error (0.5 m) off the DEM on curved
// ground; the airport DEM is graded smooth, where it is far closer.
constexpr double kLiftTaxiway = 0.40, kLiftApron = 0.45, kLiftRunway = 0.50, kLiftPaint = 0.55;
constexpr double kLiftShoulder = 0.30, kLiftWear = 0.58;
constexpr double kShoulder = 7.5;                    // paved shoulders of runways and taxiways 23 m wide or more
constexpr double kSkirtOut = 1.2, kSkirtDown = 0.3;  // sloped skirt along free pavement edges
constexpr double kEdgeLight = 45.0;                  // m between the blue lights along a taxiway
constexpr double kStep = 10.0;                       // m, longest edge on draped pavement
constexpr double kYellowWidth = 0.3;                 // taxiway lines (ICAO 0.15 m; doubled to read from afar)
constexpr double kFarError = 300.0, kNearError = 25.0;
constexpr int kCoarseLevel = 14, kFineLevel = 16;

using st::operator+;  // the Vec3 ones, hidden by the Pt overloads below otherwise
using st::operator-;
using st::operator*;
inline Pt operator+(Pt a, Pt b) { return {a[0] + b[0], a[1] + b[1]}; }
inline Pt operator-(Pt a, Pt b) { return {a[0] - b[0], a[1] - b[1]}; }
inline Pt operator*(Pt a, double s) { return {a[0] * s, a[1] * s}; }
inline double dot2(Pt a, Pt b) { return a[0] * b[0] + a[1] * b[1]; }
inline double len2(Pt a) { return std::hypot(a[0], a[1]); }
inline Pt unit(Pt a) { const double l = len2(a); return l > 1e-12 ? a * (1.0 / l) : Pt{1, 0}; }
inline Pt leftOf(Pt d) { return {-d[1], d[0]}; }

// --- inputs ------------------------------------------------------------------------------------------------------
struct ALine {
    std::string osmId, aeroway, ref, name, surface, runway;
    double width = 0;
    Line line;
};
struct AArea {
    std::string osmId, aeroway, ref, name;
    std::vector<Line> rings;  // one polygon: exterior first
};
struct APoint {
    std::string osmId, aeroway, ref, kind, colour;
    Pt p;
};

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i < 0 || !f->IsFieldSetAndNotNull(i) ? std::string() : std::string(f->GetFieldAsString(i));
}
double field(OGRFeature* f, const char* name, double fallback) {
    const int i = f->GetFieldIndex(name);
    if (i < 0 || !f->IsFieldSetAndNotNull(i)) return fallback;
    const double v = f->GetFieldAsDouble(i);
    return std::isfinite(v) ? v : fallback;
}
Line ringOf(const OGRLinearRing* r) {
    Line out;
    for (int i = 0; i < r->getNumPoints(); ++i) out.push_back({r->getX(i), r->getY(i)});
    if (out.size() > 1 && out.front() == out.back()) out.pop_back();
    return out;
}

// --- polylines ----------------------------------------------------------------------------------------------------
// Arc-length parametrised polyline: at(s, t) is the point s along it and t to its left.
struct Chain {
    Line p;
    std::vector<double> cum;
    void init() {
        cum.assign(1, 0.0);
        for (size_t i = 1; i < p.size(); ++i) cum.push_back(cum.back() + len2(p[i] - p[i - 1]));
    }
    double length() const { return cum.back(); }
    size_t seg(double s) const {
        size_t i = std::upper_bound(cum.begin(), cum.end(), s) - cum.begin();
        return std::clamp<size_t>(i == 0 ? 0 : i - 1, 0, p.size() - 2);
    }
    Pt dir(double s) const { const size_t i = seg(s); return unit(p[i + 1] - p[i]); }
    Pt at(double s, double t) const {
        const size_t i = seg(s);
        const Pt d = unit(p[i + 1] - p[i]);
        return p[i] + d * (s - cum[i]) + leftOf(d) * t;
    }
    // (s, t) of the closest point; t > 0 on the left.
    std::array<double, 3> project(Pt q) const {
        double best = 1e300, bs = 0, bt = 0;
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            const Pt d = p[i + 1] - p[i];
            const double l = len2(d);
            if (l < 1e-9) continue;
            const double u = std::clamp(dot2(q - p[i], d) / (l * l), 0.0, 1.0);
            const Pt c = p[i] + d * u;
            const double dist = len2(q - c);
            if (dist < best) {
                best = dist;
                bs = cum[i] + u * l;
                const Pt n = leftOf(d * (1.0 / l));
                bt = dot2(q - p[i], n);
            }
        }
        return {bs, bt, best};
    }
};

// --- mesh ---------------------------------------------------------------------------------------------------------
enum Mat : int {
    MAsphalt, MConcrete, MPaintWhite, MPaintYellow, MMetal, MWindsock, MSignRed, MShoulder, MSignBlack, MSignYellow, MSignWhiteText, MSignYellowText, MSignBlackText,
    MTyres0, MTyres1, MTyres2, MOil, MSeal0, MSeal1,
    NumMats  // and on: the lights (Builder::light)
};
constexpr bool isPavement(int m) { return m == MAsphalt || m == MConcrete || m == MShoulder; }
constexpr bool isWear(int m) { return m >= MTyres0 && m <= MSeal1; }
const char* kMatNames[NumMats] = {"asphalt", "concrete", "paint_white", "paint_yellow", "metal", "windsock", "sign_red", "shoulder", "sign_black", "sign_yellow",
                                  "sign_text_white", "sign_text_yellow", "sign_text_black", "tyres_0", "tyres_1", "tyres_2", "oil",
                                  "seal_0", "seal_1"};

struct V {
    double x, y, h;
    float nx, ny, nz;  // ENU (east, north, up) ~ (x, y, up)
    float u, v;   // explicit texture coordinates (metres) when uvExplicit, else the world x, y are used
    int feat;
    bool uvExplicit;
    float alpha = 1;  // of the wear pictures
};
struct T {
    uint32_t a, b, c;
    int mat, lod;
};
struct Feature {
    std::string osmId, aeroway, ref, kind, name;
    double width = 0;
};

class Builder {
public:
    Builder(DemCache& dem) : dem_(dem) {}
    std::vector<V> v;
    std::vector<T> t;
    std::vector<Feature> features;
    std::vector<Light> lights;  // materials NumMats, NumMats + 1, ...
    int feat = 0, lod = 0;

    // The material of a light (the same one for equal lights).
    int light(const Light& l) {
        auto it = std::find(lights.begin(), lights.end(), l);
        if (it == lights.end()) it = lights.insert(lights.end(), l);
        return NumMats + int(it - lights.begin());
    }

    int addFeature(Feature f) { features.push_back(std::move(f)); return int(features.size() - 1); }

    double ground(Pt p) {
        double h = dem_.ell(p[0], p[1]);
        if (!std::isfinite(h)) h = last_;
        else last_ = h;
        return h;
    }
    uint32_t vert(Pt p, double h, std::array<float, 3> n = {0, 0, 1}) {
        v.push_back({p[0], p[1], h, n[0], n[1], n[2], 0.f, 0.f, feat, false});
        return uint32_t(v.size() - 1);
    }
    uint32_t vertUv(Pt p, double h, double u, double vv) {
        v.push_back({p[0], p[1], h, 0.f, 0.f, 1.f, float(u), float(vv), feat, true});
        return uint32_t(v.size() - 1);
    }
    void tri(uint32_t a, uint32_t b, uint32_t c, int mat) { t.push_back({a, b, c, mat, lod}); }
    // Triangle draped on the ground, CCW from above whatever the input order. uv: world metres.
    void groundTri(Pt a, Pt b, Pt c, double lift, int mat) {
        const double cr = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        if (std::fabs(cr) < 1e-9) return;
        if (cr < 0) std::swap(b, c);
        tri(vert(a, ground(a) + lift), vert(b, ground(b) + lift), vert(c, ground(c) + lift), mat);
    }
    // Convex polygon, subdivided so no edge is longer than kStep.
    void groundPoly(const std::vector<Pt>& poly, double lift, int mat) {
        for (size_t i = 1; i + 1 < poly.size(); ++i) subdividedTri(poly[0], poly[i], poly[i + 1], lift, mat, 0);
    }
    void subdividedTri(Pt a, Pt b, Pt c, double lift, int mat, int depth) {
        const double ab = len2(b - a), bc = len2(c - b), ca = len2(a - c);
        const double m = std::max({ab, bc, ca});
        if (m <= kStep || depth > 14) { groundTri(a, b, c, lift, mat); return; }
        if (m == ab) { const Pt q = (a + b) * 0.5; subdividedTri(a, q, c, lift, mat, depth + 1); subdividedTri(q, b, c, lift, mat, depth + 1); }
        else if (m == bc) { const Pt q = (b + c) * 0.5; subdividedTri(a, b, q, lift, mat, depth + 1); subdividedTri(a, q, c, lift, mat, depth + 1); }
        else { const Pt q = (c + a) * 0.5; subdividedTri(a, b, q, lift, mat, depth + 1); subdividedTri(q, b, c, lift, mat, depth + 1); }
    }
    // Straight stroke a->b of width w on the ground (square caps of w/2), split every kStep.
    void stroke(Pt a, Pt b, double w, double lift, int mat, bool caps = true) {
        Pt d = b - a;
        const double l = len2(d);
        if (l < 1e-6) return;
        d = d * (1.0 / l);
        const Pt n = leftOf(d) * (w / 2);
        if (caps) { a = a - d * (w / 2); b = b + d * (w / 2); }
        const double L = len2(b - a);
        const int k = std::max(1, int(std::ceil(L / kStep)));
        for (int i = 0; i < k; ++i) {
            const Pt p0 = a + d * (L * i / k), p1 = a + d * (L * (i + 1) / k);
            groundPoly({p0 - n, p1 - n, p1 + n, p0 + n}, lift, mat);
        }
    }
    // A picture laid on the ground: `along` its long axis (unit), centre c, half sizes hl x hw, as strong as `alpha`.
    void picture(Pt c, Pt along, double hl, double hw, double lift, int mat, double alpha) {
        const Pt n = leftOf(along);
        const int k = std::max(1, int(std::ceil(2 * hl / kStep))), m = std::max(1, int(std::ceil(2 * hw / kStep)));
        std::vector<uint32_t> id;
        for (int i = 0; i <= k; ++i)
            for (int j = 0; j <= m; ++j) {
                const double a = double(i) / k, b = double(j) / m;
                const Pt p = c + along * (hl * (2 * a - 1)) + n * (hw * (2 * b - 1));
                id.push_back(vertUv(p, ground(p) + lift, b, a));
                v.back().alpha = float(alpha);
            }
        for (int i = 0; i < k; ++i)
            for (int j = 0; j < m; ++j) {
                const uint32_t a = id[i * (m + 1) + j], b = id[(i + 1) * (m + 1) + j], c2 = id[(i + 1) * (m + 1) + j + 1], d = id[i * (m + 1) + j + 1];
                tri(a, b, c2, mat);
                tri(a, c2, d, mat);
            }
    }
    void polyline(const Line& l, double w, double lift, int mat) {
        for (size_t i = 0; i + 1 < l.size(); ++i) stroke(l[i], l[i + 1], w, lift, mat);
    }
    void dashed(Pt a, Pt b, double w, double dash, double gap, double lift, int mat) {
        const double L = len2(b - a);
        const Pt d = unit(b - a);
        for (double s = 0; s < L - 1e-6; s += dash + gap) stroke(a + d * s, a + d * std::min(L, s + dash), w, lift, mat, false);
    }

    // Vertical prism (lights, poles): `sides` faces of radius r from h0 to h1, with a top.
    void prism(Pt c, double h0, double h1, double r, int sides, int mat, double rot = 0) {
        std::vector<uint32_t> bot, top, cap;
        for (int i = 0; i <= sides; ++i) {
            const double a = rot + 2 * std::numbers::pi * i / sides;
            const Pt p = c + Pt{std::cos(a), std::sin(a)} * r;
            const std::array<float, 3> n{float(std::cos(a)), float(std::sin(a)), 0};
            bot.push_back(vert(p, h0, n));
            top.push_back(vert(p, h1, n));
            cap.push_back(vert(p, h1, {0, 0, 1}));
        }
        for (int i = 0; i < sides; ++i) {
            tri(bot[i], bot[i + 1], top[i + 1], mat);
            tri(bot[i], top[i + 1], top[i], mat);
        }
        for (int i = 1; i + 1 < sides; ++i) tri(cap[0], cap[i], cap[i + 1], mat);
    }
    // A lamp's lens: a disc of radius r at p, `facing` a horizontal direction (unit) and tilted up by `tilt` degrees.
    // Its normal is the axis of the beam. Two lenses back to back must not touch (2 cm apart at least): clients
    // take what touches for one lamp.
    void lens(Pt p, double h, Pt facing, double tilt, double r, int mat) {
        const double c = std::cos(tilt * std::numbers::pi / 180), s = std::sin(tilt * std::numbers::pi / 180);
        const std::array<float, 3> n{float(facing[0] * c), float(facing[1] * c), float(s)};
        const Pt right = leftOf(facing);  // to the right of somebody who looks at the lens
        std::array<uint32_t, 8> ring;
        for (int i = 0; i < 8; ++i) {
            const double a = 2 * std::numbers::pi * i / 8, x = r * std::cos(a), y = r * std::sin(a);
            ring[i] = vert(p + right * x - facing * (y * s), h + y * c, n);
        }
        for (int i = 1; i + 1 < 8; ++i) tri(ring[0], ring[i], ring[i + 1], mat);
    }
    // Box with its long axis along `d` (unit), half sizes hl (along) x hw (across), from h0 to h1.
    void box(Pt c, Pt d, double hl, double hw, double h0, double h1, int mat) {
        const Pt n = leftOf(d);
        const Pt q[4] = {c - d * hl - n * hw, c + d * hl - n * hw, c + d * hl + n * hw, c - d * hl + n * hw};
        for (int i = 0; i < 4; ++i) {
            const Pt a = q[i], b = q[(i + 1) % 4];
            const Pt o = unit(Pt{(b - a)[1], -(b - a)[0]});  // outward (right of a CCW ring)
            const std::array<float, 3> nn{float(o[0]), float(o[1]), 0};
            const uint32_t a0 = vert(a, h0, nn), b0 = vert(b, h0, nn), b1 = vert(b, h1, nn), a1 = vert(a, h1, nn);
            tri(a0, b0, b1, mat);
            tri(a0, b1, a1, mat);
        }
        const uint32_t t0 = vert(q[0], h1), t1 = vert(q[1], h1), t2 = vert(q[2], h1), t3 = vert(q[3], h1);
        tri(t0, t1, t2, mat);
        tri(t0, t2, t3, mat);
    }
    // Rectangle on a vertical face, x0..x1 to the reader's right of `origin`.
    void face(Pt origin, Pt facing, double x0, double x1, double h0, double h1, int mat) {
        const Pt right{-facing[1], facing[0]};
        const std::array<float, 3> n{float(facing[0]), float(facing[1]), 0};
        const uint32_t a = vert(origin + right * x0, h0, n), bb = vert(origin + right * x1, h0, n), c = vert(origin + right * x1, h1, n), d = vert(origin + right * x0, h1, n);
        tri(a, bb, c, mat);
        tri(a, c, d, mat);
    }
    // Text on a vertical face: `origin` is the bottom-centre of the text on the face plane, `facing` the face's
    // outward normal (unit, toward the reader), glyphs `gh` high and `gw` wide, strokes `sw`.
    void faceText(const std::string& s, Pt origin, Pt facing, double base, double gh, double gw, double sw, double gap, int mat) {
        const Pt right{-facing[1], facing[0]};
        const double total = s.size() * gw + (s.size() - 1) * gap;
        const std::array<float, 3> n{float(facing[0]), float(facing[1]), 0};
        double x = -total / 2;
        for (char ch : s) {
            for (const auto& pl : ap::glyph(ch))
                for (size_t i = 0; i + 1 < pl.size(); ++i) {
                    // stroke in the (x, y) plane of the face, square caps
                    const double ax = x + pl[i][0] * gw, ay = pl[i][1] * gh, bx = x + pl[i + 1][0] * gw, by = pl[i + 1][1] * gh;
                    double dx = bx - ax, dy = by - ay;
                    const double l = std::hypot(dx, dy);
                    if (l < 1e-9) continue;
                    dx /= l; dy /= l;
                    const double nx = -dy * sw / 2, ny = dx * sw / 2, ex = dx * sw / 2, ey = dy * sw / 2;
                    const double cx[4] = {ax - ex - nx, bx + ex - nx, bx + ex + nx, ax - ex + nx};
                    const double cy[4] = {ay - ey - ny, by + ey - ny, by + ey + ny, ay - ey + ny};
                    uint32_t id[4];
                    for (int k = 0; k < 4; ++k) id[k] = vert(origin + right * cx[k], base + cy[k], n);
                    tri(id[0], id[1], id[2], mat);
                    tri(id[0], id[2], id[3], mat);
                }
            x += gw + gap;
        }
    }

private:
    DemCache& dem_;
    double last_ = 0;
};

// --- runways ------------------------------------------------------------------------------------------------------
struct Part { double s0, s1; std::string kind; };  // kind: runway, displaced, stopway
struct Runway {
    Chain c;
    double width = 45;
    std::vector<Part> parts;
    std::string ref, osmId, surface;
    double thr[2] = {0, 0};                          // threshold positions (s) of end 0 (chain start) and end 1
    std::optional<ap::Designator> des[2];
    int feature = 0;
    double usableStart = 0, usableEnd = 0;           // runway + displaced parts (no stopways)
};

// Chains the runway, displaced-threshold and stopway ways that meet end to end.
std::vector<Runway> buildRunways(const std::vector<ALine>& lines, const std::vector<APoint>& points) {
    std::vector<const ALine*> rw;
    for (auto& l : lines)
        if ((l.aeroway == "runway" || l.aeroway == "stopway") && l.line.size() >= 2) rw.push_back(&l);
    std::vector<bool> used(rw.size(), false);
    auto near = [](Pt a, Pt b) { return len2(a - b) < 1.0; };
    std::vector<Runway> out;
    for (size_t seed = 0; seed < rw.size(); ++seed) {
        if (used[seed] || rw[seed]->aeroway != "runway" || rw[seed]->runway == "displaced_threshold") continue;
        // grow both ways from a runway-proper way
        std::vector<std::pair<const ALine*, bool>> seq{{rw[seed], false}};  // (way, reversed)
        used[seed] = true;
        for (int side = 0; side < 2; ++side) {
            for (bool grew = true; grew;) {
                grew = false;
                const auto& end = side == 0 ? seq.back() : seq.front();
                const Pt tip = side == 0 ? (end.second ? end.first->line.front() : end.first->line.back())
                                         : (end.second ? end.first->line.back() : end.first->line.front());
                for (size_t j = 0; j < rw.size(); ++j) {
                    if (used[j]) continue;
                    const Line& l = rw[j]->line;
                    const bool f = near(l.front(), tip), b = near(l.back(), tip);
                    if (!f && !b) continue;
                    used[j] = true;
                    if (side == 0) seq.push_back({rw[j], !f});
                    else seq.insert(seq.begin(), {rw[j], f});
                    grew = true;
                    break;
                }
            }
        }
        Runway r;
        double widest = 0;
        r.ref = rw[seed]->ref;
        r.osmId = rw[seed]->osmId;
        r.surface = rw[seed]->surface;
        for (auto& [w, rev] : seq) {
            Line l = w->line;
            if (rev) std::reverse(l.begin(), l.end());
            const double s0 = r.c.p.empty() ? 0.0 : (r.c.init(), r.c.length());
            for (size_t i = r.c.p.empty() ? 0 : 1; i < l.size(); ++i) r.c.p.push_back(l[i]);
            r.c.init();
            const std::string kind = w->aeroway == "stopway" ? "stopway" : w->runway == "displaced_threshold" ? "displaced" : "runway";
            r.parts.push_back({s0, r.c.length(), kind});
            if (w->aeroway == "runway") widest = std::max(widest, w->width);
        }
        r.width = widest > 0 ? widest : 45.0;
        r.c.init();
        if (r.c.length() < 100) continue;
        r.usableStart = r.c.length();
        r.usableEnd = 0;
        double proper0 = r.c.length(), proper1 = 0;
        for (auto& p : r.parts) {
            if (p.kind != "stopway") { r.usableStart = std::min(r.usableStart, p.s0); r.usableEnd = std::max(r.usableEnd, p.s1); }
            if (p.kind == "runway") { proper0 = std::min(proper0, p.s0); proper1 = std::max(proper1, p.s1); }
        }
        // designators: the end whose landing direction matches the heading
        if (auto ref = ap::parseRunwayRef(r.ref)) {
            const Pt d = unit(r.c.p.back() - r.c.p.front());
            const double bearing = std::fmod(std::atan2(d[0], d[1]) * 180 / std::numbers::pi + 360, 360);  // start->end
            const bool firstAtStart = ap::headingDiff(bearing, (*ref)[0].headingDeg()) < 90;
            r.des[0] = firstAtStart ? (*ref)[0] : (*ref)[1];
            r.des[1] = firstAtStart ? (*ref)[1] : (*ref)[0];
        }
        r.thr[0] = proper0;
        r.thr[1] = proper1;
        for (auto& p : points) {
            if (p.aeroway != "threshold") continue;
            const auto [s, t, dist] = r.c.project(p.p);
            if (dist > r.width) continue;
            const int end = s < r.c.length() / 2 ? 0 : 1;
            if (p.ref.empty() || !r.des[end] || p.ref == r.des[end]->text()) r.thr[end] = s;
        }
        out.push_back(std::move(r));
    }
    return out;
}

class RunwayPainter {
public:
    RunwayPainter(Builder& b, const Runway& r) : b_(b), r_(r) {}

    void pavement(int mat) {
        const double h = r_.width / 2, L = r_.c.length();
        if (r_.width >= 40) {  // paved shoulders, a little lower
            for (int side : {-1, 1}) {
                rect(r_.usableStart, r_.usableEnd, side * h, side * (h + kShoulder), kLiftShoulder, MShoulder);
                skirtSide(r_.usableStart, r_.usableEnd, side * (h + kShoulder), side, MShoulder, kLiftShoulder);
            }
        }
        rect(0, L, -h, h, kLiftRunway, mat, true);
        // sloped skirts along both sides and across both ends
        skirtSide(0, L, h, +1, mat);
        skirtSide(0, L, -h, -1, mat);
    }

    // What traffic leaves behind: rubber where the wheels touch down, tracks along the middle, sealed cracks, oil.
    void wear() {
        std::mt19937 rng(uint32_t(std::hash<std::string>{}(r_.osmId + r_.ref)));
        std::uniform_real_distribution<double> u(0, 1);
        std::normal_distribution<double> g(0, 1);
        const double L = r_.usableEnd - r_.usableStart, half = r_.width / 2;
        if (L < 300) return;
        const double busy = r_.width >= 40 ? 1.0 : r_.width >= 29 ? 0.6 : 0.3;
        auto lay = [&](double s, double t, double hl, double hw, int mat, double alpha, double turn = 0) {
            if (s - hl < r_.c.length() * 0 + 2 || s + hl > r_.c.length() - 2 || std::fabs(t) + hw > half - 0.5) return;
            const Pt d = r_.c.dir(s), n = leftOf(d);
            b_.picture(r_.c.at(s, t), unit(d + n * turn), hl, hw, kLiftWear, mat, alpha);
        };
        for (int end = 0; end < 2; ++end) {
            const int dir = end == 0 ? 1 : -1;
            const double reach = std::min(1.0, L / 2400);
            // main wheels, 3 to 11 m apart: a bundle each side of the centreline, thickest around the aiming point
            for (int i = 0, n = int(120 * busy); i < n; ++i) {
                const double s = r_.thr[end] + dir * reach * (430 + 170 * g(rng)), side = u(rng) < 0.5 ? -1 : 1;
                lay(s, side * (3.4 + 1.5 * g(rng)), 18 + 26 * u(rng), 1.6 + 2.2 * u(rng), MTyres0 + int(3 * u(rng)), 0.10 + 0.24 * u(rng), 0.004 * g(rng));
            }
        }
        for (int i = 0, n = int(L / 28 * busy); i < n; ++i)  // take-off and roll-out, all along
            lay(r_.usableStart + L * u(rng), 4.2 * g(rng) * 0.8, 25 + 30 * u(rng), 1.2 + 2.6 * u(rng), MTyres0 + int(3 * u(rng)), 0.06 + 0.14 * u(rng), 0.006 * g(rng));
        for (int i = 0, n = int(L * r_.width / 1900); i < n; ++i) {
            const double z = 4 + 5 * u(rng);
            lay(r_.usableStart + L * u(rng), (2 * u(rng) - 1) * (half - z - 1), z, z, MSeal0 + int(2 * u(rng)), 0.5 + 0.4 * u(rng), 2 * u(rng) - 1);
        }
    }

    void markings() {
        const double h = r_.width / 2;
        // side stripes along the usable runway (0.9 m on runways 30 m wide or more)
        const double side = r_.width >= 30 ? 0.9 : 0.45;
        rect(r_.usableStart, r_.usableEnd, h - side, h, kLiftPaint, MPaintWhite);
        rect(r_.usableStart, r_.usableEnd, -h, -h + side, kLiftPaint, MPaintWhite);
        const double lda = r_.thr[1] - r_.thr[0];
        double cl0 = r_.thr[0], cl1 = r_.thr[1];
        for (int end = 0; end < 2; ++end) {
            const int dir = end == 0 ? 1 : -1;
            const double thr = r_.thr[end];
            // threshold stripes: 6 m in, 30 m long
            for (auto [t0, t1] : ap::thresholdStripeSpans(r_.width)) {
                along(thr, dir, 6, 36, t0, t1);
                along(thr, dir, 6, 36, -t1, -t0);
            }
            // designation: letter nearer the threshold, then the number, 9 m tall
            double designEnd = 36;
            if (r_.des[end]) {
                const auto& d = *r_.des[end];
                double s = 36 + 12;
                if (d.side) { text(thr, dir, s, std::string(1, d.side)); s += 9 + 6; }
                const std::string num = d.text().substr(0, 2);
                text(thr, dir, s, num);
                designEnd = s + 9;
            }
            // centreline starts 12 m after the designation
            if (end == 0) cl0 = thr + designEnd + 12;
            else cl1 = thr - designEnd - 12;
            // aiming point and touchdown zone (only on the near half)
            const auto tz = ap::touchdownLayout(lda, r_.width);
            const double half = lda / 2;
            if (tz.aimingStart + tz.aimingLength < half) {
                const double g = tz.innerGap / 2;
                along(thr, dir, tz.aimingStart, tz.aimingStart + tz.aimingLength, g, g + tz.aimingWidth);
                along(thr, dir, tz.aimingStart, tz.aimingStart + tz.aimingLength, -g - tz.aimingWidth, -g);
            }
            for (auto& p : tz.pairs) {
                if (p.start + 22.5 >= half) continue;
                const double g = tz.innerGap / 2;
                for (int k = 0; k < p.stripes; ++k) {
                    const double t0 = g + k * 4.5;
                    along(thr, dir, p.start, p.start + 22.5, t0, t0 + 3);
                    along(thr, dir, p.start, p.start + 22.5, -t0 - 3, -t0);
                }
            }
            // displaced threshold: transverse bar and arrows pointing to it
            const double dispLen = end == 0 ? thr - r_.usableStart : r_.usableEnd - thr;
            if (dispLen > 30) {
                along(thr, dir, -1.8, 0, -h + side, h - side);
                for (double s = 30; s + 45 <= dispLen; s += 120) arrow(thr, dir, s);
            }
        }
        // centreline: 30 m stripes, 20 m gaps, 0.9 m wide
        for (double s = cl0; s + 30 <= cl1; s += 50) rect(s, s + 30, -0.45, 0.45, kLiftPaint, MPaintWhite);
        // stopways: yellow chevrons pointing at the runway, every 30 m
        for (auto& p : r_.parts) {
            if (p.kind != "stopway") continue;
            const bool atStart = p.s1 <= r_.usableStart + 1;  // the runway is toward +s
            const int dir = atStart ? 1 : -1;
            const double edge = atStart ? p.s1 : p.s0, far = atStart ? p.s0 : p.s1;
            for (double k = 15; k < std::fabs(edge - far); k += 30) {
                const double sv = edge - dir * k;      // vertex on the centreline, toward the runway
                const double sa = sv - dir * h * 0.8;  // arms reach the edges going away from it
                if ((sa - far) * dir < 0) break;
                const Pt v = r_.c.at(sv, 0);
                b_.stroke(v, r_.c.at(sa, h - 1), 0.9, kLiftPaint, MPaintYellow);
                b_.stroke(v, r_.c.at(sa, -h + 1), 0.9, kLiftPaint, MPaintYellow);
            }
        }
    }

private:
    Builder& b_;
    const Runway& r_;

    // Draped rectangle in runway coordinates, split every kStep along and across.
    void rect(double s0, double s1, double t0, double t1, double lift, int mat, bool uvRunway = false) {
        if (s1 < s0) std::swap(s0, s1);
        if (t1 < t0) std::swap(t0, t1);
        if (s1 - s0 < 0.01 || t1 - t0 < 0.01) return;
        const int ns = std::max(1, int(std::ceil((s1 - s0) / kStep))), nt = std::max(1, int(std::ceil((t1 - t0) / 15.0)));
        std::vector<uint32_t> id((ns + 1) * (nt + 1));
        for (int i = 0; i <= ns; ++i)
            for (int k = 0; k <= nt; ++k) {
                const double s = s0 + (s1 - s0) * i / ns, t = t0 + (t1 - t0) * k / nt;
                const Pt p = r_.c.at(s, t);
                id[i * (nt + 1) + k] = uvRunway ? b_.vertUv(p, b_.ground(p) + lift, t, s) : b_.vert(p, b_.ground(p) + lift);
            }
        for (int i = 0; i < ns; ++i)
            for (int k = 0; k < nt; ++k) {
                const uint32_t a = id[i * (nt + 1) + k], bb = id[(i + 1) * (nt + 1) + k], c = id[(i + 1) * (nt + 1) + k + 1],
                               d = id[i * (nt + 1) + k + 1];
                b_.tri(a, bb, c, mat);
                b_.tri(a, c, d, mat);
            }
    }
    // Rectangle measured from a threshold: `a`..`b` metres into the runway (dir: +1 along s, -1 against),
    // lateral t0..t1 to the left of the landing direction.
    void along(double thr, int dir, double a, double bb, double t0, double t1) {
        if (dir > 0) rect(thr + a, thr + bb, t0, t1, kLiftPaint, MPaintWhite);
        else rect(thr - bb, thr - a, -t1, -t0, kLiftPaint, MPaintWhite);
    }
    // Designation characters (9 m tall, 3 m wide, 0.75 m strokes), upright for a pilot landing from `thr`.
    void text(double thr, int dir, double s0, const std::string& s) {
        const double gh = 9, gw = 3, sw = 0.75, gap = 3;
        const double total = s.size() * gw + (s.size() - 1) * gap;
        double x = -total / 2;
        for (char ch : s) {
            for (const auto& pl : ap::glyph(ch))
                for (size_t i = 0; i + 1 < pl.size(); ++i) {
                    auto map = [&](std::array<double, 2> g) {
                        // glyph x (pilot's right) -> t = -x; glyph y (forward) -> s
                        const double along = s0 + g[1] * gh;
                        const double lat = -(x + g[0] * gw);
                        return dir > 0 ? r_.c.at(thr + along, lat) : r_.c.at(thr - along, -lat);
                    };
                    b_.stroke(map(pl[i]), map(pl[i + 1]), sw, kLiftPaint, MPaintWhite);
                }
            x += gw + gap;
        }
    }
    // Arrow on the centreline in a displaced-threshold area, pointing at the threshold, its tip `s` before it.
    void arrow(double thr, int dir, double s) {
        // shaft 1.8 m x 30 m, head 15 m long and 9 m wide
        along(thr, dir, -(s + 45), -(s + 15), -0.9, 0.9);
        const Pt tip = r_.c.at(thr - dir * s, 0);
        const Pt l = r_.c.at(thr - dir * (s + 15), dir * 4.5), rr = r_.c.at(thr - dir * (s + 15), -dir * 4.5);
        b_.groundPoly({tip, l, rr}, kLiftPaint, MPaintWhite);
    }
    void skirtSide(double s0, double s1, double t, int sign, int mat, double lift = kLiftRunway) {
        const int ns = std::max(1, int(std::ceil((s1 - s0) / kStep)));
        std::vector<std::array<uint32_t, 2>> id;
        for (int i = 0; i <= ns; ++i) {
            const double s = s0 + (s1 - s0) * i / ns;
            const Pt in = r_.c.at(s, t), out = r_.c.at(s, t + sign * kSkirtOut);
            id.push_back({b_.vert(in, b_.ground(in) + lift), b_.vert(out, b_.ground(out) - kSkirtDown)});
        }
        for (int i = 0; i < ns; ++i) {
            // the outer edge is to the left (sign > 0) or to the right of the direction of travel
            if (sign > 0) { b_.tri(id[i][0], id[i + 1][0], id[i + 1][1], mat); b_.tri(id[i][0], id[i + 1][1], id[i][1], mat); }
            else { b_.tri(id[i][1], id[i + 1][1], id[i + 1][0], mat); b_.tri(id[i][1], id[i + 1][0], id[i][0], mat); }
        }
    }
};

// --- taxiways -------------------------------------------------------------------------------------------------------
// Ribbon along a polyline with round caps, sloped skirts along both sides.
void ribbon(Builder& b, const Line& in, double width, double lift, int mat, bool caps = true) {
    Line pts;
    for (const Pt& p : in) {
        if (!pts.empty()) {
            const Pt q = pts.back();
            const double d = len2(p - q);
            if (d < 0.05) continue;
            const int k = int(std::ceil(d / kStep));
            for (int j = 1; j < k; ++j) pts.push_back(q + (p - q) * (double(j) / k));
        }
        pts.push_back(p);
    }
    if (pts.size() < 2) return;
    const double h = width / 2;
    std::vector<std::array<uint32_t, 4>> id;  // left, right, left skirt foot, right skirt foot
    for (size_t i = 0; i < pts.size(); ++i) {
        const Pt tin = i > 0 ? unit(pts[i] - pts[i - 1]) : unit(pts[1] - pts[0]);
        const Pt tout = i + 1 < pts.size() ? unit(pts[i + 1] - pts[i]) : tin;
        const Pt t = unit(tin + tout);
        const Pt n = leftOf(t);
        const double miter = 1.0 / std::max(dot2(n, leftOf(tout)), 0.5);
        const Pt l = pts[i] + n * (h * miter), r = pts[i] - n * (h * miter);
        const Pt lf = pts[i] + n * (h * miter + kSkirtOut), rf = pts[i] - n * (h * miter + kSkirtOut);
        id.push_back({b.vert(l, b.ground(l) + lift), b.vert(r, b.ground(r) + lift),
                      b.vert(lf, b.ground(lf) - kSkirtDown), b.vert(rf, b.ground(rf) - kSkirtDown)});
    }
    for (size_t i = 0; i + 1 < id.size(); ++i) {
        const auto& a = id[i];
        const auto& c = id[i + 1];
        b.tri(a[1], c[1], c[0], mat);  // right -> forward -> left: CCW from above
        b.tri(a[1], c[0], a[0], mat);
        b.tri(a[0], c[0], c[2], mat);  // left skirt (outer edge on the left)
        b.tri(a[0], c[2], a[2], mat);
        b.tri(a[3], c[3], c[1], mat);  // right skirt (outer edge on the right)
        b.tri(a[3], c[1], a[1], mat);
    }
    if (!caps) return;
    // round caps
    for (int end = 0; end < 2; ++end) {
        const Pt c = end == 0 ? pts.front() : pts.back();
        const Pt d = end == 0 ? unit(pts[0] - pts[1]) : unit(pts.back() - pts[pts.size() - 2]);  // outward
        const int seg = 10;
        std::vector<Pt> fan{c};
        for (int i = 0; i <= seg; ++i) {
            const double a = std::numbers::pi * i / seg;
            const Pt n = leftOf(d);
            fan.push_back(c + n * (h * std::cos(a)) + d * (h * std::sin(a)));
        }
        for (size_t i = 1; i + 1 < fan.size(); ++i) b.groundTri(fan[0], fan[i], fan[i + 1], lift, mat);
    }
}

// Junction fillets: where taxiways meet each other or a runway at a shared OSM node, the inner corner between each
// pair of neighbouring strips is filled out to a curve (ICAO taxiway fillets), at the taxiway's surface and lift.
struct Strip {
    const ALine* l;
    double half;
    bool taxiway;
    int feat, mat;
};
struct FilletArea {
    Line ring;  // the corner, then the arc
    Pt centre;  // of the arc
    int feat;
};
size_t fillets(Builder& b, const std::vector<Strip>& strips, std::vector<FilletArea>& areas) {
    struct Ray { double angle; Pt d; double reach; const Strip* s; };
    auto key = [](Pt p) { return std::pair{std::llround(p[0] * 100), std::llround(p[1] * 100)}; };
    std::map<std::pair<long long, long long>, std::vector<Ray>> nodes;
    // a ray along a way from vertex i, forwards (step +1) or backwards: its direction (to the point 10 m along)
    // and how far it stays within 1 m of that line
    auto ray = [](const Line& l, size_t i, int step) {
        const Pt j = l[i];
        Pt d{0, 0};
        double walked = 0;
        for (size_t k = i; k + step < l.size(); k += step) {
            walked += len2(l[k + step] - l[k]);
            d = l[k + step] - j;
            if (walked >= 10) break;
        }
        d = unit(d);
        double reach = 0;
        for (size_t k = i + step; k < l.size(); k += step) {  // size_t: k wraps past 0 and ends the loop
            const Pt q = l[k] - j;
            if (std::fabs(dot2(q, leftOf(d))) > 1.0) break;
            reach = dot2(q, d);
        }
        return std::pair{d, reach};
    };
    for (const Strip& s : strips) {
        const Line& l = s.l->line;
        for (size_t i = 0; i < l.size(); ++i)
            for (int step : {-1, 1}) {
                if ((step < 0 && i == 0) || (step > 0 && i + 1 == l.size())) continue;
                const auto [d, reach] = ray(l, i, step);
                if (reach < 1) continue;
                nodes[key(l[i])].push_back({std::atan2(d[1], d[0]), d, reach, &s});
            }
    }
    size_t made = 0;
    for (auto& [k, rays] : nodes) {
        bool junction = false;
        for (const Ray& r : rays) junction |= r.s != rays[0].s;
        if (!junction) continue;
        std::sort(rays.begin(), rays.end(), [](const Ray& a, const Ray& b) { return a.angle < b.angle; });
        const Pt j{double(k.first) / 100, double(k.second) / 100};
        for (size_t i = 0; i < rays.size(); ++i) {
            const Ray& a = rays[i];
            const Ray& c = rays[(i + 1) % rays.size()];
            if (!a.s->taxiway && !c.s->taxiway) continue;  // runway crossings have no fillets
            const Strip& t = a.s->taxiway ? *a.s : *c.s;
            const double radius = std::clamp(3.0 * std::min(a.s->half, c.s->half), 15.0, 50.0);
            const auto f = ap::junctionFillet(j, a.d, a.s->half, c.d, c.s->half, radius, a.reach, c.reach);
            if (!f) continue;
            b.feat = t.feat;
            FilletArea area{{f->corner}, f->centre, t.feat};
            area.ring.insert(area.ring.end(), f->arc.begin(), f->arc.end());
            areas.push_back(std::move(area));
            if (f->radius > kShoulder + 3 && t.half >= 11)  // the paved shoulder goes round with it
                for (size_t q = 0; q + 1 < f->arc.size(); ++q) {
                    const Pt p0 = f->arc[q], p1 = f->arc[q + 1];
                    const Pt f0 = p0 + unit(f->centre - p0) * kShoulder, f1 = p1 + unit(f->centre - p1) * kShoulder;
                    b.subdividedTri(p0, p1, f1, kLiftShoulder, MShoulder, 0);
                    b.subdividedTri(p0, f1, f0, kLiftShoulder, MShoulder, 0);
                }
            for (size_t q = 0; q + 1 < f->arc.size(); ++q) b.subdividedTri(f->corner, f->arc[q], f->arc[q + 1], kLiftTaxiway, t.mat, 0);
            for (size_t q = 0; q + 1 < f->arc.size(); ++q) {  // skirt along the arc, out toward its centre
                const Pt p0 = f->arc[q], p1 = f->arc[q + 1];
                const Pt f0 = p0 + unit(f->centre - p0) * kSkirtOut, f1 = p1 + unit(f->centre - p1) * kSkirtOut;
                const uint32_t i0 = b.vert(p0, b.ground(p0) + kLiftTaxiway), i1 = b.vert(p1, b.ground(p1) + kLiftTaxiway),
                               o0 = b.vert(f0, b.ground(f0) - kSkirtDown), o1 = b.vert(f1, b.ground(f1) - kSkirtDown);
                // CCW from above whichever way the arc turns
                const double cr = (p1 - p0)[0] * (f0 - p0)[1] - (p1 - p0)[1] * (f0 - p0)[0];
                if (cr > 0) { b.tri(i0, i1, o1, t.mat); b.tri(i0, o1, o0, t.mat); }
                else { b.tri(i0, o1, i1, t.mat); b.tri(i0, o0, o1, t.mat); }
            }
            ++made;
        }
    }
    return made;
}

// Point-in-polygon (even-odd over all rings).
bool inside(const std::vector<Line>& rings, Pt p) {
    bool in = false;
    for (const Line& r : rings)
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
            if ((r[i][1] > p[1]) != (r[j][1] > p[1]) &&
                p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0])
                in = !in;
    return in;
}
double signedArea(const Line& r) {
    double a = 0;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) a += (r[j][0] - r[i][0]) * (r[j][1] + r[i][1]);
    return a / 2;
}

// Roads, railways and buildings: what is worked out keeps clear of them.
struct Obstacles {
    std::map<std::pair<int, int>, std::vector<std::array<double, 5>>> cells;  // segments with half width
    static constexpr double kCell = 50;
    void add(Pt a, Pt b, double half) {
        const double m = half + 10;
        for (int i = int(std::floor((std::min(a[0], b[0]) - m) / kCell)); i <= int(std::floor((std::max(a[0], b[0]) + m) / kCell)); ++i)
            for (int j = int(std::floor((std::min(a[1], b[1]) - m) / kCell)); j <= int(std::floor((std::max(a[1], b[1]) + m) / kCell)); ++j)
                cells[{i, j}].push_back({a[0], a[1], b[0], b[1], half});
    }
    bool near(Pt p, double margin) const {
        const auto it = cells.find({int(std::floor(p[0] / kCell)), int(std::floor(p[1] / kCell))});
        if (it == cells.end()) return false;
        for (const auto& s : it->second) {
            const Pt a{s[0], s[1]}, d = Pt{s[2], s[3]} - a;
            const double ll = dot2(d, d), u = ll < 1e-9 ? 0.0 : std::clamp(dot2(p - a, d) / ll, 0.0, 1.0);
            if (len2(p - (a + d * u)) < s[4] + margin) return true;
        }
        return false;
    }
    static Obstacles load(const Workspace& ws) {
        Obstacles o;
        GDALDataset* db = GDALDataset::FromHandle(GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) return o;
        // the largest roads first in the table do not matter: every segment near the airport counts
        OGREnvelope box;
        bool any = false;
        if (OGRLayer* l = db->GetLayerByName("osm_aeroways")) any = l->GetExtent(&box) == OGRERR_NONE;
        if (any) {
            for (const char* name : {"osm_roads", "osm_railways", "osm_paths", "osm_buildings"}) {
                OGRLayer* l = db->GetLayerByName(name);
                if (!l) continue;
                l->SetSpatialFilterRect(box.MinX - 1000, box.MinY - 1000, box.MaxX + 1000, box.MaxY + 1000);
                for (auto& f : *l) {
                    const OGRGeometry* g = f->GetGeometryRef();
                    if (!g) continue;
                    const double half = std::string(name) == "osm_roads" ? field(f.get(), "width", 7) / 2 : 1.5;
                    std::function<void(const OGRGeometry*)> walk = [&](const OGRGeometry* q) {
                        const auto type = wkbFlatten(q->getGeometryType());
                        if (type == wkbLineString || type == wkbLinearRing) {
                            const OGRSimpleCurve* c = q->toSimpleCurve();
                            for (int i = 0; i + 1 < c->getNumPoints(); ++i) o.add({c->getX(i), c->getY(i)}, {c->getX(i + 1), c->getY(i + 1)}, half);
                        } else if (type == wkbPolygon) walk(q->toPolygon()->getExteriorRing());
                        else if (OGR_GT_IsSubClassOf(type, wkbGeometryCollection))
                            for (const OGRGeometry* part : *q->toGeometryCollection()) walk(part);
                    };
                    walk(g);
                }
            }
        }
        GDALClose(db);
        return o;
    }
};

// Cuts away what lies in the detailed districts, which bring their own pavement: triangles on their edge are cut
// exactly, so that both surfaces meet without a gap or an overlap.
size_t leaveOut(Builder& b, const std::vector<std::vector<Pt>>& footprints) {
    if (footprints.empty()) return 0;
    struct Zone { std::unique_ptr<OGRGeometry> g; OGREnvelope box; const std::vector<Pt>* ring; };
    std::vector<Zone> zones;
    for (const auto& ring : footprints) {
        auto poly = std::make_unique<OGRPolygon>();
        OGRLinearRing r;
        for (const Pt& p : ring) r.addPoint(p[0], p[1]);
        r.closeRings();
        poly->addRing(&r);
        Zone z;
        z.g.reset(poly->IsValid() ? poly->clone() : poly->Buffer(0));
        if (!z.g || z.g->IsEmpty()) continue;
        z.g->getEnvelope(&z.box);
        z.ring = &ring;
        zones.push_back(std::move(z));
    }
    auto crosses = [](Pt a, Pt q, Pt c, Pt d) {
        auto side = [](Pt o, Pt e, Pt f) { return (e[0] - o[0]) * (f[1] - o[1]) - (e[1] - o[1]) * (f[0] - o[0]); };
        return (side(a, q, c) > 0) != (side(a, q, d) > 0) && (side(c, d, a) > 0) != (side(c, d, q) > 0);
    };
    size_t dropped = 0;
    std::vector<T> kept;
    std::vector<T> todo = std::move(b.t);
    for (const T& t : todo) {
        std::vector<T> parts{t};
        for (const Zone& z : zones) {
            std::vector<T> next;
            for (const T& q : parts) {
                const Pt p[3] = {{b.v[q.a].x, b.v[q.a].y}, {b.v[q.b].x, b.v[q.b].y}, {b.v[q.c].x, b.v[q.c].y}};
                const double x0 = std::min({p[0][0], p[1][0], p[2][0]}), x1 = std::max({p[0][0], p[1][0], p[2][0]}), y0 = std::min({p[0][1], p[1][1], p[2][1]}), y1 = std::max({p[0][1], p[1][1], p[2][1]});
                if (x1 < z.box.MinX || x0 > z.box.MaxX || y1 < z.box.MinY || y0 > z.box.MaxY) { next.push_back(q); continue; }
                const Pt mid = (p[0] + p[1] + p[2]) * (1.0 / 3);
                bool cut = false;
                for (size_t i = 0, j = z.ring->size() - 1; i < z.ring->size() && !cut; j = i++) {
                    const Pt c = (*z.ring)[j], d = (*z.ring)[i];
                    if (std::max(c[0], d[0]) < x0 || std::min(c[0], d[0]) > x1 || std::max(c[1], d[1]) < y0 || std::min(c[1], d[1]) > y1) continue;
                    cut = crosses(p[0], p[1], c, d) || crosses(p[1], p[2], c, d) || crosses(p[2], p[0], c, d) || inside({{p[0], p[1], p[2]}}, d);
                }
                const double area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[1][1] - p[0][1]) * (p[2][0] - p[0][0]);
                if (!cut || std::fabs(area) < 1e-4) {  // whole (standing faces too: they go or stay by their middle)
                    if (inside({*z.ring}, mid)) ++dropped;
                    else next.push_back(q);
                    continue;
                }
                OGRPolygon tri;
                OGRLinearRing r;
                for (int i : {0, 1, 2, 0}) r.addPoint(p[i][0], p[i][1]);
                tri.addRing(&r);
                std::unique_ptr<OGRGeometry> rest(tri.Difference(z.g.get()));
                ++dropped;
                if (!rest) continue;
                auto corner = [&](Pt e) {
                    const double w1 = ((e[0] - p[0][0]) * (p[2][1] - p[0][1]) - (e[1] - p[0][1]) * (p[2][0] - p[0][0])) / area;
                    const double w2 = ((p[1][0] - p[0][0]) * (e[1] - p[0][1]) - (p[1][1] - p[0][1]) * (e[0] - p[0][0])) / area, w0 = 1 - w1 - w2;
                    const V &A = b.v[q.a], &B = b.v[q.b], &C = b.v[q.c];
                    V n = A;
                    n.x = e[0]; n.y = e[1];
                    n.h = A.h * w0 + B.h * w1 + C.h * w2;
                    n.u = float(A.u * w0 + B.u * w1 + C.u * w2);
                    n.v = float(A.v * w0 + B.v * w1 + C.v * w2);
                    b.v.push_back(n);
                    return uint32_t(b.v.size() - 1);
                };
                auto addPoly = [&](const OGRPolygon* poly) {
                    if (!poly->getExteriorRing() || poly->get_Area() < 1e-3) return;
                    std::vector<Line> rings{ringOf(poly->getExteriorRing())};
                    for (int i = 0; i < poly->getNumInteriorRings(); ++i) rings.push_back(ringOf(poly->getInteriorRing(i)));
                    std::vector<uint32_t> id;
                    std::vector<Pt> flat;
                    for (Line& l : rings) for (Pt& e : l) { id.push_back(corner(e)); flat.push_back(e); e = e - p[0]; }
                    const std::vector<uint32_t> idx = mapbox::earcut<uint32_t>(rings);
                    for (size_t i = 0; i + 2 < idx.size(); i += 3) {
                        T n{id[idx[i]], id[idx[i + 1]], id[idx[i + 2]], q.mat, q.lod};
                        const Pt a = flat[idx[i]], bb = flat[idx[i + 1]], c = flat[idx[i + 2]];
                        if (((bb[0] - a[0]) * (c[1] - a[1]) - (bb[1] - a[1]) * (c[0] - a[0]) > 0) != (area > 0)) std::swap(n.b, n.c);
                        next.push_back(n);
                    }
                };
                if (wkbFlatten(rest->getGeometryType()) == wkbPolygon) addPoly(rest->toPolygon());
                else if (OGR_GT_IsSubClassOf(wkbFlatten(rest->getGeometryType()), wkbGeometryCollection))
                    for (const OGRGeometry* part : *rest->toGeometryCollection())
                        if (wkbFlatten(part->getGeometryType()) == wkbPolygon) addPoly(part->toPolygon());
            }
            parts = std::move(next);
        }
        kept.insert(kept.end(), parts.begin(), parts.end());
    }
    b.t = std::move(kept);
    return dropped;
}

// Apron / helipad polygon: earcut, subdivided, draped; skirts along every ring.
void areaSurface(Builder& b, const AArea& a, double lift, int mat) {
    if (a.rings.empty() || a.rings[0].size() < 3) return;
    const Pt o = a.rings[0][0];
    std::vector<std::vector<std::array<double, 2>>> local;
    std::vector<Pt> flat;
    for (const Line& r : a.rings) {
        auto& lr = local.emplace_back();
        for (const Pt& p : r) { lr.push_back({p[0] - o[0], p[1] - o[1]}); flat.push_back(p); }
    }
    const std::vector<uint32_t> idx = mapbox::earcut<uint32_t>(local);
    for (size_t i = 0; i + 2 < idx.size(); i += 3) b.subdividedTri(flat[idx[i]], flat[idx[i + 1]], flat[idx[i + 2]], lift, mat, 0);
    for (size_t k = 0; k < a.rings.size(); ++k) {
        Line r = a.rings[k];
        // exterior counter-clockwise, holes clockwise: the outside of the pavement is then on the right
        const bool ccw = signedArea(r) > 0;
        if ((k == 0) != ccw) std::reverse(r.begin(), r.end());
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt p0 = r[i], p1 = r[(i + 1) % r.size()];
            const double l = len2(p1 - p0);
            if (l < 0.01) continue;
            const Pt out = Pt{(p1 - p0)[1], -(p1 - p0)[0]} * (kSkirtOut / l);
            const int n = std::max(1, int(std::ceil(l / kStep)));
            for (int j = 0; j < n; ++j) {
                const Pt a0 = p0 + (p1 - p0) * (double(j) / n), a1 = p0 + (p1 - p0) * (double(j + 1) / n);
                const Pt f0 = a0 + out, f1 = a1 + out;
                const uint32_t i0 = b.vert(a0, b.ground(a0) + lift), i1 = b.vert(a1, b.ground(a1) + lift),
                               o0 = b.vert(f0, b.ground(f0) - kSkirtDown), o1 = b.vert(f1, b.ground(f1) - kSkirtDown);
                // outer edge on the right of a0->a1: (o0, o1, i1, i0) is CCW from above
                b.tri(o0, o1, i1, mat);
                b.tri(o0, i1, i0, mat);
            }
        }
    }
}

// --- glTF ---------------------------------------------------------------------------------------------------------
struct TexInfo {
    std::string normal;  // normal map, or empty
    std::string file;
    double size = 4;
    std::array<float, 3> avg{0.1f, 0.1f, 0.1f};
};

// Soft noise in [0, 1], the same for every tile.
double smoothNoise(double x, double y) {
    auto at = [](long long i, long long j) {
        uint64_t h = uint64_t(i) * 0x9E3779B97F4A7C15ull ^ uint64_t(j) * 0xC2B2AE3D27D4EB4Full;
        h = (h ^ (h >> 31)) * 0xBF58476D1CE4E5B9ull;
        return double((h ^ (h >> 29)) & 0xFFFFFF) / double(0xFFFFFF);
    };
    const double fx = std::floor(x), fy = std::floor(y);
    double u = x - fx, v = y - fy;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
    const long long i = (long long)fx, j = (long long)fy;
    return (at(i, j) * (1 - u) + at(i + 1, j) * u) * (1 - v) + (at(i, j + 1) * (1 - u) + at(i + 1, j + 1) * u) * v;
}

std::vector<uint8_t> buildGlb(const Builder& b, const std::vector<std::array<double, 2>>& geo,
                              const std::vector<uint32_t>& tris, const std::map<int, TexInfo>& tex,
                              const std::string& assetPrefix, double lightStrength) {
    std::map<int, uint32_t> featureOf;
    std::vector<int> features;
    Vec3 center{0, 0, 0};
    size_t nv = 0;
    for (uint32_t ti : tris)
        for (uint32_t vi : {b.t[ti].a, b.t[ti].b, b.t[ti].c}) {
            const V& x = b.v[vi];
            if (!featureOf.count(x.feat)) { featureOf[x.feat] = uint32_t(features.size()); features.push_back(x.feat); }
            center = center + geodeticToEcef(geo[vi][0], geo[vi][1], x.h);
            ++nv;
        }
    center = center * (1.0 / double(nv));

    GltfBuilder g;
    const int sampler = tex.empty() ? -1 : g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, 10497, 10497);
    std::map<int, std::vector<uint32_t>> byMat;
    for (uint32_t ti : tris) byMat[b.t[ti].mat].push_back(ti);
    json prims = json::array();
    for (auto& [mat, list] : byMat) {
        std::vector<float> pos, nrm, uv, fid, col;
        std::vector<uint32_t> idx;
        std::map<uint32_t, uint32_t> local;
        auto it = tex.find(mat);
        const bool textured = it != tex.end() && !it->second.file.empty();
        const double ts = it != tex.end() ? it->second.size : 1.0;
        // world-metre texture coordinates relative to a multiple of the texture size near the tile, so they stay
        // small (float precision) and continue seamlessly into the neighbouring tiles
        double bx = 1e300, by = 1e300;
        for (uint32_t ti : list) { bx = std::min(bx, b.v[b.t[ti].a].x); by = std::min(by, b.v[b.t[ti].a].y); }
        bx = std::floor(bx / ts) * ts;
        by = std::floor(by / ts) * ts;
        for (uint32_t ti : list)
            for (uint32_t vi : {b.t[ti].a, b.t[ti].b, b.t[ti].c}) {
                auto lt = local.find(vi);
                if (lt == local.end()) {
                    const V& x = b.v[vi];
                    const Vec3 p = toYUp(geodeticToEcef(geo[vi][0], geo[vi][1], x.h) - center);
                    const Enu f = enuFrame(geo[vi][0], geo[vi][1], 0);
                    const Vec3 n = toYUp(normalize(f.east * x.nx + f.north * x.ny + f.up * x.nz));
                    pos.insert(pos.end(), {float(p[0]), float(p[1]), float(p[2])});
                    nrm.insert(nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
                    // pavement: world metres (keeps the texture continuous across tiles), runways: (across, along)
                    const double u = x.uvExplicit ? x.u : x.x - bx, v = x.uvExplicit ? x.v : x.y - by;
                    uv.insert(uv.end(), {float(u / ts), float(v / ts)});
                    if (isPavement(mat)) {  // large, soft patches of older and newer surface, so the picture never reads as tiles
                        const double w = 0.55 * smoothNoise(x.x / 74, x.y / 74) + 0.45 * smoothNoise(x.x / 23 + 91, x.y / 23 - 37);
                        const float c = float((mat == MShoulder ? 0.62 : 0.80) + 0.20 * w);
                        col.insert(col.end(), {c, c * (mat == MShoulder ? 0.97f : 1.f), c * (mat == MShoulder ? 0.90f : 0.99f), 1.f});
                    } else if (isWear(mat)) col.insert(col.end(), {1.f, 1.f, 1.f, x.alpha});
                    fid.push_back(float(featureOf[x.feat]));
                    lt = local.emplace(vi, uint32_t(pos.size() / 3 - 1)).first;
                }
                idx.push_back(lt->second);
            }
        json m = {{"name", "airport_" + (mat < NumMats ? kMatNames[mat] : b.lights[mat - NumMats].name)}};
        auto colour = [](float r, float g2, float bb) { return json::array({r, g2, bb, 1.0}); };
        json pbr = {{"metallicFactor", 0.0}, {"roughnessFactor", 0.9}};
        // signs are lit from inside
        auto sign = [&](float r, float g2, float bb) {
            pbr["baseColorFactor"] = colour(r, g2, bb);
            pbr["roughnessFactor"] = 0.45;
            m["emissiveFactor"] = {r * 0.35f, g2 * 0.35f, bb * 0.35f};
        };
        switch (mat) {
            case MAsphalt: case MConcrete: case MShoulder:
                if (textured) pbr["baseColorTexture"] = {{"index", g.addTexture(g.addImageUri(assetPrefix + it->second.file), sampler)}};
                else pbr["baseColorFactor"] = colour(it != tex.end() ? it->second.avg[0] : 0.1f, it != tex.end() ? it->second.avg[1] : 0.1f, it != tex.end() ? it->second.avg[2] : 0.1f);
                if (textured && !it->second.normal.empty()) m["normalTexture"] = {{"index", g.addTexture(g.addImageUri(assetPrefix + it->second.normal), sampler)}};
                pbr["roughnessFactor"] = 0.95;
                m["extras"] = {{"cast_shadows", false}, {"surface_material", mat == MConcrete ? "concrete" : "asphalt"}};
                break;
            case MTyres0: case MTyres1: case MTyres2: case MOil: case MSeal0: case MSeal1:
                pbr["baseColorTexture"] = {{"index", g.addTexture(g.addImageUri(assetPrefix + it->second.file), sampler)}};
                pbr["roughnessFactor"] = 0.8;
                m["alphaMode"] = "BLEND";
                m["extras"] = {{"cast_shadows", false}, {"surface_material", "asphalt"}};
                break;
            case MPaintWhite: pbr["baseColorFactor"] = colour(0.8f, 0.8f, 0.78f); pbr["roughnessFactor"] = 0.6; m["extras"] = {{"cast_shadows", false}}; break;
            case MPaintYellow: pbr["baseColorFactor"] = colour(0.85f, 0.55f, 0.04f); pbr["roughnessFactor"] = 0.6; m["extras"] = {{"cast_shadows", false}}; break;
            case MMetal: pbr["baseColorFactor"] = colour(0.25f, 0.26f, 0.27f); pbr["metallicFactor"] = 0.6; pbr["roughnessFactor"] = 0.5; break;
            case MWindsock: pbr["baseColorFactor"] = colour(0.9f, 0.3f, 0.02f); break;
            case MSignRed: sign(0.55f, 0.02f, 0.02f); break;
            case MSignBlack: sign(0.012f, 0.012f, 0.012f); break;
            case MSignYellow: sign(0.85f, 0.52f, 0.02f); break;
            case MSignWhiteText: sign(0.85f, 0.85f, 0.85f); break;
            case MSignYellowText: sign(0.9f, 0.58f, 0.03f); break;
            case MSignBlackText: pbr["baseColorFactor"] = colour(0.01f, 0.01f, 0.01f); pbr["roughnessFactor"] = 0.5; break;
            default:
                m = lights::material(b.lights[mat - NumMats], lightStrength);
                m["name"] = "airport_" + b.lights[mat - NumMats].name;
                pbr = m["pbrMetallicRoughness"];
                g.useExtension("KHR_materials_emissive_strength");
        }
        m["pbrMetallicRoughness"] = pbr;
        json attrs = {{"POSITION", g.addVec3(pos, true)}, {"NORMAL", g.addVec3(nrm, false)}, {"_FEATURE_ID_0", g.addScalarF(fid)}};
        if (textured) attrs["TEXCOORD_0"] = g.addVec2(uv);
        if (textured && !it->second.normal.empty()) attrs["TANGENT"] = g.addVec4(computeTangents(pos, nrm, uv, idx));
        if (!col.empty()) attrs["COLOR_0"] = g.addVec4(col);
        prims.push_back({{"attributes", attrs},
                         {"indices", g.addIndices(idx, uint32_t(pos.size() / 3))},
                         {"material", g.addMaterial(m)},
                         {"mode", 4},
                         {"extensions",
                          {{"EXT_mesh_features",
                            {{"featureIds", json::array({{{"featureCount", features.size()}, {"attribute", 0},
                                                          {"propertyTable", 0}, {"label", "aeroway"}}})}}}}}});
    }
    std::vector<std::string> ids, kinds, aeroways, refs, names;
    std::vector<float> widths;
    for (int fi : features) {
        const Feature& f = b.features[fi];
        ids.push_back(f.osmId);
        aeroways.push_back(f.aeroway);
        kinds.push_back(f.kind);
        refs.push_back(f.ref);
        names.push_back(f.name);
        widths.push_back(float(f.width));
    }
    json schema = {{"id", "airport"},
                   {"classes",
                    {{"aeroway",
                      {{"name", "Airport feature"},
                       {"properties",
                        {{"osm_id", {{"type", "STRING"}}},
                         {"aeroway", {{"type", "STRING"}, {"description", "OSM aeroway=* (runway, taxiway, apron, navigationaid, ...)"}}},
                         {"kind", {{"type", "STRING"}, {"description", "what is drawn: runway, taxiway, apron, stand, holding_position:<type>, light:<type>, sign, windsock"}}},
                         {"ref", {{"type", "STRING"}}},
                         {"name", {{"type", "STRING"}}},
                         {"width", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m (pavement)"}}}}}}}}}};
    // empty string columns would be zero-length buffer views (invalid glTF): left out, as in roads
    auto anyText = [](const std::vector<std::string>& v) { return std::any_of(v.begin(), v.end(), [](auto& s) { return !s.empty(); }); };
    json props = {{"osm_id", g.stringColumn(ids)}, {"aeroway", g.stringColumn(aeroways)}, {"kind", g.stringColumn(kinds)},
                  {"width", g.floatColumn(widths)}};
    if (anyText(refs)) props["ref"] = g.stringColumn(refs);
    if (anyText(names)) props["name"] = g.stringColumn(names);
    g.doc()["extensions"]["EXT_structural_metadata"] = {
        {"schema", schema},
        {"propertyTables", json::array({{{"class", "aeroway"}, {"count", features.size()}, {"properties", props}}})}};
    g.useExtension("EXT_mesh_features");
    g.useExtension("EXT_structural_metadata");
    const int meshIdx = g.addMesh({{"name", "airport"}, {"primitives", prims}});
    const Vec3 c = toYUp(center);
    g.addNode({{"mesh", meshIdx}, {"translation", {c[0], c[1], c[2]}}});
    return g.toGlb();
}

// The colour OSM gives a light, else the usual one of its kind.
lights::Colour lightColour(const std::string& colour, const std::string& kind) {
    const std::string c = colour.substr(0, colour.find(';'));
    if (c == "green") return lights::kGreen;
    if (c == "red") return lights::kRed;
    if (c == "blue") return lights::kBlue;
    if (c == "yellow" || c == "amber" || c == "orange") return lights::kYellow;
    if (c == "white") return lights::kWhite;
    if (kind == "txc" || kind == "rwt") return lights::kGreen;
    if (kind == "txe") return lights::kBlue;
    return lights::kWhite;
}
const char* colourName(const lights::Colour& c) {
    return c == lights::kGreen ? "green" : c == lights::kRed ? "red" : c == lights::kBlue ? "blue" : c == lights::kYellow ? "yellow" : "white";
}

// Places the airport's lights: which way each lamp shines, in which colour, and the group a client switches it with
// ("airport/<code>/<runway>/edge" ...; <code> is the aerodrome's ref, <runway> its two numbers, the lower first).
// The lamps go in the coarse tiles (seen from ~9 km, as lights are; Godot-Digital-Twin draws them as sprites a few
// pixels wide), their housings and stalks in the detail ones.
class LightPlacer {
public:
    // raised: how much higher than the terrain the ground is that a lamp stands on (paved shoulders).
    LightPlacer(Builder& b, const std::vector<AArea>& areas, std::function<double(Pt)> raised) : b_(b), areas_(areas), raised_(std::move(raised)) {}

    std::string airportGroup(Pt p) const {
        const AArea* named = nullptr;
        for (const AArea& a : areas_) {
            if (a.aeroway != "aerodrome") continue;
            if (inside(a.rings, p)) return "airport/" + (a.ref.empty() ? std::string("airport") : a.ref);
            if (!named && !a.ref.empty()) named = &a;
        }
        return "airport/" + (named ? named->ref : std::string("airport"));
    }
    std::string runwayGroup(const Runway& r) const {
        std::string name;
        if (r.des[0] && r.des[1]) {
            std::array<std::string, 2> d{r.des[0]->text(), r.des[1]->text()};
            std::sort(d.begin(), d.end());
            name = d[0] + "-" + d[1];
        } else {
            name = r.ref.empty() ? "runway" : r.ref;
            std::replace(name.begin(), name.end(), '/', '-');
        }
        return airportGroup(r.c.at(r.c.length() / 2, 0)) + "/" + name;
    }

    // A lamp that shines to all sides.
    void around(Pt p, double lift, lights::Colour colour, const std::string& group) {
        const int mat = b_.light({std::string("light_") + colourName(colour), colour, lights::strengthOf(colour), group});
        const double g = ground(p);
        if (lift > 0) return lamp([&] { b_.prism(p, g + lift - 0.02, g + lift + 0.05, 0.2, 6, mat); });  // flush in the pavement
        b_.prism(p, g - 0.1, g + 0.23, 0.03, 4, MMetal);
        lamp([&] { b_.prism(p, g + 0.23, g + 0.35, 0.1, 6, mat); });
    }
    // A lamp whose lens faces `facing`: flush in pavement (lift > 0) or `height` m above the ground on a stalk.
    void beam(Pt p, double lift, double height, Pt facing, lights::Colour colour, const std::string& group,
              std::array<double, 2> spread, double tilt, double intensity = 1.0) {
        Light l{std::string("light_") + colourName(colour), colour, lights::strengthOf(colour), group, spread};
        l.intensity = intensity;
        const double r = lift > 0 ? 0.07 : 0.09, h = ground(p) + (lift > 0 ? lift + 0.06 : height - 0.08);
        lamp([&] { b_.lens(p + facing * 0.09, h, facing, tilt, r, b_.light(l)); });
    }
    void housing(Pt p, double lift, double height) {
        const double g = ground(p);
        if (lift > 0) return b_.prism(p, g + lift - 0.02, g + lift + 0.13, 0.085, 8, MMetal);
        b_.prism(p, g - 0.1, g + height - 0.18, height > 1 ? 0.05 : 0.03, 4, MMetal);
        b_.prism(p, g + height - 0.18, g + height, 0.085, 8, MMetal);
    }

    // Edge, centreline and threshold lights show each way what a pilot who comes that way must see (ICAO Annex 14,
    // 5.3.9 to 5.3.12): yellow edges on the last 600 m (or third), red ones before a displaced threshold; a centreline red
    // and white from 900 m before the end and red from 300 m; green thresholds, red ends.
    void edge(const Runway& r, Pt p, double lift) {
        const double s = std::get<0>(r.c.project(p));
        housing(p, lift, 0.35);
        for (int end : {0, 1}) {
            const double left = remaining(r, end, s);
            const auto colour = beforeThreshold(r, end, s) ? lights::kRed
                                : left < std::min(600.0, usable(r) / 3) ? lights::kYellow : lights::kWhite;
            beam(p, lift, 0.35, towards(r, end, s), colour, runwayGroup(r) + "/edge", {60, 25}, 3.5);
        }
    }
    void centreline(const Runway& r, Pt p, double lift) {
        const double s = std::get<0>(r.c.project(p));
        housing(p, std::max(lift, 0.01), 0);
        for (int end : {0, 1}) {
            const double left = remaining(r, end, s);
            const bool red = left < 300 || (left < 900 && int(std::floor(left / 30.0)) % 2 == 0);
            beam(p, std::max(lift, 0.01), 0, towards(r, end, s), red ? lights::kRed : lights::kWhite, runwayGroup(r) + "/centreline",
                 {15, 10}, 3.5);
        }
    }
    void threshold(const Runway& r, Pt p, double lift) {
        const double s = std::get<0>(r.c.project(p));
        const int end = std::fabs(s - r.thr[0]) < std::fabs(s - r.thr[1]) ? 0 : 1;
        housing(p, lift, 0.35);
        beam(p, lift, 0.35, towards(r, end, s), lights::kGreen, runwayGroup(r) + "/threshold", {30, 15}, 4.0, 1.5);
        if (std::fabs(r.thr[end] - (end == 0 ? r.usableStart : r.usableEnd)) < 30)  // not at a displaced threshold
            beam(p, lift, 0.35, towards(r, 1 - end, s), lights::kRed, runwayGroup(r) + "/threshold", {30, 15}, 3.0);
    }
    void wingBar(const Runway& r, Pt p, double lift) {  // beside the threshold, green only
        const double s = std::get<0>(r.c.project(p));
        housing(p, lift, 0.35);
        beam(p, lift, 0.35, towards(r, std::fabs(s - r.thr[0]) < std::fabs(s - r.thr[1]) ? 0 : 1, s), lights::kGreen, runwayGroup(r) + "/threshold", {30, 15}, 4.0, 1.5);
    }
    void touchdown(const Runway& r, Pt p, double lift) {
        const double s = std::get<0>(r.c.project(p));
        housing(p, std::max(lift, 0.01), 0);
        beam(p, std::max(lift, 0.01), 0, towards(r, std::fabs(s - r.thr[0]) < std::fabs(s - r.thr[1]) ? 0 : 1, s), lights::kWhite, runwayGroup(r) + "/touchdown", {15, 10}, 5.0);
    }
    void approach(const Runway& r, Pt p, double lift, lights::Colour colour) {
        const double s = std::get<0>(r.c.project(p));
        const int end = std::fabs(s - r.thr[0]) < std::fabs(s - r.thr[1]) ? 0 : 1;
        housing(p, lift, 1.5);
        beam(p, lift, 1.5, towards(r, end, s), colour, runwayGroup(r) + "/approach", {25, 15}, 5.0, 2.0);
    }

    // A PAPI: four units in a line across, 9 m apart, the nearest 15 m from the runway's edge, on the `side` (1: to the
    // left of the chain) of the runway at position s, for the pilots who land on `end`. Each unit is white from above
    // its angle and red from below; on the 3 degree slope the two next to the runway are red and the other two white.
    void papi(const Runway& r, int end, double s, int side, const std::vector<Pt>& mapped = {}) {
        static constexpr double kAngles[4] = {3.5, 3.0 + 1.0 / 6, 3.0 - 1.0 / 6, 2.5};  // from the runway outwards
        const Pt facing = towards(r, end, s);
        for (int i = 0; i < 4; ++i) {
            const Pt p = mapped.size() == 4 ? mapped[i] : r.c.at(s, side * (r.width / 2 + 15 + 9 * i));
            const double g = ground(p);
            const Pt across = leftOf(facing);
            b_.box(p, across, 0.75, 0.55, g + 0.35, g + 0.85, MMetal);
            for (double x : {-0.55, 0.55})
                for (double y : {-0.35, 0.35}) b_.prism(p + across * x + facing * y, g - 0.1, g + 0.35, 0.03, 4, MMetal);
            Light l{"light_papi_" + std::to_string(i + 1), {1.0f, 0.98f, 0.92f}, 8.0, runwayGroup(r) + "/papi", {10, 8}, lights::kRed};
            l.intensity = 4.0;  // 15,000 cd and more
            lamp([&] { b_.lens(p + facing * 0.57, g + 0.62, facing, kAngles[i], 0.16, b_.light(l)); });
        }
    }

private:
    double ground(Pt p) { return b_.ground(p) + raised_(p); }
    template <typename Fn>
    void lamp(Fn&& draw) { const int lod = b_.lod; b_.lod = 0; draw(); b_.lod = lod; }
    static double usable(const Runway& r) { return r.usableEnd - r.usableStart; }
    // For a pilot who lands on `end` and is at s: the way back to where they came from (a lamp for them faces it), the
    // runway left, and whether the threshold is still ahead.
    static Pt towards(const Runway& r, int end, double s) { return end == 0 ? r.c.dir(s) * -1.0 : r.c.dir(s); }
    static double remaining(const Runway& r, int end, double s) { return end == 0 ? r.usableEnd - s : s - r.usableStart; }
    static bool beforeThreshold(const Runway& r, int end, double s) { return end == 0 ? s < r.thr[0] - 5 : s > r.thr[1] + 5; }

    Builder& b_;
    const std::vector<AArea>& areas_;
    std::function<double(Pt)> raised_;
};

}  // namespace

int runAirport(const AirportOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "airport";
    fs::remove_all(out);

    // Read the aeroway tables.
    std::vector<ALine> lines;
    std::vector<AArea> areas;
    std::vector<APoint> points;
    {
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        if (OGRLayer* l = db->GetLayerByName("osm_aeroways"))
            for (auto& f : *l) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString) continue;
                ALine a{text(f.get(), "osm_id"), text(f.get(), "aeroway"), text(f.get(), "ref"), text(f.get(), "name"),
                        text(f.get(), "surface"), text(f.get(), "runway"), field(f.get(), "width", 0), {}};
                const OGRLineString* ls = g->toLineString();
                for (int i = 0; i < ls->getNumPoints(); ++i) a.line.push_back({ls->getX(i), ls->getY(i)});
                lines.push_back(std::move(a));
            }
        if (OGRLayer* l = db->GetLayerByName("osm_aeroway_areas"))
            for (auto& f : *l) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g) continue;
                auto addPoly = [&](const OGRPolygon* p) {
                    AArea a{text(f.get(), "osm_id"), text(f.get(), "aeroway"), text(f.get(), "ref"), text(f.get(), "name"), {}};
                    a.rings.push_back(ringOf(p->getExteriorRing()));
                    for (int i = 0; i < p->getNumInteriorRings(); ++i) a.rings.push_back(ringOf(p->getInteriorRing(i)));
                    areas.push_back(std::move(a));
                };
                if (wkbFlatten(g->getGeometryType()) == wkbPolygon) addPoly(g->toPolygon());
                else if (wkbFlatten(g->getGeometryType()) == wkbMultiPolygon)
                    for (const OGRPolygon* p : *g->toMultiPolygon()) addPoly(p);
            }
        if (OGRLayer* l = db->GetLayerByName("osm_aeroway_points"))
            for (auto& f : *l) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g || wkbFlatten(g->getGeometryType()) != wkbPoint) continue;
                points.push_back({text(f.get(), "osm_id"), text(f.get(), "aeroway"), text(f.get(), "ref"), text(f.get(), "kind"),
                                  text(f.get(), "colour"), {g->toPoint()->getX(), g->toPoint()->getY()}});
            }
        GDALClose(db);
    }
    if (lines.empty() && areas.empty()) {
        std::printf("airport: no aeroway features in the workspace (re-run the fetcher's build step osm if it has an "
                    "airport), layer not written\n");
        return 0;
    }

    // Textures: the road set's asphalt and concrete (assets/textures/textures.json road_surfaces).
    std::map<int, TexInfo> tex;
    fs::path texDir;
    if (!o.textures.empty() && fs::exists(o.textures / "textures.json")) {
        const json j = readJsonFile(o.textures / "textures.json");
        for (auto [mat, name] : {std::pair{int(MAsphalt), "asphalt"}, std::pair{int(MConcrete), "concrete"}}) {
            if (!j.contains("road_surfaces") || !j["road_surfaces"].contains(name)) continue;
            const json& s = j["road_surfaces"][name];
            const auto& c = s.at("avg_color_linear");
            tex[mat] = {"", s.at("file").get<std::string>(), s.at("size_m")[0].get<double>() * o.textureScale,
                        {c[0].get<float>(), c[1].get<float>(), c[2].get<float>()}};
        }
        texDir = o.textures;
    }
    // The airport's own set where there is one: larger pictures with seams, sealed cracks and slab joints, and the wear.
    if (!o.textures.empty() && fs::exists(o.textures / "airport" / "airport.json")) {
        const json j = readJsonFile(o.textures / "airport" / "airport.json");
        for (auto [mat, name] : {std::pair{int(MAsphalt), "asphalt"}, std::pair{int(MConcrete), "concrete"}, std::pair{int(MTyres0), "tyres_0"},
                                 std::pair{int(MTyres1), "tyres_1"}, std::pair{int(MTyres2), "tyres_2"}, std::pair{int(MOil), "oil"},
                                 std::pair{int(MSeal0), "seal_0"}, std::pair{int(MSeal1), "seal_1"}}) {
            if (!j.contains(name)) continue;
            const json& t = j[name];
            tex[mat] = {t.value("normal", std::string()), t.at("file").get<std::string>(), t.value("size_m", 1.0), {0.1f, 0.1f, 0.1f}};
        }
        texDir = o.textures;
    }
    const bool worn = tex.count(MTyres0) && tex.count(MTyres1) && tex.count(MTyres2) && tex.count(MOil) && tex.count(MSeal0) && tex.count(MSeal1);
    if (!tex.count(MAsphalt)) tex[MAsphalt] = {"", "", 4, {0.06f, 0.06f, 0.06f}};
    if (!tex.count(MConcrete)) tex[MConcrete] = {"", "", 4, {0.38f, 0.38f, 0.38f}};
    tex[MShoulder] = tex[MAsphalt];

    Sampler sampler(ws);
    DemCache dem(sampler);
    Builder b(dem);
    std::map<std::string, size_t> counts;

    // Aprons and helipads (coarse).
    b.lod = 0;
    for (const AArea& a : areas) {
        if (a.aeroway != "apron" && a.aeroway != "helipad") continue;
        b.feat = b.addFeature({a.osmId, a.aeroway, a.ref, a.aeroway, a.name, 0});
        areaSurface(b, a, kLiftApron, MConcrete);
        ++counts[a.aeroway];
        if (a.aeroway == "helipad") {  // white H, 9 m tall, in the middle (north up)
            double cx = 0, cy = 0;
            for (const Pt& p : a.rings[0]) { cx += p[0]; cy += p[1]; }
            const Pt c{cx / a.rings[0].size(), cy / a.rings[0].size()};
            for (const auto& pl : ap::glyph('H'))
                b.stroke(c + Pt{(pl[0][0] - 0.5) * 5, (pl[0][1] - 0.5) * 9}, c + Pt{(pl[1][0] - 0.5) * 5, (pl[1][1] - 0.5) * 9}, 1.2,
                         kLiftApron + 0.05, MPaintWhite);
        }
    }

    // Taxiway pavement (coarse).
    std::vector<const ALine*> taxi;
    std::vector<Strip> strips;
    for (const ALine& l : lines)
        if ((l.aeroway == "taxiway" || l.aeroway == "taxilane") && l.line.size() >= 2) {
            const double w = l.width > 0 ? l.width : (l.aeroway == "taxiway" ? 23.0 : 15.0);
            b.feat = b.addFeature({l.osmId, l.aeroway, l.ref, l.aeroway, l.name, w});
            const int mat = l.surface == "concrete" ? MConcrete : MAsphalt;
            ribbon(b, l.line, w, kLiftTaxiway, mat);
            if (w >= 22 && len2(l.line.back() - l.line.front()) > 1) ribbon(b, l.line, w + 2 * kShoulder, kLiftShoulder, MShoulder, false);
            strips.push_back({&l, w / 2, true, b.feat, mat});
            taxi.push_back(&l);
            ++counts["taxiway"];
        }

    // Runways: pavement and markings (coarse).
    std::vector<Runway> runways = buildRunways(lines, points);
    for (Runway& r : runways) {
        r.feature = b.feat = b.addFeature({r.osmId, "runway", r.ref, "runway", "", r.width});
        RunwayPainter rp(b, r);
        rp.pavement(r.surface == "concrete" ? MConcrete : MAsphalt);
        rp.markings();
        if (worn) rp.wear();
        std::printf("airport: runway %s, %.0f x %.0f m, thresholds at %.0f and %.0f m (%s / %s)\n", r.ref.c_str(),
                    r.c.length(), r.width, r.thr[0], r.thr[1], r.des[0] ? r.des[0]->text().c_str() : "?",
                    r.des[1] ? r.des[1]->text().c_str() : "?");
    }
    // Fillets where taxiways meet taxiways or runways (a runway way takes its runway's width).
    for (const ALine& l : lines) {
        if ((l.aeroway != "runway" && l.aeroway != "stopway") || l.line.size() < 2) continue;
        for (const Runway& r : runways)
            if (std::get<2>(r.c.project((l.line.front() + l.line.back()) * 0.5)) < 5.0) {
                strips.push_back({&l, r.width / 2, false, r.feature, MAsphalt});
                break;
            }
    }
    std::vector<FilletArea> filletAreas;
    counts["fillet"] = fillets(b, strips, filletAreas);
    auto onRunway = [&](Pt p, double margin) {
        for (const Runway& r : runways) {
            const auto [s, t, d] = r.c.project(p);
            if (std::fabs(t) <= r.width / 2 + margin && s > 0 && s < r.c.length()) return &r;
        }
        return (const Runway*)nullptr;
    };
    struct Box { double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300; };
    std::vector<Box> taxiBox;
    for (const ALine* l : taxi) {
        Box q;
        for (const Pt& p : l->line) { q.x0 = std::min(q.x0, p[0]); q.y0 = std::min(q.y0, p[1]); q.x1 = std::max(q.x1, p[0]); q.y1 = std::max(q.y1, p[1]); }
        taxiBox.push_back(q);
    }
    auto taxiWidth = [](const ALine* l) { return l->width > 0 ? l->width : (l->aeroway == "taxiway" ? 23.0 : 15.0); };
    // on a taxiway, a fillet, or (margin) within so many metres of a taxiway's edge
    auto onTaxiway = [&](Pt p, double margin, double atLeast = 0) {
        for (size_t k = 0; k < taxi.size(); ++k) {
            const ALine* l = taxi[k];
            if (taxiWidth(l) < atLeast) continue;
            const double hw = taxiWidth(l) / 2 + margin;
            const Box& q = taxiBox[k];
            if (p[0] < q.x0 - hw || p[0] > q.x1 + hw || p[1] < q.y0 - hw || p[1] > q.y1 + hw) continue;
            for (size_t i = 0; i + 1 < l->line.size(); ++i) {
                const Pt a = l->line[i], d = l->line[i + 1] - a;
                const double ll = dot2(d, d);
                if (ll < 1e-9) continue;
                const double u = std::clamp(dot2(p - a, d) / ll, 0.0, 1.0);
                if (len2(p - (a + d * u)) <= hw) return true;
            }
        }
        return false;
    };
    auto onFillet = [&](Pt p) {
        for (const FilletArea& f : filletAreas)
            if (len2(p - f.ring[0]) < 150 && inside({f.ring}, p)) return true;
        return false;
    };
    auto onApron = [&](Pt p) {
        for (const AArea& a : areas)
            if ((a.aeroway == "apron" || a.aeroway == "helipad") && inside(a.rings, p)) return true;
        return false;
    };
    auto paved = [&](Pt p) { return onRunway(p, 0) || onTaxiway(p, 0) || onFillet(p) || onApron(p); };
    // the lower, paved shoulders
    auto shoulderLift = [&](Pt p) {
        if (paved(p)) return 0.0;
        const Runway* r = onRunway(p, kShoulder);
        if (r && r->width >= 40) return kLiftShoulder;
        return onTaxiway(p, kShoulder, 22) ? kLiftShoulder : 0.0;
    };
    auto surfaceLift = [&](Pt p) {
        if (onRunway(p, 0)) return kLiftRunway;
        for (const AArea& a : areas)
            if ((a.aeroway == "apron" || a.aeroway == "helipad") && inside(a.rings, p)) return kLiftApron;
        if (onTaxiway(p, 0) || onFillet(p)) return kLiftTaxiway;
        return 0.0;
    };

    // --- detail (fine): taxiway centrelines, stand lines, holding positions, signs, lights, windsocks ---
    b.lod = 1;
    for (const ALine* l : taxi) {
        b.feat = b.addFeature({l->osmId, l->aeroway, l->ref, "taxiway_centreline", l->name, 0});
        // densify, drop the parts on a runway, draw the rest
        Line run;
        auto flush = [&] { if (run.size() >= 2) b.polyline(run, kYellowWidth, kLiftPaint, MPaintYellow); run.clear(); };
        for (size_t i = 0; i + 1 < l->line.size(); ++i) {
            const Pt a = l->line[i], c = l->line[i + 1];
            const int k = std::max(1, int(std::ceil(len2(c - a) / 2.0)));
            for (int j = (i == 0 ? 0 : 1); j <= k; ++j) {
                const Pt p = a + (c - a) * (double(j) / k);
                if (onRunway(p, 0.5)) flush();
                else run.push_back(p);
            }
        }
        flush();
    }
    for (const ALine& l : lines)
        if (l.aeroway == "parking_position" && l.line.size() >= 2) {
            b.feat = b.addFeature({l.osmId, l.aeroway, l.ref, "stand", l.name, 0});
            b.polyline(l.line, kYellowWidth, kLiftPaint, MPaintYellow);
            ++counts["stand_lines"];
        }

    // Edges of the taxiways: a double yellow line along the free ones, going round the fillets.
    std::vector<std::pair<Pt, Pt>> edgeSpots;  // every kEdgeLight metres, a little outside the line; and the way along
    auto edgeLine = [&](const Line& run, double shift) {  // shift: the pavement is on the left (+) or on the right (-)
        if (run.size() < 2) return;
        Line inner;
        double walked = kEdgeLight / 2;
        for (size_t i = 0; i < run.size(); ++i) {
            const Pt d = unit(i + 1 < run.size() ? run[i + 1] - run[i] : run[i] - run[i - 1]);
            inner.push_back(run[i] + leftOf(d) * (shift > 0 ? 0.32 : -0.32));
            if (i) walked += len2(run[i] - run[i - 1]);
            if (walked >= kEdgeLight) {
                walked = 0;
                edgeSpots.push_back({run[i] - leftOf(d) * (shift > 0 ? 1.8 : -1.8), d});
            }
        }
        b.polyline(run, 0.15, kLiftPaint, MPaintYellow);
        b.polyline(inner, 0.15, kLiftPaint, MPaintYellow);
    };
    for (const ALine* l : taxi) {
        const double hw = taxiWidth(l) / 2;
        if (hw < 7) continue;
        b.feat = b.addFeature({l->osmId, l->aeroway, l->ref, "taxiway_edge", l->name, 0});
        Chain c{l->line, {}};
        c.init();
        const double L = c.length();
        if (L < 4) continue;
        const int n = int(std::ceil(L / 2.5));
        for (int side : {1, -1}) {
            Line run;
            for (int i = 0; i <= n; ++i) {
                const double at = L * i / n;
                const Pt p = c.at(at, side * (hw - 0.3));
                if (paved(c.at(at, side * (hw + 0.4))) || onRunway(p, 1)) { edgeLine(run, -side); run.clear(); }
                else if (run.empty() || dot2(p - run.back(), c.dir(at)) > 0.2) run.push_back(p);  // (not backwards inside a bend)
            }
            edgeLine(run, -side);
        }
    }
    for (const FilletArea& f : filletAreas) {
        b.feat = f.feat;
        Line run;
        double turn = 0;
        for (size_t i = 1; i < f.ring.size(); ++i) {
            const Pt out = unit(f.centre - f.ring[i]);
            if (i + 1 < f.ring.size()) turn += (f.ring[i + 1] - f.ring[i])[0] * out[1] - (f.ring[i + 1] - f.ring[i])[1] * out[0];
            if (paved(f.ring[i] + out * 0.4) || onRunway(f.ring[i], 1)) { edgeLine(run, turn > 0 ? -1 : 1); run.clear(); }
            else run.push_back(f.ring[i] - out * 0.3);
        }
        edgeLine(run, turn > 0 ? -1 : 1);
    }
    if (worn) {  // tyre tracks and oil along the taxiways
        std::mt19937 rng(7);
        std::uniform_real_distribution<double> u(0, 1);
        b.lod = 0;
        for (const ALine* l : taxi) {
            Chain c{l->line, {}};
            c.init();
            const double L = c.length(), hw = taxiWidth(l) / 2;
            b.feat = b.addFeature({l->osmId, l->aeroway, l->ref, "wear", l->name, 0});
            for (int i = 0, n = int(L / 16); i < n; ++i) {
                const double at = L * u(rng);
                const bool seal = u(rng) < 0.3, oil = !seal && u(rng) < 0.12;
                const double hl = seal ? 3 + 3 * u(rng) : oil ? 0.8 + u(rng) : 7 + 9 * u(rng), half = seal || oil ? hl : 0.9 + 1.4 * u(rng);
                const double t = seal ? (2 * u(rng) - 1) * std::max(0.0, hw - hl - 0.5) : oil ? u(rng) - 0.5 : (u(rng) < 0.5 ? -1 : 1) * (2.2 + 1.8 * u(rng));
                if (at < hl || at > L - hl || half + std::fabs(t) > hw - 0.4) continue;
                if (len2(c.at(at + hl, 0) - c.at(at - hl, 0)) < 1.985 * hl) continue;  // a bend
                if (onRunway(c.at(at, 0), hl)) continue;
                b.picture(c.at(at, t), c.dir(at), hl, half, kLiftWear, seal ? MSeal0 + int(2 * u(rng)) : oil ? int(MOil) : MTyres0 + int(3 * u(rng)),
                          seal ? 0.5 + 0.4 * u(rng) : 0.2 + 0.35 * u(rng));
            }
        }
        b.lod = 1;
    }

    // What the map does not have is worked out: lights, holding positions, windsocks (airport_lights.hpp).
    const Obstacles obstacles = Obstacles::load(ws);
    size_t worked = 0;
    std::vector<const Runway*> bars;  // without a PAPI in the map
    {
        std::vector<APoint> more;
        for (const Runway& r : runways) {
            ap::RunwayFrame f{r.usableStart, r.usableEnd, {r.thr[0], r.thr[1]}, r.width};
            std::set<std::string> have;
            for (const APoint& p : points) {
                const auto [at, t, dist] = r.c.project(p.p);
                if (dist < 1000 && std::fabs(t) < 200) have.insert(p.aeroway == "papi" ? "papi" : p.aeroway == "windsock" ? "windsock" : p.kind);
            }
            if (f.length() >= 700)
                for (const ap::Lamp& q : ap::runwayLights(f)) {
                    if (have.count(std::string(q.kind) == "rwb" ? "rwt" : q.kind)) continue;
                    // (the chain ends at the stopways: approach lights go on straight)
                    const double at = std::clamp(q.s, 0.0, r.c.length() - 1e-6);
                    const Pt d = r.c.dir(at), p = r.c.at(at, q.t) + d * (q.s - at);
                    if (std::string(q.kind) == "als" && obstacles.near(p, 2.5)) continue;
                    more.push_back({"", "navigationaid", r.ref, q.kind, "", p});
                }
            if (f.length() >= 700 && r.width >= 29 && !have.count("papi")) bars.push_back(&r);
            // aircraft wait before the runway: where a taxiway comes nearer than the holding distance
            if (r.width >= 18) {
                std::vector<std::pair<Pt, const ALine*>> best;
                double full = ap::holdDistance(f);
                for (double hold : {full, full * 0.83, full * 0.67, full * 0.5}) {
                    std::vector<std::pair<Pt, const ALine*>> found;
                    for (const ALine* l : taxi) {
                        Chain c{l->line, {}};
                        c.init();
                        double before = std::get<2>(r.c.project(l->line.front()));
                        for (double at = 1; at < c.length(); at += 1) {
                            const Pt p = c.at(at, 0);
                            const double now = std::get<2>(r.c.project(p));
                            if ((before < hold) != (now < hold) && std::fabs(std::get<1>(r.c.project(p))) > hold * 0.9) found.push_back({p, l});
                            before = now;
                        }
                    }
                    if (found.size() > best.size()) best = found;
                }
                for (auto& [p, l] : best) {
                    bool mapped = false;
                    for (const APoint& q : points) mapped |= q.aeroway == "holding_position" && q.kind.find("runway") != std::string::npos && len2(q.p - p) < 80;
                    for (const APoint& q : more) mapped |= q.aeroway == "holding_position" && len2(q.p - p) < 20;
                    if (!mapped) more.push_back({"", "holding_position", l->ref, "runway", "", p});
                }
            }
            if (!have.count("windsock"))
                for (int end = 0; end < 2; ++end) {
                    const int dir = end == 0 ? 1 : -1;
                    for (int side : {1, -1}) {
                        const Pt p = r.c.at(std::clamp(r.thr[end] + dir * 330.0, 0.0, r.c.length() - 1e-6), dir * side * (r.width / 2 + 60));
                        if (paved(p) || shoulderLift(p) > 0 || onTaxiway(p, 15) || obstacles.near(p, 8)) continue;
                        more.push_back({"", "windsock", "", "windsock", "", p});
                        break;
                    }
                }
        }
        bool blue = false;
        for (const APoint& p : points) blue |= p.kind == "txe" || p.kind == "txc";
        if (!blue)
            for (auto& [p, d] : edgeSpots)
                if (!paved(p) && !onRunway(p, 6)) more.push_back({"", "navigationaid", "", "txe", "blue", p});
        worked = more.size();
        points.insert(points.end(), more.begin(), more.end());
    }
    counts["worked_out"] = worked;

    // A sign: a row of lit panels on short legs, read by a pilot moving along `dir`. It is moved outwards while it
    // would stand on pavement.
    std::vector<Pt> signs;
    auto signAt = [&](Pt c, Pt dir, Pt outward, const std::vector<ap::SignPanel>& panels) {
        const double gh = 0.62, gw = 0.36, gap = 0.14, pad = 0.26;
        double len = 0;
        for (const auto& q : panels) len += q.text.size() * (gw + gap) - gap + 2 * pad;
        c = c + outward * (len / 2);
        auto blocked = [&](Pt q) {
            for (double t : {-len / 2 - 0.5, 0.0, len / 2 + 0.5}) if (paved(q + leftOf(dir) * t) || shoulderLift(q + leftOf(dir) * t) > 0) return true;
            return false;
        };
        for (int k = 0; k < 4 && blocked(c); ++k) c = c + outward * 6.0;
        if (blocked(c) || obstacles.near(c, 4)) return false;
        for (const Pt& q : signs) if (len2(q - c) < 14) return false;
        signs.push_back(c);
        const Pt across = leftOf(dir);
        const double g = b.ground(c), h0 = g + 0.35, h1 = h0 + 1.05;
        b.box(c + dir * 0.02, across, len / 2 + 0.05, 0.13, h0 - 0.05, h1 + 0.05, MMetal);
        for (double t : {-len / 2 + 0.3, len / 2 - 0.3}) b.prism(c + across * t, g - 0.2, h0, 0.05, 6, MMetal);
        const Pt right = across * -1.0, back = dir * -1.0;
        double x = -len / 2;
        for (const auto& q : panels) {
            const double w = q.text.size() * (gw + gap) - gap + 2 * pad;
            const Pt m = c + right * (x + w / 2);
            const int plate = q.look == 'M' ? MSignRed : q.look == 'L' ? MSignBlack : MSignYellow;
            b.box(m - dir * 0.12, across, w / 2 - 0.012, 0.02, h0, h1, plate);
            const int ink = q.look == 'M' ? MSignWhiteText : q.look == 'L' ? MSignYellowText : MSignBlackText;
            b.faceText(q.text, m - dir * 0.146, back, h0 + (1.05 - gh) / 2, gh, gw, 0.085, gap, ink);
            if (q.look == 'L') {  // a thin frame
                for (double e : {0.07, 1.05 - 0.07}) b.face(m - dir * 0.145, back, -w / 2 + 0.07, w / 2 - 0.07, h0 + e - 0.015, h0 + e + 0.015, ink);
                for (double e : {-w / 2 + 0.07, w / 2 - 0.07}) b.face(m - dir * 0.145, back, e - 0.015, e + 0.015, h0 + 0.07, h0 + 0.98, ink);
            }
            x += w;
        }
        return true;
    };

    // Holding positions on the nearest taxiway.
    for (const APoint& p : points) {
        if (p.aeroway != "holding_position") continue;
        const ALine* best = nullptr;
        Pt dir{1, 0};
        double bd = 4.0;
        for (const ALine* l : taxi)
            for (size_t i = 0; i + 1 < l->line.size(); ++i) {
                const Pt a = l->line[i], d = l->line[i + 1] - a;
                const double ll = dot2(d, d);
                if (ll < 1e-9) continue;
                const double u = std::clamp(dot2(p.p - a, d) / ll, 0.0, 1.0);
                const double dist = len2(p.p - (a + d * u));
                if (dist < bd) { bd = dist; best = l; dir = unit(d); }
            }
        if (!best) { ++counts["holding_positions_without_taxiway"]; continue; }
        const double w = best->width > 0 ? best->width : 23.0, hw = w / 2;
        // toward the runway: the side whose point 30 m away is closer to a runway centreline
        auto runwayDist = [&](Pt q) {
            double m = 1e300;
            for (const Runway& r : runways) m = std::min(m, std::get<2>(r.c.project(q)) - r.width / 2);
            return m;
        };
        if (runwayDist(p.p + dir * 30) > runwayDist(p.p - dir * 30)) dir = dir * -1.0;
        const Pt across = leftOf(dir);
        const std::string type = p.kind.empty() ? "intermediate" : p.kind;
        b.feat = b.addFeature({p.osmId, "holding_position", p.ref, "holding_position:" + type, "", w});
        auto bar = [&](double off, bool dashed, double lw) {
            const Pt c = p.p + dir * off;
            if (dashed) b.dashed(c - across * hw, c + across * hw, lw, 1.0, 1.0, kLiftPaint, MPaintYellow);
            else b.stroke(c - across * hw, c + across * hw, lw, kLiftPaint, MPaintYellow, false);
        };
        const bool runwayHold = type.find("runway") != std::string::npos;
        if (runwayHold) {
            // pattern A: two solid lines on the taxiway side, two dashed toward the runway
            bar(-0.75, false, kYellowWidth); bar(-0.15, false, kYellowWidth);
            bar(0.45, true, kYellowWidth); bar(1.05, true, kYellowWidth);
        } else if (type == "ILS") {
            // pattern B: a ladder
            bar(-0.9, false, kYellowWidth); bar(0.9, false, kYellowWidth);
            for (double t = -hw + 1; t <= hw - 1; t += 3) {
                const Pt c = p.p + across * t;
                b.stroke(c - dir * 0.9, c + dir * 0.9, kYellowWidth, kLiftPaint, MPaintYellow, false);
            }
        } else {
            bar(0, true, kYellowWidth);
        }
        ++counts["holding_" + type];
        // mandatory sign (red, white designators) on both sides of a runway hold
        if (runwayHold && !runways.empty()) {
            const Runway* rw = nullptr;
            double rd = 1e300;
            for (const Runway& r : runways) { const double d = std::get<2>(r.c.project(p.p)); if (d < rd) { rd = d; rw = &r; } }
            if (rw && rw->des[0] && rw->des[1] && rd < 600) {
                // designators in the order the pilot sees the runway ends: left one first
                const Pt left = leftOf(dir);
                const Pt e0 = rw->c.at(rw->thr[0], 0), e1 = rw->c.at(rw->thr[1], 0);
                const bool firstIs0 = dot2(e0 - p.p, left) > dot2(e1 - p.p, left);
                const std::string label = (firstIs0 ? rw->des[0] : rw->des[1])->text() + "-" + (firstIs0 ? rw->des[1] : rw->des[0])->text();
                b.feat = b.addFeature({p.osmId, "holding_position", label, "sign", "", 0});
                for (int side : {-1, 1}) {
                    // the taxiway's own name stands outside of the runway's
                    std::vector<ap::SignPanel> panels{{label, 'M'}};
                    if (!best->ref.empty()) panels.insert(side > 0 ? panels.begin() : panels.end(), {best->ref, 'L'});
                    signAt(p.p + across * (side * (hw + kShoulder + 3)) - dir * 1.0, dir, across * double(side), panels);
                }
                ++counts["signs"];
            }
        }
    }

    // Direction signs before the junctions of taxiways that have names.
    {
        struct Arm { const ALine* l; size_t i; int step; Pt d; double reach; };
        std::map<std::pair<long long, long long>, std::vector<Arm>> nodes;
        for (const ALine* l : taxi) {
            if (l->ref.empty() || l->ref.size() > 4) continue;
            for (size_t i = 0; i < l->line.size(); ++i)
                for (int step : {-1, 1}) {
                    if ((step < 0 && i == 0) || (step > 0 && i + 1 == l->line.size())) continue;
                    double reach = 0;
                    for (size_t k = i; k + step < l->line.size(); k += step) reach += len2(l->line[k + step] - l->line[k]);
                    nodes[{std::llround(l->line[i][0] * 100), std::llround(l->line[i][1] * 100)}].push_back({l, i, step, unit(l->line[i + step] - l->line[i]), reach});
                }
        }
        for (auto& [key, arms] : nodes) {
            std::set<std::string> refs;
            for (const Arm& a : arms) refs.insert(a.l->ref);
            const Pt node{key.first / 100.0, key.second / 100.0};
            if (refs.size() < 2 || onRunway(node, 60)) continue;
            for (const Arm& a : arms) {
                double widest = 0;
                for (const Arm& o : arms) if (&o != &a) widest = std::max(widest, taxiWidth(o.l) / 2);
                const double back = std::min(widest + 32, a.reach - 1);
                if (back < widest + 6) continue;
                Line own;
                for (size_t k = a.i; k < a.l->line.size(); k += a.step) own.push_back(a.l->line[k]);
                Chain c{own, {}};
                c.init();
                const Pt dir = c.dir(back) * -1.0;  // toward the junction
                std::vector<std::pair<std::string, double>> others;
                for (const Arm& o : arms) {
                    if (&o == &a || o.l->ref == a.l->ref) continue;
                    others.push_back({o.l->ref, std::atan2(dir[0] * o.d[1] - dir[1] * o.d[0], dot2(dir, o.d))});
                }
                const Pt p = c.at(back, 0);
                if (onRunway(p, 60)) continue;
                b.feat = b.addFeature({"", "taxiway", a.l->ref, "sign", "", 0});
                if (signAt(p + leftOf(dir) * (taxiWidth(a.l) / 2 + kShoulder + 2.5), dir, leftOf(dir), ap::directionSign(a.l->ref, others))) ++counts["direction_signs"];
            }
        }
    }

    // Lights and windsocks.
    LightPlacer placer(b, areas, shoulderLift);
    auto nearestRunway = [&](Pt p) {
        const Runway* best = nullptr;
        double bd = 1500.0;
        for (const Runway& r : runways) {
            // beyond the ends too: the approach lights
            const Pt e0 = r.c.p.front(), e1 = r.c.p.back(), d = unit(e1 - e0);
            const double along = dot2(p - e0, d), across = std::fabs(dot2(p - e0, leftOf(d)));
            const double dist = std::hypot(across * 3, std::max({0.0, -along, along - len2(e1 - e0)}));
            if (dist < bd) { bd = dist; best = &r; }
        }
        return best;
    };
    std::vector<const APoint*> papis;
    for (const APoint& p : points) {
        if (p.aeroway == "windsock") {
            b.feat = b.addFeature({p.osmId, "windsock", p.ref, "windsock", "", 0});
            const double g = b.ground(p.p);
            b.prism(p.p, g, g + 6, 0.06, 6, MMetal);
            // sock: a tapered tube from the mast top, toward the north-east
            const Pt d = unit(Pt{1, 1});
            const Pt n = leftOf(d);
            const int sides = 12;
            const double len = 3.6, r0 = 0.45, r1 = 0.2, h = g + 5.7;
            // five bands, orange and white, the end hanging a little
            for (int band = 0; band < 5; ++band) {
                std::vector<uint32_t> a, c;
                auto ring = [&](std::vector<uint32_t>& to, double u) {
                    const double r = r0 + (r1 - r0) * u;
                    for (int i = 0; i <= sides; ++i) {
                        const double ang = 2 * std::numbers::pi * i / sides, cs = std::cos(ang), sn = std::sin(ang);
                        to.push_back(b.vert(p.p + d * (0.1 + len * u) + n * (r * cs), h - 0.7 * u * u + r * sn, {float(n[0] * cs), float(n[1] * cs), float(sn)}));
                    }
                };
                ring(a, band / 5.0);
                ring(c, (band + 1) / 5.0);
                const int mat = band % 2 ? MPaintWhite : MWindsock;
                for (int i = 0; i < sides; ++i) {
                    b.tri(a[i], c[i], c[i + 1], mat);
                    b.tri(a[i], c[i + 1], a[i + 1], mat);
                    b.tri(a[i], c[i + 1], c[i], mat);  // inside, so the open tube reads from every side
                    b.tri(a[i], a[i + 1], c[i + 1], mat);
                }
            }
            ++counts["windsocks"];
            continue;
        }
        if (p.aeroway != "navigationaid" && p.aeroway != "papi") continue;
        const std::string kind = p.aeroway == "papi" ? "papi" : p.kind;
        b.feat = b.addFeature({p.osmId, p.aeroway, p.ref, "light:" + kind, "", 0});
        const double lift = surfaceLift(p.p);
        const Runway* r = nearestRunway(p.p);
        if (kind == "papi" && r) { papis.push_back(&p); continue; }  // drawn below, a bar at a time
        if (kind == "rwe" && r) placer.edge(*r, p.p, lift);
        else if (kind == "rwc" && r) placer.centreline(*r, p.p, lift);
        else if (kind == "rwt" && r) placer.threshold(*r, p.p, lift);
        else if (kind == "als" && r) placer.approach(*r, p.p, lift, lightColour(p.colour, kind));
        else if (kind == "rwb" && r) placer.wingBar(*r, p.p, lift);
        else if (kind == "tdz" && r) placer.touchdown(*r, p.p, lift);
        else placer.around(p.p, lift, lightColour(p.colour, kind), placer.airportGroup(p.p) + (kind.starts_with("tx") ? "/taxiway" : "/other"));
        ++counts["light_" + kind];
    }
    // PAPI: mapped as one point for the bar or as one for each unit
    while (!papis.empty()) {
        const APoint& first = *papis.front();
        const Runway& r = *nearestRunway(first.p);
        const auto [s, t, d] = r.c.project(first.p);
        const int side = t >= 0 ? 1 : -1;
        std::vector<Pt> bar;
        std::erase_if(papis, [&](const APoint* q) {
            if (nearestRunway(q->p) != &r) return false;
            const auto [qs, qt, qd] = r.c.project(q->p);
            if (std::fabs(qs - s) > 30 || (qt >= 0 ? 1 : -1) != side) return false;
            bar.push_back(q->p);
            return true;
        });
        std::sort(bar.begin(), bar.end(), [&](Pt a, Pt c) { return std::fabs(std::get<1>(r.c.project(a))) < std::fabs(std::get<1>(r.c.project(c))); });
        b.feat = b.addFeature({first.osmId, first.aeroway, first.ref, "light:papi", "", 0});
        placer.papi(r, std::fabs(s - r.thr[0]) < std::fabs(s - r.thr[1]) ? 0 : 1, s, side, bar);
        ++counts["papi"];
    }

    // The detailed districts bring their own pavement, paint and signs.
    std::vector<std::vector<Pt>> footprints;
    for (const District& d : loadDistricts(ws)) footprints.insert(footprints.end(), d.footprints.begin(), d.footprints.end());
    if (!footprints.empty()) std::printf("airport: leaving out what lies in the detailed districts, %zu triangles\n", leaveOut(b, footprints));

    // PAPI where the map has none: left of the runway at the aiming point, else on the right.
    for (const Runway* r : bars)
        for (int end : {0, 1}) {
            const int dir = end == 0 ? 1 : -1;
            const double s = r->thr[end] + dir * ap::touchdownLayout(r->thr[1] - r->thr[0], r->width).aimingStart;
            for (int side : {dir, -dir}) {
                bool free = true;
                for (int i = 0; i < 4; ++i) {
                    const Pt p = r->c.at(s, side * (r->width / 2 + 15 + 9 * i));
                    free = free && !paved(p) && shoulderLift(p) == 0 && !obstacles.near(p, 3);
                }
                if (!free) continue;
                b.feat = b.addFeature({"", "navigationaid", r->ref, "light:papi", "", 0});
                placer.papi(*r, end, s, side);
                ++counts["papi"];
                break;
            }
        }

    // --- tiles ---
    Projector proj(ws);
    std::vector<std::array<double, 2>> geo(b.v.size());
    for (size_t i = 0; i < b.v.size(); ++i) {
        double x = b.v[i].x, y = b.v[i].y;
        proj.toGeo(x, y);
        geo[i] = {x, y};
    }
    std::map<std::pair<int, TileId>, std::vector<uint32_t>> tiles;  // (lod, tile)
    for (uint32_t i = 0; i < b.t.size(); ++i) {
        const T& t = b.t[i];
        const double lon = (geo[t.a][0] + geo[t.b][0] + geo[t.c][0]) / 3, lat = (geo[t.a][1] + geo[t.b][1] + geo[t.c][1]) / 3;
        if (!ws.aoiBuffered.contains(lon, lat)) continue;
        tiles[{t.lod, tileAt(t.lod == 0 ? kCoarseLevel : kFineLevel, lon, lat)}].push_back(i);
    }
    if (tiles.empty()) {
        std::printf("airport: nothing inside the AOI, layer not written\n");
        return 0;
    }
    fs::create_directories(out);
    if (!texDir.empty()) {
        fs::create_directories(out / "assets" / "roads");
        for (auto& [m, ti] : tex)
            for (const std::string& f : {ti.file, ti.normal}) {
                if (f.empty()) continue;
                fs::create_directories((out / "assets" / f).parent_path());
                fs::copy_file(texDir / f, out / "assets" / f, fs::copy_options::overwrite_existing);
            }
        if (fs::exists(texDir / "LICENSE.txt")) fs::copy_file(texDir / "LICENSE.txt", out / "assets" / "LICENSE.txt");
    }
    std::vector<std::pair<std::pair<int, TileId>, std::vector<uint32_t>>> jobs(tiles.begin(), tiles.end());
    std::vector<Region> regions(jobs.size());
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    parallelFor(jobs.size(), threads, [&](size_t i, unsigned) {
        const auto& [key, tris] = jobs[i];
        writeFile(out / (key.second.path() + ".glb"), buildGlb(b, geo, tris, tex, "../../assets/", o.lightStrength));
        Region r;
        for (uint32_t ti : tris)
            for (uint32_t vi : {b.t[ti].a, b.t[ti].b, b.t[ti].c}) {
                r.addRect({geo[vi][0], geo[vi][1], geo[vi][0], geo[vi][1]});
                r.addHeight(b.v[vi].h);
            }
        r.lo -= 1.0;
        r.hi += 1.0;
        regions[i] = r;
    });

    // Tree: root -> per level-14 tile a contentless parent (error kFarError: nothing beyond ~9 km)
    //   -> the coarse content (pavement, runway markings; error kNearError, refine ADD)
    //   -> level-16 detail tiles (lines, holds, signs, light fixtures; the lamps are in the coarse content).
    struct Group { Region region; json coarse; json fine = json::array(); };
    std::map<TileId, Group> groups;
    for (size_t i = 0; i < jobs.size(); ++i) {
        const auto& [lod, id] = jobs[i].first;
        Group& g = groups[lod == 0 ? id : id.ancestor(kCoarseLevel)];
        g.region.add(regions[i]);
        json node = {{"boundingVolume", regions[i].toJson()}, {"geometricError", 0.0}, {"content", {{"uri", id.path() + ".glb"}}}};
        if (lod == 0) g.coarse = node;
        else g.fine.push_back(node);
    }
    Region total;
    json children = json::array();
    for (auto& [id, g] : groups) {
        total.add(g.region);
        json near = {{"boundingVolume", g.region.toJson()}, {"geometricError", kNearError}, {"refine", "ADD"}};
        if (!g.coarse.is_null()) near["content"] = g.coarse["content"];
        if (!g.fine.empty()) near["children"] = g.fine;
        children.push_back({{"boundingVolume", g.region.toJson()}, {"geometricError", kFarError}, {"refine", "REPLACE"},
                            {"children", json::array({near})}});
    }
    const double rootErr = std::max(2.0 * kFarError, total.diagonalM());
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"}, {"children", children}};
    json cj = json::object();
    for (auto& [k, n] : counts) cj[k] = n;
    json extras = {{"layer", "airport"}, {"material", "airport"}, {"runways", runways.size()}, {"counts", cj},
                   {"coarse_level", kCoarseLevel}, {"fine_level", kFineLevel}, {"far_error", kFarError}, {"near_error", kNearError},
                   {"textured", !texDir.empty()}};
    if (!texDir.empty()) extras["credits"] = json::array({"Pavement textures: ambientCG (ambientcg.com), CC0 1.0"});
    writeJson(out / "tileset.json", tilesetDoc(root, rootErr, extras), 1);
    std::printf("airport: %zu runways, %zu taxiways;", runways.size(), counts["taxiway"]);
    for (auto& [k, n] : counts)
        if (k != "taxiway") std::printf(" %s %zu;", k.c_str(), n);
    std::printf(" %zu triangles in %zu tiles, %.1fs\n", b.t.size(), jobs.size(), timer.seconds());
    return 0;
}

}  // namespace st
