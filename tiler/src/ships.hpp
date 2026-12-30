// Ships at the quays, at anchor and in marinas: the shapes (ship_models.cpp) and the layer `ships` (ships.cpp). Where they lie is decided by
// the fetcher's build step industry (fetch_core/build/ships.py), from the aerial photo where that shows them.
#pragma once
#include <string>
#include <vector>

#include "industry.hpp"

namespace st::ships {

using industry::Rgb;
using industry::V3;
using obj::Pt;

struct Ship {
    std::string design, name, group;
    Pt p{};                       // the middle of the ship
    double length = 100, beam = 16, heading = 0;  // the way the bow points, degrees clockwise from north
    double side = 0, gap = 1;     // the quay lies to starboard (1), to port (-1) or nowhere (0), this far from the side
    double water = 0, quay = 3;   // ellipsoidal height of the water, height of the quay above it
    double tiers = 0;             // container ships: at most so many boxes on deck
    bool estimated = false;
    double part(int salt) const;
};

struct Size {
    double deck, draft, top;  // main deck above the water, keel below it, the highest point (masts) above it
};
Size sizeOf(const Ship& s);

// Boats (yacht, motorboat, open_boat) are copies of models after the containers' in models().
void emit(obj::Mesh& far, obj::Mesh& near, const Ship& s);
bool known(const std::string& design);
std::vector<obj::Model> models();  // containers first, as industry::containerModels(), then boats

inline const std::string kHull = "painted_metal#hull", kShipLamp = "light#ship", kWindow = "glass#ship";

}  // namespace st::ships
