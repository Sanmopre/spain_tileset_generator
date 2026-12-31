// The height of railway tracks: what the layer rail draws, and what platforms, trains and signals (the layer stations) stand by.
#pragma once
#include <array>
#include <map>
#include <vector>

#include "objmesh.hpp"
#include "workspace.hpp"

namespace st::tracks {

using obj::Pt;

inline constexpr double kFoot = 0.45;   // rail foot above the ground profile
inline constexpr double kHead = 0.172;  // height of a rail
inline constexpr double kStreet = 0.08;  // head of the rails of a tramway above its profile: they lie in the street

struct Profile {
    std::vector<Pt> c;           // stations, 3 m apart at most
    std::vector<Pt> n;           // left normals
    std::vector<double> s, z;    // distance, height of the ground line (ellipsoidal)
    std::vector<double> ground;  // DEM at the station
    std::vector<double> drop;    // how far the bed of the water under it lies below that
};
// Stations along a track, its normals and heights: the DEM smoothed along it, or straight from end to end on a bridge.
// False: no DEM under it.
bool profile(Profile& w, const std::vector<Pt>& line, bool bridge, DemCache& dem);

// How high the heads of the rails are around any place.
class Heads {
public:
    static Heads load(const Workspace& ws, DemCache& dem);
    void add(const Profile& w, double head);
    // Beside a track its own height, between tracks something in between; NaN: none within `reach`.
    double at(const Pt& p, double reach = 24) const;
    bool empty() const { return cells_.empty(); }

private:
    static constexpr double kCell = 24;
    struct Seg { Pt a, b; double za, zb; int way; };
    std::vector<Seg> segs_;
    std::map<std::array<int, 2>, std::vector<int>> cells_;
    int ways_ = 0;
};

}  // namespace st::tracks
