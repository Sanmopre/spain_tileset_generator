// Runway and taxiway marking layout after ICAO Annex 14, Vol. I, chapter 5 (pure functions, unit-tested).
// Distances are metres along the runway from the threshold, lateral offsets metres from the centreline.
#pragma once
#include <array>
#include <cctype>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace st::airport {

// "18R/36L" -> {"18R", "36L"}; "09" -> {"09", "27"}; designators are 01..36 with an optional L, C or R.
struct Designator {
    int number = 0;      // 1..36
    char side = 0;       // 'L', 'C', 'R' or 0
    std::string text() const {
        std::string s = (number < 10 ? "0" : "") + std::to_string(number);
        if (side) s += side;
        return s;
    }
    double headingDeg() const { return number * 10.0; }  // magnetic, to 10 degrees
};

inline std::optional<Designator> parseDesignator(std::string s) {
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    size_t i = 0;
    int n = 0;
    while (i < s.size() && i < 2 && std::isdigit(static_cast<unsigned char>(s[i]))) n = n * 10 + (s[i++] - '0');
    if (i == 0 || n < 1 || n > 36) return std::nullopt;
    Designator d{n, 0};
    if (i < s.size() && (s[i] == 'L' || s[i] == 'C' || s[i] == 'R')) d.side = s[i++];
    if (i != s.size()) return std::nullopt;
    return d;
}

inline Designator reciprocal(const Designator& d) {
    Designator r{(d.number + 17) % 36 + 1, 0};
    if (d.side == 'L') r.side = 'R';
    else if (d.side == 'R') r.side = 'L';
    else r.side = d.side;
    return r;
}

// Both ends of a runway ref: "18R/36L", "18R-36L" or a single "18R" (the other end is its reciprocal).
inline std::optional<std::array<Designator, 2>> parseRunwayRef(const std::string& ref) {
    const size_t k = ref.find_first_of("/-");
    if (k == std::string::npos) {
        auto a = parseDesignator(ref);
        if (!a) return std::nullopt;
        return std::array<Designator, 2>{*a, reciprocal(*a)};
    }
    auto a = parseDesignator(ref.substr(0, k)), b = parseDesignator(ref.substr(k + 1));
    if (!a || !b) return std::nullopt;
    return std::array<Designator, 2>{*a, *b};
}

// Threshold markings: the number of stripes for a runway width (Annex 14, 5.2.4.6).
inline int thresholdStripes(double width) {
    if (width >= 60) return 16;
    if (width >= 45) return 12;
    if (width >= 30) return 8;
    if (width >= 23) return 6;
    return 4;
}

// Lateral extent [t0, t1] (t0 >= 0, mirrored on the other side) of each threshold stripe: the stripes run to
// within 3 m of the runway edge, with equal stripes and spaces and a double space on the centreline.
inline std::vector<std::array<double, 2>> thresholdStripeSpans(double width) {
    // per side: n/2 stripes and n/2 spaces of the same width u, a space first (half the centre gap):
    // [u, 2u], [3u, 4u], ... up to n*u = width/2 - 3
    const int n = thresholdStripes(width);
    const double u = (width / 2 - 3.0) / n;
    std::vector<std::array<double, 2>> out;
    for (int i = 0; i < n / 2; ++i) out.push_back({u * (2 * i + 1), u * (2 * i + 2)});
    return out;
}

// Aiming point and touchdown zone, by landing distance available (Annex 14, tables 5-1 and 5-2).
struct TouchdownLayout {
    double aimingStart = 400, aimingLength = 60, aimingWidth = 9, innerGap = 20;  // inner gap: between the bars
    struct Pair { double start; int stripes; };
    std::vector<Pair> pairs;  // touchdown zone stripe pairs: 22.5 x 3 m stripes, 1.5 m apart
};

inline TouchdownLayout touchdownLayout(double lda, double width) {
    TouchdownLayout t;
    if (lda >= 2400) { t.aimingStart = 400; t.aimingLength = 60; t.aimingWidth = 9; }
    else if (lda >= 1200) { t.aimingStart = 300; t.aimingLength = 45; t.aimingWidth = 6; }
    else if (lda >= 800) { t.aimingStart = 250; t.aimingLength = 30; t.aimingWidth = 4; }
    else { t.aimingStart = 150; t.aimingLength = 30; t.aimingWidth = 4; }
    t.innerGap = width >= 45 ? 20 : std::max(6.0, width * 0.4);
    // pattern A: pairs every 150 m from 150 m; pairs over or within 50 m of the aiming point are left out
    int maxPairs = lda >= 2400 ? 6 : lda >= 1500 ? 4 : lda >= 1200 ? 3 : lda >= 900 ? 2 : 0;
    static const int stripes[] = {3, 3, 2, 2, 2, 1, 1, 1};
    int made = 0;
    for (int k = 1; k <= 8 && made < maxPairs; ++k) {
        const double s = 150.0 * k;
        if (s + 22.5 > t.aimingStart - 50 && s < t.aimingStart + t.aimingLength + 50) continue;
        t.pairs.push_back({s, stripes[k - 1]});
        ++made;
    }
    return t;
}

// Runway designation characters on a 1 x 1 cell (x right, y up as the pilot reads them): polylines.
inline const std::vector<std::vector<std::array<double, 2>>>& glyph(char c) {
    using G = std::vector<std::vector<std::array<double, 2>>>;
    static const G k0{{{0, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 0}}};
    static const G k1{{{0.2, 0.8}, {0.55, 1}, {0.55, 0}}, {{0.15, 0}, {0.95, 0}}};
    static const G k2{{{0, 1}, {1, 1}, {1, 0.5}, {0, 0.5}, {0, 0}, {1, 0}}};
    static const G k3{{{0, 1}, {1, 1}, {1, 0}, {0, 0}}, {{0.2, 0.5}, {1, 0.5}}};
    static const G k4{{{0, 1}, {0, 0.4}, {1, 0.4}}, {{0.75, 0.75}, {0.75, 0}}};
    static const G k5{{{1, 1}, {0, 1}, {0, 0.55}, {1, 0.55}, {1, 0}, {0, 0}}};
    static const G k6{{{1, 1}, {0, 1}, {0, 0}, {1, 0}, {1, 0.5}, {0, 0.5}}};
    static const G k7{{{0, 1}, {1, 1}, {0.35, 0}}};
    static const G k8{{{0, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 0}}, {{0, 0.5}, {1, 0.5}}};
    static const G k9{{{1, 0.5}, {0, 0.5}, {0, 1}, {1, 1}, {1, 0}, {0, 0}}};
    static const G kL{{{0, 1}, {0, 0}, {1, 0}}};
    static const G kR{{{0, 0}, {0, 1}, {1, 1}, {1, 0.5}, {0, 0.5}}, {{0.45, 0.5}, {1, 0}}};
    static const G kC{{{1, 1}, {0, 1}, {0, 0}, {1, 0}}};
    static const G kH{{{0, 0}, {0, 1}}, {{1, 0}, {1, 1}}, {{0, 0.5}, {1, 0.5}}};
    static const G kDash{{{0.1, 0.5}, {0.9, 0.5}}};
    static const G kNone{};
    switch (c) {
        case '0': return k0; case '1': return k1; case '2': return k2; case '3': return k3; case '4': return k4;
        case '5': return k5; case '6': return k6; case '7': return k7; case '8': return k8; case '9': return k9;
        case 'L': return kL; case 'R': return kR; case 'C': return kC; case 'H': return kH; case '-': return kDash;
        default: return kNone;
    }
}

// Angle between a direction (degrees clockwise from north) and a designator heading, in [0, 180].
inline double headingDiff(double a, double b) {
    double d = std::fmod(std::fabs(a - b), 360.0);
    return d > 180 ? 360 - d : d;
}

}  // namespace st::airport
