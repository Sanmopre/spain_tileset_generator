// Placed 3D models (the build step landmarks, from landmarks/landmarks.yaml): the footprints they
// replace, which the generated layers (buildings, trees, furniture, roads) leave empty.
#pragma once
#include <array>
#include <string>
#include <vector>

namespace st {

struct Workspace;

class LandmarkFootprints {
public:
    using Pt = std::array<double, 2>;  // workspace CRS
    // The footprints of the workspace's landmarks whose `drop` list names `layer` (none without the db layer), and
    // those of the detailed districts in use (district.hpp), which bring their own version of every layer.
    static LandmarkFootprints load(const Workspace& ws, const std::string& layer);
    void add(std::vector<std::vector<Pt>> rings);  // one polygon, exterior first
    void leaveOpen(std::vector<std::vector<Pt>> rings);  // never covered, whatever lies over it
    bool empty() const { return polys_.empty(); }
    size_t size() const { return polys_.size(); }
    bool covers(Pt p) const;
    // Most of an outline lies in the footprints: for buildings whose middle is outside of themselves (a crescent, a ring).
    bool coversMost(const std::vector<Pt>& ring) const;
    // The pieces of a polyline outside every footprint, cut to within `step` metres of the footprint edges.
    std::vector<std::vector<Pt>> outside(const std::vector<Pt>& line, double step = 1.0) const;

private:
    struct Poly {
        std::vector<std::vector<Pt>> rings;
        double x0, y0, x1, y1;
    };
    static void put(std::vector<Poly>& to, std::vector<std::vector<Pt>> rings);
    static bool within(const std::vector<Poly>& polys, Pt p);
    std::vector<Poly> polys_;
    std::vector<Poly> openings_;  // holes in all of them: ramps of road tunnels in a detailed district
};

}  // namespace st
