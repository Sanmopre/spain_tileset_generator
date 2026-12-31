#include "tracks.hpp"

#include <algorithm>
#include <cmath>

#include "vectors.hpp"

namespace st::tracks {

namespace {
constexpr double kStep = 3.0;     // m between stations
constexpr double kSmooth = 15.0;  // m, half window of the profile smoothing
}  // namespace

bool profile(Profile& w, const std::vector<Pt>& line, bool bridge, DemCache& dem) {
    std::vector<Pt> pts;
    for (size_t i = 0; i < line.size(); ++i) {
        if (!pts.empty()) {
            const Pt q = pts.back();
            const double d = std::hypot(line[i][0] - q[0], line[i][1] - q[1]);
            if (d < 0.05) continue;
            const int k = int(std::ceil(d / kStep));
            for (int j = 1; j < k; ++j) pts.push_back({q[0] + (line[i][0] - q[0]) * j / k, q[1] + (line[i][1] - q[1]) * j / k});
        }
        pts.push_back(line[i]);
    }
    if (pts.size() < 2) return false;
    w.c = pts;
    double s = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i) s += std::hypot(pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1]);
        w.s.push_back(s);
        const Pt a = pts[i > 0 ? i - 1 : 0], b = pts[std::min(i + 1, pts.size() - 1)];
        const double dx = b[0] - a[0], dy = b[1] - a[1], l = std::hypot(dx, dy);
        w.n.push_back(l > 1e-9 ? Pt{-dy / l, dx / l} : Pt{0, 1});
        w.ground.push_back(dem.ell(pts[i][0], pts[i][1]));
        w.drop.push_back(dem.drop(pts[i][0], pts[i][1]));
    }
    // fill gaps in the DEM from the neighbours
    std::vector<double> g = w.ground;
    size_t ok = 0;
    for (double v : g) ok += std::isfinite(v);
    if (ok < 2) return false;
    for (size_t i = 0; i < g.size(); ++i)
        if (!std::isfinite(g[i])) {
            size_t a = i, b = i;
            while (a > 0 && !std::isfinite(g[a])) --a;
            while (b + 1 < g.size() && !std::isfinite(g[b])) ++b;
            g[i] = std::isfinite(g[a]) ? g[a] : g[b];
        }
    w.ground = g;
    const double L = w.s.back();
    if (bridge) {
        for (size_t i = 0; i < g.size(); ++i) w.z.push_back(g.front() + (g.back() - g.front()) * (L > 0 ? w.s[i] / L : 0));
    } else {
        // moving average over +-kSmooth (track beds do not follow every bump)
        for (size_t i = 0; i < g.size(); ++i) {
            double sum = 0, wsum = 0;
            for (size_t j = i; j < g.size() && w.s[j] - w.s[i] <= kSmooth; ++j) { sum += g[j]; wsum += 1; }
            for (size_t j = i; j-- > 0 && w.s[i] - w.s[j] <= kSmooth;) { sum += g[j]; wsum += 1; }
            w.z.push_back(sum / wsum);
        }
    }
    return true;
}

void Heads::add(const Profile& w, double head) {
    for (size_t i = 0; i + 1 < w.c.size(); ++i) {
        const int k = int(segs_.size());
        segs_.push_back({w.c[i], w.c[i + 1], w.z[i] + head, w.z[i + 1] + head, ways_});
        const Pt m{(w.c[i][0] + w.c[i + 1][0]) / 2, (w.c[i][1] + w.c[i + 1][1]) / 2};
        cells_[{int(std::floor(m[0] / kCell)), int(std::floor(m[1] / kCell))}].push_back(k);
    }
    ++ways_;
}

double Heads::at(const Pt& p, double reach) const {
    const int x = int(std::floor(p[0] / kCell)), y = int(std::floor(p[1] / kCell)), r = int(std::ceil((reach + kStep) / kCell));
    std::map<int, Pt> best;  // way -> distance, height
    for (int i = x - r; i <= x + r; ++i)
        for (int j = y - r; j <= y + r; ++j)
            if (const auto it = cells_.find({i, j}); it != cells_.end())
                for (const int k : it->second) {
                    const Seg& q = segs_[size_t(k)];
                    const double dx = q.b[0] - q.a[0], dy = q.b[1] - q.a[1];
                    const double f = std::clamp(((p[0] - q.a[0]) * dx + (p[1] - q.a[1]) * dy) / std::max(dx * dx + dy * dy, 1e-9), 0.0, 1.0);
                    const double d = std::hypot(p[0] - q.a[0] - dx * f, p[1] - q.a[1] - dy * f);
                    if (d > reach) continue;
                    const auto [b, fresh] = best.try_emplace(q.way, Pt{d, 0});
                    if (fresh || d < b->second[0]) b->second = {d, q.za + (q.zb - q.za) * f};
                }
    double sum = 0, weight = 0;
    for (const auto& [way, b] : best) {
        const double w = 1 / std::pow(b[0] * b[0] + 0.01, 2);
        sum += b[1] * w;
        weight += w;
    }
    return weight > 0 ? sum / weight : NAN;
}

Heads Heads::load(const Workspace& ws, DemCache& dem) {
    Heads out;
    const VectorFile db(ws.db());
    db.each("osm_railways", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbLineString || !text(f, "tunnel").empty()) return;
        Profile w;
        if (profile(w, pointsOf(g->toLineString()), !text(f, "bridge").empty(), dem)) out.add(w, text(f, "railway") == "tram" ? kStreet : kFoot + kHead);
    });
    return out;
}

}  // namespace st::tracks
