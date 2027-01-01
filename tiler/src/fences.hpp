// Shapes that run along a line on the ground: walls, copings, nets, railings, guard rails, hedges. Shared by the layers plots,
// barriers, energy and rail.
#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "objmesh.hpp"

namespace st::fences {

using obj::Mesh;
using obj::Pt;
using obj::Rgb;
using obj::V3;

struct Line {
    double height = 1.8, tint = 0;   // tint: 0..1, what makes two of a kind differ
    std::vector<Pt> c;
    std::vector<double> s, ground;   // metres along, height of the ground
    double length() const { return s.back(); }
};
// Adds the points of a line at most `step` apart, with the ground under them. False: too short, or no DEM.
bool survey(Line& l, const std::vector<Pt>& points, double step, DemCache& dem);

struct Spot { Pt p, dir; double z; };
Spot at(const Line& b, double s);
// The line between two stations with its bends, and its ground.
std::pair<std::vector<Pt>, std::vector<double>> part(const Line& b, double s0, double s1);

void strip(Mesh& m, const Line& b, const std::string& mat, double s0, double s1, double lo, double hi, double t, const Rgb& c);
void rail(Mesh& m, const Line& b, const std::string& mat, double s0, double s1, double h, double r, const Rgb& c, int sides = 4);
void upright(Mesh& m, const Line& b, const std::string& mat, double s, double lo, double hi, double r, const Rgb& c, int sides);
// Places of the posts between two ends, not more than `gap` apart.
std::vector<double> posts(double s0, double s1, double gap);

// One upright sheet seen from both sides, for materials with holes (wire_mesh#chain, wire_mesh#welded).
void net(Mesh& m, const Line& b, const std::string& mat, double s0, double s1, double lo, double hi, const Rgb& c);

// Stations with the normals to their left (longer in bends), for shapes with a constant cross-section.
struct Path {
    std::vector<Pt> c, n;
    std::vector<double> z, s;
};
Path path(const std::vector<Pt>& c, const std::vector<double>& z, double s0 = 0);
Path path(const Line& b);
Path cut(const Path& p, double s0, double s1);
// A cross-section {left, up} drawn along the path: its points from the left foot over the top to the right foot. `closed`: ends shut.
void sweep(Mesh& m, const std::string& mat, const Path& p, const std::vector<Pt>& section, const Rgb& c, bool closed = true, bool smooth = false);

// A wall of rough stone, half thickness t: its top and both faces go in and out.
void roughWall(Mesh& m, const Line& b, double s0, double s1, double t, const Rgb& c);

// Hedge: a body with an uneven surface (half as thick as `half`), and the twigs that stand out of it close up: copies of
// model `sprig` of the layer.
void hedge(Mesh& m, const Line& b, double s0, double s1, double half = 0.27);
void hedgeLeaves(Mesh& m, const Line& b, double s0, double s1, int sprig, double half = 0.27);
obj::Part sprig();  // material vegetation#sprig

// A fence of diamond mesh on round steel posts, 2 to 3 m apart.
void chainLink(Mesh& m, const Line& b, double s0, double s1, const Rgb& c, bool close);

// Loose stuff tipped on the ground, its middle at p: radius R, its sides as steep as `steep`, uneven by `rough` m. `tint`: a colour for each place of it
// (metres from the middle), in place of c.
void heap(Mesh& m, const std::string& mat, const Pt& p, double R, double turn, double steep, double rough, const Rgb& c, DemCache& dem, bool close,
          const std::function<Rgb(double, double)>& tint = nullptr);

}  // namespace st::fences
