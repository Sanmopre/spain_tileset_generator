#include "power_layout.hpp"

#include <algorithm>

namespace st::power {

const char* className(Class c) {
    switch (c) {
        case Class::HV: return "transmission";
        case Class::MV: return "subtransmission";
        case Class::Dist: return "distribution";
        case Class::LV: return "low_voltage";
    }
    return "?";
}

Class classify(const LineSpec& l) {
    const double v = l.voltage;
    if (std::isfinite(v)) {
        if (v >= 110000) return Class::HV;
        if (v >= 30000) return Class::MV;
        if (v >= 1000) return Class::Dist;
        return Class::LV;
    }
    return l.power == "line" ? Class::MV : Class::Dist;
}

int circuitsOf(const LineSpec& l, Class c) {
    if (!lattice(c)) return 1;
    if (std::isfinite(l.circuits) && l.circuits >= 1) return std::min(2, int(l.circuits));
    if (std::isfinite(l.cables) && l.cables >= 6) return 2;
    return 1;
}

double defaultHeight(Class c, double voltage) {
    switch (c) {
        case Class::HV: return voltage >= 380000 ? 46.0 : voltage >= 200000 ? 36.0 : 28.0;
        case Class::MV: return 22.0;
        case Class::Dist: return 12.0;
        case Class::LV: return 8.0;
    }
    return 10.0;
}

double typicalSpan(Class c) {
    switch (c) {
        case Class::HV: return 380.0;
        case Class::MV: return 240.0;
        case Class::Dist: return 110.0;
        case Class::LV: return 40.0;
    }
    return 100.0;
}

Layout layout(Class c, int circuits, double H) {
    Layout L;
    if (lattice(c)) {
        L.insulator = c == Class::HV ? std::clamp(0.075 * H, 2.0, 4.0) : 1.4;
        const double a = (c == Class::HV ? 0.19 : 0.17) * H;  // arm reach
        if (circuits >= 2) {
            // three arms, the middle one longer (barrel), a phase of each circuit at each end
            const double z[3] = {0.60 * H, 0.73 * H, 0.86 * H}, r[3] = {a, 1.15 * a, a};
            for (int i = 0; i < 3; ++i) {
                L.arms.push_back({z[i], r[i], r[i]});
                L.wires.push_back({-r[i], z[i] - L.insulator, false});
                L.wires.push_back({r[i], z[i] - L.insulator, false});
            }
            L.bodyTop = z[2] + 1.0;
        } else {
            // triangle: a cross-arm with two phases, a short arm above with the third
            const double z0 = 0.72 * H, z1 = 0.86 * H;
            L.arms.push_back({z0, a, a});
            L.arms.push_back({z1, 0.6 * a, 0.0});
            L.wires.push_back({-a, z0 - L.insulator, false});
            L.wires.push_back({a, z0 - L.insulator, false});
            L.wires.push_back({0.6 * a, z1 - L.insulator, false});
            L.bodyTop = z1 + 1.0;
        }
        L.wires.push_back({0.0, H, true});  // earth wire on the peak
    } else if (c == Class::Dist) {
        L.insulator = 0.35;  // pin insulators on top of the cross-arm
        const double z = H - 0.6;
        L.arms.push_back({z, 1.2, 1.2});
        L.wires.push_back({-1.1, z + 0.1 + L.insulator, false});
        L.wires.push_back({1.1, z + 0.1 + L.insulator, false});
        L.wires.push_back({0.0, H + L.insulator, false});
        L.bodyTop = H;
    } else {
        L.wires.push_back({0.25, H - 0.5, false});  // twisted bundle on a bracket
        L.bodyTop = H;
    }
    return L;
}

namespace {
double dist(const Pt& a, const Pt& b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }
Pt unit(const Pt& d) {
    const double n = std::hypot(d[0], d[1]);
    return n > 1e-9 ? Pt{d[0] / n, d[1] / n} : Pt{1, 0};
}
}  // namespace

std::vector<Planned> planSupports(const std::vector<Pt>& line, const std::vector<char>& tagged, Class c) {
    std::vector<Planned> out;
    const int n = int(line.size());
    if (n < 2) return out;
    const int nTagged = int(std::count(tagged.begin(), tagged.end(), char(1)));
    const double maxS = maxSpan(c), minS = 0.25 * typicalSpan(c);

    // the vertices that carry a support
    std::vector<char> use(n, 0);
    use[0] = use[n - 1] = 1;
    if (nTagged >= 2) {
        for (int i = 0; i < n; ++i) use[i] |= tagged[i];
        // gaps between mapped supports that are too long: the other vertices there are untagged supports
        int prev = 0;
        for (int i = 1; i < n; ++i) {
            if (!use[i]) continue;
            if (dist(line[prev], line[i]) > maxS)
                for (int k = prev + 1; k < i; ++k) use[k] = 1;
            prev = i;
        }
    } else {
        std::fill(use.begin(), use.end(), char(1));
    }
    // untagged vertices crowding the previous support (a wiggly way) are only shape points
    int last = 0;
    for (int i = 1; i < n - 1; ++i) {
        if (!use[i] || (i < int(tagged.size()) && tagged[i])) {
            if (use[i]) last = i;
            continue;
        }
        if (dist(line[last], line[i]) < minS) use[i] = 0;
        else last = i;
    }

    std::vector<int> idx;
    for (int i = 0; i < n; ++i)
        if (use[i]) idx.push_back(i);
    auto across = [&](const Pt& prev, const Pt& next) {
        const Pt t = unit({next[0] - prev[0], next[1] - prev[1]});
        return Pt{-t[1], t[0]};
    };
    for (size_t k = 0; k < idx.size(); ++k) {
        const int i = idx[k];
        const Pt& p = line[i];
        const Pt& prev = k > 0 ? line[idx[k - 1]] : p;
        const Pt& next = k + 1 < idx.size() ? line[idx[k + 1]] : p;
        // the bisector at a bend: the cross-arm halves the angle between the two spans
        Pt ac;
        if (k == 0) ac = across(p, next);
        else if (k + 1 == idx.size()) ac = across(prev, p);
        else {
            const Pt a = unit({p[0] - prev[0], p[1] - prev[1]}), b = unit({next[0] - p[0], next[1] - p[1]});
            ac = across({0, 0}, {a[0] + b[0], a[1] + b[1]});
        }
        if (k > 0) {
            // supports evenly spaced on a straight run that is still too long
            const Pt& q = line[idx[k - 1]];
            const double d = dist(q, p);
            if (d > maxS) {
                const int extra = int(std::ceil(d / typicalSpan(c))) - 1;
                const Pt ac2 = across(q, p);
                for (int e = 1; e <= extra; ++e) {
                    const double t = double(e) / (extra + 1);
                    out.push_back({{q[0] + (p[0] - q[0]) * t, q[1] + (p[1] - q[1]) * t}, ac2, -1, false});
                }
            }
        }
        out.push_back({p, ac, i, i < int(tagged.size()) && tagged[i] != 0});
    }
    return out;
}

double sag(Class c, double L, double lowAttachAboveGround) {
    // catenary parameter T/w (horizontal tension over weight per metre) of a typical design
    const double k = c == Class::HV ? 1600.0 : c == Class::MV ? 1100.0 : c == Class::Dist ? 650.0 : 420.0;
    const double clearance = c == Class::HV ? 9.0 : c == Class::MV ? 7.0 : c == Class::Dist ? 6.0 : 4.0;
    const double s = L * L / (8.0 * k);
    return std::clamp(s, 0.0, std::max(0.0, lowAttachAboveGround - clearance));
}

}  // namespace st::power
