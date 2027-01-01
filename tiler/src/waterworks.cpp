// tiler waterworks: dams, weirs, piers, breakwaters, groynes and quays.
//
// Input: osm_waterworks and osm_waterworks_areas (build step osm) and the national hydrography's hydro_dams (crest heights,
// and dams OSM does not have); the water they stand in: water_bodies and norm/sea.gpkg.
//
// Dams. A 5 m elevation model often holds the dam, smeared over a cell or two. Where it does, the faces follow it: at every
// level the face lies just outside the ground, smoothed along the crest, so nothing of the terrain sticks out and
// an arch dam keeps its curve. Where the model was cleaned of the dam, the faces get the slope of their kind. The crest is one level: the
// mapped height, or that of the elevation model.
//
// Breakwaters, quays and solid piers. Each stretch of the outline is one of three things: land (nothing to draw), a quay
// (a vertical wall with a paved edge) or a rubble slope (rock armour, stone by stone from nearby). Which one follows
// from the height behind it and from how open the water in front of it is.
//
// Piers. floating=yes: pontoons just above the water, held by piles; else a deck on piles down to the sea floor.
//
// The mapped width, height and material win over every default. Everything here is procedural.
#include "waterworks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <numbers>
#include <set>

#include <mapbox/earcut.hpp>

#include "commands.hpp"
#include "landmarks.hpp"
#include "vectors.hpp"
#include "water_level.hpp"

namespace st::waterworks {

using obj::Mesh;
using obj::Part;
using obj::Rgb;
using obj::V3;

namespace {

constexpr double kPi = std::numbers::pi;

double dist(const Pt& a, const Pt& b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }
Pt lerp(const Pt& a, const Pt& b, double t) { return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t}; }
Pt direction(const Pt& a, const Pt& b) {
    const double l = dist(a, b);
    return l > 1e-9 ? Pt{(b[0] - a[0]) / l, (b[1] - a[1]) / l} : Pt{1, 0};
}
Pt off(const Pt& p, const Pt& n, double d) { return {p[0] + n[0] * d, p[1] + n[1] * d}; }
V3 at(const Pt& p, double z) { return {p[0], p[1], z}; }

double segmentDistance(const Pt& p, const Pt& a, const Pt& b) {
    const double dx = b[0] - a[0], dy = b[1] - a[1], l2 = dx * dx + dy * dy;
    const double t = l2 > 0 ? std::clamp(((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l2, 0.0, 1.0) : 0.0;
    return std::hypot(a[0] + dx * t - p[0], a[1] + dy * t - p[1]);
}

// Hash and smooth noise, the same in every run.
double hash(int64_t x, int64_t y, unsigned seed = 0) {
    uint64_t h = uint64_t(x) * 0x9E3779B97F4A7C15ull ^ uint64_t(y) * 0xC2B2AE3D27D4EB4Full ^ (uint64_t(seed) + 1) * 0x165667B19E3779F9ull;
    h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 29; h *= 0x94D049BB133111EBull; h ^= h >> 32;
    return double(h >> 11) / double(1ull << 53);
}
double noise(double x, double y, unsigned seed = 0) {
    const double fx = std::floor(x), fy = std::floor(y);
    double tx = x - fx, ty = y - fy;
    tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty);
    const int64_t i = int64_t(fx), j = int64_t(fy);
    const double a = hash(i, j, seed), b = hash(i + 1, j, seed), c = hash(i, j + 1, seed), d = hash(i + 1, j + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

double quantile(std::vector<double> v, double q) {
    std::erase_if(v, [](double x) { return !std::isfinite(x); });
    if (v.empty()) return NAN;
    const size_t k = std::min(v.size() - 1, size_t(q * double(v.size() - 1) + 0.5));
    std::nth_element(v.begin(), v.begin() + long(k), v.end());
    return v[k];
}

// Gaussian smoothing over the index, ends held; NaN values are left out (and filled from their neighbours).
std::vector<double> smooth(const std::vector<double>& v, double sigma, bool closed = false) {
    const int n = int(v.size()), r = std::max(1, int(std::ceil(sigma * 2.5)));
    std::vector<double> out(v.size(), NAN);
    for (int i = 0; i < n; ++i) {
        double sum = 0, w = 0;
        for (int k = -r; k <= r; ++k) {
            const int j = closed ? ((i + k) % n + n) % n : std::clamp(i + k, 0, n - 1);
            if (!std::isfinite(v[size_t(j)])) continue;
            const double g = std::exp(-0.5 * k * k / (sigma * sigma));
            sum += v[size_t(j)] * g;
            w += g;
        }
        if (w > 0) out[size_t(i)] = sum / w;
    }
    double last = NAN;
    for (auto& x : out) if (std::isfinite(x)) last = x; else x = last;
    for (auto it = out.rbegin(); it != out.rend(); ++it) if (std::isfinite(*it)) last = *it; else *it = last;
    return out;
}

std::vector<double> chain(const std::vector<Pt>& l) {
    std::vector<double> s(l.size(), 0.0);
    for (size_t i = 1; i < l.size(); ++i) s[i] = s[i - 1] + dist(l[i - 1], l[i]);
    return s;
}
// Unit tangents over a window of k points on both sides.
std::vector<Pt> tangents(const std::vector<Pt>& l, int k) {
    std::vector<Pt> t(l.size());
    const int n = int(l.size());
    for (int i = 0; i < n; ++i) t[size_t(i)] = direction(l[size_t(std::max(0, i - k))], l[size_t(std::min(n - 1, i + k))]);
    return t;
}

}  // namespace

// --- plain geometry ---------------------------------------------------------------------------------------------------
double springTide(double lon, double lat) {
    if (lat < 30.5) return 1.5;                            // the Canary Islands
    if (lat > 30.5 && lat < 34 && lon < -10) return 1.4;   // Madeira
    if (lon < -5.6 || lat > 42.9) return lat > 41.8 ? 2.5 : 2.0;  // the Atlantic: Biscay and Galicia, Portugal and the gulf of Cadiz
    return lon < -4.0 ? 0.6 : 0.3;                         // the Strait and the Mediterranean
}

std::vector<Pt> resample(const std::vector<Pt>& line, double step, bool closed) {
    std::vector<Pt> l = line, out;
    if (closed && !l.empty()) l.push_back(l.front());
    if (l.size() < 2) return l;
    const std::vector<double> s = chain(l);
    const int n = std::max(closed ? 3 : 1, int(std::round(s.back() / step)));
    size_t k = 0;
    for (int i = 0; i < n + (closed ? 0 : 1); ++i) {
        const double x = s.back() * i / n;
        while (k + 2 < l.size() && s[k + 1] < x) ++k;
        const double d = s[k + 1] - s[k];
        out.push_back(lerp(l[k], l[k + 1], d > 1e-9 ? std::clamp((x - s[k]) / d, 0.0, 1.0) : 0.0));
    }
    return out;
}

Ring ribbon(const std::vector<Pt>& line, double half) {
    const std::vector<Pt> l = resample(line, std::max(1.0, half / 2), false);
    if (l.size() < 2) return {};
    const std::vector<Pt> t = tangents(l, 1);
    Ring r;
    auto cap = [&](const Pt& p, double a0) {  // half a circle, counter-clockwise
        for (int k = 0; k <= 6; ++k) r.push_back({p[0] + half * std::cos(a0 + kPi * k / 6), p[1] + half * std::sin(a0 + kPi * k / 6)});
    };
    for (size_t i = 0; i < l.size(); ++i) r.push_back(off(l[i], {t[i][1], -t[i][0]}, half));
    cap(l.back(), std::atan2(t.back()[1], t.back()[0]) - kPi / 2);
    for (size_t i = l.size(); i-- > 0;) r.push_back(off(l[i], {-t[i][1], t[i][0]}, half));
    cap(l.front(), std::atan2(t.front()[1], t.front()[0]) + kPi / 2);
    return r;
}

std::vector<Pt> centreLine(const Ring& ring, double step) {
    const std::vector<Pt> r = resample(ring, step, true);
    if (r.size() < 8) return {};
    // the two ends: the points farthest from each other
    size_t a = 0, b = 0;
    double best = -1;
    for (size_t i = 0; i < r.size(); ++i)
        for (size_t j = i + 1; j < r.size(); ++j)
            if (const double d = dist(r[i], r[j]); d > best) best = d, a = i, b = j;
    std::vector<Pt> p(r.begin() + long(a), r.begin() + long(b) + 1), q;
    for (size_t i = a + r.size(); i + 1 > b; --i) q.push_back(r[i % r.size()]);
    // points of one side paired with the nearest of the other
    std::vector<Pt> mid;
    for (auto& x : p) {
        const Pt* near = &q[0];
        for (auto& y : q) if (dist(x, y) < dist(x, *near)) near = &y;
        mid.push_back(lerp(x, *near, 0.5));
    }
    std::vector<double> xs, ys;
    for (auto& m : mid) xs.push_back(m[0] - r[a][0]), ys.push_back(m[1] - r[a][1]);
    xs = smooth(xs, 2.0), ys = smooth(ys, 2.0);
    std::vector<Pt> out = {r[a]};
    for (size_t i = 1; i + 1 < xs.size(); ++i) {
        const Pt m = {xs[i] + r[a][0], ys[i] + r[a][1]};
        if (dist(m, out.back()) >= step * 0.5) out.push_back(m);
    }
    out.push_back(r[b]);
    return resample(out, step, false);
}

// --- dams -------------------------------------------------------------------------------------------------------------
V3 Dam::face(size_t i, size_t k, bool downstream) const {
    const double bottom = downstream ? bottomDown[i] : bottomUp[i];
    const double d = (downstream ? down : up)[i][k];
    return at(off(c[i], n[i], downstream ? d : -d), std::max(z[k], bottom));
}

double Dam::crestAt(const Pt& p) const {
    if (c.size() < 2) return NAN;
    double best = 1e300;
    size_t where = 0;
    for (size_t i = 0; i + 1 < c.size(); ++i)
        if (const double d = segmentDistance(p, c[i], c[i + 1]); d < best) best = d, where = i;
    if (best > half + 1.0) return NAN;
    // not past the ends
    if (where == 0 && (p[0] - c[0][0]) * (c[1][0] - c[0][0]) + (p[1] - c[0][1]) * (c[1][1] - c[0][1]) < 0) return NAN;
    const size_t e = c.size() - 1;
    if (where == e - 1 && (p[0] - c[e][0]) * (c[e - 1][0] - c[e][0]) + (p[1] - c[e][1]) * (c[e - 1][1] - c[e][1]) < 0) return NAN;
    return crest;
}

bool shapeDam(const DamInput& in, Dam& o) {
    constexpr double kStep = 1.5, kLevel = 1.5;
    std::vector<Pt> l = resample(in.axis, kStep, false);
    if (l.size() < 6) return false;
    const size_t N = l.size();
    const int wide = 6;
    auto ground = [&](const Pt& p) { return in.ground(p[0], p[1]); };
    // n points downstream
    int upstream = in.upstream;
    auto normals = [&] {
        std::vector<Pt> n = tangents(l, wide);
        for (auto& t : n) t = upstream > 0 ? Pt{t[1], -t[0]} : Pt{-t[1], t[0]};
        return n;
    };
    if (upstream == 0) {
        upstream = 1;
        const std::vector<Pt> n = normals();
        double balance = 0;
        for (size_t i = N / 4; i < N - N / 4; ++i)
            for (double d : {20.0, 30.0, 45.0}) {
                const double u = ground(off(l[i], n[i], -d)), w = ground(off(l[i], n[i], d));
                if (std::isfinite(u) && std::isfinite(w)) balance += u - w;
            }
        if (balance < 0) upstream = -1;
    }
    std::vector<Pt> n = normals();
    const size_t m0 = N / 5, m1 = N - N / 5;  // the middle, away from the abutments
    double water = in.water;
    if (!std::isfinite(water)) {
        std::vector<double> v;
        for (size_t i = m0; i < m1; ++i) v.push_back(ground(off(l[i], n[i], -25)));
        water = quantile(v, 0.3);
        if (!std::isfinite(water)) return false;
    }
    // is the dam in the elevation model?
    std::vector<double> top(N, NAN);
    for (size_t i = 0; i < N; ++i)
        for (double d = -14; d <= 14; d += 1)
            if (const double g = ground(off(l[i], n[i], d)); std::isfinite(g) && !(g <= top[i])) top[i] = g;
    const double middle = quantile({top.begin() + long(m0), top.begin() + long(m1)}, 0.5);
    o.inGround = std::isfinite(middle) && middle > water + 0.6;
    const double ends = std::min(quantile({top.begin(), top.begin() + 5}, 0.5), quantile({top.end() - 5, top.end()}, 0.5));
    if (o.inGround) {
        // (a little above most of it: what the elevation model has on the crest are parapets and noise)
        o.crest = quantile({top.begin() + long(m0), top.begin() + long(m1)}, 0.8);
        if (std::abs(in.crest - o.crest) < 3) o.crest = std::max(o.crest - 0.5, in.crest);
    } else if (std::isfinite(in.crest) && in.crest > water) {
        o.crest = in.crest;
    } else {
        o.crest = std::isfinite(ends) && ends > water + 0.8 && ends < water + 25 ? ends : water + 3;
    }
    o.crest = std::max(o.crest, water + 0.8);
    o.water = water;
    // the crest line: the middle of the high ground near the mapped line
    if (o.inGround) {
        std::vector<double> shift(N, NAN);
        for (size_t i = 0; i < N; ++i) {
            double sum = 0, w = 0;
            for (double d = -14; d <= 14; d += 1) {
                const double g = ground(off(l[i], n[i], d));
                if (const double h = g - (o.crest - 3); h > 0) sum += d * std::min(h, 3.0), w += std::min(h, 3.0);
            }
            if (w > 0) shift[i] = sum / w;
        }
        shift = smooth(shift, 9);
        for (size_t i = 0; i < N; ++i)
            if (std::isfinite(shift[i])) l[i] = off(l[i], n[i], shift[i]);
        n = normals();
    }
    if (!in.road.empty()) {
        std::vector<double> shift(N, NAN);
        size_t near = 0;
        for (size_t i = 0; i < N; ++i) {
            double best = 14;
            for (auto& r : in.road)
                for (size_t k = 0; k + 1 < r.size(); ++k) {
                    const double dx = r[k + 1][0] - r[k][0], dy = r[k + 1][1] - r[k][1], l2 = dx * dx + dy * dy;
                    if (l2 < 1e-9) continue;
                    const double t = std::clamp(((l[i][0] - r[k][0]) * dx + (l[i][1] - r[k][1]) * dy) / l2, 0.0, 1.0);
                    const Pt q = {r[k][0] + dx * t, r[k][1] + dy * t};
                    if (dist(q, l[i]) < best) best = dist(q, l[i]), shift[i] = (q[0] - l[i][0]) * n[i][0] + (q[1] - l[i][1]) * n[i][1];
                }
            near += best < 14;
        }
        if (near * 2 > N) {
            shift = smooth(shift, 1.5);
            for (size_t i = 0; i < N; ++i) l[i] = off(l[i], n[i], shift[i]);
            n = normals();
        }
    }
    // slope of the ground below the crest, for the kind of dam
    double lowest = 1e300, steepest = 0;
    for (size_t i = m0; i < m1; ++i)
        for (double d = 0; d <= 120; d += 4) {
            const double g = ground(off(l[i], n[i], d)), h = ground(off(l[i], n[i], d + 8));
            if (std::isfinite(g)) lowest = std::min(lowest, g);
            if (std::isfinite(g) && std::isfinite(h)) steepest = std::max(steepest, (g - h) / 8);
        }
    const std::set<std::string> earth = {"soil", "earth", "ground", "rock", "rockfill", "clay", "gravel", "sand"};
    const std::set<std::string> hard = {"concrete", "reinforced_concrete", "stone", "masonry", "brick", "granite"};
    if (in.type == "embankment" || earth.count(in.material)) o.body = Dam::Body::Embankment;
    else if (in.type == "gravity" || in.type == "arch" || in.type == "buttress" || hard.count(in.material)) o.body = Dam::Body::Concrete;
    else o.body = o.inGround && steepest < 0.9 ? Dam::Body::Embankment : Dam::Body::Concrete;
    const bool concrete = o.body == Dam::Body::Concrete;
    const double tall = std::isfinite(in.height) ? in.height : lowest < 1e299 ? std::max(2.0, o.crest - lowest) : 10.0;
    o.half = concrete ? std::clamp(1.2 + tall * 0.025, 1.5, 4.0) : std::clamp(2.5 + tall * 0.05, 3.0, 5.0);
    if (std::isfinite(in.crestWidth)) o.half = std::clamp(in.crestWidth / 2, 1.0, 10.0);

    o.c = l;
    o.n = n;
    o.s = chain(l);
    const double slopeDown = concrete ? (in.type == "arch" ? 0.25 : 0.75) : 2.2, slopeUp = concrete ? 0.05 : 2.8;
    const double depth = std::min(300.0, std::max({tall + 6, o.crest - water + 6, o.crest - lowest + 6}));
    const size_t K = size_t(std::ceil(depth / kLevel)) + 1;
    for (size_t k = 0; k < K; ++k) o.z.push_back(o.crest - double(k) * kLevel);

    // Where the reservoir begins; not where the hillside comes up between it and the dam.
    o.shore.assign(N, NAN);
    if (in.wet)
        for (size_t i = 0; i < N; ++i)
            for (double x = 0; x <= o.half + 30; x += 0.25) {
                const Pt p = off(l[i], n[i], -x);
                if (x > o.half + 8 && ground(p) > water + 2) break;
                if (in.wet(p[0], p[1])) { o.shore[i] = x; break; }
            }

    // One face: distance from the crest line at every level.
    auto face = [&](double side, double slope, std::vector<std::vector<double>>& d, std::vector<double>& bottom) {
        d.assign(N, std::vector<double>(K, o.half));
        bottom.assign(N, 0);
        const double reach = std::min(400.0, o.half + depth * (o.inGround ? (concrete ? 1.4 : 4.0) : slope) + 10);
        std::vector<double> foot(N, NAN);
        for (size_t i = 0; i < N; ++i) {
            std::vector<double> g;
            for (double x = 0; x <= reach + 8; x += 1) g.push_back(ground(off(l[i], n[i], side * x)));
            auto fall = [&](size_t a) { return std::isfinite(g[a]) && std::isfinite(g[a + 8]) ? (g[a] - g[a + 8]) / 8 : 0.0; };
            size_t toe = size_t(o.half);
            if (o.inGround) {  // where the steep part ends
                double most = 0;
                for (size_t a = size_t(o.half); a + 8 < g.size(); ++a) most = std::max(most, fall(a));
                const double enough = std::clamp(0.15 * most, 0.2, 0.6);
                while (toe + 9 < g.size() && (fall(toe) > enough || !(g[toe] < o.crest - 0.5))) {
                    if (side < 0 && g[toe] <= water + 0.3) break;
                    if (g[toe] >= o.crest - 0.5 && toe > size_t(o.half) + 14) break;  // the hill beside the dam
                    ++toe;
                }
            }
            // standing in the reservoir: the ground in front is lowered (groundInDam), the face does not have to hide it
            const bool free = side < 0 && concrete && std::isfinite(o.shore[i]);
            for (size_t k = 0; k < K; ++k) {
                double x = o.half + slope * double(k) * kLevel;
                if (o.inGround && !free) {
                    x = o.half + 0.05 * double(k) * kLevel;
                    for (size_t a = toe + 1; a-- > 0;)
                        if (g[a] > o.z[k]) { x = std::max(x, double(a) + 1.6); break; }
                }
                d[i][k] = k > 0 ? std::max(x, d[i][k - 1]) : o.half;
                if (free) continue;
                const size_t a = std::min(g.size() - 1, size_t(d[i][k]));
                if (!std::isfinite(foot[i]) && (o.inGround ? !(g[toe] < o.z[k]) : g[a] >= o.z[k])) foot[i] = d[i][k];
                if (std::isfinite(foot[i])) d[i][k] = std::max(foot[i], d[i][k > 0 ? k - 1 : 0]);
            }
        }
        for (size_t k = 1; k < K; ++k) {
            std::vector<double> row(N);
            // At the abutments the ground beside the dam is hillside, not dam: nowhere much thicker than its middle.
            if (o.inGround && concrete) {
                for (size_t i = m0; i < m1; ++i) row[i - m0] = d[i][k];
                const double most = quantile({row.begin(), row.begin() + long(m1 - m0)}, 0.5) + (side > 0 ? 7 : 3);
                for (size_t i = 0; i < N; ++i) d[i][k] = std::min(d[i][k], most);
            }
            // widened first by about as much as the smoothing takes in: nothing of the ground is left outside
            for (size_t i = 0; i < N; ++i) {
                row[i] = d[i][k];
                for (size_t j = i > 6 ? i - 6 : 0; j < std::min(N, i + 7); ++j) row[i] = std::max(row[i], d[j][k]);
            }
            row = smooth(row, 3.5);
            for (size_t i = 0; i < N; ++i) d[i][k] = std::max(row[i], d[i][k - 1]);
        }
        for (size_t i = 0; i < N; ++i) {
            const double g = ground(off(l[i], n[i], side * d[i][K - 1])), g2 = ground(off(l[i], n[i], side * (d[i][K - 1] + 4)));
            const double low = std::min(std::isfinite(g) ? g : 1e300, std::isfinite(g2) ? g2 : 1e300);
            bottom[i] = std::min(o.crest - 1, low < 1e299 ? low - 2.5 : o.z.back());
            if (side < 0) bottom[i] = std::min(bottom[i], water - 3);
        }
    };
    face(1, slopeDown, o.down, o.bottomDown);
    face(-1, slopeUp, o.up, o.bottomUp);
    return true;
}

namespace {
// Runs of stations with the reservoir in front of them, as areas between two distances from the crest line.
template <class From, class To>
std::vector<Ring> strips(const Dam& d, From from, To to) {
    std::vector<Ring> out;
    Ring near, far;
    auto close = [&] {
        if (near.size() > 1) {
            near.insert(near.end(), far.rbegin(), far.rend());
            out.push_back(near);
        }
        near.clear();
        far.clear();
    };
    for (size_t i = 0; i < d.c.size(); ++i) {
        if (!std::isfinite(d.shore[i]) || to(i) <= from(i)) { close(); continue; }
        near.push_back(off(d.c[i], d.n[i], -from(i)));
        far.push_back(off(d.c[i], d.n[i], -to(i)));
    }
    close();
    return out;
}
}  // namespace

std::vector<Ring> waterAtDam(const Dam& d) {
    size_t k = 0;
    while (k + 1 < d.z.size() && d.z[k] > d.water) ++k;
    return strips(d, [&](size_t i) { return d.up[i][k] - 0.8; }, [&](size_t i) { return d.shore[i]; });  // (a little inside the face)
}

std::vector<Ring> groundInDam(const Dam& d) {
    return strips(d, [&](size_t) { return 0.5 - d.half; }, [&](size_t i) { return std::max(d.shore[i], d.half) + 3; });
}

// --- rubble -----------------------------------------------------------------------------------------------------------
Part stone(unsigned seed, const Rgb& tint) {
    // A ball cut by random planes: a broken block with worn edges.
    struct Cut { V3 n; double h; };
    std::vector<Cut> cuts;
    for (int k = 0; k < 6; ++k) {  // a rough box first
        V3 d{0, 0, 0};
        d[size_t(k / 2)] = k % 2 ? 1 : -1;
        for (size_t a = 0; a < 3; ++a) d[a] += (hash(k, int64_t(a), seed) - 0.5) * 0.5;
        const double size[3] = {0.95, 0.75, 0.62};
        cuts.push_back({obj::unit(d), size[k / 2] * (0.85 + 0.3 * hash(k, 7, seed))});
    }
    for (int k = 0; k < 7; ++k)
        cuts.push_back({obj::unit({hash(k, 11, seed) - 0.5, hash(k, 12, seed) - 0.5, hash(k, 13, seed) - 0.5}), 0.72 + 0.25 * hash(k, 14, seed)});
    Part p;
    constexpr int n = 5;
    std::map<std::array<long, 3>, V3> sum;
    auto key = [](const V3& v) { return std::array<long, 3>{std::lround(v[0] * 1e4), std::lround(v[1] * 1e4), std::lround(v[2] * 1e4)}; };
    for (int f = 0; f < 6; ++f) {
        const size_t a = size_t(f / 2), b = (a + 1) % 3, c = (a + 2) % 3;
        const double sign = f % 2 ? 1 : -1;
        const uint32_t base = uint32_t(p.pos.size());
        for (int i = 0; i <= n; ++i)
            for (int j = 0; j <= n; ++j) {
                V3 d;
                d[a] = sign;
                d[b] = std::tan((2.0 * i / n - 1) * kPi / 4);
                d[c] = std::tan((2.0 * j / n - 1) * kPi / 4) * sign;
                d = obj::unit(d);
                double r = 1.15;
                for (auto& cut : cuts) {
                    const double t = d[0] * cut.n[0] + d[1] * cut.n[1] + d[2] * cut.n[2];
                    if (t > 0.05) r = std::min(r, cut.h / t);
                }
                p.pos.push_back(obj::mul(d, r));
                p.uv.push_back({2.0 * i / n + 0.37 * seed, 2.0 * j / n + 0.61 * f});
                p.col.push_back(tint);
                p.fid.push_back(0);
            }
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                const uint32_t q = base + uint32_t(i * (n + 1) + j), e = q + n + 1;
                p.idx.insert(p.idx.end(), {q, e, e + 1, q, e + 1, q + 1});
            }
    }
    for (size_t i = 0; i < p.idx.size(); i += 3) {
        const V3 nn = obj::cross(obj::sub(p.pos[p.idx[i + 1]], p.pos[p.idx[i]]), obj::sub(p.pos[p.idx[i + 2]], p.pos[p.idx[i]]));
        for (size_t k = 0; k < 3; ++k) {
            auto& s = sum[key(p.pos[p.idx[i + k]])];
            s = obj::add(s, nn);
        }
    }
    for (auto& x : p.pos) p.nrm.push_back(obj::unit(sum[key(x)]));
    return p;
}

// --- what is in the workspace -----------------------------------------------------------------------------------------
namespace {

struct Work {
    std::string id, name, kind, material, surface, type, highway, source = "osm";
    double height = NAN, width = NAN, crest = NAN;
    bool floating = false, lit = false;
    std::vector<Pt> line;     // of a line, or the middle of a dam's area
    std::vector<Ring> rings;  // of an area: exterior counter-clockwise, holes clockwise
    bool isDam() const { return kind == "dam"; }
    bool isWeir() const { return kind == "weir"; }
    bool solid() const { return kind == "breakwater" || kind == "groyne" || kind == "quay"; }
};

// Without repeated points.
Ring cleanPoints(const OGRSimpleCurve* l, bool open) {
    Ring r;
    for (int i = 0; i < l->getNumPoints(); ++i)
        if (const Pt p{l->getX(i), l->getY(i)}; r.empty() || dist(p, r.back()) > 0.01) r.push_back(p);
    if (open && r.size() > 1 && dist(r.front(), r.back()) < 0.01) r.pop_back();
    return r;
}

// Every polygon / line of a geometry, whatever its type; exteriors counter-clockwise, holes clockwise.
template <class Fn>
void eachArea(const OGRGeometry* g, Fn&& fn) {
    eachPolygon(g, [&](const OGRPolygon* p) {
        std::vector<Ring> rings;
        for (const OGRLinearRing* r : *p) rings.push_back(cleanPoints(r, true));
        std::erase_if(rings, [](const Ring& r) { return r.size() < 3; });
        for (size_t i = 0; i < rings.size(); ++i)
            if ((ringArea(rings[i]) > 0) != (i == 0)) std::reverse(rings[i].begin(), rings[i].end());
        if (!rings.empty()) fn(rings);
    });
}
template <class Fn>
void eachPath(const OGRGeometry* g, Fn&& fn) {
    eachLine(g, [&](const OGRLineString* l) { fn(cleanPoints(l, false)); });
}

// The water the structures stand in.
class Waters {
public:
    Waters(const Workspace& ws, Sampler& s) : grid_(s) {
        auto add = [&](const OGRGeometry* g, double level) {
            Body b;
            eachArea(g, [&](std::vector<Ring>& r) { b.polys.push_back(std::move(r)); });
            if (b.polys.empty()) return;
            for (auto& p : b.polys)
                for (auto& q : p[0]) {
                    b.x0 = std::min(b.x0, q[0]); b.x1 = std::max(b.x1, q[0]);
                    b.y0 = std::min(b.y0, q[1]); b.y1 = std::max(b.y1, q[1]);
                }
            b.level = level;
            bodies_.push_back(std::move(b));
        };
        const VectorFile db(ws.db());
        const bool fused = db.table("water_bodies") != nullptr;
        db.each(fused ? "water_bodies" : "osm_land", [&](const OGRFeature* f, const OGRGeometry* g) {
            if (fused ? number(f, "draw") == 0 : text(f, "grp") != "water") return;
            const size_t before = bodies_.size();
            add(g, NAN);
            if (bodies_.size() == before) return;
            Body& b = bodies_.back();
            b.river = fused && number(f, "river") == 1 && s.hasWater();
            b.level = medianLevel(s, b.polys, b.x0, b.y0, b.x1, b.y1);
            const double mapped = number(f, "mapped_level");
            if (useMappedLevel(b.level, mapped, number(f, "dam_crest"), WaterOptions{}.maxLevelRaise)) b.level = mapped;
            if (!std::isfinite(b.level)) bodies_.pop_back();
        });
        VectorFile(ws.root / "norm" / "sea.gpkg").each("sea", [&](const OGRFeature*, const OGRGeometry* g) { add(g, 0.0); });
    }
    bool wet(const Pt& p) const {
        for (auto& b : bodies_)
            if (b.near(p, 0) && b.has(p)) return true;
        return false;
    }
    // Level (orthometric) of the nearest water within reach; NaN when there is none.
    double level(const Pt& p, double reach) const {
        double best = reach, z = NAN;
        for (auto& b : bodies_) {
            if (!b.near(p, reach)) continue;
            double d = b.has(p) ? 0 : 1e300;
            if (d > 0)
                for (auto& poly : b.polys)
                    for (auto& r : poly)
                        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) d = std::min(d, segmentDistance(p, r[j], r[i]));
            if (d <= best && (d < best || !std::isfinite(z))) best = d, z = b.river ? riverLevel(p, b.level) : b.level;
        }
        return z;
    }

private:
    // The surface of a river there, to 0.1 m.
    double riverLevel(const Pt& p, double mean) const {
        const double z = grid_.waterLevel(p[0], p[1]);
        return std::isfinite(z) ? std::round(z * 10) / 10 : mean;
    }
    mutable DemCache grid_;
    struct Body {
        bool river = false;  // a piece of a river: its surface slopes
        std::vector<std::vector<Ring>> polys;
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300, level = NAN;
        bool near(const Pt& p, double r) const { return p[0] >= x0 - r && p[0] <= x1 + r && p[1] >= y0 - r && p[1] <= y1 + r; }
        bool has(const Pt& p) const { return std::any_of(polys.begin(), polys.end(), [&](auto& q) { return inRings(q, p); }); }
    };
    std::vector<Body> bodies_;
};

double nearest(const std::vector<Pt>& line, const Pt& p) {
    double d = line.empty() ? 1e300 : dist(line[0], p);
    for (size_t i = 0; i + 1 < line.size(); ++i) d = std::min(d, segmentDistance(p, line[i], line[i + 1]));
    return d;
}

std::vector<Work> loadWorks(const Workspace& ws) {
    std::vector<Work> out;
    const VectorFile db(ws.db());
    for (const char* name : {"osm_waterworks_areas", "osm_waterworks"})
        db.each(name, [&](const OGRFeature* f, const OGRGeometry* g) {
            Work w;
            w.id = text(f, "osm_id");
            w.kind = text(f, "kind");
            w.name = text(f, "name");
            w.material = text(f, "material");
            w.surface = text(f, "surface");
            w.type = text(f, "dam_type");
            w.highway = text(f, "highway");
            w.height = number(f, "height");
            w.width = number(f, "width");
            w.crest = number(f, "crest_m");
            w.floating = text(f, "floating") == "yes";
            w.lit = text(f, "lit") == "yes";
            eachArea(g, [&](std::vector<Ring>& r) { Work x = w; x.rings = std::move(r); out.push_back(std::move(x)); });
            eachPath(g, [&](Ring r) { if (r.size() >= 2) { Work x = w; x.line = std::move(r); out.push_back(std::move(x)); } });
        });
    // A dam or weir drawn twice, as an area and as its crest line: one, with the line as its axis.
    for (size_t i = 0; i < out.size(); ++i) {
        Work& a = out[i];
        if (a.rings.empty() || !(a.isDam() || a.isWeir())) continue;
        for (size_t j = 0; j < out.size(); ++j) {
            Work& b = out[j];
            if (b.line.empty() || !b.rings.empty() || !(b.isDam() || b.isWeir())) continue;
            const std::vector<Pt> s = resample(b.line, 5, false);
            size_t in = 0;
            for (auto& p : s) in += inRings(a.rings, p) || nearest(a.rings[0], p) < 10;
            if (double(in) < 0.6 * double(s.size())) continue;
            if (chain(b.line).back() > (a.line.empty() ? 0 : chain(a.line).back())) a.line = b.line;
            if (a.name.empty()) a.name = b.name;
            if (a.material.empty()) a.material = b.material;
            if (a.type.empty()) a.type = b.type;
            if (!std::isfinite(a.height)) a.height = b.height;
            if (!std::isfinite(a.crest)) a.crest = b.crest;
            b.line.clear();
        }
        if (a.line.empty()) a.line = centreLine(a.rings[0], 3);
        if (a.isWeir()) a.rings.clear();
    }
    std::erase_if(out, [](const Work& w) { return w.line.empty() && w.rings.empty(); });
    // The national hydrography: crest heights, and the dams OSM lacks.
    db.each("hydro_dams", [&](const OGRFeature* f, const OGRGeometry* g) {
        Work w;
        w.id = text(f, "id");
        w.kind = "dam";
        w.name = text(f, "name");
        w.source = ws.region.hydrographyId.empty() ? "mapped" : ws.region.hydrographyId;
        w.crest = number(f, "crest_m");
        std::string made = text(f, "material") + " " + text(f, "kind");
        std::transform(made.begin(), made.end(), made.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (made.find("tierra") != std::string::npos || made.find("escollera") != std::string::npos || made.find("materiales sueltos") != std::string::npos) w.type = "embankment";
        else if (made.find("hormig") != std::string::npos || made.find("concrete") != std::string::npos) w.material = "concrete";
        auto add = [&](std::vector<Pt> line, std::vector<Ring> rings) {
            if (line.size() < 2) return;
            const std::vector<Pt> s = resample(line, 5, false);
            for (auto& o : out) {
                if (!o.isDam() && !o.isWeir()) continue;
                size_t near = 0;
                for (auto& p : s) near += nearest(o.line, p) < 40;
                if (double(near) < 0.4 * double(s.size())) continue;
                if (!std::isfinite(o.crest)) o.crest = w.crest;
                if (o.type.empty() && o.material.empty()) o.type = w.type, o.material = w.material;
                if (o.name.empty()) o.name = w.name;
                if (o.source == "osm") o.source += "+" + w.source;
                return;
            }
            Work x = w;
            x.line = std::move(line);
            x.rings = std::move(rings);
            out.push_back(std::move(x));
        };
        eachArea(g, [&](std::vector<Ring>& r) { add(centreLine(r[0], 3), r); });
        eachPath(g, [&](Ring r) { add(std::move(r), {}); });
    });
    return out;
}

// The widest road along a crest, and its width; 0 without one.
double roadOver(const Workspace& ws, const std::vector<Pt>& axis, std::vector<std::vector<Pt>>& line) {
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300, widest = 0;
    for (auto& p : axis) x0 = std::min(x0, p[0]), x1 = std::max(x1, p[0]), y0 = std::min(y0, p[1]), y1 = std::max(y1, p[1]);
    const VectorFile db(ws.db());
    OGRLayer* roads = db.table("osm_roads");
    if (!roads) return 0;
    roads->SetSpatialFilterRect(x0 - 10, y0 - 10, x1 + 10, y1 + 10);
    VectorFile::each(roads, [&](const OGRFeature* f, const OGRGeometry* g) {
        double along = 0;
        std::vector<std::vector<Pt>> ways;
        eachPath(g, [&](const Ring& r) {
            for (auto& p : resample(r, 2, false)) along += nearest(axis, p) < 12 ? 2 : 0;
            ways.push_back(r);
        });
        const double width = number(f, "width");
        if (along > 0.4 * chain(axis).back() && width > widest) widest = width, line = ways;
    });
    return std::isfinite(widest) ? widest : 0;
}

bool damOf(const Workspace& ws, const Work& w, const Waters& waters, DemCache& dem, Dam& out) {
    DamInput in;
    in.axis = w.line;
    in.type = w.type;
    in.material = w.material;
    in.height = w.height;
    const std::vector<Pt> l = resample(w.line, 3, false), t = tangents(l, 4);
    if (l.size() < 4) return false;
    // the reservoir: the highest water beside the dam
    std::map<double, std::array<int, 2>> seen;  // level -> samples left, right
    for (size_t i = 0; i < l.size(); ++i)
        for (double d : {15.0, 30.0, 50.0, 80.0})
            for (int side : {1, -1}) {
                const Pt p = off(l[i], {-t[i][1], t[i][0]}, d * side);
                if (!waters.wet(p)) continue;
                if (const double z = waters.level(p, 1); std::isfinite(z)) ++seen[z][side > 0 ? 0 : 1];
            }
    double N = NAN;
    for (auto& p : l) if (!std::isfinite(N)) N = dem.undulation(p[0], p[1]);
    if (!std::isfinite(N)) return false;
    if (!seen.empty()) {
        const auto& [z, sides] = *seen.rbegin();
        in.water = z + N;
        in.upstream = sides[0] >= sides[1] ? 1 : -1;
    }
    in.crest = w.crest + N;
    const double road = roadOver(ws, w.line, in.road);
    if (road > 0) in.crestWidth = road + 1.6;
    else if (std::isfinite(w.width) && w.rings.empty()) in.crestWidth = w.width;
    in.ground = [&dem](double x, double y) { return dem.ell(x, y); };
    in.wet = [&waters](double x, double y) { return waters.wet({x, y}); };
    return shapeDam(in, out);
}

}  // namespace

std::vector<Dam> loadDams(const Workspace& ws, Sampler& sampler, DemCache& dem) {
    const Projector proj(ws);
    std::vector<Work> works = loadWorks(ws);
    std::erase_if(works, [](const Work& w) { return !w.isDam(); });
    std::vector<Dam> out;
    if (works.empty()) return out;
    const Waters waters(ws, sampler);
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "waterworks");
    for (auto& w : works) {
        Dam d;
        if (!replaced.covers(w.line[w.line.size() / 2]) && damOf(ws, w, waters, dem, d)) out.push_back(std::move(d));
    }
    return out;
}

// --- meshes ----------------------------------------------------------------------------------------------------------
namespace {

// The tints multiply pictures of average brightness 0.5 (assets/textures/waterworks).
constexpr Rgb kConcrete = {0.80f, 0.78f, 0.73f}, kPaving = {0.86f, 0.84f, 0.79f}, kSteel = {0.42f, 0.44f, 0.46f},
              kTimber = {0.62f, 0.56f, 0.48f}, kRubber = {0.03f, 0.03f, 0.03f}, kWhite = {0.85f, 0.85f, 0.83f},
              kRock = {0.62f, 0.58f, 0.52f};
Rgb shade(const Rgb& c, double k) { return {float(c[0] * k), float(c[1] * k), float(c[2] * k)}; }
double fade(double x, double a, double b) { return std::clamp((x - a) / (b - a), 0.0, 1.0); }

// What the sea leaves on a wall: dark and green just above the water, pale salt above that.
Rgb washed(const Rgb& c, double above) {
    const double wet = 1 - fade(above, 0.15, 0.9);
    return {float(c[0] * (1 - 0.68 * wet)), float(c[1] * (1 - 0.60 * wet)), float(c[2] * (1 - 0.68 * wet))};
}

// A sheet of quads over points[row][column]; normals are smooth. Counter-clockwise when rows x columns points outwards.
void sheet(Mesh& m, const std::string& mat, const std::vector<std::vector<V3>>& x, const std::vector<std::vector<Rgb>>& c,
           const std::vector<std::vector<Pt>>& uv, bool flip) {
    Part& p = m.part(mat);
    const size_t R = x.size(), C = R ? x[0].size() : 0;
    if (R < 2 || C < 2) return;
    const uint32_t base = uint32_t(p.pos.size());
    for (size_t i = 0; i < R; ++i)
        for (size_t j = 0; j < C; ++j) {
            const V3 a = obj::sub(x[std::min(i + 1, R - 1)][j], x[i ? i - 1 : 0][j]);
            const V3 b = obj::sub(x[i][std::min(j + 1, C - 1)], x[i][j ? j - 1 : 0]);
            V3 n = obj::cross(a, b);
            if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-12) n = {0, 0, flip ? -1.0 : 1.0};
            n = obj::unit(n);
            m.vert(p, x[i][j], flip ? obj::mul(n, -1) : n, c[i][j], uv[i][j]);
        }
    for (size_t i = 0; i + 1 < R; ++i)
        for (size_t j = 0; j + 1 < C; ++j) {
            const uint32_t q = base + uint32_t(i * C + j), e = q + uint32_t(C);
            auto same = [&](uint32_t u, uint32_t v) { return p.pos[u] == p.pos[v]; };
            auto tri = [&](uint32_t u, uint32_t v, uint32_t w) {
                if (same(u, v) || same(v, w) || same(u, w)) return;
                if (flip) std::swap(v, w);
                p.idx.insert(p.idx.end(), {u, v, w});
            };
            tri(q, e, e + 1);
            tri(q, e + 1, q + 1);
        }
}

struct Context {
    DemCache& dem;
    double clearance = 0.3;  // the water surface is drawn this far above the level
};

void placeStone(Mesh& m, const V3& p, double size, bool wet, int64_t kx, int64_t ky);
void railing(Mesh& m, const std::vector<Pt>& line, double z, const Rgb& c, const std::string& mat);

void damMesh(Mesh& m, const Dam& d, const Work& w) {
    const size_t N = d.c.size(), K = d.z.size();
    const bool concrete = d.body == Dam::Body::Concrete;
    const bool stone_ = w.material == "stone" || w.material == "masonry" || w.material == "granite";
    for (bool downstream : {true, false}) {
        if (!concrete && downstream && d.inGround) {
            // Grown over: the terrain and its photograph show it. Only a shoulder from the crest down into that ground,
            // which can lie a few metres lower than the crest.
            std::vector<std::vector<V3>> x(N);
            std::vector<std::vector<Rgb>> c(N);
            std::vector<std::vector<Pt>> uv(N);
            for (size_t i = 0; i < N; ++i)
                for (int k = 0; k <= 6; ++k) {
                    const double down = k == 0 ? -0.3 : 1.5 * k;
                    x[i].push_back(at(off(d.c[i], d.n[i], d.half - 0.2 + 1.5 * std::max(0.0, down)), d.crest - down));
                    c[i].push_back(shade({0.40f, 0.36f, 0.28f}, 0.8 + 0.4 * noise(d.s[i] / 5, k, 12)));
                    uv[i].push_back({d.s[i], 1.8 * down});
                }
            const Pt t = direction(d.c[0], d.c[1]);
            sheet(m, "soil", x, c, uv, -t[1] * d.n[0][0] + t[0] * d.n[0][1] <= 0);
            continue;
        }
        std::vector<std::vector<V3>> x(N, std::vector<V3>(K));
        std::vector<std::vector<Rgb>> c(N, std::vector<Rgb>(K));
        std::vector<std::vector<Pt>> uv(N, std::vector<Pt>(K));
        const std::string mat = concrete ? "concrete" : downstream ? "grass" : "rock";
        for (size_t i = 0; i < N; ++i) {
            double v = 0;
            for (size_t k = 0; k < K; ++k) {
                x[i][k] = d.face(i, k, downstream);
                if (k > 0) v += std::sqrt(std::pow(x[i][k][0] - x[i][k - 1][0], 2) + std::pow(x[i][k][1] - x[i][k - 1][1], 2) + std::pow(x[i][k][2] - x[i][k - 1][2], 2));
                uv[i][k] = {d.s[i], v};
                const double below = d.crest - x[i][k][2];
                if (concrete) {
                    // each block was cast on its own: a slightly different grey; water runs down in dark streaks
                    const double block = 0.94 + 0.12 * hash(int64_t(d.s[i] / 15), int64_t(k / 2), 5);
                    const double streak = std::pow(noise(d.s[i] / 1.7, below / 38, 9), 2.2) * (0.35 + 0.65 * noise(d.s[i] / 11, 0.5, 3));
                    double t = block * (1 - 0.55 * streak * (1 - 0.5 * fade(below, 20, 90))) * (0.93 + 0.14 * noise(d.s[i] / 7, below / 7, 4));
                    if (!downstream) t *= 1.12 - 0.3 * fade(d.water + 1.0 - x[i][k][2], -0.6, 0.4);
                    c[i][k] = shade(stone_ ? Rgb{0.66f, 0.60f, 0.52f} : kConcrete, t);
                } else {
                    c[i][k] = downstream ? shade({0.20f, 0.21f, 0.10f}, 0.8 + 0.4 * noise(d.s[i] / 6, below / 6, 2)) : shade(kRock, 0.7 + 0.3 * noise(d.s[i] / 3, below / 3, 2));
                }
            }
        }
        // stations run left to right seen from downstream or from upstream: which one depends on the side of n
        const Pt t = direction(d.c[0], d.c[1]);
        const bool left = -t[1] * d.n[0][0] + t[0] * d.n[0][1] > 0;  // n is to the left of the axis
        sheet(m, mat, x, c, uv, left != downstream);
    }
    // the ends, inside the hillsides
    for (size_t i : {size_t(0), N - 1})
        for (size_t k = 0; k + 1 < K; ++k) {
            const V3 a = d.face(i, k, true), b = d.face(i, k + 1, true), e = d.face(i, k + 1, false), f = d.face(i, k, false);
            m.quad(concrete ? "concrete" : "soil", a, b, e, f, kConcrete);
            m.quad(concrete ? "concrete" : "soil", f, e, b, a, kConcrete);
        }
    // crest: a slab with a fascia, the roadway and parapets
    const double top = d.crest + 0.3, over = concrete ? 0.35 : 0.0, out = d.half + over;
    for (double side : {1.0, -1.0}) {
        std::vector<Pt> edge;
        std::vector<double> z0(N, d.crest - 0.55), z1(N, top + (concrete ? 1.05 : 0.45));
        for (size_t i = 0; i < N; ++i) edge.push_back(off(d.c[i], d.n[i], side * (out - 0.15)));
        if (concrete || side < 0) m.wall("concrete", edge, z0, z1, 0.15, shade(kConcrete, 1.05));
    }
    for (size_t i = 0; i + 1 < N; ++i) {
        const V3 a = at(off(d.c[i], d.n[i], out - 0.2), top), b = at(off(d.c[i + 1], d.n[i + 1], out - 0.2), top),
                 c = at(off(d.c[i + 1], d.n[i + 1], -out + 0.2), top), e = at(off(d.c[i], d.n[i], -out + 0.2), top);
        const bool up = obj::cross(obj::sub(b, a), obj::sub(e, a))[2] > 0;
        const std::string mat = concrete ? "asphalt" : "gravel";
        const Rgb col = concrete ? Rgb{1, 1, 1} : Rgb{0.36f, 0.32f, 0.26f};
        up ? m.quad(mat, a, b, c, e, col) : m.quad(mat, e, c, b, a, col);
        if (concrete) {  // under the overhang
            const V3 u = at(off(d.c[i], d.n[i], out), d.crest - 0.55), v = at(off(d.c[i + 1], d.n[i + 1], out), d.crest - 0.55),
                     y = at(off(d.c[i + 1], d.n[i + 1], -out), d.crest - 0.55), z = at(off(d.c[i], d.n[i], -out), d.crest - 0.55);
            up ? m.quad("concrete", z, y, v, u, shade(kConcrete, 0.8)) : m.quad("concrete", u, v, y, z, shade(kConcrete, 0.8));
        }
    }
}

void damDetail(Mesh& m, const Dam& d, const Work&) {
    const size_t N = d.c.size(), K = d.z.size();
    if (d.body == Dam::Body::Embankment) {  // rock armour on the water side
        for (size_t i = 0; i < N; ++i)
            for (size_t k = 0; k + 1 < K; ++k) {
                const V3 a = d.face(i, k, false), b = d.face(i, k + 1, false);
                const double run = std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
                if (a[2] < d.water - 1.5 || run < 0.3) continue;
                const int n = std::max(1, int(run / 1.2));
                for (int q = 0; q < n; ++q) {
                    const double t = (q + hash(int64_t(i), int64_t(k * 9 + size_t(q)), 1)) / n;
                    const V3 p = obj::add(a, obj::mul(obj::sub(b, a), t));
                    placeStone(m, p, 0.45 + 0.4 * hash(int64_t(i), int64_t(k * 9 + size_t(q)), 2), p[2] < d.water + 0.8, int64_t(i), int64_t(k * 9 + size_t(q)));
                }
            }
        return;
    }
    // joints between the blocks and between the lifts: thin dark lines just in front of the face
    for (bool downstream : {true, false}) {
        auto front = [&](size_t i, size_t k, double along) {
            const Pt t = {-d.n[i][1], d.n[i][0]};
            V3 p = d.face(i, k, downstream);
            const double s = downstream ? 0.04 : -0.04;
            return V3{p[0] + d.n[i][0] * s + t[0] * along, p[1] + d.n[i][1] * s + t[1] * along, p[2]};
        };
        auto both = [&](const Pt& towards, const V3& a, const V3& b, const V3& c, const V3& e, double k) {
            const V3 n = obj::cross(obj::sub(b, a), obj::sub(e, a));
            const bool out = (n[0] * towards[0] + n[1] * towards[1] > 0) == downstream;
            out ? m.quad("concrete", a, b, c, e, shade(kConcrete, k)) : m.quad("concrete", e, c, b, a, shade(kConcrete, k));
        };
        for (size_t i = 5; i + 5 < N; i += 10)
            for (size_t k = 0; k + 1 < K; ++k) {
                if (d.face(i, k, downstream)[2] <= (downstream ? d.bottomDown[i] : d.water - 1)) break;
                both(d.n[i], front(i, k, -0.05), front(i, k + 1, -0.05), front(i, k + 1, 0.05), front(i, k, 0.05), 0.3);
            }
        for (size_t k = 2; k + 1 < K; k += 2)
            for (size_t i = 0; i + 1 < N; ++i) {
                const double low = downstream ? std::max(d.bottomDown[i], d.bottomDown[i + 1]) : d.water - 1;
                if (d.z[k] <= low + 0.5) continue;
                V3 a = front(i, k, 0), b = front(i + 1, k, 0);
                both(d.n[i], a, {a[0], a[1], a[2] - 0.06}, {b[0], b[1], b[2] - 0.06}, b, 0.5);
            }
    }
    // lamps along the crest
    if (d.crest - *std::min_element(d.bottomDown.begin(), d.bottomDown.end()) < 12) return;
    const double top = d.crest + 0.3;
    for (size_t i = 10; i + 10 < N; i += 20) {
        const Pt p = off(d.c[i], d.n[i], -(d.half + 0.2)), q = off(p, d.n[i], 1.5);
        m.column("steel", at(p, top + 1.05), at(p, top + 7.0), 0.09, 0.05, kSteel, 8);
        m.beam("steel", at(p, top + 6.95), at(q, top + 7.25), 0.035, 0.03, kSteel);
        m.beam("steel", at(lerp(p, q, 0.75), top + 7.2), at(off(q, d.n[i], 0.25), top + 7.3), 0.09, 0.07, shade(kSteel, 0.8));
    }
}

// --- what a dam has to let the water out: a spillway with gates in the middle of a concrete dam, and an intake tower in the reservoir

// Places on a dam: s metres along the crest, z, and how far outwards of the face there (or of the crest line, with `fromLine`).
struct OnDam {
    const Dam& d;
    size_t index(double s, double& t) const {
        size_t i = size_t(std::upper_bound(d.s.begin(), d.s.end(), s) - d.s.begin());
        i = std::clamp<size_t>(i, 1, d.s.size() - 1);
        t = std::clamp((s - d.s[i - 1]) / std::max(1e-6, d.s[i] - d.s[i - 1]), 0.0, 1.0);
        return i - 1;
    }
    Pt line(double s) const { double t; const size_t i = index(s, t); return lerp(d.c[i], d.c[i + 1], t); }
    Pt normal(double s) const {  // downstream
        double t;
        const size_t i = index(s, t);
        const Pt n = lerp(d.n[i], d.n[i + 1], t);
        const double l = std::hypot(n[0], n[1]);
        return {n[0] / l, n[1] / l};
    }
    double foot(double s) const { double t; const size_t i = index(s, t); return (1 - t) * d.bottomDown[i] + t * d.bottomDown[i + 1] + 2.5; }
    double reach(double s, double z, bool downstream) const {  // of the face from the crest line
        double t;
        const size_t i = index(s, t);
        const auto& f = downstream ? d.down : d.up;
        const double k = std::clamp((d.crest - z) / (d.z[0] - d.z[1]), 0.0, double(d.z.size() - 1) - 1e-6);
        const size_t q = size_t(k);
        auto at = [&](size_t j) { return f[j][q] + (f[j][q + 1] - f[j][q]) * (k - double(q)); };
        return (1 - t) * at(i) + t * at(i + 1);
    }
    V3 out(double s, double z, double beyond, bool downstream = true) const {
        return at(off(line(s), normal(s), (downstream ? 1 : -1) * (reach(s, z, downstream) + beyond)), z);
    }
};

struct Spillway {
    double s0 = 0, s1 = 0;       // along the crest, between the outer piers
    int bays = 0;
    double sill = 0, toe = 0;    // the lower edge of the gates; the floor of the basin at the foot
    double half = 0;             // room under the roadway
    static constexpr double kPier = 2.4, kDeep = 6.5;
    double bay() const { return (s1 - s0 - kPier * (bays + 1)) / bays; }
    double left(int i) const { return s0 + kPier + i * (bay() + kPier); }  // of bay i
};

// The spillway goes over the lowest ground, as wide as the valley floor lets it be. False: no dam for one.
bool spillwayOf(const Dam& d, Spillway& o) {
    if (d.body != Dam::Body::Concrete || !std::isfinite(d.water)) return false;
    const OnDam on{d};
    const double L = d.s.back();
    double low = 1e300, mid = L / 2;
    for (double s = L * 0.2; s <= L * 0.8; s += 3) {
        double sum = 0;
        for (double q : {-9.0, -4.5, 0.0, 4.5, 9.0}) sum += on.foot(std::clamp(s + q, 0.0, L)) / 5;
        if (sum < low - 0.3) low = sum, mid = s;
    }
    const double tall = d.crest - low;
    if (tall < 14 || L < 60) return false;
    double width = std::clamp(L * 0.18, 20.0, 80.0);
    auto rises = [&](double w) { return std::max(on.foot(mid - w / 2), on.foot(mid + w / 2)) - low; };
    while (width > 17 && (rises(width) > 0.22 * tall || mid - width / 2 < 12 || mid + width / 2 > L - 12)) width -= 2;
    if (width < 17 || rises(width) > 0.45 * tall) return false;
    o.bays = std::max(1, int(std::lround((width - Spillway::kPier) / 13.5)));
    o.s0 = mid - width / 2;
    o.s1 = mid + width / 2;
    // the gates hold the reservoir: their upper edge is above the water, under the beams of the roadway
    const double top = d.crest - 1.6;
    o.sill = std::max(top - Spillway::kDeep, std::min(top - 3.0, d.water - 4.5));
    o.toe = low + 0.4;
    return o.sill - o.toe > 6;
}

// How far the chute lies in front of the dam's face: a rounded crest under the gates, then close along the face, then the
// curve into the basin.
double chuteAt(const Spillway& w, double z) {
    const double under = w.sill - z;
    return 1.0 + 2.2 * std::exp(-under / 5.0) * fade(under, -0.5, 2.5) + 4.5 * std::pow(1 - fade(z, w.toe, w.toe + 7), 2);
}

// A surface that is seen from outside only; `s` rises to the left or right of somebody who looks upstream: `flip` as damMesh finds it.
bool leftOf(const Dam& d) {
    const Pt t = direction(d.c[0], d.c[1]);
    return -t[1] * d.n[0][0] + t[0] * d.n[0][1] > 0;
}

// A body between two places along the crest, cut like `section` (z and distance from the crest line, going round it): piers, walls.
void slab(Mesh& m, const OnDam& on, double s0, double s1, const std::vector<Pt>& section, bool downstream, const Rgb& c, const std::string& mat = "concrete") {
    const double side = downstream ? 1 : -1;
    auto p = [&](double s, const Pt& q) { return at(off(on.line(s), on.normal(s), side * q[1]), q[0]); };
    std::vector<std::array<double, 2>> flat;
    for (const Pt& q : section) flat.push_back({q[0], q[1]});
    const auto tri = mapbox::earcut<uint32_t>(std::vector<std::vector<std::array<double, 2>>>{flat});
    V3 mid{0, 0, 0};
    for (const Pt& q : section) for (double s : {s0, s1}) mid = obj::add(mid, obj::mul(p(s, q), 0.5 / double(section.size())));
    auto face = [&](const V3& a, const V3& b, const V3& e, const V3& away) {
        const V3 n = obj::cross(obj::sub(b, a), obj::sub(e, a));
        n[0] * away[0] + n[1] * away[1] + n[2] * away[2] > 0 ? m.tri(mat, a, b, e, c) : m.tri(mat, a, e, b, c);
    };
    const Pt along = direction(on.line(s0), on.line(s1));
    for (double s : {s0, s1}) {
        const V3 away{along[0] * (s == s0 ? -1 : 1), along[1] * (s == s0 ? -1 : 1), 0};
        for (size_t k = 0; k + 2 < tri.size(); k += 3) face(p(s, section[tri[k]]), p(s, section[tri[k + 1]]), p(s, section[tri[k + 2]]), away);
    }
    const double turn = ringArea(section);
    for (size_t i = 0; i < section.size(); ++i) {
        const Pt a = section[i], b = section[(i + 1) % section.size()];
        // outwards of the outline (z up, distance to the right)
        const double dz = (turn > 0 ? 1 : -1) * (b[1] - a[1]), dd = (turn > 0 ? -1 : 1) * (b[0] - a[0]);
        const Pt n = on.normal((s0 + s1) / 2);
        const V3 away{n[0] * side * dd, n[1] * side * dd, dz};
        face(p(s0, a), p(s1, a), p(s1, b), away);
        face(p(s0, a), p(s1, b), p(s0, b), away);
    }
}

// Water that falls: u metres across + 100 for every opening before this one, v tenths of seconds since the top. A client opens them one
// after the other, as much as the river gets.
void fallingSheet(Mesh& m, const std::vector<std::vector<V3>>& x, const std::vector<std::vector<Pt>>& uv, const std::vector<std::vector<Rgb>>& c, bool flip) {
    sheet(m, "falling_water", x, c, uv, flip);
}

void spillwayMesh(Mesh& m, const Dam& d, const Spillway& w, bool close) {
    const OnDam on{d};
    const bool left = leftOf(d);
    const Rgb dark{0.05f, 0.05f, 0.05f}, stained = shade(kConcrete, 0.72);
    const double under = d.crest - 0.55, top = d.crest + 0.3, tall = w.sill - w.toe;
    // the chute: rows along the crest, columns from the sill down
    const int rows = std::max(2, int(std::ceil((w.s1 - w.s0) / 3.0)));
    std::vector<double> z;
    for (double q = w.sill; q > w.toe + 7; q -= 2) z.push_back(q);
    for (int k = 0; k <= 7; ++k) z.push_back(std::min(z.empty() ? 1e9 : z.back() - 0.1, w.toe + 7 * std::pow(1 - k / 7.0, 1.6)));
    std::vector<double> t{0};  // seconds that the water takes to get there
    std::vector<double> along{0};
    for (size_t k = 1; k < z.size(); ++k) {
        const double run = std::hypot(z[k] - z[k - 1], on.reach((w.s0 + w.s1) / 2, z[k], true) + chuteAt(w, z[k]) - on.reach((w.s0 + w.s1) / 2, z[k - 1], true) - chuteAt(w, z[k - 1]));
        along.push_back(along.back() + run);
        t.push_back(t.back() + run / std::max(5.0, 0.85 * std::sqrt(2 * 9.81 * (w.sill + 3 - (z[k] + z[k - 1]) / 2))));
    }
    {
        std::vector<std::vector<V3>> x;
        std::vector<std::vector<Rgb>> c;
        std::vector<std::vector<Pt>> uv;
        for (int i = 0; i <= rows; ++i) {
            const double s = w.s0 + (w.s1 - w.s0) * i / rows;
            x.emplace_back(); c.emplace_back(); uv.emplace_back();
            for (size_t k = 0; k < z.size(); ++k) {
                x.back().push_back(on.out(s, z[k], chuteAt(w, z[k])));
                c.back().push_back(shade(kConcrete, (0.80 - 0.25 * noise(s / 1.4, along[k] / 26, 31)) * (0.95 + 0.1 * noise(s / 8, along[k] / 8, 32))));
                uv.back().push_back({s, along[k]});
            }
        }
        sheet(m, "concrete", x, c, uv, left != true);
    }
    const double toeOut = on.reach((w.s0 + w.s1) / 2, w.toe, true) + chuteAt(w, w.toe), basin = std::clamp(tall * 0.35, 10.0, 26.0);
    double lowest = w.toe;
    for (double s = w.s0; s <= w.s1; s += 3) lowest = std::min(lowest, on.foot(s));
    // training walls beside the chute and the basin, and piers between the gates that carry the roadway
    for (int i = 0; i <= w.bays; ++i) {
        const double a = w.s0 + i * (w.bay() + Spillway::kPier), b = a + Spillway::kPier, s = (a + b) / 2;
        const bool outer = i == 0 || i == w.bays;
        const double crestOut = d.half + 0.2, nose = d.half + 5.2;
        std::vector<Pt> pier{{under, crestOut - 0.6}, {top, crestOut + 0.16}, {top, nose}, {w.sill + 1.0, nose + 0.4}};
        pier[1] = {under, crestOut + 0.4};
        pier[2] = {under, nose};
        const double low = w.sill - 5.5;
        pier.push_back({low, on.reach(s, low, true) + chuteAt(w, low) + 0.5});
        for (double q = low; q < under; q += 1.0) pier.push_back({q, on.reach(s, q, true) - 0.4});
        slab(m, on, a, b, pier, true, shade(kConcrete, 0.95));
        if (outer) {
            const double e0 = i == 0 ? a : b - 0.9, e1 = e0 + 0.9;
            std::vector<Pt> wall;
            for (double q : z) wall.push_back({q, on.reach(s, q, true) + chuteAt(w, q) + 2.0 + (q < w.toe + 2.8 ? 0.0 : 0.0)});
            wall.push_back({w.toe + 2.8, toeOut + 2.4});
            std::vector<Pt> body;
            for (double q : z) if (q > w.toe + 2.9) body.push_back({q, on.reach(s, q, true) + chuteAt(w, q) + 2.0});
            body.push_back({w.toe + 2.8, toeOut + 2.6});
            body.push_back({w.toe + 2.8, toeOut + basin});
            body.push_back({lowest - 1.5, toeOut + basin});
            body.push_back({lowest - 1.5, on.reach(s, lowest - 1.5, true) - 0.5});
            for (double q = lowest; q < w.sill; q += 3) body.push_back({q, on.reach(s, q, true) - 0.5});
            slab(m, on, e0, e1, body, true, stained);
        }
    }
    // the floor of the basin and its end sill, down into the ground
    slab(m, on, w.s0 + 0.9, w.s1 - 0.9, {{w.toe, toeOut - 1.5}, {w.toe, toeOut + basin - 1.2}, {w.toe + 1.0, toeOut + basin - 0.8}, {w.toe + 1.0, toeOut + basin - 0.1}, {lowest - 1.5, toeOut + basin - 0.1}, {lowest - 1.5, toeOut - 1.5}}, true, stained);
    for (int i = 0; i < w.bays; ++i) {
        const double a = w.left(i), b = a + w.bay();
        const int parts = close ? 6 : 2;
        // the opening under the roadway: dark behind the gate, closed off by a beam
        for (bool down : {true, false}) {
            const double z0 = down ? w.sill - 0.3 : w.sill - 3, z1 = under;
            for (int k = 0; k < parts; ++k) {
                const double p = a + (b - a) * k / parts, q = a + (b - a) * (k + 1) / parts;
                const V3 A = on.out(p, z0, 0.12, down), B = on.out(q, z0, 0.12, down), C = on.out(q, z1, 0.12, down), D = on.out(p, z1, 0.12, down);
                left != down ? m.quad("concrete", B, A, D, C, dark) : m.quad("concrete", A, B, C, D, dark);
            }
            slab(m, on, a, b, {{under - 1.1, d.half + 0.3}, {under - 1.1, d.half + 1.1}, {under, d.half + 1.1}, {under, d.half + 0.3}}, down, shade(kConcrete, 0.85));
        }
        // the gate: a curved plate a hand's breadth above its sill, and its arms to the bearings in the piers
        const double open = 0.55, g0 = w.sill + open, g1 = std::max(d.water + 0.8, w.sill + 3.2), gate = d.half + 2.1, round = 7.0, axis = (g0 + g1) / 2;
        const int up = close ? 9 : 4;
        std::vector<std::vector<V3>> x;
        std::vector<std::vector<Rgb>> c;
        std::vector<std::vector<Pt>> uv;
        const double turn = std::asin(std::min(0.95, (g1 - g0) / 2 / round));
        auto plate = [&](double s, double q) {
            const double angle = turn * (1 - 2 * q);
            return at(off(on.line(s), on.normal(s), gate + round * (1 - std::cos(angle))), axis + round * std::sin(angle));
        };
        for (int k = 0; k <= parts; ++k) {
            x.emplace_back(); c.emplace_back(); uv.emplace_back();
            for (int q = 0; q <= up; ++q) {
                x.back().push_back(plate(a + 0.06 + (b - a - 0.12) * k / parts, double(q) / up));
                c.back().push_back(shade({0.16f, 0.24f, 0.27f}, 0.85 + 0.3 * noise(double(k) * 1.7 + i * 9, double(q) * 0.6, 33)));
                uv.back().push_back({(b - a) * k / parts, (g1 - g0) * q / up});
            }
        }
        sheet(m, "painted_metal", x, c, uv, left != true);
        if (close) {
            for (double q : {0.08, 0.36, 0.64, 0.92})  // girders across the plate
                for (int k = 0; k < parts; ++k) {
                    const V3 p = plate(a + 0.06 + (b - a - 0.12) * k / parts, q), r = plate(a + 0.06 + (b - a - 0.12) * (k + 1) / parts, q);
                    const Pt n = on.normal((a + b) / 2);
                    const V3 o{n[0] * 0.16, n[1] * 0.16, 0};
                    m.beam("painted_metal", obj::add(p, o), obj::add(r, o), 0.14, 0.14, {0.14f, 0.21f, 0.24f});
                }
            for (double s : {a + 0.5, b - 0.5})
                for (double q : {0.2, 0.8}) {
                    const V3 p = plate(s, q), e = at(off(on.line(s < (a + b) / 2 ? a + 0.15 : b - 0.15), on.normal(s), d.half + 5.0), axis - 0.4);
                    m.beam("painted_metal", p, e, 0.16, 0.12, {0.14f, 0.21f, 0.24f});
                }
        }
        // the water: from under the gate, down the chute, into the basin
        const int across = std::max(2, int((b - a) / 3));
        std::vector<std::vector<V3>> fx;
        std::vector<std::vector<Rgb>> fc;
        std::vector<std::vector<Pt>> fu;
        // the bays open from the middle outwards
        std::vector<int> order(size_t(w.bays), 0);
        for (int k = 0; k < w.bays; ++k) order[size_t(k)] = k;
        std::stable_sort(order.begin(), order.end(), [&](int p, int q) { return std::abs(2 * p + 1 - w.bays) < std::abs(2 * q + 1 - w.bays); });
        const int rank = int(std::find(order.begin(), order.end(), i) - order.begin());
        for (int k = 0; k <= across; ++k) {
            // (it spreads over the chute behind the piers)
            const double f = double(k) / across;
            fx.emplace_back(); fc.emplace_back(); fu.emplace_back();
            auto put = [&](const V3& p, double spread, double seconds, double white) {
                fx.back().push_back(p);
                fc.back().push_back({float(white), float(white), float(white)});
                fu.back().push_back({100.0 * (100 * rank / w.bays) + 10 + f * (b - a) + (f - 0.5) * spread, 10 * seconds});
            };
            const double s = a + 0.05 + (b - a - 0.1) * f;
            put(at(off(on.line(s), on.normal(s), d.half + 1.2), w.sill + 0.5), 0, 0.0, 0.7);
            for (size_t q = 0; q < z.size(); ++q) {
                const double spread = 2.0 * fade(w.sill - z[q], 5, 14), y = std::clamp(s + (f - 0.5) * spread, w.s0 + 1.0, w.s1 - 1.0);
                put(on.out(y, z[q], chuteAt(w, z[q]) + (q == 0 ? 0.35 : 0.22)), spread, 0.2 + t[q], 0.75 + 0.25 * fade(w.sill - z[q], 0, 12));
            }
            for (int q = 1; q <= 5; ++q) {
                const double y = std::clamp(s + (f - 0.5) * 2.0, w.s0 + 1.0, w.s1 - 1.0), o = (basin - 0.9) * q / 5;
                put(at(off(on.line(y), on.normal(y), toeOut + o), w.toe + 0.25 + (q == 1 ? 0.5 : 0.75) + 0.15 * noise(y, o, 34)), 2.0, 0.2 + t.back() + o / 5.0, 1.0);
            }
        }
        fallingSheet(m, fx, fu, fc, left != true);
    }
    if (!close) return;
    // hoists of the gates on the piers, behind the parapet; blocks in the basin that break the stream
    for (int i = 0; i <= w.bays; ++i) {
        const double s = w.s0 + i * (w.bay() + Spillway::kPier) + Spillway::kPier / 2;
        const Pt n = on.normal(s), o = off(on.line(s), n, d.half + 3.2);
        m.box("concrete", at(o, under), {-n[1], n[0]}, 0.95, 1.5, 2.6, shade(kConcrete, 1.02));
        m.box("steel", at(o, under + 2.6), {-n[1], n[0]}, 1.1, 1.7, 0.12, shade(kSteel, 0.8));
        const Pt door = off(o, n, 1.5);
        m.box("steel", at(off(door, n, 0.02), under + 0.1), {-n[1], n[0]}, 0.42, 0.03, 2.0, shade(kSteel, 0.7));
        railing(m, {off(off(on.line(s), n, d.half + 5.0), {-n[1], n[0]}, -1.05), off(off(on.line(s), n, d.half + 5.0), {-n[1], n[0]}, 1.05)}, under, kSteel, "steel");
    }
    for (double s = w.s0 + 2.6; s < w.s1 - 2.4; s += 2.6) {
        const Pt n = on.normal(s);
        m.box("concrete", at(off(on.line(s), n, toeOut + basin * 0.45), w.toe), {-n[1], n[0]}, 0.6, 0.7, 1.5, stained);
    }
}

// The tower in the reservoir through which the water for the town or the turbines leaves, with a footbridge to the crest.
struct Intake { double s = 0, out = 0, r = 2.6, low = 0; };
bool intakeOf(const Dam& d, const Spillway* w, Intake& o) {
    if (!std::isfinite(d.water)) return false;
    const OnDam on{d};
    // (how deep the reservoir is follows from the ground behind the dam: the elevation model shows the water)
    const double L = d.s.back(), low = *std::min_element(d.bottomDown.begin(), d.bottomDown.end()) + 2.5;
    if (d.water - low < 12 || L < 70 || d.crest - d.water > 45) return false;
    const double mid = w ? (w->s0 + w->s1) / 2 : L / 2, gap = w ? (w->s1 - w->s0) / 2 + 14 : 0.0;
    for (double a : {0.0, 6.0, 12.0, 20.0, 30.0})
        for (int side : {1, -1}) {
            const double s = mid + side * (std::max(gap, L * 0.12) + a);
            if (s < 22 || s > L - 22) continue;
            double t;
            const size_t i = on.index(s, t);
            const double face = on.reach(s, std::max(d.water - 9, d.z.back()), false);
            if (!std::isfinite(d.shore[i]) || !(on.foot(s) < d.water - 8) || face > 60) continue;
            o = {s, std::max(face, on.reach(s, d.water, false) + 5) + 6.0, std::clamp((d.crest - low) * 0.03, 2.0, 3.6), std::max(low - 2, d.water - 25)};
            return true;
        }
    return false;
}

void intakeMesh(Mesh& m, const Dam& d, const Intake& o, bool close) {
    const OnDam on{d};
    const Pt n = on.normal(o.s), c = off(on.line(o.s), n, -o.out), t{-n[1], n[0]};
    const double deck = d.crest + 0.3, wide = o.r + 1.1;
    const int sides = close ? 28 : 12;
    // the shaft, dark and green where the water comes and goes
    double z = o.low;
    for (double next : {d.water - 1.0, d.water + 0.4, d.water + 1.6, deck - 0.5}) {
        if (next <= z + 0.05 || next > deck - 0.4) continue;
        m.column("concrete", at(c, z), at(c, next), o.r, o.r, z > d.water + 0.39 && z < d.water + 0.5 ? shade(kConcrete, 0.75) : washed(kConcrete, (z + next) / 2 - d.water), sides, false);
        z = next;
    }
    m.column("concrete", at(c, z), at(c, deck - 0.5), o.r, o.r, shade(kConcrete, 0.95), sides, false);
    m.column("concrete", at(c, deck - 1.4), at(c, deck - 0.5), o.r, wide, shade(kConcrete, 0.9), sides, false);
    m.column("concrete", at(c, deck - 0.5), at(c, deck), wide, wide, kConcrete, sides);
    // the house of the gates
    const double r = o.r * 0.78;
    m.column("plaster", at(c, deck), at(c, deck + 3.0), r, r, {0.80f, 0.77f, 0.70f}, close ? 12 : 8);
    m.column("roof_tile", at(c, deck + 3.0), at(c, deck + 4.1), r + 0.45, 0.1, {0.52f, 0.27f, 0.17f}, close ? 12 : 8);
    // the footbridge
    const double from = o.out - r - 0.3, to = d.half + 0.2, len = from - to;
    auto place = [&](double x, double y) { return off(off(on.line(o.s), n, -x), t, y); };
    const Pt mid = place((from + to) / 2, 0);
    m.box("concrete", at(mid, deck - 0.22), n, len / 2, 0.85, 0.22, kPaving, true);
    for (double y : {-0.6, 0.6}) m.box("steel", at(place((from + to) / 2, y), deck - 0.9), n, len / 2, 0.09, 0.68, shade(kSteel, 0.8), true);
    const int legs = int(len / 18);  // a long bridge stands on columns in the slope of the dam
    for (int k = 1; k <= legs; ++k) {
        const double x = to + len * k / (legs + 1);
        const Pt p = place(x, 0);
        double foot = d.water - 12;
        for (double q = d.crest; q > d.z.back(); q -= 0.5) if (on.reach(o.s, q, false) >= x) { foot = q - 1; break; }
        m.column("concrete", at(p, std::max(foot, o.low)), at(p, deck - 0.9), 0.42, 0.42, shade(kConcrete, 0.85), close ? 14 : 7, false);
    }
    if (!close) return;
    for (double y : {-0.8, 0.8}) railing(m, {place(to + 0.1, y), place(from - (wide - r) + 0.1, y)}, deck, kSteel, "steel");
    std::vector<Pt> round;
    for (int k = 0; k <= 22; ++k) {  // open where the bridge arrives (from the dam: along +n)
        const double a = std::atan2(n[1], n[0]) + 0.42 + (2 * kPi - 0.84) * k / 22;
        round.push_back({c[0] + (wide - 0.12) * std::cos(a), c[1] + (wide - 0.12) * std::sin(a)});
    }
    railing(m, round, deck, kSteel, "steel");
    for (int k = 0; k < 4; ++k) {  // windows to the lake, a door to the bridge
        const double a = std::atan2(n[1], n[0]) + kPi / 2 * k;
        const Pt u{std::cos(a), std::sin(a)}, p = off(c, u, r * 0.975);
        m.box(k ? "glass" : "steel", at(p, deck + (k ? 1.1 : 0.0)), {-u[1], u[0]}, k ? 0.55 : 0.5, 0.06, k ? 1.1 : 2.1, k ? Rgb{0.05f, 0.07f, 0.09f} : shade(kSteel, 0.6));
    }
    // the openings of the intake, one above the other, with their racks
    for (double q = d.water - 3.2; q < deck - 3; q += 4.5) {
        const Pt p = off(c, t, o.r * 0.985);
        m.box("concrete", at(p, q), n, 0.8, 0.08, 1.7, {0.04f, 0.04f, 0.04f});
        for (int k = -2; k <= 2; ++k) m.beam("steel", at(off(off(p, t, 0.1), n, k * 0.3), q), at(off(off(p, t, 0.1), n, k * 0.3), q + 1.7), 0.03, 0.03, shade(kSteel, 0.6));
    }
    for (double q = d.water - 1.5; q < deck - 1; q += 0.32) {  // ladder
        const Pt p = off(c, t, -(o.r + 0.12));
        m.beam("steel", at(off(p, n, -0.22), q), at(off(p, n, 0.22), q), 0.018, 0.018, kSteel);
    }
}

// --- weirs
struct Weir {
    std::vector<Pt> l, n;  // n: downstream
    double crest = 0, foot = 0;
};
bool weirOf(const Work& w, DemCache& dem, Weir& o) {
    o.l = resample(w.line, 2, false);
    if (o.l.size() < 2) return false;
    const std::vector<Pt> t = tangents(o.l, 2);
    std::vector<double> a, b;
    // the water there (rivers have their own level along the course), else the ground
    auto surface = [&](const Pt& p) {
        const double z = dem.waterLevel(p[0], p[1]) + dem.undulation(p[0], p[1]);
        return std::isfinite(z) ? z : dem.ell(p[0], p[1]);
    };
    for (size_t i = 0; i < o.l.size(); ++i) {
        const Pt n = {-t[i][1], t[i][0]};
        for (double d : {8.0, 12.0}) {
            const Pt p = off(o.l[i], n, d), q = off(o.l[i], n, -d);
            a.push_back(surface(p));
            b.push_back(surface(q));
        }
        o.n.push_back(n);
    }
    double left = quantile(a, 0.25), right = quantile(b, 0.25);  // (the water, not the banks)
    if (!std::isfinite(left) || !std::isfinite(right)) return false;
    if (left > right) {
        for (auto& n : o.n) n = {-n[0], -n[1]};
        std::swap(left, right);
    }
    const double h = std::isfinite(w.height) && w.height < 30 ? w.height : std::clamp(right - left, 0.8, 8.0);
    o.crest = right + 0.45;  // (the river upstream is drawn 0.3 m above its level)
    o.foot = std::min(left, right - h) - 1.5;
    return true;
}
void weirMesh(Mesh& m, const Weir& w, const Work& k) {
    const bool rough = k.material == "stone" || k.material == "rock" || k.material == "granite" || k.material == "masonry";
    const std::string mat = rough ? "rock" : "concrete";
    const double h = w.crest - w.foot;
    // section, upstream to downstream: a rounded crest and a sloping apron
    const std::vector<Pt> sec = {{-0.6, -h}, {-0.6, -0.15}, {-0.35, 0}, {0.35, 0}, {0.8, -0.15}, {0.8 + h * 0.4, -h * 0.35}, {0.8 + h * 1.3, -h}};
    std::vector<std::vector<V3>> x;
    std::vector<std::vector<Rgb>> c;
    std::vector<std::vector<Pt>> uv;
    const std::vector<double> s = chain(w.l);
    for (size_t i = 0; i < w.l.size(); ++i) {
        x.emplace_back(); c.emplace_back(); uv.emplace_back();
        double v = 0;
        for (size_t j = 0; j < sec.size(); ++j) {
            if (j) v += dist(sec[j - 1], sec[j]);
            x[i].push_back(at(off(w.l[i], w.n[i], sec[j][0]), w.crest + sec[j][1]));
            uv[i].push_back({s[i], v});
            c[i].push_back(shade(rough ? kRock : kConcrete, (j < 2 ? 0.6 : 0.75) + 0.2 * noise(s[i] / 2, double(j), 6)));
        }
    }
    const Pt t = direction(w.l[0], w.l[1]);
    sheet(m, mat, x, c, uv, -t[1] * w.n[0][0] + t[0] * w.n[0][1] < 0);
    for (size_t i : {size_t(0), w.l.size() - 1}) {  // side walls
        const Pt mid = off(w.l[i], w.n[i], 0.4 + h * 0.4);
        m.box("concrete", at(mid, w.foot), w.n[i], 1.4 + h * 0.75, 0.3, h + 0.9, shade(kConcrete, 0.85));
    }
}

// --- decks: piers on piles, and pontoons
struct Pier {
    std::vector<Pt> l;  // from the land outwards, every 0.5 to 6 m
    std::vector<Ring> rings;
    double half = 1.2, deck = 0, water = 0, bed = 0, land = NAN;
    bool floating = false, timber = false, rails = false, steelDeck = false;
    bool tidal = false;  // a pontoon on the sea
};

void railing(Mesh& m, const std::vector<Pt>& line, double z, const Rgb& c, const std::string& mat) {
    const std::vector<Pt> p = resample(line, 1.8, false);
    for (auto& q : p) m.beam(mat, at(q, z), at(q, z + 1.05), 0.03, 0.03, c);
    for (double h : {1.05, 0.7, 0.38})
        for (size_t i = 0; i + 1 < p.size(); ++i) m.beam(mat, at(p[i], z + h), at(p[i + 1], z + h), h > 1 ? 0.035 : 0.018, h > 1 ? 0.035 : 0.018, c);
}

// `fixed`: where the piles of a pontoon go, which stay when it rises with the tide.
void pierShapes(Mesh& m, Mesh& fixed, const Pier& p) {
    const std::string deck = p.steelDeck ? "steel" : p.timber || p.floating ? "wood" : "concrete";
    const Rgb col = deck == "wood" ? kTimber : deck == "steel" ? kSteel : kPaving;
    const double thick = p.floating ? 0.18 : p.timber ? 0.12 : 0.4;
    if (!p.rings.empty()) {
        // an area: its deck, a fascia and piles on a grid
        std::vector<std::vector<Pt>> poly = p.rings;
        const Pt o = poly[0][0];
        for (auto& r : poly) for (auto& q : r) q = {q[0] - o[0], q[1] - o[1]};
        std::vector<Pt> flat;
        for (auto& r : p.rings) flat.insert(flat.end(), r.begin(), r.end());
        const auto tri = mapbox::earcut<uint32_t>(poly);
        Part& part = m.part(deck);
        for (int side : {1, -1}) {
            const uint32_t base = uint32_t(part.pos.size());
            for (auto& q : flat) m.vert(part, at(q, side > 0 ? p.deck : p.deck - thick), {0, 0, double(side)}, shade(col, side > 0 ? 1 : 0.6));
            for (size_t i = 0; i + 2 < tri.size(); i += 3) {
                const Pt &a = flat[tri[i]], &b = flat[tri[i + 1]], &c = flat[tri[i + 2]];
                const bool ccw = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) > 0;
                part.idx.push_back(base + tri[i]);
                part.idx.push_back(base + tri[i + (ccw == (side > 0) ? 1 : 2)]);
                part.idx.push_back(base + tri[i + (ccw == (side > 0) ? 2 : 1)]);
            }
        }
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (auto& r : p.rings) {
            std::vector<Pt> l = r;
            l.push_back(r[0]);
            m.wall(p.floating || p.timber ? "wood" : "concrete", l, std::vector<double>(l.size(), p.deck - thick - 0.25), std::vector<double>(l.size(), p.deck + 0.06), 0.12, shade(col, 0.8));
            for (auto& q : r) x0 = std::min(x0, q[0]), x1 = std::max(x1, q[0]), y0 = std::min(y0, q[1]), y1 = std::max(y1, q[1]);
        }
        const double step = p.floating ? 12 : 5;
        for (double x = x0 + 1; x < x1; x += step)
            for (double y = y0 + 1; y < y1; y += step)
                if (inRings(p.rings, {x, y})) fixed.column(p.timber ? "wood" : "concrete", {x, y, p.bed - 1}, {x, y, p.deck - thick}, 0.25, 0.25, washed(p.timber ? kTimber : kConcrete, 0.4), 10, false);
        return;
    }
    const std::vector<double> s = chain(p.l);
    const std::vector<Pt> t = tangents(p.l, 1);
    const size_t N = p.l.size();
    auto across = [&](size_t i, double d) { return off(p.l[i], {-t[i][1], t[i][0]}, d); };
    // the deck: planks run across it
    Part& part = m.part(deck);
    for (size_t i = 0; i + 1 < N; ++i) {
        const Pt a = across(i, -p.half), b = across(i + 1, -p.half), c = across(i + 1, p.half), d = across(i, p.half);
        const double u0 = deck == "wood" ? s[i] * 2 : s[i], u1 = deck == "wood" ? s[i + 1] * 2 : s[i + 1];
        const uint32_t q = m.vert(part, at(a, p.deck), {0, 0, 1}, col, {u0, 0});
        m.vert(part, at(b, p.deck), {0, 0, 1}, col, {u1, 0});
        m.vert(part, at(c, p.deck), {0, 0, 1}, col, {u1, 2 * p.half});
        m.vert(part, at(d, p.deck), {0, 0, 1}, col, {u0, 2 * p.half});
        part.idx.insert(part.idx.end(), {q, q + 1, q + 2, q, q + 2, q + 3});
        m.quad(deck, at(d, p.deck - thick), at(c, p.deck - thick), at(b, p.deck - thick), at(a, p.deck - thick), shade(col, 0.5));
    }
    const std::string side = p.floating ? "aluminium" : deck == "steel" ? "steel" : deck;
    for (double e : {1.0, -1.0}) {
        std::vector<Pt> l;
        for (size_t i = 0; i < N; ++i) l.push_back(across(i, e * p.half));
        m.wall(side, l, std::vector<double>(N, p.deck - thick - (p.timber ? 0.18 : 0.05)), std::vector<double>(N, p.deck + 0.03), 0.06, p.floating ? Rgb{0.55f, 0.56f, 0.57f} : shade(col, 0.75));
    }
    for (size_t i : {size_t(0), N - 1})
        m.box(side, at(p.l[i], p.deck - thick), {-t[i][1], t[i][0]}, p.half, 0.05, thick, shade(col, 0.75));
    const double L = s.back();
    auto spot = [&](double x) {  // point and direction at x metres
        size_t i = 0;
        while (i + 2 < N && s[i + 1] < x) ++i;
        return std::pair{lerp(p.l[i], p.l[i + 1], std::clamp((x - s[i]) / std::max(1e-9, s[i + 1] - s[i]), 0.0, 1.0)), direction(p.l[i], p.l[i + 1])};
    };
    if (p.floating) {
        for (double x = 1.6; x < L - 1; x += 3.2) {  // floats
            const auto [q, d] = spot(x);
            m.box("concrete", at(q, p.water - 0.35), d, 1.15, p.half * 0.86, p.deck - thick - p.water + 0.33, shade(washed(kConcrete, 0.5), 0.8));
        }
        const int n = std::max(1, int(std::round(L / 16)));
        for (int k = 0; k <= n; ++k) {  // guide piles
            const auto [q, d] = spot(std::clamp(L * k / n, 1.0, std::max(1.0, L - 0.8)));
            const Pt a = off(q, {-d[1], d[0]}, (k % 2 ? 1 : -1) * (p.half + 0.32));
            fixed.column("steel", at(a, p.bed - 2), at(a, p.water + 0.7), 0.2, 0.2, shade(kSteel, 0.35), 14, false);
            fixed.column("steel", at(a, p.water + 0.7), at(a, p.water + 2.9), 0.2, 0.2, shade(kSteel, 0.9), 14, false);
            fixed.column("plastic", at(a, p.water + 2.9), at(a, p.water + 3.25), 0.23, 0.02, kWhite, 14, true);
        }
    } else {
        const double bent = p.timber ? 3.0 : 5.0;
        const int n = std::max(1, int(std::round(L / bent)));
        const Rgb wood = shade(kTimber, 0.75);
        for (int k = 0; k <= n; ++k) {
            const auto [q, d] = spot(std::clamp(L * k / n, 0.3, std::max(0.3, L - 0.3)));
            const Pt a = {-d[1], d[0]};
            const double under = p.deck - thick, in = std::max(0.3, p.half - 0.35);
            m.box(p.timber ? "wood" : "concrete", at(q, under - (p.timber ? 0.3 : 0.5)), a, p.half, p.timber ? 0.12 : 0.3, p.timber ? 0.3 : 0.5, p.timber ? wood : shade(kConcrete, 0.85));
            std::vector<double> places = {-in, in};
            if (in > 3) places.push_back(0);
            for (double e : places) {
                const Pt b = off(q, a, e);
                const std::string mat = p.timber ? "wood" : "concrete";
                const double r = p.timber ? 0.15 : 0.28;
                m.column(mat, at(b, p.bed - 1.5), at(b, p.water + 0.5), r, r, washed(p.timber ? wood : kConcrete, 0.2), 12, false);
                m.column(mat, at(b, p.water + 0.5), at(b, under - 0.2), r, r, p.timber ? wood : kConcrete, 12, false);
            }
            if (p.timber && in > 0.8 && under - p.water > 1.2) {  // bracing
                m.beam("wood", at(off(q, a, -in), p.water + 0.3), at(off(q, a, in), under - 0.3), 0.06, 0.06, wood);
                m.beam("wood", at(off(q, a, in), p.water + 0.3), at(off(q, a, -in), under - 0.3), 0.06, 0.06, wood);
            }
        }
        if (p.timber)
            for (double e : {-0.6, 0.0, 0.6})
                for (size_t i = 0; i + 1 < N; ++i) m.beam("wood", at(across(i, e * p.half), p.deck - thick - 0.1), at(across(i + 1, e * p.half), p.deck - thick - 0.1), 0.1, 0.1, wood);
    }
}

// Shapes of a pontoon on the sea rise and fall with it.
void pierMesh(Mesh& m, const Pier& p) {
    if (!p.tidal) return pierShapes(m, m, p);
    Mesh up;
    up.feature = m.feature;
    pierShapes(up, m, p);
    m.take(up, obj::kAfloat);
}

void pierFittings(Mesh& m, const Pier& p) {
    if (!p.rings.empty()) return;
    const std::vector<double> s = chain(p.l);
    const std::vector<Pt> t = tangents(p.l, 1);
    const double L = s.back();
    auto spot = [&](double x, double d) {
        size_t i = 0;
        while (i + 2 < p.l.size() && s[i + 1] < x) ++i;
        const Pt u = direction(p.l[i], p.l[i + 1]);
        return std::pair{off(lerp(p.l[i], p.l[i + 1], std::clamp((x - s[i]) / std::max(1e-9, s[i + 1] - s[i]), 0.0, 1.0)), {-u[1], u[0]}, d), u};
    };
    if (p.rails)
        for (double e : {1.0, -1.0}) {
            std::vector<Pt> l;
            for (size_t i = 0; i < p.l.size(); ++i) l.push_back(off(p.l[i], {-t[i][1], t[i][0]}, e * (p.half - 0.08)));
            railing(m, l, p.deck, p.timber ? shade(kTimber, 0.8) : kSteel, p.timber ? "wood" : "steel");
        }
    else {
        for (double x = 2.5; x < L - 1; x += 5)  // cleats, or bollards on a fixed pier
            for (double e : {1.0, -1.0}) {
                const auto [q, u] = spot(x, e * (p.half - 0.2));
                if (p.floating) {
                    m.box("steel", at(q, p.deck), u, 0.05, 0.04, 0.08, kSteel);
                    m.beam("steel", at(off(q, u, -0.16), p.deck + 0.1), at(off(q, u, 0.16), p.deck + 0.1), 0.022, 0.022, kSteel);
                } else {
                    m.column("steel", at(q, p.deck), at(q, p.deck + 0.32), 0.1, 0.09, shade(kSteel, 0.5), 12);
                    m.column("steel", at(q, p.deck + 0.32), at(q, p.deck + 0.42), 0.16, 0.13, shade(kSteel, 0.5), 12);
                }
            }
        for (double x = 5; x < L - 2; x += 10) {  // water and power posts
            const auto [q, u] = spot(x, (int(x / 10) % 2 ? 1 : -1) * (p.half - 0.3));
            m.box("plastic", at(q, p.deck), u, 0.11, 0.09, 0.95, kWhite);
            m.box("plastic", at(q, p.deck + 0.95), u, 0.13, 0.11, 0.12, {0.05f, 0.16f, 0.36f});
        }
    }
}

// From the quay down to a pontoon.
void gangway(Mesh& m, const Pier& p) {
    if (!p.floating || !p.rings.empty() || !std::isfinite(p.land) || p.land <= p.deck + 0.35) return;
    const double L = chain(p.l).back();
    const double run = std::min(L * 0.6, std::max(4.0, (p.land - p.deck) * 4));
    const Pt u = direction(p.l[0], p.l[1]), v = {-u[1], u[0]};
    const Pt a = off(p.l[0], u, -1.0), b = off(p.l[0], u, run);
    const V3 A = at(a, p.land + 0.08), B = at(b, p.deck + 0.12);
    for (double e : {0.55, -0.55}) {
        const V3 o = {v[0] * e, v[1] * e, 0};
        m.beam("aluminium", obj::add(A, o), obj::add(B, o), 0.06, 0.06, {0.6f, 0.61f, 0.62f});
        m.beam("aluminium", obj::add(obj::add(A, o), {0, 0, 1}), obj::add(obj::add(B, o), {0, 0, 1}), 0.025, 0.025, {0.6f, 0.61f, 0.62f});
        for (int k = 0; k <= 5; ++k) {
            const V3 q = obj::add(obj::add(A, obj::mul(obj::sub(B, A), k / 5.0)), o);
            m.beam("aluminium", q, obj::add(q, {0, 0, 1}), 0.02, 0.02, {0.6f, 0.61f, 0.62f});
        }
    }
    const V3 l = {v[0] * 0.5, v[1] * 0.5, 0.05}, r = {-v[0] * 0.5, -v[1] * 0.5, 0.05};
    m.quad("aluminium", obj::add(A, r), obj::add(B, r), obj::add(B, l), obj::add(A, l), {0.5f, 0.51f, 0.52f});
    m.quad("aluminium", obj::add(A, l), obj::add(B, l), obj::add(B, r), obj::add(A, r), {0.3f, 0.3f, 0.31f});
}

void pierDetail(Mesh& m, const Pier& p) {
    if (!p.tidal) {
        pierFittings(m, p);
        return gangway(m, p);
    }
    Mesh up, way;
    up.feature = way.feature = m.feature;
    pierFittings(up, p);
    m.take(up, obj::kAfloat);
    gangway(way, p);
    if (way.parts().empty()) return;
    // the end on the pontoon goes with the tide, the one on the quay stays
    const Pt u = direction(p.l[0], p.l[1]);
    const double run = std::min(chain(p.l).back() * 0.6, std::max(4.0, (p.land - p.deck) * 4));
    Part& part = way.part("aluminium");
    for (size_t i = 0; i < part.pos.size(); ++i)
        part.uv[i] = {std::clamp(((part.pos[i][0] - p.l[0][0]) * u[0] + (part.pos[i][1] - p.l[0][1]) * u[1] + 1) / (run + 1), 0.0, 1.0), 0};
    m.take(way, obj::kGangway);
}

// --- solid structures: breakwaters, groynes, quays
enum class Side { Land, Quay, Rubble };
struct Edge {
    Pt p, in;              // on the outline, unit vector inwards
    Side side = Side::Land;
    double room = 0;       // to the opposite side
    double top = NAN;      // quay: its edge; rubble: the crown
    double pushed = 0;     // quay: how far the wall stands in front of the mapped outline
    bool wall = false;     // rubble with a quay behind it: a crown wall
};
struct Solid {
    std::vector<Ring> rings;
    std::vector<std::vector<Edge>> edges;  // per ring
    double water = 0;       // level the water is drawn at
    bool inGround = false;  // the elevation model has its surface
    double deck = NAN;      // without that: height of the paved surface
    double bed = 0;
};
constexpr double kSlope = 0.62;  // rubble rises this much per metre

double behind(const Edge& e, double water) { return std::max(0.0, e.top - water) / kSlope + 2.0; }  // from the outline to the crown

void placeStone(Mesh& m, const V3& p, double size, bool wet, int64_t kx, int64_t ky) {
    const double a = hash(kx, ky, 21) * 2 * kPi, b = (hash(kx, ky, 22) - 0.5) * 1.3, c = hash(kx, ky, 23) * 2 * kPi;
    // yaw, tilt, yaw
    const std::array<double, 4> q1 = {0, 0, std::sin(a / 2), std::cos(a / 2)}, q2 = {std::sin(b / 2), 0, 0, std::cos(b / 2)}, q3 = {0, 0, std::sin(c / 2), std::cos(c / 2)};
    auto times = [](const std::array<double, 4>& u, const std::array<double, 4>& v) {
        return std::array<double, 4>{u[3] * v[0] + u[0] * v[3] + u[1] * v[2] - u[2] * v[1], u[3] * v[1] - u[0] * v[2] + u[1] * v[3] + u[2] * v[0],
                                     u[3] * v[2] + u[0] * v[1] - u[1] * v[0] + u[2] * v[3], u[3] * v[3] - u[0] * v[0] - u[1] * v[1] - u[2] * v[2]};
    };
    const int model = int(hash(kx, ky, 24) * 8) % 8 + (wet ? 8 : 0);
    m.placed[model].push_back({p, times(times(q1, q2), q3), {size * (0.85 + 0.3 * hash(kx, ky, 25)), size * (0.85 + 0.3 * hash(kx, ky, 26)), size}, m.feature});
}

// The surface of the rock slope at p, or NaN where there is none.
double rubbleAt(const Solid& o, const Pt& p, DemCache& dem) {
    double best = 1e300;
    const Edge* e = nullptr;
    for (auto& ring : o.edges)
        for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
            if (const double d = segmentDistance(p, ring[j].p, ring[i].p); d < best)
                best = d, e = dist(p, ring[j].p) < dist(p, ring[i].p) ? &ring[j] : &ring[i];
    if (!e || e->side != Side::Rubble) return NAN;
    const bool in = inRings(o.rings, p);
    const double d = in ? best : -best, crown = behind(*e, o.water);
    if (d < -6 || (e->wall && d > crown + 0.6) || (!e->wall && o.inGround && d > crown + 8)) return NAN;
    double z = std::min(e->top, o.water - 0.3 + d * kSlope);
    if (const double g = dem.ell(p[0], p[1]); in && std::isfinite(g) && g < e->top + 2) z = std::max(z, g + 0.15);
    return z;
}

using Cell = std::array<int64_t, 2>;
constexpr double kGrid = 2.0, kChunk = 64.0;

void rubbleMesh(Mesh& m, const Solid& o, const Cell& cell, DemCache& dem, bool stones) {
    const int n = int(kChunk / kGrid);
    const double x0 = double(cell[0]) * kChunk, y0 = double(cell[1]) * kChunk;
    std::vector<std::vector<double>> z(size_t(n + 1), std::vector<double>(size_t(n + 1), NAN));
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n; ++j) z[size_t(i)][size_t(j)] = rubbleAt(o, {x0 + i * kGrid, y0 + j * kGrid}, dem);
    auto whole = [&](size_t i, size_t j) { return std::isfinite(z[i][j]) && std::isfinite(z[i + 1][j]) && std::isfinite(z[i][j + 1]) && std::isfinite(z[i + 1][j + 1]); };
    if (stones) {
        // stones overlap like tiles: the size follows the spacing
        constexpr double kEvery = 1.35;
        const int k = int(kChunk / kEvery);
        for (int i = 0; i < k; ++i)
            for (int j = 0; j < k; ++j) {
                const int64_t kx = cell[0] * 1000 + i, ky = cell[1] * 1000 + j;
                const double x = (i + 0.15 + 0.7 * hash(kx, ky, 31)) * kChunk / k, y = (j + 0.15 + 0.7 * hash(kx, ky, 32)) * kChunk / k;
                const size_t a = std::min(size_t(n - 1), size_t(x / kGrid)), b = std::min(size_t(n - 1), size_t(y / kGrid));
                if (!whole(a, b)) continue;
                const double tx = x / kGrid - double(a), ty = y / kGrid - double(b);
                const double h = (z[a][b] * (1 - tx) + z[a + 1][b] * tx) * (1 - ty) + (z[a][b + 1] * (1 - tx) + z[a + 1][b + 1] * tx) * ty;
                if (h < o.water - 2.2) continue;
                const double size = 0.72 + 0.55 * std::pow(hash(kx, ky, 33), 1.6);
                placeStone(m, {x0 + x, y0 + y, h + 0.12 * size + 0.25 * (hash(kx, ky, 34) - 0.5)}, size, h < o.water + 0.35 + 0.5 * hash(kx, ky, 35), kx, ky);
            }
        return;
    }
    Part& p = m.part("rock");
    std::vector<std::vector<int64_t>> id(size_t(n + 1), std::vector<int64_t>(size_t(n + 1), -1));
    auto height = [&](size_t i, size_t j) { return z[i][j] + 0.5 * (noise((x0 + double(i) * kGrid) / 2.3, (y0 + double(j) * kGrid) / 2.3, 41) - 0.7); };
    auto vertex = [&](size_t i, size_t j) {
        if (id[i][j] >= 0) return uint32_t(id[i][j]);
        auto h = [&](size_t a, size_t b) { return std::isfinite(z[a][b]) ? height(a, b) : height(i, j); };
        const size_t N = size_t(n);
        const double gx = (h(std::min(i + 1, N), j) - h(i ? i - 1 : 0, j)) / (2 * kGrid), gy = (h(i, std::min(j + 1, N)) - h(i, j ? j - 1 : 0)) / (2 * kGrid);
        const double x = x0 + double(i) * kGrid, y = y0 + double(j) * kGrid, q = height(i, j);
        const double k = 0.45 + 0.6 * noise(x / 1.9, y / 1.9, 42);
        id[i][j] = m.vert(p, {x, y, q}, obj::unit({-gx, -gy, 1}), shade(washed(kRock, q - o.water), k), {x, -y});
        return uint32_t(id[i][j]);
    };
    for (size_t i = 0; i < size_t(n); ++i)
        for (size_t j = 0; j < size_t(n); ++j) {
            if (!whole(i, j)) continue;
            const uint32_t a = vertex(i, j), b = vertex(i + 1, j), c = vertex(i + 1, j + 1), d = vertex(i, j + 1);
            p.idx.insert(p.idx.end(), {a, b, c, a, c, d});
        }
}

// Consecutive edges i, i + 1 of one kind whose middle lies in the cell.
template <class Fn>
void eachPair(const Solid& o, const Cell& cell, Side side, Fn fn) {
    for (auto& r : o.edges)
        for (size_t i = 0; i < r.size(); ++i) {
            const Edge &a = r[i], &b = r[(i + 1) % r.size()];
            const Pt c = lerp(a.p, b.p, 0.5);
            if (a.side != side || b.side != side || int64_t(std::floor(c[0] / kChunk)) != cell[0] || int64_t(std::floor(c[1] / kChunk)) != cell[1]) continue;
            fn(a, b, i, r);
        }
}

void solidMesh(Mesh& m, const Solid& o, const Cell& cell, DemCache& dem) {
    rubbleMesh(m, o, cell, dem, false);
    eachPair(o, cell, Side::Quay, [&](const Edge& a, const Edge& b, size_t i, const std::vector<Edge>&) {
        // the wall, in three bands: under water, washed, dry (the outline runs counter-clockwise: water on its right)
        const double low = std::min(o.bed, o.water - 2.5) - 0.5, wet = o.water + 0.75;
        const double tone = 0.88 + 0.2 * noise(double(i) / 4, 0.3, 51);
        auto strip = [&](double z0a, double z0b, double z1a, double z1b, const Rgb& c0, const Rgb& c1) {
            Part& p = m.part("concrete");
            const V3 n = {-(a.in[0] + b.in[0]) / 2, -(a.in[1] + b.in[1]) / 2, 0};
            const double u0 = double(i) * 2, u1 = u0 + dist(a.p, b.p);
            const uint32_t q = m.vert(p, at(a.p, z0a), obj::unit(n), c0, {u0, -z0a});
            m.vert(p, at(b.p, z0b), obj::unit(n), c0, {u1, -z0b});
            m.vert(p, at(b.p, z1b), obj::unit(n), c1, {u1, -z1b});
            m.vert(p, at(a.p, z1a), obj::unit(n), c1, {u0, -z1a});
            p.idx.insert(p.idx.end(), {q, q + 1, q + 2, q, q + 2, q + 3});
        };
        const Rgb dry = shade(kConcrete, tone), dark = washed(dry, 0);
        const double wa = std::min(wet, a.top - 0.1), wb = std::min(wet, b.top - 0.1);
        strip(low, low, o.water + 0.2, o.water + 0.2, dark, dark);
        strip(o.water + 0.2, o.water + 0.2, wa, wb, dark, dry);
        strip(wa, wb, a.top, b.top, dry, dry);
        // the kerb and a strip of slabs behind it, a step above the ground
        auto flat = [&](const std::string& mat, double d0a, double d0b, double d1a, double d1b, double z0a, double z0b, double z1a, double z1b, const Rgb& c, double v) {
            Part& p = m.part(mat);
            const double u0 = double(i) * 2, u1 = u0 + dist(a.p, b.p);
            const V3 q0 = at(off(a.p, a.in, d0a), z0a), q1 = at(off(b.p, b.in, d0b), z0b), q2 = at(off(b.p, b.in, d1b), z1b), q3 = at(off(a.p, a.in, d1a), z1a);
            const V3 n = obj::unit(obj::cross(obj::sub(q2, q0), obj::sub(q3, q1)));
            const uint32_t q = m.vert(p, q0, n, c, {u0, v});
            m.vert(p, q1, n, c, {u1, v});
            m.vert(p, q2, n, c, {u1, v + d1b - d0b + std::abs(z1b - z0b)});
            m.vert(p, q3, n, c, {u0, v + d1a - d0a + std::abs(z1a - z0a)});
            p.idx.insert(p.idx.end(), {q, q + 1, q + 2, q, q + 2, q + 3});
        };
        flat("concrete", 0, 0, 0.45, 0.45, a.top, b.top, a.top, b.top, shade(kPaving, 1.08), 0);
        flat("concrete", 0.45, 0.45, 0.46, 0.46, a.top, b.top, a.top - 0.1, b.top - 0.1, shade(kPaving, 0.6), 0);
        if (!o.inGround) return;
        const double da = std::min(3.6 + a.pushed, a.room * 0.45), db = std::min(3.6 + b.pushed, b.room * 0.45);
        flat("stone_paving", 0.46, 0.46, da, db, a.top - 0.1, b.top - 0.1, a.top - 0.1, b.top - 0.1, shade(kPaving, 0.92 + 0.1 * noise(double(i) / 5, 0.7, 52)), 0);
        flat("concrete", da, db, da + 0.02, db + 0.02, a.top - 0.1, b.top - 0.1, a.top - 1.2, b.top - 1.2, shade(kPaving, 0.8), 0);
    });
    eachPair(o, cell, Side::Rubble, [&](const Edge& a, const Edge& b, size_t, const std::vector<Edge>&) {
        if (!a.wall || !b.wall) return;
        const Pt p = off(a.p, a.in, behind(a, o.water) + 0.4), q = off(b.p, b.in, behind(b, o.water) + 0.4);
        if (dist(p, q) < 0.05 || dist(p, q) > 12) return;
        const double low = std::min(a.top, b.top) - 3.5;
        m.wall("concrete", {p, q}, {low, low}, {a.top + 0.9, b.top + 0.9}, 0.4, shade(kConcrete, 0.98));
    });
}

void solidDetail(Mesh& m, const Solid& o, const Cell& cell, DemCache& dem) {
    rubbleMesh(m, o, cell, dem, true);
    eachPair(o, cell, Side::Quay, [&](const Edge& a, const Edge& b, size_t i, const std::vector<Edge>&) {
        const Pt u = direction(a.p, b.p);
        if (i % 3 == 0) {  // rubber fenders
            const Pt q = off(a.p, a.in, -0.1);
            m.column("rubber", at(q, o.water - 0.1), at(q, a.top - 0.25), 0.13, 0.13, kRubber, 8);
        }
        if (i % 5 == 2) {  // bollards
            const Pt q = off(a.p, a.in, 0.75);
            m.column("steel", at(q, a.top - 0.1), at(q, a.top + 0.28), 0.14, 0.12, shade(kSteel, 0.35), 14);
            m.column("steel", at(q, a.top + 0.28), at(q, a.top + 0.4), 0.22, 0.17, shade(kSteel, 0.35), 14);
        }
        if (i % 20 == 11) {  // a ladder down to the water
            for (double e : {-0.22, 0.22}) m.beam("steel", at(off(off(a.p, a.in, -0.12), u, e), o.water - 0.8), at(off(off(a.p, a.in, -0.12), u, e), a.top + 0.05), 0.025, 0.025, {0.62f, 0.45f, 0.06f});
            for (double z = o.water - 0.6; z < a.top - 0.1; z += 0.3)
                m.beam("steel", at(off(off(a.p, a.in, -0.12), u, -0.22), z), at(off(off(a.p, a.in, -0.12), u, 0.22), z), 0.014, 0.014, {0.62f, 0.45f, 0.06f});
        }
    });
}

// The paved surface of a structure the elevation model does not have.
void deckMesh(Mesh& m, const Solid& o) {
    std::vector<std::vector<Pt>> poly = o.rings;
    const Pt q = poly[0][0];
    std::vector<Pt> flat;
    for (auto& r : poly)
        for (auto& p : r) flat.push_back(p), p = {p[0] - q[0], p[1] - q[1]};
    const auto t = mapbox::earcut<uint32_t>(poly);
    for (size_t i = 0; i + 2 < t.size(); i += 3) {
        Pt a = flat[t[i]], b = flat[t[i + 1]], c = flat[t[i + 2]];
        if ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) < 0) std::swap(b, c);
        m.tri("concrete", at(a, o.deck), at(b, o.deck), at(c, o.deck), kPaving);
    }
}

struct Everything {
    Waters waters;
    std::vector<std::vector<Ring>> solids;  // the areas of all solid structures
    bool open(const Pt& p) const {          // water with nothing standing in it
        return waters.wet(p) && std::none_of(solids.begin(), solids.end(), [&](auto& r) { return inRings(r, p); });
    }
};

bool solidOf(const Work& w, const Everything& all, DemCache& dem, double clearance, Solid& o) {
    o.rings = w.rings;
    if (o.rings.empty()) {
        Ring r = ribbon(w.line, std::clamp(std::isfinite(w.width) ? w.width / 2 : 5.0, 1.0, 40.0));
        if (r.size() < 4) return false;
        o.rings = {std::move(r)};
    }
    double level = NAN, N = NAN, bed = NAN;
    std::vector<double> in;
    for (auto& ring : o.rings) {
        std::vector<Edge> e;
        const std::vector<Pt> p = resample(ring, 2, true);
        for (size_t i = 0; i < p.size(); ++i) {
            const Pt t = direction(p[(i + p.size() - 1) % p.size()], p[(i + 1) % p.size()]);
            e.push_back({p[i], {-t[1], t[0]}});
        }
        o.edges.push_back(std::move(e));
    }
    for (auto& ring : o.edges)
        for (size_t i = 0; i < ring.size(); i += 5) {
            if (!std::isfinite(level)) level = all.waters.level(ring[i].p, 40);
            if (!std::isfinite(N)) N = dem.undulation(ring[i].p[0], ring[i].p[1]);
        }
    if (!std::isfinite(level) || !std::isfinite(N)) return false;  // no water near it
    o.water = level + N + clearance;
    for (auto& ring : o.edges)
        for (auto& e : ring) {
            for (e.room = 1; e.room < 60 && inRings(o.rings, off(e.p, e.in, e.room)); e.room += 1) {}
            const Pt q = off(e.p, e.in, std::min(6.0, e.room / 2)), f = off(e.p, e.in, -6);
            if (const double g = dem.ell(q[0], q[1]); std::isfinite(g)) in.push_back(g);
            if (const double g = dem.bed(f[0], f[1]); std::isfinite(g) && all.open(f)) bed = std::isfinite(bed) ? std::min(bed, g) : g;
        }
    o.bed = std::isfinite(bed) ? std::max(bed, o.water - 15) : o.water - 4;
    o.inGround = quantile(in, 0.4) > o.water + 0.3;
    const bool rocks = w.kind == "groyne" || w.material == "stone" || w.material == "rock" || w.material == "boulder" || (w.rings.empty() && w.kind == "breakwater");
    const bool walls = w.kind == "quay" || w.kind == "pier";
    size_t wetEdges = 0;
    for (auto& ring : o.edges) {
        const size_t n = ring.size();
        std::vector<double> crown(n, NAN), quay(n, NAN), sea(n);
        for (size_t i = 0; i < n; ++i) {
            Edge& e = ring[i];
            if (!all.open(off(e.p, e.in, -5)) && !all.open(off(e.p, e.in, -9))) continue;
            ++wetEdges;
            // the ground behind the edge, and how far the water goes in front of it
            for (double d = 2; d <= std::min(16.0, e.room); d += 1) {
                const Pt q = off(e.p, e.in, d);
                const double g = dem.ell(q[0], q[1]);
                if (std::isfinite(g) && !(g <= crown[i])) crown[i] = g;
                if (std::isfinite(g) && d <= 4) quay[i] = std::isfinite(quay[i]) ? std::max(quay[i], g) : g;
            }
            if (!std::isfinite(quay[i])) quay[i] = crown[i];
            int far = 0;
            for (double turn : {-0.6, 0.0, 0.6}) {
                const Pt u = {-(e.in[0] * std::cos(turn) - e.in[1] * std::sin(turn)), -(e.in[0] * std::sin(turn) + e.in[1] * std::cos(turn))};
                double d = 8;
                while (d < 260 && all.open(off(e.p, u, d))) d += 12;
                far += d >= 260;
            }
            sea[i] = far >= 2 ? 1 : 0;
            const bool high = crown[i] > o.water + 2.6;
            e.side = walls ? Side::Quay : rocks || high || (sea[i] > 0 && !o.inGround) ? Side::Rubble : sea[i] > 0 && e.room < 24 && crown[i] > o.water + 1.9 ? Side::Rubble : Side::Quay;
            // a high crown on the far side of a wide mole belongs to the other edge
            if (e.side == Side::Rubble && !rocks && o.inGround && !(sea[i] > 0) && quay[i] < o.water + 2.2) e.side = Side::Quay;
        }
        // short stretches follow their neighbours
        for (int pass = 0; pass < 2; ++pass) {
            const std::vector<Edge> was = ring;
            for (size_t i = 0; i < n; ++i) {
                if (was[i].side == Side::Land) continue;
                int votes = 0;
                for (int k = -6; k <= 6; ++k) {
                    const Side s = was[size_t((int64_t(i) + k + int64_t(n) * 7) % int64_t(n))].side;
                    votes += s == Side::Rubble ? 1 : s == Side::Quay ? -1 : 0;
                }
                if (votes) ring[i].side = votes > 0 ? Side::Rubble : Side::Quay;
            }
        }
        // A quay's edge is level over a good length: the highest ground of the stretch. A 5 m elevation model
        // smears its wall over the water: the wall is drawn where the ground has gone under it.
        std::vector<double> level(n, NAN), push(n, 0.0);
        for (size_t i = 0; i < n; ++i) {
            if (ring[i].side != Side::Quay) continue;
            double out = 0;
            if (o.inGround)
                for (double d = 0; d <= 3.5; d += 0.5) {
                    const Pt p = off(ring[i].p, ring[i].in, -d);
                    if (const double g = dem.ell(p[0], p[1]); std::isfinite(g) && g > o.water - 0.4) out = d;
                }
            for (int k = -4; k <= 4; ++k) {
                const size_t j = size_t((int64_t(i) + k + int64_t(n) * 5) % int64_t(n));
                if (ring[j].side != Side::Quay) continue;
                if (std::isfinite(quay[i]) && !(quay[i] <= level[j])) level[j] = quay[i];
                if (std::abs(k) <= 2) push[j] = std::max(push[j], out);
            }
        }
        const std::vector<double> c = smooth(crown, 5, true), q = smooth(level, 2, true), moved = smooth(push, 1.5, true);
        const double tall = std::isfinite(w.height) ? w.height : NAN;
        for (size_t i = 0; i < n; ++i) {
            Edge& e = ring[i];
            if (e.side == Side::Rubble) {
                const double design = o.water + (std::isfinite(tall) ? std::clamp(tall, 1.0, 12.0) : sea[i] > 0 ? 3.6 : 2.4);
                e.top = std::isfinite(c[i]) && c[i] > o.water + 1.2 ? std::min(c[i] + 0.2, o.water + 14) : design;
                e.top = std::min(e.top, o.water + std::max(1.0, e.room * 0.5 * kSlope));  // no higher than its width allows
            } else if (e.side == Side::Quay) {
                e.top = o.inGround && std::isfinite(q[i]) ? std::clamp(q[i] + 0.4, o.water + 0.9, o.water + 6) : o.water + (std::isfinite(tall) ? std::clamp(tall, 0.6, 8.0) : 1.6);
            }
            if (e.side == Side::Quay) {
                e.pushed = moved[i];
                e.p = off(e.p, e.in, -e.pushed);
                e.room += e.pushed;
            }
        }
    }
    // a crown wall where a quay lies behind the rocks
    for (auto& ring : o.edges)
        for (auto& e : ring) {
            if (e.side != Side::Rubble || e.room < behind(e, o.water) + 6) continue;
            const Pt far = off(e.p, e.in, e.room);
            const Edge* near = nullptr;
            for (auto& r : o.edges)
                for (auto& x : r) if (!near || dist(x.p, far) < dist(near->p, far)) near = &x;
            e.wall = near && near->side == Side::Quay;
        }
    std::vector<double> tops;
    for (auto& ring : o.edges) for (auto& e : ring) if (e.side == Side::Quay) tops.push_back(e.top - 0.05);
    if (!o.inGround && !tops.empty()) o.deck = quantile(tops, 0.5);
    return wetEdges >= 3;
}

bool pierOf(const Work& w, const Everything& all, DemCache& dem, const Projector& proj, double clearance, Pier& p) {
    static const std::set<std::string> wood = {"wood", "timber", "decking"}, metal = {"metal", "steel", "iron"};
    p.floating = w.floating;
    p.timber = wood.count(w.surface) || wood.count(w.material);
    p.steelDeck = metal.count(w.surface) || metal.count(w.material);
    std::vector<Pt> l = w.rings.empty() ? resample(w.line, 3, false) : resample(w.rings[0], 3, true);
    if (l.size() < 2) return false;
    size_t over = 0;
    for (auto& q : l) over += all.waters.wet(q);
    double level = NAN, N = NAN;
    for (auto& q : l) {
        if (!std::isfinite(level)) level = all.waters.level(q, 15);
        if (!std::isfinite(N)) N = dem.undulation(q[0], q[1]);
    }
    if (!std::isfinite(level) || !std::isfinite(N) || double(over) < 0.25 * double(l.size())) return false;  // on land
    p.water = level + N + clearance;
    p.tidal = p.floating && std::abs(level) < 0.75;
    auto ground = [&](const Pt& q) { return dem.ell(q[0], q[1]); };
    std::vector<double> bed, shore;
    for (auto& q : l) bed.push_back(dem.bed(q[0], q[1])), shore.push_back(ground(q));
    p.bed = std::isfinite(quantile(bed, 0.05)) ? std::clamp(quantile(bed, 0.05), p.water - 25, p.water - 1.5) : p.water - 4;
    if (w.rings.empty()) {
        // the end on land first: the higher ground just past it
        auto landAt = [&](const Pt& e, const Pt& u) {
            double z = NAN;
            for (double d : {-1.0, 2.0, 4.0, 6.0})
                if (const double g = ground(off(e, u, d)); std::isfinite(g) && g > p.water + 0.3 && !(g <= z)) z = g;
            return z;
        };
        const double a = landAt(l.front(), direction(l[1], l[0])), b = landAt(l.back(), direction(l[l.size() - 2], l.back()));
        if (b > a || (std::isfinite(b) && !std::isfinite(a))) std::reverse(l.begin(), l.end());
        p.land = std::isfinite(a) && std::isfinite(b) ? std::max(a, b) : std::isfinite(a) ? a : b;
        p.l = l;
        const double L = chain(l).back();
        static const std::set<std::string> drive = {"service", "residential", "unclassified", "tertiary", "track"};
        p.half = std::clamp(std::isfinite(w.width) ? w.width / 2 : p.floating ? 1.2 : drive.count(w.highway) ? 3.0 : L > 60 && p.timber ? 1.8 : 1.4, 0.4, 30.0);
        p.rails = !p.floating && (!w.highway.empty() || p.timber) && L > 12;
    } else {
        p.rings = w.rings;
        p.land = quantile(shore, 0.95);
    }
    p.deck = p.floating ? p.water + 0.55
                        : p.water + std::clamp(std::isfinite(w.height) ? w.height : std::isfinite(p.land) ? p.land + 0.1 - p.water : 1.4, 0.9, 7.0);
    double lon = l[0][0], lat = l[0][1];
    if (!p.floating && std::abs(level) < 0.75 && proj.toGeo(lon, lat)) p.deck = std::max(p.deck, p.water + springTide(lon, lat) + 0.5);
    return true;
}

}  // namespace
}  // namespace st::waterworks

namespace st {

int runWaterworks(const WaterworksOptions& o) {
    using namespace waterworks;
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const Projector proj(ws);
    std::vector<Work> works = loadWorks(ws);
    {
        const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "waterworks");
        std::erase_if(works, [&](const Work& w) {
            const auto& l = w.line.empty() ? w.rings[0] : w.line;
            return replaced.covers(l[l.size() / 2]);
        });
    }
    auto nothing = [&] {
        fs::remove_all(fs::absolute(o.out) / "waterworks");
        std::printf("waterworks: no dams, weirs, piers or breakwaters in the workspace, layer not written\n");
        return 0;
    };
    if (works.empty()) return nothing();
    Sampler sampler(ws);
    DemCache dem(sampler);
    Everything all{Waters(ws, sampler), {}};
    for (auto& w : works)
        if (w.solid()) all.solids.push_back(w.rings.empty() ? std::vector<Ring>{ribbon(w.line, std::isfinite(w.width) ? w.width / 2 : 5.0)} : w.rings);

    struct Item {
        int work;
        Pt anchor;
        std::function<void(obj::Mesh&)> mesh, detail;
    };
    std::vector<Item> items;
    std::map<std::string, size_t> count;
    size_t left = 0, spillways = 0, intakes = 0;
    std::vector<std::string> body(works.size()), stands(works.size());
    std::vector<float> top(works.size(), NAN);  // height above the water, or of a dam above its foot
    for (int i = 0; i < int(works.size()); ++i) {
        const Work& w = works[size_t(i)];
        auto drawn = [&](const std::string& how, double h) { ++count[w.kind]; body[size_t(i)] = how; top[size_t(i)] = float(h); };
        if (w.isDam()) {
            auto d = std::make_shared<Dam>();
            if (!damOf(ws, w, all.waters, dem, *d)) { ++left; continue; }
            auto spill = std::make_shared<Spillway>();
            auto intake = std::make_shared<Intake>();
            if (!spillwayOf(*d, *spill)) spill.reset();
            if (!intakeOf(*d, spill.get(), *intake)) intake.reset();
            auto rest = [d, spill, intake](obj::Mesh& m, bool close) {
                if (spill) spillwayMesh(m, *d, *spill, close);
                if (intake) intakeMesh(m, *d, *intake, close);
            };
            // (the detail comes on top of the first mesh: what has two shapes is in a place of its own)
            items.push_back({i, d->c[d->c.size() / 2], [d, &w](obj::Mesh& m) { damMesh(m, *d, w); }, [d, &w](obj::Mesh& m) { damDetail(m, *d, w); }});
            if (spill || intake) items.push_back({i, d->c[d->c.size() / 2], [rest](obj::Mesh& m) { rest(m, true); }, {}});
            spillways += spill != nullptr;
            intakes += intake != nullptr;
            drawn(d->body == Dam::Body::Concrete ? "concrete" : "embankment", d->crest - 2.5 - *std::min_element(d->bottomDown.begin(), d->bottomDown.end()) + 0.0);
            continue;
        }
        if (w.isWeir()) {
            auto d = std::make_shared<Weir>();
            if (!weirOf(w, dem, *d)) { ++left; continue; }
            items.push_back({i, d->l[d->l.size() / 2], [d, &w](obj::Mesh& m) { weirMesh(m, *d, w); }, {}});
            drawn("weir", d->crest - d->foot - 1.5);
            continue;
        }
        auto s = std::make_shared<Solid>();
        bool solid = w.solid();
        if (!solid && !w.rings.empty() && !w.floating) {  // a pier the elevation model shows as land is a mole
            solid = solidOf(w, all, dem, o.surfaceOffset, *s) && s->inGround;
            if (!solid) *s = {};
        } else if (solid && !solidOf(w, all, dem, o.surfaceOffset, *s)) { ++left; continue; }
        if (!solid) {
            auto p = std::make_shared<Pier>();
            if (!pierOf(w, all, dem, proj, o.surfaceOffset, *p)) { ++left; continue; }
            const Pt a = p->l.empty() ? p->rings[0][0] : p->l[p->l.size() / 2];
            items.push_back({i, a, [p](obj::Mesh& m) { pierMesh(m, *p); }, [p](obj::Mesh& m) { pierDetail(m, *p); }});
            drawn(p->floating ? "floating" : p->timber ? "timber" : "piles", p->deck - p->water);
            continue;
        }
        for (Pt p : s->rings[0]) {
            if (!proj.toGeo(p[0], p[1])) { stands[size_t(i)].clear(); break; }
            char t[48];
            std::snprintf(t, sizeof t, "%s%.6f %.6f", stands[size_t(i)].empty() ? "" : " ", p[0], p[1]);
            stands[size_t(i)] += t;
        }
        if (!stands[size_t(i)].empty()) stands[size_t(i)] += ";";  // (clients may get the features of a tile as one text)
        std::set<Cell> cells;
        size_t rubble = 0, quay = 0;
        double high = 0;
        for (auto& r : s->edges)
            for (auto& e : r) {
                rubble += e.side == Side::Rubble;
                quay += e.side == Side::Quay;
                if (e.side != Side::Land) high = std::max(high, e.top - s->water);
                for (double d : {-7.0, 0.0, 8.0, 16.0, 24.0})
                    if (e.side != Side::Land) cells.insert({int64_t(std::floor((e.p[0] + e.in[0] * d) / kChunk)), int64_t(std::floor((e.p[1] + e.in[1] * d) / kChunk))});
            }
        for (const Cell& c : cells)
            items.push_back({i, {(double(c[0]) + 0.5) * kChunk, (double(c[1]) + 0.5) * kChunk},
                             [s, c, &dem](obj::Mesh& m) { solidMesh(m, *s, c, dem); }, [s, c, &dem](obj::Mesh& m) { solidDetail(m, *s, c, dem); }});
        if (std::isfinite(s->deck)) items.push_back({i, s->rings[0][0], [s](obj::Mesh& m) { deckMesh(m, *s); }, {}});
        drawn(rubble > quay ? "rubble" : "quay", high);
    }
    if (items.empty()) return nothing();

    obj::LayerSpec spec;
    spec.layer = spec.schemaId = "waterworks";
    spec.className = spec.label = "waterwork";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.detailError = o.detailError;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t i) { return items[i].anchor; };
    spec.featureOf = [&](size_t i) { return items[i].work; };
    spec.emit = [&](size_t i, obj::Mesh& m) { items[i].mesh(m); };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) { if (items[i].detail) items[i].detail(m); };
    for (unsigned k = 0; k < 16; ++k) {  // pale and dark, dry and wet
        const float t = 0.72f + 0.08f * float(k % 4);
        const obj::Rgb dry = {t, t * (0.93f + 0.02f * float(k % 3)), t * (0.83f + 0.04f * float(k % 3))};
        spec.models.push_back({"stone_" + std::to_string(k), "rock", stone(k + 1, k < 8 ? dry : obj::Rgb{t * 0.34f, t * 0.36f, t * 0.28f})});
    }
    if (!o.textures.empty() && fs::exists(o.textures / "waterworks" / "waterworks.json")) {
        spec.textureDir = o.textures;
        const json made = readJsonFile(o.textures / "waterworks" / "waterworks.json").at("materials");
        for (auto [id, name] : {std::pair{"concrete", "concrete"}, {"rock", "rock"}, {"wood", "timber"}}) {
            const json& t = made.at(name);
            spec.textures[id] = {"waterworks/" + t.at("file").get<std::string>(), "waterworks/" + t.at("normal_file").get<std::string>(),
                                 t.at("size_m").get<double>(), t.at("roughness").get<double>()};
        }
        if (fs::exists(o.textures / "roads" / "asphalt.jpg") && fs::exists(o.textures / "roads" / "asphalt_n.jpg"))
            {
            spec.textures["falling_water"] = {"waterworks/falling_water.jpg", "", 8.0, 0.35};
            spec.textures["asphalt"] = {"roads/asphalt.jpg", "roads/asphalt_n.jpg", 8.0, 0.9};
            spec.textures["stone_paving"] = {"roads/sidewalk.jpg", "roads/sidewalk_n.jpg", 12.0, 0.85};  // slabs of 1.2 m
        }
    } else {
        std::printf("waterworks: no pictures in %s (tools/import_waterworks_textures.py): plain colours\n", (o.textures / "waterworks").string().c_str());
    }
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"kind", {{"type", "STRING"}, {"description", "dam, weir, pier, breakwater, groyne or quay"}}},
                       {"built", {{"type", "STRING"}, {"description", "how it is drawn: concrete, embankment, weir, floating, timber, piles, quay or rubble"}}},
                       {"height_m", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "a dam or weir above its foot, the others above the water"}}},
                       {"source", {{"type", "STRING"}}},
                       {"name", {{"type", "STRING"}}},
                       {"solid_outline", {{"type", "STRING"}, {"description", "a quay or a mole, which no wave passes: its outline, \"longitude latitude\" of each corner, degrees, with spaces between them and a ; at its end"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, kinds, how, names, sources, outlines;
        std::vector<float> heights;
        for (int r : rows) {
            const Work& w = works[size_t(r)];
            ids.push_back(w.id); kinds.push_back(w.kind); how.push_back(body[size_t(r)]); names.push_back(w.name);
            outlines.push_back(stands[size_t(r)]); sources.push_back(w.source); heights.push_back(top[size_t(r)]);
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"kind", g.stringColumn(kinds)}, {"built", g.stringColumn(how)},
                  {"height_m", g.floatColumn(heights)}, {"source", g.stringColumn(sources)}};
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        if (obj::anyText(outlines)) p["solid_outline"] = g.stringColumn(outlines);
        return p;
    };
    spec.extras = {{"structures", count},
                   {"credits", json::array({"Dams, piers and breakwaters: OpenStreetMap contributors, ODbL; models procedural",
                                            "Concrete, rock and timber: Poly Haven (polyhaven.com), CC0 1.0"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("waterworks:");
    for (auto& [k, n] : count) std::printf(" %zu %s%s,", n, k.c_str(), n == 1 ? "" : "s");
    if (spillways + intakes) std::printf(" %zu spillways, %zu intake towers,", spillways, intakes);
    std::printf(" %zu left out (on land, or without ground); %zu tiles, %.2f M triangles; %.1fs\n", left, r.tiles, r.triangles / 1e6, timer.seconds());
    for (size_t i = 0; i < works.size(); ++i)
        if (works[i].isDam() && std::isfinite(top[i])) std::printf("waterworks: dam %s %s: %s, %.0f m\n", works[i].id.c_str(), works[i].name.c_str(), body[i].c_str(), double(top[i]));
    return 0;
}

}  // namespace st
