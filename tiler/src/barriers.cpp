// tiler barriers: OSM walls, fences, hedges and guard rails (barrier=*), standing on the DEM.
//
// Walls of plaster, brick, blockwork, stone, wood or sheet with copings and pillars (material=*), city walls with a walkway
// between two parapets and pointed merlons, retaining walls, diamond mesh on steel posts, railings, wires and boards on
// timber posts (fence_type=*), hedges, W-beam guard rails with sunk ends, and concrete safety barriers. Heights from height=* or
// the type (osm.py BARRIERS). Lines are sampled every 3 m and cut into pieces of about 80 m, one tile each; close up
// (detailError) a second, full version of the tile stands in place of the simple one.
#include <cmath>
#include <cstdio>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "fences.hpp"
#include "landmarks.hpp"
#include "objmesh.hpp"
#include "plots.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;

constexpr double kStep = 3.0;
constexpr int kPiece = 27;

struct Barrier : fences::Line {
    std::string osmId, kind, material, fenceType, name;
};

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}

uint32_t hash(const std::string& s) {
    uint32_t h = 2166136261u;
    for (unsigned char ch : s) h = (h ^ ch) * 16777619u;
    return h;
}

// Material of walls without a material tag: the workspace's region.wall_material (set by runBarriers).
std::string gWallMaterial = "plaster";

struct Look { std::string mat; Rgb wall; };
Look wallLook(const Barrier& b, const std::string& m) {
    const float v = 1 - 0.18f * float(b.tint);
    if (m == "brick") return {"brick", {0.60f * v, 0.50f * v, 0.45f * v}};
    if (m == "concrete" || m == "reinforced_concrete" || m == "concrete_block" || m == "cement_block") return {"concrete", {0.62f * v, 0.61f * v, 0.58f * v}};
    if (m == "stone" || m == "dry_stone" || m == "granite" || m == "limestone" || m == "sandstone" || m == "masonry") return {"stone", {0.66f * v, 0.61f * v, 0.53f * v}};
    if (m == "metal" || m == "steel" || m == "metal_sheet") return {"metal_sheet", {0.55f, 0.58f, 0.57f}};
    if (m == "wood") return {"wood", {0.55f * v, 0.47f * v, 0.39f * v}};
    if (m != gWallMaterial && gWallMaterial != "plaster") return wallLook(b, gWallMaterial);
    static const Rgb plasters[] = {{0.95f, 0.94f, 0.90f}, {0.90f, 0.82f, 0.68f}, {0.84f, 0.81f, 0.75f}, {0.85f, 0.70f, 0.52f}};
    return {"plaster", plasters[int(b.tint * 97) % 4]};
}

const Rgb kCoping{0.62f, 0.60f, 0.55f}, kZinc{0.48f, 0.50f, 0.50f}, kNetGreen{0.07f, 0.17f, 0.10f}, kTimber{0.21f, 0.165f, 0.12f};

// Places of things every `gap` metres that lie in this piece.
std::vector<double> places(const Barrier& b, double s0, double s1, double gap, double inset) {
    std::vector<double> out;
    for (const double s : fences::posts(inset, b.length() - inset, gap))
        if (s >= s0 && (s < s1 || s1 >= b.length() - 1e-6)) out.push_back(s);
    return out;
}

// A coping with sloping sides on a wall of half thickness t.
void coping(obj::Mesh& m, const fences::Path& p, const std::string& mat, double h, double t, const Rgb& c, double thick = 0.07) {
    fences::sweep(m, mat, p, {{t - 0.01, h - 0.01}, {t + 0.05, h - 0.01}, {t + 0.05, h + thick * 0.5}, {0, h + thick}, {-t - 0.05, h + thick * 0.5}, {-t - 0.05, h - 0.01}, {-t + 0.01, h - 0.01}}, c);
}

void wall(obj::Mesh& m, const Barrier& b, double s0, double s1, bool close) {
    const Look l = wallLook(b, b.material);
    const double h = b.height;
    if (l.mat == "metal_sheet") {
        fences::strip(m, b, "metal_sheet", s0, s1, 0.04, h, 0.012, l.wall);
        if (close)
            for (const double s : places(b, s0, s1, 2.5, 0.04)) fences::upright(m, b, "painted_metal", s, -0.3, h - 0.05, 0.035, {0.45f, 0.46f, 0.46f}, 4);
        return;
    }
    if (l.mat == "wood") {
        fences::strip(m, b, "wood", s0, s1, 0.05, h, 0.014, l.wall);
        if (!close) return;
        for (const double y : {0.35, h - 0.3}) fences::strip(m, b, "wood", s0, s1, y - 0.04, y + 0.04, 0.045, l.wall);
        for (const double s : places(b, s0, s1, 2.0, 0.05)) fences::upright(m, b, "wood", s, -0.3, h + 0.05, 0.05, l.wall, 4);
        return;
    }
    const double t = l.mat == "stone" ? 0.22 : l.mat == "brick" ? 0.12 : 0.10;
    if (l.mat == "stone" && close) {  // rough: the top and both faces go in and out
        const int n = std::max(2, int(std::ceil((s1 - s0) / 0.45)));
        const fences::Path whole = fences::path(b);
        std::vector<Pt> c;
        std::vector<double> z;
        for (int i = 0; i <= n; ++i) {
            const double s = s0 + (s1 - s0) * i / n;
            const fences::Path q = fences::cut(whole, s, std::min(s + 0.05, b.length()));
            const double way = 0.025 * std::sin(s * 3.7 + b.tint * 9) + 0.02 * std::sin(s * 9.1 + b.tint * 31);
            c.push_back({q.c[0][0] + q.n[0][0] * way, q.c[0][1] + q.n[0][1] * way});
            z.push_back(q.z[0] + 0.035 * std::sin(s * 5.3 + b.tint * 17) + 0.03 * std::sin(s * 12.7 + b.tint * 5));
        }
        const fences::Path p = fences::path(c, z, s0);
        fences::sweep(m, "stone", p, {{t + 0.05, -0.4}, {t + 0.02, h * 0.5}, {t - 0.02, h - 0.06}, {t - 0.09, h}, {-t + 0.09, h}, {-t + 0.02, h - 0.06}, {-t - 0.02, h * 0.5}, {-t - 0.05, -0.4}}, l.wall, true, true);
        return;
    }
    fences::strip(m, b, l.mat, s0, s1, -0.4, h, t, l.wall);
    if (!close || l.mat == "stone") return;
    coping(m, fences::cut(fences::path(b), s0, s1), l.mat == "brick" ? "brick" : "concrete", h, t, l.mat == "brick" ? l.wall : kCoping);
    if (l.mat == "plaster") {  // a plinth, darker from the splashes of the rain
        fences::strip(m, b, "plaster", s0, s1, -0.3, 0.28, t + 0.012, {l.wall[0] * 0.62f, l.wall[1] * 0.60f, l.wall[2] * 0.57f});
        return;
    }
    for (const double s : places(b, s0, s1, 4.0, t + 0.06)) {  // piers of brick and blockwork walls
        const fences::Spot q = fences::at(b, s);
        m.box(l.mat, {q.p[0], q.p[1], q.z - 0.4}, q.dir, 0.18, t + 0.07, h + 0.47, l.wall);
        m.box("concrete", {q.p[0], q.p[1], q.z + h + 0.07}, q.dir, 0.22, t + 0.11, 0.06, kCoping, true);
    }
}

// A walkway between two parapets; merlons with pointed caps on both.
void cityWall(obj::Mesh& m, const Barrier& b, double s0, double s1, bool close) {
    const Look l = wallLook(b, b.material.empty() ? "stone" : b.material);
    const double h = b.height, walk = std::max(h - 1.1, h * 0.7), t = 1.1, w = 0.24;
    const fences::Path p = fences::cut(fences::path(b), s0, s1);
    // (a foot that spreads, both parapets, the walkway)
    fences::sweep(m, l.mat, p, {{t + 0.28, -0.6}, {t + 0.06, std::min(1.4, h * 0.3)}, {t, h}, {t - 2 * w, h}, {t - 2 * w, walk}, {-t + 2 * w, walk}, {-t + 2 * w, h}, {-t, h}, {-t - 0.06, std::min(1.4, h * 0.3)}, {-t - 0.28, -0.6}}, l.wall);
    if (close)
        for (const double side : {1.0, -1.0})
            fences::sweep(m, l.mat, p, {{side * (t - w) + w + 0.04, h - 0.02}, {side * (t - w) + w + 0.04, h + 0.06}, {side * (t - w) - w - 0.04, h + 0.06}, {side * (t - w) - w - 0.04, h - 0.02}}, l.wall);
    const double top = close ? 0.06 : 0.0;
    for (const double s : places(b, s0, s1, 1.7, 0.5)) {
        const fences::Spot q = fences::at(b, s);
        for (const double side : {1.0, -1.0}) {
            const V3 o{q.p[0] - q.dir[1] * side * (t - w), q.p[1] + q.dir[0] * side * (t - w), q.z + h + top - 0.05};
            m.box(l.mat, o, q.dir, 0.45, w, 0.85, l.wall);
            if (!close) continue;
            const V3 peak{o[0], o[1], o[2] + 1.18};
            V3 k[4];
            const double sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};
            for (int i = 0; i < 4; ++i)
                k[i] = {o[0] + q.dir[0] * 0.49 * sx[i] - q.dir[1] * (w + 0.04) * sy[i], o[1] + q.dir[1] * 0.49 * sx[i] + q.dir[0] * (w + 0.04) * sy[i], o[2] + 0.84};
            for (int i = 0; i < 4; ++i) m.tri(l.mat, k[i], k[(i + 1) % 4], peak, l.wall);
            m.quad(l.mat, k[3], k[2], k[1], k[0], l.wall);
        }
    }
}

// W-beam on posts 4 m apart; at the ends of long lines it goes down into the ground.
void guardRail(obj::Mesh& m, const Barrier& b, double s0, double s1, bool close) {
    fences::Path p = fences::cut(fences::path(b), s0, s1);
    const double n = b.length();
    const bool sunk = n > 16;
    auto top = [&](double s) { return sunk ? b.height * std::min({1.0, s / 5 - 0.12, (n - s) / 5 - 0.12}) : b.height; };
    for (size_t i = 0; i < p.s.size(); ++i) p.z[i] += top(p.s[i]) - 0.31;
    const double d = -0.10;  // the beam hangs on the right of the posts, where the road is
    if (close) {
        const std::vector<Pt> w{{d - 0.02, 0}, {d - 0.081, 0.045}, {d - 0.081, 0.095}, {d, 0.140}, {d, 0.170}, {d - 0.081, 0.215}, {d - 0.081, 0.265}, {d - 0.02, 0.31}};
        std::vector<Pt> front(w.rbegin(), w.rend()), back = w;
        for (Pt& q : back) q[0] += 0.004;
        fences::sweep(m, "steel", p, front, kZinc, false);
        fences::sweep(m, "steel", p, back, {0.50f, 0.52f, 0.52f}, false);
    } else {
        fences::sweep(m, "steel", p, {{d, 0}, {d, 0.31}, {d - 0.07, 0.28}, {d - 0.07, 0.03}}, kZinc, false);
    }
}
void guardPosts(obj::Mesh& m, const Barrier& b, double s0, double s1) {
    const double n = b.length();
    for (const double s : places(b, s0, s1, 4.0, n > 16 ? 5.7 : 0.3)) {
        const fences::Spot q = fences::at(b, s);
        m.model("guard_post", {q.p[0], q.p[1], q.z}, {q.dir[1], -q.dir[0]}, {1, float(b.height / 0.75), 1});
    }
}

void emit(const Barrier& b, size_t i0, size_t i1, obj::Mesh& m, bool close) {
    const std::string &k = b.kind, &f = b.fenceType;
    const double s0 = b.s[i0], s1 = b.s[i1], h = b.height;
    if (k == "city_wall") return cityWall(m, b, s0, s1, close);
    if (k == "wall") return wall(m, b, s0, s1, close);
    if (k == "retaining_wall") {
        const Look l = wallLook(b, b.material.empty() ? "stone" : b.material);
        fences::strip(m, b, l.mat, s0, s1, -0.6, h, 0.2, l.wall);
        if (close) coping(m, fences::cut(fences::path(b), s0, s1), "concrete", h, 0.2, kCoping, 0.09);
        return;
    }
    if (k == "jersey_barrier") {  // elements of 6 m
        const double t = 0.30, top = 0.09;
        const fences::Path whole = fences::path(b);
        const std::vector<Pt> sec = close ? std::vector<Pt>{{t, -0.1}, {t, 0.075}, {t - 0.12, 0.30}, {top, h - 0.02}, {top - 0.02, h}, {-top + 0.02, h}, {-top, h - 0.02}, {-t + 0.12, 0.30}, {-t, 0.075}, {-t, -0.1}}
                                          : std::vector<Pt>{{t, -0.1}, {t - 0.12, 0.30}, {top, h}, {-top, h}, {-t + 0.12, 0.30}, {-t, -0.1}};
        if (!close) return fences::sweep(m, "concrete#smooth", fences::cut(whole, s0, s1), sec, {0.44f, 0.43f, 0.41f});
        for (double s = std::floor(s0 / 6) * 6; s < s1 - 0.05; s += 6) {
            const double a = std::max(s, s0), e = std::min(s + 6, s1);
            const float v = 0.40f + 0.09f * float((int(s / 6) * 37 % 11) / 11.0);
            if (e - a > 0.1) fences::sweep(m, "concrete#smooth", fences::cut(whole, a + (a == s ? 0.012 : 0), e - (e == s + 6 ? 0.012 : 0)), sec, {v, v * 0.98f, v * 0.93f});
        }
        return;
    }
    if (k == "hedge") return close ? fences::hedge(m, b, s0, s1, 0.40) : fences::strip(m, b, "vegetation", s0, s1, -0.2, h, 0.38, {0.10f, 0.19f, 0.075f});
    if (k == "guard_rail") return guardRail(m, b, s0, s1, close);

    // fences
    const bool wires = f == "wire" || f == "barbed_wire" || f == "electric" || f == "pole";
    if (wires || f == "split_rail" || f == "post_and_rail" || (f.empty() && b.material == "wood") || f == "wood" || f == "roundpole") {
        const int n = wires ? 4 : h > 1.3 ? 3 : 2;
        for (const double s : places(b, s0, s1, wires ? 3.0 : 2.2, 0.07)) {
            const fences::Spot q = fences::at(b, s);
            const double r = 0.055 + 0.01 * std::sin(s * 7.1), lean = 0.03 * std::sin(s * 3.3);
            m.column("wood#round", {q.p[0], q.p[1], q.z - 0.3}, {q.p[0] + lean, q.p[1] + lean, q.z + h + 0.05}, r, r * 0.9, kTimber, close ? 8 : 4);
        }
        for (int i = 0; i < n; ++i) {
            const double y = wires ? 0.25 + (h - 0.3) * i / (n - 1) : h * (i + 0.9) / n - 0.05;
            if (wires) { if (close || i % 2) fences::rail(m, b, "steel", s0, s1, y, close ? 0.0025 : 0.004, {0.45f, 0.45f, 0.44f}, 3); }
            else fences::rail(m, b, "wood#round", s0, s1, y, 0.045, kTimber, close ? 7 : 4);
        }
        return;
    }
    if (f == "paling" || f == "picket" || f == "slatted" || f == "panel" || f == "corrugated_metal" || f == "metal_sheet") {
        Barrier w = b;
        w.material = f == "corrugated_metal" || f == "metal_sheet" ? "metal" : f == "panel" && b.material != "wood" ? "concrete" : "wood";
        return wall(m, w, s0, s1, close);
    }
    if (f == "railing" || f == "bars" || f == "metal" || f == "metal_bars" || f == "wrought_iron" || f == "metal_railing" || f == "spear") {
        static const Rgb paints[] = {{0.03f, 0.03f, 0.035f}, {0.04f, 0.10f, 0.06f}, {0.16f, 0.17f, 0.18f}};
        const Rgb c = paints[int(b.tint * 97) % 3];
        for (const double y : {0.12, h - 0.10}) fences::rail(m, b, "painted_metal", s0, s1, y, 0.02, c);
        for (const double s : places(b, s0, s1, 2.4, 0.04)) fences::upright(m, b, "painted_metal", s, -0.3, h, 0.03, c, 4);
        for (double s = std::ceil(s0 / 0.12) * 0.12; s < s1; s += close ? 0.12 : 0.48) fences::upright(m, b, "painted_metal", s, 0.12, h, 0.009, c, close ? 4 : 3);
        return;
    }
    fences::chainLink(m, b, s0, s1, b.tint < 0.45 ? kNetGreen : kZinc, close);
}

}  // namespace

int runBarriers(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    gWallMaterial = ws.region.wallMaterial;
    std::vector<Barrier> bars;
    Sampler sampler(ws);
    DemCache dem(sampler);
    std::map<std::string, size_t> perKind;
    {
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* l = db->GetLayerByName("osm_barriers");
        if (!l) {
            GDALClose(db);
            fs::remove_all(fs::absolute(o.out) / "barriers");
            std::printf("barriers: no osm_barriers layer (re-run the fetcher's build step osm), layer not written\n");
            return 0;
        }
        const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "barriers");
        for (auto& f : *l) {
            OGRGeometry* g = f->GetGeometryRef();
            if (!g) continue;
            std::vector<const OGRLineString*> parts;
            if (wkbFlatten(g->getGeometryType()) == wkbLineString) parts.push_back(g->toLineString());
            else if (wkbFlatten(g->getGeometryType()) == wkbMultiLineString)
                for (auto* p : *g->toMultiLineString()) parts.push_back(p);
            for (const OGRLineString* whole : parts) {
                std::vector<LandmarkFootprints::Pt> line;
                for (int i = 0; i < whole->getNumPoints(); ++i) line.push_back({whole->getX(i), whole->getY(i)});
                for (const auto& ls : replaced.outside(line)) {
                Barrier b;
                b.osmId = text(f.get(), "osm_id");
                b.kind = text(f.get(), "barrier");
                b.material = text(f.get(), "material");
                b.fenceType = text(f.get(), "fence_type");
                b.name = text(f.get(), "name");
                const int hi = f->GetFieldIndex("height");
                b.height = hi >= 0 && f->IsFieldSetAndNotNull(hi) ? f->GetFieldAsDouble(hi) : 1.5;
                b.tint = double(hash(b.osmId) % 1009) / 1009;
                if (!fences::survey(b, ls, kStep, dem)) continue;
                ++perKind[b.kind];
                bars.push_back(std::move(b));
                }
            }
        }
        GDALClose(db);
    }
    struct Item {
        int bar;
        size_t i0, i1;
    };
    std::vector<Item> items;
    for (int bi = 0; bi < int(bars.size()); ++bi)
        for (size_t i0 = 0; i0 + 1 < bars[bi].c.size(); i0 += kPiece)
            items.push_back({bi, i0, std::min(i0 + kPiece, bars[bi].c.size() - 1)});
    if (items.empty()) {
        fs::remove_all(fs::absolute(o.out) / "barriers");
        std::printf("barriers: none in the workspace, layer not written\n");
        return 0;
    }
    obj::LayerSpec spec;
    spec.layer = "barriers";
    spec.schemaId = "barriers";
    spec.className = "barrier";
    spec.label = "barrier";
    spec.contentLevel = o.contentLevel;
    spec.farLevel = 15;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t i) { return bars[items[i].bar].c[(items[i].i0 + items[i].i1) / 2]; };
    spec.featureOf = [&](size_t i) { return items[i].bar; };
    const models::Library library = models::Library::load(o.assets / "models.json");
    spec.library = &library;
    spec.textureDir = o.textures;
    spec.textures = plots::textures(o.textures, {"plaster", "stone", "concrete", "brick", "wood", "metal_sheet", "vegetation", "vegetation#sprig", "wire_mesh#chain"});
    spec.models = {{"sprig", "vegetation#sprig", fences::sprig()}};
    spec.detailError = o.detailError;
    spec.detailReplaces = true;
    spec.emit = [&](size_t i, obj::Mesh& m) {
        const Barrier& b = bars[items[i].bar];
        emit(b, items[i].i0, items[i].i1, m, false);
        if (b.kind == "guard_rail") guardPosts(m, b, b.s[items[i].i0], b.s[items[i].i1]);
    };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) {
        const Barrier& b = bars[items[i].bar];
        emit(b, items[i].i0, items[i].i1, m, true);
        if (b.kind == "hedge") fences::hedgeLeaves(m, b, b.s[items[i].i0], b.s[items[i].i1], 0, 0.40);
    };
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"barrier", {{"type", "STRING"}, {"description", "OSM barrier=*"}}},
                       {"height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m, tagged or the type's default"}}},
                       {"material", {{"type", "STRING"}}},
                       {"name", {{"type", "STRING"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, kinds, mats, names;
        std::vector<float> hs;
        for (int r : rows) {
            ids.push_back(bars[r].osmId); kinds.push_back(bars[r].kind); mats.push_back(bars[r].material);
            names.push_back(bars[r].name); hs.push_back(float(bars[r].height));
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"barrier", g.stringColumn(kinds)}, {"height", g.floatColumn(hs)}};
        if (obj::anyText(mats)) p["material"] = g.stringColumn(mats);
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        return p;
    };
    json counts = json::object();
    for (auto& [k, n] : perKind) counts[k] = n;
    spec.extras = {{"barriers", bars.size()}, {"by_type", counts},
                   {"credits", json::array({"Barriers: OpenStreetMap contributors, ODbL; textures Poly Haven, CC0"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("barriers: %zu lines;", bars.size());
    for (auto& [k, n] : perKind) std::printf(" %s %zu;", k.c_str(), n);
    std::printf(" %zu tiles, %.2f M triangles; %.1fs\n", r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
