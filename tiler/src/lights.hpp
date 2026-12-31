// Lights in the tiles: how a lamp looks and behaves, as glTF material extras a client can follow (Godot-Digital-Twin
// does), and the red warning lights of tall structures.
//
// A light material has extras.light = true and, where they apply (docs/guide/infrastructure.md, "Lights"):
//   light_group      path the client switches lights by, e.g. "airport/SVQ/09-27/papi"
//   light_beam       [horizontal, vertical] half angles (degrees) at half the light: the lamp is a flat lens that shines
//                    along its normal; without it a lamp shines to all sides
//   light_below      [r, g, b], the colour seen from below the beam's axis (a PAPI unit: white above, red below)
//   light_flash      [period, on, phase] in seconds
//   light_hours      "night" or "day": lit only then
//   light_intensity  its light compared with an ordinary runway lamp: how far it is seen
#pragma once
#include <array>
#include <compare>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "common.hpp"
#include "workspace.hpp"

namespace st::lights {

using Colour = std::array<float, 3>;  // linear
inline constexpr Colour kWhite{1.0f, 0.95f, 0.8f}, kGreen{0.1f, 1.0f, 0.3f}, kRed{1.0f, 0.05f, 0.02f}, kBlue{0.1f, 0.3f, 1.0f},
    kYellow{1.0f, 0.7f, 0.05f};

struct Light {
    std::string name = "light";  // of the material
    Colour colour = kWhite;
    double strength = 4.0;  // KHR_materials_emissive_strength
    std::string group;
    std::array<double, 2> beam{0, 0};  // 0: all directions
    std::optional<Colour> below;
    std::array<double, 3> flash{0, 0, 0};  // period 0: steady
    std::string hours;
    double intensity = 1.0;
    auto operator<=>(const Light&) const = default;
};
// Emission per colour: pure red and blue look much darker than white at the same strength.
double strengthOf(const Colour& c);
json material(const Light& l, double scale = 1.0);

// --- warning lights of tall structures (obstruction lights, ICAO Annex 14 chapter 6, Spanish RD 584/1972) ------------------
// Lit: what stands 100 m above the ground anywhere, and what reaches the surfaces that are kept free around a runway:
// 30 m within 4 km of it, rising 5 % beyond (inner horizontal and conical surface; the first is at 45 m, less a
// margin for higher ground); 2 % upwards from 60 m before
// its ends, in a fan (approach surface); 1 : 7 upwards from 150 m beside it (transitional surface). At least 10 m.
// Given: the distance from the runway, how far beyond its end (0 or less: beside it), and how far to its side.
double minLitHeight(double distance, double beyond = 0, double aside = 1e9);

class Obstacles {
public:
    explicit Obstacles(const Workspace& ws);  // the workspace's runways
    bool lit(std::array<double, 2> p, double height) const;  // height above the ground, m
    bool nearRunway(std::array<double, 2> p, double distance) const;

private:
    std::vector<std::array<double, 4>> runways_;  // segments, workspace CRS
};

struct Lamp {
    std::array<double, 3> p;  // workspace CRS x, y and ellipsoidal height
    double radius;            // m
    Light light;
};
// The lamps of a structure of `height` m, by its height: up to 45 m a steady red one on top; up to 150 m a flashing red
// one on top (40 a minute, all together) and steady ones in the middle; above, more levels, 50 m apart at most.
// With `day`, a white flash by day, for structures without red and white paint.
// `levelAt` gives the places of the lamps of a level (its height above the ground): around a chimney, on a mast's legs.
template <typename LevelAt>
void warningLamps(std::vector<Lamp>& out, const std::string& kind, double height, bool day, LevelAt&& levelAt);
Light warningTop(const std::string& kind, double height);
Light warningDay(const std::string& kind);
Light warningMiddle(const std::string& kind);
std::vector<double> warningLevels(double height);  // heights of the steady lamps below the top

template <typename LevelAt>
void warningLamps(std::vector<Lamp>& out, const std::string& kind, double height, bool day, LevelAt&& levelAt) {
    for (const auto& p : levelAt(height)) {
        out.push_back({p, 0.22, warningTop(kind, height)});
        if (day && height > 45) out.push_back({{p[0], p[1], p[2] + 0.5}, 0.2, warningDay(kind)});
    }
    for (double z : warningLevels(height))
        for (const auto& p : levelAt(z)) out.push_back({p, 0.12, warningMiddle(kind)});
}

// Lamps are seen from much farther than the structures that carry them: they get coarse tiles of their own,
// <folder>/lamps/{z}/{x}/{y}.glb. Returns the tiles' nodes, to add to the layer's children, and adds their region to `total`.
inline constexpr double kLampError = 700.0;  // lamps load within ~29x this (m)
inline constexpr int kLampLevel = 12;
inline constexpr double kTiny = 0.08;  // m: lamps below this radius (hidden in the head of a street lamp) are an octahedron
json writeLampTiles(const Workspace& ws, const std::filesystem::path& folder, const std::vector<Lamp>& lamps, Region& total);

}  // namespace st::lights
