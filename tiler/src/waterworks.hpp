// Dams, weirs, piers, breakwaters, groynes and quays: shapes shared by the layer (waterworks.cpp), the roads that run over
// a dam, and the tests.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "objmesh.hpp"
#include "shapes.hpp"

namespace st::waterworks {

using obj::Pt;
using Ring = Ring2;

// --- plain geometry ---------------------------------------------------------------------------------------------------
std::vector<Pt> resample(const std::vector<Pt>& line, double step, bool closed);
Ring ribbon(const std::vector<Pt>& line, double half);         // a line widened to an area with round ends
std::vector<Pt> centreLine(const Ring& ring, double step);     // of a long, thin, possibly curved area, end to end

// --- dams -------------------------------------------------------------------------------------------------------------
// Everything is in workspace coordinates; heights are those of the function `ground` (NaN: none).
struct DamInput {
    std::vector<Pt> axis;
    std::vector<std::vector<Pt>> road;  // the road along the crest: the crest is built around it
    double water = NAN;       // the reservoir's level
    double crest = NAN;       // mapped crest height
    double height = NAN;      // tagged height above the foundation
    double crestWidth = NAN;  // what the crest has to carry (a road), or its tagged width
    int upstream = 0;         // side of the axis with the reservoir: 1 left, -1 right, 0 unknown (the higher one)
    std::string type, material;
    std::function<double(double, double)> ground;
    std::function<bool(double, double)> wet;  // is there mapped water at a place?
};
struct Dam {
    enum class Body { Concrete, Embankment };
    Body body = Body::Concrete;
    bool inGround = false;         // the elevation model has the dam already: the faces follow it
    double crest = 0, half = 3;    // height of the crest, half its width
    double water = NAN;
    std::vector<double> shore;     // per station: how far from the crest line the mapped reservoir begins; NaN: hillside
    std::vector<Pt> c, n;          // stations along the crest, unit vector downstream
    std::vector<double> s;         // metres along
    std::vector<double> z;         // levels from the crest down
    std::vector<std::vector<double>> down, up;  // [station][level]: how far each face lies from the crest line
    std::vector<double> bottomDown, bottomUp;   // the faces end here, inside the ground
    obj::V3 face(size_t station, size_t level, bool downstream) const;
    // The crest's height at p, or NaN beside it.
    double crestAt(const Pt& p) const;
};
// False when the axis is too short or has no ground under it.
bool shapeDam(const DamInput& in, Dam& out);

// Maps end a reservoir a few metres short of the dam's face: the outlines of the water missing between the two (for the
// water layer), and of the ground that must not show there: the dam as the elevation model has it, smeared over the
// water (for the terrain).
std::vector<Ring> waterAtDam(const Dam& d);
std::vector<Ring> groundInDam(const Dam& d);

// The dams of a workspace, for layers that have to go over them (empty without any).
std::vector<Dam> loadDams(const Workspace& ws, Sampler& sampler, DemCache& dem);

// --- rubble -----------------------------------------------------------------------------------------------------------
// Armour stones, each a different broken block about 2 m across around the origin.
obj::Part stone(unsigned seed, const obj::Rgb& tint);

// --- piers ------------------------------------------------------------------------------------------------------------
// How high the sea stands over its mean at a spring tide (m), coast by coast: the decks of piers lie higher.
double springTide(double lon, double lat);

}  // namespace st::waterworks
