// Roads under the ground (fetch-core roads/tunnels.py works out how deep they run and what is built): the heights that the roads
// layer draws them at, the places where the terrain is cut open, and the layer tunnels with walls, ceilings, mouths and fittings.
#pragma once
#include <string>
#include <vector>

#include "shapes.hpp"

namespace st {
struct Workspace;
class DemCache;
}

namespace st::tunnels {

// "a,b,c;a,b,c" -> rows of numbers.
std::vector<std::vector<double>> rowsOf(const std::string& text);

// The height of a street along its length (road_segments.profile: share of the length, orthometric metres). Empty: on the ground.
struct Profile {
    std::vector<Pt2> points;
    bool empty() const { return points.empty(); }
    double at(double t) const;
};
Profile profileOf(const std::string& text);

// The height field of a junction (road_junctions.heights: x, y, height of its streets where they meet it).
struct Field {
    std::vector<std::array<double, 3>> known;
    bool empty() const { return known.empty(); }
    double at(const Pt2& p) const;
};
Field fieldOf(const std::string& text);

// How a street leaves the ground: where its middle lies half a metre under it, it is level from kerb to kerb. All heights
// ellipsoidal; ground: under the point itself, middle: under the middle of the street, deck: of the street.
double sunkHeight(double ground, double middle, double deck);

// A ring moved outwards (hole: inwards) by d metres.
Ring2 movedOut(const Ring2& r, double d, bool hole);

// Places of a workspace: open to the sky (cuttings, and tunnels whose slab stands out of the ground), and the covered rest.
struct Places {
    std::vector<std::vector<Ring2>> open, covered, lid;
    static Places load(const Workspace& ws);
};

inline constexpr double kSurface = 0.11;  // m: what lies on the ground is drawn this much higher (roads.cpp)

}  // namespace st::tunnels
