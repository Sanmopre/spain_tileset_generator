// tiler sports and tiler sites: sports grounds, playgrounds, golf, camping and building sites, from the tables of the build step grounds
// (fetch_core/build/grounds.py), which decides what stands where. The shapes are in sports_models.cpp and site_models.cpp, the tower
// cranes in industry_models.cpp.
#include "grounds.hpp"

#include <algorithm>
#include <cstdio>

#include <mapbox/earcut.hpp>
#include "commands.hpp"
#include "landmarks.hpp"
#include "vectors.hpp"

namespace st {

namespace grounds {
namespace {

// A surface: turf, rubber, sand ...
struct Area {
    std::string osmId, kind, design, colour;
    std::vector<Ring> rings;
    Rgb tone{0.3f, 0.3f, 0.3f};
    double heading = 0, level = NAN;   // level: ellipsoidal height of the ground under a level surface
    bool flat = false;
};
struct Tables {
    std::vector<Thing> things;
    std::vector<Line> lines;
    std::vector<Area> areas;
    std::vector<Frame> frames;
};

Tables load(const VectorFile& db, const std::string& layer) {
    Tables out;
    db.each("grounds_objects", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (text(f, "layer") != layer || wkbFlatten(g->getGeometryType()) != wkbPoint) return;
        Thing t;
        t.osmId = text(f, "osm_id"); t.kind = text(f, "kind"); t.design = text(f, "design"); t.name = text(f, "name");
        t.content = text(f, "content"); t.colour = text(f, "colour"); t.group = text(f, "grp");
        t.p = {g->toPoint()->getX(), g->toPoint()->getY()};
        t.radius = number(f, "radius", 0); t.length = number(f, "length", 0); t.width = number(f, "width", 0); t.height = number(f, "height", 0);
        t.heading = number(f, "heading", 0); t.pose = number(f, "pose", 0); t.estimated = number(f, "estimated", 0) > 0; t.flat = number(f, "flat", 0) > 0;
        out.things.push_back(std::move(t));
    });
    db.each("grounds_lines", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (text(f, "layer") != layer || wkbFlatten(g->getGeometryType()) != wkbLineString) return;
        Line l{text(f, "kind"), text(f, "colour"), text(f, "grp"), pointsOf(g->toLineString()), number(f, "width", 0.1), number(f, "height", 1)};
        if (l.p.size() >= 2) out.lines.push_back(std::move(l));
    });
    db.each("grounds_areas", [&](const OGRFeature* f, const OGRGeometry* g) {
        const std::string kind = text(f, "kind");
        if (text(f, "layer") != layer || kind == "keep") return;
        eachPolygon(g, [&](const OGRPolygon* p) {
            std::vector<Ring> rings = ringsOf(p);
            for (Ring& r : rings)
                if (r.size() > 1 && std::hypot(r.front()[0] - r.back()[0], r.front()[1] - r.back()[1]) < 1e-6) r.pop_back();
            if (rings.empty() || rings[0].size() < 3) return;
            if (kind == "frame") {
                Frame w;
                w.osmId = text(f, "osm_id"); w.design = text(f, "design"); w.ring = rings[0]; w.holes.assign(rings.begin() + 1, rings.end());
                double area = 0;
                for (size_t i = 0, j = w.ring.size() - 1; i < w.ring.size(); j = i++) area += (w.ring[j][0] - w.ring[0][0]) * (w.ring[i][1] - w.ring[0][1]) - (w.ring[i][0] - w.ring[0][0]) * (w.ring[j][1] - w.ring[0][1]);
                if (area < 0) std::reverse(w.ring.begin(), w.ring.end());
                w.floors = std::max(1, int(number(f, "floors", 3))); w.planned = std::max(w.floors, int(number(f, "planned", 3)));
                w.heading = number(f, "heading", 0); w.pose = number(f, "pose", 0);
                out.frames.push_back(std::move(w));
                return;
            }
            Area a{text(f, "osm_id"), kind, text(f, "design"), text(f, "colour"), std::move(rings), {}, number(f, "heading", 0), number(f, "level"), number(f, "flat", 0) > 0};
            a.tone = {float(number(f, "r", 0.3)), float(number(f, "g", 0.3)), float(number(f, "b", 0.3))};
            out.areas.push_back(std::move(a));
        });
    });
    return out;
}

const std::string& materialOf(const std::string& design) {
    static const std::map<std::string, std::string> all = {{"grass", kGrass}, {"turf", kTurf}, {"rubber", kRubber}, {"clay", kClay}, {"sand", kSand}, {"earth", kEarth}, {"court", kCourt}};
    const auto it = all.find(design);
    return it == all.end() ? kCourt : it->second;
}

// The part of a ring inside a square.
Ring cut(Ring r, double x0, double y0, double x1, double y1) {
    for (int side = 0; side < 4 && !r.empty(); ++side) {
        const size_t k = size_t(side % 2);
        const double at = side == 0 ? x0 : side == 1 ? y0 : side == 2 ? x1 : y1;
        auto in = [&](const Pt& p) { return side < 2 ? p[k] >= at : p[k] <= at; };
        Ring out;
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt &a = r[i], &b = r[(i + 1) % r.size()];
            if (in(a)) out.push_back(a);
            if (in(a) != in(b)) {
                const double t = (at - a[k]) / (b[k] - a[k]);
                Pt q{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
                q[k] = at;
                out.push_back(q);
            }
        }
        r = std::move(out);
    }
    return r;
}

constexpr double kBlock = 80, kStripe = 5.5;

// The frame a surface is cut in: from its first corner, y along its heading, so that mown stripes run across.
struct Turned {
    Pt o, x, y;
    explicit Turned(const Area& a) : o{std::floor(a.rings[0][0][0]), std::floor(a.rings[0][0][1])} {
        const double t = a.heading * industry::kPi / 180;
        y = {std::sin(t), std::cos(t)};
        x = {y[1], -y[0]};
    }
    Pt in(const Pt& p) const { return {(p[0] - o[0]) * x[0] + (p[1] - o[1]) * x[1], (p[0] - o[0]) * y[0] + (p[1] - o[1]) * y[1]}; }
    Pt out(const Pt& p) const { return {o[0] + p[0] * x[0] + p[1] * y[0], o[1] + p[0] * x[1] + p[1] * y[1]}; }
};

double stain(const Pt& q) { return std::sin(q[0] * 0.171 + 1.3 * std::sin(q[1] * 0.143)) * std::sin(q[1] * 0.159 + 1.7 * std::sin(q[0] * 0.131)); }

// One block of a surface, cut into cells that follow the ground (a level one is level), with the kerb or edge that closes it to the ground.
void pave(Mesh& m, DemCache& dem, const Area& a, long long bi, long long bj) {
    const Turned f(a);
    std::vector<Ring> rings;
    for (const Ring& r : a.rings) { rings.push_back({}); for (const Pt& q : r) rings.back().push_back(f.in(q)); }
    const std::string& mat = materialOf(a.design);
    obj::Part& p = m.part(mat);
    const bool stripes = a.colour == "stripes", patch = a.kind == "patch";
    const double cell = stripes ? kStripe : 5.0, lift = patch ? kLift + 0.012 : kLift;
    const int n = int(kBlock / 5.0);
    auto height = [&](const Pt& w) {
        if (a.flat && std::isfinite(a.level)) return a.level + lift;
        const double z = dem.ell(w[0], w[1]);
        return (std::isfinite(z) ? z : 0) + lift;
    };
    std::map<std::array<long long, 3>, uint32_t> seen;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            const double x0 = (double(bi) * n + i) * cell, y0 = (double(bj) * n + j) * cell;
            std::vector<Ring> part;
            for (size_t k = 0; k < rings.size(); ++k) {
                Ring q = cut(rings[k], x0, y0, x0 + cell, y0 + cell);
                if (q.size() >= 3) part.push_back(std::move(q));
                else if (k == 0) break;
            }
            if (part.empty()) continue;
            const long long band = stripes ? ((bj * n + j) % 2 + 2) % 2 : 0;
            std::vector<uint32_t> at;
            for (const Ring& r : part)
                for (const Pt& q : r) {
                    auto [known, fresh] = seen.try_emplace({std::llround(q[0] * 1000), std::llround(q[1] * 1000), band}, 0u);
                    if (fresh) {
                        const Pt w = f.out(q);
                        const double z = height(w);
                        V3 up{0, 0, 1};
                        if (!a.flat) {
                            const double dx = dem.ell(w[0] + 2, w[1]) - dem.ell(w[0] - 2, w[1]), dy = dem.ell(w[0], w[1] + 2) - dem.ell(w[0], w[1] - 2);
                            if (std::isfinite(dx + dy)) up = obj::unit({-dx / 4, -dy / 4, 1});
                        }
                        const double worn = a.design == "grass" || a.design == "earth" || a.design == "sand" || a.design == "clay" ? 0.14 : 0.06;
                        const float t = float((1 + worn * stain(w)) * (stripes ? band ? 1.10 : 0.90 : 1.0));
                        known->second = m.vert(p, {w[0], w[1], z}, up, {a.tone[0] * t, a.tone[1] * t, a.tone[2] * t}, {q[0], -q[1]});
                    }
                    at.push_back(known->second);
                }
            for (Ring& r : part) for (Pt& q : r) q = {q[0] - x0, q[1] - y0};
            const auto tri = mapbox::earcut<uint32_t>(part);
            for (size_t k = 0; k + 2 < tri.size(); k += 3) {
                const V3 &A = p.pos[at[tri[k]]], &B = p.pos[at[tri[k + 1]]], &C = p.pos[at[tri[k + 2]]];
                const double area = (B[0] - A[0]) * (C[1] - A[1]) - (B[1] - A[1]) * (C[0] - A[0]);
                if (std::abs(area) < 1e-6) continue;
                if (area > 0) p.idx.insert(p.idx.end(), {at[tri[k]], at[tri[k + 1]], at[tri[k + 2]]});
                else p.idx.insert(p.idx.end(), {at[tri[k]], at[tri[k + 2]], at[tri[k + 1]]});
            }
        }
    if (patch) return;
    // the edge: down into the ground, which lies lower under the surface
    const double w0 = double(bi) * n * cell, h0 = double(bj) * n * cell, size = n * cell;
    const std::string edge = a.design == "earth" || a.design == "sand" || a.design == "grass" || a.design == "clay" ? mat : "concrete";
    const Rgb tone = edge == mat ? a.tone : Rgb{0.55f, 0.54f, 0.51f};
    for (size_t k = 0; k < rings.size(); ++k) {
        const Ring& r = rings[k];
        double area = 0;
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) area += r[j][0] * r[i][1] - r[i][0] * r[j][1];
        for (size_t i = 0; i < r.size(); ++i) {
            Pt u = r[i], v = r[(i + 1) % r.size()];
            if ((area > 0) != (k == 0)) std::swap(u, v);
            const double l = std::hypot(v[0] - u[0], v[1] - u[1]);
            const int steps = std::max(1, int(std::ceil(l / 5)));
            for (int s = 0; s < steps; ++s) {
                const Pt c{u[0] + (v[0] - u[0]) * s / steps, u[1] + (v[1] - u[1]) * s / steps}, d{u[0] + (v[0] - u[0]) * (s + 1) / steps, u[1] + (v[1] - u[1]) * (s + 1) / steps};
                const Pt mid{(c[0] + d[0]) / 2, (c[1] + d[1]) / 2};
                if (mid[0] < w0 || mid[0] >= w0 + size || mid[1] < h0 || mid[1] >= h0 + size) continue;
                const Pt C = f.out(c), D = f.out(d);
                const double zc = height(C), zd = height(D);
                m.quad(edge, {C[0], C[1], zc - 0.8}, {D[0], D[1], zd - 0.8}, {D[0], D[1], zd}, {C[0], C[1], zc}, tone);
            }
        }
    }
}

// The ground under a house or a thing: the middle of what its corners stand on.
double groundOf(DemCache& dem, const Pt& p, double heading, double length, double width) {
    const double a = heading * industry::kPi / 180;
    const Pt y{std::sin(a), std::cos(a)}, x{y[1], -y[0]};
    double sum = 0;
    int n = 0;
    for (double i : {-0.4, 0.0, 0.4}) for (double j : {-0.4, 0.0, 0.4})
        if (const double z = dem.ell(p[0] + x[0] * i * width + y[0] * j * length, p[1] + x[1] * i * width + y[1] * j * length); std::isfinite(z)) sum += z, ++n;
    return n ? sum / n : NAN;
}

}  // namespace

std::vector<std::vector<Ring>> pavedPlaces(const Workspace& ws) {
    std::vector<std::vector<Ring>> out;
    const VectorFile db(ws.db());
    if (!db) return out;
    for (const char* layer : {"sports", "sites"}) {
        const LandmarkFootprints replaced = LandmarkFootprints::load(ws, layer);
        for (Area& a : load(db, layer).areas)
            if (a.kind == "ground" && !replaced.covers(a.rings[0][0])) out.push_back(std::move(a.rings));
    }
    return out;
}

}  // namespace grounds

namespace {
using namespace grounds;

int runGrounds(const GroundsOptions& o, const std::string& layer) {
    Timer timer;
    const bool sports = layer == "sports";
    const Workspace ws = Workspace::load(o.ws);
    auto nothing = [&] {
        fs::remove_all(fs::absolute(o.out) / layer);
        std::printf("%s: no %s in the workspace, layer not written\n", layer.c_str(), sports ? "sports grounds or playgrounds" : "building sites");
        return 0;
    };
    const VectorFile db(ws.db());
    if (!db) return nothing();
    Tables t = load(db, layer);
    {
        const LandmarkFootprints replaced = LandmarkFootprints::load(ws, layer);
        std::erase_if(t.things, [&](const Thing& q) { return replaced.covers(q.p); });
        std::erase_if(t.lines, [&](const Line& q) { return replaced.covers(q.p[q.p.size() / 2]); });
        std::erase_if(t.areas, [&](const Area& q) { return replaced.covers(q.rings[0][0]); });
        std::erase_if(t.frames, [&](const Frame& q) { return replaced.covers(q.ring[0]); });
    }
    Sampler sampler(ws);
    DemCache dem(sampler);
    std::erase_if(t.things, [&](Thing& q) {
        q.ground = groundOf(dem, q.p, q.heading, std::max(q.length, 0.5), std::max(q.width, 0.5));
        if (q.kind == "light_mast") q.ground = dem.ell(q.p[0], q.p[1]);
        for (const Area& a : t.areas)
            if (a.kind == "ground" && std::abs(a.rings[0][0][0] - q.p[0]) < 1000 && std::abs(a.rings[0][0][1] - q.p[1]) < 1000 && inRings(a.rings, q.p)) {
                q.ground = (a.flat && std::isfinite(a.level) ? a.level : q.ground) + kLift;
                break;
            }
        return !std::isfinite(q.ground);
    });
    std::erase_if(t.frames, [&](Frame& q) {
        double sum = 0, n = 0;
        for (const Pt& p : q.ring) if (const double z = dem.ell(p[0], p[1]); std::isfinite(z)) sum += z, ++n;
        q.ground = n > 0 ? sum / n : NAN;
        return n == 0;
    });

    struct Item {
        int row;
        Pt anchor;
        std::function<void(Mesh&, Mesh&)> make;
    };
    std::vector<Item> items;
    struct Row { std::string osmId, kind, design, name; float height; bool estimated; };
    std::vector<Row> rows;
    std::map<std::string, size_t> count;
    obj::LayerSpec spec;
    const lights::Obstacles obstacles(ws);
    size_t lit = 0;
    std::vector<industry::Thing> cranes;
    cranes.reserve(t.things.size());
    for (const Thing& q : t.things) {
        ++count[q.kind == "play" ? "playground equipment" : q.kind];
        if (q.kind == "crane") {
            industry::Thing c;
            c.osmId = q.group; c.kind = q.kind; c.design = q.design; c.group = q.group; c.colour = q.colour; c.p = q.p;
            c.length = q.length; c.height = q.height; c.heading = q.heading; c.ground = q.ground; c.estimated = true;
            c.lit = true;                                                     // (every tower crane carries its red light)
            ++lit;
            industry::lamps(spec.lamps, c);
            cranes.push_back(c);
            items.push_back({int(rows.size()), q.p, [&c = cranes.back()](Mesh& a, Mesh& b) { industry::emit(a, b, c); }});
        } else if (sports) {
            items.push_back({int(rows.size()), q.p, [&q](Mesh& a, Mesh& b) { emitSports(a, b, q); }});
        } else {
            items.push_back({int(rows.size()), q.p, [&q](Mesh& a, Mesh& b) { emitSite(a, b, q); }});
        }
        rows.push_back({q.osmId, q.kind, q.design, q.name, float(topOf(q)), q.estimated});
    }
    for (const Frame& q : t.frames) {
        Pt c{0, 0};
        for (const Pt& p : q.ring) c = {c[0] + p[0] / double(q.ring.size()), c[1] + p[1] / double(q.ring.size())};
        items.push_back({int(rows.size()), c, [&q](Mesh& a, Mesh& b) { emitFrame(a, b, q); }});
        rows.push_back({q.osmId, "half_built_house", q.design, "", float(q.height()), true});
        ++count["half-built house"];
    }
    for (const Line& q : t.lines) {
        items.push_back({int(rows.size()), q.p[q.p.size() / 2], [&q, &dem](Mesh& a, Mesh& b) { emitLine(a, b, q, dem); }});
        rows.push_back({"", q.kind == "paint" ? "paint" : "fence", q.kind, "", float(q.kind == "paint" ? 0 : q.height), true});
    }
    for (const Area& a : t.areas) {
        const Turned f(a);
        const double cell = a.colour == "stripes" ? kStripe : 5.0, block = std::floor(kBlock / 5.0) * cell;
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        Ring r;
        for (const Pt& p : a.rings[0]) { r.push_back(f.in(p)); x0 = std::min(x0, r.back()[0]); y0 = std::min(y0, r.back()[1]); x1 = std::max(x1, r.back()[0]); y1 = std::max(y1, r.back()[1]); }
        for (auto i = (long long)std::floor(x0 / block); double(i) * block < x1; ++i)
            for (auto j = (long long)std::floor(y0 / block); double(j) * block < y1; ++j) {
                const Ring part = cut(r, double(i) * block, double(j) * block, double(i + 1) * block, double(j + 1) * block);
                if (part.size() < 3) continue;
                Pt c{0, 0};
                for (const Pt& p : part) c = {c[0] + p[0] / double(part.size()), c[1] + p[1] / double(part.size())};
                items.push_back({int(rows.size()), f.out(c), [&a, i, j, &dem](Mesh& m, Mesh&) { pave(m, dem, a, i, j); }});
            }
        if (a.kind == "ground") ++count["ground"];
        rows.push_back({a.osmId, "ground", a.design, "", 0.0f, false});
    }
    if (items.empty()) return nothing();

    spec.layer = spec.schemaId = layer;
    spec.className = spec.label = layer;
    spec.contentLevel = o.contentLevel;
    spec.viewError = sports ? o.viewError : std::max(o.viewError, 300.0);     // cranes are seen from far away
    spec.detailError = o.detailError;
    spec.closeError = o.closeError;
    spec.farLevel = o.farLevel;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t i) { return items[i].anchor; };
    spec.featureOf = [&](size_t i) { return items[i].row; };
    spec.emit = [&](size_t i, Mesh& m) { Mesh rest; rest.feature = m.feature; items[i].make(m, rest); };
    spec.emitDetail = [&](size_t i, Mesh& m) { Mesh rest; rest.feature = m.feature; items[i].make(rest, m); };
    spec.materials[kLamp] = lampMaterial();
    spec.materials[kPane] = paneMaterial();
    spec.materials[industry::kCraneLamp] = industry::lampMaterial(industry::kCraneLamp);
    spec.textureDir = o.textures;
    industry::setAllPictures(spec, o.textures);
    if (!o.textures.empty()) {
        for (const auto& [folder, list] : std::map<std::string, std::vector<std::pair<std::string, std::string>>>{
                 {"sports", {{kGrass, "grass"}, {kTurf, "turf"}, {kRubber, "rubber"}, {kClay, "clay"}, {kSand, "sand"}, {kEarth, "earth"}, {kCourt, "court"}, {kPly, "plywood"}, {kNet, "net"}}},
                 {"plots", {{kChain, "wire_mesh#chain"}, {"wire_mesh#welded", "wire_mesh#welded"}, {"plaster", "plaster"}, {"brick", "brick"}, {"wood", "wood"}, {"metal_sheet", "metal_sheet"}}}}) {
            const fs::path file = o.textures / folder / (folder + ".json");
            if (!fs::exists(file)) { std::printf("%s: no pictures in %s: plain colours\n", layer.c_str(), file.string().c_str()); continue; }
            const json made = readJsonFile(file).at("materials");
            for (const auto& [id, name] : list) {
                if (!made.contains(name)) continue;
                const json& q = made.at(name);
                auto path = [&](const char* k) { const std::string s = q.at(k); return s.empty() ? s : folder + "/" + s; };
                spec.textures[id] = {path("file"), path("normal_file"), q.at("size_m"), q.at("roughness")};
            }
        }
    }
    if (!o.textures.empty() && fs::exists(o.textures / "roofs" / "clay_tile.jpg")) spec.textures["roof_tile"] = {"roofs/clay_tile.jpg", "roofs/clay_tile_n.jpg", 4.0, 0.92};
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"kind", {{"type", "STRING"}, {"description", sports ? "court, light_mast, stand, dugout, play, gym, skate, golf, camp, bullring, ground, fence, paint" : "half_built_house, crane, hut, container, toilet, skip, heap, stack, machine, ground, fence"}}},
                       {"design", {{"type", "STRING"}, {"description", "how it is drawn, e.g. tennis, padel, swings, tower, excavator"}}},
                       {"height_m", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "the highest point above its foot"}}},
                       {"estimated", {{"type", "BOOLEAN"}, {"description", "placed by the pipeline because such places have it, not from the map"}}},
                       {"name", {{"type", "STRING"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& which) {
        std::vector<std::string> ids, kinds, designs, names;
        std::vector<float> heights;
        std::vector<bool> est;
        for (int r : which) {
            const Row& w = rows[size_t(r)];
            ids.push_back(w.osmId); kinds.push_back(w.kind); designs.push_back(w.design); names.push_back(w.name); heights.push_back(w.height); est.push_back(w.estimated);
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"kind", g.stringColumn(kinds)}, {"design", g.stringColumn(designs)}, {"height_m", g.floatColumn(heights)}, {"estimated", g.boolColumn(est)}};
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        return p;
    };
    spec.extras = {{layer, count},
                   {"credits", json::array({sports ? "Sports grounds and playgrounds: OpenStreetMap contributors, ODbL; models procedural" : "Building sites: OpenStreetMap contributors, ODbL; models procedural",
                                            "Rubber, clay, sand, earth, concrete, wood and brick: Poly Haven (polyhaven.com), CC0 1.0"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("%s:", layer.c_str());
    for (const auto& [k, n] : count) std::printf(" %zu %s,", n, k.c_str());
    std::printf(" %zu tiles, %.2f M triangles; %.1fs\n", r.tiles, double(r.triangles) / 1e6, timer.seconds());
    return 0;
}
}  // namespace

int runSports(const GroundsOptions& o) { return runGrounds(o, "sports"); }
int runSites(const GroundsOptions& o) { return runGrounds(o, "sites"); }

}  // namespace st
