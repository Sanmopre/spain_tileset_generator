#include "lettering.hpp"

#include <algorithm>

#include "common.hpp"

namespace st::lettering {

std::vector<Board> boards(const std::string& text) {
    std::vector<Board> out;
    if (text.empty()) return out;
    for (const json& q : json::parse(text))
        out.push_back({q.value("x", 0.0), q.value("z", 0.0), q.value("w", 1.0), q.value("h", 0.5), q.value("cap", 0.2), q.value("colour", "blue"), q.at("lines").get<std::vector<std::string>>()});
    return out;
}

Letters Letters::load(const std::filesystem::path& textures) {
    Letters l;
    const auto doc = textures / "transport" / "letters.json";
    if (textures.empty() || !std::filesystem::exists(doc)) return l;
    const json d = readJsonFile(doc);
    l.size_ = d.at("size"); l.row_ = d.at("row"); l.cap_ = d.at("cap"); l.base_ = d.at("base");
    for (const auto& [name, v] : d.at("glyphs").items()) l.glyphs_[name] = {v[0], v[1], v[2], v[3]};
    for (const auto& [name, v] : d.at("panels").items()) l.panels_[name] = {v[0], v[1], v[2], v[3], v[4]};
    return l;
}

void Letters::use(obj::LayerSpec& spec) const {
    if (size_ > 0) spec.textures[kPanel] = {"transport/letters.jpg", "", 1.0, 0.5};
}

std::vector<Letters::Token> Letters::tokens(const std::string& s) {
    std::vector<Token> out;
    bool plate = false;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '<')
            if (const size_t e = s.find('>', i); e != std::string::npos) { out.push_back({s.substr(i, e + 1 - i), ""}); i = e + 1; continue; }
        if (s[i] == '{' && !plate)
            if (const size_t e = s.find(':', i); e != std::string::npos) { out.push_back({"", s.substr(i + 1, e - i - 1)}); i = e + 1; plate = true; continue; }
        if (s[i] == '}' && plate) { out.push_back({"", "-"}); ++i; plate = false; continue; }
        const auto c = static_cast<unsigned char>(s[i]);
        const size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        out.push_back({s.substr(i, n), ""});
        i += n;
    }
    if (plate) out.push_back({"", "-"});
    return out;
}

double Letters::advance(const Token& t, double cap) const {
    if (!t.colour.empty()) return 0.32 * cap;  // the edge of a plate
    if (t.glyph == " ") return 0.42 * cap;
    if (t.glyph.size() > 1 && t.glyph[0] == '<') return 1.6 * cap;
    const auto g = glyphs_.find(t.glyph);
    return g == glyphs_.end() ? 0.42 * cap : g->second.advance * cap / (cap_ * row_);
}

double Letters::width(const std::string& line, double cap) const {
    double w = 0;
    for (const Token& t : tokens(line)) w += advance(t, cap);
    return w;
}

void Letters::face(obj::Mesh& m, const V3& foot, const Pt& front, double x0, double x1, double z0, double z1, double out, const std::array<double, 4>& uv) const {
    obj::Part& p = m.part(kPanel);
    const V3 n{front[0], front[1], 0};
    const Pt right{-front[1], front[0]};  // of who reads it
    auto put = [&](double x, double z, double u, double v) {
        return m.vert(p, {foot[0] + right[0] * x + front[0] * out, foot[1] + right[1] * x + front[1] * out, foot[2] + z}, n, {1, 1, 1}, {u, v});
    };
    const uint32_t a = put(x0, z0, uv[0], uv[3]), b = put(x1, z0, uv[2], uv[3]), c = put(x1, z1, uv[2], uv[1]), d = put(x0, z1, uv[0], uv[1]);
    p.idx.insert(p.idx.end(), {a, b, c, a, c, d});
}

void Letters::blank(obj::Mesh& m, const V3& foot, const Pt& front, double x0, double x1, double z0, double z1, double out, const std::string& colour) const {
    const auto it = panels_.contains(colour) ? panels_.find(colour) : panels_.find("blue");
    if (it == panels_.end()) return face(m, foot, front, x0, x1, z0, z1, out, {0, 0, 1, 1});
    const Panel& q = it->second;
    // (a spot in its middle: the same colour at every distance)
    const double u = (q.x + q.w / 2) / size_, v = (q.y + q.h / 2) / size_, r = 6 / size_;
    face(m, foot, front, x0, x1, z0, z1, out, {u - r, v - r, u + r, v + r});
}

void Letters::draw(obj::Mesh& m, const V3& foot, const Pt& front, const Board& b, bool border) const {
    const double x0 = b.x - b.w / 2, x1 = b.x + b.w / 2, z0 = b.z, z1 = b.z + b.h;
    const Pt right{-front[1], front[0]};
    m.box("aluminium", {foot[0] + right[0] * b.x - front[0] * 0.02, foot[1] + right[1] * b.x - front[1] * 0.02, foot[2] + z0}, right, b.w / 2, 0.018, b.h, {0.62f, 0.63f, 0.64f}, true);
    blank(m, foot, front, x0, x1, z0, z1, 0.002, b.colour);
    if (size_ <= 0) return;
    if (border) {
        const std::string ink = b.colour == "white" || b.colour == "orange" || b.colour == "yellow" ? "black" : "white";
        const double e = 0.12 * b.cap, t = 0.10 * b.cap, o = 0.007;
        for (const auto& [a, c, d, f] : {std::array{x0 + e, x1 - e, z0 + e, z0 + e + t}, {x0 + e, x1 - e, z1 - e - t, z1 - e}, {x0 + e, x0 + e + t, z0 + e + t, z1 - e - t}, {x1 - e - t, x1 - e, z0 + e + t, z1 - e - t}})
            blank(m, foot, front, a, c, d, f, o, ink);
    }
    const double pitch = (b.h - 0.7 * b.cap) / double(std::max<size_t>(b.lines.size(), 1));
    for (size_t i = 0; i < b.lines.size(); ++i) {
        const std::vector<Token> line = tokens(b.lines[i]);
        const double full = width(b.lines[i], b.cap), cap = b.cap * std::min(1.0, (b.w - 0.9 * b.cap) / std::max(full, 1e-6));
        const double middle = z1 - 0.35 * b.cap - (double(i) + 0.5) * pitch, base = middle - cap / 2, px = cap / (cap_ * row_);
        double x = b.x - width(b.lines[i], cap) / 2;
        std::string colour = b.colour;
        double start = 0;
        size_t skip = 0;
        for (size_t k = 0; k < line.size(); ++k) {
            const Token& t = line[k];
            const double step = advance(t, cap);
            if (t.colour == "-") { colour = b.colour; x += step; continue; }
            if (!t.colour.empty()) {  // the plate itself, as long as what is on it
                double w = step;
                for (skip = k + 1; skip < line.size(); ++skip) { w += advance(line[skip], cap); if (line[skip].colour == "-") break; }
                start = x;
                colour = t.colour;
                blank(m, foot, front, start, start + w, base - 0.36 * cap, base + 1.36 * cap, 0.005, "white");
                blank(m, foot, front, start + 0.07 * cap, start + w - 0.07 * cap, base - 0.29 * cap, base + 1.29 * cap, 0.007, colour);
                x += step;
                continue;
            }
            if (const auto g = glyphs_.find(t.glyph); g != glyphs_.end() && t.glyph != " ") {
                const auto p = panels_.contains(colour) ? panels_.find(colour) : panels_.find("blue");
                const double u0 = g->second.x, v0 = p->second.top + g->second.y;
                if (t.glyph[0] == '<' && t.glyph.size() > 1) {
                    const double s = 1.5 * cap, zc = base + cap / 2;
                    face(m, foot, front, x + 0.05 * cap, x + 0.05 * cap + s, zc - s / 2, zc + s / 2, 0.009, {(u0 + 2) / size_, v0 / size_, (u0 + 66) / size_, (v0 + row_) / size_});
                } else {  // the row, less what would reach into the next line
                    const double foot_ = (base_ + cap_) * row_, up = std::min(1.27 * cap / px, foot_), down = std::min(0.29 * cap / px, row_ - foot_), pad = (g->second.w - g->second.advance) / 2;
                    face(m, foot, front, x - pad * px, x + (g->second.w - pad) * px, base - down * px, base + up * px, 0.009,
                         {u0 / size_, (v0 + foot_ - up) / size_, (u0 + g->second.w) / size_, (v0 + foot_ + down) / size_});
                }
            }
            x += step;
        }
    }
}

}  // namespace st::lettering
