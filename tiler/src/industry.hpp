// Ports and industry: the shapes of tanks, silos, cranes, container stacks and pipes, shared by the layer (industry.cpp)
// and the tests. What stands where is decided by the fetcher's build step industry (fetch_core/build/industry.py).
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "lights.hpp"
#include "objmesh.hpp"

namespace st::industry {

using obj::Pt;
using obj::Rgb;
using obj::V3;

// One row of industry_objects. `ground` is the ellipsoidal height of its foot.
struct Thing {
    std::string osmId, kind, design, name, content, colour, group;
    Pt p{};
    double radius = 0, length = 0, width = 0, height = 0, heading = 0, pose = 0, ground = 0;
    bool estimated = false, lit = false;

    double part(int salt) const;       // 0..1, always the same for a thing
    double groupPart(int salt) const;  // the same for everything of its group (one owner, one paint)
    double top() const;                // the highest point above the foot, m
};

// What the close-up mesh adds: stairs, railings, pipes, wheels. The other one is seen from everywhere. Both can be the same mesh.
void emit(obj::Mesh& far, obj::Mesh& near, const Thing& t);
void lamps(std::vector<lights::Lamp>& out, const Thing& t);  // warning lights, for things that are `lit`

// Lines: dykes, walkways, galleries over silos, conveyors, pipes, crane rails.
struct Line {
    std::string osmId, kind, name, content, group;
    std::vector<Pt> p;
    std::vector<double> ground;   // per point
    double width = 1, height = 1;
    bool estimated = false;
    std::vector<std::pair<Pt, double>> props;  // galleries: the silos under it and the heights of their tops above their feet
};
void emit(obj::Mesh& far, obj::Mesh& near, const Line& l);

// The containers of a stack are copies of a few models (obj::LayerSpec::models), in this order: boxes, then frames, for every size and paint.
std::vector<obj::Model> containerModels();
// How many containers lie on each other at every place [bay][row] of a block.
std::vector<std::vector<int>> stacking(const Thing& block);

// Names of the glTF materials with pictures of their own (obj::LayerSpec::textures) and of the floodlights.
inline const std::string kContainer = "painted_metal#container", kTank = "painted_metal#tank", kPaint = "painted_metal",
                         kCorrugated = "metal_sheet#silo", kYard = "concrete#yard", kShell = "concrete#shell", kFlood = "light#port", kCraneLamp = "light#crane";
nlohmann::json lampMaterial(bool mast);

// The paved yards of a workspace (rings, exterior first, workspace CRS): the terrain keeps clear of their paving.
std::vector<std::vector<std::vector<Pt>>> pavedYards(const Workspace& ws);

}  // namespace st::industry
