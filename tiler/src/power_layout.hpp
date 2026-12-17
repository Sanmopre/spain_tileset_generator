// Power line layout (tiler power): what kind of support carries a line, where the supports stand, where the
// conductors hang from them and how much they sag. Pure geometry in projected metres (workspace CRS), unit tested.
#pragma once
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace st::power {

using Pt = std::array<double, 2>;

// Support families, by the line's voltage: lattice transmission towers (>= 110 kV), lattice towers of sub-transmission
// lines (>= 30 kV, and power=line without a voltage), concrete distribution poles (1-30 kV, and power=minor_line without
// one), wooden low-voltage poles (< 1 kV).
enum class Class { HV, MV, Dist, LV };
const char* className(Class c);

struct LineSpec {
    std::string power;  // line, minor_line, cable
    double voltage = NAN, cables = NAN, circuits = NAN;
};
Class classify(const LineSpec& l);
int circuitsOf(const LineSpec& l, Class c);  // circuits=*, else cables / 3, else 1
double defaultHeight(Class c, double voltage);
double typicalSpan(Class c);  // m between supports, for lines whose supports are not mapped
inline double maxSpan(Class c) { return 1.8 * typicalSpan(c); }
inline bool lattice(Class c) { return c == Class::HV || c == Class::MV; }

// A conductor's suspension point: `x` across the line (left of travel positive), `z` above the ground.
struct Attach {
    double x, z;
    bool earth;  // the earth (shield) wire on the peak
};
// The arm layout and its conductors for a support of height H: single-circuit lattice towers carry a lower arm with two
// phases and a short upper arm with the third ("triangle"), double-circuit towers three arms with a phase at each end,
// distribution poles a cross-arm with two pin insulators and one on the pole top, low-voltage poles one bundled cable.
struct Arm {
    double z, reachL, reachR;  // height of the arm's underside; length to each side (0: no arm on that side)
};
struct Layout {
    std::vector<Arm> arms;
    std::vector<Attach> wires;
    double insulator = 0;  // suspension insulator length (lattice towers), or pin height (distribution poles)
    double bodyTop = 0;    // top of the lattice body; the peak for the earth wire goes on to H
};
Layout layout(Class c, int circuits, double H);

// Where the supports stand on a line: its tagged tower and pole nodes, plus its ends; where the mapped supports are
// further apart than maxSpan, the line's other vertices (bends), and on straight runs still longer than that, supports
// spaced evenly. Lines with fewer than two tagged supports use all their vertices. `across` points left of travel,
// along the bisector of the bend.
struct Planned {
    Pt p;
    Pt across;
    int vertex;  // index in the line, -1 for an inserted support
    bool tagged;
};
std::vector<Planned> planSupports(const std::vector<Pt>& line, const std::vector<char>& tagged, Class c);

// Sag at mid-span of a conductor of horizontal length L (parabola for the catenary of the class's tension), at most
// what keeps `clearance` metres between the lower suspension point's height above ground and the conductor.
double sag(Class c, double L, double lowAttachAboveGround);
inline double sagZ(double za, double zb, double s, double t) { return za + (zb - za) * t - 4 * s * t * (1 - t); }

}  // namespace st::power
