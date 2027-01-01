// tiler ships: the ships of the table `ships`, which the build step industry writes (fetch_core/build/ships.py). A layer of its own, so that
// a client with ships of its own can do without these. The shapes are in ship_models.cpp.
#include "ships.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

#include "commands.hpp"
#include "landmarks.hpp"
#include "vectors.hpp"

namespace st {

namespace {

json lampOfShips() {
    lights::Light l{"light_ship", {1.0f, 0.88f, 0.66f}, 5.0, "port/ships", {0, 0}, {}, {0, 0, 0}, "night", 0.35};
    json m = lights::material(l);
    m["name"] = ships::kShipLamp;
    m["extras"]["surface_material"] = "light";
    return m;
}

}  // namespace

int runShips(const IndustryOptions& o) {
    using namespace ships;
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    auto nothing = [&] {
        fs::remove_all(fs::absolute(o.out) / "ships");
        std::printf("ships: none in the workspace, layer not written\n");
        return 0;
    };
    const VectorFile db(ws.db());
    if (!db) return nothing();
    std::vector<Ship> all;
    std::vector<bool> sea;
    db.each("ships", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
        Ship s;
        s.design = text(f, "design"); s.name = text(f, "name"); s.group = text(f, "grp");
        s.p = {g->toPoint()->getX(), g->toPoint()->getY()};
        s.length = number(f, "length", 100); s.beam = number(f, "beam", s.length / 6.5); s.heading = number(f, "heading", 0); s.side = number(f, "side", 0); s.gap = number(f, "gap", 1);
        s.tiers = number(f, "tiers", 0); s.estimated = number(f, "estimated", 0) > 0;
        all.push_back(std::move(s));
        sea.push_back(number(f, "sea", 0) > 0);
    });
    Sampler sampler(ws);
    DemCache dem(sampler);
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "ships");
    std::vector<Ship> list;
    for (size_t i = 0; i < all.size(); ++i) {
        Ship& s = all[i];
        if (replaced.covers(s.p)) continue;
        const double a = s.heading * std::numbers::pi / 180;
        const Pt y{std::sin(a), std::cos(a)}, x{y[1], -y[0]};
        auto at = [&](double u, double v) { return Pt{s.p[0] + x[0] * u + y[0] * v, s.p[1] + x[1] * u + y[1] * v}; };
        std::vector<double> level;
        for (double v : {-0.4, -0.2, 0.0, 0.2, 0.4}) {
            const Pt q = at(0, v * s.length);
            const double inland = dem.waterLevel(q[0], q[1]), n = dem.undulation(q[0], q[1]), ground = dem.ell(q[0], q[1]);
            if (sea[i] ? std::isfinite(n) : std::isfinite(ground)) level.push_back(sea[i] ? n : std::isfinite(inland) && std::isfinite(n) ? inland + n : ground);
        }
        if (level.empty()) continue;
        std::nth_element(level.begin(), level.begin() + std::ptrdiff_t(level.size() / 2), level.end());
        s.water = level[level.size() / 2] + 0.3;  // as the layer water draws it
        // the quay it is tied to: as high as the ground there; a pier (which the heights do not show) three metres
        const Pt q = at(s.side * (s.beam / 2 + s.gap + 5), 0);
        const double quay = dem.ell(q[0], q[1]) - s.water;
        s.quay = std::isfinite(quay) && quay > 0.9 ? std::min(quay, 7.0) : s.length < 25 ? 1.0 : 3.0;
        list.push_back(s);
    }
    if (list.empty()) return nothing();

    const bool tidal = 2 * size_t(std::count(sea.begin(), sea.end(), true)) > sea.size();  // not the boats of a lake

    std::map<std::string, size_t> count;
    size_t boxes = 0;
    for (const Ship& s : list) {
        ++count[s.design];
        if (s.design != "container") continue;
        obj::Mesh ship, rest;
        emit(ship, rest, s);
        for (const auto& [k, v] : ship.placed) if (k < 18) boxes += v.size();
    }
    obj::LayerSpec spec;
    spec.layer = spec.schemaId = "ships";
    spec.className = spec.label = "ship";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.detailError = o.detailError;
    spec.closeError = o.closeError;
    spec.farLevel = o.farLevel;
    spec.threads = o.threads;
    spec.items = list.size();
    spec.anchor = [&](size_t i) { return list[i].p; };
    spec.featureOf = [](size_t i) { return int(i); };
    spec.emit = [&](size_t i, obj::Mesh& m) {
        obj::Mesh rest;
        rest.feature = m.feature;
        emit(m, rest, list[i]);
    };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) { obj::Mesh rest; rest.feature = m.feature; emit(rest, m, list[i]); };
    spec.models = ships::models();
    spec.materials[kShipLamp] = lampOfShips();
    if (tidal) spec.motion = "afloat";
    if (!o.textures.empty() && fs::exists(o.textures / "industry" / "industry.json")) {
        spec.textureDir = o.textures;
        industry::setPictures(spec, o.textures);
        const json made = readJsonFile(o.textures / "industry" / "industry.json").at("materials");
        for (const auto& [id, name] : {std::pair{industry::kContainer, "container"}, {kHull, "tank"}, {industry::kPaint, "paint"}}) {
            const json& t = made.at(name);
            spec.textures[id] = {"industry/" + t.at("file").get<std::string>(), "industry/" + t.at("normal_file").get<std::string>(),
                                 t.at("size_m").get<double>(), t.at("roughness").get<double>()};
        }
    } else {
        industry::setPictures(spec, {});
    }
    spec.classProps = {{"design", {{"type", "STRING"}, {"description", "container, tanker, gas, bulk, cargo, ferry, fast_ferry, cruise, car_carrier, tug, trawler, yacht, motorboat, open_boat, pontoon"}}},
                       {"length_m", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                       {"beam_m", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                       {"heading_deg", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "the way the bow points, clockwise from north"}}},
                       {"height_m", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "about the highest point above the water"}}},
                       {"estimated", {{"type", "BOOLEAN"}, {"description", "placed by the pipeline; else a ship that the aerial photo shows here"}}},
                       {"name", {{"type", "STRING"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& which) {
        std::vector<std::string> designs, names;
        std::vector<float> lengths, beams, headings, heights;
        std::vector<bool> est;
        for (int r : which) {
            const Ship& s = list[size_t(r)];
            designs.push_back(s.design); names.push_back(s.name); est.push_back(s.estimated);
            lengths.push_back(float(s.length)); beams.push_back(float(s.beam)); headings.push_back(float(s.heading)); heights.push_back(float(sizeOf(s).top));
        }
        json p = {{"design", g.stringColumn(designs)}, {"length_m", g.floatColumn(lengths)}, {"beam_m", g.floatColumn(beams)}, {"heading_deg", g.floatColumn(headings)},
                  {"height_m", g.floatColumn(heights)}, {"estimated", g.boolColumn(est)}};
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        return p;
    };
    spec.extras = {{"ships", count}, {"credits", json::array({"Places and sizes of ships: from the orthophoto of the workspace; models procedural"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("ships:");
    for (const auto& [k, n] : count) std::printf(" %zu %s,", n, k.c_str());
    std::printf(" %zu containers on them; %zu tiles, %.2f M triangles; %.1fs\n", boxes, r.tiles, double(r.triangles) / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
