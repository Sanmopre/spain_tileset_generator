// The shapes of ships. The frame of a ship: y towards the bow, x to starboard, z above the water; its middle is the origin.
#include "ships.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "industry_pen.hpp"

namespace st::ships {

using namespace industry;

double Ship::part(int salt) const {
    char at[80];
    std::snprintf(at, sizeof at, "%s|%.1f|%.1f", design.c_str(), p[0], p[1]);
    return double(hashOf(at, salt) % 100003) / 100003.0;
}

namespace {

const Rgb kAnti{0.30f, 0.055f, 0.04f}, kOrange{0.75f, 0.16f, 0.01f}, kDeckRed{0.28f, 0.10f, 0.07f}, kDeckGreen{0.09f, 0.22f, 0.15f}, kDeckGrey{0.26f, 0.28f, 0.28f}, kTeak{0.38f, 0.25f, 0.13f},
    kPane{0.02f, 0.03f, 0.04f};

double mix(double a, double b, double t) { return a + (b - a) * t; }
double smooth(double t) { t = std::clamp(t, 0.0, 1.0); return t * t * (3 - 2 * t); }

struct Lines {  // of a hull
    double L, B, T, deck;       // length over all, beam, draft, main deck above the water
    double fore = 2.6;          // how much the forecastle stands above it
    double foreAt = 0.86;       // where it begins, as a share of the length
    double rake = 0.045, entrance = 0.20, run = 0.20, transom = 0.86;  // shares of the length (transom: of the beam)
    double stem = 0.10;         // entrance at the deck
    double stern(double z) const { return z >= -0.3 * T ? -L / 2 : -L / 2 + 0.09 * L * std::pow((-0.3 * T - z) / (0.7 * T), 1.2); }
    double bow(double z) const { return L / 2 - rake * L * (z >= 0 ? std::max(0.0, 1 - z / (deck + fore)) : 1.0); }
    double top(double y) const { return deck + fore * smooth(((y + L / 2) / L - foreAt + 0.02) / 0.05); }
    // half the breadth at the length y and the height z
    double half(double y, double z) const {
        const double a = stern(z), b = bow(z);
        if (y <= a - 1e-6 || y >= b) return 0;
        const double up = std::clamp(z / (deck + fore), 0.0, 1.0), down = std::clamp(-z / T, 0.0, 1.0);
        const double Le = L * mix(entrance, stem, up), Lr = L * run * mix(0.55, 1.15, down);
        double w = 1;
        if (b - y < Le) w = std::pow(std::sin(kPi / 2 * (b - y) / Le), mix(1.05, 0.72, up));
        const double tr = mix(transom, 0.05, smooth(down * 1.5));
        if (y - a < Lr) w = std::min(w, mix(tr, 1, std::sin(kPi / 2 * (y - a) / Lr)));
        const double R = std::min(0.12 * B, 0.45 * T);
        double h = B / 2 * w;
        if (z + T < R) h = std::max(0.0, h - (R - std::sqrt(std::max(0.0, R * R - std::pow(R - (z + T), 2)))) * w);
        return h;
    }
};

// Both sides from the keel to the rail, the transom, the bulwark's inner face at the bow and the decks.
void hull(Pen& p, const Lines& l, const Rgb& paint, const Rgb& deck, const Rgb& below = kAnti, double line = 0.7) {
    const int cols = std::clamp(int(l.L / 3), 26, 84);
    std::vector<double> ts;
    for (int i = 0; i <= cols; ++i) { const double t = double(i) / cols; ts.push_back(mix(t, 0.5 - 0.5 * std::cos(kPi * t), 0.7)); }
    obj::Part& m = p.m.part(kHull);
    const double R = std::min(0.12 * l.B, 0.45 * l.T);
    auto skin = [&](const std::vector<double>& levels, bool upper, const Rgb& col, double side, bool inside, double from) {
        // `upper`: levels are shares of the way from the line to the rail
        auto point = [&](double t, double f) {
            double z = upper ? line + f * (l.deck - line) : f;
            double y = mix(std::max(l.stern(z), -l.L / 2 + from * l.L), l.bow(z), t);
            if (upper) { z = line + f * (l.top(y) - line); y = mix(std::max(l.stern(z), -l.L / 2 + from * l.L), l.bow(z), t); }
            const double h = std::max(0.0, l.half(std::min(y, l.bow(z) - 1e-4), z) - (inside ? 0.25 : 0.0));
            return V3{side * h, y, z};
        };
        const uint32_t base = uint32_t(m.pos.size());
        const uint32_t w = uint32_t(ts.size());
        for (double f : levels)
            for (double t : ts) {
                const double e = 0.004;
                const V3 a = point(std::max(0.0, t - e), f), b = point(std::min(1.0, t + e), f), u = upper ? point(t, std::max(0.0, f - 0.02)) : point(t, std::max(-l.T, f - 0.1)), v = upper ? point(t, std::min(1.0, f + 0.02)) : point(t, std::min(line, f + 0.1));
                V3 n = obj::cross(sub(b, a), sub(v, u));
                if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-12) n = {side, 0, 0};
                n = unit(n);
                if (n[0] * side < 0) n = mul(n, -1);
                if (inside) n = mul(n, -1);
                const V3 q = point(t, f);
                p.m.vert(m, p.at(q), unit(p.dir(n)), col, {q[1], -q[2]});
            }
        for (uint32_t i = 0; i + 1 < levels.size(); ++i)
            for (uint32_t k = 0; k + 1 < w; ++k) {
                const uint32_t a = base + i * w + k, b = a + 1, c = a + w, d = c + 1;
                if ((side > 0) != inside) m.idx.insert(m.idx.end(), {a, b, d, a, d, c});
                else m.idx.insert(m.idx.end(), {a, d, b, a, c, d});
            }
    };
    const std::vector<double> lower{-l.T, -l.T + 0.12 * R, -l.T + 0.4 * R, -l.T + R, mix(-l.T + R, 0, 0.4), mix(-l.T + R, 0, 0.75), 0, line}, upper{0, 0.25, 0.5, 0.75, 1};
    for (double side : {1.0, -1.0}) {
        skin(lower, false, below, side, false, 0);
        skin(upper, true, paint, side, false, 0);
        skin({0.55, 1.0}, true, tint(paint, 0.8), side, true, l.foreAt);
    }
    // the bottom and the transom
    auto strip = [&](const std::string& mat, auto edge, int n, const Rgb& col) {  // edge(i) -> (port, starboard), forwards or upwards
        for (int i = 0; i < n; ++i) {
            const auto [a, b] = edge(i);
            const auto [c, d] = edge(i + 1);
            if (std::abs(b[0] - a[0]) + std::abs(d[0] - c[0]) < 1e-3) continue;
            obj::Part& q = p.m.part(mat);
            const V3 nn = unit(obj::cross(sub(b, a), sub(c, a)));
            const uint32_t k = uint32_t(q.pos.size());
            for (const V3& v : {a, b, d, c}) p.m.vert(q, p.at(v), unit(p.dir(nn)), col, {v[0], v[1] + v[2]});
            q.idx.insert(q.idx.end(), {k, k + 1, k + 2, k, k + 2, k + 3});
        }
    };
    using Edge = std::pair<V3, V3>;
    strip(kHull, [&](int i) { const double t = ts[size_t(cols - i)], y = mix(l.stern(-l.T), l.bow(-l.T), t), h = l.half(std::min(y, l.bow(-l.T) - 1e-4), -l.T); return Edge{{-h, y, -l.T}, {h, y, -l.T}}; }, cols, below);
    auto trans = [&](double z) { const double h = l.half(l.stern(z), z); return Edge{{-h, l.stern(z), z}, {h, l.stern(z), z}}; };
    strip(kHull, [&](int i) { return trans(mix(-l.T, line, i / 8.0)); }, 8, below);
    strip(kHull, [&](int i) { return trans(mix(line, l.deck, i / 3.0)); }, 3, paint);
    // the main deck, the step and the forecastle behind its bulwark
    const double y0 = -l.L / 2, y1 = y0 + l.L * (l.foreAt + 0.01), high = l.deck + std::max(0.0, l.fore - 1.1);
    strip(kHull, [&](int i) { const double y = mix(y0 + 0.01, y1, i / 40.0), h = l.half(y, l.deck) - 0.02; return Edge{{-h, y, l.deck - 0.03}, {h, y, l.deck - 0.03}}; }, 40, deck);
    if (l.fore > 0.4) {
        const double h = l.half(y1, l.deck) - 0.1;
        if (high > l.deck + 0.2) p.face(kHull, {-h, y1, l.deck - 0.05}, {h, y1, l.deck - 0.05}, {h, y1, high}, {-h, y1, high}, tint(paint, 0.9));
        strip(kHull, [&](int i) { const double y = mix(y1, l.bow(high) - 0.02, i / 24.0), q = std::max(0.0, l.half(y, high) - 0.12); return Edge{{-q, y, high}, {q, y, high}}; }, 24, deck);
    }
}
void bulb(Pen& p, const Lines& l) {
    const double r = std::min(0.13 * l.B, 0.42 * l.T), y = l.bow(-1) - 0.02 * l.L, z = -l.T + r * 1.25;
    p.revolve(kHull, {0, y, z}, {0, 1, 0}, {{0, r * 0.8}, {0.02 * l.L, r}, {0.034 * l.L, r * 0.8}, {0.041 * l.L, r * 0.45}, {0.043 * l.L, 0}}, kAnti, 16);
}

// A row of windows on a wall from a to b (counter-clockwise from above, so that they look out).
void windows(Pen& p, const V3& a, const V3& b, double pitch, double w, double h, const std::string& mat = kWindow, const Rgb& col = kPane) {
    const V3 d = sub(b, a);
    const double len = std::hypot(d[0], d[1]);
    const int n = int(len / pitch);
    if (n < 1) return;
    const V3 u = mul(d, 1 / len), out{u[1] * 0.04, -u[0] * 0.04, 0};
    for (int i = 0; i < n; ++i) {
        const V3 c = add(add(a, mul(u, len * (i + 0.5) / n)), out), s = mul(u, w / 2);
        p.face(mat, sub(c, s), add(c, s), add(add(c, s), {0, 0, h}), add(sub(c, s), {0, 0, h}), col);
    }
}
// One deck of a house: walls, roof edge and windows all around. Middle (0, cy).
void storey(Pen& p, double cy, double ly, double w, double z, double h, const Rgb& col, double pitch = 2.4, double ww = 0.9, double wh = 0.9, double sill = 1.1) {
    p.box(kPaint, 0, cy, z, w, ly, h, col, false);
    const double x = w / 2, a = cy - ly / 2, b = cy + ly / 2, s = z + sill;
    windows(p, {-x, a, s}, {x, a, s}, pitch, ww, wh); windows(p, {x, a, s}, {x, b, s}, pitch, ww, wh);
    windows(p, {x, b, s}, {-x, b, s}, pitch, ww, wh); windows(p, {-x, b, s}, {-x, a, s}, pitch, ww, wh);
}
void rim(Pen& p, double w, double a, double b, double z, const Rgb& col = kWhite) {
    p.railing({{-w / 2, a, z}, {w / 2, a, z}, {w / 2, b, z}, {-w / 2, b, z}, {-w / 2, a, z}}, col, 2.0);
}
void deckLamp(Pen& p, const V3& q) { p.box(kShipLamp, q[0], q[1], q[2], 0.3, 0.3, 0.22, {1, 1, 1}); }

void mast(Pen& far, Pen& near, double y, double z, double h, const Rgb& col) {  // with radars and aerials
    far.bar(kPaint, {0, y, z}, {0, y, z + h}, 0.5, 0.6, col, {0, 1, 0});
    far.bar(kPaint, {-2.2, y, z + h * 0.62}, {2.2, y, z + h * 0.62}, 0.2, 0.2, col);
    far.box(kPaint, 0, y + 0.9, z + h * 0.45, 1.0, 1.6, 0.12, col);
    far.bar(kPaint, {-1.9, y + 1.0, z + h * 0.45 + 0.6}, {1.9, y + 1.0, z + h * 0.45 + 0.6}, 0.22, 0.3, kWhite);
    far.bar(kPaint, {-1.3, y + 0.5, z + h + 0.3}, {1.3, y + 0.5, z + h + 0.3}, 0.18, 0.25, kWhite);
    for (double x : {-2.1, 2.1}) near.rod(kPaint, {x, y, z + h * 0.62}, {x, y, z + h + 1.2}, 0.025, kWhite, 4);
    deckLamp(far, {0, y + 0.5, z + h * 0.8});
}
void dome(Pen& p, double x, double y, double z, double r) {
    p.revolve(kPaint, {x, y, z}, {0, 0, 1}, {{0, r * 0.6}, {r * 0.6, r}, {r * 1.2, r * 0.87}, {r * 1.6, r * 0.5}, {r * 1.75, 0}}, kWhite, 14);
}
void funnel(Pen& far, Pen& near, double cy, double z, double w, double l, double h, const Rgb& band, const Rgb& body) {
    auto ring = [&](double k, double q, double back) { return std::array<V3, 4>{V3{-w / 2 * k, cy - l / 2 * k - back, q}, {w / 2 * k, cy - l / 2 * k - back, q}, {w / 2 * k, cy + l / 2 * k - back, q}, {-w / 2 * k, cy + l / 2 * k - back, q}}; };
    const double zs[] = {z, z + h * 0.55, z + h * 0.8, z + h}, ks[] = {1.0, 0.95, 0.92, 0.9};
    for (size_t i = 0; i < 3; ++i) {
        const auto a = ring(ks[i], zs[i], 0.06 * (zs[i] - z)), b = ring(ks[i + 1], zs[i + 1], 0.06 * (zs[i + 1] - z));
        for (size_t k = 0; k < 4; ++k) far.face(kPaint, a[k], a[(k + 1) % 4], b[(k + 1) % 4], b[k], i == 1 ? band : i == 2 ? kDark : body);
    }
    const auto t = ring(0.9, z + h, 0.06 * h);
    far.face(kPaint, t[0], t[1], t[2], t[3], kDark);
    for (double x : {-w * 0.2, w * 0.2}) for (double y : {-l * 0.18, l * 0.18}) far.column("steel", {x, cy + y - 0.06 * h, z + h}, {x, cy + y - 0.06 * h - 0.4, z + h + 1.4}, 0.3, 0.3, kDark, 10);
    near.ladder({w / 2 + 0.1, cy, z}, {w / 2 * 0.95 + 0.1, cy - 0.06 * h, z + h}, {0, 1, 0}, {1, 0, 0}, kWhite, false);
}
void lifeboat(Pen& p, double x, double y, double z, double L, const Rgb& col = kOrange) {  // enclosed, along the ship
    p.vessel(kPaint, {x, y - L / 2, z}, {x, y + L / 2, z}, L * 0.16, col, 12, 1.4);
    p.box(kPaint, x, y - L * 0.12, z + L * 0.08, L * 0.2, L * 0.36, L * 0.14, col);
}
void freeFall(Pen& far, double y, double z) {  // the boat on its ramp over the stern
    far.revolve(kPaint, {0, y + 4.5, z + 3.6}, unit({0, -1, -0.6}), {{0, 0.3}, {0.8, 1.1}, {5.8, 1.2}, {7.4, 0.5}, {7.7, 0}}, kOrange, 12);
    for (double x : {-1.3, 1.3}) { far.bar(kPaint, {x, y + 4.6, z + 2.5}, {x, y - 3.2, z - 2.0}, 0.25, 0.35, kWhite); far.bar(kPaint, {x, y + 4.0, z - 0.2}, {x, y + 4.0, z + 2.4}, 0.25, 0.25, kWhite, {0, 1, 0}); }
}
// Winches, bollards, the anchor and its windlass, a foremast, and the railing of the main deck.
void deckGear(Pen& far, Pen& near, const Lines& l, const Rgb& deck, bool rail) {
    const double y1 = -l.L / 2 + l.L * (l.foreAt + 0.01), high = l.deck + std::max(0.0, l.fore - 1.1), s = std::clamp(l.B / 30, 0.45, 1.3);
    auto winch = [&](Pen& p, double x, double y, double z) {
        p.wheel(kPaint, {x - 1.1 * s, y, z + 0.8 * s}, {x + 1.1 * s, y, z + 0.8 * s}, 0.55 * s, kGalvanised, 12);
        p.box(kPaint, x + 1.5 * s, y, z, 0.8 * s, 1.1 * s, 1.3 * s, kDeckGreen);
        for (double e : {-1.2, 1.2}) p.wheel(kPaint, {x + e * s - 0.06, y, z + 0.8 * s}, {x + e * s + 0.06, y, z + 0.8 * s}, 0.8 * s, kDeckGreen, 14);
    };
    const double yf = mix(y1, l.bow(high), 0.42), yb = -l.L / 2 + 0.03 * l.L;
    for (double x : {-0.17, 0.17}) { winch(near, x * l.B, yf, high); if (l.B > 14) winch(near, x * l.B * 1.3, yb, l.deck); }
    for (double e : {-1.0, 1.0}) {
        for (double f : {0.15, 0.4, 0.62}) { const double y = mix(y1, l.bow(high), f), x = e * std::max(0.6, l.half(y, high) - 1.0 * s); for (double q : {-0.4, 0.4}) near.column(kPaint, {x, y + q * s, high}, {x, y + q * s, high + 0.75 * s}, 0.2 * s, 0.24 * s, kDark, 10); }
        // the anchor in its pocket
        const double z = l.deck * 0.86, y = l.bow(z) - 0.05 * l.L, x = l.half(y, z);
        if (l.L > 60) {
            far.bar(kPaint, {e * (x + 0.12), y, z}, {e * (x + 0.02), y, z - 2.6 * s}, 0.35 * s, 0.35 * s, kDark, {0, 1, 0});
            far.bar(kPaint, {e * (x + 0.1), y - 1.3 * s, z - 1.9 * s}, {e * (x + 0.1), y + 1.3 * s, z - 1.9 * s}, 0.4 * s, 0.7 * s, kDark);
        }
        if (rail) {
            std::vector<V3> r;
            for (int i = 0; i <= 30; ++i) { const double q = mix(-l.L / 2 + 0.1, y1 - 0.015 * l.L, i / 30.0); r.push_back({e * (l.half(q, l.deck) - 0.15), q, l.deck}); }
            near.railing(r, kWhite, 2.4);
        }
    }
    if (l.L > 70) {
        const double y = mix(y1, l.bow(high), 0.2);
        far.column(kPaint, {0, y, high}, {0, y, high + 9 * s}, 0.35 * s, 0.2 * s, kWhite, 10);
        deckLamp(far, {0, y - 0.4, high + 7 * s});
    }
    (void)deck;
}
// The house with the bridge: `decks` storeys, wings to the ship's sides, windows, radar mast, lifeboats beside it.
double bridge(Pen& far, Pen& near, const Lines& l, double y0, double y1, double w, int decks, bool boats) {
    const double z0 = l.deck - 0.05, h = 2.85;
    for (int i = 0; i < decks; ++i) {
        const double cut = i ? 0.9 * std::min(i, 2) : 0;
        storey(far, (y0 + y1) / 2 + cut * 0.5, y1 - y0 - cut, w, z0 + i * h, h - 0.12, kWhite);
        far.box(kPaint, 0, (y0 + y1) / 2 + cut * 0.25, z0 + (i + 1) * h - 0.14, w + 1.3, y1 - y0 + 0.9, 0.14, tint(kWhite, 0.85));
        rim(near, w + 1.2, y0 - 0.3, y1 + 0.6, z0 + (i + 1) * h);
        if (i) near.stairs({w / 2 + 0.45, y0 + 1.0, z0 + i * h}, {w / 2 + 0.45, y0 + 4.6, z0 + (i + 1) * h}, {1, 0, 0}, 0.6, kWhite);
    }
    const double z = z0 + decks * h, b = l.B / 2 + 0.3, d = std::min(7.0, (y1 - y0) * 0.65);
    storey(far, y1 - d / 2, d, w * 0.9, z, 2.9, kWhite, 1.5, 1.25, 1.15, 1.2);
    far.box(kPaint, 0, y1 - 1.7, z - 0.16, 2 * b, 3.2, 0.2, kWhite);                                 // the wings
    for (double e : {-1.0, 1.0}) {
        far.box(kPaint, e * (w * 0.45 + b) / 2, y1 - 0.15, z, b - w * 0.45, 0.1, 1.15, kWhite);
        far.box(kPaint, e * (b - 0.05), y1 - 1.7, z, 0.1, 3.2, 1.15, kWhite);
        far.bar(kPaint, {e * w / 2, y1 - 1.7, z - 2.4}, {e * (b - 0.5), y1 - 1.7, z - 0.2}, 0.3, 0.3, kWhite);
        far.box(kPaint, e * (b - 0.9), y1 - 1.0, z + 1.15, 0.9, 0.7, 0.35, kWhite);
        for (double q : {0.35, 0.7}) deckLamp(far, {e * w * 0.46, mix(y0, y1, q), z - 0.6});
        deckLamp(far, {e * w * 0.4, y1 + 0.25, z + 2.6});
        if (boats) { lifeboat(far, e * (w / 2 + 1.6), (y0 + y1) / 2, z0 + 2 * h + 1.6, 7.5); for (double q : {-3.0, 3.0}) far.bar(kPaint, {e * (w / 2 + 0.2), (y0 + y1) / 2 + q, z0 + 2 * h}, {e * (w / 2 + 2.4), (y0 + y1) / 2 + q, z0 + 2 * h + 4.2}, 0.25, 0.3, kWhite); }
    }
    const double top = z + 2.9;
    far.box(kPaint, 0, y1 - d / 2, top - 0.1, w * 0.95, d + 0.8, 0.15, tint(kWhite, 0.85));
    rim(near, w * 0.92, y1 - d, y1, top);
    mast(far, near, y1 - d * 0.6, top, 7.5, kWhite);
    dome(far, w * 0.3, y1 - d * 0.7, top, 0.7); dome(far, -w * 0.32, y1 - d * 0.5, top, 0.45);
    return top;
}
// Ropes from bow and stern to the quay, fenders between, a gangway.
void moor(Pen& far, Pen& near, const Lines& l, const Ship& s, double gangway) {
    if (s.side == 0) return;
    const double high = l.deck + std::max(0.0, l.fore - 1.1) + 0.4, edge = l.B / 2 + s.gap, q = s.quay + 0.5, k = std::clamp(l.L / 150, 0.25, 1.5);
    auto rope = [&](double y, double z, double to, double in) {
        const double x = l.half(y, z);
        std::vector<V3> line;
        for (int i = 0; i <= 8; ++i) { const double t = i / 8.0; line.push_back({s.side * mix(x, edge + in, t), mix(y, to, t), mix(z, q, t) - 1.6 * k * t * (1 - t) * 2}); }
        far.tube("rubber", line, 0.045 + 0.03 * k, {0.45f, 0.42f, 0.33f}, 4);
    };
    const double b = l.bow(high) - 0.03 * l.L, a = -l.L / 2 + 0.02 * l.L;
    for (double e : {0.0, 1.3}) { rope(b - e, high, b + (13 + 4 * e) * k, 1.2); rope(a + e, l.deck + 0.4, a - (13 + 4 * e) * k, 1.2); }
    rope(b - 0.07 * l.L, high, b - 0.07 * l.L - 26 * k, 0.8);
    rope(a + 0.06 * l.L, l.deck + 0.4, a + 0.06 * l.L + 26 * k, 0.8);
    if (gangway > -1e8 && l.L > 50) {
        const double z = std::max(l.deck, s.quay + 0.3), run = std::max(4.0, 1.7 * std::abs(l.deck - s.quay));
        near.stairs({s.side * (edge + 1.0), gangway - run, s.quay + 0.1}, {s.side * (edge + 1.0), gangway, z}, {1, 0, 0}, 0.8, kGalvanised);
        near.box("aluminium", s.side * (edge + 1.0 + l.B / 2 - 0.4) / 2, gangway + 0.6, z - 0.06, edge + 1.8 - l.B / 2, 1.1, 0.06, kGalvanised);
    }
}

// A deck crane on its pedestal, the jib laid down along the ship.
void deckCrane(Pen& far, Pen& near, double x, double y, double z, double h, double reach, double way, const Rgb& col, bool grab) {
    far.column(kPaint, {x, y, z}, {x, y, z + h}, 1.25, 1.1, col, 18);
    far.box(kPaint, x, y, z + h, 3.0, 3.8, 3.4, col);
    far.box("glass", x, y + way * 1.95, z + h + 1.6, 1.6, 0.1, 1.2, kGlass);
    far.lattice({x, y + way * 1.6, z + h + 0.7}, {x, y + way * (1.6 + reach), z + h + 2.4}, 1.7, 1.3, 0.5, 0.2, col, {0, 0, 1}, 1.4);
    far.bar(kPaint, {x, y - way * 0.6, z + h + 3.4}, {x, y - way * 0.6, z + h + 7.0}, 0.8, 0.8, col, {0, 1, 0});
    for (double e : {-0.35, 0.35}) far.rod("steel", {x + e, y - way * 0.6, z + h + 6.8}, {x + e, y + way * (1.2 + reach), z + h + 2.6}, 0.05, kRope, 3);
    near.ladder({x + 1.35, y, z}, {x + 1.2, y, z + h}, {0, 1, 0}, {1, 0, 0}, col, true);
    if (grab) far.box(kPaint, x, y + way * (reach * 0.9), z + h - 1.3, 2.4, 2.0, 1.8, kDark);
    for (double e : {-1.0, 1.0}) deckLamp(far, {x + e, y + way * 2.0, z + h + 0.1});
}

Rgb hullPaint(const Ship& s) {
    static const Rgb kSet[] = {{0.04f, 0.07f, 0.16f}, {0.035f, 0.035f, 0.04f}, {0.03f, 0.16f, 0.32f}, {0.30f, 0.05f, 0.04f}, {0.05f, 0.17f, 0.12f}, {0.10f, 0.12f, 0.14f}, {0.32f, 0.34f, 0.35f}, {0.04f, 0.24f, 0.36f}};
    return kSet[int(s.part(1) * 7.999)];
}
Rgb bandPaint(const Ship& s) {
    static const Rgb kSet[] = {{0.55f, 0.05f, 0.03f}, {0.03f, 0.13f, 0.40f}, {0.75f, 0.45f, 0.03f}, {0.05f, 0.28f, 0.16f}, {0.75f, 0.75f, 0.73f}};
    return kSet[int(s.part(2) * 4.999)];
}

Lines linesOf(const Ship& s) {
    const Size z = sizeOf(s);
    Lines l{s.length, s.beam, z.draft, z.deck};
    const std::string& d = s.design;
    if (d == "container") { l.fore = 3.6; l.entrance = 0.27; l.stem = 0.13; l.rake = 0.05; l.run = 0.25; }
    else if (d == "tanker" || d == "gas" || d == "bulk") { l.entrance = 0.13; l.stem = 0.09; l.rake = 0.022; l.fore = std::clamp(s.length * 0.014, 1.4, 3.0); l.foreAt = 0.925; l.run = 0.19; }
    else if (d == "cargo") { l.entrance = 0.16; l.stem = 0.11; l.rake = 0.045; l.fore = 2.8; l.foreAt = 0.89; }
    else if (d == "ferry" || d == "cruise") { l.entrance = 0.28; l.stem = 0.17; l.rake = 0.06; l.fore = d == "ferry" ? 2.6 : 3.4; l.foreAt = 0.80; l.transom = 0.95; }
    else if (d == "car_carrier") { l.entrance = 0.20; l.stem = 0.09; l.rake = 0.035; l.fore = 0; l.transom = 0.95; }
    else if (d == "tug") { l.entrance = 0.42; l.stem = 0.33; l.rake = 0.05; l.fore = 1.7; l.foreAt = 0.60; l.transom = 0.82; l.run = 0.3; }
    else if (d == "trawler") { l.entrance = 0.42; l.stem = 0.28; l.rake = 0.09; l.fore = 1.9; l.foreAt = 0.66; l.transom = 0.85; }
    return l;
}

// --- the kinds -------------------------------------------------------------------------------------------------------------------------
void containerShip(Pen far, Pen near, const Ship& s) {
    const Lines l = linesOf(s);
    const Rgb paint = hullPaint(s);
    hull(far, l, paint, kDeckRed);
    bulb(far, l);
    deckGear(far, near, l, kDeckRed, true);
    const bool twin = s.length > 290;      // the bridge stands forward, the funnel aft
    const double bay = 14.6, a = -s.length / 2, first = a + 0.06 * s.length, last = a + 0.885 * s.length;
    const double depth = s.length < 180 ? 12 : 14, hy = twin ? a + 0.64 * s.length : a + (s.length < 180 ? 0.055 : 0.22) * s.length, fy = twin ? a + 0.25 * s.length : hy - 4.5;
    const double base = l.deck + 2.2;
    const int most = std::max(1, int(s.tiers));
    const int decks = std::max(3, int(std::ceil((base + most * 2.6 + 1.5 - l.deck) / 2.85)));
    const double w = std::min(s.beam - 2.0, 34.0);
    bridge(far, near, l, hy, hy + depth, w, decks, true);
    if (twin) far.box(kPaint, 0, fy + 5, l.deck, s.beam * 0.5, 11, 12, kWhite);
    funnel(far, near, twin ? fy + 5 : hy - 4.0, twin ? l.deck + 12 : l.deck, std::min(9.0, s.beam * 0.3), twin ? 9.0 : 6.5, twin ? std::max(10.0, most * 2.6 - 4) : decks * 2.85 + 1.5, bandPaint(s), paint);
    // hatches, lashing bridges and the boxes on them
    const int across = std::max(3, int((s.beam - 0.6) / 2.52));
    const double yaw = std::atan2(far.y[1], far.y[0]);
    int nr = 0;
    for (double y = first + bay / 2; y + bay / 2 < last; y += bay, ++nr) {
        const auto hit = [&](double p, double q) { return y + bay / 2 > p - 0.8 && y - bay / 2 < q + 0.8; };
        if (hit(twin ? hy : hy - 8, hy + depth) || (twin && hit(fy - 0.5, fy + 10.5))) continue;
        const double half = std::min(l.half(y + bay / 2, l.deck), l.half(y - bay / 2, l.deck)) - 0.25;
        int n = std::min(across, int(2 * half / 2.52));
        if (n < 3) continue;
        far.box(kPaint, 0, y, l.deck, n * 2.52 - 1.6, 12.9, 1.6, kDeckRed);
        far.box(kPaint, 0, y, l.deck + 1.6, n * 2.52, 12.6, 0.6, tint(kDeckGrey, 1.2));
        for (double e : {-1.0, 1.0}) far.box(kPaint, e * (n * 1.26 - 0.4), y, l.deck, 0.4, 12.0, 1.7, kDeckRed);
        if (s.length > 200) {  // the frame between two bays, a tier or two high
            const double g = y + bay / 2;
            for (int k = 0; k <= n; k += 2) far.bar(kPaint, {(k - n / 2.0) * 2.52, g, l.deck}, {(k - n / 2.0) * 2.52, g, base + 5.0}, 0.3, 0.5, kDeckGrey, {0, 1, 0});
            for (double z : {base + 2.4, base + 5.0}) { far.box(kPaint, 0, g, z, n * 2.52, 0.9, 0.12, kDeckGrey); near.railing({{-n * 1.26, g, z + 0.1}, {n * 1.26, g, z + 0.1}}, kYellow, 2.5); }
        }
        // lower towards the bow, so that the bridge sees the water; some bays are being worked
        const double fwd = std::clamp((last - y) / (0.30 * s.length), 0.0, 1.0);
        const double full = s.part(200 + nr) < 0.12 ? 0.0 : s.part(200 + nr) < 0.3 ? 0.55 : 1.0;
        const int limit = std::clamp(int(std::lround(most * (0.55 + 0.45 * fwd) * full)), 0, most);
        std::vector<int> high;
        for (int k = 0; k < n; ++k) {
            const uint32_t q = hashOf(s.group, nr * 131 + k * 7 + int(s.p[0]));
            high.push_back(std::max(0, limit - int(q % 10 < 6 ? 0 : q % 10 < 9 ? 1 : 2)));
        }
        for (int k = 0; k < n; ++k)
            for (int z = 0; z < high[size_t(k)]; ++z) {
                const uint32_t q = hashOf(s.group, nr * 977 + k * 61 + z * 7 + int(s.p[1]));
                const int own = int(hashOf(s.group, 5 + nr / 3) % 9), model = q % 10 < 5 ? own : int((q >> 8) % 9);
                const double h = (yaw + ((q & 16) ? kPi : 0)) / 2;
                const V3 at = far.at((k + 0.5 - n / 2.0) * 2.52, y, base + z * 2.6);
                const obj::Placed box{at, {0, 0, std::sin(h), std::cos(h)}, {1, 1, 1}, far.m.feature};
                far.m.placed[model].push_back(box);
                if (k == 0 || k == n - 1 || z == high[size_t(k)] - 1 || high[size_t(k - 1)] <= z || high[size_t(k + 1)] <= z) {
                    near.m.placed[industry::containerLettering(model)].push_back(box);
                    near.fine().m.placed[model + 18].push_back(box);
                }
            }
    }
    moor(far, near, l, s, hy + depth / 2);
}

void tanker(Pen far, Pen near, const Ship& s, bool gas) {
    const Lines l = linesOf(s);
    const Rgb deck = gas ? kDeckGreen : s.part(4) < 0.65 ? kDeckRed : kDeckGreen, paint = s.part(5) < 0.6 ? Rgb{0.035f, 0.035f, 0.04f} : hullPaint(s);
    hull(far, l, paint, deck);
    bulb(far, l);
    deckGear(far, near, l, deck, true);
    const double k = std::clamp(s.length / 180, 0.4, 1.7), a = -s.length / 2, hy = a + 0.085 * s.length, depth = std::clamp(0.075 * s.length, 7.0, 16.0);
    const int decks = std::clamp(int(s.length / 38), 2, 6);
    bridge(far, near, l, hy, hy + depth, s.beam * 0.62, decks, s.length > 90);
    funnel(far, near, hy - 0.022 * s.length, l.deck, 3.0 + 2.5 * k, 3.0 + 2.5 * k, decks * 2.85 + 2.5, bandPaint(s), kWhite);
    if (s.length > 80) freeFall(far, a + 2.5, l.deck + 2.6);
    const double y0 = hy + depth + 3, y1 = a + 0.915 * s.length, mid = (y0 + y1) / 2, z = l.deck;
    if (gas) {  // the domes of its tanks and the house of its compressors
        const int n = s.length > 150 ? 4 : 3;
        for (int i = 0; i < n; ++i) {
            const double y = mix(y0, y1, (i + 0.5) / n);
            far.box(kPaint, 0, y, z, s.beam * 0.74, (y1 - y0) / n - 2.5, 1.7 * k, deck);
            far.revolve(kPaint, {0, y + 2 * k, z}, {0, 0, 1}, {{0, 2.3 * k}, {3.2 * k, 2.3 * k}, {3.9 * k, 1.8 * k}, {4.2 * k, 0}}, kWhite, 20);
            for (double e : {-1.0, 1.0}) far.tube(kClad, {{e * k, y + 2 * k, z + 4 * k}, {e * k, y + 2 * k, z + 4.9 * k}, {e * 2.6 * k, y + 2 * k, z + 4.9 * k}}, 0.18, {0.75f, 0.75f, 0.73f}, 8);
        }
        far.box(kPaint, s.beam * 0.2, mix(y0, y1, 0.38), z + 1.7 * k, 7 * k, 9 * k, 4.2, kWhite);
        far.vessel(kPaint, {-s.beam * 0.22, mid + 3, z + 4.2 * k}, {-s.beam * 0.22, mid + 14 * k, z + 4.2 * k}, 1.5 * k, kWhite, 18);
    }
    // the pipes along the middle, the catwalk over them, and the manifold amidships with its crane
    const double up = gas ? 5.3 * k : 1.5;
    const int pipes = gas ? 4 : 5;
    for (int i = 0; i < pipes; ++i) far.tube(kPaint, {{(i - pipes / 2.0) * 0.8 * k, y0, z + up - 0.5}, {(i - pipes / 2.0) * 0.8 * k, y1 - 2, z + up - 0.5}}, 0.2 * k + 0.05, i % 2 ? tint(deck, 1.5) : Rgb{0.55f, 0.55f, 0.53f}, 8);
    for (double y = y0 + 2; y < y1 - 2; y += 7) {
        far.box(kPaint, 0, y, z, pipes * 0.9 * k + 1.8, 0.3, up - 0.75, tint(deck, 0.8));
        near.box("steel", 1.35 * k * pipes / 4 + 1.4, y + 3.5, z + up + 0.3, 1.1, 7, 0.06, kGalvanised);
    }
    near.railing({{1.35 * k * pipes / 4 + 0.9, y0, z + up + 0.36}, {1.35 * k * pipes / 4 + 0.9, y1 - 3, z + up + 0.36}}, kYellow, 2.4);
    near.railing({{1.35 * k * pipes / 4 + 1.9, y0, z + up + 0.36}, {1.35 * k * pipes / 4 + 1.9, y1 - 3, z + up + 0.36}}, kYellow, 2.4);
    for (int i = 0; i < 6; ++i) {
        const double y = mid + (i - 2.5) * 1.9 * k;
        far.tube(kPaint, {{-s.beam / 2 + 2.6 * k, y, z + 1.6}, {s.beam / 2 - 2.6 * k, y, z + 1.6}}, 0.22 * k + 0.04, i % 3 ? tint(deck, 1.4) : kGalvanised, 8);
        for (double e : {-1.0, 1.0}) near.wheel(kPaint, {e * (s.beam / 2 - 2.6 * k), y, z + 1.6}, {e * (s.beam / 2 - 2.35 * k), y, z + 1.6}, 0.42 * k + 0.05, kDark, 14);
    }
    for (double e : {-1.0, 1.0}) far.box(kPaint, e * (s.beam / 2 - 2.6 * k), mid, z, 2.6 * k, 12.5 * k, 0.6, tint(deck, 0.8));
    if (!gas || s.length < 130) deckCrane(far, near, s.beam * 0.2, mid - 8.5 * k, z, 5 + 4 * k, 13 * k, 1, kWhite, false);
    // hatches, vents and the frames of the tanks
    const int tanks = std::clamp(int((y1 - y0) / (13 * k + 6)), 3, 9);
    if (!gas) for (int i = 0; i < tanks; ++i) {
        const double y = mix(y0, y1, (i + 0.5) / tanks);
        far.box(kPaint, 0, mix(y0, y1, double(i + 1) / tanks) - 0.4, z, s.beam * 0.86, 0.35, 0.55, tint(deck, 0.85));
        for (double e : {-1.0, 1.0}) {
            far.column(kPaint, {e * s.beam * 0.27, y, z}, {e * s.beam * 0.27, y, z + 1.1}, 0.75 * k, 0.75 * k, tint(deck, 1.3), 14);
            far.column(kPaint, {e * s.beam * 0.16, y + 3 * k, z}, {e * s.beam * 0.16, y + 3 * k, z + 2.6}, 0.14, 0.14, kWhite, 8);
            near.column(kPaint, {e * s.beam * 0.36, y - 3 * k, z}, {e * s.beam * 0.36, y - 3 * k, z + 0.8}, 0.3, 0.42, tint(deck, 1.3), 10);
            near.wheel(kPaint, {e * s.beam * 0.27, y, z + 1.1}, {e * s.beam * 0.27, y, z + 1.16}, 0.85 * k, kGalvanised, 14);
        }
    }
    for (double f : {0.25, 0.75}) { const double y = mix(y0, y1, f); far.column(kPaint, {-2.2 * k - 1, y, z}, {-2.2 * k - 1, y, z + 9 * k}, 0.25, 0.16, kWhite, 8); deckLamp(far, {-2.2 * k - 1, y, z + 9 * k}); }
    moor(far, near, l, s, y0 + 3);
}

void bulker(Pen far, Pen near, const Ship& s) {
    const Lines l = linesOf(s);
    const Rgb paint = hullPaint(s), deck = s.part(4) < 0.6 ? kDeckRed : kDeckGreen;
    hull(far, l, paint, deck);
    bulb(far, l);
    deckGear(far, near, l, deck, true);
    const double a = -s.length / 2, hy = a + 0.07 * s.length, depth = std::clamp(0.065 * s.length, 8.0, 15.0), y0 = hy + depth + 2, y1 = a + 0.915 * s.length;
    bridge(far, near, l, hy, hy + depth, s.beam * 0.62, 5, true);
    funnel(far, near, hy - 3.2, l.deck, 5.5, 5.0, 5 * 2.85 + 2, bandPaint(s), kWhite);
    freeFall(far, a + 2.5, l.deck + 2.6);
    const int holds = s.length > 215 ? 7 : 5;
    const double pitch = (y1 - y0) / holds, len = pitch * 0.66, wide = s.beam * 0.5;
    const bool gear = s.length < 205;
    for (int i = 0; i < holds; ++i) {
        const double y = y0 + pitch * (i + 0.45);
        far.box(kPaint, 0, y, l.deck, wide, len, 1.7, tint(deck, 0.9));
        const bool open = s.side != 0 && s.part(60 + i) < 0.4;
        if (open) {  // the covers are rolled to the sides; one looks into the hold
            far.box(kPaint, 0, y, l.deck + 1.71, wide - 0.9, len - 0.9, 0.02, {0.10f, 0.08f, 0.06f}, false);
            for (double e : {-1.0, 1.0}) far.box(kPaint, e * (wide * 0.75), y, l.deck + 1.75, wide / 2 - 0.2, len + 0.6, 0.9, tint(deck, 1.25));
        } else {
            for (double e : {-1.0, 1.0}) far.box(kPaint, e * wide / 4, y, l.deck + 1.7, wide / 2 - 0.05, len + 0.6, 0.9, tint(deck, 1.25));
        }
        for (int k = 0; k < 5; ++k) near.box(kPaint, 0, y + (k - 2) * len / 5, l.deck + 2.6, open ? 0.01 : wide - 0.6, 0.25, 0.12, tint(deck, 1.1));
        if (i + 1 < holds) {
            const double g = y0 + pitch * (i + 0.95);
            far.box(kPaint, 0, g, l.deck, s.beam * 0.3, pitch * 0.2, 3.0, tint(kWhite, 0.9));
            if (gear) deckCrane(far, near, 0, g, l.deck + 2.9, 8.5, std::min(pitch * 0.85, 24.0), i % 2 ? -1 : 1, kYellow, true);
        }
    }
    moor(far, near, l, s, y0 + 1);
}

void cargoShip(Pen far, Pen near, const Ship& s) {  // a coaster: one long hold, the house at the stern
    const Lines l = linesOf(s);
    const Rgb paint = hullPaint(s);
    hull(far, l, paint, kDeckGreen);
    deckGear(far, near, l, kDeckGreen, true);
    const double a = -s.length / 2, hy = a + 0.05 * s.length, depth = std::clamp(0.12 * s.length, 7.0, 13.0), y0 = hy + depth + 2, y1 = a + 0.875 * s.length, w = s.beam * 0.76;
    bridge(far, near, l, hy, hy + depth, s.beam * 0.72, 4, true);
    funnel(far, near, hy + 1.0, l.deck + 4 * 2.85, 3.0, 3.0, 4.5, bandPaint(s), kWhite);
    far.box(kPaint, 0, (y0 + y1) / 2, l.deck, w, y1 - y0, 2.4, tint(paint, 1.1));
    const int n = std::max(3, int((y1 - y0) / 7));
    for (int i = 0; i < n; ++i) far.box(kPaint, 0, mix(y0, y1, (i + 0.5) / n), l.deck + 2.4, w + 0.3, (y1 - y0) / n - 0.12, 0.55, {0.32f, 0.36f, 0.34f});
    if (s.length > 95) for (double f : {0.28, 0.74}) deckCrane(far, near, -s.beam / 2 + 1.7, mix(y0, y1, f), l.deck, 11, 21, f < 0.5 ? 1 : -1, kYellow, false);
    moor(far, near, l, s, y0 + 1);
}

// Ferries and cruise ships: storeys of windows and balconies along the whole length.
void passengers(Pen far, Pen near, const Ship& s, bool cruise) {
    const Lines l = linesOf(s);
    const Rgb paint = s.part(1) < 0.55 || cruise ? kWhite : s.part(1) < 0.8 ? Rgb{0.03f, 0.10f, 0.30f} : Rgb{0.45f, 0.05f, 0.04f}, band = bandPaint(s);
    hull(far, l, paint, cruise ? kTeak : kDeckGreen, kAnti, 0.8);
    bulb(far, l);
    deckGear(far, near, l, kDeckGreen, false);
    const double a = -s.length / 2, w = s.beam - 0.5, h = 2.9;
    const int decks = cruise ? std::clamp(int(s.length / 28), 6, 11) : std::clamp(int(s.length / 38), 3, 5);
    double z = l.deck - 0.03;
    double y0 = a + 0.02 * s.length, y1 = a + (l.foreAt - 0.01) * s.length;
    for (double e : {-1.0, 1.0}) {  // two rows of portholes in the hull and a stripe of the line's colour
        const double q = a + 0.12 * s.length, r = a + 0.70 * s.length;
        for (double f : {0.45, 0.75}) {
            const V3 u{e * s.beam / 2, e > 0 ? q : r, l.deck * f}, v{e * s.beam / 2, e > 0 ? r : q, l.deck * f};
            windows(far, u, v, 3.2, 0.6, 0.6);
        }
        far.box(kPaint, e * (s.beam / 2 + 0.01), (q + r) / 2, l.deck * 0.9, 0.06, r - q, 0.5, band, true);
    }
    for (int i = 0; i < decks; ++i, z += h) {
        const bool cabins = cruise && i >= 2 && i < decks - 1;
        storey(far, (y0 + y1) / 2, y1 - y0, cabins ? w - 3 : i == 1 ? w - (cruise ? 5.0 : 0.0) : w, z, h - 0.1, kWhite, cabins ? 3.0 : 2.6, cabins ? 2.0 : i % 2 ? 1.9 : 1.2, cabins ? 1.9 : 1.1, cabins ? 0.4 : 1.0);
        if (cabins) {  // balconies: floors, partitions, glass fronts
            for (double e : {-1.0, 1.0}) {
                far.box(kPaint, e * (w / 2 - 0.75), (y0 + y1) / 2, z - 0.12, 1.5, y1 - y0, 0.16, kWhite);
                far.box("glass", e * (w / 2 - 0.05), (y0 + y1) / 2, z + 0.05, 0.05, y1 - y0, 1.0, {0.10f, 0.16f, 0.18f});
                for (double y = y0; y <= y1; y += 3.0) near.box(kPaint, e * (w / 2 - 0.75), y, z, 1.4, 0.08, h - 0.15, kWhite);
            }
        }
        if (cruise && i == 1) {
            for (double e : {-1.0, 1.0}) for (double y = y0 + 12; y < y1 - 14; y += 13) { lifeboat(far, e * (w / 2 - 1.6), y, z + 1.35, 10.5); far.bar(kPaint, {e * (w / 2 - 2.4), y - 5.2, z + 2.7}, {e * (w / 2 - 0.4), y - 5.2, z + 2.7}, 0.3, 0.3, kWhite); }
            far.box(kPaint, 0, (y0 + y1) / 2, z + h - 0.12, w, y1 - y0, 0.14, kWhite);
        }
        for (double e : {-1.0, 1.0}) for (double y = y0 + 6; y < y1; y += cruise ? 24 : 18) if (i % 2 == 0) deckLamp(far, {e * (w / 2 + 0.05), y, z + h - 0.45});
        y1 -= i ? (cruise ? 1.6 : 3.2) : 0.5;
        if (i) y0 += cruise ? 2.4 : 1.2;
    }
    // the bridge over the front, wings to both sides
    const double yb = y1 + 2.0;
    storey(far, yb - 4, 8, w - 1.5, z, 2.8, kWhite, 1.7, 1.45, 1.15, 1.1);
    far.box(kPaint, 0, yb - 3, z - 0.1, s.beam + 3.0, 2.6, 0.2, kWhite);
    for (double e : {-1.0, 1.0}) { far.box(kPaint, e * (s.beam / 2 + 0.6), yb - 3, z, 1.8, 2.6, 2.4, kWhite); far.box("glass", e * (s.beam / 2 + 0.6), yb - 3, z + 1.1, 1.86, 2.66, 0.9, kPane); }
    rim(near, w, y0, yb - 8, z);
    mast(far, near, yb - 5, z + 2.8, cruise ? 11 : 9, kWhite);
    dome(far, 4, yb - 9, z, 1.3); dome(far, -4, yb - 9, z, 1.3);
    const double fy = mix(y0, yb, cruise ? 0.22 : 0.3);
    if (cruise) {
        far.box("water", 0, mix(y0, yb, 0.55), z + 0.02, 8, 16, 0.25, {0.03f, 0.25f, 0.34f});
        far.box(kPaint, 0, mix(y0, yb, 0.55), z - 0.02, 12, 22, 0.1, kTeak);
        funnel(far, near, fy, z, 9, 14, 13, band, kWhite);
        for (int i = 0; i < 40; ++i) { const double e = i % 2 ? 1 : -1; near.box("plastic", e * (7.5 + 1.1 * (i % 6 / 2)), mix(y0, yb, 0.55) - 10 + (i / 6) * 3.2, z, 0.65, 1.9, 0.35, {0.05f, 0.25f, 0.45f}); }
        far.box("glass", 0, mix(y0, yb, 0.78), z, w * 0.7, 12, 3.0, {0.05f, 0.10f, 0.12f});
    } else {
        for (double e : {-1.0, 1.0}) { Pen f = far, g = near; f.o = far.at(e * w * 0.33, 0, 0); g.o = near.at(e * w * 0.33, 0, 0); funnel(f, g, fy, z, 3.4, 7.5, 8.5, band, kWhite); }
        for (double e : {-1.0, 1.0}) for (double y = y0 + 16; y < yb - 34; y += 15) lifeboat(far, e * (w / 2 - 2.0), y, z + 1.7, 9.0);
        // the door at the stern: down on the quay when the ship lies with its stern to it, else up
        far.face(kPaint, {-w * 0.33, a - 0.05, 1.8}, {w * 0.33, a - 0.05, 1.8}, {w * 0.33, a - 0.05, l.deck - 0.8}, {-w * 0.33, a - 0.05, l.deck - 0.8}, tint(paint, 0.7));
        for (double x : {-w * 0.33, w * 0.33}) far.box(kPaint, x, a - 0.1, 1.6, 0.4, 0.25, l.deck - 2.2, kDark);
    }
    moor(far, near, l, s, y0 + 14);
}

void carCarrier(Pen far, Pen near, const Ship& s) {
    const Lines l = linesOf(s);
    const Rgb paint = s.part(1) < 0.4 ? kWhite : hullPaint(s);
    hull(far, l, paint, tint(kWhite, 0.8));
    bulb(far, l);
    const double a = -s.length / 2, z = l.deck, yb = a + 0.86 * s.length;
    rim(near, s.beam - 2, a + 1, yb - 14, z);
    storey(far, yb - 7, 14, s.beam * 0.8, z, 2.9, kWhite);
    storey(far, yb - 4, 7, s.beam * 0.9, z + 2.9, 2.8, kWhite, 1.6, 1.35, 1.1, 1.1);
    far.box(kPaint, 0, yb - 2.5, z + 2.8, s.beam + 1.0, 2.6, 0.2, kWhite);
    mast(far, near, yb - 5, z + 5.7, 8, kWhite);
    funnel(far, near, a + 0.16 * s.length, z, 6, 9, 8, bandPaint(s), paint);
    for (double e : {-1.0, 1.0}) { lifeboat(far, e * (s.beam / 2 - 2.2), yb - 24, z + 1.7, 8.5); for (double f : {0.2, 0.35, 0.5, 0.65}) far.box(kPaint, e * s.beam * 0.36, a + f * s.length, z, 2.2, 3.4, 2.2, tint(kWhite, 0.9)); }
    for (double e : {-1.0, 1.0}) for (double f : {0.15, 0.4, 0.65}) deckLamp(far, {e * (s.beam / 2 - 0.5), a + f * s.length, z + 1.6});
    // the quarter ramp at the stern, folded, and rows of vents
    far.box(kPaint, s.beam * 0.18, a - 0.5, 2.5, s.beam * 0.42, 1.0, z - 5, tint(paint, 0.75));
    for (double e : {-1.0, 1.0}) for (double y = a + 0.12 * s.length; y < a + 0.75 * s.length; y += 9) near.box(kPaint, e * (s.beam / 2 + 0.01), y, z - 1.6, 0.06, 5, 0.7, kDark);
    for (double e : {-1.0, 1.0}) far.box(kPaint, e * (s.beam / 2 + 0.02), a + 0.42 * s.length, l.deck * 0.62, 0.06, 0.45 * s.length, 1.2, bandPaint(s));
    moor(far, near, l, s, a + 0.2 * s.length);
}

void fastFerry(Pen far, Pen near, const Ship& s) {  // a catamaran
    const double a = -s.length / 2, B = s.beam, hw = B * 0.2, z = 4.6;
    const Rgb paint = s.part(1) < 0.6 ? kWhite : Rgb{0.03f, 0.10f, 0.30f}, band = bandPaint(s);
    for (double e : {-1.0, 1.0}) {
        Pen h = far;
        h.o = far.at(e * (B / 2 - hw / 2), 0, 0);
        Lines l{s.length, hw, 3.2, z, 0.0, 0.8, 0.10, 0.45, 0.10, 0.95, 0.30};
        hull(h, l, paint, kDeckGrey, {0.03f, 0.06f, 0.14f}, 0.5);
    }
    const double y0 = a + 1.5, y1 = a + 0.84 * s.length;
    far.box(kPaint, 0, (y0 + y1) / 2, z - 1.0, B - 0.4, y1 - y0, 4.6, paint);
    // the front falls away between the bows
    const double w = B / 2 - 0.2;
    far.face(kPaint, {w, y1, z - 1}, {w * 0.7, a + 0.95 * s.length, z + 0.4}, {w * 0.7, a + 0.95 * s.length, z + 1.2}, {w, y1, z + 3.6}, paint);
    far.face(kPaint, {-w * 0.7, a + 0.95 * s.length, z + 0.4}, {-w, y1, z - 1}, {-w, y1, z + 3.6}, {-w * 0.7, a + 0.95 * s.length, z + 1.2}, paint);
    far.face(kPaint, {w * 0.7, a + 0.95 * s.length, z + 0.4}, {-w * 0.7, a + 0.95 * s.length, z + 0.4}, {-w * 0.7, a + 0.95 * s.length, z + 1.2}, {w * 0.7, a + 0.95 * s.length, z + 1.2}, paint);
    far.face(kPaint, {-w, y1, z + 3.6}, {w, y1, z + 3.6}, {w * 0.7, a + 0.95 * s.length, z + 1.2}, {-w * 0.7, a + 0.95 * s.length, z + 1.2}, paint);
    far.face(kPaint, {w, y1, z - 1}, {-w, y1, z - 1}, {-w * 0.7, a + 0.95 * s.length, z + 0.4}, {w * 0.7, a + 0.95 * s.length, z + 0.4}, tint(paint, 0.7));
    storey(far, a + 0.46 * s.length, 0.62 * s.length, B - 2.4, z + 3.6, 2.8, kWhite, 2.2, 1.9, 1.3, 0.9);
    storey(far, a + 0.66 * s.length, 9, B * 0.5, z + 6.4, 2.7, kWhite, 1.5, 1.3, 1.1, 1.0);
    for (double e : {-1.0, 1.0}) {
        far.box(kPaint, e * (B / 2 - 0.17), a + 0.4 * s.length, z + 1.4, 0.1, 0.7 * s.length, 0.9, band);
        far.box(kPaint, e * B * 0.36, a + 0.12 * s.length, z + 3.6, 2.4, 6, 3.6, band);
        for (double f : {0.2, 0.5, 0.75}) deckLamp(far, {e * (B / 2 - 1.1), a + f * s.length, z + 6.2});
    }
    far.box(kPaint, 0, y0 - 0.1, z - 0.6, B * 0.5, 0.3, 3.8, kDark);  // the door for cars
    mast(far, near, a + 0.62 * s.length, z + 9.1, 6, kWhite);
    rim(near, B - 3, a + 0.17 * s.length, a + 0.6 * s.length, z + 6.4);
    Lines l{s.length, B, 3.2, z, 0.0};
    moor(far, near, l, s, -1e9);
}

void tug(Pen far, Pen near, const Ship& s) {
    const Lines l = linesOf(s);
    const Rgb paint = s.part(1) < 0.4 ? Rgb{0.45f, 0.05f, 0.03f} : s.part(1) < 0.7 ? Rgb{0.03f, 0.10f, 0.28f} : kDark, buff{0.72f, 0.42f, 0.10f}, house = s.part(2) < 0.5 ? kWhite : buff;
    hull(far, l, paint, kDeckGreen, kAnti, 0.4);
    const double k = s.length / 30, a = -s.length / 2, z = l.deck;
    // rubber all around, tyres along the sides
    for (double e : {-1.0, 1.0}) {
        std::vector<V3> r;
        for (int i = 0; i <= 26; ++i) { const double y = mix(a + 0.1, l.bow(z) - 0.05, i / 26.0), t = l.top(y) - 0.3; r.push_back({e * (l.half(std::min(y, l.bow(t) - 0.02), t) + 0.12), y, t}); }
        far.tube("rubber", r, 0.28 * k, kTyre, 7);
        for (double f = 0.12; f < 0.7; f += 0.09) { const double y = a + f * s.length, x = l.half(y, z * 0.6); near.wheel("rubber", {e * (x + 0.02), y, z * 0.55}, {e * (x + 0.32), y, z * 0.55}, 0.55 * k, kTyre, 14); }
    }
    far.wheel("rubber", {-1.6 * k, l.bow(z) - 0.2, l.deck + l.fore * 0.6}, {1.6 * k, l.bow(z) - 0.2, l.deck + l.fore * 0.6}, 0.65 * k, kTyre, 14);
    storey(far, a + 0.55 * s.length, 0.34 * s.length, s.beam * 0.62, z - 0.03, 2.7, house, 1.9, 0.6, 0.7, 1.2);
    storey(far, a + 0.57 * s.length, 0.22 * s.length, s.beam * 0.5, z + 2.67, 2.4, house, 1.7, 0.7, 0.8, 1.0);
    storey(far, a + 0.58 * s.length, 0.15 * s.length, s.beam * 0.42, z + 5.07, 2.5, house, 0.95, 0.82, 1.2, 0.9);
    far.box(kPaint, 0, a + 0.58 * s.length, z + 7.57, s.beam * 0.47, 0.17 * s.length, 0.15, kWhite);
    for (double e : {-1.0, 1.0}) far.box(kPaint, e * s.beam * 0.22, a + 0.42 * s.length, z + 2.67, 1.1 * k, 1.5 * k, 3.6, kDark);
    mast(far, near, a + 0.56 * s.length, z + 7.7, 5.0, house);
    far.wheel(kPaint, {-1.4 * k, a + 0.31 * s.length, z + 1.2}, {1.4 * k, a + 0.31 * s.length, z + 1.2}, 1.0 * k, kGalvanised, 16);  // the towing winch
    far.bar(kPaint, {-1.5 * k, a + 0.2 * s.length, z}, {-1.5 * k, a + 0.2 * s.length, z + 1.9}, 0.25, 0.25, buff, {0, 1, 0});
    far.bar(kPaint, {1.5 * k, a + 0.2 * s.length, z}, {1.5 * k, a + 0.2 * s.length, z + 1.9}, 0.25, 0.25, buff, {0, 1, 0});
    far.bar(kPaint, {-1.5 * k, a + 0.2 * s.length, z + 1.9}, {1.5 * k, a + 0.2 * s.length, z + 1.9}, 0.3, 0.3, buff);
    for (double e : {-1.0, 1.0}) { far.wheel(kPaint, {e * s.beam * 0.17, a + 0.52 * s.length, z + 8.4}, {e * s.beam * 0.17, a + 0.52 * s.length + 0.9, z + 8.4}, 0.22, {0.5f, 0.05f, 0.03f}, 10); deckLamp(far, {e * s.beam * 0.24, a + 0.5 * s.length, z + 4.9}); }
    rim(near, s.beam * 0.6, a + 0.39 * s.length, a + 0.71 * s.length, z + 2.67);
    moor(far, near, l, s, -1e9);
}

void trawler(Pen far, Pen near, const Ship& s) {
    const Lines l = linesOf(s);
    static const Rgb kSet[] = {{0.03f, 0.16f, 0.36f}, {0.04f, 0.24f, 0.18f}, {0.45f, 0.05f, 0.04f}, kWhite, {0.05f, 0.30f, 0.42f}};
    const Rgb paint = kSet[int(s.part(1) * 4.999)];
    hull(far, l, paint, kTeak, kAnti, 0.35);
    const double a = -s.length / 2, z = l.deck, k = s.length / 22;
    storey(far, a + 0.56 * s.length, 0.24 * s.length, s.beam * 0.6, z - 0.03, 2.3 * k, kWhite, 1.7, 0.55, 0.6, 1.1);
    storey(far, a + 0.59 * s.length, 0.15 * s.length, s.beam * 0.5, z + 2.3 * k, 2.1 * k, kWhite, 0.9, 0.7, 0.85, 0.8);
    mast(far, near, a + 0.55 * s.length, z + 4.4 * k, 3.8 * k, kWhite);
    // gallows over the stern, booms, net drum, crates
    const double h = 5.2 * k;
    for (double e : {-1.0, 1.0}) { far.bar(kPaint, {e * s.beam * 0.36, a + 0.07 * s.length, z}, {e * s.beam * 0.28, a + 0.05 * s.length, z + h}, 0.22, 0.22, kYellow, {0, 1, 0}); far.rod(kPaint, {e * s.beam * 0.28, a + 0.05 * s.length, z + h}, {e * s.beam * 0.2, a + 0.45 * s.length, z + 4.4 * k}, 0.03, kRope, 3); }
    far.bar(kPaint, {-s.beam * 0.28, a + 0.05 * s.length, z + h}, {s.beam * 0.28, a + 0.05 * s.length, z + h}, 0.25, 0.25, kYellow);
    far.wheel(kPaint, {-s.beam * 0.24, a + 0.2 * s.length, z + 0.95 * k}, {s.beam * 0.24, a + 0.2 * s.length, z + 0.95 * k}, 0.75 * k, {0.05f, 0.25f, 0.16f}, 16);
    for (double e : {-1.0, 1.0}) far.box("steel", e * s.beam * 0.4, a + 0.05 * s.length, z + 0.1, 0.2, 1.5 * k, 1.9 * k, kRust);
    for (int i = 0; i < 6; ++i) near.box("plastic", (i % 3 - 1) * 0.75, a + 0.34 * s.length + (i / 3) * 0.55, z, 0.7, 0.5, 0.35 + 0.35 * (i % 2), i % 2 ? Rgb{0.05f, 0.20f, 0.45f} : kWhite);
    std::vector<V3> r;
    for (int i = 0; i <= 12; ++i) { const double y = mix(a + 0.1, a + 0.6 * s.length, i / 12.0); r.push_back({l.half(y, z) - 0.08, y, z}); }
    near.railing(r, paint, 1.4, 0.9);
    for (V3& q : r) q[0] = -q[0];
    near.railing(r, paint, 1.4, 0.9);
    deckLamp(far, {0, a + 0.44 * s.length, z + 4.2 * k});
    moor(far, near, l, s, -1e9);
}

// --- boats in marinas: small models, one material each ------------------------------------------------------------------------------------

obj::Part boat(int kind, bool close) {  // about 10 m long (yachts 11), scaled where they lie
    Mesh m;
    Pen p(m, {0, 0}, 0, 0);  // y north, to the bow
    static const Rgb kHulls[] = {kWhite, kWhite, {0.03f, 0.06f, 0.18f}, kWhite, {0.55f, 0.56f, 0.57f}, kWhite};
    const Rgb col = kHulls[kind];
    const bool yacht = kind < 3, open = kind == 5;
    if (!close) {
        const double L = yacht ? 11 : open ? 6 : 10, B = yacht ? 3.5 : open ? 2.2 : 3.4, d = yacht ? 1.15 : open ? 0.75 : 1.35;
        Lines l{L, B, yacht ? 0.7 : 0.6, d, open ? 0.15 : 0.3, 0.6, 0.12, 0.5, 0.35, 0.72, 0.42};
        {   // hull(): but coarse
            Mesh h;
            Pen q(h, {0, 0}, 0, 0);
            hull(q, l, col, yacht ? kTeak : kWhite, kind == 1 ? Rgb{0.03f, 0.08f, 0.25f} : kAnti, 0.12);
            for (const auto& [name, part] : h.parts()) {
                obj::Part& to = m.part(kHull);
                const uint32_t at = uint32_t(to.pos.size());
                for (size_t i = 0; i < part.pos.size(); ++i) { to.pos.push_back(part.pos[i]); to.nrm.push_back(part.nrm[i]); to.col.push_back(part.col[i]); to.fid.push_back(0); to.uv.push_back(part.uv[i]); }
                for (uint32_t i : part.idx) to.idx.push_back(at + i);
            }
        }
        if (yacht) {
            p.box(kHull, 0, 0.6, d, 1.9, 4.4, 0.5, kWhite, false);
            for (double e : {-1.0, 1.0}) p.box(kHull, e * 0.96, 0.9, d + 0.14, 0.02, 3.2, 0.2, kPane);
            p.column(kHull, {0, 1.2, d}, {0, 1.2, d + 14}, 0.09, 0.06, {0.62f, 0.63f, 0.64f}, 8);
            p.bar(kHull, {0, 1.1, d + 1.5}, {0, -3.4, d + 1.4}, 0.12, 0.16, {0.62f, 0.63f, 0.64f});
            p.vessel(kHull, {0, 0.9, d + 1.72}, {0, -3.3, d + 1.6}, 0.17, kind == 0 ? Rgb{0.03f, 0.08f, 0.25f} : kind == 1 ? Rgb{0.40f, 0.36f, 0.28f} : kWhite, 8);
            p.vessel(kHull, {0, 5.3, d + 0.5}, {0, 1.35, d + 13}, 0.07, kWhite, 6);
        } else if (!open) {
            p.box(kHull, 0, 0.6, d, 2.5, 4.2, 0.95, kWhite, false);
            for (double e : {-1.0, 1.0}) p.box(kHull, e * 1.26, 0.7, d + 0.4, 0.02, 3.4, 0.42, kPane);
            p.face(kHull, {1.25, 2.7, d}, {-1.25, 2.7, d}, {-1.05, 1.9, d + 1.7}, {1.05, 1.9, d + 1.7}, kPane);
            p.box(kHull, 0, 0.3, d + 0.95, 2.3, 2.6, 0.85, kind == 4 ? kPane : kWhite, false);
            p.box(kHull, 0, 0.1, d + 1.8, 2.5, 3.4, 0.1, kWhite);
            for (double e : {-1.1, 1.1}) p.rod(kHull, {e, -1.7, d + 0.9}, {e, -1.2, d + 2.6}, 0.05, kWhite, 4);
            p.bar(kHull, {-1.1, -1.2, d + 2.6}, {1.1, -1.2, d + 2.6}, 0.3, 0.1, kWhite);
        } else {
            p.box(kHull, 0, -0.2, d - 0.02, 1.0, 0.9, 0.8, kWhite, false);
            p.box(kHull, 0, 0.3, d + 0.78, 0.9, 0.05, 0.45, kPane);
            p.box(kHull, 0, -2.95, 0.3, 0.45, 0.5, 1.1, kDark);
        }
    } else {
        const double L = yacht ? 11 : open ? 6 : 10, d = yacht ? 1.15 : open ? 0.75 : 1.35, B = yacht ? 3.5 : open ? 2.2 : 3.4;
        Lines l{L, B, 0.7, d, 0.3, 0.6, 0.12, 0.5, 0.35, 0.72, 0.42};
        const Rgb wire{0.62f, 0.63f, 0.64f};
        if (yacht) {
            for (double e : {-1.0, 1.0}) {
                p.rod(kHull, {e * 1.55, 1.0, d}, {e * 0.9, 1.2, d + 6.8}, 0.012, wire, 3); p.rod(kHull, {e * 0.9, 1.2, d + 6.8}, {0, 1.2, d + 13.8}, 0.012, wire, 3);
                p.rod(kHull, {0, 1.2, d + 6.8}, {e * 0.95, 1.2, d + 6.8}, 0.03, wire, 4);
            }
            p.rod(kHull, {0, -5.4, d}, {0, 1.1, d + 13.9}, 0.012, wire, 3);
            p.wheel(kHull, {-0.03, -3.9, d + 0.9}, {0.03, -3.9, d + 0.9}, 0.5, wire, 14);
        }
        for (double e : {-1.0, 1.0}) {
            std::vector<V3> r;
            for (int i = 0; i <= 7; ++i) { const double y = mix(-L * 0.42, L * 0.47, i / 7.0); r.push_back({e * std::max(0.05, l.half(y, d) - 0.08), y, l.top(y) - 0.1}); }
            for (const V3& q : r) p.rod(kHull, q, {q[0], q[1], q[2] + 0.62}, 0.012, wire, 3);
            for (double h : {0.32, 0.62}) { std::vector<V3> t = r; for (V3& q : t) q[2] += h; p.tube(kHull, t, 0.009, wire, 3); }
            for (double y : {-0.28, 0.0, 0.22}) { const double x = e * (l.half(y * L, d) + 0.12); p.vessel(kHull, {x, y * L, 0.25}, {x, y * L, 0.95}, 0.12, kind % 2 ? Rgb{0.03f, 0.08f, 0.25f} : kWhite, 8); }
        }
    }
    return m.part(kHull);
}

// A floating jetty of a marina: decks of planks on floats, piles that hold it, and what the boats plug in to.
void pontoon(Pen far, Pen near, const Ship& s) {
    const double L = s.length, W = s.beam, z = 0.55;
    const Rgb plank{0.36f, 0.27f, 0.19f}, grey{0.55f, 0.56f, 0.56f};
    const int n = std::max(1, int(L / 12));
    for (int i = 0; i < n; ++i) {
        const double y = -L / 2 + L * (i + 0.5) / n, l = L / n;
        far.box("wood", 0, y, z - 0.12, W, l - 0.06, 0.12, tint(plank, 0.9 + 0.2 * hashOf(s.group, i)), false);
        for (double x : {-1.0, 1.0}) far.box("aluminium", x * (W / 2 - 0.04), y, z - 0.30, 0.10, l - 0.06, 0.26, grey, false);
        for (double e : {-0.3, 0.3}) near.box("plastic", 0, y + e * l, -0.25, W - 0.4, l * 0.28, 0.55, {0.62f, 0.63f, 0.62f}, false);
        for (double e = -l / 2 + 0.5; e < l / 2; e += 0.5) near.box("wood", 0, y + e, z, W - 0.1, 0.02, 0.003, tint(plank, 0.5), false);
        const double side = i % 2 ? 1 : -1;
        far.rod("steel", {side * (W / 2 + 0.22), y, -2.0}, {side * (W / 2 + 0.22), y, 2.9}, 0.16, {0.25f, 0.26f, 0.27f}, 8);
        near.box("plastic", -side * (W / 2 - 0.25), y, z, 0.25, 0.25, 1.05, kWhite);        // water, power and a lamp
        near.box(kShipLamp, -side * (W / 2 - 0.25), y, z + 1.05, 0.2, 0.2, 0.12, kWhite);
        for (double e : {-0.35, -0.1, 0.1, 0.35}) for (double x : {-1.0, 1.0}) near.box("steel", x * (W / 2 - 0.12), y + e * l, z, 0.08, 0.35, 0.12, kGalvanised);
    }
}

}  // namespace

Size sizeOf(const Ship& s) {
    const std::string& d = s.design;
    const double L = s.length;
    if (d == "container") return {1.0 + 0.040 * L, std::clamp(0.045 * L, 4.0, 14.5), 1.0 + 0.04 * L + 2.2 + s.tiers * 2.6 + 18};
    if (d == "tanker") return {std::clamp(0.6 + 0.027 * L, 1.8, 9.0), std::clamp(0.058 * L, 3.0, 15.0), 12 + 0.027 * L + std::clamp(int(L / 38), 2, 6) * 2.85};
    if (d == "gas") return {std::clamp(1.0 + 0.032 * L, 2.5, 9.0), std::clamp(0.055 * L, 3.5, 11.0), 12 + 0.032 * L + std::clamp(int(L / 38), 2, 6) * 2.85};
    if (d == "bulk") return {std::clamp(0.8 + 0.030 * L, 3.0, 9.5), std::clamp(0.055 * L, 5.0, 14.0), 13 + 0.03 * L + 15};
    if (d == "cargo") return {std::clamp(0.8 + 0.026 * L, 1.6, 6.0), std::clamp(0.055 * L, 3.0, 8.0), 13 + 0.026 * L + 12};
    if (d == "ferry") return {std::clamp(3.0 + 0.035 * L, 4.5, 10.0), std::clamp(0.035 * L, 3.0, 6.5), 3 + 0.035 * L + std::clamp(int(L / 38), 3, 5) * 2.9 + 13};
    if (d == "cruise") return {std::clamp(3.0 + 0.028 * L, 5.0, 11.0), std::clamp(0.03 * L, 4.5, 8.5), 3 + 0.028 * L + std::clamp(int(L / 28), 6, 11) * 2.9 + 15};
    if (d == "car_carrier") return {std::clamp(0.12 * L, 14.0, 25.0), 9.0, std::clamp(0.12 * L, 14.0, 25.0) + 15};
    if (d == "fast_ferry") return {4.6, 3.2, 21};
    if (d == "tug") return {0.065 * L, 0.14 * L, 0.065 * L + 14};
    if (d == "trawler") return {0.075 * L, 0.12 * L, 0.075 * L + 9 * L / 22};
    if (d == "pontoon") return {0.55, 0.3, 4.2};
    if (d == "yacht") return {1.1 * L / 11, 0.7, 16 * L / 11};
    if (d == "motorboat") return {1.35 * L / 10, 0.6, 4.2 * L / 10};
    return {0.75 * L / 6, 0.5, 2.2 * L / 6};
}

bool known(const std::string& d) {
    for (const char* k : {"container", "tanker", "gas", "bulk", "cargo", "ferry", "fast_ferry", "cruise", "car_carrier", "tug", "trawler", "yacht", "motorboat", "open_boat", "pontoon"}) if (d == k) return true;
    return false;
}

std::vector<obj::Model> models() {
    std::vector<obj::Model> out = containerModels();
    static const char* kNames[] = {"yacht_0", "yacht_1", "yacht_2", "motorboat_0", "motorboat_1", "open_boat"};
    for (bool close : {false, true})
        for (int k = 0; k < 6; ++k) out.push_back({std::string("boat_") + kNames[k] + (close ? "_near" : ""), kHull, boat(k, close)});
    return out;
}

void emit(Mesh& farMesh, Mesh& nearMesh, const Ship& s) {
    Pen far(farMesh, s.p, s.water, s.heading), near(nearMesh, s.p, s.water, s.heading);
    const std::string& d = s.design;
    if (d == "container") containerShip(far, near, s);
    else if (d == "tanker") tanker(far, near, s, false);
    else if (d == "gas") tanker(far, near, s, true);
    else if (d == "bulk") bulker(far, near, s);
    else if (d == "cargo") cargoShip(far, near, s);
    else if (d == "ferry") passengers(far, near, s, false);
    else if (d == "cruise") passengers(far, near, s, true);
    else if (d == "car_carrier") carCarrier(far, near, s);
    else if (d == "fast_ferry") fastFerry(far, near, s);
    else if (d == "tug") tug(far, near, s);
    else if (d == "trawler") trawler(far, near, s);
    else if (d == "pontoon") pontoon(far, near, s);
    else if (known(d)) {
        const int k = d == "yacht" ? int(s.part(3) * 2.999) : d == "motorboat" ? 3 + int(s.part(3) * 1.999) : 5;
        const double f = s.length / (k < 3 ? 11.0 : k < 5 ? 10.0 : 6.0), h = std::atan2(-far.y[0], far.y[1]) / 2;  // from north to the bow, counter-clockwise
        static const int first = int(containerModels().size());
        for (int e = 0; e < 2; ++e)
            (e ? nearMesh : farMesh).placed[first + k + 6 * e].push_back({far.at(0, 0, 0), {0, 0, std::sin(h), std::cos(h)}, {std::min(f, s.beam / (k < 3 ? 3.5 : k < 5 ? 3.4 : 2.2)), f, f}, (e ? nearMesh : farMesh).feature});
    } else throw std::runtime_error("ships: unknown design " + d + " (made by a newer fetcher?)");
}

}  // namespace st::ships
