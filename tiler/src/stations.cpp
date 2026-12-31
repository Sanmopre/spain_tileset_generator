// tiler stations: railway stations and what stands on sidings.
//
// Input: station_objects, station_areas and station_lines (the build step stations says what stands where) and the heights of the
// tracks (tracks.hpp). A platform is a paved slab beside its tracks: it follows the heads of their rails, not the ground, with a wall
// under its edge, a coping, a white line and a strip of yellow studs; where no track is, a railing. On it stand models of the library
// assets/transport: roofs, shelters, benches, screens; signs with the name of the station are lettered here. Trains stand on two
// bogies, so that they lean with a sloping track. Signals show red; roofs and lamps have glowing panels.
//
// Tiles: platforms cut into squares of 12 m, models one by one, each in the content tile of its place; a property-table row per platform and thing.
#include <cmath>
#include <cstdio>

#include "commands.hpp"
#include "fences.hpp"
#include "landmarks.hpp"
#include "lettering.hpp"
#include "objmesh.hpp"
#include "plots.hpp"
#include "street_lighting.hpp"
#include "tracks.hpp"
#include "vectors.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;

constexpr double kSquare = 12.0;   // m, pieces of a platform
constexpr double kDeep = 1.75;     // how far the wall under an edge goes down: into the ballast
const std::string kPaving = "concrete#platform", kStuds = "concrete#studs", kLine = "road_paint";
const Rgb kPavingTone{0.70f, 0.69f, 0.67f}, kCoping{0.80f, 0.79f, 0.76f}, kWall{0.52f, 0.51f, 0.49f}, kYellow{0.80f, 0.56f, 0.06f}, kWhite{0.85f, 0.85f, 0.83f},
    kGrey{0.14f, 0.16f, 0.18f}, kSteel{0.45f, 0.47f, 0.48f};

struct Object {
    std::string kind, base, words;
    Pt p{}, front{}, a{}, b{};
    double wide = 1, tall = 1, z = 0, za = 0, zb = 0;
    bool estimated = true;
};
struct Area {
    std::string osmId, name;
    double height = 0.68;
    bool estimated = false;
    std::vector<Ring2> rings;
};

Pt frontOf(double heading) { const double h = heading * M_PI / 180; return {std::sin(h), std::cos(h)}; }

bool inside(const Area& a, const Pt& p) {
    bool in = false;
    for (const Ring2& r : a.rings)
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
            if ((r[i][1] > p[1]) != (r[j][1] > p[1]) && p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0]) in = !in;
    return in;
}

// The part of a convex outline where axis `k` is on the side `sign` of `at`.
std::vector<Pt> half(const std::vector<Pt>& in, int k, double at, double sign) {
    std::vector<Pt> out;
    for (size_t i = 0; i < in.size(); ++i) {
        const Pt &a = in[i], &b = in[(i + 1) % in.size()];
        const double da = (a[k] - at) * sign, db = (b[k] - at) * sign;
        if (da >= 0) out.push_back(a);
        if ((da > 0 && db < 0) || (da < 0 && db > 0)) {
            const double t = da / (da - db);
            Pt q{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
            q[k] = at;
            out.push_back(q);
        }
    }
    return out;
}

// The top of a platform inside one square, its corners at the height that `top` gives. Its triangles are cut into fine cells, so
// that it can follow a curved or sloping track. (OGR's Intersection() needs GEOS, not built in.)
template <typename Top>
void pave(obj::Mesh& m, const Area& a, double x0, double y0, Top&& top) {
    constexpr double kFine = kSquare / 4;
    obj::Mesh flat;
    plots::flat(flat, kPaving, a.rings, 0, kPavingTone);
    const obj::Part& f = flat.part(kPaving);
    obj::Part& o = m.part(kPaving);
    for (size_t t = 0; t + 2 < f.idx.size(); t += 3) {
        std::vector<Pt> whole;
        for (size_t k = 0; k < 3; ++k) whole.push_back({f.pos[f.idx[t + k]][0], f.pos[f.idx[t + k]][1]});
        for (int i = 0; i < 4; ++i) {
            const std::vector<Pt> strip = half(half(whole, 0, x0 + i * kFine, 1), 0, x0 + (i + 1) * kFine, -1);
            if (strip.size() < 3) continue;
            for (int j = 0; j < 4; ++j) {
                const std::vector<Pt> cell = half(half(strip, 1, y0 + j * kFine, 1), 1, y0 + (j + 1) * kFine, -1);
                if (cell.size() < 3) continue;
                const uint32_t base = uint32_t(o.pos.size());
                for (const Pt& q : cell) m.vert(o, {q[0], q[1], top(q)}, {0, 0, 1}, kPavingTone);
                for (uint32_t k = 1; k + 1 < cell.size(); ++k) o.idx.insert(o.idx.end(), {base, base + k, base + k + 1});
            }
        }
    }
}

// The edge of a platform towards a track, the platform on its left.
void edge(obj::Mesh& m, const fences::Path& p, bool tram, bool close) {
    const double lip = tram ? 0.0 : 0.05;
    fences::sweep(m, "concrete", p, {{0.55, 0.012}, {-lip, 0.012}, {-lip, -0.14}}, kCoping, false);
    fences::sweep(m, "concrete", p, {{-lip, -0.14}, {0.08, -0.16}, {0.10, -kDeep}}, kWall, false);
    fences::sweep(m, kLine, p, {{0.20, 0.016}, {0.10, 0.016}}, kWhite, false);
    if (tram) return;
    fences::sweep(m, kStuds, p, {{0.96, 0.0}, {0.96, 0.016}, {0.55, 0.016}, {0.55, 0.0}}, kYellow, false);
    if (!close) return;
    for (int i = 0; i < 6; ++i) {  // its ribs
        const double x = 0.585 + i * 0.066;
        fences::sweep(m, kStuds, p, {{x + 0.022, 0.015}, {x + 0.014, 0.022}, {x - 0.014, 0.022}, {x - 0.022, 0.015}}, {0.88f, 0.63f, 0.08f}, false);
    }
}

// Where a platform has no track: its wall and, where one could fall, a railing.
void back(obj::Mesh& m, const fences::Path& p, bool fence, bool close) {
    fences::sweep(m, "concrete", p, {{0.30, 0.010}, {0.0, 0.010}, {0.0, -kDeep - 0.6}}, kWall, false);
    if (!fence) return;
    const double L = p.s.back() - p.s.front();
    if (L < 1.2) return;
    for (const double h : close ? std::vector<double>{0.35, 0.70, 1.05} : std::vector<double>{0.55, 1.05}) {
        std::vector<V3> line;
        for (size_t i = 0; i < p.c.size(); ++i) line.push_back({p.c[i][0] + p.n[i][0] * 0.14, p.c[i][1] + p.n[i][1] * 0.14, p.z[i] + h});
        m.tube("painted_metal", line, h > 1 ? 0.026 : 0.018, kGrey, close ? 8 : 4);
    }
    const int n = std::max(1, int(std::round(L / 1.8)));
    for (int i = 0; i <= n; ++i) {
        const double s = p.s.front() + 0.06 + (L - 0.12) * i / n;
        const fences::Path q = fences::cut(p, s, p.s.back() + 0.01);
        const V3 f{q.c[0][0] + q.n[0][0] * 0.14, q.c[0][1] + q.n[0][1] * 0.14, q.z[0]};
        m.beam("painted_metal", f, {f[0], f[1], f[2] + 1.05}, 0.022, 0.022, kGrey);
    }
}

// The name of the station on two posts, or a number on one: read from both sides.
void nameSign(obj::Mesh& m, const lettering::Letters& letters, const Object& o) {
    lettering::Board b;
    b.cap = 0.21;
    b.w = std::clamp(letters.width(o.words, b.cap) + 0.42, 1.5, 3.0);
    b.h = 0.44;
    b.z = 2.35;
    b.colour = "station";
    b.lines = {o.words};
    const Pt right{-o.front[1], o.front[0]};
    const V3 foot{o.p[0], o.p[1], o.z};
    for (const double side : {-1.0, 1.0}) {
        const V3 q{foot[0] + right[0] * side * (b.w / 2 - 0.18), foot[1] + right[1] * side * (b.w / 2 - 0.18), foot[2]};
        m.column("painted_metal", q, {q[0], q[1], q[2] + 2.86}, 0.038, 0.038, kGrey, 12);
        const Pt f{o.front[0] * side, o.front[1] * side};
        letters.draw(m, {foot[0] + f[0] * 0.06, foot[1] + f[1] * 0.06, foot[2]}, f, b, false);
    }
}
void kmPost(obj::Mesh& m, const lettering::Letters& letters, const Object& o) {
    const V3 foot{o.p[0], o.p[1], o.z};
    for (const double side : {-1.0, 1.0}) {
        const Pt f{o.front[0] * side, o.front[1] * side};
        letters.draw(m, {foot[0] + f[0] * 0.075, foot[1] + f[1] * 0.075, foot[2]}, f, {0, 1.02, 0.42, 0.42, 0.19, "white", {o.words}}, false);
    }
}

void place(obj::Mesh& m, const Object& o) {
    if (o.kind.starts_with("train_")) {  // on its bogies: b behind, a in front (or the other way round, when the car is turned)
        const V3 along = obj::unit({o.a[0] - o.b[0], o.a[1] - o.b[1], o.za - o.zb});
        const double turned = along[0] * o.front[0] + along[1] * o.front[1] < 0 ? -1 : 1, l = std::hypot(along[0], along[1]);
        const double f = std::hypot(o.p[0] - o.b[0], o.p[1] - o.b[1]) / std::max(std::hypot(o.a[0] - o.b[0], o.a[1] - o.b[1]), 1e-6);
        m.modelAlong(o.kind, {o.p[0], o.p[1], o.zb + (o.za - o.zb) * f}, {-along[0] * along[2] / l, -along[1] * along[2] / l, l}, obj::mul(along, turned));
        return;
    }
    const V3 foot{o.p[0], o.p[1], o.z};
    const float w = float(o.wide), l = float(o.tall);
    if (o.kind == "canopy_side") m.model(o.kind, foot, o.front, {l, 1, w});
    else m.model(o.kind, foot, o.front, {w, 1, l});
}

}  // namespace

int runStations(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const VectorFile db(ws.db());
    std::vector<Object> objects;
    std::vector<Area> areas;
    db.each("station_objects", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
        Object q;
        q.kind = text(f, "kind"); q.base = text(f, "base"); q.words = text(f, "text");
        q.p = {g->toPoint()->getX(), g->toPoint()->getY()};
        q.front = frontOf(number(f, "heading", 0));
        q.wide = number(f, "wide", 1); q.tall = number(f, "long", 1);
        q.a = {number(f, "ax"), number(f, "ay")}; q.b = {number(f, "bx"), number(f, "by")};
        q.estimated = number(f, "estimated", 1) > 0;
        objects.push_back(q);
    });
    db.each("station_areas", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (text(f, "kind") != "platform") return;
        eachPolygon(g, [&](const OGRPolygon* p) { areas.push_back({text(f, "osm_id"), text(f, "name"), number(f, "height", 0.68), number(f, "estimated", 0) > 0, ringsOf(p)}); });
    });
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "stations");  // (detailed districts)
    std::erase_if(objects, [&](const Object& q) { return replaced.covers(q.p); });
    std::erase_if(areas, [&](const Area& a) { return a.rings.empty() || replaced.covers(a.rings[0][0]); });
    if (objects.empty() && areas.empty()) {
        fs::remove_all(fs::absolute(o.out) / "stations");
        std::printf("stations: no platforms, signals or parked trains in the workspace, layer not written\n");
        return 0;
    }
    Sampler sampler(ws);
    DemCache dem(sampler);
    const tracks::Heads heads = tracks::Heads::load(ws, dem);
    auto top = [&](const Area& a, const Pt& p) { const double z = heads.at(p, 40); return (std::isfinite(z) ? z : dem.ell(p[0], p[1]) + 0.6) + a.height; };
    std::erase_if(objects, [&](Object& q) {
        q.z = dem.ell(q.p[0], q.p[1]);
        if (q.base == "rail") {
            if (const double z = heads.at(q.p, 6); std::isfinite(z)) q.z = z;
        } else if (q.base == "platform") {
            for (const Area& a : areas)
                if (inside(a, q.p)) { q.z = top(a, q.p) + 0.005; break; }
        }
        if (q.kind.starts_with("train_")) {
            q.za = heads.at(q.a, 6);
            q.zb = heads.at(q.b, 6);
            return !std::isfinite(q.za) || !std::isfinite(q.zb);
        }
        return !std::isfinite(q.z);
    });

    // The edges of the platforms: towards a track (station_lines) and the rest of their outlines.
    struct Edge { fences::Path path; int row; bool track, tram, fence; };
    std::vector<Edge> edges;
    struct Line { std::vector<Pt> p; bool tram; };
    std::vector<Line> lines;
    db.each("station_lines", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) == wkbLineString && !replaced.covers({g->toLineString()->getX(0), g->toLineString()->getY(0)}))
            lines.push_back({pointsOf(g->toLineString()), number(f, "tram", 0) > 0});
    });
    auto distance = [](const Pt& p, const std::vector<Pt>& l) {
        double best = 1e300;
        for (size_t i = 0; i + 1 < l.size(); ++i) {
            const double dx = l[i + 1][0] - l[i][0], dy = l[i + 1][1] - l[i][1], f = std::clamp(((p[0] - l[i][0]) * dx + (p[1] - l[i][1]) * dy) / std::max(dx * dx + dy * dy, 1e-9), 0.0, 1.0);
            best = std::min(best, std::hypot(p[0] - l[i][0] - dx * f, p[1] - l[i][1] - dy * f));
        }
        return best;
    };
    auto fine = [](const std::vector<Pt>& l, double step) {
        std::vector<Pt> out{l[0]};
        for (size_t i = 1; i < l.size(); ++i) {
            const double d = std::hypot(l[i][0] - l[i - 1][0], l[i][1] - l[i - 1][1]);
            const int k = std::max(1, int(std::ceil(d / step)));
            if (d > 1e-3) for (int j = 1; j <= k; ++j) out.push_back({l[i - 1][0] + (l[i][0] - l[i - 1][0]) * j / k, l[i - 1][1] + (l[i][1] - l[i - 1][1]) * j / k});
        }
        return out;
    };
    plots::KeepOut houses;
    db.each("osm_buildings", [&](const OGRFeature*, const OGRGeometry* g) { eachPolygon(g, [&](const OGRPolygon* p) { if (const auto r = ringsOf(p); !r.empty()) houses.add(r[0]); }); });
    for (size_t k = 0; k < areas.size(); ++k) {
        const Area& a = areas[k];
        auto heightsOf = [&](const std::vector<Pt>& l) { std::vector<double> z; for (const Pt& q : l) z.push_back(top(a, q)); return z; };
        std::vector<const Line*> mine;
        for (const Line& l : lines) {
            const Pt m = l.p[l.p.size() / 2];
            double d = 1e300;
            for (const Ring2& r : a.rings) { std::vector<Pt> c(r.begin(), r.end()); c.push_back(c[0]); d = std::min(d, distance(m, c)); }
            if (d > 0.05) continue;
            mine.push_back(&l);
            const std::vector<Pt> c = fine(l.p, 3);
            if (c.size() > 1) edges.push_back({fences::path(c, heightsOf(c)), int(k), true, l.tram, false});
        }
        for (const Ring2& r : a.rings) {
            double area = 0;
            for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) area += r[j][0] * r[i][1] - r[i][0] * r[j][1];
            std::vector<Pt> ring(r.begin(), r.end());
            if (area < 0 && &r == &a.rings[0]) std::reverse(ring.begin(), ring.end());  // the platform on its left
            ring.push_back(ring[0]);
            const std::vector<Pt> c = fine(ring, 2);
            std::vector<Pt> run;
            bool fence = false;
            auto flush = [&] {
                if (run.size() > 1) edges.push_back({fences::path(run, heightsOf(run)), int(k), false, false, fence});
                run.clear();
            };
            for (size_t i = 0; i + 1 < c.size(); ++i) {
                const Pt m{(c[i][0] + c[i + 1][0]) / 2, (c[i][1] + c[i + 1][1]) / 2};
                if (std::any_of(mine.begin(), mine.end(), [&](const Line* l) { return distance(m, l->p) < 0.06; })) { flush(); continue; }
                const double len = std::max(1e-9, std::hypot(c[i + 1][0] - c[i][0], c[i + 1][1] - c[i][1]));
                const Pt out{(c[i + 1][1] - c[i][1]) / len, -(c[i + 1][0] - c[i][0]) / len}, by{m[0] + out[0], m[1] + out[1]};
                const double drop = top(a, m) - dem.ell(by[0], by[1]);
                const bool needed = drop > 0.45 && !houses.covers(by);
                if (run.empty()) run = {c[i]}, fence = needed;
                else if (needed != fence) { flush(); run = {c[i]}; fence = needed; }
                run.push_back(c[i + 1]);
            }
            flush();
        }
    }

    struct Item { int row; Pt anchor; std::function<void(obj::Mesh&, bool close)> make; bool both; };  // both: the close mesh has it, too
    std::vector<Item> items;
    struct Row { std::string osmId, kind, name; bool estimated; };
    std::vector<Row> rows;
    std::map<std::string, size_t> count;
    const lettering::Letters letters = lettering::Letters::load(o.textures);
    for (const Area& a : areas) {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const Pt& q : a.rings[0]) x0 = std::min(x0, q[0]), y0 = std::min(y0, q[1]), x1 = std::max(x1, q[0]), y1 = std::max(y1, q[1]);
        for (double x = std::floor(x0 / kSquare) * kSquare; x < x1; x += kSquare)
            for (double y = std::floor(y0 / kSquare) * kSquare; y < y1; y += kSquare)
                items.push_back({int(rows.size()), {x + kSquare / 2, y + kSquare / 2}, [&a, x, y, &top](obj::Mesh& m, bool) { pave(m, a, x, y, [&](const Pt& p) { return top(a, p); }); }, true});
        rows.push_back({a.osmId, "platform", a.name, a.estimated});
        ++count["platform"];
    }
    for (const Edge& e : edges) {
        const double L = e.path.s.back();
        const int n = std::max(1, int(std::ceil(L / 24)));
        for (int i = 0; i < n; ++i) {
            const double s0 = L * i / n, s1 = L * (i + 1) / n;
            items.push_back({e.row, fences::cut(e.path, (s0 + s1) / 2, L).c[0], [&e, s0, s1](obj::Mesh& m, bool close) {
                const fences::Path p = fences::cut(e.path, s0, s1);
                if (e.track) edge(m, p, e.tram, close); else back(m, p, e.fence, close);
            }, true});
        }
    }
    const models::Library library = models::Library::load(o.assets / "models.json");
    std::map<std::string, size_t> unknown;
    for (const Object& q : objects) {
        const bool sign = q.kind == "name_sign";
        if (!sign && !library.has(q.kind)) { ++unknown[q.kind]; continue; }
        items.push_back({int(rows.size()), q.p, [&q, &letters, sign](obj::Mesh& m, bool close) {
            if (sign) return nameSign(m, letters, q);
            if (!close) place(m, q);
            if (q.kind == "rail_km_post") kmPost(m, letters, q);
        }, true});
        rows.push_back({"", q.kind.starts_with("train_") ? "train" : q.kind, q.words, q.estimated});
        ++count[q.kind.starts_with("train_") ? "train" : q.kind];
    }
    for (const auto& [k, n] : unknown) std::printf("stations: no model %s in %s (%zu left out)\n", k.c_str(), o.assets.string().c_str(), n);

    obj::LayerSpec spec;
    spec.layer = spec.schemaId = "stations";
    spec.className = spec.label = "station";
    spec.contentLevel = o.contentLevel;
    spec.farLevel = 15;
    spec.viewError = o.viewError;
    spec.detailError = o.detailError;
    spec.detailReplaces = true;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t i) { return items[i].anchor; };
    spec.featureOf = [&](size_t i) { return items[i].row; };
    spec.library = &library;
    // Points of light like those of street lamps, so that clients light the platforms. A bay of a canopy has two tubes, each with
    // half the light.
    for (const Object& q : objects) {
        auto light = [&](double across, double out, double up, double height) {
            spec.lamps.push_back({{q.p[0] - q.front[1] * across + q.front[0] * out, q.p[1] + q.front[0] * across + q.front[1] * out, q.z + up}, height < 5 ? lighting::kUnseen : 0.05, lighting::lamp(lighting::kNeutral, height)});
        };
        if (q.kind == "platform_lamp") light(0, 0, 6.75, 6.75);
        if (q.kind == "canopy_side") light(0, 1.7, 3.5 - lighting::kUnderRoof, 3.5);
        if (q.kind == "canopy_island") light(-1.5 * q.wide, 0, 3.35, 2.5), light(1.5 * q.wide, 0, 3.35, 2.5);
    }
    spec.emit = [&](size_t i, obj::Mesh& m) { items[i].make(m, false); };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) { items[i].make(m, true); };
    if (!o.textures.empty() && fs::exists(o.textures / "roads" / "concrete.jpg")) {
        spec.textureDir = o.textures;
        spec.textures["concrete"] = {"roads/concrete.jpg", "roads/concrete_n.jpg", 3.0, 0.9};
        spec.textures[kPaving] = {"roads/sidewalk.jpg", "roads/sidewalk_n.jpg", 2.0, 0.85};
        letters.use(spec);
    }
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"kind", {{"type", "STRING"}, {"description", "platform, train, signal_main, signal_dwarf, canopy_island, platform_bench ... (models of assets/transport)"}}},
                       {"estimated", {{"type", "BOOLEAN"}, {"description", "placed by the pipeline because such places have it, not from the map"}}},
                       {"name", {{"type", "STRING"}, {"description", "the station's name, or what a sign says"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& which) {
        std::vector<std::string> ids, kinds, names;
        std::vector<bool> est;
        for (int r : which) {
            const Row& w = rows[size_t(r)];
            ids.push_back(w.osmId); kinds.push_back(w.kind); names.push_back(w.name); est.push_back(w.estimated);
        }
        json p = {{"kind", g.stringColumn(kinds)}, {"estimated", g.boolColumn(est)}};
        if (obj::anyText(ids)) p["osm_id"] = g.stringColumn(ids);
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        return p;
    };
    spec.extras = {{"stations", count},
                   {"credits", json::array({"Platforms, stations and signals: OpenStreetMap contributors, ODbL; kilometre posts: Instituto Geográfico Nacional, CC BY 4.0; models procedural",
                                            "Textures: Poly Haven (polyhaven.com), CC0 1.0; letters: Overpass (OFL 1.1)"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("stations:");
    for (const auto& [k, n] : count) std::printf(" %zu %s,", n, k.c_str());
    std::printf(" %zu tiles, %.2f M triangles; %.1fs\n", r.tiles, double(r.triangles) / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
