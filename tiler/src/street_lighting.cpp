#include "street_lighting.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>

namespace st::lighting {

namespace {

uint64_t hashOf(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char ch : s) { h ^= ch; h *= 1099511628211ull; }
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    return h ^ (h >> 33);
}

// How a kind of street is lit. rank: the order in which streets get theirs, main roads first.
struct Habit {
    int rank;
    double spacing;   // m between lamps along the street
    double town;      // m: a street with buildings this near is lit
    Mount mount;
};
std::optional<Habit> habitOf(const Street& s) {
    static const std::map<std::string, Habit> kHabits = {
        {"motorway", {0, 38, 60, Mount::Tall}},      {"trunk", {0, 36, 60, Mount::Tall}},         {"primary", {1, 30, 45, Mount::Tall}},
        {"secondary", {2, 28, 45, Mount::Tall}},     {"motorway_link", {3, 36, 60, Mount::Tall}}, {"trunk_link", {3, 36, 60, Mount::Tall}},
        {"primary_link", {3, 30, 45, Mount::Tall}},  {"secondary_link", {3, 28, 45, Mount::Post}}, {"tertiary", {4, 27, 40, Mount::Post}},
        {"tertiary_link", {4, 27, 40, Mount::Post}}, {"unclassified", {5, 27, 25, Mount::Post}},  {"residential", {5, 25, 30, Mount::Post}},
        {"living_street", {6, 21, 25, Mount::OldPost}}, {"pedestrian", {6, 19, 25, Mount::OldPost}}, {"service", {7, 32, 18, Mount::Post}}};
    const auto it = kHabits.find(s.highway);
    if (it == kHabits.end() || s.service == "driveway" || s.service == "parking_aisle" || s.service == "drive-through") return std::nullopt;
    return it->second;
}

// Points in a grid, for "is there one within r".
class Points {
public:
    explicit Points(double cell) : cell_(cell) {}
    void add(const Pt2& p) { cells_[{at(p[0]), at(p[1])}].push_back(p); }
    bool any(const Pt2& p, double r) const {
        for (int64_t x = at(p[0] - r); x <= at(p[0] + r); ++x)
            for (int64_t y = at(p[1] - r); y <= at(p[1] + r); ++y)
                if (const auto it = cells_.find({x, y}); it != cells_.end())
                    for (const Pt2& q : it->second)
                        if (std::hypot(p[0] - q[0], p[1] - q[1]) < r) return true;
        return false;
    }

private:
    double cell_;
    int64_t at(double v) const { return int64_t(std::floor(v / cell_)); }
    std::map<std::array<int64_t, 2>, std::vector<Pt2>> cells_;
};

// The carriageways, for "would it stand on a road".
class Carriageways {
public:
    explicit Carriageways(const std::vector<Street>& streets) : streets_(streets) {
        for (uint32_t s = 0; s < streets.size(); ++s)
            for (uint32_t i = 0; i + 1 < streets[s].line.size(); ++i) {
                const Pt2 a = streets[s].line[i], b = streets[s].line[i + 1];
                const double r = streets[s].width / 2 + 1.0;
                for (int64_t x = at(std::min(a[0], b[0]) - r); x <= at(std::max(a[0], b[0]) + r); ++x)
                    for (int64_t y = at(std::min(a[1], b[1]) - r); y <= at(std::max(a[1], b[1]) + r); ++y) cells_[{x, y}].push_back({s, i});
            }
    }
    bool covers(const Pt2& p, double margin) const {
        const auto it = cells_.find({at(p[0]), at(p[1])});
        if (it == cells_.end()) return false;
        for (const auto& [s, i] : it->second) {
            const Pt2 a = streets_[s].line[i], b = streets_[s].line[i + 1];
            const double dx = b[0] - a[0], dy = b[1] - a[1], ll = dx * dx + dy * dy;
            const double t = ll > 0 ? std::clamp(((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / ll, 0.0, 1.0) : 0.0;
            if (std::hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy) < streets_[s].width / 2 + margin) return true;
        }
        return false;
    }

private:
    static int64_t at(double v) { return int64_t(std::floor(v / 32.0)); }
    const std::vector<Street>& streets_;
    std::map<std::array<int64_t, 2>, std::vector<std::array<uint32_t, 2>>> cells_;
};

struct Along {
    Pt2 p, t;  // point and direction
};
Along pointAt(const std::vector<Pt2>& line, double s) {
    for (size_t i = 0; i + 1 < line.size(); ++i) {
        const double dx = line[i + 1][0] - line[i][0], dy = line[i + 1][1] - line[i][1], l = std::hypot(dx, dy);
        if (l < 1e-9) continue;
        if (s <= l || i + 2 == line.size()) {
            const double k = std::clamp(s / l, 0.0, 1.0);
            return {{line[i][0] + k * dx, line[i][1] + k * dy}, {dx / l, dy / l}};
        }
        s -= l;
    }
    return {line.empty() ? Pt2{0, 0} : line.back(), {1, 0}};
}

}  // namespace

void Walls::add(const std::vector<Ring2>& rings) {
    if (rings.empty() || rings[0].size() < 3) return;
    Poly p{rings, 1e300, 1e300, -1e300, -1e300};
    for (const Pt2& q : rings[0]) {
        p.x0 = std::min(p.x0, q[0]); p.y0 = std::min(p.y0, q[1]);
        p.x1 = std::max(p.x1, q[0]); p.y1 = std::max(p.y1, q[1]);
    }
    const uint32_t id = uint32_t(polys_.size());
    for (int64_t x = cell(p.x0); x <= cell(p.x1); ++x)
        for (int64_t y = cell(p.y0); y <= cell(p.y1); ++y) cells_[key(x, y)].push_back(id);
    polys_.push_back(std::move(p));
}

bool Walls::inside(const Pt2& p) const {
    const auto it = cells_.find(key(cell(p[0]), cell(p[1])));
    return it != cells_.end() && std::any_of(it->second.begin(), it->second.end(), [&](uint32_t i) {
        const Poly& q = polys_[i];
        return p[0] >= q.x0 && p[0] <= q.x1 && p[1] >= q.y0 && p[1] <= q.y1 && inRings(q.rings, p);
    });
}

bool Walls::near(const Pt2& p, double distance) const {
    for (int64_t x = cell(p[0] - distance); x <= cell(p[0] + distance); ++x)
        for (int64_t y = cell(p[1] - distance); y <= cell(p[1] + distance); ++y) {
            const auto it = cells_.find(key(x, y));
            if (it == cells_.end()) continue;
            for (uint32_t i : it->second) {
                const Poly& q = polys_[i];
                const double bx = std::max({q.x0 - p[0], 0.0, p[0] - q.x1}), by = std::max({q.y0 - p[1], 0.0, p[1] - q.y1});
                if (std::hypot(bx, by) > distance) continue;
                if (inRings(q.rings, p)) return true;
                const Ring2& r = q.rings[0];
                for (size_t k = 0, j = r.size() - 1; k < r.size(); j = k++) {
                    const double dx = r[k][0] - r[j][0], dy = r[k][1] - r[j][1], ll = dx * dx + dy * dy;
                    const double t = ll > 0 ? std::clamp(((p[0] - r[j][0]) * dx + (p[1] - r[j][1]) * dy) / ll, 0.0, 1.0) : 0.0;
                    if (std::hypot(p[0] - r[j][0] - t * dx, p[1] - r[j][1] - t * dy) <= distance) return true;
                }
            }
        }
    return false;
}

Mounted mounted(Mount m) {
    switch (m) {
        case Mount::Tall: return {"road_lamp", 9.85, 2.0};
        case Mount::OldPost: return {"street_lamp_old", 3.4, 0.0};
        case Mount::Wall: return {"wall_lantern", 4.1, 0.62};
        default: return {"street_lamp", 7.66, 1.35};
    }
}

lights::Colour colourOf(const std::string& street, const std::string& highway) {
    // Towns change their lamps street by street: main roads and old streets first to LEDs, the rest still has sodium
    const uint64_t h = hashOf(street) % 100;
    const bool road = highway.starts_with("motorway") || highway.starts_with("trunk");
    const bool main = highway.starts_with("primary") || highway.starts_with("secondary");
    const uint64_t sodium = road ? 65 : main ? 40 : 55, warm = road ? 5 : main ? 25 : 28;
    return h < sodium ? kSodium : h < sodium + warm ? kWarm : kNeutral;
}

lights::Light lamp(const lights::Colour& colour, double height) {
    lights::Light l{"street_lamp", colour, 4.0, "city/street_lamps"};
    l.hours = "night";
    const double h = std::round(height * 2) / 2;  // (few materials)
    l.intensity = 9.0 * (h / 8) * (h / 8);
    return l;
}

std::vector<Post> place(const std::vector<Street>& streets, const Around& around) {
    std::vector<Post> out;
    if (!around.walls) return out;
    Points lamps(20.0), things(8.0);
    for (const Pt2& p : around.lamps) lamps.add(p);
    for (const Pt2& p : around.things) things.add(p);
    Points fences(4.0);
    for (const std::vector<Pt2>& f : around.fences)
        for (size_t i = 0; i + 1 < f.size(); ++i) {
            const double dx = f[i + 1][0] - f[i][0], dy = f[i + 1][1] - f[i][1];
            const int n = std::max(1, int(std::ceil(std::hypot(dx, dy) / 0.3)));
            for (int k = 0; k <= n; ++k) fences.add({f[i][0] + dx * k / n, f[i][1] + dy * k / n});
        }
    const Carriageways roads(streets);

    std::vector<size_t> order;
    for (size_t i = 0; i < streets.size(); ++i)
        if (habitOf(streets[i]) && streets[i].line.size() >= 2) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const int ra = habitOf(streets[a])->rank, rb = habitOf(streets[b])->rank;
        return ra != rb ? ra < rb : streets[a].id < streets[b].id;
    });

    for (const size_t si : order) {
        const Street& s = streets[si];
        const Habit habit = *habitOf(s);
        double length = 0;
        for (size_t i = 0; i + 1 < s.line.size(); ++i) length += std::hypot(s.line[i + 1][0] - s.line[i][0], s.line[i + 1][1] - s.line[i][1]);
        if (length < (habit.rank == 7 ? 25.0 : 8.0)) continue;
        // A street of a town: buildings beside at least a third of it
        int beside = 0, asked = 0;
        for (double at = 5; at < length || asked == 0; at += 20, ++asked) beside += around.walls->near(pointAt(s.line, std::min(at, length / 2 + at / 2)).p, s.width / 2 + habit.town);
        if (beside * 3 < asked) continue;

        const int n = std::max(1, int(std::lround(length / habit.spacing)));
        const double step = length / n;
        const bool both = s.width >= 13;  // wide ones have a row on either side, face to face
        const bool right = hashOf(s.name.empty() ? s.id : s.name) % 2;
        for (int k = 0; k < n; ++k)
            for (int row = 0; row < (both ? 2 : 1); ++row) {
                // Staggered, side by side; one-way roads for cars have theirs on the outer side
                const double side = row ? -1 : both || (s.oneway && habit.mount == Mount::Tall) ? 1 : (k + right) % 2 ? 1 : -1;
                for (const double shift : {0.0, 2.0, -2.0, 4.0, -4.0, 6.0, -6.0}) {
                    if (std::abs(shift) > step * 0.4) continue;
                    const Along a = pointAt(s.line, (k + 0.5) * step + shift);
                    const Pt2 out2{a.t[1] * side, -a.t[0] * side};  // to the right of the way for side 1
                    auto from = [&](double d) { return Pt2{a.p[0] + out2[0] * d, a.p[1] + out2[1] * d}; };
                    const double kerb = s.width / 2;
                    if (around.walls->inside(from(kerb * 0.5))) continue;  // a passage through a building
                    double wall = 1e9;
                    for (double d = std::max(kerb - 1.0, 0.5); d < kerb + 3.0; d += 0.1)
                        if (around.walls->inside(from(d))) { wall = d; break; }
                    Post p;
                    p.street = si;
                    p.front = {-out2[0], -out2[1]};
                    const bool narrow = habit.mount != Mount::Tall && wall < kerb + 1.4;
                    p.mount = narrow ? Mount::Wall : habit.mount;
                    double off = wall > kerb + 2.4 ? 0.7 : 0.45;
                    if (!narrow && habit.mount == Mount::Tall)  // behind the guard rail
                        while (off < 2.0 && off + 1.0 < wall - kerb && fences.any(from(kerb + off), 0.42)) off += 0.2;
                    p.foot = narrow ? from(wall - 0.05) : from(kerb + off);
                    if (!narrow && wall < kerb + 0.8) continue;
                    const double apart = both ? std::min(habit.spacing * 0.55, s.width * 0.8) : habit.spacing * 0.55;
                    if (lamps.any(p.foot, apart)) break;  // lit already
                    if (roads.covers(p.foot, narrow ? -1.0 : 0.25) || (!narrow && (things.any(p.foot, 1.2) || fences.any(p.foot, 0.4))) || (around.taken && around.taken(p.foot))) continue;
                    lamps.add(p.foot);
                    out.push_back(p);
                    break;
                }
            }
    }
    return out;
}

}  // namespace st::lighting
