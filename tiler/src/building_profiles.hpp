// Building profiles by area type (zones/profiles.json) and the zones that set them (GeoJSON): how buildings without
// an OSM height are filled in, and whether they get architectural details (balconies, entrances, rooftop clutter).
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "geo.hpp"

namespace st {

// Stable 64-bit hash (FNV-1a) of a string with a salt: per-building choices that do not change between runs.
uint64_t hash64(const std::string& s, uint64_t salt);
uint64_t hash64(int64_t a, int64_t b, uint64_t salt);
// Uniform in [0, 1) from a hash.
inline double unit(uint64_t h) { return double(h % 1000003) / 1000003.0; }

// Floors for a building without height or building:levels: first matching rule wins.
struct LevelRule {
    std::set<std::string> types;  // OSM building=*; "*" matches any
    double minArea = 0, maxArea = std::numeric_limits<double>::infinity();  // footprint, m^2
    int detached = -1;            // -1: either; 1: free-standing only; 0: sharing walls with neighbours only
    int lo = 1, hi = 1;           // floors, inclusive
};

// Architectural details on flat-roofed buildings (shares are the fraction of eligible buildings that get the part).
struct DetailParams {
    bool enabled = false;
    std::set<std::string> types;                     // building types that get details ("*": any)
    std::set<std::string> balconyTypes, shopTypes;   // ... and of those, balconies / shopfronts at the ground floor
    int minLevels = 3;
    double minArea = 60;      // m^2
    double parapetM = 1.0;    // the top metre of the walls becomes a parapet around the flat roof
    double corniceShare = 0.5, balconyShare = 0.75, shopShare = 0.6, entranceShare = 1.0, housingShare = 0.85,
           clutterShare = 0.7, antennaShare = 0.5, solarShare = 0.15, facadeAcShare = 0.06;
};

struct BuildingProfile {
    std::string name, description;
    std::vector<LevelRule> levels;  // none: the legacy 6 m for untagged buildings
    DetailParams details;
};

class BuildingProfiles {
public:
    // Built in: one "town" profile with no rules and no details, the behaviour without a profiles file.
    BuildingProfiles();
    static BuildingProfiles load(const std::filesystem::path& json);
    int index(const std::string& name) const;  // throws for an unknown name
    const BuildingProfile& operator[](int i) const { return list[size_t(i)]; }
    size_t size() const { return list.size(); }
    std::vector<BuildingProfile> list;
    int fallback = 0;  // profile outside every zone
    std::map<std::string, int> styles;  // the profile that stands in for a style of the Blender generator ("styles")
    int forStyle(const std::string& style) const;  // the fallback for a style without a profile
};

// Floors for an untagged building, or 0 when no rule matches. `cell` is shared by neighbouring buildings (a block gets
// similar heights), `own` is the building's: about a third of the buildings step one floor up or down from the cell's.
int defaultLevels(const BuildingProfile& p, const std::string& type, double area, bool detached, uint64_t cell,
                  uint64_t own);

// 32-bit hash of a building's reference (FNV-1a and the finalizer of MurmurHash3) for its place in a transition.
uint32_t styleHash(const std::string& s, uint32_t salt);

// Polygons that set the profile (GeoJSON in lon/lat, each feature with a "profile", or the "style" of the Blender
// generator, and an optional "name"). Where zones overlap, the later feature wins.
// Zones with a style mix along their border: within a band "transition_m" wide, buildings of both sides stand side by
// side ("mix": 0 none, 1 half and half at the border). The same rule as scripts/style_map.py of
// blender_procedural_generation, explained there, so both kinds of building change at the same places.
class ZoneMap {
public:
    void load(const std::filesystem::path& geojson, const BuildingProfiles& profiles);
    void add(MultiPolygon poly, int profile, std::string name, double transitionM = 0, double mix = 0);
    // The zone of a building, by its reference; -1 outside every zone.
    int zoneOf(const std::string& ref, double lon, double lat) const;
    int profileOf(const std::string& ref, double lon, double lat, int fallback) const;
    // The zone on top at a point, without transitions.
    int zoneAt(double lon, double lat) const;
    int profileAt(double lon, double lat, int fallback) const;
    size_t size() const { return zones_.size(); }
    const std::string& name(size_t i) const { return zones_[i].name; }

private:
    struct Zone {
        MultiPolygon poly;
        GeoRect box;
        int profile;
        std::string name;
        double transitionM, mix;
        bool contains(double lon, double lat) const;
    };
    std::vector<Zone> zones_;
    int outside_ = -1;  // profile of "style_defaults", -1: none given
};

// Building footprints (workspace CRS) in a grid, for "does another building stand here" queries: party walls, and
// free-standing buildings.
class FootprintIndex {
public:
    using Pt = std::array<double, 2>;
    using Ring = std::vector<Pt>;
    void add(int id, const std::vector<Ring>& rings);  // one polygon, exterior first; a building may add several
    // The id of a footprint covering p, other than `exclude`; -1 if none.
    int at(Pt p, int exclude = -1) const;

private:
    static constexpr double kCell = 40.0;
    struct Poly {
        int id;
        std::vector<Ring> rings;
        double x0, y0, x1, y1;
    };
    std::vector<Poly> polys_;
    std::map<std::pair<int64_t, int64_t>, std::vector<uint32_t>> grid_;
};

// Share (0..1) of the outline of building `id` (its polygons' exterior rings) with another building just outside:
// sampled every ~2 m, 0.6 m out from each wall.
double sharedOutline(const FootprintIndex& index, int id, const std::vector<std::vector<FootprintIndex::Ring>>& polys);

}  // namespace st
