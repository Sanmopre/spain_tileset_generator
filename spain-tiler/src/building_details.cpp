#include "building_details.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace st::bdetail {

double signedArea(const Ring& r) {
    double a = 0;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) a += (r[j][0] - r[i][0]) * (r[j][1] + r[i][1]);
    return a / 2;
}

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
    if (out.size() < 3 || std::abs(signedArea(out)) <= 0) return {};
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

bool insideRings(const std::vector<Ring>& rings, Pt p) {
    bool in = false;
    for (const auto& r : rings)
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
            if ((r[i][1] > p[1]) != (r[j][1] > p[1]) &&
                p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0])
                in = !in;
    return in;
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
        if (!insideRings(rings, c) || distToRings(rings, c) < margin) return false;
    if (!insideRings(rings, o.c)) return false;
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

void Mesh::quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Rgb& color) {
    const Vec3 n = normalize(cross(b - a, d - a));
    const uint32_t base = uint32_t(pos.size() / 3);
    for (const Vec3* p : {&a, &b, &c, &d}) {
        pos.insert(pos.end(), {(*p)[0], (*p)[1], (*p)[2]});
        nrm.insert(nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
        col.insert(col.end(), color.begin(), color.end());
    }
    idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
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
    plan.area = std::abs(signedArea(ext));
    for (auto& h : r.rings)
        if (&h != &ext) plan.area -= std::abs(signedArea(h));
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
    double cx = 0, cy = 0, aw = 0;
    for (size_t i = 0, j = ext.size() - 1; i < ext.size(); j = i++) {
        const double c = ext[j][0] * ext[i][1] - ext[i][0] * ext[j][1];
        cx += (ext[j][0] + ext[i][0]) * c;
        cy += (ext[j][1] + ext[i][1]) * c;
        aw += c;
    }
    plan.centroid = std::abs(aw) > 1e-9 ? Pt{cx / (3 * aw), cy / (3 * aw)} : ext[0];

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
        out.solid.box(plan.house, r.eave, plan.houseTop, scale(r.wall, 1.05f), Mesh::All & ~Mesh::Bottom);
        // a slab overhanging the housing
        Obb lid = plan.house;
        lid.hu += 0.12;
        lid.hv += 0.12;
        out.solid.box(lid, plan.houseTop, plan.houseTop + 0.15, scale(r.wall, 1.2f));
    }
    for (const Obb& s : plan.solar) {
        const double zl = r.eave + 0.25, zh = zl + 0.42;  // 1 m panel at 25 deg: 0.9 m deep, 0.42 m rise
        const double xa = s.c[0] - s.hu, xb = s.c[0] + s.hu, ys = s.c[1] - s.hv, yn = s.c[1] + s.hv;
        out.thin.quad({xa, ys, zl}, {xb, ys, zl}, {xb, yn, zh}, {xa, yn, zh}, kSolar);
    }
}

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
                out.solid.quad(at(g0, z + 0.05), at(g1, z + 0.05), at(g1, r.ground + 2.55), at(g0, r.ground + 2.55), kGlass);
                if (hs % 5 < 2) {  // awning, sloping out from the wall
                    const Rgb& col = awnings[(hs / 5) % 6];
                    const double ha = hw + 0.1;
                    const Pt a0 = add(c, w.d, -ha), a1 = add(c, w.d, ha);
                    out.thin.quad(at(add(a0, w.n, 1.1), r.ground + 2.5), at(add(a1, w.n, 1.1), r.ground + 2.5),
                                  at(a1, r.ground + 2.95), at(a0, r.ground + 2.95), col);
                } else {
                    const Rgb& col = signs[(hs / 5) % 6];
                    const Pt s0 = add(add(c, w.n, 0.06), w.d, -hw), s1 = add(add(c, w.n, 0.06), w.d, hw);
                    out.solid.quad(at(s0, r.ground + 2.6), at(s1, r.ground + 2.6), at(s1, r.ground + 2.9),
                                   at(s0, r.ground + 2.9), col);
                }
            }
    }

    // Balconies on the upper floors of the street walls, in one of four patterns per building.
    const bool balconies = r.balconies && x.u(91) < p.balconyShare;
    const int pattern = int(x.h(92) % 4);  // 0 every bay, 1 alternate bays, 2 one long balcony per wall, 3 inner bays
    const double depth = 0.6 + 0.4 * x.u(93);
    static const Rgb rails[] = {{0.05f, 0.05f, 0.055f}, {0.80f, 0.80f, 0.77f}, {0.0f, 0.0f, 0.0f}, {0.33f, 0.40f, 0.40f}};
    const int railStyle = int(x.h(94) % 4);
    const Rgb rail = railStyle == 2 ? scale(r.wall, 0.92f) : rails[railStyle];
    const Rgb slab = scale(kStone, 1.05f);
    auto balcony = [&](const Wall& w, Pt c, double hw, double zf) {
        // the slab's 15 cm ends are left out (invisible beyond a few metres): 12 triangles a balcony
        out.solid.box({add(c, w.n, depth / 2), w.d, hw, depth / 2}, zf - 0.15, zf, slab, Mesh::Top | Mesh::Bottom | Mesh::NegV);
        const Pt f0 = add(add(c, w.n, depth - 0.03), w.d, -hw + 0.03), f1 = add(add(c, w.n, depth - 0.03), w.d, hw - 0.03);
        const Pt b0 = add(c, w.d, -hw + 0.03), b1 = add(c, w.d, hw - 0.03);
        out.thin.quad(at(f0, zf), at(f1, zf), at(f1, zf + 1.0), at(f0, zf + 1.0), rail);
        out.thin.quad(at(b0, zf), at(f0, zf), at(f0, zf + 1.0), at(b0, zf + 1.0), rail);
        out.thin.quad(at(f1, zf), at(b1, zf), at(b1, zf + 1.0), at(f1, zf + 1.0), rail);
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
            }
        }
    }

    // AC units beside some windows without a balcony.
    const Rgb acColor{0.80f, 0.80f, 0.78f};
    for (size_t i = 0; i < walls.size(); ++i)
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

}  // namespace st::bdetail
