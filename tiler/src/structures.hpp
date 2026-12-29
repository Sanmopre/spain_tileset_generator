// Civil structures shared by the road and rail layers: tunnel portals and bridge piers.
#pragma once
#include <array>
#include <cstdint>
#include <map>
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
// Concrete headwall with wing walls and a dark arched opening, its outer face on the portal point.
void portal(obj::Mesh& m, const Portal& p);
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
// Bridge pier: a concrete wall-column across the deck at c (along: unit direction of the deck), from z0 to z1.
void pier(obj::Mesh& m, const obj::Pt& c, const obj::Pt& along, double halfAcross, double z0, double z1);

}  // namespace st::structures
