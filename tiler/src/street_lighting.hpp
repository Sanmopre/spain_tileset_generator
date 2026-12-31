// Street lamps where the map has none: rows of posts along the lit streets of towns, lanterns on the walls of narrow ones, and the
// colour of the light, one for a whole street. The furniture layer places their models, and writes a light point for every lamp.
#pragma once
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "lights.hpp"
#include "shapes.hpp"

namespace st::lighting {

// Outlines of the buildings, for "is there a wall here" and "is this a street of a town".
class Walls {
public:
    void add(const std::vector<Ring2>& rings);  // one polygon, exterior first
    bool inside(const Pt2& p) const;
    bool near(const Pt2& p, double distance) const;  // is any wall, or a building, within `distance` (at most kReach)
    static constexpr double kReach = 64.0;

private:
    static constexpr double kCell = 32.0;
    static int64_t cell(double v) { return int64_t(std::floor(v / kCell)); }
    static uint64_t key(int64_t x, int64_t y) { return (uint64_t(uint32_t(int32_t(x))) << 32) | uint32_t(int32_t(y)); }
    struct Poly { std::vector<Ring2> rings; double x0, y0, x1, y1; };
    std::vector<Poly> polys_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells_;
};

struct Street {
    std::string id, name, highway, service;  // of OSM
    std::vector<Pt2> line;
    double width = 4;
    bool oneway = false, bridge = false;
};

enum class Mount { Post, OldPost, Tall, Wall };  // models street_lamp, street_lamp_old, road_lamp, wall_lantern
struct Mounted {
    const char* model;
    double height;        // of the light above the foot (m), at scale 1
    double reach;         // how far it stands out towards the street (m)
};
Mounted mounted(Mount m);

struct Post {
    Pt2 foot;             // where the model stands (Wall: on the wall)
    Pt2 front;            // unit vector towards the street
    Mount mount = Mount::Post;
    size_t street = 0;    // index into the streets
};

inline constexpr lights::Colour kSodium{1.0f, 0.47f, 0.13f}, kWarm{1.0f, 0.74f, 0.46f}, kNeutral{0.94f, 0.95f, 1.0f};
// The light of a street: high-pressure sodium, or LEDs of 3000 K or 4000 K. All lamps of one street name have the same.
lights::Colour colourOf(const std::string& street, const std::string& highway);
// A lamp of that colour `height` m above the street. Its intensity grows with the square of the height: the street below every
// lamp is as bright, and a client can work out the height, 8 m * sqrt(intensity / 9).
lights::Light lamp(const lights::Colour& colour, double height);

// Points of light below a roof hang this much lower than their lamps (m): clients draw glows a little nearer than they are, and
// these would shine through the roof.
inline constexpr double kUnderRoof = 0.5;
inline constexpr double kUnseen = 0.005;  // m: the radius of such a point, too small to be seen hanging there

struct Around {
    const Walls* walls = nullptr;
    std::vector<Pt2> lamps;                   // mapped ones: no others are put near them
    std::vector<Pt2> things;                  // trees, benches...: a post keeps 1.2 m away
    std::vector<std::vector<Pt2>> fences;     // guard rails, noise barriers: a post stands before or behind them, 0.4 m away
    std::function<bool(const Pt2&)> taken;    // plots, pools, districts and landmarks; null: nothing
};
// Rows of lamps along the streets that are lit: those with buildings beside them. The result depends on nothing but its input.
std::vector<Post> place(const std::vector<Street>& streets, const Around& around);

}  // namespace st::lighting
