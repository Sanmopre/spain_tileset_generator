// tiler industry: ports and industry, from the tables of the build step industry (fetch_core/build/industry.py), which decides what
// stands where: storage tanks, gas spheres, silos, cooling towers, cranes, container stacks, high masts (industry_objects), dykes,
// conveyors, pipes and crane rails (industry_lines), and paved yards (industry_areas). The shapes are in industry_models.cpp.
//
// Every tile has a mesh that is seen from far away and one for close up (stairs, railings, wheels, pipes), as the waterworks have.
// Containers are instanced copies of a few models. Floodlights carry the marks of lights.hpp, tall cranes the red warning lights.
#include "industry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numbers>

#include <mapbox/earcut.hpp>
#include "commands.hpp"
#include "landmarks.hpp"
#include "vectors.hpp"

namespace st {

namespace industry {
namespace {

using Ring = std::vector<Pt>;

std::vector<Thing> loadThings(const VectorFile& db) {
    std::vector<Thing> out;
    db.each("industry_objects", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
        Thing t;
        t.osmId = text(f, "osm_id"); t.kind = text(f, "kind"); t.design = text(f, "design");
        t.name = text(f, "name"); t.content = text(f, "content"); t.colour = text(f, "colour"); t.group = text(f, "grp");
        t.p = {g->toPoint()->getX(), g->toPoint()->getY()};
        t.radius = number(f, "radius", 0); t.length = number(f, "length", 0); t.width = number(f, "width", 0); t.height = number(f, "height", 0);
        t.heading = number(f, "heading", 0); t.pose = number(f, "pose", 0); t.estimated = number(f, "estimated", 0) > 0;
        out.push_back(std::move(t));
    });
    return out;
}

std::vector<Line> loadLines(const VectorFile& db) {
    std::vector<Line> out;
    db.each("industry_lines", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbLineString) return;
        Line t;
        t.osmId = text(f, "osm_id"); t.kind = text(f, "kind"); t.name = text(f, "name");
        t.content = text(f, "content"); t.group = text(f, "grp");
        t.width = number(f, "width", 1); t.height = number(f, "height", 1); t.estimated = number(f, "estimated", 0) > 0;
        t.p = pointsOf(g->toLineString());
        if (t.p.size() >= 2) out.push_back(std::move(t));
    });
    return out;
}

// What a thing covers, for the height of its foot: the middle, and points around.
double groundOf(DemCache& dem, const Thing& t) {
    const double a = t.heading * std::numbers::pi / 180;
    const Pt y{std::sin(a), std::cos(a)}, x{y[1], -y[0]};
    double w = t.radius, back = t.radius, front = t.radius;
    if (t.design == "ship_to_shore") w = t.width / 2, back = t.length, front = 0;
    else if (t.kind == "container_block" || t.design == "bullet" || t.design == "gantry" || t.design == "travel_lift" || t.design == "yard_gantry")
        w = std::max(1.0, (t.design == "yard_gantry" ? t.length : t.width) / 2), back = front = std::max(1.0, (t.design == "yard_gantry" ? t.width : t.length) / 2);
    else if (t.kind == "crane") w = back = front = 5;
    else if (t.kind == "process") w = kPlaceX / 2, back = front = kPlaceY / 2;
    else if (t.design == "cooling_cells") w = 5, back = front = t.length / 2;
    std::vector<double> z;
    for (double i : {-1.0, -0.5, 0.0, 0.5, 1.0})
        for (double j : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            const double u = i * w * 0.95, v = -back + (front + back) * j;
            if (const double g = dem.ell(t.p[0] + x[0] * u + y[0] * v, t.p[1] + x[1] * u + y[1] * v); std::isfinite(g)) z.push_back(g);
        }
    if (z.empty()) return NAN;
    std::nth_element(z.begin(), z.begin() + std::ptrdiff_t(z.size() / 2), z.end());
    return z[z.size() / 2];
}

// The part of a ring inside a square (Sutherland-Hodgman; holes and all, as the squares are far smaller than the yard).
Ring cut(Ring r, double x0, double y0, double x1, double y1) {
    for (int side = 0; side < 4 && !r.empty(); ++side) {
        const int k = side % 2;
        const double at = side == 0 ? x0 : side == 1 ? y0 : side == 2 ? x1 : y1;
        auto in = [&](const Pt& p) { return side < 2 ? p[size_t(k)] >= at : p[size_t(k)] <= at; };
        Ring out;
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt &a = r[i], &b = r[(i + 1) % r.size()];
            if (in(a)) out.push_back(a);
            if (in(a) != in(b)) {
                const double t = (at - a[size_t(k)]) / (b[size_t(k)] - a[size_t(k)]);
                Pt q{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
                q[size_t(k)] = at;
                out.push_back(q);
            }
        }
        r = std::move(out);
    }
    return r;
}

constexpr double kCell = 5;  // the paving lies under the roads (0.25 m and more) and over the ground (0.15 m)

// The paving of a yard in one square of kBlock metres: concrete, cut into cells that follow the ground.
}  // namespace

void pave(obj::Mesh& m, DemCache& dem, const Yard& y, long long bx, long long by) {
    obj::Part& p = m.part(kYard);
    const double a = y.heading * std::numbers::pi / 180, c = std::cos(a), s = std::sin(a);
    std::map<std::pair<long long, long long>, uint32_t> seen;
    for (int i = 0; i < int(kBlock / kCell); ++i)
        for (int j = 0; j < int(kBlock / kCell); ++j) {
            const double x0 = double(bx) * kBlock + i * kCell, y0 = double(by) * kBlock + j * kCell;
            std::vector<Ring> rings;
            for (size_t k = 0; k < y.rings.size(); ++k) {
                Ring q = cut(y.rings[k], x0, y0, x0 + kCell, y0 + kCell);
                if (q.size() >= 3) rings.push_back(std::move(q));
                else if (k == 0) break;
            }
            if (rings.empty()) continue;
            std::vector<uint32_t> at;
            for (const Ring& r : rings)
                for (const Pt& q : r) {
                    const double z = dem.ell(q[0], q[1]);
                    const double dx = dem.ell(q[0] + 2, q[1]) - dem.ell(q[0] - 2, q[1]), dy = dem.ell(q[0], q[1] + 2) - dem.ell(q[0], q[1] - 2);
                    const V3 n = std::isfinite(dx + dy) ? obj::unit({-dx / 4, -dy / 4, 1}) : V3{0, 0, 1};
                    // large patches of older and newer concrete
                    const double patch = std::sin(q[0] * 0.071 + 1.3 * std::sin(q[1] * 0.043)) * std::sin(q[1] * 0.059 + 1.7 * std::sin(q[0] * 0.031));
                    const float t = float(y.tone * (1 + 0.11 * patch));
                    auto [known, fresh] = seen.try_emplace({std::llround(q[0] * 1000), std::llround(q[1] * 1000)}, 0u);  // cells share their corners
                    if (fresh) known->second = m.vert(p, {q[0], q[1], (std::isfinite(z) ? z : 0) + kPaving}, n, {t, t * 0.985f, t * 0.95f}, {q[0] * c - q[1] * s, -(q[0] * s + q[1] * c)});
                    at.push_back(known->second);
                }
            for (Ring& r : rings) for (Pt& q : r) q = {q[0] - x0, q[1] - y0};
            const auto tri = mapbox::earcut<uint32_t>(rings);
            for (size_t k = 0; k + 2 < tri.size(); k += 3) {
                const V3 &A = p.pos[at[tri[k]]], &B = p.pos[at[tri[k + 1]]], &C = p.pos[at[tri[k + 2]]];
                const double area = (B[0] - A[0]) * (C[1] - A[1]) - (B[1] - A[1]) * (C[0] - A[0]);
                if (std::abs(area) < 1e-6) continue;
                if (area > 0) p.idx.insert(p.idx.end(), {at[tri[k]], at[tri[k + 1]], at[tri[k + 2]]});
                else p.idx.insert(p.idx.end(), {at[tri[k]], at[tri[k + 2]], at[tri[k + 1]]});
            }
        }
}


std::vector<Yard> loadYards(const VectorFile& db, const char* table) {
    std::vector<Yard> out;
    db.each(table, [&](const OGRFeature* f, const OGRGeometry* g) {
        const std::string kind = text(f, "kind");
        if (kind != "yard" && kind != "forecourt" && kind != "plaza") return;
        eachPolygon(g, [&](const OGRPolygon* p) {
            Yard y{ringsOf(p), number(f, "heading", 0), kind == "yard" ? 0.62 : 0.50};
            if (!y.rings.empty() && y.rings[0].size() >= 3) out.push_back(std::move(y));
        });
    });
    return out;
}

std::vector<std::vector<Ring>> pavedYards(const Workspace& ws) {
    std::vector<std::vector<Ring>> out;
    const VectorFile db(ws.db());
    for (const char* table : {"industry_areas", "motorway_areas"})
        for (Yard& y : loadYards(db, table)) out.push_back(std::move(y.rings));
    return out;
}

void setAllPictures(obj::LayerSpec& spec, const std::filesystem::path& textures) {
    if (!textures.empty() && fs::exists(textures / "industry" / "industry.json")) {
        spec.textureDir = textures;
        setPictures(spec, textures);
        const json made = readJsonFile(textures / "industry" / "industry.json").at("materials");
        for (const auto& [id, name] : {std::pair{kContainer, "container"}, {kCorrugated, "silo"}, {kTank, "tank"}, {kClad, "tank"}, {kPaint, "paint"}, {kShell, "shell"}}) {
            const json& t = made.at(name);
            spec.textures[id] = {"industry/" + t.at("file").get<std::string>(), "industry/" + t.at("normal_file").get<std::string>(),
                                 t.at("size_m").get<double>(), t.at("roughness").get<double>()};
        }
        if (fs::exists(textures / "waterworks" / "concrete.jpg")) spec.textures["concrete"] = {"waterworks/concrete.jpg", "waterworks/concrete_n.jpg", 2.0, 0.9};
        if (fs::exists(textures / "roads" / "concrete.jpg")) {
            spec.textures[kYard] = {"roads/concrete.jpg", "roads/concrete_n.jpg", 8.0, 0.9};
        }
    } else {
        setPictures(spec, {});
        std::printf("%s: no pictures in %s (tools/make_industry_textures.py): plain colours\n", spec.layer.c_str(), (textures / "industry").string().c_str());
    }
}

}  // namespace industry

int runIndustry(const IndustryOptions& o) {
    using namespace industry;
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    auto nothing = [&] {
        fs::remove_all(fs::absolute(o.out) / "industry");
        std::printf("industry: no tanks, silos, cranes or container yards in the workspace, layer not written\n");
        return 0;
    };
    const VectorFile db(ws.db());
    if (!db) return nothing();
    std::vector<Thing> things = loadThings(db);
    std::vector<Line> lines = loadLines(db);
    std::vector<Yard> yards = loadYards(db, "industry_areas");
    {
        const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "industry");
        std::erase_if(things, [&](const Thing& t) { return replaced.covers(t.p); });
        std::erase_if(lines, [&](const Line& l) { return replaced.covers(l.p[l.p.size() / 2]); });
    }
    Sampler sampler(ws);
    DemCache dem(sampler);
    std::erase_if(things, [&](Thing& t) { return !std::isfinite(t.ground = groundOf(dem, t)); });
    std::erase_if(lines, [&](Line& l) {
        for (const Pt& q : l.p) {
            const double z = dem.ell(q[0], q[1]);
            if (!std::isfinite(z)) return true;
            l.ground.push_back(z);
        }
        if (l.kind == "gallery")
            for (const Thing& t : things)
                if (t.kind == "silo" && t.group == l.group)
                    for (size_t i = 0; i + 1 < l.p.size(); ++i) {
                        const Pt d{l.p[i + 1][0] - l.p[i][0], l.p[i + 1][1] - l.p[i][1]};
                        const double len = std::max(1e-6, std::hypot(d[0], d[1])), u = ((t.p[0] - l.p[i][0]) * d[0] + (t.p[1] - l.p[i][1]) * d[1]) / len;
                        const double v = std::abs((t.p[0] - l.p[i][0]) * d[1] - (t.p[1] - l.p[i][1]) * d[0]) / len;
                        if (u > -0.5 && u < len + 0.5 && v < 1.0) { l.props.push_back({t.p, t.height}); break; }
                    }
        return false;
    });

    struct Item {
        int row;
        Pt anchor;
        std::function<void(obj::Mesh&, obj::Mesh&)> make;
    };
    std::vector<Item> items;
    struct Row { std::string osmId, kind, design, name, content; float height; bool estimated; };
    std::vector<Row> rows;
    std::map<std::string, size_t> count;

    obj::LayerSpec spec;
    const lights::Obstacles obstacles(ws);
    size_t lit = 0, boxes = 0;
    for (Thing& t : things) {
        t.lit = t.kind != "container_block" && obstacles.lit(t.p, t.top());
        lit += t.lit;
        if (t.lit) lamps(spec.lamps, t);
        if (t.kind == "container_block") for (const auto& bay : stacking(t)) for (int k : bay) boxes += size_t(k);
        ++count[t.kind];
        items.push_back({int(rows.size()), t.p, [&t](obj::Mesh& a, obj::Mesh& b) { emit(a, b, t); }});
        rows.push_back({t.osmId, t.kind, t.design, t.name, t.content, float(t.top()), t.estimated});
    }
    for (Line& l : lines) {
        if (l.kind != "dyke" && l.kind != "walkway") ++count[l.kind];
        const Pt mid{(l.p[(l.p.size() - 1) / 2][0] + l.p[l.p.size() / 2][0]) / 2, (l.p[(l.p.size() - 1) / 2][1] + l.p[l.p.size() / 2][1]) / 2};
        items.push_back({int(rows.size()), mid, [&l](obj::Mesh& a, obj::Mesh& b) { emit(a, b, l); }});
        rows.push_back({l.osmId, l.kind, l.kind, l.name, l.content, float(l.height), l.estimated});
    }
    for (const Yard& y : yards) {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const Pt& q : y.rings[0]) x0 = std::min(x0, q[0]), y0 = std::min(y0, q[1]), x1 = std::max(x1, q[0]), y1 = std::max(y1, q[1]);
        for (auto i = (long long)std::floor(x0 / kBlock); double(i) * kBlock < x1; ++i)
            for (auto j = (long long)std::floor(y0 / kBlock); double(j) * kBlock < y1; ++j) {
                const Ring part = cut(y.rings[0], double(i) * kBlock, double(j) * kBlock, double(i + 1) * kBlock, double(j + 1) * kBlock);
                if (part.size() < 3) continue;
                items.push_back({int(rows.size()), {(double(i) + 0.5) * kBlock, (double(j) + 0.5) * kBlock},
                                 [&y, i, j, &dem](obj::Mesh& a, obj::Mesh&) { pave(a, dem, y, i, j); }});
            }
        ++count["yard"];
        rows.push_back({"", "yard", "yard", "", "", 0.0f, true});
    }
    if (items.empty()) return nothing();

    spec.layer = spec.schemaId = "industry";
    spec.className = spec.label = "industry";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.detailError = o.detailError;
    spec.closeError = o.closeError;
    spec.farLevel = o.farLevel;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t i) { return items[i].anchor; };
    spec.featureOf = [&](size_t i) { return items[i].row; };
    spec.emit = [&](size_t i, obj::Mesh& m) { obj::Mesh rest; rest.feature = m.feature; items[i].make(m, rest); };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) { obj::Mesh rest; rest.feature = m.feature; items[i].make(rest, m); };
    spec.models = containerModels();
    for (const std::string& lamp : {kFlood, kCraneLamp, kPlantLamp, kPlantFlood}) spec.materials[lamp] = lampMaterial(lamp);
    spec.materials[kFlame] = flameMaterial();
    spec.textures[kFlame] = {"", "", 1.0, 1.0};  // no picture, but its coordinates: once round, and from the burner (0) to the tip (1)
    setAllPictures(spec, o.textures);
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"kind", {{"type", "STRING"}, {"description", "storage_tank, silo, gasometer, cooling_tower, crane, elevator, container_block, light_mast, yard, or a line: pipes, conveyor, dyke ..."}}},
                       {"design", {{"type", "STRING"}, {"description", "how it is drawn, e.g. floating_roof, sphere, steel_silo, ship_to_shore"}}},
                       {"height_m", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "the highest point above its foot"}}},
                       {"estimated", {{"type", "BOOLEAN"}, {"description", "placed by the pipeline because such places have it, not from the map"}}},
                       {"content", {{"type", "STRING"}}},
                       {"name", {{"type", "STRING"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& which) {
        std::vector<std::string> ids, kinds, designs, contents, names;
        std::vector<float> heights;
        std::vector<bool> est;
        for (int r : which) {
            const Row& w = rows[size_t(r)];
            ids.push_back(w.osmId); kinds.push_back(w.kind); designs.push_back(w.design); contents.push_back(w.content); names.push_back(w.name);
            heights.push_back(w.height); est.push_back(w.estimated);
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"kind", g.stringColumn(kinds)}, {"design", g.stringColumn(designs)},
                  {"height_m", g.floatColumn(heights)}, {"estimated", g.boolColumn(est)}};
        if (obj::anyText(contents)) p["content"] = g.stringColumn(contents);
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        return p;
    };
    spec.extras = {{"industry", count}, {"containers", boxes}, {"lit", lit},
                   {"credits", json::array({"Tanks, silos, cranes and yards: OpenStreetMap contributors, ODbL; models procedural",
                                            "Concrete: Poly Haven (polyhaven.com), CC0 1.0"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("industry:");
    for (const auto& [k, n] : count) std::printf(" %zu %s,", n, k.c_str());
    std::printf(" %zu containers, warning lights on %zu; %zu tiles, %.2f M triangles; %.1fs\n", boxes, lit, r.tiles, double(r.triangles) / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
