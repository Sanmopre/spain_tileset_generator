#include "building_details.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace st::bdetail {

namespace {
double segDist(Pt p, Pt a, Pt b) {
    const double dx = b[0] - a[0], dy = b[1] - a[1], l2 = dx * dx + dy * dy;
    double t = l2 > 0 ? ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy);
}
// Marks the points of pts[i0..i1] (indices modulo n) to keep between the kept ends i0 and i1.
void dpMark(const Ring& pts, size_t i0, size_t i1, double tol, std::vector<char>& keep) {
    const size_t n = pts.size();
    double best = -1;
    size_t bi = 0;
    for (size_t k = i0 + 1; k < i1; ++k) {
        const double d = segDist(pts[k % n], pts[i0 % n], pts[i1 % n]);
        if (d > best) { best = d; bi = k; }
    }
    if (best <= tol) return;
    keep[bi % n] = 1;
    dpMark(pts, i0, bi, tol, keep);
    dpMark(pts, bi, i1, tol, keep);
}
}  // namespace

Ring simplifyRing(const Ring& r, double tol) {
    Ring pts = r;
    while (pts.size() > 1 && pts.front() == pts.back()) pts.pop_back();
    const size_t n = pts.size();
    if (n < 3) return {};
    // Anchors: the first point and the one farthest from it, so the two halves are simplified separately.
    size_t far = 0;
    double fd = -1;
    for (size_t k = 1; k < n; ++k) {
        const double d = std::hypot(pts[k][0] - pts[0][0], pts[k][1] - pts[0][1]);
        if (d > fd) { fd = d; far = k; }
    }
    std::vector<char> keep(n, 0);
    keep[0] = keep[far] = 1;
    dpMark(pts, 0, far, tol, keep);
    dpMark(pts, far, n, tol, keep);
    Ring out;
    for (size_t k = 0; k < n; ++k)
        if (keep[k]) out.push_back(pts[k]);
    if (out.size() < 3 || std::abs(ringArea(out)) <= 0) return {};
    return out;
}

Ring minAreaRect(const Ring& pts) {
    Ring p = pts;
    std::sort(p.begin(), p.end());
    p.erase(std::unique(p.begin(), p.end()), p.end());
    if (p.size() < 3) return pts;
    auto crossz = [](const Pt& o, const Pt& a, const Pt& b) {
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
    };
    Ring hull(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && crossz(hull[k - 2], hull[k - 1], p[i]) <= 0) --k;
        hull[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && crossz(hull[k - 2], hull[k - 1], p[i]) <= 0) --k;
        hull[k++] = p[i];
    }
    hull.resize(k - 1);
    double best = 1e300;
    Ring rect;
    for (size_t i = 0; i < hull.size(); ++i) {
        const Pt& a = hull[i];
        const Pt& b = hull[(i + 1) % hull.size()];
        double ex = b[0] - a[0], ey = b[1] - a[1], len = std::hypot(ex, ey);
        if (len == 0) continue;
        ex /= len; ey /= len;
        double lo1 = 1e300, hi1 = -1e300, lo2 = 1e300, hi2 = -1e300;
        for (auto& q : hull) {
            const double u = q[0] * ex + q[1] * ey, v = -q[0] * ey + q[1] * ex;
            lo1 = std::min(lo1, u); hi1 = std::max(hi1, u);
            lo2 = std::min(lo2, v); hi2 = std::max(hi2, v);
        }
        const double area = (hi1 - lo1) * (hi2 - lo2);
        if (area < best) {
            best = area;
            auto P = [&](double u, double v) { return Pt{u * ex - v * ey, u * ey + v * ex}; };
            rect = {P(lo1, lo2), P(hi1, lo2), P(hi1, hi2), P(lo1, hi2)};
        }
    }
    return rect;
}

namespace {

bool segsCross(Pt a, Pt b, Pt c, Pt d) {
    auto o = [](Pt p, Pt q, Pt r) { return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0]); };
    const double d1 = o(c, d, a), d2 = o(c, d, b), d3 = o(a, b, c), d4 = o(a, b, d);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
}

Pt add(Pt a, Pt b, double s = 1.0) { return {a[0] + b[0] * s, a[1] + b[1] * s}; }
Pt left(Pt u) { return {-u[1], u[0]}; }
Vec3 at(Pt p, double z) { return {p[0], p[1], z}; }

}  // namespace

double distToRings(const std::vector<Ring>& rings, Pt p) {
    double d = std::numeric_limits<double>::max();
    for (const auto& r : rings)
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) d = std::min(d, segDist(p, r[j], r[i]));
    return d;
}

std::array<Pt, 4> Obb::corners() const {
    const Pt v = left(u);
    return {Pt{c[0] - u[0] * hu - v[0] * hv, c[1] - u[1] * hu - v[1] * hv},
            Pt{c[0] + u[0] * hu - v[0] * hv, c[1] + u[1] * hu - v[1] * hv},
            Pt{c[0] + u[0] * hu + v[0] * hv, c[1] + u[1] * hu + v[1] * hv},
            Pt{c[0] - u[0] * hu + v[0] * hv, c[1] - u[1] * hu + v[1] * hv}};
}

bool obbOverlap(const Obb& a, const Obb& b, double gap) {
    // separating axis test on the 4 edge normals
    for (const Obb* o : {&a, &b})
        for (const Pt axis : {o->u, left(o->u)}) {
            auto project = [&](const Obb& q) {
                const double c = q.c[0] * axis[0] + q.c[1] * axis[1];
                const Pt v = left(q.u);
                const double r = q.hu * std::abs(q.u[0] * axis[0] + q.u[1] * axis[1]) +
                                 q.hv * std::abs(v[0] * axis[0] + v[1] * axis[1]);
                return std::array<double, 2>{c - r, c + r};
            };
            const auto pa = project(a), pb = project(b);
            if (pa[1] + gap <= pb[0] || pb[1] + gap <= pa[0]) return false;
        }
    return true;
}

bool fits(const std::vector<Ring>& rings, const Obb& o, double margin) {
    if (rings.empty()) return false;
    const auto cs = o.corners();
    for (const Pt& c : cs)
        if (!inRings(rings, c) || distToRings(rings, c) < margin) return false;
    if (!inRings(rings, o.c)) return false;
    const Pt v = left(o.u);
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const Pt& c : cs) {
        x0 = std::min(x0, c[0]); y0 = std::min(y0, c[1]);
        x1 = std::max(x1, c[0]); y1 = std::max(y1, c[1]);
    }
    for (const auto& r : rings)
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
            const Pt& p = r[i];
            const Pt& q = r[j];
            if (std::max(p[0], q[0]) < x0 - margin || std::min(p[0], q[0]) > x1 + margin ||
                std::max(p[1], q[1]) < y0 - margin || std::min(p[1], q[1]) > y1 + margin)
                continue;
            // a wall vertex inside the (margin-grown) rectangle, or a wall crossing it
            const double du = (p[0] - o.c[0]) * o.u[0] + (p[1] - o.c[1]) * o.u[1];
            const double dv = (p[0] - o.c[0]) * v[0] + (p[1] - o.c[1]) * v[1];
            if (std::abs(du) < o.hu + margin && std::abs(dv) < o.hv + margin) return false;
            for (int k = 0; k < 4; ++k)
                if (segsCross(p, q, cs[k], cs[(k + 1) % 4])) return false;
        }
    return true;
}

void Mesh::picture(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const std::array<float, 4>& part) {
    quad(a, b, c, d, {1.f, 1.f, 1.f});
    uv.insert(uv.end(), {part[0], part[3], part[2], part[3], part[2], part[1], part[0], part[1]});
}
void Mesh::quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Rgb& color) {
    const Vec3 n = normalize(cross(b - a, d - a));
    const uint32_t base = uint32_t(pos.size() / 3);
    for (const Vec3* p : {&a, &b, &c, &d}) {
        pos.insert(pos.end(), {(*p)[0], (*p)[1], (*p)[2]});
        nrm.insert(nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
        col.insert(col.end(), color.begin(), color.end());
    }
    idx.insert(idx.end(), {base, base + 1, base + 2});
    if (dot(c - d, c - d) > 1e-12) idx.insert(idx.end(), {base, base + 2, base + 3});  // (c = d: a triangle)
}

void Mesh::picture(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Rgb& color, float u1) {
    quad(a, b, c, d, color);
    uv.insert(uv.end(), {0, 1, u1, 1, u1, 0, 0, 0});
}

void Mesh::box(const Obb& o, double z0, double z1, const Rgb& color, unsigned faces) {
    const Pt v = left(o.u);
    auto P = [&](double su, double sv, double z) {
        return Vec3{o.c[0] + o.u[0] * su * o.hu + v[0] * sv * o.hv, o.c[1] + o.u[1] * su * o.hu + v[1] * sv * o.hv, z};
    };
    if (faces & Top) quad(P(-1, -1, z1), P(1, -1, z1), P(1, 1, z1), P(-1, 1, z1), color);
    if (faces & Bottom) quad(P(-1, -1, z0), P(-1, 1, z0), P(1, 1, z0), P(1, -1, z0), color);
    if (faces & PosU) quad(P(1, -1, z0), P(1, 1, z0), P(1, 1, z1), P(1, -1, z1), color);
    if (faces & NegU) quad(P(-1, 1, z0), P(-1, -1, z0), P(-1, -1, z1), P(-1, 1, z1), color);
    if (faces & PosV) quad(P(1, 1, z0), P(-1, 1, z0), P(-1, 1, z1), P(1, 1, z1), color);
    if (faces & NegV) quad(P(-1, -1, z0), P(1, -1, z0), P(1, -1, z1), P(-1, -1, z1), color);
}

namespace {

// One wall of the exterior ring: d runs along it, n points out (the ring is counter-clockwise).
struct Wall {
    Pt a, b, d, n;
    double len;
    int bays;
    double bayW;
    Pt bayCentre(int j) const { return add(a, d, (j + 0.5) * bayW); }
};

std::vector<Wall> exteriorWalls(const Request& r, double bayM) {
    std::vector<Wall> out;
    if (r.rings.empty()) return out;
    const Ring& ring = r.rings[0];
    for (size_t i = 0; i < ring.size(); ++i) {
        const Pt a = ring[i], b = ring[(i + 1) % ring.size()];
        const double len = std::hypot(b[0] - a[0], b[1] - a[1]);
        if (len < 1e-6) continue;
        const Pt d{(b[0] - a[0]) / len, (b[1] - a[1]) / len};
        const int bays = int(std::round(len / bayM));  // as the facade texture: whole bays per wall
        out.push_back({a, b, d, {d[1], -d[0]}, len, bays, bays > 0 ? len / bays : len});
    }
    return out;
}

struct Ctx {
    const Request& r;
    const DetailParams& p;
    uint64_t h(uint64_t salt) const { return hash64(int64_t(r.seed), int64_t(salt), 0x5eed); }
    uint64_t h(uint64_t salt, int64_t a, int64_t b) const {
        return hash64(int64_t(r.seed ^ (salt * 0x9e3779b97f4a7c15ull)), a * 4096 + b, salt);
    }
    double u(uint64_t salt) const { return unit(h(salt)); }
    bool open(Pt q) const { return !r.open || r.open(q); }
    double terrain(Pt q) const {
        const double z = r.terrain ? r.terrain(q) : NAN;
        return std::isfinite(z) ? z : r.ground;
    }
    // A street in front of bay j: nothing built up to 3 m out, across most of the bay.
    bool bayOpen(const Wall& w, int j) const {
        const Pt c = w.bayCentre(j);
        const double s = std::max(0.0, w.bayW / 2 - 0.3);
        return open(add(c, w.n, 1.5)) && open(add(c, w.n, 3.0)) && open(add(add(c, w.d, -s), w.n, 1.0)) &&
               open(add(add(c, w.d, s), w.n, 1.0));
    }
    bool wallOpen(const Wall& w) const {
        for (double t : {0.2, 0.5, 0.8})
            if (!open(add(add(w.a, w.d, t * w.len), w.n, 0.8))) return false;
        return true;
    }
    int floors() const { return int(std::floor((r.eave - r.ground) / r.floorM + 1e-6)); }
};

// The roof plan shared by both detail levels, so the close-up parts avoid what the distant ones placed.
struct RoofPlan {
    Pt axis{1, 0};
    double u0 = 0, u1 = 0, v0 = 0, v1 = 0;  // exterior extents along axis / left(axis)
    double area = 0;
    Pt centroid{0, 0};
    bool housing = false;
    Obb house{};
    double houseTop = 0;
    std::vector<Obb> solar;  // runs of panels
};

RoofPlan planRoof(const Ctx& x) {
    RoofPlan plan;
    const Request& r = x.r;
    if (r.rings.empty() || r.rings[0].size() < 3) return plan;
    const Ring& ext = r.rings[0];
    plan.area = std::abs(ringArea(ext));
    for (auto& h : r.rings)
        if (&h != &ext) plan.area -= std::abs(ringArea(h));
    const Ring rect = minAreaRect(ext);
    if (rect.size() == 4) {
        const double ax = rect[1][0] - rect[0][0], ay = rect[1][1] - rect[0][1];
        const double bx = rect[2][0] - rect[1][0], by = rect[2][1] - rect[1][1];
        const bool aLong = std::hypot(ax, ay) >= std::hypot(bx, by);
        const double dx = aLong ? ax : bx, dy = aLong ? ay : by, l = std::hypot(dx, dy);
        if (l > 0) plan.axis = {dx / l, dy / l};
    }
    const Pt v = left(plan.axis);
    plan.u0 = plan.v0 = 1e300;
    plan.u1 = plan.v1 = -1e300;
    for (auto& q : ext) {
        const double pu = q[0] * plan.axis[0] + q[1] * plan.axis[1], pv = q[0] * v[0] + q[1] * v[1];
        plan.u0 = std::min(plan.u0, pu); plan.u1 = std::max(plan.u1, pu);
        plan.v0 = std::min(plan.v0, pv); plan.v1 = std::max(plan.v1, pv);
    }
    plan.centroid = centroidOf({&ext});
    if (r.roof) return plan;  // nothing stands on slopes

    // Stair and lift housing ("casetón"): near the middle of the roof, along the building.
    if (plan.area >= 100 && x.u(51) < x.p.housingShare) {
        static const std::vector<Pt> offsets = [] {
            std::vector<Pt> o;
            for (int i = -10; i <= 10; ++i)
                for (int j = -10; j <= 10; ++j) o.push_back({i * 1.0, j * 1.0});
            std::stable_sort(o.begin(), o.end(), [](const Pt& a, const Pt& b) {
                return a[0] * a[0] + a[1] * a[1] < b[0] * b[0] + b[1] * b[1];
            });
            return o;
        }();
        Obb h{plan.centroid, plan.axis, 1.5 + 0.7 * x.u(52), 1.25 + 0.45 * x.u(53)};
        int tries = 0;
        for (const Pt& o : offsets) {
            if (++tries > 120) break;
            h.c = add(add(plan.centroid, plan.axis, o[0]), v, o[1]);
            if (fits(r.rings, h, 0.8)) {
                plan.housing = true;
                plan.house = h;
                plan.houseTop = r.eave + 2.6 + 0.5 * x.u(54);
                break;
            }
        }
    }

    // Solar panels: rows facing south (-y), 1 m panels tilted 25 deg, rows 2 m apart.
    if (plan.area >= 150 && x.u(61) < x.p.solarShare) {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (auto& q : ext) {
            x0 = std::min(x0, q[0]); y0 = std::min(y0, q[1]);
            x1 = std::max(x1, q[0]); y1 = std::max(y1, q[1]);
        }
        int cells = 0, rows = 0;
        for (double ys = y0 + 1.0; ys + 0.9 <= y1 - 1.0 && cells < 80 && rows < 10; ys += 2.0) {
            double runStart = NAN, runEnd = NAN;
            bool any = false;
            auto flush = [&] {  // a run of at least 2 panels becomes one strip
                if (!std::isnan(runStart) && runEnd - runStart >= 2.0) {
                    plan.solar.push_back({{(runStart + runEnd) / 2, ys + 0.45}, {1, 0}, (runEnd - runStart) / 2, 0.45});
                    any = true;
                }
                runStart = runEnd = NAN;
            };
            for (double xs = x0 + 1.0; xs + 1.0 <= x1 - 1.0 && cells < 80; xs += 1.0) {
                const Obb cell{{xs + 0.5, ys + 0.45}, {1, 0}, 0.5, 0.45};
                if (fits(r.rings, cell, 0.6) && !(plan.housing && obbOverlap(cell, plan.house, 0.5))) {
                    if (std::isnan(runStart)) runStart = xs;
                    runEnd = xs + 1.0;
                    ++cells;
                } else {
                    flush();
                }
            }
            flush();
            rows += any;
        }
    }
    return plan;
}

Rgb scale(const Rgb& c, float s) {
    return {std::min(1.f, c[0] * s), std::min(1.f, c[1] * s), std::min(1.f, c[2] * s)};
}

const Rgb kStone{0.70f, 0.67f, 0.60f}, kGlass{0.05f, 0.07f, 0.09f}, kMetal{0.30f, 0.30f, 0.32f},
    kSolar{0.035f, 0.05f, 0.12f};

}  // namespace

void roofParts(const Request& r, const DetailParams& p, Parts& out) {
    const Ctx x{r, p};
    const RoofPlan plan = planRoof(x);
    // Cornice: a moulding below the parapet on the street walls, carried round the corners between them.
    if (x.u(41) < p.corniceShare) {
        const auto walls = exteriorWalls(r, r.bayM);
        std::vector<bool> open(walls.size());
        for (size_t i = 0; i < walls.size(); ++i) open[i] = walls[i].len >= 1.0 && x.wallOpen(walls[i]);
        const Rgb c = scale(r.wall, 1.18f);
        for (size_t i = 0; i < walls.size(); ++i) {
            if (!open[i]) continue;
            const Wall& w = walls[i];
            const double e0 = open[(i + walls.size() - 1) % walls.size()] ? 0.25 : 0.0;
            const double e1 = open[(i + 1) % walls.size()] ? 0.25 : 0.0;
            const double mid = (w.len + e1 - e0) / 2;
            const Obb o{add(add(w.a, w.d, mid), w.n, 0.15), w.d, (w.len + e0 + e1) / 2, 0.15};
            out.solid.box(o, r.eave - 0.4, r.eave - 0.1, c, Mesh::All & ~Mesh::PosV);  // +v points into the wall
        }
    }
    if (plan.housing) {
        const Rgb render{0.35f * r.wall[0] + 0.42f, 0.35f * r.wall[1] + 0.41f, 0.35f * r.wall[2] + 0.38f};
        out.solid.box(plan.house, r.eave, plan.houseTop, render, Mesh::All & ~Mesh::Bottom);
        {
            const Pt v = left(plan.axis), face = add(plan.house.c, v, -plan.house.hv - 0.01);
            const Pt a = add(face, plan.axis, -0.45), b = add(face, plan.axis, 0.45), c = add(face, plan.axis, 0.7), d = add(face, plan.axis, 1.2);
            out.solid.quad(at(a, r.eave + 0.05), at(b, r.eave + 0.05), at(b, r.eave + 2.05), at(a, r.eave + 2.05), {0.22f, 0.24f, 0.25f});
            if (plan.house.hu > 1.3) out.solid.quad(at(c, r.eave + 1.6), at(d, r.eave + 1.6), at(d, r.eave + 2.1), at(c, r.eave + 2.1), {0.12f, 0.12f, 0.12f});
        }
        // a slab overhanging the housing
        Obb lid = plan.house;
        lid.hu += 0.12;
        lid.hv += 0.12;
        out.solid.box(lid, plan.houseTop, plan.houseTop + 0.15, {0.55f, 0.54f, 0.51f});
    }
    for (const Obb& s : plan.solar) {
        const double zl = r.eave + 0.25, zh = zl + 0.42;  // 1 m panel at 25 deg: 0.9 m deep, 0.42 m rise
        const double xa = s.c[0] - s.hu, xb = s.c[0] + s.hu, ys = s.c[1] - s.hv, yn = s.c[1] + s.hv;
        out.thin.quad({xa, ys, zl}, {xb, ys, zl}, {xb, yn, zh}, {xa, yn, zh}, kSolar);
    }
}

namespace { void sloped(const Request& r, const DetailParams& p, Parts& out); }

void closeParts(const Request& r, const DetailParams& p, Parts& out) {
    const Ctx x{r, p};
    const RoofPlan plan = planRoof(x);
    const auto walls = exteriorWalls(r, r.bayM);
    std::vector<std::vector<char>> bayOpen(walls.size());
    for (size_t i = 0; i < walls.size(); ++i) {
        if (walls[i].bays < 1 || walls[i].len < 2.5) continue;
        bayOpen[i].resize(size_t(walls[i].bays));
        for (int j = 0; j < walls[i].bays; ++j) bayOpen[i][size_t(j)] = x.bayOpen(walls[i], j);
    }
    const int floors = x.floors();

    // Entrance: the middle bay of the longest street wall. Portal, door, canopy and a step at the street level.
    int entWall = -1, entBay = -1;
    if (x.u(71) < p.entranceShare) {
        double best = 0;
        for (size_t i = 0; i < walls.size(); ++i) {
            if (bayOpen[i].empty()) continue;
            const int j = walls[i].bays / 2;
            if (bayOpen[i][size_t(j)] && walls[i].len > best) { best = walls[i].len; entWall = int(i); entBay = j; }
        }
    }
    if (entWall >= 0) {
        const Wall& w = walls[size_t(entWall)];
        const Pt c = w.bayCentre(entBay);
        const double z = x.terrain(add(c, w.n, 1.0));
        const unsigned noBack = Mesh::All & ~Mesh::PosV;  // boxes along a wall: +v points into it
        out.solid.box({add(c, w.n, 0.06), w.d, 1.0, 0.06}, z - 0.05, z + 2.75, kStone, noBack);
        const Pt l = add(add(c, w.n, 0.125), w.d, -0.7), rr = add(add(c, w.n, 0.125), w.d, 0.7);
        const Rgb door = x.h(72) % 2 ? Rgb{0.20f, 0.12f, 0.06f} : Rgb{0.07f, 0.08f, 0.09f};
        out.solid.quad(at(l, z), at(rr, z), at(rr, z + 2.5), at(l, z + 2.5), door);
        out.solid.box({add(c, w.n, 0.6), w.d, 1.4, 0.6}, z + 2.85, z + 3.0,
                      x.h(73) % 2 ? kMetal : scale(r.wall, 1.15f), noBack);
        out.solid.box({add(c, w.n, 0.25), w.d, 1.1, 0.25}, z - 0.4, z + 0.12, kStone, noBack);
    }

    // Shopfronts on the ground floor: dark glass, and an awning or a fascia sign.
    std::vector<std::vector<char>> hasShop(walls.size());
    for (size_t i = 0; i < walls.size(); ++i) hasShop[i].assign(bayOpen[i].size(), 0);
    if (r.shops && x.u(81) < p.shopShare) {
        static const Rgb awnings[] = {{0.55f, 0.08f, 0.06f}, {0.08f, 0.30f, 0.12f}, {0.10f, 0.18f, 0.42f},
                                      {0.62f, 0.52f, 0.30f}, {0.30f, 0.30f, 0.32f}, {0.70f, 0.36f, 0.06f}};
        static const Rgb signs[] = {{0.85f, 0.85f, 0.83f}, {0.08f, 0.08f, 0.09f}, {0.60f, 0.07f, 0.05f},
                                    {0.08f, 0.20f, 0.55f}, {0.80f, 0.62f, 0.08f}, {0.06f, 0.40f, 0.18f}};
        for (size_t i = 0; i < walls.size(); ++i)
            for (int j = 0; j < int(bayOpen[i].size()); ++j) {
                if (!bayOpen[i][size_t(j)] || (int(i) == entWall && j == entBay)) continue;
                const Wall& w = walls[i];
                if (w.bayW < 2.0) continue;
                const Pt c = w.bayCentre(j);
                const double z = x.terrain(add(c, w.n, 1.0));
                if (z > r.ground + 1.0 || z < r.ground - 1.5) continue;  // the ground floor is not at street level here
                const uint64_t hs = x.h(82, int64_t(i), j);
                hasShop[i][size_t(j)] = 1;
                const double hw = std::min(w.bayW / 2 - 0.25, 2.2);
                const Pt g0 = add(add(c, w.n, 0.03), w.d, -hw), g1 = add(add(c, w.n, 0.03), w.d, hw);
                // A long front is one shop: neighbours along a wall are of the same kind, two by two
                const int kind = int(x.h(83, int64_t(i), j / 2) % 8);
                Mesh& shop = out.shops[size_t(shopHours(kind))];
                if (r.shopPictures) {
                    const float ku = 0.25f * float(kind % 4), kv = 0.25f * float(kind / 4), e = 0.002f;
                    shop.picture(at(g0, z + 0.05), at(g1, z + 0.05), at(g1, r.ground + 2.55), at(g0, r.ground + 2.55), {ku + e, kv + e, ku + 0.25f - e, kv + 0.25f - e});
                    if (j % 2 == 0)  // one for two windows
                        out.shopLights.push_back({at(add(c, w.n, 0.7), r.ground + 2.6), kind});
                } else {
                    out.solid.quad(at(g0, z + 0.05), at(g1, z + 0.05), at(g1, r.ground + 2.55), at(g0, r.ground + 2.55), kGlass);
                }
                {  // a low wall, mullions and a rail over the door
                    const Rgb frame = hs % 3 == 0 ? Rgb{0.55f, 0.55f, 0.54f} : Rgb{0.08f, 0.08f, 0.085f};
                    const int panes = hw > 1.6 ? 4 : 3;
                    for (int q = 0; q <= panes; ++q)
                        out.solid.box({add(add(c, w.d, -hw + 2 * hw * q / panes), w.n, 0.05), w.d, 0.035, 0.05}, z, r.ground + 2.55, frame, Mesh::PosU | Mesh::NegU | Mesh::NegV);
                    out.solid.box({add(c, w.n, 0.05), w.d, hw, 0.05}, r.ground + 2.12, r.ground + 2.18, frame, Mesh::Top | Mesh::Bottom | Mesh::NegV);
                    const double open = 2 * hw / panes, from = -hw + open * double(hs / 7 % uint64_t(panes));  // the door's pane has no low wall
                    for (const auto& [u0, u1] : {std::pair{-hw, from}, std::pair{from + open, hw}})
                        if (u1 - u0 > 0.1) out.solid.box({add(add(c, w.d, (u0 + u1) / 2), w.n, 0.06), w.d, (u1 - u0) / 2, 0.06}, z - 0.1, z + 0.4, kStone, Mesh::Top | Mesh::NegV | Mesh::PosU | Mesh::NegU);
                }
                if (hs % 5 < 2) {  // awning, sloping out from the wall
                    const Rgb& col = awnings[(hs / 5) % 6];
                    const double ha = hw + 0.1;
                    const Pt a0 = add(c, w.d, -ha), a1 = add(c, w.d, ha);
                    out.thin.quad(at(add(a0, w.n, 1.1), r.ground + 2.5), at(add(a1, w.n, 1.1), r.ground + 2.5),
                                  at(a1, r.ground + 2.95), at(a0, r.ground + 2.95), col);
                } else {
                    const Rgb& col = signs[(hs / 5) % 6];
                    const Pt s0 = add(add(c, w.n, 0.06), w.d, -hw), s1 = add(add(c, w.n, 0.06), w.d, hw);
                    const Vec3 lo0 = at(s0, r.ground + 2.58), lo1 = at(s1, r.ground + 2.58), hi1 = at(s1, r.ground + 2.93), hi0 = at(s0, r.ground + 2.93);
                    const float su = 0.25f * float(hs / 5 % 4), sv = 0.5f + 0.0625f * float(kind), e = 0.002f;
                    if (r.shopPictures) shop.picture(lo0, lo1, hi1, hi0, {su + e, sv + e, su + 0.25f - e, sv + 0.0625f - e});
                    else out.solid.quad(lo0, lo1, hi1, hi0, col);
                }
            }
    }

    // Balconies on the upper floors of the street walls, in one of four patterns per building.
    const bool balconies = r.balconies && x.u(91) < p.balconyShare;
    const int pattern = int(x.h(92) % 4);  // 0 every bay, 1 alternate bays, 2 one long balcony per wall, 3 inner bays
    const bool old = r.year < 1945 || r.floorM > 3.35;  // high storeys: a house of before the blocks of flats, whose balconies are narrow, of iron
    const double depth = old ? 0.45 + 0.2 * x.u(93) : 0.6 + 0.4 * x.u(93);
    static const Rgb rails[] = {{0.05f, 0.05f, 0.055f}, {0.80f, 0.80f, 0.77f}, {0.0f, 0.0f, 0.0f}, {0.33f, 0.40f, 0.40f}};
    const int railStyle = old ? 0 : int(x.h(94) % 4);
    const Rgb rail = railStyle == 2 ? scale(r.wall, 0.92f) : rails[railStyle];
    const Rgb slab = scale(kStone, 1.05f);
    auto balcony = [&](const Wall& w, Pt c, double hw, double zf) {
        out.solid.box({add(c, w.n, depth / 2), w.d, hw, depth / 2}, zf - 0.15, zf, slab, Mesh::All & ~Mesh::PosV);
        const Pt f0 = add(add(c, w.n, depth - 0.03), w.d, -hw + 0.03), f1 = add(add(c, w.n, depth - 0.03), w.d, hw - 0.03);
        const Pt b0 = add(c, w.d, -hw + 0.03), b1 = add(c, w.d, hw - 0.03);
        if (railStyle == 2) {  // masonry, with a coping
            const double t = 0.06;
            out.solid.box({add(c, w.n, depth - t), w.d, hw, t}, zf, zf + 0.95, rail, Mesh::All & ~Mesh::Bottom);
            out.solid.box({add(c, w.n, depth - t), w.d, hw + 0.02, t + 0.02}, zf + 0.95, zf + 1.0, slab);
            for (const double side : {-1.0, 1.0})
                out.solid.box({add(add(c, w.d, side * (hw - t)), w.n, depth / 2 - t), w.d, t, depth / 2 - t}, zf, zf + 1.0, rail, Mesh::PosU | Mesh::NegU | Mesh::Top);
            return;
        }
        const float across = float(std::max(1.0, std::round(2 * hw))), side = float(depth);
        out.rails.picture(at(f0, zf), at(f1, zf), at(f1, zf + 1.0), at(f0, zf + 1.0), rail, across);
        out.rails.picture(at(b0, zf), at(f0, zf), at(f0, zf + 1.0), at(b0, zf + 1.0), rail, side);
        out.rails.picture(at(f1, zf), at(b1, zf), at(b1, zf + 1.0), at(f1, zf + 1.0), rail, side);
    };
    // What people do to the balconies of blocks of flats: canvas awnings, all of one colour, and some glazed in.
    static const Rgb canvases[] = {{0.05f, 0.20f, 0.09f}, {0.45f, 0.20f, 0.06f}, {0.50f, 0.42f, 0.27f}, {0.07f, 0.13f, 0.30f}, {0.38f, 0.07f, 0.05f}};
    const bool flats = r.year >= 1955 && r.year < 1996 && r.floorM < 3.3;
    const double awnShare = flats && x.u(95) < 0.6 ? 0.25 + 0.5 * x.u(96) : 0, glazedShare = flats && x.u(97) < 0.5 ? 0.05 + 0.2 * x.u(98) : 0;
    const Rgb canvas = canvases[x.h(99) % 5];
    auto livedIn = [&](const Wall& w, Pt c, double hw, double zf, uint64_t h) {
        if (zf + r.floorM > r.eave + 0.05) return;
        const double z = zf + r.floorM - 0.32, u = unit(h);
        if (u < glazedShare && hw < 2.6) {  // aluminium windows on top of the railing
            const Rgb white{0.72f, 0.72f, 0.70f};
            const double e = depth - 0.05;
            const Pt f0 = add(add(c, w.n, e), w.d, -hw + 0.05), f1 = add(add(c, w.n, e), w.d, hw - 0.05), b0 = add(c, w.d, -hw + 0.05), b1 = add(c, w.d, hw - 0.05);
            out.solid.quad(at(f0, zf + 1.0), at(f1, zf + 1.0), at(f1, z + 0.1), at(f0, z + 0.1), kGlass);
            out.thin.quad(at(b0, zf + 1.0), at(f0, zf + 1.0), at(f0, z + 0.1), at(b0, z + 0.1), kGlass);
            out.thin.quad(at(f1, zf + 1.0), at(b1, zf + 1.0), at(b1, z + 0.1), at(f1, z + 0.1), kGlass);
            const int panes = std::max(2, int(std::lround(2 * hw / 0.75)));
            for (int q = 0; q <= panes; ++q)
                out.solid.box({add(add(c, w.d, (-hw + 0.05) + (2 * hw - 0.1) * q / panes), w.n, e), w.d, 0.03, 0.03}, zf + 1.0, z + 0.1, white, Mesh::PosU | Mesh::NegU | Mesh::NegV);
            for (const double h0 : {zf + 0.98, z + 0.04})
                out.solid.box({add(c, w.n, e), w.d, hw - 0.02, 0.035}, h0, h0 + 0.07, white, Mesh::All & ~Mesh::PosV);
            out.solid.box({add(c, w.n, depth / 2), w.d, hw, depth / 2}, z + 0.1, z + 0.17, white, Mesh::All & ~Mesh::PosV);
        } else if (u > 1 - awnShare) {  // let down as far as each likes it
            const double drop = 0.35 + 0.9 * unit(h / 1009), far = depth + 0.35, lip = 0.18;
            const Pt a0 = add(add(c, w.n, 0.06), w.d, -hw), a1 = add(add(c, w.n, 0.06), w.d, hw), o0 = add(a0, w.n, far), o1 = add(a1, w.n, far);
            const Rgb tone = scale(canvas, 0.8f + 0.4f * float(unit(h / 7919)));
            out.thin.quad(at(o0, z - drop), at(o1, z - drop), at(a1, z), at(a0, z), tone);
            out.thin.quad(at(o0, z - drop - lip), at(o1, z - drop - lip), at(o1, z - drop), at(o0, z - drop), scale(tone, 0.85f));
            out.solid.box({add(c, w.n, 0.07), w.d, hw, 0.07}, z - 0.05, z + 0.08, {0.60f, 0.60f, 0.58f}, Mesh::All & ~Mesh::PosV);
        }
    };
    std::vector<std::vector<char>> hasBalcony(walls.size());
    for (size_t i = 0; i < walls.size(); ++i) {
        hasBalcony[i].assign(bayOpen[i].size(), 0);
        if (!balconies || bayOpen[i].empty()) continue;
        const Wall& w = walls[i];
        const int n = w.bays;
        const bool allOpen = std::all_of(bayOpen[i].begin(), bayOpen[i].end(), [](char c) { return c != 0; });
        // no first-floor balcony over a shop's awning or sign, or over the entrance canopy
        const bool anyShop = std::any_of(hasShop[i].begin(), hasShop[i].end(), [](char c) { return c != 0; });
        if (pattern == 2 && allOpen && w.len <= 30 && w.len >= 3.0) {
            std::fill(hasBalcony[i].begin(), hasBalcony[i].end(), 1);
            for (int k = (anyShop || int(i) == entWall) ? 2 : 1; k < floors; ++k) {
                const double zf = r.ground + k * r.floorM;
                if (zf + 1.2 > r.eave) break;
                balcony(w, add(w.a, w.d, w.len / 2), w.len / 2 - 0.4, zf);
                for (int j = 0; j < n; ++j) livedIn(w, w.bayCentre(j), std::clamp(w.bayW / 2 - 0.4, 0.7, 1.6), zf, x.h(100, int64_t(i) * 64 + j, k));
            }
            continue;
        }
        for (int j = 0; j < n; ++j) {
            if (!bayOpen[i][size_t(j)] || w.bayW < 2.2) continue;
            if (pattern == 1 && j % 2) continue;
            if (pattern == 3 && n > 2 && (j == 0 || j == n - 1)) continue;
            hasBalcony[i][size_t(j)] = 1;
            const double hw = std::clamp(w.bayW * 0.3, 0.7, 1.2);
            for (int k = 1; k < floors; ++k) {
                const double zf = r.ground + k * r.floorM;
                if (zf + 1.2 > r.eave) break;
                if (k == 1 && ((int(i) == entWall && j == entBay) || hasShop[i][size_t(j)])) continue;
                balcony(w, w.bayCentre(j), hw, zf);
                livedIn(w, w.bayCentre(j), hw, zf, x.h(100, int64_t(i) * 64 + j, k));
            }
        }
    }

    // AC units beside some windows without a balcony.
    const Rgb acColor{0.80f, 0.80f, 0.78f};
    for (size_t i = 0; i < walls.size() && !r.glass; ++i)
        for (int j = 0; j < int(bayOpen[i].size()); ++j) {
            const Wall& w = walls[i];
            if (!bayOpen[i][size_t(j)] || hasBalcony[i][size_t(j)] || w.bayW < 3.0) continue;
            for (int k = 1; k < floors; ++k) {
                const double zf = r.ground + k * r.floorM;
                if (zf + 1.0 > r.eave) break;
                const uint64_t ha = x.h(101, int64_t(i) * 64 + j, k);
                if (unit(ha) >= p.facadeAcShare) continue;
                const double off = (ha % 2 ? 1 : -1) * (w.bayW / 2 - 0.5);
                out.solid.box({add(add(w.bayCentre(j), w.d, off), w.n, 0.15), w.d, 0.4, 0.15}, zf + 0.25, zf + 0.8,
                              acColor, Mesh::All & ~Mesh::PosV);
            }
        }

    if (r.roof) return sloped(r, p, out);
    // Roof clutter: water tanks and AC units, clear of the housing, the panels and each other.
    std::vector<Obb> taken = plan.solar;
    if (plan.housing) taken.push_back(plan.house);
    const Pt v = left(plan.axis);
    auto spot = [&](double hu, double hv, uint64_t salt) -> std::optional<Obb> {
        for (int t = 0; t < 25; ++t) {
            const double pu = plan.u0 + (plan.u1 - plan.u0) * unit(x.h(salt, t, 1));
            const double pv = plan.v0 + (plan.v1 - plan.v0) * unit(x.h(salt, t, 2));
            const Obb o{add(add(Pt{0, 0}, plan.axis, pu), v, pv), plan.axis, hu, hv};
            if (!fits(r.rings, o, 0.6)) continue;
            if (std::any_of(taken.begin(), taken.end(), [&](const Obb& q) { return obbOverlap(o, q, 0.3); })) continue;
            return o;
        }
        return std::nullopt;
    };
    if (plan.area >= 80 && x.u(111) < p.clutterShare) {
        const int n = 2 + int(x.h(112) % 5);
        for (int k = 0; k < n; ++k) {
            const bool tank = x.h(113, k, 0) % 10 < 3;
            const auto o = tank ? spot(0.55, 0.55, 120 + k) : spot(0.45, 0.3, 120 + k);
            if (!o) continue;
            taken.push_back(*o);
            out.solid.box(*o, r.eave, r.eave + (tank ? 1.1 : 0.7), tank ? Rgb{0.86f, 0.86f, 0.84f} : Rgb{0.62f, 0.63f, 0.64f},
                          Mesh::All & ~Mesh::Bottom);
        }
    }
    // TV antenna: a mast with two cross bars, on the housing when there is one.
    if (x.u(131) < p.antennaShare) {
        std::optional<Obb> base;
        double z = r.eave;
        if (plan.housing) {
            base = Obb{add(plan.house.c, plan.axis, plan.house.hu * 0.5), plan.axis, 0.03, 0.03};
            z = plan.houseTop + 0.15;
        } else {
            base = spot(0.4, 0.4, 140);
        }
        if (base) {
            const Obb mast{base->c, plan.axis, 0.03, 0.03};
            out.solid.box(mast, z, z + 3.0, kMetal, Mesh::All & ~Mesh::Bottom);
            const Obb bar{base->c, v, 0.6, 0.015};
            out.solid.box(bar, z + 2.3, z + 2.33, kMetal);
            out.solid.box({base->c, v, 0.45, 0.015}, z + 2.7, z + 2.73, kMetal);
        }
    }
}

namespace {
constexpr unsigned kNoBack = Mesh::All & ~Mesh::PosV;  // of boxes on a wall

struct Yard {  // the walls of a building and how to put things on them
    const Request& r;
    const Ctx x;
    Parts& out;
    std::vector<Wall> walls;
    std::vector<char> open;
    int longest = -1;
    Yard(const Request& q, const DetailParams& p, Parts& o) : r(q), x{q, p}, out(o), walls(exteriorWalls(q, q.bayM)) {
        for (size_t i = 0; i < walls.size(); ++i) {
            open.push_back(walls[i].len >= 1.5 && x.wallOpen(walls[i]));
            if (open[i] && (longest < 0 || walls[i].len > walls[size_t(longest)].len)) longest = int(i);
        }
    }
    double over(const Pt& p) const { return r.roof ? std::max(0.0, r.roof(p)) : 0; }
    Pt on(const Wall& w, double s, double out_) const { return add(add(w.a, w.d, s), w.n, out_); }
    // a box on a wall: from s0 to s1 along it, standing `deep` out
    void slab(const Wall& w, double s0, double s1, double z0, double z1, double deep, const Rgb& c, unsigned faces = kNoBack) {
        out.solid.box({on(w, (s0 + s1) / 2, deep / 2), w.d, (s1 - s0) / 2, deep / 2}, z0, z1, c, faces);
    }
    void sheet(const Wall& w, double s0, double s1, double z0, double z1, double out_, const Rgb& c) {
        out.solid.quad(at(on(w, s0, out_), z0), at(on(w, s1, out_), z0), at(on(w, s1, out_), z1), at(on(w, s0, out_), z1), c);
    }
    // a door with its frame, leaf and step; true if it fits
    void door(const Wall& w, double s, double wide, double high, const Rgb& leaf, const Rgb& frame, bool two) {
        const double z = x.terrain(on(w, s, 0.8)), h = wide / 2;
        slab(w, s - h - 0.12, s - h, z - 0.1, z + high + 0.12, 0.08, frame);
        slab(w, s + h, s + h + 0.12, z - 0.1, z + high + 0.12, 0.08, frame);
        slab(w, s - h, s + h, z + high, z + high + 0.12, 0.08, frame);
        sheet(w, s - h, s + h, z, z + high, 0.02, leaf);
        const Rgb panel = scale(leaf, 0.72f);
        for (int k = 0; k < (two ? 2 : 1); ++k) {
            const double a = s - h + (two ? k * h : 0.0), b = two ? a + h : s + h;
            sheet(w, a + 0.12, b - 0.12, z + 0.15, z + high * 0.42, 0.03, panel);
            sheet(w, a + 0.12, b - 0.12, z + high * 0.5, z + high - 0.15, 0.03, panel);
        }
        slab(w, s - h - 0.2, s + h + 0.2, z - 0.4, z + 0.03, 0.35, kStone);
    }
    // the stones of an arch round the point s, z of a wall, from angle a0 to a1, standing `deep` out
    void arch(const Wall& w, double s, double z, double r0, double r1, double a0, double a1, int n, double deep, const Rgb& c) {
        for (int k = 0; k < n; ++k) {
            const double p = a0 + (a1 - a0) * k / n, q = a0 + (a1 - a0) * (k + 1) / n;
            auto e = [&](double rr, double a, double o) { return at(on(w, s - rr * std::cos(a), o), z + rr * std::sin(a)); };
            out.solid.quad(e(r0, p, deep), e(r0, q, deep), e(r1, q, deep), e(r1, p, deep), c);
            out.thin.quad(e(r1, p, 0), e(r1, q, 0), e(r1, q, deep), e(r1, p, deep), c);
            out.thin.quad(e(r0, p, 0), e(r0, q, 0), e(r0, q, deep), e(r0, p, deep), scale(c, 0.8f));
        }
    }
    // the same filled: the glass or the leaf under an arch
    void fan(const Wall& w, double s, double z, double rr, double a0, double a1, int n, double o, const Rgb& c) {
        for (int k = 0; k < n; ++k) {
            const double p = a0 + (a1 - a0) * k / n, q = a0 + (a1 - a0) * (k + 1) / n, m = (p + q) / 2;
            auto e = [&](double a, double f) { return at(on(w, s - rr * f * std::cos(a), o), z + rr * f * std::sin(a)); };
            out.solid.quad(at(on(w, s, o), z), e(q, 1), e(m, 1), e(p, 1), c);
        }
    }
    // gutters under level eaves, with a downpipe at one end
    void gutters(const Rgb& c) {
        for (size_t i = 0; i < walls.size(); ++i) {
            const Wall& w = walls[i];
            if (!open[i] || over(w.a) > 0.05 || over(w.b) > 0.05 || over(add(w.a, w.d, w.len / 2)) > 0.05) continue;
            const double z = r.eave - r.drop, d = r.overhang;
            // on round free corners as far as the eaves do, not past a neighbour's wall
            const double s0 = r.open(on(w, -d - 0.3, 0.3)) ? -d * 0.9 : 0.05, s1 = w.len + (r.open(on(w, w.len + d + 0.3, 0.3)) ? d * 0.9 : -0.05);
            out.solid.box({on(w, (s0 + s1) / 2, d + 0.055), w.d, (s1 - s0) / 2, 0.055}, z - 0.12, z - 0.01, c, Mesh::All & ~Mesh::PosV);
            const double s = x.h(210, int64_t(i), 0) % 2 ? 0.25 : w.len - 0.25;
            const Pt foot = on(w, s, 0.07), top = on(w, s, d + 0.05);
            const double g = x.terrain(foot);
            out.solid.box({foot, w.d, 0.045, 0.045}, g - 0.1, z - 0.35, c, Mesh::PosU | Mesh::NegU | Mesh::NegV);
            for (const double e : {-0.045, 0.045}) {  // the bend up to the gutter: its two sides
                const Pt p0 = add(foot, w.d, e), p1 = add(top, w.d, e);
                out.thin.quad(at(p0, z - 0.45), at(p0, z - 0.33), at(p1, z - 0.06), at(p1, z - 0.16), c);
            }
            out.thin.quad(at(add(foot, w.d, -0.045), z - 0.45), at(add(foot, w.d, 0.045), z - 0.45), at(add(top, w.d, 0.045), z - 0.16), at(add(top, w.d, -0.045), z - 0.16), c);
        }
    }
};

void chimneys(Yard& y);

void house(Yard& y, bool shed) {
    const Request& r = y.r;
    const Ctx& x = y.x;
    static const Rgb woods[] = {{0.16f, 0.08f, 0.04f}, {0.05f, 0.10f, 0.07f}, {0.30f, 0.17f, 0.09f}, {0.10f, 0.11f, 0.12f}, {0.55f, 0.54f, 0.50f}};
    const Rgb leaf = woods[x.h(201) % 5], trim = x.h(202) % 3 ? kStone : scale(r.wall, 1.15f);
    if (y.longest >= 0) {
        const Wall& w = y.walls[size_t(y.longest)];
        // between two windows of the picture, or beside the only one
        const int n = std::max(w.bays, 1), j = 1 + int(x.h(203) % uint64_t(std::max(n - 1, 1)));
        const double s = n > 1 ? j * w.bayW : shed && r.floorM <= 0 ? w.len / 2 : 0.85, wide = shed ? 1.0 : 0.9;
        if (w.len > wide + 0.8) {
            y.door(w, s, wide, 2.1, leaf, trim, shed && wide > 1.5);
            const double z = x.terrain(y.on(w, s, 0.8));
            if (!shed && x.u(204) < 0.45 && z + 2.75 < r.ground + r.floorM + 0.6) {  // a little roof over it
                const Rgb tile{0.36f, 0.16f, 0.09f};
                const Pt a = y.on(w, s - 0.95, 0), b = y.on(w, s + 0.95, 0), c = y.on(w, s + 0.95, 0.8), d = y.on(w, s - 0.95, 0.8);
                y.out.thin.quad(at(d, z + 2.42), at(c, z + 2.42), at(b, z + 2.78), at(a, z + 2.78), tile);
                y.slab(w, s - 0.95, s + 0.95, z + 2.36, z + 2.42, 0.8, scale(trim, 0.9f));
            }
            if (!shed)  // a lamp beside the door
                y.slab(w, s + wide / 2 + 0.28, s + wide / 2 + 0.40, z + 1.95, z + 2.2, 0.14, {0.05f, 0.05f, 0.05f});
        }
    }
    y.gutters(x.h(205) % 2 ? Rgb{0.33f, 0.20f, 0.13f} : Rgb{0.45f, 0.46f, 0.46f});
    if (!shed && r.roof) chimneys(y);
}

// Chimneys near the ridge.
void chimneys(Yard& y) {
    const Request& r = y.r;
    const Ctx& x = y.x;
    const RoofPlan plan = planRoof(x);
    if (plan.area < 45) return;
    const int count = x.u(206) < 0.8 ? 1 + int(plan.area > 160 && x.u(207) < 0.6) : 0;
    const Pt v = left(plan.axis);
    const double ridge = r.eave + y.over(add(Pt{0, 0}, plan.centroid, 1.0));
    for (int k = 0; k < count; ++k) {
        const double along = (k ? -1 : 1) * (plan.u1 - plan.u0) * (0.18 + 0.14 * x.u(208 + uint64_t(k)));
        const Obb o{add(add(plan.centroid, plan.axis, along), v, (x.h(211, k, 0) % 2 ? 1 : -1) * 0.9), plan.axis, 0.34, 0.24};
        if (!fits(r.rings, o, 0.5)) continue;
        double low = 1e9;
        for (const Pt& c : o.corners()) low = std::min(low, r.eave + y.over(c));
        const double top = std::max(ridge, low) + 0.75;
        y.out.solid.box(o, low - 0.1, top, scale(r.wall, 0.95f), Mesh::All & ~Mesh::Bottom);
        Obb lid = o; lid.hu += 0.07; lid.hv += 0.07;
        y.out.solid.box(lid, top - 0.16, top - 0.08, kStone);
        for (const double side : {-1.0, 1.0}) y.out.solid.box({add(o.c, o.u, side * 0.2), o.u, 0.08, 0.18}, top, top + 0.16, {0.10f, 0.09f, 0.08f}, Mesh::All & ~Mesh::Bottom);
        y.out.solid.box(lid, top + 0.16, top + 0.22, kStone);
        if (k == 0 && x.u(212) < 0.6) {  // the aerial on it
            const Pt m = add(o.c, o.u, 0.42);
            y.out.solid.box({m, o.u, 0.02, 0.02}, top - 0.9, top + 1.7, kMetal, Mesh::All & ~Mesh::Bottom);
            y.out.solid.box({m, v, 0.55, 0.012}, top + 1.5, top + 1.525, kMetal);
            for (int e = -3; e <= 3; ++e) y.out.solid.box({add(m, v, e * 0.16), o.u, 0.22 - 0.02 * std::abs(e), 0.008}, top + 1.53, top + 1.545, kMetal);
        }
    }
}

void hall(Yard& y) {
    const Request& r = y.r;
    const Ctx& x = y.x;
    static const Rgb doors[] = {{0.50f, 0.51f, 0.51f}, {0.06f, 0.14f, 0.30f}, {0.60f, 0.60f, 0.57f}, {0.30f, 0.06f, 0.05f}, {0.06f, 0.20f, 0.12f}};
    const Rgb leaf = doors[x.h(221) % 5], frame{0.16f, 0.17f, 0.18f}, base{0.48f, 0.47f, 0.44f};
    const double high = std::min(4.5, r.eave - r.ground - 0.9);
    for (size_t i = 0; i < y.walls.size(); ++i) {
        const Wall& w = y.walls[i];
        if (!y.open[i] || w.len < 3) continue;
        std::vector<std::pair<double, double>> gaps;  // where the plinth stops
        if (int(i) == y.longest && high > 2.2) {      // loading doors, and one for people
            const int n = std::clamp(int(w.len / 13), 1, 6);
            const double wide = std::min(4.0, w.len / n - 2.6);
            for (int k = 0; k < n && wide > 2; ++k) {
                const double s = w.len * (k + 0.5) / n, z = x.terrain(y.on(w, s, 1.0)), h = wide / 2;
                if (z > r.ground + 1.2 || z < r.ground - 1.5) continue;
                y.slab(w, s - h - 0.2, s - h, z - 0.1, z + high + 0.25, 0.14, frame);
                y.slab(w, s + h, s + h + 0.2, z - 0.1, z + high + 0.25, 0.14, frame);
                y.slab(w, s - h, s + h, z + high, z + high + 0.25, 0.22, frame);
                const int slats = std::max(4, int(high / 0.5));
                for (int q = 0; q < slats; ++q)
                    y.sheet(w, s - h, s + h, z + high * q / slats, z + high * (q + 1) / slats, 0.03, scale(leaf, q % 2 ? 0.93f : 1.0f));
                for (const double e : {-h - 0.45, h + 0.45})  // posts that keep lorries off
                    y.out.solid.box({y.on(w, s + e, 0.7), w.d, 0.07, 0.07}, z - 0.2, z + 1.0, {0.75f, 0.52f, 0.03f}, Mesh::All & ~Mesh::Bottom);
                gaps.push_back({s - h - 0.2, s + h + 0.2});
                if (k == 0 && s + h + 1.9 < w.len) {
                    y.door(w, s + h + 1.3, 0.95, 2.1, frame, {0.45f, 0.46f, 0.46f}, false);
                    gaps.push_back({s + h + 0.7, s + h + 1.9});
                }
            }
        }
        // a concrete foot between the doors
        double from = 0;
        for (auto [a, b] : gaps) { if (a > from + 0.05) y.slab(w, from, a, r.ground - 1.0, r.ground + 0.55, 0.05, base, Mesh::Top | Mesh::NegV | Mesh::PosU | Mesh::NegU); from = std::max(from, b); }
        if (w.len > from + 0.05) y.slab(w, from, w.len, r.ground - 1.0, r.ground + 0.55, 0.05, base, Mesh::Top | Mesh::NegV | Mesh::PosU | Mesh::NegU);
        // a row of windows under the eaves
        if (r.eave - r.ground > 5.6 && w.len > 8 && x.h(222) % 4 != 0) {
            const double z = r.eave - 1.75;
            const int n = int((w.len - 2) / 5);
            for (int k = 0; k < n; ++k) {
                const double s = 1 + (w.len - 2) * (k + 0.5) / n;
                y.slab(w, s - 1.95, s + 1.95, z - 0.06, z + 1.06, 0.03, {0.42f, 0.43f, 0.43f});
                for (int q = 0; q < 3; ++q) y.sheet(w, s - 1.88 + q * 1.27, s - 0.66 + q * 1.27, z, z + 1.0, 0.035, {0.05f, 0.065f, 0.075f});
            }
        }
    }
    y.gutters({0.36f, 0.38f, 0.39f});
    const RoofPlan plan = planRoof(x);
    if (plan.area < 150) return;
    const Pt v = left(plan.axis);
    const double half = (plan.v1 - plan.v0) / 2, mid = (plan.v0 + plan.v1) / 2;
    auto p = [&](double u, double c) { return Pt{plan.axis[0] * u + v[0] * (mid + c), plan.axis[1] * u + v[1] * (mid + c)}; };
    const int n = int((plan.u1 - plan.u0) / 6.5);
    for (int k = 0; k < n; ++k) {
        const double u = plan.u0 + (plan.u1 - plan.u0) * (k + 0.5) / n;
        for (const double side : {-1.0, 1.0}) {  // rooflights
            const Pt a = p(u - 0.5, side * half * 0.25), b = p(u + 0.5, side * half * 0.25), c = p(u + 0.5, side * half * 0.80), d = p(u - 0.5, side * half * 0.80);
            if (!fits(r.rings, {p(u, side * half * 0.52), plan.axis, 0.5, half * 0.28}, 0.4)) continue;
            auto z = [&](const Pt& q) { return at(q, r.eave + y.over(q) + 0.035); };
            const Rgb pale{0.62f, 0.66f, 0.66f};
            if (side > 0) y.out.solid.quad(z(a), z(b), z(c), z(d), pale); else y.out.solid.quad(z(d), z(c), z(b), z(a), pale);
        }
        const Obb vent{p(u + 2.2, 0), plan.axis, 0.45, 0.45};
        if (k % 2 == 0 && fits(r.rings, vent, 1.0)) {
            const double z = r.eave + y.over(vent.c);
            y.out.solid.box(vent, z - 0.25, z + 0.55, {0.50f, 0.52f, 0.53f}, Mesh::All & ~Mesh::Bottom);
            Obb lid = vent; lid.hu += 0.12; lid.hv += 0.12;
            y.out.solid.box(lid, z + 0.65, z + 0.72, {0.42f, 0.44f, 0.45f});
        }
    }
}

void church(Yard& y) {
    const Request& r = y.r;
    const Ctx& x = y.x;
    const RoofPlan plan = planRoof(x);
    const double tall = r.eave - r.ground;
    const Rgb dark{0.03f, 0.035f, 0.045f}, wood{0.17f, 0.09f, 0.045f}, stone{0.50f, 0.46f, 0.38f};
    int front = -1;
    for (size_t i = 0; i < y.walls.size(); ++i) {  // the gable end that is free
        const Wall& w = y.walls[i];
        if (y.open[i] && w.len > 3 && std::abs(w.d[0] * plan.axis[0] + w.d[1] * plan.axis[1]) < 0.5 && (front < 0 || w.len > y.walls[size_t(front)].len)) front = int(i);
    }
    if (front < 0) front = y.longest;
    auto ring = [&](auto&&... a) { y.arch(a...); };
    auto fan = [&](auto&&... a) { y.fan(a...); };
    const double pi = 3.14159265358979;
    if (front >= 0) {
        const Wall& w = y.walls[size_t(front)];
        const double s = w.len / 2, z = x.terrain(y.on(w, s, 1.0)), h = std::clamp(w.len * 0.11, 0.8, 1.3), jamb = std::min(2.3, tall * 0.35);
        for (const double e : {-1.0, 1.0}) y.slab(w, s + e * (h + 0.22) - 0.22, s + e * (h + 0.22) + 0.22, z - 0.2, z + jamb, 0.22, stone);
        y.sheet(w, s - h, s + h, z, z + jamb, 0.03, wood);
        for (int k = 0; k < 6; ++k) y.sheet(w, s - h + k * h / 3 + 0.03, s - h + (k + 1) * h / 3 - 0.03, z + 0.1, z + jamb - 0.05, 0.045, scale(wood, 0.75f));
        fan(w, s, z + jamb, h, 0, pi, 8, 0.03, scale(wood, 0.85f));
        ring(w, s, z + jamb, h, h + 0.44, 0, pi, 9, 0.22, stone);
        for (int k = 0; k < 2; ++k) y.slab(w, s - h - 0.9 + k * 0.3, s + h + 0.9 - k * 0.3, z - 0.4, z + 0.0 + 0.13 * k - 0.1, 1.0 - 0.35 * k, kStone);
        const double eye = std::clamp(w.len * 0.075, 0.45, 1.1), ez = std::min(r.eave + 0.2, z + jamb + h + 0.44 + eye + 0.9);
        if (ez + eye + 0.3 < r.eave + y.over(add(w.a, w.d, s))) {
            fan(w, s, ez, eye, 0, 2 * pi, 14, 0.03, dark);
            ring(w, s, ez, eye, eye + 0.25, 0, 2 * pi, 14, 0.12, stone);
            for (int k = 0; k < 4; ++k) {  // tracery
                const double a = pi * k / 4, c = std::cos(a) * eye, q = std::sin(a) * eye, t = 0.035;
                const double nx = -std::sin(a) * t, nz = std::cos(a) * t;
                auto e = [&](double u, double v) { return at(y.on(w, s + u, 0.05), ez + v); };
                y.out.thin.quad(e(-c - nx, -q - nz), e(c - nx, q - nz), e(c + nx, q + nz), e(-c + nx, -q + nz), stone);
            }
        }
        if (r.roof && y.over(add(w.a, w.d, s)) > 0.8) {  // bell gable: two arches and a gable with a cross
            const double foot = r.eave + y.over(add(w.a, w.d, s - 1.6)) - 0.3, top = r.eave + y.over(add(w.a, w.d, s)) + 0.5, t = 0.35;
            auto pier = [&](double a, double b, double z0, double z1) { y.out.solid.box({y.on(w, (a + b) / 2, -t), w.d, (b - a) / 2, t}, z0, z1, stone, Mesh::All); };
            pier(s - 1.6, s + 1.6, foot, top);
            for (const double c : {-1.35, 0.0, 1.35}) pier(s + c - 0.25, s + c + 0.25, top, top + 1.5);
            pier(s - 1.6, s + 1.6, top + 1.5, top + 1.95);
            const Pt a0 = y.on(w, s - 1.75, 0.08), b0 = y.on(w, s + 1.75, 0.08), a1 = y.on(w, s - 1.75, -2 * t - 0.08), b1 = y.on(w, s + 1.75, -2 * t - 0.08), m0 = y.on(w, s, 0.08), m1 = y.on(w, s, -2 * t - 0.08);
            const double g = top + 1.95, k = top + 2.75;
            y.out.solid.quad(at(a0, g), at(b0, g), at(m0, k), at(m0, k), stone);
            y.out.solid.quad(at(b1, g), at(a1, g), at(m1, k), at(m1, k), stone);
            y.out.solid.quad(at(b0, g), at(b1, g), at(m1, k), at(m0, k), scale(stone, 0.9f));
            y.out.solid.quad(at(a1, g), at(a0, g), at(m0, k), at(m1, k), scale(stone, 0.9f));
            y.out.solid.quad(at(a0, g), at(a1, g), at(b1, g), at(b0, g), scale(stone, 0.8f));
            y.out.solid.box({y.on(w, s, -t), w.d, 0.04, 0.04}, k - 0.05, k + 0.9, kMetal, Mesh::All & ~Mesh::Bottom);
            y.out.solid.box({y.on(w, s, -t), w.d, 0.24, 0.035}, k + 0.55, k + 0.63, kMetal);
            for (const double c : {-0.675, 0.675}) {  // bells
                const Rgb bronze{0.13f, 0.11f, 0.06f};
                const double prof[][2] = {{0.33, 0.35}, {0.25, 0.48}, {0.19, 0.80}, {0.13, 0.95}, {0.0, 1.0}};
                for (int q = 0; q + 1 < 5; ++q)
                    for (int e = 0; e < 10; ++e) {
                        const double p0 = 2 * pi * e / 10, p1 = 2 * pi * (e + 1) / 10;
                        auto pt = [&](int lv, double a) { return at(add(add(y.on(w, s + c, -t), w.d, prof[lv][0] * std::cos(a)), w.n, -prof[lv][0] * std::sin(a)), top + prof[lv][1]); };
                        y.out.thin.quad(pt(q, p0), pt(q, p1), pt(q + 1, p1), pt(q + 1, p0), bronze);
                    }
                y.out.solid.box({y.on(w, s + c, -t), w.d, 0.42, 0.05}, top + 1.0, top + 1.12, wood);
            }
        }
    }
    for (size_t i = 0; i < y.walls.size(); ++i) {  // buttresses with tall windows between them
        const Wall& w = y.walls[i];
        if (!y.open[i] || int(i) == front || w.len < 7) continue;
        const int n = int(w.len / 4.6);
        const double top = r.eave - std::min(1.0, tall * 0.18);
        for (int k = 0; k <= n; ++k) {
            const double s = std::clamp(w.len * k / n, 0.4, w.len - 0.4);
            y.slab(w, s - 0.35, s + 0.35, r.ground - 1.0, top - 0.6, 0.65, stone, Mesh::PosU | Mesh::NegU | Mesh::NegV);
            const Pt a = y.on(w, s - 0.35, 0.65), b = y.on(w, s + 0.35, 0.65), c = y.on(w, s + 0.35, 0), d = y.on(w, s - 0.35, 0);
            y.out.solid.quad(at(a, top - 0.6), at(b, top - 0.6), at(c, top), at(d, top), scale(stone, 0.92f));
            y.out.solid.quad(at(b, top - 0.6), at(c, top - 0.6), at(c, top), at(c, top), stone);
            y.out.solid.quad(at(d, top - 0.6), at(a, top - 0.6), at(d, top), at(d, top), stone);
            if (k == n || tall < 4) continue;
            const double m = w.len * (k + 0.5) / n, h = std::min(2.2, tall * 0.35), z = r.ground + tall * 0.42;
            y.slab(w, m - 0.62, m + 0.62, z - 0.18, z, 0.12, stone);
            y.sheet(w, m - 0.4, m + 0.4, z, z + h, 0.02, dark);
            fan(w, m, z + h, 0.4, 0, pi, 6, 0.02, dark);
            for (const double e : {-1.0, 1.0}) y.slab(w, m + e * 0.5 - 0.1, m + e * 0.5 + 0.1, z, z + h, 0.08, stone);
            ring(w, m, z + h, 0.4, 0.6, 0, pi, 6, 0.08, stone);
            y.slab(w, m - 0.02, m + 0.02, z, z + h + 0.38, 0.05, stone);
        }
    }
}
// A bell tower: courses of stone round it, and arched openings with their bells under the roof. Nothing below that, for a neighbour
// may stand against it there.
void tower(Yard& y) {
    const Request& r = y.r;
    const double pi = 3.14159265358979, tall = r.eave - r.ground;
    const Rgb dark{0.025f, 0.027f, 0.032f}, stone{0.50f, 0.46f, 0.38f}, bronze{0.13f, 0.11f, 0.06f};
    double widest = 0;
    for (const Wall& w : y.walls) widest = std::max(widest, w.len);
    const double bell = std::clamp(widest * 0.85, 2.0, 4.6);
    auto course = [&](const Wall& w, double z0, double z1, double deep) { y.slab(w, -deep, w.len + deep, z0, z1, deep, stone, Mesh::All); };
    for (const Wall& w : y.walls) {
        course(w, r.eave - 0.45, r.eave - 0.02, 0.26);
        course(w, r.eave - 0.75, r.eave - 0.45, 0.13);
        if (tall < bell + 3.5) continue;
        course(w, r.eave - bell - 1.0, r.eave - bell - 0.7, 0.14);
        for (double z = r.eave - bell - 6.5; z > r.ground + 4; z -= 5.5) course(w, z, z + 0.22, 0.08);
        if (w.len < 1.5) continue;
        const int n = w.len > 5.2 ? 2 : 1;
        const double half = std::min(0.72, ((w.len - 1.0) / n - 0.5) / 2);
        if (half < 0.24) continue;
        const double z = r.eave - bell - 0.45, h = bell - 0.95 - half;  // sill, and height up to where the arch begins
        for (int k = 0; k < n; ++k) {
            const double s = w.len / 2 + (k - (n - 1) / 2.0) * (2 * half + 0.8);
            y.sheet(w, s - half, s + half, z, z + h, 0.02, dark);
            y.fan(w, s, z + h, half, 0, pi, 8, 0.02, dark);
            for (const double e : {-1.0, 1.0}) y.slab(w, s + e * (half + 0.11) - 0.11, s + e * (half + 0.11) + 0.11, z, z + h, 0.12, stone);
            y.arch(w, s, z + h, half, half + 0.22, 0, pi, 9, 0.12, stone);
            y.slab(w, s - half - 0.3, s + half + 0.3, z - 0.2, z, 0.2, stone);
            // the bell, seen in front of the dark, and the beam that it hangs from
            const double b = half * 0.72, top = z + h + 0.05;
            const double prof[][2] = {{1.0, -1.35}, {0.72, -1.0}, {0.56, -0.35}, {0.3, -0.05}};
            for (int q = 0; q < 3; ++q)
                y.out.solid.quad(at(y.on(w, s - b * prof[q][0], 0.05), top + b * prof[q][1]), at(y.on(w, s + b * prof[q][0], 0.05), top + b * prof[q][1]),
                                 at(y.on(w, s + b * prof[q + 1][0], 0.05), top + b * prof[q + 1][1]), at(y.on(w, s - b * prof[q + 1][0], 0.05), top + b * prof[q + 1][1]), bronze);
            y.slab(w, s - half, s + half, top, top + 0.12, 0.06, {0.17f, 0.09f, 0.045f});
        }
    }
}
}  // namespace

namespace {
// On the slopes of a city building: gutters, chimneys, and an antenna standing in the tiles.
void sloped(const Request& r, const DetailParams& p, Parts& out) {
    Yard y(r, p, out);
    y.gutters(Rgb{0.45f, 0.46f, 0.46f});
    chimneys(y);
    const RoofPlan plan = planRoof(y.x);
    const Obb mast{add(plan.centroid, plan.axis, (plan.u1 - plan.u0) * 0.08), plan.axis, 0.03, 0.03};
    if (y.x.u(131) >= p.antennaShare || !fits(r.rings, mast, 0.6)) return;
    const double z = r.eave + y.over(mast.c);
    const Pt v = left(plan.axis);
    out.solid.box(mast, z - 0.1, z + 2.6, kMetal, Mesh::All & ~Mesh::Bottom);
    out.solid.box({mast.c, v, 0.6, 0.015}, z + 2.1, z + 2.13, kMetal);
    out.solid.box({mast.c, v, 0.45, 0.015}, z + 2.4, z + 2.43, kMetal);
}
}  // namespace

void trimParts(const Request& r, Trim kind, Parts& out) {
    if (kind == Trim::None || r.rings.empty()) return;
    const DetailParams none;
    Yard y(r, none, out);
    if (kind == Trim::Hall) hall(y);
    else if (kind == Trim::Church) church(y);
    else if (kind == Trim::Tower) tower(y);
    else house(y, kind == Trim::Shed);
}

}  // namespace st::bdetail
