// tiler countryside: what the build step countryside put into the fields: machines and bales in farmyards, huts, wells and troughs, the booms of
// centre pivots, heaps and machines of quarries (rural_things), and the fences of pastures (rural_lines). Models: tools/models/farm.py.
//
// It also writes countryside/animals.json: where animals live. They move, so a client draws them; the tileset only says where they
// graze (a line of places per animal, with the ground's height) and where birds fly (a middle, a radius and a number).
#include <cmath>
#include <cstdio>

#include "commands.hpp"
#include "fences.hpp"
#include "geo.hpp"
#include "landmarks.hpp"
#include "objmesh.hpp"
#include "plots.hpp"
#include "vectors.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;

constexpr double kPi = 3.14159265358979;
constexpr double kSpan = 48.0;  // of a centre pivot (tools/models/farm.py)
const Rgb kTimber{0.23f, 0.19f, 0.15f}, kWire{0.42f, 0.42f, 0.41f};

struct Thing {
    std::string model, group, source, ref;
    Pt p{};
    double heading = 0, size = 1, z = 0;
};
struct Fence : fences::Line {
    std::string kind, ref;
};

uint32_t hash(const std::string& s) {
    uint32_t h = 2166136261u;
    for (unsigned char ch : s) h = (h ^ ch) * 16777619u;
    return h;
}

// Loose stone at its angle of repose, uneven, its foot on the ground.
void heap(obj::Mesh& m, const Thing& t, DemCache& dem, bool close) {
    struct Kind { const char* name; const char* mat; Rgb c; double steep, rough; };
    static const Kind kinds[] = {{"heap_gravel", "gravel", {0.62f, 0.60f, 0.56f}, 0.68, 0.05}, {"heap_sand", "soil", {0.60f, 0.52f, 0.38f}, 0.62, 0.02},
                                 {"heap_grit", "gravel", {0.52f, 0.47f, 0.39f}, 0.65, 0.03}, {"heap_rock", "gravel", {0.70f, 0.66f, 0.58f}, 0.60, 0.16}};
    const Kind* k = &kinds[0];
    for (const Kind& q : kinds)
        if (t.model == q.name) k = &q;
    const double R = t.size, a0 = t.heading * kPi / 180, seed = std::fmod(t.p[0] * 0.37 + t.p[1] * 0.61, 50.0);
    const int rings = close ? 14 : 5, sides = close ? 40 : 14;
    const double top = dem.ell(t.p[0], t.p[1]) + R * k->steep * 0.92;
    auto wave = [&](double x, double y) { return std::sin(x * 1.3 + seed) * std::sin(y * 1.7 + seed * 2) * 0.5 + std::sin(x * 3.1 + y * 2.3 + seed) * 0.3 + std::sin(x * 7.3 - y * 6.1) * 0.2; };
    auto point = [&](int i, int j) {
        const double f = double(i) / rings, a = a0 + 2 * kPi * j / sides, r = f * R * (1 + 0.10 * std::sin(a * 2 + seed) + 0.05 * std::sin(a * 5 + seed * 3));
        const double x = std::cos(a) * r, y = std::sin(a) * r;
        // (a blunt tip; the foot runs out a little flatter)
        double h = R * k->steep * (1 - std::sqrt(f * f + 0.012)) + R * 0.03 * std::sin(a * 9 + seed) * f * (1 - f) + k->rough * wave(x, y) * std::min(1.0, 4 * f) * (f < 0.99 ? 1 : 0);
        const double g = dem.ell(t.p[0] + x, t.p[1] + y);
        const double z = f > 0.99 ? g - 0.15 : std::max(top - R * k->steep * 0.92 + h, g - 0.10);
        return V3{t.p[0] + x, t.p[1] + y, z};
    };
    obj::Part& p = m.part(k->mat);
    const uint32_t base = uint32_t(p.pos.size());
    std::vector<V3> v;
    for (int i = 0; i <= rings; ++i)
        for (int j = 0; j < sides; ++j) v.push_back(point(i, j));
    auto at = [&](int i, int j) { return v[size_t(i * sides + (j + sides) % sides)]; };
    for (int i = 0; i <= rings; ++i)
        for (int j = 0; j < sides; ++j) {
            const V3 du = obj::sub(at(std::min(i + 1, rings), j), at(std::max(i - 1, 0), j)), dv = obj::sub(at(std::max(i, 1), j + 1), at(std::max(i, 1), j - 1));
            V3 n = i ? obj::unit(obj::cross(du, dv)) : V3{0, 0, 1};
            if (n[2] < 0) n = obj::mul(n, -1);
            const float shade = float(0.92 + 0.10 * wave(v[size_t(i * sides + j)][0] * 0.7, v[size_t(i * sides + j)][1] * 0.7) - (i == rings ? 0.12 : 0));
            const V3& q = v[size_t(i * sides + j)];
            m.vert(p, q, n, {k->c[0] * shade, k->c[1] * shade, k->c[2] * shade}, {q[0] - t.p[0], q[1] - t.p[1]});
        }
    for (int i = 0; i < rings; ++i)
        for (int j = 0; j < sides; ++j) {
            const uint32_t a = base + uint32_t(i * sides + j), b = base + uint32_t(i * sides + (j + 1) % sides), c = a + uint32_t(sides), d = b + uint32_t(sides);
            if (i) p.idx.insert(p.idx.end(), {a, c, b});
            p.idx.insert(p.idx.end(), {b, c, d});
        }
}

// The model with its wheels or feet on the slope; buildings, silos and wells stand upright.
void place(obj::Mesh& m, const Thing& t, DemCache& dem) {
    const double a = t.heading * kPi / 180;
    const Pt f{std::cos(a), std::sin(a)};
    const float s = float(t.size);
    auto z = [&](double along, double side) { const double e = dem.ell(t.p[0] + f[0] * along - f[1] * side, t.p[1] + f[1] * along + f[0] * side); return std::isfinite(e) ? e : t.z; };
    if (t.model == "pivot_span" || t.model == "pivot_end") {
        const double far = t.model == "pivot_span" ? kSpan : 13.0, rise = (t.model == "pivot_span" ? z(far, 0) : 2 * t.z - z(-far, 0)) - t.z;
        const V3 front = obj::unit({f[0] * far, f[1] * far, rise});
        m.modelAlong(t.model, {t.p[0], t.p[1], t.z}, {0, 0, 1}, front, {s, s, s});
        return;
    }
    for (const char* upright : {"stone_hut", "stone_chozo", "stone_well", "noria_pump", "feed_silo", "grain_silo", "crusher", "pivot_centre", "farm_gate"})
        if (t.model == upright) {
            const double low = t.model == "crusher" ? std::min({z(-10, 0), z(10, 0), z(0, -9), z(0, 9), t.z}) : t.z;
            m.model(t.model, {t.p[0], t.p[1], low}, f, {s, s, s});
            return;
        }
    const double e = 1.2;
    const V3 front{f[0], f[1], (z(e, 0) - z(-e, 0)) / (2 * e)}, left{-f[1], f[0], (z(0, e) - z(0, -e)) / (2 * e)};
    m.modelAlong(t.model, {t.p[0], t.p[1], (z(e, 0) + z(-e, 0) + z(0, e) + z(0, -e)) / 4}, obj::unit(obj::cross(front, left)), obj::unit(front), {s, s, s});
}

void fence(obj::Mesh& m, const Fence& b, double s0, double s1, bool close) {
    const double h = b.height;
    if (b.kind == "dry_stone_wall") {
        const float v = 0.92f - 0.16f * float(b.tint);
        const Rgb c{0.60f * v, 0.56f * v, 0.49f * v};
        if (close) fences::roughWall(m, b, s0, s1, 0.27, c);
        else fences::strip(m, b, "stone", s0, s1, -0.4, h, 0.27, c);
        return;
    }
    const bool net = b.kind == "sheep_net", steel = net && b.tint < 0.5;
    for (const double s : fences::posts(0.1, b.length() - 0.1, 3.6)) {
        if (s < s0 || (s >= s1 && s1 < b.length() - 1e-6)) continue;
        const fences::Spot q = fences::at(b, s);
        const double r = steel ? 0.022 : 0.05 + 0.012 * std::sin(s * 7.1), lean = 0.05 * std::sin(s * 3.3 + b.tint * 20), up = h + 0.10 + 0.05 * std::sin(s * 5.9);
        m.column(steel ? "steel" : "wood#round", {q.p[0], q.p[1], q.z - 0.3}, {q.p[0] + lean, q.p[1] + lean * 0.6, q.z + up}, r, r * 0.92, steel ? Rgb{0.40f, 0.42f, 0.40f} : kTimber, close ? 7 : 3);
    }
    if (net && close) fences::net(m, b, "wire_mesh#welded", s0, s1, 0.04, h - 0.18, {0.50f, 0.50f, 0.49f});
    for (int i = 0; i < (net ? 1 : 4); ++i) {
        const double y = net ? h : 0.30 + (h - 0.32) * i / 3;
        if (close || i == 1 || net) fences::rail(m, b, "steel", s0, s1, y, close ? 0.0022 : 0.004, kWire, 3);
        if (!close || net) continue;
        for (double s = std::ceil(s0 / 0.24) * 0.24; s < s1; s += 0.24) {  // barbs
            const fences::Spot q = fences::at(b, s);
            const double k = 0.02;
            m.beam("steel", {q.p[0] - q.dir[1] * k, q.p[1] + q.dir[0] * k, q.z + y - k}, {q.p[0] + q.dir[1] * k, q.p[1] - q.dir[0] * k, q.z + y + k}, 0.0016, 0.0016, kWire);
        }
    }
}

// countryside/animals.json
json animals(const Workspace& ws, const VectorFile& db, DemCache& dem, size_t& walkers, size_t& flocks) {
    Projector proj(ws);
    auto geo = [&](double x, double y) {
        const double z = dem.ell(x, y);
        proj.toGeo(x, y);
        return json::array({std::round(x * 1e7) / 1e7, std::round(y * 1e7) / 1e7, std::isfinite(z) ? std::round(z * 100) / 100 : 0.0});
    };
    std::map<std::string, size_t> herdOf;
    json herds = json::array(), birds = json::array();
    db.each("animal_paths", [&](const OGRFeature* f, const OGRGeometry* g) {
        json path = json::array();
        bool inside = true;
        eachLine(g, [&](const OGRLineString* l) {
            for (int i = 0; i < l->getNumPoints(); ++i) {
                json p = geo(l->getX(i), l->getY(i));
                inside = inside && ws.aoi.contains(p[0], p[1]);
                path.push_back(p);
            }
        });
        if (!inside || path.size() < 2) return;
        const std::string key = text(f, "species") + "|" + text(f, "ref");
        const auto [it, fresh] = herdOf.try_emplace(key, herds.size());
        if (fresh) herds.push_back({{"species", text(f, "species")}, {"ref", text(f, "ref")}, {"paths", json::array()}});
        herds[it->second]["paths"].push_back(path);
        ++walkers;
    });
    db.each("bird_places", [&](const OGRFeature* f, const OGRGeometry* g) {
        OGREnvelope e;
        g->getEnvelope(&e);
        const Pt c{(e.MinX + e.MaxX) / 2, (e.MinY + e.MaxY) / 2};
        json at = geo(c[0], c[1]);
        if (!ws.aoi.contains(at[0], at[1])) return;
        json ring = json::array();
        size_t most = 0;
        eachPolygon(g, [&](const OGRPolygon* p) {
            const auto r = ringsOf(p);
            if (r.empty() || r[0].size() <= most) return;
            most = r[0].size();
            ring = json::array();
            for (const Pt& q : r[0]) { double x = q[0], y = q[1]; proj.toGeo(x, y); ring.push_back({std::round(x * 1e7) / 1e7, std::round(y * 1e7) / 1e7}); }
        });
        birds.push_back({{"species", text(f, "species")}, {"ref", text(f, "ref")}, {"count", int(number(f, "count", 1))}, {"middle", at},
                         {"radius", std::round(std::hypot(e.MaxX - e.MinX, e.MaxY - e.MinY) / 2 * 10) / 10}, {"outline", ring}});
        ++flocks;
    });
    return {{"about", "where animals live: every path is one animal of a herd and the places where it grazes [lon, lat, ellipsoidal height]"}, {"herds", herds}, {"birds", birds}};
}

}  // namespace

int runCountryside(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    Sampler sampler(ws);
    DemCache dem(sampler);
    const VectorFile db(ws.db());
    if (!db) throw std::runtime_error("cannot open " + ws.db().string());
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "countryside");
    std::vector<Thing> things;
    std::vector<Fence> lines;
    std::map<std::string, size_t> count;
    db.each("rural_things", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
        Thing t{text(f, "model"), text(f, "group"), text(f, "source"), text(f, "ref"), {g->toPoint()->getX(), g->toPoint()->getY()}, number(f, "heading", 0), number(f, "size", 1), 0};
        t.z = dem.ell(t.p[0], t.p[1]);
        if (!std::isfinite(t.z) || replaced.covers(t.p)) return;
        ++count[t.model.starts_with("heap_") ? "heap" : t.model];
        things.push_back(std::move(t));
    });
    db.each("rural_lines", [&](const OGRFeature* f, const OGRGeometry* g) {
        eachLine(g, [&](const OGRLineString* whole) {
            for (const auto& l : replaced.outside(pointsOf(whole))) {
                Fence b;
                b.kind = text(f, "kind"), b.ref = text(f, "ref"), b.height = number(f, "height", 1.2);
                b.tint = double(hash(b.ref) % 1009) / 1009;
                if (!fences::survey(b, l, 3.0, dem)) continue;
                ++count[b.kind];
                lines.push_back(std::move(b));
            }
        });
    });
    const fs::path folder = fs::absolute(o.out) / "countryside";
    size_t walkers = 0, flocks = 0;
    const json living = animals(ws, db, dem, walkers, flocks);
    struct Item { int thing, line; double s0, s1; };
    std::vector<Item> items;
    for (int i = 0; i < int(things.size()); ++i) items.push_back({i, -1, 0, 0});
    for (int i = 0; i < int(lines.size()); ++i) {
        const double n = lines[size_t(i)].length();
        const int k = std::max(1, int(std::round(n / 80)));
        for (int j = 0; j < k; ++j) items.push_back({-1, i, n * j / k, n * (j + 1) / k});
    }
    if (items.empty()) {
        fs::remove_all(folder);
        std::printf("countryside: no machines, heaps or fences in the workspace (build step countryside), layer not written\n");
    } else {
        obj::LayerSpec spec;
        spec.layer = spec.schemaId = "countryside";
        spec.className = spec.label = "rural_thing";
        spec.contentLevel = o.contentLevel;
        spec.farLevel = 14;
        spec.viewError = o.viewError;
        spec.threads = o.threads;
        spec.items = items.size();
        spec.anchor = [&](size_t i) { return items[i].thing >= 0 ? things[size_t(items[i].thing)].p : fences::at(lines[size_t(items[i].line)], (items[i].s0 + items[i].s1) / 2).p; };
        spec.featureOf = [&](size_t i) { return items[i].thing >= 0 ? items[i].thing : int(things.size()) + items[i].line; };
        const models::Library library = models::Library::load(o.assets / "models.json");
        spec.library = &library;
        spec.textureDir = o.textures;
        spec.textures = plots::textures(o.textures, {"stone", "gravel", "wood", "wire_mesh#welded"});
        spec.detailError = o.detailError;
        spec.detailReplaces = true;
        auto draw = [&](size_t i, obj::Mesh& m, bool close) {
            const Item& e = items[i];
            if (e.line >= 0) return fence(m, lines[size_t(e.line)], e.s0, e.s1, close);
            const Thing& t = things[size_t(e.thing)];
            if (t.model.starts_with("heap_")) heap(m, t, dem, close);
            else place(m, t, dem);
        };
        spec.emit = [&, draw](size_t i, obj::Mesh& m) { draw(i, m, false); };
        spec.emitDetail = [&, draw](size_t i, obj::Mesh& m) { draw(i, m, true); };
        spec.classProps = {{"kind", {{"type", "STRING"}, {"description", "model, or kind of fence"}}},
                           {"group", {{"type", "STRING"}, {"description", "farmyard, field, pasture, pivot, quarry, mapped"}}},
                           {"source", {{"type", "STRING"}, {"description", "osm: it is on the map; estimated: put there to look right"}}},
                           {"ref", {{"type", "STRING"}, {"description", "the yard, field, quarry or pasture it belongs to"}}}};
        spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
            std::vector<std::string> kind, group, source, ref;
            for (int r : rows) {
                const bool thing = r < int(things.size());
                const Thing* t = thing ? &things[size_t(r)] : nullptr;
                const Fence* l = thing ? nullptr : &lines[size_t(r) - things.size()];
                kind.push_back(t ? t->model : l->kind), group.push_back(t ? t->group : "pasture"), source.push_back(t ? t->source : "estimated"), ref.push_back(t ? t->ref : l->ref);
            }
            return json{{"kind", g.stringColumn(kind)}, {"group", g.stringColumn(group)}, {"source", g.stringColumn(source)}, {"ref", g.stringColumn(ref)}};
        };
        json counts = json::object();
        for (auto& [k, n] : count) counts[k] = n;
        spec.extras = {{"by_kind", counts}, {"credits", json::array({"Farmyards, quarries, firebreaks and wells: OpenStreetMap contributors, ODbL; pastures and irrigated fields: SIGPAC, FEGA; models procedural; textures Poly Haven, CC0"})}};
        const auto r = obj::writeLayer(ws, o.out, spec);
        std::printf("countryside: %zu things, %zu fences; %zu tiles, %.2f M triangles; %.1fs\n", things.size(), lines.size(), r.tiles, r.triangles / 1e6, timer.seconds());
    }
    if (walkers + flocks) {
        fs::create_directories(folder);
        writeJson(folder / "animals.json", living);
        std::printf("countryside: places for %zu animals in %zu herds and %zu flocks of birds\n", walkers, living["herds"].size(), flocks);
    }
    return 0;
}

}  // namespace st
