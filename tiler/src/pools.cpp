// tiler pools: open-air swimming pools (the build step plots: the cadastre's and OSM's) as real basins.
//
// The terrain is cut out over the basin (terrain.cpp, from the level that is shown nearby), so there is water with a tiled
// floor below it that falls from the shallow to the deep end. Around it lie the edge stones and a paved terrace at one level: that
// of the highest ground under it, with walls down to the lowest. Close up come a ladder, sunloungers and parasols.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include <mapbox/earcut.hpp>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "landmarks.hpp"
#include "plots.hpp"

namespace st {
namespace plots {
namespace {

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}
double number(OGRFeature* f, const char* name, double fallback = 0) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsDouble(i) : fallback;
}
Ring ringOf(const OGRLinearRing* r) {
    Ring out;
    for (int i = 0; i + 1 < r->getNumPoints(); ++i) out.push_back({r->getX(i), r->getY(i)});
    return out;
}
std::vector<Polygon> polygonsOf(const OGRGeometry* g) {
    std::vector<Polygon> out;
    auto one = [&](const OGRPolygon* p) {
        if (!p->getExteriorRing()) return;
        Polygon q{ringOf(p->getExteriorRing())};
        for (int i = 0; i < p->getNumInteriorRings(); ++i) q.push_back(ringOf(p->getInteriorRing(i)));
        out.push_back(std::move(q));
    };
    if (!g) return out;
    if (wkbFlatten(g->getGeometryType()) == wkbPolygon) one(g->toPolygon());
    else if (wkbFlatten(g->getGeometryType()) == wkbMultiPolygon)
        for (const OGRPolygon* p : *g->toMultiPolygon()) one(p);
    return out;
}
double areaOf(const Ring& r) {
    double a = 0;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) a += r[j][0] * r[i][1] - r[i][0] * r[j][1];
    return a / 2;
}
GDALDataset* openDb(const Workspace& ws) {
    if (!fs::exists(ws.db())) return nullptr;
    return GDALDataset::FromHandle(GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
}

}  // namespace

Pools Pools::load(const Workspace& ws, DemCache& dem) {
    Pools out;
    GDALDataset* db = openDb(ws);
    if (!db) return out;
    OGRLayer *pools = db->GetLayerByName("pools"), *ground = db->GetLayerByName("pool_ground"), *items = db->GetLayerByName("pool_items");
    if (!pools || !ground) {
        GDALClose(db);
        return out;
    }
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "pools");
    std::map<int, bool> gone;
    for (auto& f : *pools) {
        const auto polys = polygonsOf(f->GetGeometryRef());
        if (polys.empty() || polys[0][0].size() < 3) continue;
        Pool p;
        p.id = text(f.get(), "id"); p.ref = text(f.get(), "ref"); p.access = text(f.get(), "access"); p.source = text(f.get(), "source");
        p.ground = int(number(f.get(), "ground"));
        p.area = number(f.get(), "area_m2"); p.depth0 = number(f.get(), "depth0", 1); p.depth1 = number(f.get(), "depth1", 1.6);
        p.axis = number(f.get(), "axis"); p.tint = number(f.get(), "tint");
        p.basin = polys[0][0];
        if (areaOf(p.basin) < 0) std::reverse(p.basin.begin(), p.basin.end());
        for (const Pt& q : p.basin)
            if (replaced.covers(q)) gone[p.ground] = true;
        out.pools.push_back(std::move(p));
    }
    std::map<int, std::vector<Polygon>> holes;
    for (auto& f : *ground) {
        const int k = int(number(f.get(), "ground"));
        const std::string part = text(f.get(), "part");
        Ground& g = out.grounds[k];
        for (Polygon& p : polygonsOf(f->GetGeometryRef())) {
            for (const Ring& r : p)
                for (size_t i = 0; i < r.size(); ++i) {
                    const Pt &a = r[i], &b = r[(i + 1) % r.size()];
                    const int n = std::max(1, int(std::hypot(b[0] - a[0], b[1] - a[1]) / 1.5));
                    for (int j = 0; j < n; ++j) {
                        const double z = dem.ell(a[0] + (b[0] - a[0]) * j / n, a[1] + (b[1] - a[1]) * j / n);
                        if (!std::isfinite(z)) gone[k] = true;
                        else g.level = std::max(g.level, z), g.lowest = std::min(g.lowest, z);
                    }
                }
            (part == "hole" ? holes[k] : part == "coping" ? g.coping : g.terrace).push_back(std::move(p));
        }
    }
    if (items)
        for (auto& f : *items) {
            const OGRGeometry* g = f->GetGeometryRef();
            if (!g || wkbFlatten(g->getGeometryType()) != wkbPoint) continue;
            PoolItem it{text(f.get(), "kind"), text(f.get(), "pool"), int(number(f.get(), "ground")), number(f.get(), "heading"),
                        {g->toPoint()->getX(), g->toPoint()->getY()}};
            if (!gone.contains(it.ground)) out.items.push_back(std::move(it));
        }
    GDALClose(db);
    std::erase_if(out.pools, [&](const Pool& p) { return gone.contains(p.ground) || !out.grounds.contains(p.ground); });
    for (auto& [k, no] : gone) out.grounds.erase(k), holes.erase(k);
    for (auto& [k, g] : out.grounds) g.level += 0.10;  // (the terrain may rise a little above its samples)
    for (auto& [k, list] : holes) out.holes.insert(out.holes.end(), list.begin(), list.end());
    return out;
}

// --- KeepOut ---------------------------------------------------------------------------------------------------------------
void KeepOut::put(int what, double x0, double y0, double x1, double y1) {
    for (int i = int(std::floor(x0 / kCell)); i <= int(std::floor(x1 / kCell)); ++i)
        for (int j = int(std::floor(y0 / kCell)); j <= int(std::floor(y1 / kCell)); ++j) cells_[{i, j}].push_back(what);
}
void KeepOut::add(const Ring& ring) {
    if (ring.size() < 3) return;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const Pt& p : ring) x0 = std::min(x0, p[0]), y0 = std::min(y0, p[1]), x1 = std::max(x1, p[0]), y1 = std::max(y1, p[1]);
    rings_.push_back(ring);
    put(int(rings_.size()) - 1, x0, y0, x1, y1);
}
void KeepOut::add(const Pt& a, const Pt& b, double r) {
    segs_.push_back({a, b, r});
    put(-int(segs_.size()), std::min(a[0], b[0]) - r, std::min(a[1], b[1]) - r, std::max(a[0], b[0]) + r, std::max(a[1], b[1]) + r);
}
bool KeepOut::covers(const Pt& p) const {
    const auto it = cells_.find({int(std::floor(p[0] / kCell)), int(std::floor(p[1] / kCell))});
    if (it == cells_.end()) return false;
    for (const int what : it->second) {
        if (what < 0) {
            const Seg& s = segs_[size_t(-1 - what)];
            const double dx = s.b[0] - s.a[0], dy = s.b[1] - s.a[1], l = dx * dx + dy * dy;
            const double t = l > 0 ? std::clamp(((p[0] - s.a[0]) * dx + (p[1] - s.a[1]) * dy) / l, 0.0, 1.0) : 0;
            if (std::hypot(p[0] - s.a[0] - t * dx, p[1] - s.a[1] - t * dy) < s.r) return true;
        } else {
            const Ring& r = rings_[size_t(what)];
            bool in = false;
            for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
                if ((r[i][1] > p[1]) != (r[j][1] > p[1]) && p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0]) in = !in;
            if (in) return true;
        }
    }
    return false;
}
KeepOut KeepOut::load(const Workspace& ws, double margin) {
    KeepOut out;
    GDALDataset* db = openDb(ws);
    if (!db) return out;
    if (OGRLayer* l = db->GetLayerByName("pool_ground"))
        for (auto& f : *l)
            for (const Polygon& p : polygonsOf(f->GetGeometryRef())) {
                out.add(p[0]);  // (the basin inside a ring of edge stones too)
                for (size_t i = 0; i < p[0].size(); ++i) out.add(p[0][i], p[0][(i + 1) % p[0].size()], margin);
            }
    if (OGRLayer* l = db->GetLayerByName("plot_borders"))
        for (auto& f : *l) {
            const OGRGeometry* g = f->GetGeometryRef();
            if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString) continue;
            const OGRLineString* s = g->toLineString();
            for (int i = 0; i + 1 < s->getNumPoints(); ++i) out.add({s->getX(i), s->getY(i)}, {s->getX(i + 1), s->getY(i + 1)}, margin);
        }
    GDALClose(db);
    return out;
}

void flat(obj::Mesh& m, const std::string& material, const Polygon& p, double z, const obj::Rgb& c) {
    obj::Part& part = m.part(material);
    std::vector<Ring> local = p;  // (small numbers for earcut)
    const Pt o = p[0][0];
    std::vector<uint32_t> at;
    for (Ring& r : local)
        for (Pt& q : r) {
            at.push_back(m.vert(part, {q[0], q[1], z}, {0, 0, 1}, c));
            q = {q[0] - o[0], q[1] - o[1]};
        }
    std::vector<Pt> all;
    for (const Ring& r : local) all.insert(all.end(), r.begin(), r.end());
    const auto idx = mapbox::earcut<uint32_t>(local);
    for (size_t i = 0; i + 2 < idx.size(); i += 3) {
        const Pt &a = all[idx[i]], &b = all[idx[i + 1]], &d = all[idx[i + 2]];
        const bool ccw = (b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0]) > 0;
        part.idx.insert(part.idx.end(), {at[idx[i]], at[idx[i + (ccw ? 1 : 2)]], at[idx[i + (ccw ? 2 : 1)]]});
    }
}

std::map<std::string, obj::Texture> textures(const fs::path& dir, const std::vector<std::string>& materials) {
    std::map<std::string, obj::Texture> out;
    if (dir.empty() || !fs::exists(dir / "plots" / "plots.json")) return out;
    const json made = readJsonFile(dir / "plots" / "plots.json").at("materials");
    for (const std::string& id : materials) {
        if (!made.contains(id)) continue;
        const json& t = made.at(id);
        auto file = [&](const char* k) { const std::string f = t.at(k); return f.empty() ? f : "plots/" + f; };
        out[id] = {file("file"), file("normal_file"), t.at("size_m"), t.at("roughness")};
    }
    return out;
}

namespace {

using obj::Mesh;
using obj::Rgb;
using obj::V3;

Rgb mix(const Rgb& a, const Rgb& b, float t) { return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t}; }

// Vertical faces along a closed ring, seen from its inside (`inward`) or its outside; the picture runs along the ring.
void band(Mesh& m, const std::string& mat, const Ring& r, const std::function<double(const Pt&)>& lo, double hi, bool inward,
          const std::function<Rgb(const Pt&)>& colourLow, const Rgb& colourHigh) {
    obj::Part& p = m.part(mat);
    const bool ccw = areaOf(r) > 0;
    double s = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt &a = r[i], &b = r[(i + 1) % r.size()];
        const double d = std::hypot(b[0] - a[0], b[1] - a[1]);
        if (d < 1e-6) continue;
        const double side = (inward == ccw) ? 1 : -1;  // (left of the direction is the inside of a counter-clockwise ring)
        const V3 n = {-(b[1] - a[1]) / d * side, (b[0] - a[0]) / d * side, 0};
        const uint32_t i0 = m.vert(p, {a[0], a[1], lo(a)}, n, colourLow(a), {s, -lo(a)}), i1 = m.vert(p, {b[0], b[1], lo(b)}, n, colourLow(b), {s + d, -lo(b)}),
                       i2 = m.vert(p, {b[0], b[1], hi}, n, colourHigh, {s + d, -hi}), i3 = m.vert(p, {a[0], a[1], hi}, n, colourHigh, {s, -hi});
        if (side < 0) p.idx.insert(p.idx.end(), {i0, i1, i2, i0, i2, i3});
        else p.idx.insert(p.idx.end(), {i0, i2, i1, i0, i3, i2});
        s += d;
    }
}

// Tiles: light blue, white, or the grey green of stone.
std::pair<Rgb, Rgb> tiles(double r) {  // shallow, deep
    if (r < 0.60) return {{0.42f, 0.80f, 0.95f}, {0.20f, 0.58f, 0.85f}};
    if (r < 0.80) return {{0.92f, 0.97f, 1.00f}, {0.55f, 0.82f, 0.95f}};
    return {{0.45f, 0.66f, 0.62f}, {0.22f, 0.45f, 0.45f}};
}
const Rgb kRender{0.93f, 0.90f, 0.84f};  // walls below a terrace on a slope
const Rgb kCoping{0.80f, 0.76f, 0.68f};
constexpr double kBelow = 0.12;  // the water below the edge stones
constexpr double kLip = 0.04;    // the edge stones above the terrace

Rgb paving(const Pool& p) {
    static const Rgb looks[] = {{0.95f, 0.86f, 0.72f}, {0.90f, 0.72f, 0.58f}, {0.86f, 0.86f, 0.84f}, {0.98f, 0.92f, 0.82f}};
    return looks[int(p.tint * 97) % 4];
}

void emitPool(const Pool& p, const Ground& g, Mesh& m) {
    const double top = g.level + kLip, a = p.axis * 3.14159265358979 / 180;
    double lo = 1e300, hi = -1e300;
    auto along = [&](const Pt& q) { return (q[0] - p.basin[0][0]) * std::cos(a) + (q[1] - p.basin[0][1]) * std::sin(a); };
    for (const Pt& q : p.basin) lo = std::min(lo, along(q)), hi = std::max(hi, along(q));
    const auto [shallow, deep] = tiles(p.tint);
    auto t = [&](const Pt& q) { return (along(q) - lo) / std::max(hi - lo, 0.1); };
    auto floor = [&](const Pt& q) { return top - kBelow - (p.depth0 + (p.depth1 - p.depth0) * t(q)); };
    auto tone = [&](const Pt& q) { return mix(shallow, deep, float(t(q) * std::min(1.0, p.depth1 / 1.6))); };
    // floor
    obj::Part& part = m.part("porcelain");
    const size_t first = part.pos.size();
    flat(m, "porcelain", {p.basin}, 0, shallow);
    const double slope = (p.depth1 - p.depth0) / std::max(hi - lo, 0.1);
    const V3 n = obj::unit({slope * std::cos(a), slope * std::sin(a), 1});
    for (size_t i = first; i < part.pos.size(); ++i) {
        const Pt q{part.pos[i][0], part.pos[i][1]};
        part.pos[i][2] = floor(q); part.nrm[i] = n; part.col[i] = tone(q);
    }
    band(m, "porcelain", p.basin, floor, top, true, tone, shallow);
    flat(m, "water", {p.basin}, top - kBelow, {1, 1, 1});
}

void emitGround(const Pool& p, const Ground& g, Mesh& m) {
    const Rgb pave = paving(p);
    const double foot = g.lowest - 0.5;
    auto down = [&](const Pt&) { return foot; };
    for (const Polygon& q : g.terrace) {
        flat(m, "stone_paving", q, g.level, pave);
        for (const Ring& r : q) band(m, "plaster", r, down, g.level, &r != &q[0], [&](const Pt&) { return kRender; }, kRender);
    }
    for (const Polygon& q : g.coping) {
        flat(m, "concrete", q, g.level + kLip, kCoping);
        band(m, "concrete", q[0], [&](const Pt&) { return g.level - 0.05; }, g.level + kLip, false, [&](const Pt&) { return kCoping; }, kCoping);
        band(m, "plaster", q[0], down, g.level - 0.05, false, [&](const Pt&) { return kRender; }, kRender);
    }
}

void emitItem(const PoolItem& it, const Pool& p, const Ground& g, Mesh& m) {
    const double h = it.heading * 3.14159265358979 / 180, z = g.level;
    const Pt f{std::cos(h), std::sin(h)}, o{f[1], -f[0]};  // along the edge, away from the water
    auto at = [&](double u, double v, double w) { return V3{it.p[0] + f[0] * u + o[0] * v, it.p[1] + f[1] * u + o[1] * v, z + w}; };
    if (it.kind == "ladder") {
        const Rgb steel{0.78f, 0.80f, 0.82f};
        for (const double u : {-0.25, 0.25})
            m.tube("steel", {at(u, -0.10, -1.15), at(u, -0.10, 0.45), at(u, -0.03, 0.70), at(u, 0.14, 0.82), at(u, 0.36, 0.78), at(u, 0.46, 0.60), at(u, 0.48, 0.0)}, 0.021, steel, 8);
        for (const double w : {-0.35, -0.65, -0.95}) m.box("plastic", at(0, -0.13, w), f, 0.25, 0.04, 0.03, {0.9f, 0.9f, 0.9f}, true);
        return;
    }
    if (it.kind == "lounger") {
        static const Rgb cloths[] = {{0.92f, 0.92f, 0.90f}, {0.10f, 0.30f, 0.55f}, {0.75f, 0.66f, 0.50f}, {0.15f, 0.45f, 0.42f}};
        const Rgb cloth = cloths[int(p.tint * 61) % 4], frame{0.88f, 0.88f, 0.86f};
        for (const double u : {-0.85, 0.35})
            for (const double v : {-0.27, 0.27}) m.beam("plastic", at(u, v, 0), at(u, v, 0.30), 0.02, 0.02, frame);
        for (const double v : {-0.30, 0.30}) m.beam("plastic", at(-0.95, v, 0.30), at(0.40, v, 0.30), 0.022, 0.022, frame);
        m.box("clothing", at(-0.28, 0, 0.31), f, 0.66, 0.28, 0.06, cloth, true);
        // the back, raised
        const V3 a0 = at(0.38, -0.28, 0.33), a1 = at(0.38, 0.28, 0.33), b0 = at(0.92, -0.28, 0.70), b1 = at(0.92, 0.28, 0.70);
        m.quad("clothing", a1, a0, b0, b1, cloth);
        m.quad("plastic", a0, a1, b1, b0, frame);
        for (const double v : {-0.30, 0.30}) m.beam("plastic", at(0.38, v, 0.30), at(0.95, v, 0.69), 0.022, 0.022, frame);
        for (const double v : {-0.27, 0.27}) m.beam("plastic", at(0.75, v, 0), at(0.75, v, 0.55), 0.018, 0.018, frame);
        return;
    }
    if (it.kind == "parasol") {
        static const Rgb cloths[] = {{0.93f, 0.90f, 0.82f}, {0.14f, 0.35f, 0.55f}, {0.85f, 0.78f, 0.62f}, {0.62f, 0.20f, 0.16f}};
        const Rgb c = cloths[int(p.tint * 61) % 4];
        m.column("concrete", at(0, 0, 0), at(0, 0, 0.08), 0.13, 0.12, {0.6f, 0.6f, 0.58f}, 12);
        m.column("wood", at(0, 0, 0.05), at(0, 0, 2.62), 0.022, 0.022, {0.55f, 0.40f, 0.26f}, 8);
        constexpr int n = 8;
        for (int i = 0; i < n; ++i) {
            const double a = i * 6.2831853 / n, b = (i + 1) * 6.2831853 / n;
            const V3 tip = at(0, 0, 2.60), p0 = at(1.2 * std::cos(a), 1.2 * std::sin(a), 2.18), p1 = at(1.2 * std::cos(b), 1.2 * std::sin(b), 2.18);
            const V3 q0 = obj::add(p0, {0, 0, -0.14}), q1 = obj::add(p1, {0, 0, -0.14});
            m.tri("clothing", tip, p1, p0, c); m.tri("clothing", tip, p0, p1, c);      // (at() is mirrored: both sides anyway)
            m.quad("clothing", p0, p1, q1, q0, c); m.quad("clothing", p1, p0, q0, q1, c);
        }
    }
}

}  // namespace
}  // namespace plots

int runPools(const PlotsOptions& o) {
    using namespace plots;
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    Sampler sampler(ws);
    DemCache dem(sampler);
    const Pools all = Pools::load(ws, dem);
    if (all.pools.empty()) {
        fs::remove_all(fs::absolute(o.out) / "pools");
        std::printf("pools: none in the workspace (build step plots), layer not written\n");
        return 0;
    }
    std::map<std::string, int> byId;
    std::map<int, int> firstOf;  // the pool that brings the terrace
    for (int i = 0; i < int(all.pools.size()); ++i) {
        byId[all.pools[i].id] = i;
        firstOf.try_emplace(all.pools[i].ground, i);
    }
    std::vector<std::vector<const PoolItem*>> items(all.pools.size());
    for (const PoolItem& it : all.items)
        if (auto k = byId.find(it.pool); k != byId.end()) items[k->second].push_back(&it);

    obj::LayerSpec spec;
    spec.layer = "pools";
    spec.schemaId = "pools";
    spec.className = "pool";
    spec.label = "pool";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.detailError = o.detailError;
    spec.threads = o.threads;
    spec.items = all.pools.size();
    spec.textureDir = o.textures;
    spec.textures = textures(o.textures, {"porcelain", "water", "plaster"});
    if (!spec.textures.empty()) spec.textures["stone_paving"] = {"roads/sidewalk.jpg", "roads/sidewalk_n.jpg", 6.0, 0.85};
    spec.anchor = [&](size_t i) { return all.pools[i].basin[0]; };
    spec.featureOf = [](size_t i) { return int(i); };
    spec.emit = [&](size_t i, obj::Mesh& m) {
        const Pool& p = all.pools[i];
        const Ground& g = all.grounds.at(p.ground);
        emitPool(p, g, m);
        if (firstOf[p.ground] == int(i)) emitGround(p, g, m);
    };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) {
        for (const PoolItem* it : items[i]) emitItem(*it, all.pools[i], all.grounds.at(it->ground), m);
    };
    spec.classProps = {{"id", {{"type", "STRING"}, {"description", "cat:<id in the cadastre> or the OSM id"}}},
                       {"source", {{"type", "STRING"}, {"description", "cadastre or osm"}}},
                       {"plot", {{"type", "STRING"}, {"description", "cadastral reference of the plot"}}},
                       {"access", {{"type", "STRING"}, {"description", "OSM access=*"}}},
                       {"area", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m2 of water"}}},
                       {"depth", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m at the deep end, estimated"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, sources, refs, access;
        std::vector<float> areas, deep;
        for (int r : rows) {
            const Pool& p = all.pools[size_t(r)];
            ids.push_back(p.id); sources.push_back(p.source); refs.push_back(p.ref); access.push_back(p.access);
            areas.push_back(float(p.area)); deep.push_back(float(p.depth1));
        }
        json c = {{"id", g.stringColumn(ids)}, {"source", g.stringColumn(sources)}, {"area", g.floatColumn(areas)}, {"depth", g.floatColumn(deep)}};
        if (obj::anyText(refs)) c["plot"] = g.stringColumn(refs);
        if (obj::anyText(access)) c["access"] = g.stringColumn(access);
        return c;
    };
    spec.extras = {{"pools", all.pools.size()}, {"credits", json::array({"Pools: the cadastre and OpenStreetMap contributors, ODbL; depths, tiles and terraces procedural"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("pools: %zu pools on %zu terraces, %zu tiles, %.2f M triangles; %.1fs\n", all.pools.size(), all.grounds.size(), r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
