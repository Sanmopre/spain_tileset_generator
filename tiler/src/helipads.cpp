// tiler helipads: where helicopters land. Input: helipads and sea_platforms (the build step helipads says what is where, how high and
// how large). On roofs a deck on columns above the parapets and machines, with a safety net around it and stairs; on the ground a slab;
// clearings and mountain sites with painted stones only; at sea a whole oil or gas platform with its helideck. Markings and lights after EASA
// CS-HPT-DSN chapter F and ICAO Annex 14 II: white line around the landing area, H (red on a white cross for hospitals), yellow touchdown circle,
// green lights at most 5 m apart, a lit windsock.
#include <cmath>
#include <cstdio>
#include <mapbox/earcut.hpp>
#include <numbers>

#include "commands.hpp"
#include "district.hpp"
#include "industry_pen.hpp"
#include "lights.hpp"
#include "objmesh.hpp"
#include "plots.hpp"
#include "tunnels.hpp"
#include "vectors.hpp"

namespace st {

namespace {

using namespace industry;
using obj::V3;

const std::string kNetting = "wire_mesh#chain", kSock = "plastic#windsock", kLine = "road_paint", kSlab = "concrete", kDeckPlate = "painted_metal#deck";
const Rgb kPaintWhite{0.82f, 0.82f, 0.80f}, kPaintRed{0.55f, 0.03f, 0.03f}, kPaintYellow{0.80f, 0.55f, 0.04f}, kDeckGreen{0.07f, 0.13f, 0.09f}, kDeckGrey{0.16f, 0.17f, 0.18f},
    kLegs{0.72f, 0.46f, 0.05f}, kOrange{0.85f, 0.22f, 0.02f};
constexpr double kLift = 0.03;  // of paint over what it is painted on

struct Pad {
    std::string osmId, name, ref, place, label;
    Pt p{};
    double half = 8, angle = 0, inward = 0;
    double deck = NAN, roof = NAN;  // ellipsoidal
    bool hospital = false, lit = false;
    std::vector<Pt> outline;   // in the frame of the pad (x to the right of the way that the H is read, y along it), counter-clockwise
    std::array<double, 3> plane{0, 0, 0};  // height of the surface: a x + b y + c, ellipsoidal
    double low = 0;            // the lowest ground under it
    std::string group() const { return "heliport/" + (ref.empty() ? osmId : ref); }
    double at(double x, double y) const { return plane[0] * x + plane[1] * y + plane[2]; }
};
struct Platform {
    std::string id, name;
    Pt p{};
    double heading = 0, length = 50, width = 30, deck = 18, pad = 11, sea = 0;
    double top() const { return deck + 14; }      // the upper deck
    double helideck() const { return top() + 13.5; }
};

// Flat shapes that lie on a surface with a height of its own.
struct Painter {
    Pen& p;
    std::function<double(double, double)> z;
    double step = 1e9;  // m: lines are cut into pieces as long as this, to follow the ground

    void quad(const std::string& mat, const Pt& a, const Pt& b, const Pt& c, const Pt& d, const Rgb& col) {
        auto v = [&](const Pt& q) { return V3{q[0], q[1], z(q[0], q[1])}; };
        p.face(mat, v(a), v(b), v(c), v(d), col);
    }
    void line(const Pt& a, const Pt& b, double w, const Rgb& col) {
        const double dx = b[0] - a[0], dy = b[1] - a[1], l = std::hypot(dx, dy);
        if (l < 1e-6) return;
        const Pt n{-dy / l * w / 2, dx / l * w / 2};
        const int k = std::max(1, int(std::ceil(l / step)));
        for (int i = 0; i < k; ++i) {
            const Pt u{a[0] + dx * i / k, a[1] + dy * i / k}, v{a[0] + dx * (i + 1) / k, a[1] + dy * (i + 1) / k};
            quad(kLine, {u[0] - n[0], u[1] - n[1]}, {v[0] - n[0], v[1] - n[1]}, {v[0] + n[0], v[1] + n[1]}, {u[0] + n[0], u[1] + n[1]}, col);
        }
    }
    void letterH(double high, double stroke, const Rgb& col) {  // (ICAO: 3 m high, 1.8 m wide, strokes of 0.4 m, or larger)
        const double w = 0.6 * high / 2 - stroke / 2;
        line({-w, -high / 2}, {-w, high / 2}, stroke, col);
        line({w, -high / 2}, {w, high / 2}, stroke, col);
        line({-w + stroke / 2, 0}, {w - stroke / 2, 0}, stroke, col);
    }
    void ring(double inner, double width, const Rgb& col) {
        const int n = 48;
        for (int i = 0; i < n; ++i) {
            const double a = 2 * kPi * i / n, b = 2 * kPi * (i + 1) / n, r = inner + width;
            quad(kLine, {inner * std::cos(a), inner * std::sin(a)}, {r * std::cos(a), r * std::sin(a)}, {r * std::cos(b), r * std::sin(b)}, {inner * std::cos(b), inner * std::sin(b)}, col);
        }
    }
};

// The outline moved inwards by d (outwards: negative), corner by corner.
std::vector<Pt> inset(const std::vector<Pt>& r, double d) {
    std::vector<Pt> out;
    const size_t n = r.size();
    for (size_t i = 0; i < n; ++i) {
        const Pt &a = r[(i + n - 1) % n], &b = r[i], &c = r[(i + 1) % n];
        const double l0 = std::max(1e-9, std::hypot(b[0] - a[0], b[1] - a[1])), l1 = std::max(1e-9, std::hypot(c[0] - b[0], c[1] - b[1]));
        const Pt n0{-(b[1] - a[1]) / l0, (b[0] - a[0]) / l0}, n1{-(c[1] - b[1]) / l1, (c[0] - b[0]) / l1};
        const double k = std::max(0.3, 1 + n0[0] * n1[0] + n0[1] * n1[1]);
        out.push_back({b[0] + (n0[0] + n1[0]) / k * d, b[1] + (n0[1] + n1[1]) / k * d});
    }
    return out;
}

// Points along a closed line, at most `most` apart, at every corner too.
std::vector<Pt> along(const std::vector<Pt>& r, double most) {
    std::vector<Pt> out;
    double since = 1e9;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt &a = r[i], &b = r[(i + 1) % r.size()];
        const double l = std::hypot(b[0] - a[0], b[1] - a[1]);
        const int n = std::max(1, int(std::ceil(l / most)));
        for (int k = 0; k < n; ++k) {
            if (since + 1e-6 >= (l / n < most * 0.6 ? most * 0.75 : 0)) { out.push_back({a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n}); since = 0; }
            since += l / n;
        }
    }
    return out;
}

void plate(Pen& p, const Pad& pad, const std::string& mat, const Rgb& col, double bottom, const std::string& side, const Rgb& sideColour) {
    const std::vector<std::vector<Pt>> rings{pad.outline};
    const auto idx = mapbox::earcut<uint32_t>(rings);
    obj::Part& part = p.m.part(mat);
    std::vector<uint32_t> v;
    const V3 n = obj::unit(p.dir({-pad.plane[0], -pad.plane[1], 1}));
    for (const Pt& q : pad.outline) v.push_back(p.m.vert(part, p.at(q[0], q[1], pad.at(q[0], q[1])), n, col, {q[0], -q[1]}));
    for (size_t i = 0; i + 2 < idx.size(); i += 3) {
        const Pt &a = pad.outline[idx[i]], &b = pad.outline[idx[i + 1]], &c = pad.outline[idx[i + 2]];
        const bool up = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) > 0;
        part.idx.insert(part.idx.end(), {v[idx[i]], v[idx[i + (up ? 1 : 2)]], v[idx[i + (up ? 2 : 1)]]});
    }
    for (size_t i = 0; i < pad.outline.size(); ++i) {
        const Pt &a = pad.outline[i], &b = pad.outline[(i + 1) % pad.outline.size()];
        const double za = pad.at(a[0], a[1]), zb = pad.at(b[0], b[1]);
        p.face(side, {a[0], a[1], std::isfinite(bottom) ? bottom : za - 0.35}, {b[0], b[1], std::isfinite(bottom) ? bottom : zb - 0.35}, {b[0], b[1], zb}, {a[0], a[1], za}, sideColour);
    }
}

// Pole with a sock: 2.4 m long and 0.6 m wide at its mouth, in five bands of orange and white.
void windsock(Pen& p, const V3& foot, double high, bool lit) {
    p.column("steel", foot, {foot[0], foot[1], foot[2] + high}, 0.06, 0.04, kPaintWhite, 8);
    const V3 top = p.at(foot[0], foot[1], foot[2] + high - 0.35);
    const double d = std::numbers::sqrt2 / 2;
    obj::Part& part = p.m.part(kSock);
    const int sides = 12;
    for (int band = 0; band < 5; ++band) {
        uint32_t first[2][2];
        for (int inside = 0; inside < 2; ++inside)
            for (int end = 0; end < 2; ++end)
                for (int i = 0; i <= sides; ++i) {
                    const double u = (band + end) / 5.0, r = 0.3 - 0.15 * u, a = 2 * kPi * i / sides, c = std::cos(a), s = std::sin(a), out = 0.08 + 2.4 * u;
                    const double e = d * out - d * r * c, n = d * out + d * r * c, k = inside ? -1 : 1;
                    const uint32_t v = p.m.vert(part, {top[0] + e, top[1] + n, top[2] - 0.5 * u * u + r * s}, {-d * c * k, d * c * k, s * k}, band % 2 ? kPaintWhite : kOrange, {e, n});
                    if (!i) first[inside][end] = v;
                }
        for (uint32_t i = 0; i < uint32_t(sides); ++i) {
            const uint32_t a = first[0][0] + i, b = first[0][1] + i, c = first[1][0] + i, e = first[1][1] + i;
            part.idx.insert(part.idx.end(), {a, b, b + 1, a, b + 1, a + 1, c, e + 1, e, c, c + 1, e + 1});
        }
    }
    if (lit) {  // a lamp on an arm that shines on it
        p.rod("steel", {foot[0], foot[1], foot[2] + high}, {foot[0], foot[1], foot[2] + high + 0.5}, 0.02, kPaintWhite);
        p.box("aluminium", foot[0], foot[1], foot[2] + high + 0.5, 0.2, 0.2, 0.1, kGalvanised);
    }
}
V3 sockPlace(const Pad& pad) {  // beside the stairs, outside the net
    if (pad.place == "roof" || pad.place == "sea") {
        const double a = (pad.inward + 38) * kPi / 180, r = pad.half + 2.3;
        // (along the edge of a square the same place is farther from the middle)
        const double s = std::max(std::abs(std::sin(a)), std::abs(std::cos(a)));
        const double out = pad.outline.size() < 8 ? r / s : r;
        return {out * std::sin(a), out * std::cos(a), pad.plane[2] - 0.6};
    }
    double reach = 0;
    for (const Pt& q : pad.outline) reach = std::max(reach, std::hypot(q[0], q[1]));
    const double r = reach + std::max(4.0, pad.half * 0.5);
    return {r * 0.7071, r * 0.7071, pad.low - 0.3};
}

void markings(Pen& p, const Pad& pad, const std::function<double(double, double)>& z, double step) {
    Painter paint{p, z, step};
    const double D = std::clamp(2 * pad.half / 1.05, 8.0, 24.0);          // the largest helicopter that fits
    const std::vector<Pt> edge = inset(pad.outline, 0.30);
    for (size_t i = 0; i < edge.size(); ++i) {                            // the white line around it
        const Pt &a = pad.outline[i], &b = pad.outline[(i + 1) % edge.size()], &c = edge[(i + 1) % edge.size()], &d = edge[i];
        paint.quad(kLine, a, b, c, d, kPaintWhite);
    }
    const double h = std::clamp(pad.half * 0.42, 3.0, 4.5), ring = std::max(0.25 * D + 0.1, pad.hospital ? 1.5 * h * 1.06 : h * 0.72);
    if (pad.hospital) {                                                   // a cross of five squares, the H in its middle
        const double s = h;
        paint.quad(kLine, {-1.5 * s, -s / 2}, {1.5 * s, -s / 2}, {1.5 * s, s / 2}, {-1.5 * s, s / 2}, kPaintWhite);
        paint.quad(kLine, {-s / 2, s / 2}, {s / 2, s / 2}, {s / 2, 1.5 * s}, {-s / 2, 1.5 * s}, kPaintWhite);
        paint.quad(kLine, {-s / 2, -1.5 * s}, {s / 2, -1.5 * s}, {s / 2, -s / 2}, {-s / 2, -s / 2}, kPaintWhite);
        Painter over{p, [&](double x, double y) { return z(x, y) + 0.02; }, step};
        over.letterH(h * 0.94, 0.14 * h, kPaintRed);
    } else {
        paint.letterH(h, 0.14 * h, kPaintWhite);
    }
    if (ring + 0.5 < pad.half - 0.4) paint.ring(ring, 0.5, kPaintYellow);
}

void emitPad(obj::Mesh& far, obj::Mesh& near, const Pad& pad, DemCache& dem) {
    Pen p(far, pad.p, 0, pad.angle), n(near, pad.p, 0, pad.angle);
    auto ground = [&](double x, double y) {
        const V3 q = p.at(x, y, 0);
        const double h = dem.ell(q[0], q[1]);
        return std::isfinite(h) ? h : pad.low;
    };
    const V3 sock = sockPlace(pad);
    if (pad.place == "field") {  // nothing is built: the H and the corners are laid out with whitewashed stones
        Painter paint{p, [&](double x, double y) { return ground(x, y) + 0.12; }, 0.7};
        paint.letterH(std::clamp(pad.half * 0.5, 3.0, 6.0), 0.6, kPaintWhite);
        int k = 0;
        for (const Pt& q : along(pad.outline, 2.5)) {
            const double s = 0.32 + 0.14 * ((hashOf(pad.osmId, k++) % 100) / 100.0), g = ground(q[0], q[1]);
            p.lathe("stone", q[0], q[1], {{s, g - 0.1}, {s * 0.95, g + 0.14}, {s * 0.55, g + 0.28}, {0, g + 0.32}}, kPaintWhite, 7, true);
        }
        windsock(p, {sock[0], sock[1], ground(sock[0], sock[1]) - 0.3}, 6.3, false);
        return;
    }
    const bool raised = pad.place == "roof" || pad.place == "sea";
    if (raised) plate(p, pad, kDeckPlate, pad.hospital || pad.place == "sea" ? kDeckGreen : kDeckGrey, NAN, kPaint, kPaintWhite);
    else plate(p, pad, kSlab, kConcrete, pad.low - 0.6, kSlab, kConcrete);
    markings(p, pad, [&](double x, double y) { return pad.at(x, y) + kLift; }, 1e9);
    if (!pad.label.empty()) n.text(pad.label, {0, -pad.half * 0.72, pad.plane[2] + kLift + 0.01}, {1, 0, 0}, {0, 1, 0}, 1.1, kPaintWhite);

    const double z = pad.plane[2];
    for (const Pt& q : along(inset(pad.outline, -0.12), 4.6)) n.column("aluminium", {q[0], q[1], pad.at(q[0], q[1]) - 0.1}, {q[0], q[1], pad.at(q[0], q[1]) + 0.12}, 0.09, 0.07, kGalvanised, 8);
    if (!raised) {
        windsock(p, {sock[0], sock[1], ground(sock[0], sock[1]) - 0.3}, 6.3, pad.lit);
        return;
    }
    // under the deck: girders both ways and columns down to the roof
    const double under = z - 0.35;
    auto inside = [&](double x, double y) { return inRings(std::vector<std::vector<Pt>>{pad.outline}, Pt{x, y}); };
    const int bays = std::max(2, int(std::lround(pad.half / 2.4)));
    for (int i = -bays; i <= bays; ++i) {
        const double c = pad.half * 0.94 * i / bays;
        double reach = 0;
        while (reach + 0.3 < pad.half * 1.5 && inside(c, reach + 0.3) && inside(c, -reach - 0.3) && inside(reach + 0.3, c) && inside(-reach - 0.3, c)) reach += 0.3;
        if (reach < 1) continue;
        (i % 2 ? n : p).bar(kPaint, {c, -reach, under - 0.15}, {c, reach, under - 0.15}, 0.16, 0.3, kGalvanised);
        if (i % 2 == 0) p.bar(kPaint, {-reach, c, under - 0.45}, {reach, c, under - 0.45}, 0.22, 0.34, kGalvanised);
    }
    const double stand = pad.half * 0.66;
    if (std::isfinite(pad.roof))
        for (double x : {-stand, 0.0, stand})
            for (double y : {-stand, 0.0, stand}) p.column(kPaint, {x, y, pad.roof - 1.2}, {x, y, under - 0.3}, 0.16, 0.16, kGalvanised, 10, false);

    // the safety net: 1.5 m wide, its outer edge no higher than the deck; open where the stairs come up
    const double w = (pad.inward - 0.0) * kPi / 180;
    const Pt to{std::sin(w), std::cos(w)}, across{to[1], -to[0]};
    auto stairs = [&](const Pt& q) { return q[0] * to[0] + q[1] * to[1] > 0 && std::abs(q[0] * across[0] + q[1] * across[1]) < 1.0; };
    const std::vector<Pt> in = pad.outline, out = inset(pad.outline, -1.5);
    for (size_t i = 0; i < in.size(); ++i) {
        const Pt &a = in[i], &b = in[(i + 1) % in.size()], &c = out[(i + 1) % in.size()], &d = out[i];
        const int k = std::max(1, int(std::lround(std::hypot(b[0] - a[0], b[1] - a[1]) / 1.25)));
        auto mix = [](const Pt& u, const Pt& v, double f) { return Pt{u[0] + (v[0] - u[0]) * f, u[1] + (v[1] - u[1]) * f}; };
        for (int j = 0; j < k; ++j) {
            const double f = double(j) / k, g = double(j + 1) / k;
            const Pt a0 = mix(a, b, f), a1 = mix(a, b, g), b0 = mix(d, c, f), b1 = mix(d, c, g);
            n.rod("steel", {a0[0], a0[1], z - 0.3}, {b0[0], b0[1], z - 0.05}, 0.03, kGalvanised);
            if (stairs(mix(a0, a1, 0.5))) continue;
            p.face(kNetting, {a0[0], a0[1], z - 0.28}, {b0[0], b0[1], z - 0.06}, {b1[0], b1[1], z - 0.06}, {a1[0], a1[1], z - 0.28}, {0.5f, 0.52f, 0.5f});
            p.rod("steel", {b0[0], b0[1], z - 0.05}, {b1[0], b1[1], z - 0.05}, 0.03, kGalvanised);
        }
    }
    // stairs from a landing at the edge down to the roof, along the edge's outward direction
    double reach = 0;
    while (reach < 3 * pad.half && inside(to[0] * reach, to[1] * reach)) reach += 0.1;
    const double foot = std::isfinite(pad.roof) && pad.place == "roof" ? pad.roof : z - 3.4, drop = z - foot;
    auto at = [&](double r, double s, double h) { return V3{to[0] * r + across[0] * s, to[1] * r + across[1] * s, h}; };
    const V3 side{across[0], across[1], 0};
    p.stairs(at(reach, 0, z - 0.05), at(reach + drop * 1.35, 0, foot), side, 1.2, kGalvanised, false);
    for (double s : {-0.6, 0.6}) n.railing({at(reach + 1.3, s, z - 0.05 - 1.3 / 1.35), at(reach + drop * 1.35, s, foot)}, kLegs, 1.6);  // (nothing stands higher than the deck beside it)
    windsock(p, sock, 5.2, true);
    n.bar(kPaint, {sock[0] * 0.7, sock[1] * 0.7, under - 0.45}, {sock[0], sock[1], under - 0.3}, 0.14, 0.14, kGalvanised);
    // foam monitor and its chest beside the landing
    n.box(kPaint, to[0] * (reach + 1.0) + across[0] * 1.9, to[1] * (reach + 1.0) + across[1] * 1.9, z - 1.1, 0.8, 0.8, 0.9, kPaintRed);
    n.rod("steel", at(reach + 1.0, 1.9, z - 3.0), at(reach + 1.0, 1.9, z - 1.1), 0.07, kGalvanised);
}

void padLamps(std::vector<lights::Lamp>& out, const Pad& pad) {
    obj::Mesh none;
    const Pen p(none, pad.p, 0, pad.angle);
    const V3 sock = sockPlace(pad);
    const double top = sock[2] + (pad.place == "roof" || pad.place == "sea" ? 5.2 : 6.0);
    lights::Light green{"helipad_perimeter", lights::kGreen, lights::strengthOf(lights::kGreen), pad.group() + "/perimeter"};
    green.hours = "night";
    green.intensity = 0.06;  // some 30 cd: a runway lamp has hundreds
    if (pad.lit)
        for (const Pt& q : along(inset(pad.outline, -0.12), 4.6)) out.push_back({p.at(q[0], q[1], pad.at(q[0], q[1]) + 0.16), 0.08, green});
    lights::Light white{"windsock_light", lights::kWhite, 3.0, pad.group() + "/windsock"};
    white.hours = "night";
    white.intensity = 0.06;
    if (pad.lit) out.push_back({p.at(sock[0], sock[1], top + 0.55), 0.07, white});
    if (pad.place == "roof" || pad.place == "sea") out.push_back({p.at(sock[0], sock[1], top + 0.75), 0.1, lights::warningMiddle("helipad")});
}

// --- an oil or gas platform ------------------------------------------------------------------------------------------------------
void emitPlatform(obj::Mesh& far, obj::Mesh& near, const Platform& s) {
    Pen p(far, s.p, s.sea, s.heading), n(near, s.p, s.sea, s.heading);
    const double L = s.length, W = s.width, D = s.deck, T = s.top();
    const Rgb grey{0.42f, 0.45f, 0.46f}, white{0.80f, 0.80f, 0.77f};
    // the jacket: eight legs that spread towards the sea floor, braces between them (drawn down to where the water hides them)
    const double low = -28;
    auto leg = [&](int i, int j, double z) {
        const double spread = 1 + 0.010 * (D - z);
        return V3{(j ? 1 : -1) * W * 0.34 * spread, (i - 1.5) / 1.5 * L * 0.40 * (1 + 0.006 * (D - z)), z};
    };
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 2; ++j) {
            p.column(kPaint, leg(i, j, low), leg(i, j, 4), 0.85, 0.8, kRust, 14, false);
            p.column(kPaint, leg(i, j, 4), leg(i, j, D), 0.8, 0.75, kLegs, 14, false);
        }
    const std::array<double, 4> level{low, -11, 6, D - 1};
    for (size_t k = 0; k + 1 < level.size(); ++k) {
        const double a = level[k], b = level[k + 1];
        const Rgb col = k < 2 ? kRust : kLegs;
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 3; ++i) {
                p.rod(kPaint, leg(i, j, b), leg(i + 1, j, b), 0.36, col, 8);
                p.rod(kPaint, leg(i, j, (i + int(k)) % 2 ? a : b), leg(i + 1, j, (i + int(k)) % 2 ? b : a), 0.32, col, 8);
            }
        for (int i = 0; i < 4; ++i) {
            p.rod(kPaint, leg(i, 0, b), leg(i, 1, b), 0.36, col, 8);
            p.rod(kPaint, leg(i, 0, k % 2 ? a : b), leg(i, 1, k % 2 ? b : a), 0.32, col, 8);
        }
    }
    for (int i = 0; i < 6; ++i) p.rod("steel", {-W * 0.1 + i * 1.3, -L * 0.1, low}, {-W * 0.1 + i * 1.3, -L * 0.1, D}, 0.33, kRust, 8);  // the risers
    for (double z : {1.6, 3.2}) p.box("steel", W * 0.34 * 1.2 + 1.4, 0, z, 1.6, 9, 0.25, kLegs);  // where boats land
    n.stairs({W * 0.34 * 1.2 + 1.0, 4.5, 3.4}, {W * 0.5 - 0.6, 4.5 + D - 3.4, D}, {1, 0, 0}, 0.9, kLegs);

    // three decks on columns, with what works on them
    for (int k = 0; k < 3; ++k) {
        const double z = D + 7 * k;
        p.box(kPaint, 0, 0, z - 0.25, W, L, 0.25, grey);
        for (double e : {-1.0, 1.0}) {
            p.bar(kPaint, {e * (W / 2 - 0.3), -L / 2, z - 0.8}, {e * (W / 2 - 0.3), L / 2, z - 0.8}, 0.4, 1.1, kLegs);
            p.bar(kPaint, {-W / 2, e * (L / 2 - 0.3), z - 0.8}, {W / 2, e * (L / 2 - 0.3), z - 0.8}, 0.4, 1.1, kLegs);
        }
        for (int i = 0; i < 9; ++i) n.bar(kPaint, {-W / 2, L * (i - 4) / 9.0, z - 0.6}, {W / 2, L * (i - 4) / 9.0, z - 0.6}, 0.25, 0.7, kLegs);
        const double w = W / 2 - 0.1, l = L / 2 - 0.1;
        n.railing({{-w, -l, z}, {w, -l, z}, {w, l, z}, {-w, l, z}, {-w, -l, z}}, kLegs, 1.8, 1.1);
        if (k == 2) break;
        for (int i = 0; i < 4; ++i)
            for (double e : {-1.0, 1.0}) {
                p.column(kPaint, {e * W * 0.34, (i - 1.5) / 1.5 * L * 0.4, z}, {e * W * 0.34, (i - 1.5) / 1.5 * L * 0.4, z + 7}, 0.45, 0.45, kLegs, 10, false);
                if (i < 3) p.rod(kPaint, {e * W * 0.34, (i - 1.5) / 1.5 * L * 0.4, z}, {e * W * 0.34, (i - 0.5) / 1.5 * L * 0.4, z + 6}, 0.2, kLegs, 6);
            }
        for (int i = 0; i < 7; ++i) {  // vessels, pumps and cabins in two rows, a walk between them
            const double y = L * (i - 3) / 7.6;
            for (double e : {-1.0, 1.0}) {
                const uint32_t r = hashOf(s.id, i * 4 + k * 40 + (e > 0));
                const double x = e * W * 0.19, h = 2.2 + (r % 20) * 0.1;
                if (r % 3 == 0) p.vessel(kPaint, {x - 2.6, y, z + 1.7}, {x + 2.6, y, z + 1.7}, 1.15, white, 14);
                else if (r % 3 == 1) p.box(kPaint, x, y, z, 5.2, 3.9, h + 1.2, r % 2 ? white : grey);
                else for (int c = 0; c < 3; ++c) p.column(kPaint, {x + 1.9 * (c - 1), y, z}, {x + 1.9 * (c - 1), y, z + h + 1.5}, 0.7, 0.7, c % 2 ? white : kGalvanised, 12);
                n.rod("steel", {x, y - 2, z + 5.2}, {x, y + 5, z + 5.2}, 0.14, kLegs, 6);
            }
        }
        for (int c = 0; c < 5; ++c) n.rod("steel", {-1.2 + 0.6 * c, -L * 0.45, z + 5.5}, {-1.2 + 0.6 * c, L * 0.45, z + 5.5}, 0.1 + 0.03 * (c % 3), c % 2 ? kGalvanised : kLegs, 6);
        n.stairs({W / 2 - 1.2, -L * 0.3, z + 7}, {W / 2 - 1.2, -L * 0.3 + 8.5, z}, {1, 0, 0}, 0.9, kLegs);
    }
    // the quarters, with the helideck on their roof
    const double qy = L / 2 - 7.5, qw = W * 0.72;
    for (int k = 0; k < 4; ++k) {
        const double z = T + 2.95 * k;
        p.box(kPaint, 0, qy, z, qw, 13, 2.95, white, false);
        for (double e : {-1.0, 1.0})
            for (int i = 0; i < 7; ++i) {
                n.box("glass", (i - 3) * qw / 7.6, qy + e * 6.5, z + 1.2, 1.0, 0.08, 0.9, kGlass);
                if (i < 4) n.box("glass", e * qw / 2, qy + (i - 1.5) * 3.0, z + 1.2, 0.08, 1.0, 0.9, kGlass);
            }
        n.railing({{-qw / 2 - 1.1, qy - 6.5, z}, {-qw / 2 - 1.1, qy + 6.5, z}}, kLegs, 1.8, 1.1);
        n.box("steel", -qw / 2 - 0.6, qy, z - 0.1, 1.2, 13, 0.1, kLegs);
    }
    for (double x : {-qw * 0.35, 0.0, qw * 0.35})
        for (double y : {-4.5, 4.5}) p.rod(kPaint, {x, qy + y, T + 11.8}, {x * 1.25, qy + y * 1.35 + 1.5, s.helideck() - 0.6}, 0.16, kLegs, 8);
    for (double e : {-1.0, 1.0})  // lifeboats under the edge of the upper deck
        for (double y : {0.10, 0.27}) {
            p.vessel("plastic", {e * (W / 2 + 1.9), L * y - 3.8, T - 3.4}, {e * (W / 2 + 1.9), L * y + 3.8, T - 3.4}, 1.45, kOrange, 14);
            for (double o : {-2.6, 2.6}) {
                n.bar(kPaint, {e * (W / 2 - 0.5), L * y + o, T - 0.2}, {e * (W / 2 + 2.3), L * y + o, T - 0.1}, 0.25, 0.3, kLegs);
                n.rod("steel", {e * (W / 2 + 1.9), L * y + o, T - 0.2}, {e * (W / 2 + 1.9), L * y + o, T - 2.0}, 0.04, kDark);
            }
        }
    // a crane on its pedestal, its jib over the deck
    const V3 c{-W * 0.40, -L * 0.12, T};
    p.column(kPaint, c, {c[0], c[1], T + 9}, 1.1, 1.1, kLegs, 16);
    p.box(kPaint, c[0], c[1], T + 9, 3.4, 4.2, 2.8, kLegs);
    p.lattice({c[0] + 0.3, c[1] - 1.8, T + 10.5}, {c[0] + 3, c[1] - 30, T + 24}, 1.5, 1.5, 0.45, 0.14, kLegs);
    p.rod("steel", {c[0], c[1] + 1, T + 15.5}, {c[0] + 3, c[1] - 30, T + 24.5}, 0.05, kDark);
    p.bar(kPaint, {c[0], c[1] + 1.8, T + 11.5}, {c[0], c[1] + 0.9, T + 15.6}, 0.35, 0.35, kLegs);
    p.rod("steel", {c[0] + 3, c[1] - 30, T + 23.5}, {c[0] + 3, c[1] - 30, T + 9}, 0.04, kDark);
    // the flare at the end away from the quarters
    p.lattice({W * 0.1, -L / 2 + 1, T}, {W * 0.1, -L / 2 - 30, T + 30}, 3.2, 3.2, 0.35, 0.22, grey);
    p.rod("steel", {W * 0.1, -L / 2 + 1, T + 1.8}, {W * 0.1, -L / 2 - 31, T + 32.5}, 0.22, kGalvanised, 8);
    for (int i = 0; i < 4; ++i) {
        const double y = -L / 2 + 4 + 5.6 * i;
        p.box(kPaint, W * 0.24, y, T, 6.1, 2.44, 2.6, i % 2 ? white : tint(kOrange, 0.6));
        if (i % 2) p.column(kPaint, {-W * 0.08, y, T}, {-W * 0.08, y, T + 4.5}, 1.3, 1.3, white, 14);
    }
    n.text(s.name, {0, L / 2 + 0.02, T - 0.85}, {-1, 0, 0}, {0, 0, 1}, 1.0, kInk);
}

void platformLamps(std::vector<lights::Lamp>& out, const Platform& s) {
    obj::Mesh none;
    const Pen p(none, s.p, s.sea, s.heading);
    const double L = s.length, W = s.width, T = s.top();
    lights::Light white{"platform_light", {1.0f, 0.85f, 0.6f}, 4.0, "platform/" + s.id + "/lights"};
    white.hours = "night";
    white.intensity = 3.0;
    for (int k = 0; k < 3; ++k)
        for (int i = 0; i < 6; ++i)
            for (double e : {-1.0, 1.0}) out.push_back({p.at(e * (W / 2 + 0.25), L * (i - 2.5) / 6, s.deck + 7 * k + (k == 2 ? 2.6 : 5.6)), 0.14, white});
    lights::warningLamps(out, "platform", T + 32, false, [&](double z) -> std::vector<V3> {
        return z > T + 20 ? std::vector<V3>{p.at(W * 0.1, -L / 2 - 31, T + 33), p.at(-W * 0.4 + 3, -L * 0.12 - 30, T + 25.2)} : std::vector<V3>{p.at(-W / 2, -L / 2, z), p.at(W / 2, L / 2, z)};
    });
}

}  // namespace

int runHelipads(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    Sampler sampler(ws);
    DemCache dem(sampler);
    const std::vector<District> districts = loadDistricts(ws);
    std::vector<Pad> pads;
    std::vector<Platform> platforms;
    const VectorFile db(ws.db());
    auto local = [](const Pad& a, const Pt& q) {
        const double t = a.angle * kPi / 180, dx = q[0] - a.p[0], dy = q[1] - a.p[1];
        return Pt{dx * std::cos(t) - dy * std::sin(t), dx * std::sin(t) + dy * std::cos(t)};
    };
    db.each("helipads", [&](const OGRFeature* f, const OGRGeometry* g) {
        Pad a;
        a.osmId = text(f, "osm_id"); a.name = text(f, "name"); a.ref = text(f, "ref"); a.place = text(f, "place"); a.label = text(f, "label");
        a.p = {number(f, "x"), number(f, "y")};
        a.half = number(f, "half", 8); a.angle = number(f, "angle", 0); a.inward = number(f, "inward", 180) - a.angle;
        a.deck = number(f, "deck"); a.roof = number(f, "roof");
        a.hospital = number(f, "hospital", 0) > 0; a.lit = number(f, "lit", 0) > 0;
        eachPolygon(g, [&](const OGRPolygon* q) {
            if (!a.outline.empty()) return;
            const auto rings = ringsOf(q);
            if (rings.empty()) return;
            for (const auto& v : rings[0]) {
                const Pt w = local(a, {v[0], v[1]});
                if (a.outline.empty() || std::hypot(w[0] - a.outline.back()[0], w[1] - a.outline.back()[1]) > 0.05) a.outline.push_back(w);
            }
            if (a.outline.size() > 1 && std::hypot(a.outline[0][0] - a.outline.back()[0], a.outline[0][1] - a.outline.back()[1]) < 0.05) a.outline.pop_back();
        });
        if (a.outline.size() < 3) return;
        if (ringArea(a.outline) < 0) std::reverse(a.outline.begin(), a.outline.end());
        if (a.place == "roof") {
            if (!std::isfinite(a.deck)) return;
            if (!districts.empty()) {  // the houses of a detailed district are as high as it built them: over what stands on their roofs
                Ring2 ring;
                eachPolygon(g, [&](const OGRPolygon* q) { if (ring.empty()) ring = ringsOf(q)[0]; });
                const Built b = builtUnder(districts, tunnels::movedOut(ring, 1.5, false));
                if (const double geoid = b.share > 0 ? dem.undulation(b.origin[0], b.origin[1]) : NAN; std::isfinite(geoid)) {
                    const double over = a.deck - a.roof, was = a.roof;
                    if (b.share > 0.5) a.roof = b.roof + geoid;
                    a.deck = std::max(a.roof + over, b.top + geoid + 1.1);  // (its beams are 1 m deep)
                    if (b.share < 0.95) a.deck = std::max(a.deck, was + over);  // part of it is over houses that are not in the district
                }
            }
            a.plane = {0, 0, a.deck};
            a.low = a.roof;
        } else {
            // a plane just above the ground, no steeper than a helicopter may stand on
            obj::Mesh none;
            const Pen p(none, a.p, 0, a.angle);
            std::vector<V3> s;
            double reach = 0;
            for (const Pt& q : a.outline) reach = std::max(reach, std::hypot(q[0], q[1]));
            auto take = [&](double x, double y) { const V3 q = p.at(x, y, 0); const double h = dem.ell(q[0], q[1]); if (std::isfinite(h)) s.push_back({x, y, h}); };
            for (const Pt& q : a.outline) take(q[0], q[1]);
            for (double x = -reach; x <= reach; x += reach / 6)
                for (double y = -reach; y <= reach; y += reach / 6)
                    if (inRings(std::vector<std::vector<Pt>>{a.outline}, Pt{x, y})) take(x, y);
            if (s.size() < 3) return;
            double mx = 0, my = 0, mz = 0, xx = 1e-6, yy = 1e-6, xy = 0, xz = 0, yz = 0;
            for (const V3& q : s) { mx += q[0]; my += q[1]; mz += q[2]; }
            mx /= double(s.size()); my /= double(s.size()); mz /= double(s.size());
            for (const V3& q : s) { const double x = q[0] - mx, y = q[1] - my, h = q[2] - mz; xx += x * x; yy += y * y; xy += x * y; xz += x * h; yz += y * h; }
            const double det = xx * yy - xy * xy;
            double u = det > 1e-3 ? (xz * yy - yz * xy) / det : 0, v = det > 1e-3 ? (yz * xx - xz * xy) / det : 0;
            if (const double steep = std::hypot(u, v); steep > 0.03) { u *= 0.03 / steep; v *= 0.03 / steep; }
            a.plane = {u, v, -1e9};
            a.low = 1e9;
            for (const V3& q : s) { a.plane[2] = std::max(a.plane[2], q[2] - u * q[0] - v * q[1] + 0.10); a.low = std::min(a.low, q[2]); }
        }
        pads.push_back(std::move(a));
    });
    db.each("sea_platforms", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
        Platform s;
        s.id = text(f, "id"); s.name = text(f, "name");
        s.p = {g->toPoint()->getX(), g->toPoint()->getY()};
        s.heading = number(f, "heading", 0); s.length = number(f, "length", 50); s.width = number(f, "width", 30); s.deck = number(f, "deck", 18); s.pad = number(f, "pad", 11);
        s.sea = dem.undulation(s.p[0], s.p[1]);
        if (!std::isfinite(s.sea)) return;
        Pad a;  // its helideck: eight sides, past the end of the quarters
        obj::Mesh none;
        const V3 c = Pen(none, s.p, 0, s.heading).at(0, s.length / 2 - 4, 0);
        a.osmId = s.id; a.ref = s.id; a.name = s.name; a.label = s.name; a.place = "sea";
        a.p = {c[0], c[1]};
        a.half = s.pad; a.angle = s.heading; a.inward = 235;
        a.plane = {0, 0, s.sea + s.helideck()};
        a.lit = true;
        for (int i = 0; i < 8; ++i) a.outline.push_back({s.pad / std::cos(kPi / 8) * std::cos(kPi / 8 + i * kPi / 4), s.pad / std::cos(kPi / 8) * std::sin(kPi / 8 + i * kPi / 4)});
        pads.push_back(std::move(a));
        platforms.push_back(std::move(s));
    });
    if (pads.empty()) {
        fs::remove_all(fs::absolute(o.out) / "helipads");
        std::printf("helipads: none in the workspace, layer not written\n");
        return 0;
    }
    const size_t n = pads.size();
    obj::LayerSpec spec;
    spec.layer = spec.schemaId = "helipads";
    spec.className = spec.label = "helipad";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.detailError = o.detailError;
    spec.threads = o.threads;
    spec.items = n + platforms.size();
    spec.anchor = [&](size_t i) { return i < n ? pads[i].p : platforms[i - n].p; };
    spec.featureOf = [](size_t i) { return int(i); };
    auto draw = [&](size_t i, obj::Mesh& far, obj::Mesh& near) {
        if (i < n) emitPad(far, near, pads[i], dem);
        else emitPlatform(far, near, platforms[i - n]);
    };
    spec.emit = [&](size_t i, obj::Mesh& m) { obj::Mesh rest; rest.feature = m.feature; draw(i, m, rest); };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) { obj::Mesh rest; rest.feature = m.feature; draw(i, rest, m); };
    if (!o.textures.empty() && fs::exists(o.textures / "plots")) spec.textures = plots::textures(o.textures, {"concrete", "stone", kNetting});
    spec.textureDir = o.textures;
    setPictures(spec, !o.textures.empty() && fs::exists(o.textures / "industry" / "industry.json") ? o.textures : fs::path());
    json sock = obj::gltfMaterial("plastic");
    sock["name"] = kSock;
    sock["doubleSided"] = false;
    models::setMotion(sock, json::array({"windsock"}));
    spec.materials[kSock] = sock;
    json deck = obj::gltfMaterial(kPaint);
    deck["name"] = kDeckPlate;
    deck["pbrMetallicRoughness"]["roughnessFactor"] = 0.9;  // (a rough, non-slip coat)
    spec.materials[kDeckPlate] = deck;
    for (const Pad& a : pads) padLamps(spec.lamps, a);
    for (const Platform& s : platforms) platformLamps(spec.lamps, s);
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"name", {{"type", "STRING"}}},
                       {"place", {{"type", "STRING"}, {"description", "roof, ground, field (no pavement), sea (a helideck), platform (what carries it)"}}},
                       {"hospital", {{"type", "BOOLEAN"}}},
                       {"radius_m", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "from the middle to the nearest edge"}}},
                       {"surface_m", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "ellipsoidal height of the landing area's middle"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, names, places;
        std::vector<float> radii, heights;
        std::vector<bool> hospital;
        for (int r : rows) {
            const bool pad = size_t(r) < n;
            const Platform* s = pad ? nullptr : &platforms[size_t(r) - n];
            ids.push_back(pad ? pads[size_t(r)].osmId : s->id);
            names.push_back(pad ? pads[size_t(r)].name : s->name);
            places.push_back(pad ? pads[size_t(r)].place : "platform");
            hospital.push_back(pad && pads[size_t(r)].hospital);
            radii.push_back(float(pad ? pads[size_t(r)].half : s->length / 2));
            heights.push_back(float(pad ? pads[size_t(r)].plane[2] : s->sea + s->top()));
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"place", g.stringColumn(places)}, {"hospital", g.boolColumn(hospital)}, {"radius_m", g.floatColumn(radii)}, {"surface_m", g.floatColumn(heights)}};
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        return p;
    };
    std::map<std::string, size_t> count;
    for (const Pad& a : pads) ++count[a.place];
    spec.extras = {{"helipads", count}, {"credits", json::array({"Helipads: OpenStreetMap contributors, ODbL; decks, markings and platforms at sea procedural"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("helipads:");
    for (const auto& [k, c] : count) std::printf(" %zu %s,", c, k.c_str());
    std::printf(" %zu platforms; %zu tiles, %.2f M triangles; %.1fs\n", platforms.size(), r.tiles, double(r.triangles) / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
