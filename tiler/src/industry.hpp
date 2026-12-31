// Ports and industry: the shapes of tanks, silos, cranes, container stacks and pipes, shared by the layer (industry.cpp)
// and the tests. What stands where is decided by the fetcher's build step industry (fetch_core/build/industry.py).
#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "lights.hpp"
#include "objmesh.hpp"

namespace st { class VectorFile; }

namespace st::industry {

using obj::Pt;
using obj::Rgb;
using obj::V3;

// One row of industry_objects. `ground` is the ellipsoidal height of its foot.
struct Thing {
    std::string osmId, kind, design, name, content, colour, group;
    Pt p{};
    double radius = 0, length = 0, width = 0, height = 0, heading = 0, pose = 0, ground = 0;
    bool estimated = false, lit = false;

    double part(int salt) const;       // 0..1, always the same for a thing
    double groupPart(int salt) const;  // the same for everything of its group (one owner, one paint)
    double top() const;                // the highest point above the foot, m
};

// What the close-up mesh adds: stairs, railings, pipes, wheels. The other one is seen from everywhere. Both can be the same mesh.
void emit(obj::Mesh& far, obj::Mesh& near, const Thing& t);
void lamps(std::vector<lights::Lamp>& out, const Thing& t);  // warning lights, for things that are `lit`

// Lines: dykes, walkways, galleries over silos, conveyors, pipes, crane rails.
struct Line {
    std::string osmId, kind, name, content, group;
    std::vector<Pt> p;
    std::vector<double> ground;   // per point
    double width = 1, height = 1;
    bool estimated = false;
    std::vector<std::pair<Pt, double>> props;  // galleries: the silos under it and the heights of their tops above their feet
};
void emit(obj::Mesh& far, obj::Mesh& near, const Line& l);

// Refineries and chemical works (plant_models.cpp): one place beside the pipe rack of a unit, kPlaceX along it and kPlaceY deep, or two
// places (design cat_cracker); flares, chimneys and cooling cells; and the rack itself.
inline constexpr double kPlaceX = 12.0, kPlaceY = 15.0;
bool emitPlant(obj::Mesh& far, obj::Mesh& near, const Thing& t);  // false: not one of these
void emitRack(obj::Mesh& far, obj::Mesh& near, const Line& l);
std::vector<V3> flareTip(const Thing& t);  // where the warning lights of a flare go (its top)

// The containers of a stack are copies of a few models (obj::LayerSpec::models), in this order: boxes, then frames, for every size and paint;
// then their lettering. containerLettering: the model that goes with a box.
std::vector<obj::Model> containerModels();
int containerLettering(int box);
// How many containers lie on each other at every place [bay][row] of a block.
std::vector<std::vector<int>> stacking(const Thing& block);

// Names of the glTF materials with pictures of their own (obj::LayerSpec::textures) and of the floodlights.
inline const std::string kContainer = "painted_metal#container", kTank = "painted_metal#tank", kPaint = "painted_metal",
                         kCorrugated = "metal_sheet#silo", kYard = "concrete#yard", kShell = "concrete#shell", kFlood = "light#port", kCraneLamp = "light#crane",
                         kPlantLamp = "light#plant", kPlantFlood = "light#plant_flood", kFlame = "flame#flare", kClad = "metal_sheet#clad",
                         kBoxSheet = "painted_metal#box", kMarks = "painted_metal#marks";  // pictures with places for things, not tiles: sizes 1
nlohmann::json lampMaterial(const std::string& name);  // of the four lamps
nlohmann::json flameMaterial();
void setAllPictures(obj::LayerSpec& spec, const std::filesystem::path& textures);  // of every material above that has some
void setPictures(obj::LayerSpec& spec, const std::filesystem::path& textures);  // those of containers and lettering; "" = no lettering

// Paved ground: the yards of ports (industry_areas), forecourts of petrol stations and toll plazas (motorway_areas).
struct Yard {
    std::vector<std::vector<Pt>> rings;
    double heading = 0, tone = 0.62;
};
inline constexpr double kBlock = 100, kPaving = 0.17;  // side of the squares that a yard is drawn in; its height above the DEM
std::vector<Yard> loadYards(const VectorFile& db, const char* table);
void pave(obj::Mesh& m, DemCache& dem, const Yard& y, long long bx, long long by);  // the part in one square, of material kYard

// The paved yards of a workspace (rings, exterior first, workspace CRS): the terrain keeps clear of their paving.
std::vector<std::vector<std::vector<Pt>>> pavedYards(const Workspace& ws);

}  // namespace st::industry
