#include "lights.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>


#include "gltf.hpp"
#include "vectors.hpp"

namespace st::lights {

double strengthOf(const Colour& c) {
    if (c == kRed || c == kBlue) return 8.0;
    if (c == kGreen || c == kYellow) return 5.0;
    return 4.0;
}

json material(const Light& l, double scale) {
    const auto& c = l.colour;
    json extras = {{"cast_shadows", false}, {"light", true}};
    if (!l.group.empty()) extras["light_group"] = l.group;
    if (l.beam[0] > 0) extras["light_beam"] = l.beam;
    if (l.below) extras["light_below"] = *l.below;
    if (l.flash[0] > 0) extras["light_flash"] = l.flash;
    if (!l.hours.empty()) extras["light_hours"] = l.hours;
    if (l.intensity != 1.0) extras["light_intensity"] = l.intensity;
    return {{"name", l.name},
            {"pbrMetallicRoughness", {{"baseColorFactor", {c[0], c[1], c[2], 1.0}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.9}}},
            {"emissiveFactor", c},
            // Emission beyond emissiveFactor's [0, 1], so the lights reach the renderer's glow (bloom)
            {"extensions", {{"KHR_materials_emissive_strength", {{"emissiveStrength", l.strength * scale}}}}},
            {"extras", extras}};
}

double minLitHeight(double distance, double beyond, double aside) {
    double h = std::min(100.0, 30.0 + 0.05 * std::max(0.0, distance - 4000.0));
    if (beyond > 60 && beyond < 15000 && aside < 150 + 0.15 * (beyond - 60)) h = std::min(h, 0.02 * (beyond - 60));
    else if (beyond <= 60) h = std::min(h, std::max(0.0, aside - 150) / 7);
    return std::max(h, 10.0);
}

Obstacles::Obstacles(const Workspace& ws) {
    VectorFile(ws.db()).each("osm_aeroways", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (text(f, "aeroway") != "runway") return;
        eachLine(g, [&](const OGRLineString* s) {
            for (int k = 0; k + 1 < s->getNumPoints(); ++k) runways_.push_back({s->getX(k), s->getY(k), s->getX(k + 1), s->getY(k + 1)});
        });
    });
}

bool Obstacles::lit(std::array<double, 2> p, double height) const {
    if (height >= 100) return true;
    for (const auto& r : runways_) {
        const double dx = r[2] - r[0], dy = r[3] - r[1], length = std::hypot(dx, dy);
        if (length < 1) continue;
        const double along = ((p[0] - r[0]) * dx + (p[1] - r[1]) * dy) / length, aside = std::abs((p[1] - r[1]) * dx - (p[0] - r[0]) * dy) / length,
                     beyond = std::max(-along, along - length);
        if (height >= minLitHeight(std::hypot(aside, std::max(beyond, 0.0)), beyond, aside)) return true;
    }
    return false;
}

bool Obstacles::nearRunway(std::array<double, 2> p, double distance) const {
    return std::any_of(runways_.begin(), runways_.end(), [&](const auto& r) {
        const double dx = r[2] - r[0], dy = r[3] - r[1], ll = dx * dx + dy * dy;
        const double t = ll > 0 ? std::clamp(((p[0] - r[0]) * dx + (p[1] - r[1]) * dy) / ll, 0.0, 1.0) : 0.0;
        return std::hypot(p[0] - r[0] - t * dx, p[1] - r[1] - t * dy) <= distance;
    });
}

Light warningTop(const std::string& kind, double height) {
    Light l{"warning_red", kRed, 8.0, "obstruction/" + kind};
    if (height > 45) {  // medium intensity, type B: 2,000 cd, 20 to 60 flashes a minute
        l.name = "warning_red_flashing";
        l.flash = {1.5, 0.6, 0.0};
        l.intensity = 8.0;
    } else {
        l.intensity = 0.6;  // low intensity, type B: 32 cd
    }
    l.hours = "night";
    return l;
}
Light warningMiddle(const std::string& kind) {
    return {"warning_red", kRed, 8.0, "obstruction/" + kind, {0, 0}, {}, {0, 0, 0}, "night", 0.6};
}
Light warningDay(const std::string& kind) {  // medium intensity, type A: 20,000 cd
    return {"warning_white_flashing", {1.0f, 1.0f, 1.0f}, 6.0, "obstruction/" + kind, {0, 0}, {}, {1.5, 0.12, 0.0}, "day", 25.0};
}
std::vector<double> warningLevels(double height) {
    std::vector<double> out;
    if (height <= 45) return out;
    const int gaps = std::max(2, int(std::ceil(height / 50.0)));
    for (int i = 1; i < gaps; ++i) out.push_back(height * i / gaps);
    return out;
}

json writeLampTiles(const Workspace& ws, const std::filesystem::path& folder, const std::vector<Lamp>& lamps, Region& total) {
    json nodes = json::array();
    Projector proj(ws);
    struct Placed { double lon, lat; const Lamp* lamp; };
    std::map<TileId, std::vector<Placed>> tiles;
    for (const Lamp& l : lamps) {
        double lon = l.p[0], lat = l.p[1];
        if (proj.toGeo(lon, lat)) tiles[tileAt(kLampLevel, lon, lat)].push_back({lon, lat, &l});
    }
    for (const auto& [id, placed] : tiles) {
        Region region;
        double lon = 0, lat = 0, h = 0;
        for (const Placed& q : placed) {
            const double pad = 2.0 / 111320.0 * std::numbers::pi / 180.0, padLon = pad / std::cos(q.lat);
            region.addRect({q.lon - padLon, q.lat - pad, q.lon + padLon, q.lat + pad});
            region.addHeight(q.lamp->p[2] - 2.0);
            region.addHeight(q.lamp->p[2] + 2.0);
            lon += q.lon; lat += q.lat; h += q.lamp->p[2];
        }
        const double n = double(placed.size());
        const Vec3 origin = geodeticToEcef(lon / n, lat / n, h / n);
        std::map<Light, std::vector<const Placed*>> byLight;
        for (const Placed& q : placed) byLight[q.lamp->light].push_back(&q);
        GltfBuilder g;
        g.useExtension("KHR_materials_emissive_strength");
        json prims = json::array();
        for (const auto& [light, at] : byLight) {
            std::vector<float> pos, nrm;
            std::vector<uint32_t> idx;
            for (const Placed* q : at) {  // a small ball: rings at -45, 0 and 45 degrees and two poles
                const Enu f = enuFrame(q->lon, q->lat, q->lamp->p[2]);
                const uint32_t base = uint32_t(pos.size() / 3);
                auto add = [&](double az, double el) {
                    const Vec3 d = f.east * (std::cos(el) * std::cos(az)) + f.north * (std::cos(el) * std::sin(az)) + f.up * std::sin(el);
                    const Vec3 x = toYUp(f.origin + d * q->lamp->radius - origin), nn = toYUp(d);
                    pos.insert(pos.end(), {float(x[0]), float(x[1]), float(x[2])});
                    nrm.insert(nrm.end(), {float(nn[0]), float(nn[1]), float(nn[2])});
                };
                constexpr uint32_t kSides = 8;
                const double pi = std::numbers::pi;
                if (q->lamp->radius < kTiny) {  // six corners: a client draws a point of light there, and a town has many thousands
                    for (uint32_t s = 0; s < 4; ++s) add(pi / 2 * s, 0);
                    add(0, -pi / 2);
                    add(0, pi / 2);
                    for (uint32_t s = 0; s < 4; ++s) {
                        const uint32_t a = base + s, b = base + (s + 1) % 4;
                        idx.insert(idx.end(), {a, b, base + 5, b, a, base + 4});
                    }
                    continue;
                }
                for (int r = -1; r <= 1; ++r)
                    for (uint32_t s = 0; s < kSides; ++s) add(2 * pi * s / kSides, r * pi / 4);
                add(0, -pi / 2);
                add(0, pi / 2);
                const uint32_t south = base + 3 * kSides, north = south + 1;
                for (uint32_t s = 0; s < kSides; ++s) {
                    const uint32_t t = (s + 1) % kSides;
                    for (uint32_t r = 0; r < 2; ++r) {
                        const uint32_t a = base + r * kSides + s, b = base + r * kSides + t, c = b + kSides, d = a + kSides;
                        idx.insert(idx.end(), {a, b, c, a, c, d});
                    }
                    idx.insert(idx.end(), {south, base + t, base + s, north, base + 2 * kSides + s, base + 2 * kSides + t});
                }
            }
            prims.push_back({{"attributes", {{"POSITION", g.addVec3(pos, true)}, {"NORMAL", g.addVec3(nrm, false)}}},
                             {"indices", g.addIndices(idx, uint32_t(pos.size() / 3))},
                             {"material", g.addMaterial(material(light))},
                             {"mode", 4}});
        }
        const int mesh = g.addMesh({{"name", "lamps"}, {"primitives", prims}});
        const Vec3 c = toYUp(origin);
        g.addNode({{"mesh", mesh}, {"translation", {c[0], c[1], c[2]}}});
        const std::string uri = "lamps/" + id.path() + ".glb";
        writeFile(folder / uri, g.toGlb());
        total.add(region);
        json leaf = {{"boundingVolume", region.toJson()}, {"geometricError", 0.0}, {"content", {{"uri", uri}}}};
        nodes.push_back({{"boundingVolume", region.toJson()}, {"geometricError", kLampError}, {"refine", "REPLACE"},
                         {"children", json::array({leaf})}});
    }
    return nodes;
}

}  // namespace st::lights
