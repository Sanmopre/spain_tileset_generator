#include "building_profiles.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include "mask.hpp"

namespace st {

namespace fs = std::filesystem;
using json = nlohmann::json;

uint64_t hash64(const std::string& s, uint64_t salt) {
    uint64_t h = 1469598103934665603ull ^ salt;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

uint64_t hash64(int64_t a, int64_t b, uint64_t salt) {
    uint64_t h = 1469598103934665603ull ^ salt;
    for (uint64_t v : {uint64_t(a), uint64_t(b)})
        for (int i = 0; i < 8; ++i) { h ^= (v >> (8 * i)) & 0xff; h *= 1099511628211ull; }
    return h;
}

BuildingProfiles::BuildingProfiles() {
    BuildingProfile town;
    town.name = "town";
    town.description = "built in: untagged buildings 6 m, no details";
    list.push_back(town);
}

namespace {

std::set<std::string> stringSet(const json& j, const char* key) {
    std::set<std::string> out;
    for (auto& v : j.value(key, json::array())) out.insert(v.get<std::string>());
    return out;
}

bool typeMatches(const std::set<std::string>& types, const std::string& type) {
    return types.count("*") || types.count(type);
}

}  // namespace

BuildingProfiles BuildingProfiles::load(const fs::path& path) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error("cannot read building profiles " + path.string());
    const json doc = json::parse(f);
    BuildingProfiles p;
    p.list.clear();
    for (auto& [name, v] : doc.at("profiles").items()) {
        BuildingProfile bp;
        bp.name = name;
        bp.description = v.value("description", std::string());
        for (auto& r : v.value("default_levels", json::array())) {
            LevelRule rule;
            rule.types = stringSet(r, "types");
            if (rule.types.empty()) throw std::runtime_error(path.string() + ": a default_levels rule of " + name + " has no types");
            rule.minArea = r.value("min_area_m2", 0.0);
            rule.maxArea = r.value("max_area_m2", std::numeric_limits<double>::infinity());
            if (r.contains("detached")) rule.detached = r.at("detached").get<bool>() ? 1 : 0;
            const auto& lv = r.at("levels");
            rule.lo = lv.at(0).get<int>();
            rule.hi = lv.at(1).get<int>();
            if (rule.lo < 1 || rule.hi < rule.lo)
                throw std::runtime_error(path.string() + ": bad levels range in profile " + name);
            bp.levels.push_back(rule);
        }
        if (v.contains("details") && !v["details"].is_null()) {
            const json& d = v["details"];
            DetailParams& dp = bp.details;
            dp.enabled = d.value("enabled", true);
            dp.types = stringSet(d, "types");
            dp.balconyTypes = stringSet(d, "balcony_types");
            dp.shopTypes = stringSet(d, "shop_types");
            dp.minLevels = d.value("min_levels", dp.minLevels);
            dp.minArea = d.value("min_area_m2", dp.minArea);
            dp.parapetM = d.value("parapet_m", dp.parapetM);
            dp.corniceShare = d.value("cornice_share", dp.corniceShare);
            dp.balconyShare = d.value("balcony_share", dp.balconyShare);
            dp.shopShare = d.value("shop_share", dp.shopShare);
            dp.entranceShare = d.value("entrance_share", dp.entranceShare);
            dp.housingShare = d.value("roof_housing_share", dp.housingShare);
            dp.clutterShare = d.value("roof_clutter_share", dp.clutterShare);
            dp.antennaShare = d.value("antenna_share", dp.antennaShare);
            dp.solarShare = d.value("solar_share", dp.solarShare);
            dp.facadeAcShare = d.value("facade_ac_share", dp.facadeAcShare);
        }
        p.list.push_back(bp);
    }
    if (p.list.empty()) throw std::runtime_error(path.string() + " defines no profiles");
    p.fallback = p.index(doc.value("default_profile", p.list.front().name));
    const json styles = doc.value("styles", json::object());
    for (auto& [style, name] : styles.items()) p.styles[style] = p.index(name.get<std::string>());
    return p;
}

int BuildingProfiles::index(const std::string& name) const {
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].name == name) return int(i);
    std::string known;
    for (auto& p : list) known += (known.empty() ? "" : ", ") + p.name;
    throw std::runtime_error("unknown building profile '" + name + "' (known: " + known + ")");
}

int defaultLevels(const BuildingProfile& p, const std::string& type, double area, bool detached, uint64_t cell,
                  uint64_t own) {
    for (const LevelRule& r : p.levels) {
        if (!typeMatches(r.types, type)) continue;
        if (area < r.minArea || area >= r.maxArea) continue;
        if (r.detached >= 0 && bool(r.detached) != detached) continue;
        const int n = r.hi - r.lo + 1;
        int l = r.lo + int(cell % uint64_t(n));
        const int jitter = int(own % 6);  // 0: one floor down, 1: one up, else as the cell
        if (jitter == 0) --l;
        else if (jitter == 1) ++l;
        return std::clamp(l, r.lo, r.hi);
    }
    return 0;
}

int BuildingProfiles::forStyle(const std::string& style) const {
    auto it = styles.find(style);
    return it == styles.end() ? fallback : it->second;
}

uint32_t styleHash(const std::string& s, uint32_t salt) {
    uint32_t h = 2166136261u ^ salt;
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    h ^= h >> 16; h *= 0x85ebca6bu;
    h ^= h >> 13; h *= 0xc2b2ae35u;
    return h ^ (h >> 16);
}

bool ZoneMap::Zone::contains(double lon, double lat) const {
    return lon >= box.west && lon <= box.east && lat >= box.south && lat <= box.north && poly.contains(lon, lat);
}

void ZoneMap::add(MultiPolygon poly, int profile, std::string name, double transitionM, double mix) {
    if (poly.polys.empty()) return;
    const GeoRect box = poly.bounds();
    zones_.push_back({std::move(poly), box, profile, std::move(name), std::max(0.0, transitionM), std::clamp(mix, 0.0, 1.0)});
}

void ZoneMap::load(const fs::path& path, const BuildingProfiles& profiles) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error("cannot read building zones " + path.string());
    const json doc = json::parse(f);
    const json none = json::object();
    const json& defaults = doc.contains("style_defaults") && doc["style_defaults"].is_object() ? doc["style_defaults"] : none;
    auto text = [](const json& j, const char* key) {
        return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string();
    };
    auto number = [&](const json& props, const char* key, double fallback) {
        if (props.contains(key) && props[key].is_number()) return props[key].get<double>();
        return defaults.contains(key) && defaults[key].is_number() ? defaults[key].get<double>() : fallback;
    };
    if (!text(defaults, "style").empty()) outside_ = profiles.forStyle(text(defaults, "style"));
    auto feature = [&](const json& ft) {
        const json props = ft.value("properties", json::object());
        const std::string profile = props.is_object() ? text(props, "profile") : "", style = props.is_object() ? text(props, "style") : "";
        if (profile.empty() && style.empty())
            throw std::runtime_error(path.string() + ": a zone feature has neither a \"profile\" nor a \"style\" property");
        const int prof = profile.empty() ? profiles.forStyle(style) : profiles.index(profile);
        const bool mixes = !style.empty();  // zones of plain profiles keep their hard border
        add(parseGeoJsonGeometry(ft.value("geometry", json())), prof, props.value("name", style),
            mixes ? number(props, "transition_m", 80) : 0, mixes ? number(props, "mix", 1) : 0);
    };
    if (doc.value("type", "") == "FeatureCollection")
        for (auto& ft : doc.at("features")) feature(ft);
    else if (doc.value("type", "") == "Feature") feature(doc);
    else throw std::runtime_error(path.string() + ": zones must be a GeoJSON Feature or FeatureCollection");
}

int ZoneMap::zoneAt(double lon, double lat) const {
    for (size_t i = zones_.size(); i-- > 0;)
        if (zones_[i].contains(lon, lat)) return int(i);
    return -1;
}

int ZoneMap::profileAt(double lon, double lat, int fallback) const {
    const int i = zoneAt(lon, lat);
    return i >= 0 ? zones_[size_t(i)].profile : outside_ >= 0 ? outside_ : fallback;
}

int ZoneMap::zoneOf(const std::string& ref, double lon, double lat) const {
    constexpr double kPi = 3.14159265358979323846, kDegPerM = 180.0 / kPi / 6378137.0;
    auto u = [&](uint32_t salt) { return styleHash(ref, salt) / 4294967296.0; };
    const double a = 2 * kPi * u(1), r = 0.5 * std::sqrt(u(2)), share = u(3);
    for (size_t i = zones_.size(); i-- > 0;) {
        const Zone& z = zones_[i];
        const bool here = z.contains(lon, lat);
        if (z.transitionM <= 0 || share >= z.mix) {
            if (here) return int(i);
            continue;
        }
        // Looked up a little away from where it stands: far from a border that changes nothing.
        const double x = lon + r * std::cos(a) * z.transitionM * kDegPerM / std::cos(lat * kPi / 180.0);
        const double y = lat + r * std::sin(a) * z.transitionM * kDegPerM;
        if (z.contains(x, y)) return int(i);
        if (here) {  // pushed out: what lies there, unless that border belongs to a higher zone
            const int h = zoneAt(x, y);
            return h < int(i) ? h : int(i);
        }
    }
    return -1;
}

int ZoneMap::profileOf(const std::string& ref, double lon, double lat, int fallback) const {
    const int i = zoneOf(ref, lon, lat);
    return i >= 0 ? zones_[size_t(i)].profile : outside_ >= 0 ? outside_ : fallback;
}

void FootprintIndex::add(int id, const std::vector<Ring>& rings) {
    if (rings.empty() || rings[0].size() < 3) return;
    Poly p{id, rings, 1e300, 1e300, -1e300, -1e300};
    for (auto& q : rings[0]) {
        p.x0 = std::min(p.x0, q[0]); p.y0 = std::min(p.y0, q[1]);
        p.x1 = std::max(p.x1, q[0]); p.y1 = std::max(p.y1, q[1]);
    }
    const uint32_t k = uint32_t(polys_.size());
    for (int64_t gx = int64_t(std::floor(p.x0 / kCell)); gx <= int64_t(std::floor(p.x1 / kCell)); ++gx)
        for (int64_t gy = int64_t(std::floor(p.y0 / kCell)); gy <= int64_t(std::floor(p.y1 / kCell)); ++gy)
            grid_[{gx, gy}].push_back(k);
    polys_.push_back(std::move(p));
}

int FootprintIndex::at(Pt p, int exclude) const {
    auto it = grid_.find({int64_t(std::floor(p[0] / kCell)), int64_t(std::floor(p[1] / kCell))});
    if (it == grid_.end()) return -1;
    for (uint32_t k : it->second) {
        const Poly& poly = polys_[k];
        if (poly.id == exclude) continue;
        if (p[0] < poly.x0 || p[0] > poly.x1 || p[1] < poly.y0 || p[1] > poly.y1) continue;
        bool in = false;  // even-odd over all rings
        for (const auto& r : poly.rings)
            for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
                if ((r[i][1] > p[1]) != (r[j][1] > p[1]) &&
                    p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0])
                    in = !in;
        if (in) return poly.id;
    }
    return -1;
}

double sharedOutline(const FootprintIndex& index, int id, const std::vector<std::vector<FootprintIndex::Ring>>& polys) {
    size_t samples = 0, shared = 0;
    for (auto& rings : polys) {
        if (rings.empty()) continue;
        const auto& r = rings[0];
        if (r.size() < 3) continue;
        double a = 0;
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) a += (r[j][0] - r[i][0]) * (r[j][1] + r[i][1]);
        const double side = a > 0 ? 1.0 : -1.0;  // counter-clockwise: the outside is on the right
        for (size_t i = 0; i < r.size(); ++i) {
            const auto& p = r[i];
            const auto& q = r[(i + 1) % r.size()];
            const double dx = q[0] - p[0], dy = q[1] - p[1], len = std::hypot(dx, dy);
            if (len < 1e-6) continue;
            const double nx = side * dy / len, ny = -side * dx / len;
            const int k = std::max(1, int(len / 2.0));
            for (int s = 0; s < k; ++s) {
                const double t = (s + 0.5) / k;
                ++samples;
                if (index.at({p[0] + t * dx + 0.6 * nx, p[1] + t * dy + 0.6 * ny}, id) >= 0) ++shared;
            }
        }
    }
    return samples ? double(shared) / double(samples) : 0.0;
}

}  // namespace st
