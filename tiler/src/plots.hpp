// Swimming pools, and the walls, fences, hedges and gates around plots (the build step plots): what the layers pools
// and plots draw, and what other layers have to keep clear of.
#pragma once
#include <array>
#include <map>
#include <string>
#include <vector>

#include "objmesh.hpp"
#include "workspace.hpp"

namespace st::plots {

using obj::Pt;
using Ring = std::vector<Pt>;
using Polygon = std::vector<Ring>;  // exterior first

struct Pool {
    std::string id, ref, access, source;
    int ground = 0;                  // pools with a common terrace have one ground, and one level
    double area = 0, depth0 = 1, depth1 = 1.6, axis = 0, tint = 0;  // the depth goes from 0 to 1 along the axis (degrees) or against it
    Ring basin;                      // counter-clockwise, first point not repeated
};
struct Ground {
    double level = -1e300;           // ellipsoidal height of the terrace, on the highest ground below it
    double lowest = 1e300;
    std::vector<Polygon> coping, terrace;
};
struct PoolItem {
    std::string kind, pool;
    int ground = 0;
    double heading = 0;
    Pt p{};
};
struct Pools {
    std::vector<Pool> pools;
    std::map<int, Ground> grounds;
    std::vector<Polygon> holes;      // where the terrain is cut out
    std::vector<PoolItem> items;
    // Pools inside a detailed district are left out. Empty without the build step.
    static Pools load(const Workspace& ws, DemCache& dem);
};

// Places where nothing else may stand: terraces and basins, and a strip along every border.
class KeepOut {
public:
    static KeepOut load(const Workspace& ws, double margin, bool animals = true);
    void add(const Ring& ring);
    void add(const Pt& a, const Pt& b, double margin);
    bool covers(const Pt& p) const;
    bool empty() const { return cells_.empty(); }

private:
    struct Seg { Pt a, b; double r; };
    static constexpr double kCell = 16;
    std::vector<Ring> rings_;
    std::vector<Seg> segs_;
    std::map<std::array<int, 2>, std::vector<int>> cells_;  // ring i: i, segment i: -1 - i
    void put(int what, double x0, double y0, double x1, double y1);
};

// Triangulates a polygon and adds it as a horizontal face.
void flat(obj::Mesh& m, const std::string& material, const Polygon& p, double z, const obj::Rgb& c);

// The pictures of assets/textures/plots for these materials.
std::map<std::string, obj::Texture> textures(const fs::path& dir, const std::vector<std::string>& materials);

}  // namespace st::plots
