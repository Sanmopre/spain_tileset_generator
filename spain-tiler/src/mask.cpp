#include "mask.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace st {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

MultiPolygon parse(const json& g) {
    MultiPolygon mp;
    auto ring = [](const json& r) {
        std::vector<std::array<double, 2>> out;
        for (auto& p : r) out.push_back({p[0].get<double>(), p[1].get<double>()});
        return out;
    };
    auto poly = [&](const json& rings) {
        Polygon p;
        for (auto& r : rings) p.rings.push_back(ring(r));
        return p;
    };
    if (g.is_null()) return mp;
    if (g["type"] == "Polygon") mp.polys.push_back(poly(g["coordinates"]));
    else if (g["type"] == "MultiPolygon")
        for (auto& c : g["coordinates"]) mp.polys.push_back(poly(c));
    return mp;
}

void append(MultiPolygon& a, const MultiPolygon& b) { a.polys.insert(a.polys.end(), b.polys.begin(), b.polys.end()); }

}  // namespace

MultiPolygon parseGeoJsonGeometry(const json& geometry) { return parse(geometry); }

MultiPolygon readMaskPolygons(const fs::path& in) {
    fs::path p = fs::is_directory(in) ? in / "aoi.geojson" : in;
    std::ifstream f(p);
    if (!f) throw std::runtime_error("cannot read mask polygons from " + p.string());
    const json doc = json::parse(f);
    MultiPolygon all, buffered;
    auto feature = [&](const json& ft) {
        const MultiPolygon g = parse(ft.value("geometry", json()));
        append(all, g);
        if (ft.contains("properties") && ft["properties"].is_object() &&
            ft["properties"].value("role", "") == "buffered")
            append(buffered, g);
    };
    if (doc.value("type", "") == "FeatureCollection")
        for (auto& ft : doc["features"]) feature(ft);
    else if (doc.value("type", "") == "Feature") feature(doc);
    else append(all, parse(doc));
    MultiPolygon out = buffered.polys.empty() ? all : buffered;
    if (out.polys.empty()) throw std::runtime_error("no polygon in " + p.string());
    return out;
}

bool AreaMask::kept(double lon, double lat) const {
    if (!keep.polys.empty() && !keep.contains(lon, lat)) return false;
    for (auto& d : drop)
        if (d.contains(lon, lat)) return false;
    return true;
}

std::vector<MaskSeg> AreaMask::edgesNear(const GeoRect& r) const {
    std::vector<MaskSeg> out;
    const double m = 1e-7 + 1e-6 * std::max(r.width(), r.height());
    auto add = [&](const MultiPolygon& mp) {
        for (auto& p : mp.polys)
            for (auto& ring : p.rings)
                for (size_t i = 0; i + 1 < ring.size(); ++i) {
                    const auto& a = ring[i];
                    const auto& b = ring[i + 1];
                    if (std::max(a[0], b[0]) < r.west - m || std::min(a[0], b[0]) > r.east + m ||
                        std::max(a[1], b[1]) < r.south - m || std::min(a[1], b[1]) > r.north + m)
                        continue;
                    if (a[0] == b[0] && a[1] == b[1]) continue;
                    out.push_back({a[0], a[1], b[0], b[1]});
                }
    };
    add(keep);
    for (auto& d : drop) add(d);
    return out;
}

bool onSegments(const std::vector<MaskSeg>& segs, double x, double y, double tol) {
    for (auto& s : segs) {
        const double dx = s.bx - s.ax, dy = s.by - s.ay;
        const double len2 = dx * dx + dy * dy;
        double t = ((x - s.ax) * dx + (y - s.ay) * dy) / len2;
        t = std::clamp(t, 0.0, 1.0);
        const double ex = s.ax + t * dx - x, ey = s.ay + t * dy - y;
        if (ex * ex + ey * ey <= tol * tol) return true;
    }
    return false;
}

void clipMesh(const AreaMask& mask, const std::vector<MaskSeg>& segs, std::vector<MaskVertex>& vs,
              std::vector<uint32_t>& tris) {
    using Poly = std::vector<MaskVertex>;
    constexpr double kEps = 1e-11;  // degrees (~1 micrometre): a vertex this close to a line lies on it

    std::vector<MaskVertex> outV;
    std::vector<uint32_t> outT;
    std::map<std::pair<double, double>, uint32_t> index;
    auto vid = [&](const MaskVertex& v) {
        auto [it, fresh] = index.try_emplace({v.lon, v.lat}, uint32_t(outV.size()));
        if (fresh) outV.push_back(v);
        return it->second;
    };
    // Point where the line crosses edge p-q; computed from the ordered pair so both triangles that share the edge
    // get bit-identical vertices.
    auto cross = [](MaskVertex p, MaskVertex q, double dp, double dq) {
        if (std::tie(q.lon, q.lat) < std::tie(p.lon, p.lat)) {
            std::swap(p, q);
            std::swap(dp, dq);
        }
        const double t = dp / (dp - dq);
        return MaskVertex{p.lon + t * (q.lon - p.lon), p.lat + t * (q.lat - p.lat), p.h + t * (q.h - p.h)};
    };

    for (size_t ti = 0; ti + 2 < tris.size(); ti += 3) {
        std::vector<Poly> pieces{{vs[tris[ti]], vs[tris[ti + 1]], vs[tris[ti + 2]]}};
        for (const auto& s : segs) {
            const double dx = s.bx - s.ax, dy = s.by - s.ay;
            const double len = std::hypot(dx, dy);
            const double sx0 = std::min(s.ax, s.bx), sx1 = std::max(s.ax, s.bx);
            const double sy0 = std::min(s.ay, s.by), sy1 = std::max(s.ay, s.by);
            std::vector<Poly> next;
            for (auto& pc : pieces) {
                double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
                for (auto& v : pc) {
                    x0 = std::min(x0, v.lon); x1 = std::max(x1, v.lon);
                    y0 = std::min(y0, v.lat); y1 = std::max(y1, v.lat);
                }
                if (sx1 < x0 || sx0 > x1 || sy1 < y0 || sy0 > y1) {  // the segment is nowhere near this piece
                    next.push_back(std::move(pc));
                    continue;
                }
                std::vector<double> d(pc.size());
                bool pos = false, neg = false;
                for (size_t i = 0; i < pc.size(); ++i) {
                    d[i] = (dx * (pc[i].lat - s.ay) - dy * (pc[i].lon - s.ax)) / len;
                    pos |= d[i] > kEps;
                    neg |= d[i] < -kEps;
                }
                if (!(pos && neg)) {
                    next.push_back(std::move(pc));
                    continue;
                }
                Poly left, right;
                for (size_t i = 0; i < pc.size(); ++i) {
                    const size_t j = (i + 1) % pc.size();
                    if (d[i] >= -kEps) left.push_back(pc[i]);
                    if (d[i] <= kEps) right.push_back(pc[i]);
                    if ((d[i] > kEps && d[j] < -kEps) || (d[i] < -kEps && d[j] > kEps)) {
                        const MaskVertex x = cross(pc[i], pc[j], d[i], d[j]);
                        left.push_back(x);
                        right.push_back(x);
                    }
                }
                if (left.size() >= 3) next.push_back(std::move(left));
                if (right.size() >= 3) next.push_back(std::move(right));
            }
            pieces = std::move(next);
        }
        for (auto& pc : pieces) {
            double cx = 0, cy = 0;
            for (auto& v : pc) { cx += v.lon; cy += v.lat; }
            cx /= double(pc.size());
            cy /= double(pc.size());
            if (!mask.kept(cx, cy)) continue;
            const uint32_t a = vid(pc[0]);
            for (size_t i = 1; i + 1 < pc.size(); ++i) {
                const uint32_t b = vid(pc[i]), c = vid(pc[i + 1]);
                // skip slivers with no area
                const double area = (pc[i].lon - pc[0].lon) * (pc[i + 1].lat - pc[0].lat) -
                                    (pc[i + 1].lon - pc[0].lon) * (pc[i].lat - pc[0].lat);
                if (a == b || b == c || a == c || std::abs(area) < 1e-22) continue;
                outT.insert(outT.end(), {a, b, c});
            }
        }
    }
    vs = std::move(outV);
    tris = std::move(outT);
}

}  // namespace st
