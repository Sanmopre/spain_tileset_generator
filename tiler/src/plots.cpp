// tiler plots: what closes the plots of houses, flats, workshops, schools and farms: walls, railings, fences, hedges and
// gates along the plot lines of the cadastre (the build step plots, which decides where and what; barriers mapped in OSM are the
// layer barriers).
//
// A border is a line on the ground with its plot on the left. Close up (detailError) railings get all their bars, meshes their
// wires and hedges their leaves; from further away stand the walls, posts, rails and the body of the hedge.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "fences.hpp"
#include "landmarks.hpp"
#include "plots.hpp"

namespace st {

namespace {

using obj::Mesh;
using obj::Pt;
using obj::Rgb;
using obj::V3;
using fences::at;
using fences::posts;
using fences::rail;
using fences::Spot;
using fences::strip;
using fences::upright;

struct Border : fences::Line {         // (points at most kStep apart)
    std::string id, ref, side, use, kind, style, piece;
};
constexpr double kStep = 2.0;
constexpr double kPillar = 0.17;     // half width

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}
double number(OGRFeature* f, const char* name, double fallback) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsDouble(i) : fallback;
}

struct Look { std::string mat; Rgb wall, cap, metal; };
Look lookOf(const Border& b) {
    static const Rgb plasters[] = {{0.98f, 0.97f, 0.93f}, {0.95f, 0.88f, 0.74f}, {0.93f, 0.80f, 0.62f}, {0.90f, 0.86f, 0.80f}, {0.88f, 0.70f, 0.56f}};
    static const Rgb metals[] = {{0.03f, 0.03f, 0.035f}, {0.04f, 0.10f, 0.06f}, {0.80f, 0.80f, 0.78f}, {0.14f, 0.07f, 0.04f}, {0.16f, 0.17f, 0.18f}};
    const int k = int(b.tint * 997);
    Look l;
    l.metal = metals[k % 5];
    l.cap = {0.72f, 0.69f, 0.63f};
    if (b.style == "stone" || (b.side == "front" && k % 7 < 3 && b.use != "industry")) l.mat = "stone", l.wall = {0.92f, 0.88f, 0.82f};
    else if (b.use == "industry" || b.style == "wall_mesh") l.mat = "concrete", l.wall = {0.85f, 0.84f, 0.80f};
    else l.mat = "plaster", l.wall = plasters[k % 5];
    return l;
}

void pillar(Mesh& m, const Border& b, const Look& l, double s, double h, double half = kPillar) {
    const Spot q = at(b, s);
    m.box(l.mat, {q.p[0], q.p[1], q.z - 0.4}, q.dir, half, half, h + 0.4, l.wall);
    m.box("concrete", {q.p[0], q.p[1], q.z + h}, q.dir, half + 0.04, half + 0.04, 0.07, l.cap, true);
}
// Upright bars between two rails; `detail`: the ones that show from nearby only (three of four).
void bars(Mesh& m, const Border& b, double s0, double s1, double lo, double hi, const Rgb& c, bool detail) {
    const int n = std::max(1, int(std::round((s1 - s0) / 0.12)));
    for (int i = 1; i < n; ++i)
        if ((i % 4 != 0) == detail) upright(m, b, "painted_metal", s0 + (s1 - s0) * i / n, lo, hi, 0.009, c, 3);
}
void railing(Mesh& m, const Border& b, double s0, double s1, double lo, double hi, const Rgb& c, bool detail) {
    if (!detail) {
        rail(m, b, "painted_metal", s0, s1, lo, 0.02, c);
        rail(m, b, "painted_metal", s0, s1, hi - 0.10, 0.02, c);
    }
    bars(m, b, s0, s1, lo, hi, c, detail);
}
// Welded mesh on steel posts: one sheet with a picture of the wires.
void mesh(Mesh& m, const Border& b, double s0, double s1, double lo, double hi, const Rgb& c, bool detail) {
    if (detail) {
        for (const double h : {lo, (lo + hi) / 2}) rail(m, b, "painted_metal", s0, s1, h, 0.004, c, 3);
        return;
    }
    fences::net(m, b, "wire_mesh#welded", s0, s1, lo, hi, c);
    rail(m, b, "painted_metal", s0, s1, hi, 0.012, c, 3);
    for (const double s : posts(s0 + 0.03, s1 - 0.03, 2.6)) upright(m, b, "painted_metal", s, -0.3, hi + 0.04, 0.024, c, 6);
}

void gate(Mesh& m, const Border& b, const Look& l, bool detail) {
    const double n = b.length(), h = std::min(b.height, 2.2) - 0.05;
    double z = -1e300;
    for (const double g : b.ground) z = std::max(z, g);
    Border flat = b;                                    // a gate is level: on the higher end of its opening
    for (double& g : flat.ground) g = z;
    const bool car = b.piece == "car_gate", wood = b.use == "farm";
    const bool solid = !wood && (b.style == "wall" || b.style == "sheet" || b.style == "stone" || (b.style.starts_with("wall_hedge") && b.tint < 0.7));
    const double s0 = 0.03, s1 = n - 0.03, lo = 0.07;
    const std::string mat = wood ? "wood" : "painted_metal";
    const Rgb c = wood ? Rgb{0.42f, 0.30f, 0.20f} : l.metal;
    if (detail) {
        if (!solid && !wood) bars(m, flat, s0, s1, lo, h, c, true);
        if (!car) {  // the handle
            const Spot q = at(flat, s1 - 0.10);
            for (const double side : {-0.055, 0.055})
                m.box("steel", {q.p[0] - q.dir[1] * side, q.p[1] + q.dir[0] * side, z + 1.0}, q.dir, 0.06, 0.01, 0.022, {0.7f, 0.7f, 0.7f}, true);
        }
        return;
    }
    for (const double s : {s0 + 0.025, s1 - 0.025}) upright(m, flat, mat, s, lo, h, 0.025, c, 4);
    for (const double y : {lo + 0.025, h - 0.025}) rail(m, flat, mat, s0, s1, y, 0.032, c);
    if (wood) {
        for (double y = lo + 0.3; y < h - 0.15; y += 0.28) rail(m, flat, mat, s0, s1, y, 0.035, c);
        return;
    }
    if (solid) {  // slats
        const int k = int((h - lo - 0.1) / 0.14);
        for (int i = 0; i < k; ++i) strip(m, flat, mat, s0 + 0.04, s1 - 0.04, lo + 0.055 + i * 0.14, lo + 0.055 + i * 0.14 + 0.132, 0.012, c);
    } else {
        strip(m, flat, mat, s0 + 0.04, s1 - 0.04, lo + 0.04, lo + 0.45, 0.008, c);
        bars(m, flat, s0, s1, lo, h, c, false);
    }
}

void emit(const Border& b, double s0, double s1, Mesh& m, bool detail) {
    const Look l = lookOf(b);
    const double h = b.height, n = b.length();
    if (b.piece == "hedge") return detail ? fences::hedgeLeaves(m, b, s0, s1, 0) : fences::hedge(m, b, s0, s1);
    if (b.piece != "run") return gate(m, b, l, detail);
    const std::string& k = b.style;
    const bool walled = k == "wall" || k.starts_with("wall_");
    if (walled && n < 0.6) {  // between two gates
        if (!detail) pillar(m, b, l, n / 2, h, std::min(kPillar, n / 2));
        return;
    }
    // pillars at both ends and in between (not in the middle of long plain walls)
    const bool pillars = walled && b.side == "front" && k != "wall_mesh";
    const std::vector<double> at0 = pillars ? posts(kPillar, n - kPillar, k == "wall" ? 7.0 : 3.4) : std::vector<double>{};
    if (pillars && !detail)
        for (const double s : at0)
            if (s >= s0 && (s < s1 || (s1 == n && s <= s1))) pillar(m, b, l, s, h);
    // a function for every bay between two pillars, or for the whole piece
    auto bays = [&](auto fn) {
        if (!pillars) return fn(s0, s1);
        for (size_t i = 0; i + 1 < at0.size(); ++i) {
            const double a = std::max(at0[i] + kPillar, s0), e = std::min(at0[i + 1] - kPillar, s1);
            if (e - a > 0.05) fn(a, e);
        }
    };
    if (walled) {
        const double low = k == "wall" ? h - 0.06 : k == "wall_mesh" ? std::min(1.0, h - 0.7) : k == "wall_hedge" ? 0.9 : 0.75;
        if (!detail) {
            strip(m, b, l.mat, s0, s1, -0.4, low, 0.10, l.wall);
            bays([&](double a, double e) { strip(m, b, "concrete", a, e, low, low + 0.05, 0.13, l.cap); });
        }
        if (k == "wall_railing") bays([&](double a, double e) { railing(m, b, a, e, low + 0.12, h - 0.05, l.metal, detail); });
        if (k == "wall_mesh") mesh(m, b, s0, s1, low + 0.07, h, {0.10f, 0.22f, 0.14f}, detail);
    } else if (k.starts_with("railing")) {
        if (!detail) {
            strip(m, b, "concrete", s0, s1, -0.3, 0.12, 0.09, l.cap);
            for (const double s : posts(0.04, n - 0.04, 2.5))
                if (s >= s0 && s <= s1) upright(m, b, "painted_metal", s, 0.1, h, 0.03, l.metal, 4);
        }
        railing(m, b, s0, s1, 0.22, h - 0.02, l.metal, detail);
    } else if (k.starts_with("mesh")) {
        mesh(m, b, s0, s1, 0.05, h, {0.10f, 0.22f, 0.14f}, detail);
    } else if (k == "sheet") {
        if (detail) return;
        strip(m, b, "metal_sheet", s0, s1, 0.05, h, 0.015, {0.45f, 0.50f, 0.50f});
        for (const double s : posts(0.05, n - 0.05, 2.5))
            if (s >= s0 && s <= s1) upright(m, b, "steel", s, -0.3, h + 0.05, 0.04, {0.45f, 0.46f, 0.46f}, 4);
    } else if (k == "stone") {
        if (!detail) strip(m, b, "stone", s0, s1, -0.3, h, 0.24, l.wall);
    } else {  // wood_mesh: timber posts with wires
        if (!detail)
            for (const double s : posts(0.06, n - 0.06, 3.0))
                if (s >= s0 && s <= s1) {
                    const Spot q = at(b, s);
                    m.column("wood", {q.p[0], q.p[1], q.z - 0.3}, {q.p[0], q.p[1], q.z + h}, 0.05, 0.045, {0.40f, 0.31f, 0.23f}, 7);
                }
        const int wires = 5;
        for (int i = 0; i < wires; ++i)
            if ((i % 2 == 1) == detail) rail(m, b, "steel", s0, s1, 0.18 + (h - 0.25) * i / (wires - 1), detail ? 0.002 : 0.004, {0.5f, 0.5f, 0.5f}, 3);
    }
}

}  // namespace

int runPlots(const PlotsOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    std::vector<Border> all;
    Sampler sampler(ws);
    DemCache dem(sampler);
    std::map<std::string, size_t> perStyle;
    double metres = 0;
    {
        GDALDataset* db = GDALDataset::FromHandle(GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* l = db->GetLayerByName("plot_borders");
        if (!l) {
            GDALClose(db);
            fs::remove_all(fs::absolute(o.out) / "plots");
            std::printf("plots: no plot_borders (build step plots, needs the plots of the cadastre), layer not written\n");
            return 0;
        }
        const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "plots");
        for (auto& f : *l) {
            const OGRGeometry* g = f->GetGeometryRef();
            if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString) continue;
            const OGRLineString* whole = g->toLineString();
            std::vector<Pt> line;
            for (int i = 0; i < whole->getNumPoints(); ++i) line.push_back({whole->getX(i), whole->getY(i)});
            Border b;
            b.id = text(f.get(), "id"); b.ref = text(f.get(), "ref"); b.side = text(f.get(), "side"); b.use = text(f.get(), "use");
            b.kind = text(f.get(), "barrier"); b.style = text(f.get(), "style"); b.piece = text(f.get(), "piece");
            b.height = number(f.get(), "height", 1.8); b.tint = number(f.get(), "tint", 0.5);
            const auto pieces = replaced.outside(line);
            if (b.piece != "run" && b.piece != "hedge" && (pieces.size() != 1 || pieces[0].size() != line.size())) continue;  // no half gates
            for (const auto& piece : pieces) {
                Border q = b;
                for (const Pt& p : piece) {
                    if (!q.c.empty()) {
                        const Pt a = q.c.back();
                        const double d = std::hypot(p[0] - a[0], p[1] - a[1]);
                        if (d < 0.02) continue;
                        const int k = int(std::ceil(d / kStep));
                        for (int j = 1; j < k; ++j) q.c.push_back({a[0] + (p[0] - a[0]) * j / k, a[1] + (p[1] - a[1]) * j / k});
                    }
                    q.c.push_back(p);
                }
                if (q.c.size() < 2) continue;
                bool ok = true;
                double s = 0;
                for (size_t i = 0; i < q.c.size() && ok; ++i) {
                    if (i) s += std::hypot(q.c[i][0] - q.c[i - 1][0], q.c[i][1] - q.c[i - 1][1]);
                    q.s.push_back(s);
                    q.ground.push_back(dem.ell(q.c[i][0], q.c[i][1]));
                    ok = std::isfinite(q.ground.back());
                }
                if (!ok) continue;
                metres += b.piece == "hedge" ? 0 : s;
                ++perStyle[b.piece == "run" ? b.style : b.piece];
                all.push_back(std::move(q));
            }
        }
        GDALClose(db);
    }
    struct Item { int border; double s0, s1; };
    std::vector<Item> items;
    for (int i = 0; i < int(all.size()); ++i) {
        const double n = all[size_t(i)].length();
        const int k = std::max(1, int(std::ceil(n / 60)));
        for (int j = 0; j < k; ++j) items.push_back({i, n * j / k, j + 1 == k ? n : n * (j + 1) / k});
    }
    if (items.empty()) {
        fs::remove_all(fs::absolute(o.out) / "plots");
        std::printf("plots: no closed plots in the workspace, layer not written\n");
        return 0;
    }
    obj::LayerSpec spec;
    spec.layer = "plots";
    spec.schemaId = "plots";
    spec.className = "plot_border";
    spec.label = "plot_border";
    spec.contentLevel = o.contentLevel;
    spec.farLevel = 15;
    spec.viewError = o.viewError;
    spec.detailError = o.detailError;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.textureDir = o.textures;
    spec.textures = plots::textures(o.textures, {"plaster", "stone", "concrete", "vegetation", "vegetation#sprig", "wire_mesh#welded", "metal_sheet"});
    spec.models = {{"sprig", "vegetation#sprig", fences::sprig()}};
    spec.anchor = [&](size_t i) { return at(all[size_t(items[i].border)], (items[i].s0 + items[i].s1) / 2).p; };
    spec.featureOf = [&](size_t i) { return items[i].border; };
    spec.emit = [&](size_t i, Mesh& m) { emit(all[size_t(items[i].border)], items[i].s0, items[i].s1, m, false); };
    spec.emitDetail = [&](size_t i, Mesh& m) { emit(all[size_t(items[i].border)], items[i].s0, items[i].s1, m, true); };
    spec.classProps = {{"plot", {{"type", "STRING"}, {"description", "cadastral reference of the plot"}}},
                       {"barrier", {{"type", "STRING"}, {"description", "wall, fence, hedge or gate (estimated: only the line is known)"}}},
                       {"style", {{"type", "STRING"}}},
                       {"use", {{"type", "STRING"}, {"description", "house, terrace, flats, industry, public or farm"}}},
                       {"height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m, estimated"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> refs, kinds, styles, uses;
        std::vector<float> hs;
        for (int r : rows) {
            const Border& b = all[size_t(r)];
            refs.push_back(b.ref); kinds.push_back(b.kind); styles.push_back(b.style); uses.push_back(b.use); hs.push_back(float(b.height));
        }
        return json{{"plot", g.stringColumn(refs)}, {"barrier", g.stringColumn(kinds)}, {"style", g.stringColumn(styles)}, {"use", g.stringColumn(uses)},
                    {"height", g.floatColumn(hs)}};
    };
    json counts = json::object();
    for (auto& [k, n] : perStyle) counts[k] = n;
    spec.extras = {{"borders", all.size()}, {"by_style", counts}, {"credits", json::array({"Plot lines: the cadastre; walls, fences and hedges procedural"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("plots: %zu pieces, %.1f km;", all.size(), metres / 1000);
    for (auto& [k, n] : perStyle) std::printf(" %s %zu;", k.c_str(), n);
    std::printf(" %zu tiles, %.2f M triangles; %.1fs\n", r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
