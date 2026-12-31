// Panels with letters: road signs, names of stations, numbers. Every letter lies ready in one picture, on the colour of its panel
// (assets/textures/transport/letters.jpg, made by tools/make_transport_assets.py), so a panel is a few quads of one material.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "objmesh.hpp"

namespace st::lettering {

using obj::Pt;
using obj::V3;

inline const std::string kPanel = "painted_metal#panel";

struct Board {
    double x = 0, z = 0, w = 1, h = 0.5, cap = 0.2;  // its middle to the right as one reads it, lower edge, size, height of a capital: m
    std::string colour = "blue";                    // of letters.json: blue, white, green, red, orange, yellow, station, black
    std::vector<std::string> lines;                 // may contain symbols (<exit>, <down>) and plates of another colour ({red:N-6})
};
// The panels in a field `signs` of the workspace (JSON); none where it says nothing.
std::vector<Board> boards(const std::string& json);

class Letters {
public:
    static Letters load(const std::filesystem::path& textures);  // the folder assets/textures; without the picture panels are plain
    void use(obj::LayerSpec& spec) const;                    // tells the layer the picture of kPanel (spec.textureDir: that folder)
    // A panel whose x = z = 0 is at `foot` (workspace axes), read from the direction `front`. Its back and edges are aluminium.
    void draw(obj::Mesh& m, const V3& foot, const Pt& front, const Board& b, bool border = true) const;
    // A line of letters alone, its middle at x, baseline z: for faces that have their own colour.
    double width(const std::string& line, double cap) const;

private:
    struct Glyph { double x, y, w, advance; };
    struct Panel { double x, y, w, h, top; };
    double size_ = 0, row_ = 64, cap_ = 0.55, base_ = 0.2;
    std::map<std::string, Glyph> glyphs_;
    std::map<std::string, Panel> panels_;
    struct Token { std::string glyph, colour; };  // colour: starts a plate ("-": ends it)
    static std::vector<Token> tokens(const std::string& line);
    double advance(const Token& t, double cap) const;
    void face(obj::Mesh& m, const V3& foot, const Pt& front, double x0, double x1, double z0, double z1, double out, const std::array<double, 4>& uv) const;
    void blank(obj::Mesh& m, const V3& foot, const Pt& front, double x0, double x1, double z0, double z1, double out, const std::string& colour) const;
};

}  // namespace st::lettering
