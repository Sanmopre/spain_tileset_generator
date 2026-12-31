// Civil structures shared by the road and rail layers: tunnel portals and bridge piers.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "objmesh.hpp"

namespace st::structures {

// A tunnel mouth: the end point of a tunnel way, the direction out of the tunnel, the opening's half width and height.
struct Portal {
    obj::Pt p, out;
    double halfWidth, height, ground;
};
// End points of all tunnel ways of a layer: OSM splits a tunnel into several ways, and where two of them meet the
// tunnel goes on underground, so that end gets no portal.
class TunnelEnds {
public:
    void add(const std::vector<obj::Pt>& line);
    void addSurface(const std::vector<obj::Pt>& line);  // a way above ground (not tunnel, layer >= 0)
    bool joined(const obj::Pt& p) const;   // the end of more than one tunnel way
    bool surfaced(const obj::Pt& p) const;  // a surface way ends here too: the tunnel comes out of the ground

private:
    std::map<std::pair<int64_t, int64_t>, int> n_, surface_;
};
// Portals at the ends of a tunnel way that come out of the ground: not where the DEM has no data, nor where the way
// joins another tunnel way, and only where a surface way continues it (ends).
std::vector<Portal> portalsAt(const std::vector<obj::Pt>& line, double halfWidth, double height, DemCache& dem,
                              const TunnelEnds* ends = nullptr);
// Concrete headwall with an arched opening, coping and wing walls. The bore is 2.6 m deep and gets dark towards the portal
// point, where the hill closes it. `close`: the version seen from nearby.
void portal(obj::Mesh& m, const Portal& p, bool close = false);
// The height of a bridge deck comes from the ground at the two ends of its way. A bridge cut at a footprint (a detailed
// district) keeps them: where a piece of the way starts and ends along the whole of it, 0 to 1.
struct Span {
    obj::Pt first{}, last{};  // the ends of the whole way
    double from = 0, to = 1;
    double lift0 = 0, lift1 = 0;  // the deck above the ground at the ends of the way (curated streets: a bridge of several pieces)
    static Span of(const std::vector<obj::Pt>& whole, const std::vector<obj::Pt>& piece);
    // The deck at the ends of the piece, from the ground at the ends of the whole way.
    std::array<double, 2> heights(double h0, double h1) const {
        return {h0 + lift0 + (h1 + lift1 - h0 - lift0) * from, h0 + lift0 + (h1 + lift1 - h0 - lift0) * to};
    }
};
// Where the columns of a pier stand, across the deck from its middle.
std::vector<double> columnsOf(double halfAcross);
// Bridge pier: round columns under a cross beam at c (along: unit direction of the deck), from z0 to z1.
void pier(obj::Mesh& m, const obj::Pt& c, const obj::Pt& along, double halfAcross, double z0, double z1, bool close = false);

// The columns of piers (x, y, radius) that stand in a river, as the property `in_water` (waterside.hpp).
std::string pillarsInWater(const std::vector<std::array<double, 3>>& columns, DemCache& dem, const Projector& proj);

// Streets and tracks on the ground, which piers keep clear of.
class Under {
public:
    void add(const std::vector<obj::Pt>& line, double halfWidth);
    // All streets and tracks of a workspace, bridges too, but not what runs in a tunnel.
    static Under load(const Workspace& ws);
    bool clear(const obj::Pt& p, double margin) const;

private:
    struct Seg { obj::Pt a, b; double half; };
    std::map<std::pair<int, int>, std::vector<Seg>> cells_;
};

}  // namespace st::structures
