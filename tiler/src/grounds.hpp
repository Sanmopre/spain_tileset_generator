// Sports grounds, playgrounds, golf, camping and building sites: the shapes of what stands there (sports_models.cpp, site_models.cpp),
// shared by the layers sports and sites (grounds.cpp) and the tests. What stands where is decided by the fetcher's build step grounds
// (fetch_core/build/grounds.py).
#pragma once
#include <string>
#include <vector>

#include "industry_pen.hpp"

namespace st::grounds {

using industry::Pen;
using obj::Mesh;
using obj::Pt;
using obj::Rgb;
using obj::V3;
using Ring = std::vector<Pt>;

// One row of grounds_objects. `ground` is the ellipsoidal height of what it stands on.
struct Thing {
    std::string osmId, kind, design, name, content, colour, group;
    Pt p{};
    double radius = 0, length = 0, width = 0, height = 0, heading = 0, pose = 0, ground = 0;
    bool estimated = false, flat = false;
    double part(int salt) const;       // 0..1, always the same for a thing
    double groupPart(int salt) const;  // the same for everything of one place
    int look() const { return colour.empty() ? int(groupPart(77) * 97) : std::atoi(colour.c_str()); }
};
// Fences, nets, hoardings and painted lines.
struct Line {
    std::string kind, colour, group;
    std::vector<Pt> p;
    double width = 0.1, height = 1;
};
// A house going up: its outline and how far it has come.
struct Frame {
    std::string osmId, design;
    Ring ring;                         // counter-clockwise, first point not repeated
    std::vector<Ring> holes;
    int floors = 1, planned = 1;
    double heading = 0, pose = 0, ground = 0;
    double height() const;             // of its highest slab above the ground
};

// What is seen from everywhere goes to `far`, what shows close up to `near` (and the finest parts to near.close).
void emitSports(Mesh& far, Mesh& near, const Thing& t);
void emitSite(Mesh& far, Mesh& near, const Thing& t);
void emitFrame(Mesh& far, Mesh& near, const Frame& f);
void emitLine(Mesh& far, Mesh& near, const Line& l, DemCache& dem);
double topOf(const Thing& t);          // its highest point above its foot, m

inline constexpr double kLift = 0.17;  // the surfaces lie over the ground (0.15 m) and under the roads (0.25 m)
inline constexpr double kMark = 0.02;  // painted lines over their surface

// glTF materials with pictures of their own (assets/textures/sports) and the lamps.
inline const std::string kGrass = "grass#lawn", kTurf = "plastic#turf", kRubber = "rubber#floor", kClay = "soil#clay", kSand = "sand#play", kEarth = "soil#site",
                         kCourt = "concrete#court", kPly = "wood#ply", kNet = "wire_mesh#net", kChain = "wire_mesh#chain", kPane = "glass#pane", kLamp = "light#sport",
                         kSheer = "plastic_film#net", kLine = "road_paint";
nlohmann::json paneMaterial();         // the clear glass of a padel court
nlohmann::json lampMaterial();

// The paved places of a workspace (rings, exterior first): the terrain keeps under their surfaces.
std::vector<std::vector<Ring>> pavedPlaces(const Workspace& ws);

}  // namespace st::grounds
