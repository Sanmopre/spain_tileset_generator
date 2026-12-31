// The shapes of sports and leisure: courts with their lines, goals, baskets, nets and cages, floodlights, stands, playgrounds, gyms,
// skateparks, golf, camping and bullrings. Each is drawn in its own frame: y along its length, x to the right, z above its surface.
#include "grounds.hpp"

namespace st::grounds {

using namespace industry;

double Thing::part(int salt) const { return hashOf(osmId + "|" + kind + design + std::to_string(std::llround(p[0] * 10)) + "|" + std::to_string(std::llround(p[1] * 10)), salt) / 4294967296.0; }
double Thing::groupPart(int salt) const { return hashOf(group.empty() ? osmId : group, salt) / 4294967296.0; }

namespace {

const Rgb kPaintWhite{0.80f, 0.80f, 0.78f}, kLineYellow{0.75f, 0.52f, 0.05f}, kLineBlue{0.05f, 0.14f, 0.45f}, kRed{0.55f, 0.04f, 0.03f}, kGreenPost{0.03f, 0.14f, 0.07f},
    kBlue{0.03f, 0.14f, 0.42f}, kOrange{0.70f, 0.20f, 0.02f}, kPale{0.72f, 0.72f, 0.68f};
const Rgb kBright[6] = {{0.60f, 0.06f, 0.04f}, {0.04f, 0.18f, 0.50f}, {0.72f, 0.47f, 0.03f}, {0.06f, 0.33f, 0.10f}, {0.62f, 0.22f, 0.03f}, {0.28f, 0.08f, 0.32f}};
Rgb bright(int i) { return kBright[((i % 6) + 6) % 6]; }

// Painted lines, flat on the ground.
struct Brush {
    Pen p;
    Rgb c = kPaintWhite;
    double w = 0.05, z = kMark;
    double wide() const { return p.m.farAway ? std::max(3 * w, 0.18) : w; }  // (a line of 5 cm is gone at 300 m; one of 18 cm looks as it should)
    void line(double x0, double y0, double x1, double y1) {
        const double dx = x1 - x0, dy = y1 - y0, l = std::hypot(dx, dy);
        if (l < 1e-6) return;
        const double ux = dx / l * wide() / 2, uy = dy / l * wide() / 2;  // lines overlap at their corners
        p.face(kLine, {x0 - ux + uy, y0 - uy - ux, z}, {x1 + ux + uy, y1 + uy - ux, z}, {x1 + ux - uy, y1 + uy + ux, z}, {x0 - ux - uy, y0 - uy + ux, z}, c);
    }
    void rect(double x0, double y0, double x1, double y1) { line(x0, y0, x1, y0); line(x1, y0, x1, y1); line(x1, y1, x0, y1); line(x0, y1, x0, y0); }
    void arc(double cx, double cy, double r, double a0, double a1, bool dashed = false) {  // degrees, counter-clockwise from x
        const int n = std::max(2, int(std::ceil(std::abs(a1 - a0) * kPi / 180 * r / (r > 4 ? 0.7 : 0.35))));
        for (int i = 0; i < n; ++i) {
            if (dashed && i % 2) continue;
            const double t0 = (a0 + (a1 - a0) * i / n) * kPi / 180, t1 = (a0 + (a1 - a0) * (i + 1) / n) * kPi / 180;
            const double a = r - wide() / 2, b = r + wide() / 2;
            p.face(kLine, {cx + b * std::cos(t0), cy + b * std::sin(t0), z}, {cx + b * std::cos(t1), cy + b * std::sin(t1), z}, {cx + a * std::cos(t1), cy + a * std::sin(t1), z},
                   {cx + a * std::cos(t0), cy + a * std::sin(t0), z}, c);
        }
    }
    void spot(double x, double y, double r) {
        for (int k = 0; k < 8; k += 2) {
            auto q = [&](int i) { const double t = i * kPi / 4; return V3{x + r * std::cos(t), y + r * std::sin(t), z}; };
            p.face(kLine, {x, y, z}, q(k), q(k + 1), q(k + 2), c);
        }
    }
};

// A sheet of net or glass: seen from both sides (its material is double-sided).
void sheet(Pen& p, const std::string& mat, const V3& a, const V3& b, const V3& c, const V3& d, const Rgb& col) { p.face(mat, a, b, c, d, col); }

// A goal at (0, y) that opens towards the middle (`s`: +1 when the goal is at the far end): inner width, height, depth of its net.
void goal(Pen far, Pen near, double y, double s, double w, double h, double deep, bool striped) {
    const double r = w > 4 ? 0.06 : 0.04, x = w / 2 + r, top = deep * (w > 4 ? 0.45 : 0.5);
    auto post = [&](const V3& a, const V3& b) {
        if (!striped) { far.rod(kPaint, a, b, r, kPaintWhite, 8); return; }
        const V3 d = sub(b, a);
        const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const int n = std::max(2, int(std::lround(l / 0.2)));
        for (int i = 0; i < n; ++i) far.rod(kPaint, add(a, mul(d, double(i) / n)), add(a, mul(d, double(i + 1) / n)), r, i % 2 ? kPaintWhite : kRed, 6);
    };
    for (double e : {-1.0, 1.0}) post({e * x, y, 0}, {e * x, y, h + r});
    post({-x, y, h + r}, {x, y, h + r});
    const double b0 = y + s * deep, b1 = y + s * top;
    for (double e : {-1.0, 1.0}) {
        near.rod(kPaint, {e * x, y, h}, {e * x, b1, h * 0.98}, 0.02, kPaintWhite, 5);
        near.rod(kPaint, {e * x, b1, h * 0.98}, {e * x, b0, 0.03}, 0.02, kPaintWhite, 5);
        near.rod(kPaint, {e * x, y, 0.03}, {e * x, b0, 0.03}, 0.02, kPaintWhite, 5);
        sheet(near, kNet, {e * x, y, 0.02}, {e * x, b0, 0.02}, {e * x, b1, h}, {e * x, y, h}, kPaintWhite);
    }
    near.rod(kPaint, {-x, b0, 0.03}, {x, b0, 0.03}, 0.02, kPaintWhite, 5);
    sheet(near, kNet, {-x, b0, 0.02}, {x, b0, 0.02}, {x, b1, h}, {-x, b1, h}, kPaintWhite);
    sheet(near, kNet, {-x, y, h}, {x, y, h}, {x, b1, h}, {-x, b1, h}, kPaintWhite);
}

// A basket whose board hangs over (0, y), its pole behind it.
void basket(Pen far, Pen near, double y, double s, const Rgb& paint, double scale = 1) {
    const double back = y + s * 1.55;
    far.column(kPaint, {0, back, 0}, {0, back, 2.9}, 0.09, 0.08, paint, 8);
    near.box(kPaint, 0, back, 0, 0.42, 0.42, 1.8, scale > 0.8 ? kBlue : kRed);  // the pad round its foot
    for (double z : {2.75, 3.35}) far.bar(kPaint, {0, back, z > 3 ? 2.85 : 2.75}, {0, y + s * 0.04, z}, 0.08, 0.10, paint);
    far.box("plastic", 0, y, 2.9, 1.8, 0.05, 1.05, kPaintWhite);
    const double f = y - s * 0.035;
    for (double u : {-0.86, 0.86}) near.bar(kPaint, {u, f, 2.94}, {u, f, 3.91}, 0.05, 0.012, kInk, {0, 1, 0});
    for (double z : {2.94, 3.91}) near.bar(kPaint, {-0.86, f, z}, {0.86, f, z}, 0.012, 0.05, kInk);
    near.bar(kPaint, {-0.29, f, 3.05}, {0.29, f, 3.05}, 0.012, 0.04, kRed);
    near.bar(kPaint, {-0.29, f, 3.47}, {0.29, f, 3.47}, 0.012, 0.04, kRed);
    for (double u : {-0.29, 0.29}) near.bar(kPaint, {u, f, 3.05}, {u, f, 3.47}, 0.04, 0.012, kRed, {0, 1, 0});
    std::vector<V3> hoop;
    const double cy = y - s * 0.38;
    for (int i = 0; i <= 14; ++i) hoop.push_back({0.225 * std::cos(i * kPi / 7), cy + 0.225 * std::sin(i * kPi / 7), 3.05});
    near.tube(kPaint, hoop, 0.012, kOrange, 5);
    near.bar(kPaint, {0, y, 3.04}, {0, cy + s * 0.22, 3.04}, 0.10, 0.03, kOrange);
    Pen f2 = near.fine();
    for (int i = 0; i < 12; ++i) {
        const double a = i * kPi / 6, b = a + kPi / 6;
        for (double e : {-1.0, 1.0}) f2.rod("plastic", {0.225 * std::cos(a), cy + 0.225 * std::sin(a), 3.04}, {0.13 * std::cos(b * 1 + (e - 1) * kPi / 6), cy + 0.13 * std::sin(b + (e - 1) * kPi / 6), 2.62}, 0.004, kPaintWhite, 3);
    }
}

void footballLines(Brush b, double L, double W) {
    const double k = std::min(1.0, std::min(L / 100, W / 62)), x = W / 2, y = L / 2;
    b.w = 0.11;
    b.rect(-x, -y, x, y);
    b.line(-x, 0, x, 0);
    b.arc(0, 0, 9.15 * k, 0, 360);
    b.spot(0, 0, 0.13);
    const double ax = std::min(20.16 * k, x * 0.85), ay = 16.5 * k, gx = 9.16 * k, gy = 5.5 * k, sy = 11 * k, r = 9.15 * k;
    const double open = std::acos(std::clamp((ay - sy) / r, -1.0, 1.0)) * 180 / kPi;
    for (double s : {-1.0, 1.0}) {
        b.line(-ax, s * y, -ax, s * (y - ay)); b.line(ax, s * y, ax, s * (y - ay)); b.line(-ax, s * (y - ay), ax, s * (y - ay));
        b.line(-gx, s * y, -gx, s * (y - gy)); b.line(gx, s * y, gx, s * (y - gy)); b.line(-gx, s * (y - gy), gx, s * (y - gy));
        b.spot(0, s * (y - sy), 0.13);
        b.arc(0, s * (y - sy), r, -s * 90 - open, -s * 90 + open);
        for (double e : {-1.0, 1.0}) b.arc(e * x, s * y, 1.0, s > 0 ? (e > 0 ? 180 : 270) : (e > 0 ? 90 : 0), s > 0 ? (e > 0 ? 270 : 360) : (e > 0 ? 180 : 90));
    }
}
void hallLines(Brush b, double L, double W) {  // futsal and handball: the area is a quarter circle round each post
    const double k = std::min(1.0, std::min(L / 40, W / 18)), x = W / 2, y = L / 2, g = 1.5, r = 6 * k;
    b.rect(-x, -y, x, y);
    b.line(-x, 0, x, 0);
    b.arc(0, 0, 3 * k, 0, 360);
    for (double s : {-1.0, 1.0}) {
        b.arc(g, s * y, r, s > 0 ? 270 : 0, s > 0 ? 360 : 90);
        b.arc(-g, s * y, r, s > 0 ? 180 : 90, s > 0 ? 270 : 180);
        b.line(-g, s * (y - r), g, s * (y - r));
        b.spot(0, s * (y - r), 0.06);
        b.spot(0, s * (y - 10 * k), 0.06);
    }
}
void basketLines(Brush b, double L, double W, double inset) {
    const double x = W / 2, y = L / 2, k = std::min(1.0, W / 15), r = 6.75 * k, key = 2.45 * k, ft = 5.8 * k, ring = inset + 0.4;
    b.rect(-x, -y, x, y);
    b.line(-x, 0, x, 0);
    b.arc(0, 0, 1.8 * k, 0, 360);
    for (double s : {-1.0, 1.0}) {
        b.line(-key, s * y, -key, s * (y - ft)); b.line(key, s * y, key, s * (y - ft)); b.line(-key, s * (y - ft), key, s * (y - ft));
        b.arc(0, s * (y - ft), 1.8 * k, s > 0 ? 180 : 0, s > 0 ? 360 : 180);
        const double sx = std::min(x - 0.9 * k, r * 0.985), a = std::acos(sx / r) * 180 / kPi, yy = y - ring;
        b.arc(0, s * yy, r, s > 0 ? 180 + a : a, s > 0 ? 360 - a : 180 - a);
        const double end = yy - r * std::sin(a * kPi / 180);
        for (double e : {-1.0, 1.0}) b.line(e * sx, s * y, e * sx, s * end);
    }
}

// A net across the court between two posts.
void acrossNet(Pen far, Pen near, double half, double lo, double hi, double sag, const Rgb& post, bool black) {
    for (double e : {-1.0, 1.0}) far.column(kPaint, {e * half, 0, 0}, {e * half, 0, hi + 0.05}, 0.045, 0.045, post, 8);
    const int n = 8;
    for (int i = 0; i < n; ++i) {
        auto top = [&](int k) { const double u = 2.0 * k / n - 1; return hi - sag * (1 - u * u); };
        const double x0 = -half + 2 * half * i / n, x1 = -half + 2 * half * (i + 1) / n;
        sheet(near, kNet, {x0, 0, lo}, {x1, 0, lo}, {x1, 0, top(i + 1)}, {x0, 0, top(i)}, black ? Rgb{0.05f, 0.05f, 0.05f} : kPaintWhite);
        near.bar("plastic", {x0, 0, top(i) - 0.03}, {x1, 0, top(i + 1) - 0.03}, 0.02, 0.06, kPaintWhite);
    }
}

void bench(Pen p, double x, double y, bool along, const Rgb& c, double l = 1.8) {
    const double a = along ? 0.36 : l, b = along ? l : 0.36;
    p.box("plastic", x, y, 0.40, a, b, 0.05, c);
    for (double e : {-1.0, 1.0}) p.box("steel", x + (along ? 0 : e * l * 0.4), y + (along ? e * l * 0.4 : 0), 0, along ? 0.32 : 0.05, along ? 0.05 : 0.32, 0.40, kGalvanised, false);
}

void tennis(Pen far, Pen near, const Thing& t) {
    const double k = t.length / 23.77, y = t.length / 2, x = 5.485 * k, s = 4.115 * k, sv = 6.40 * k;
    Brush b{far};
    b.rect(-x, -y, x, y);
    for (double e : {-1.0, 1.0}) {
        b.line(e * s, -y, e * s, y);
        b.line(-s, e * sv, s, e * sv);
        b.line(0, e * y, 0, e * (y - 0.1));
    }
    b.line(0, -sv, 0, sv);
    acrossNet(far, near, x + 0.91, 0.03, 1.07, 0.15, kGreenPost, true);
    near.bar("plastic", {0, 0, 0.02}, {0, 0, 0.92}, 0.05, 0.02, kPaintWhite, {0, 1, 0});
    if (t.width > 10 && t.height > 15) {  // room beside the court: the umpire's chair and benches
        const double u = x + 1.9;
        for (double e : {-1.0, 1.0}) for (double f : {-1.0, 1.0}) near.rod(kPaint, {u + e * 0.35, f * 0.35, 0}, {u + e * 0.22, f * 0.22, 1.85}, 0.022, kGreenPost, 5);
        near.box(kPaint, u, 0, 1.85, 0.5, 0.5, 0.05, kGreenPost);
        near.box(kPaint, u + 0.24, 0, 1.9, 0.04, 0.5, 0.55, kGreenPost);
        near.ladder({u - 0.36, 0, 0}, {u - 0.24, 0, 1.8}, {0, 1, 0}, {-1, 0, 0}, kGreenPost, false);
        for (double e : {-1.0, 1.0}) bench(near, u + 0.2, e * 2.6, true, kPale);
    }
}

void padel(Pen far, Pen near, const Thing& t) {
    const double k = std::min(t.length / 20, t.width / 10), y = 10 * k, x = 5 * k;
    const Rgb frame = t.groupPart(3) < 0.55 ? Rgb{0.03f, 0.03f, 0.035f} : t.groupPart(4) < 0.5 ? kBlue : kGreenPost;
    Brush b{far};
    for (double e : {-1.0, 1.0}) b.line(-x, e * 6.95 * k, x, e * 6.95 * k);
    b.line(0, -7.15 * k, 0, 7.15 * k);
    acrossNet(far, near, x - 0.06, 0.02, 0.92, 0.04, frame, true);
    auto post = [&](double px, double py, double h) { far.box(kPaint, px, py, 0, 0.08, 0.08, h, frame); };
    auto mesh = [&](const V3& a, const V3& c, double lo, double hi) {
        sheet(far, "wire_mesh#welded", {a[0], a[1], lo}, {c[0], c[1], lo}, {c[0], c[1], hi}, {a[0], a[1], hi}, tint(frame, 3));
        far.bar(kPaint, {a[0], a[1], hi}, {c[0], c[1], hi}, 0.05, 0.05, frame);
        if (lo > 1) far.bar(kPaint, {a[0], a[1], lo}, {c[0], c[1], lo}, 0.05, 0.05, frame);
    };
    auto pane = [&](const V3& a, const V3& c, double h) {
        sheet(far, kPane, {a[0], a[1], 0.02}, {c[0], c[1], 0.02}, {c[0], c[1], h}, {a[0], a[1], h}, {1, 1, 1});
        for (double z : {0.3, h - 0.3})
            for (const V3& q : {a, c}) near.fine().box("steel", q[0], q[1], z, 0.10, 0.10, 0.10, kGalvanised);
    };
    for (double e : {-1.0, 1.0}) {
        for (int i = 0; i < 5; ++i) {                                      // the back: glass 3 m high, mesh above
            pane({-x + 2 * x * i / 5, e * y, 0}, {-x + 2 * x * (i + 1) / 5, e * y, 0}, 3);
            post(-x + 2 * x * i / 5, e * (y + 0.05), 4);
        }
        post(x, e * (y + 0.05), 4);
        mesh({-x, e * y, 0}, {x, e * y, 0}, 3, 4);
        for (double s : {-1.0, 1.0}) {                                     // the sides: two steps of glass, mesh between, a door at the net
            pane({s * x, e * y, 0}, {s * x, e * (y - 2 * k), 0}, 3);
            pane({s * x, e * (y - 2 * k), 0}, {s * x, e * (y - 4 * k), 0}, 2);
            mesh({s * x, e * y, 0}, {s * x, e * (y - 2 * k), 0}, 3, 4);
            mesh({s * x, e * (y - 2 * k), 0}, {s * x, e * (y - 4 * k), 0}, 2, 3);
            mesh({s * x, e * (y - 4 * k), 0}, {s * x, e * 0.9, 0}, 0.03, 3);
            for (double q : {y - 2 * k, y - 4 * k, y - 6 * k, y - 8 * k, 0.9}) post(s * (x + 0.05), e * q, q > y - 3 * k ? 4 : 3);
        }
    }
}

void fronton(Pen far, Pen near, const Thing& t) {  // the front wall at the end of y, the long wall on its left
    const double L = t.length, W = t.width, H = std::min(10.0, L * 0.33), y = L / 2, x = W / 2, d = 0.4;
    const Rgb green{0.035f, 0.13f, 0.07f};
    far.box("plaster", -d / 2, y + d / 2, -0.4, W + d, d, H + 0.4, green);
    far.box("plaster", -x - d / 2, 0, -0.4, d, L, H * 0.85 + 0.4, green);
    far.box("concrete", -d / 2, y + d / 2, H, W + d + 0.1, d + 0.1, 0.08, kConcrete);
    far.box("concrete", -x - d / 2, -0.05, H * 0.85, d + 0.1, L, 0.08, kConcrete);
    far.box("steel", 0, y - 0.03, 0.9, W, 0.05, 0.10, kRed);               // the sheet the ball must pass over
    Brush b{far};
    b.w = 0.08;
    for (int i = 1; i < int(L / 3.5); ++i) {
        const double q = y - 3.5 * i;
        far.bar(kLine, {-x + 0.006, q, 0.05}, {-x + 0.006, q, i % 3 == 0 ? H * 0.8 : 1.1}, 0.08, 0.012, kPaintWhite, {0, 1, 0});
        if (i == 4 || i == 7) b.line(-x, q, x, q);
        near.text(std::to_string(i), {-x + 0.02, q, 2.0}, {0, -1, 0}, {0, 0, 1}, 0.6, kPaintWhite);
    }
    b.line(x, -y, x, y);
}

void court(Pen far, Pen near, const Thing& t) {
    const double L = t.length, W = t.width, y = L / 2;
    const std::string& d = t.design;
    if (d == "tennis") return tennis(far, near, t);
    if (d == "padel") return padel(far, near, t);
    if (d == "fronton") return fronton(far, near, t);
    Brush b{far};
    if (d == "football") {
        footballLines(b, L, W);
        const bool full = L > 75;
        if (t.content == "turf" && L > 88 && W > 50) {                    // two small pitches across the large one, as on most municipal grounds
            for (double e : {-1.0, 1.0}) {
                Pen q = far;
                q.o = far.at(0, e * L / 4, 0);
                q.x = far.y; q.y = {-far.x[0], -far.x[1]};
                Brush s{q, {0.62f, 0.50f, 0.10f}, 0.07, kMark * 0.75};
                const double hx = L / 4 - 1.5, hy = W / 2 - 1.2;
                s.rect(-hx, -hy, hx, hy);
                s.line(-hx, 0, hx, 0);
                s.arc(0, 0, 6, 0, 360);
                for (double f : {-1.0, 1.0}) { s.line(-10, f * hy, -10, f * (hy - 9)); s.line(10, f * hy, 10, f * (hy - 9)); s.line(-10, f * (hy - 9), 10, f * (hy - 9)); }
                Pen qf = q, qn{near.m, q};
                for (double f : {-1.0, 1.0}) if (t.part(int(5 + e + 3 * f)) < 0.7) goal(qf, qn, f * (hy + 1.05), f, 6, 2, 1.5, false);  // pushed off the pitch
            }
        }
        for (double s : {-1.0, 1.0}) goal(far, near, s * y, s, full ? 7.32 : 6, full ? 2.44 : 2, full ? 2.0 : 1.6, false);
        for (double s : {-1.0, 1.0}) for (double e : {-1.0, 1.0}) {       // corner flags
            near.rod("plastic", {e * W / 2, s * y, 0}, {e * W / 2, s * y, 1.5}, 0.015, kLineYellow, 5);
            sheet(near, "clothing", {e * W / 2, s * y, 1.15}, {e * W / 2 + 0.34, s * y + 0.1, 1.17}, {e * W / 2 + 0.34, s * y + 0.1, 1.47}, {e * W / 2, s * y, 1.5}, kRed);
            sheet(near, "clothing", {e * W / 2, s * y, 1.5}, {e * W / 2 + 0.34, s * y + 0.1, 1.47}, {e * W / 2 + 0.34, s * y + 0.1, 1.17}, {e * W / 2, s * y, 1.15}, kRed);
        }
    } else if (d == "rugby") {
        b.w = 0.1;
        b.rect(-W / 2, -y, W / 2, y);
        b.line(-W / 2, 0, W / 2, 0);
        for (double e : {-1.0, 1.0}) {
            b.line(-W / 2, e * (y - 22 * L / 100), W / 2, e * (y - 22 * L / 100));
            for (double x : {-2.8, 2.8}) far.column(kPaint, {x, e * y, 0}, {x, e * y, 11}, 0.07, 0.05, kPaintWhite, 8);
            far.rod(kPaint, {-2.8, e * y, 3}, {2.8, e * y, 3}, 0.05, kPaintWhite, 8);
            for (double x : {-2.8, 2.8}) near.box("plastic", x, e * y, 0, 0.45, 0.45, 2, kBlue);
        }
    } else if (d == "futsal" || d == "handball" || d == "multi") {
        hallLines(b, L, W);
        if (d == "multi") {
            Brush c = b;
            c.c = t.part(2) < 0.6 ? kLineYellow : kLineBlue;
            c.z = kMark * 0.75;
            basketLines(c, std::min(L, 28.0 * std::max(1.0, W / 15)), std::min(W, 15.0) * 0.97, 1.2);
        }
        for (double s : {-1.0, 1.0}) {
            goal(far, near, s * y, s, 3, 2, 1.0, true);
            if (d == "multi") basket(far, near, s * (y - 0.1), s, t.groupPart(2) < 0.5 ? kGalvanised : kBlue);
        }
    } else if (d == "basketball") {
        basketLines(b, L, W, 1.2);
        for (double s : {-1.0, 1.0}) basket(far, near, s * (y - 1.2), s, t.groupPart(2) < 0.5 ? kGalvanised : kGreenPost);
    } else if (d == "volleyball" || d == "beach_volleyball") {
        const bool beach = d == "beach_volleyball";
        const Rgb c = beach ? kBlue : kPaintWhite;
        if (beach) for (double e : {-1.0, 1.0}) {                          // ribbons on the sand
            near.bar("plastic", {e * W / 2, -y, 0.01}, {e * W / 2, y, 0.01}, 0.06, 0.02, c);
            near.bar("plastic", {-W / 2, e * y, 0.01}, {W / 2, e * y, 0.01}, 0.06, 0.02, c);
        } else {
            b.rect(-W / 2, -y, W / 2, y);
            b.line(-W / 2, 0, W / 2, 0);
            for (double e : {-1.0, 1.0}) b.line(-W / 2, e * y / 3, W / 2, e * y / 3);
        }
        acrossNet(far, near, W / 2 + 0.8, 1.43, 2.43, 0.03, beach ? kLineYellow : kGalvanised, false);
    }
}

void lightMast(Pen far, Pen near, const Thing& t) {
    const double H = t.height;
    const int n = std::clamp(int(t.length), 1, 12);
    const double r = 0.05 + H * 0.0065;
    far.column("steel", {0, 0, -0.2}, {0, 0, H}, r, r * 0.55, kGalvanised, 10);
    near.box("concrete", 0, 0, -0.2, r * 5, r * 5, 0.3, kConcrete);
    near.box(kPaint, 0, -r - 0.06, 0.8, 0.2, 0.12, 0.5, kGalvanised);
    const int rows = n > 3 ? 2 : 1, per = (n + rows - 1) / rows;
    const double gap = H > 12 ? 0.75 : 0.6, tilt = H > 12 ? -0.75 : -1.1;
    for (int j = 0, left = n; j < rows; ++j) {
        const double z = H - 0.1 - j * 0.75, w = (per - 1) * gap;
        far.bar("steel", {-w / 2 - 0.2, r + 0.03, z}, {w / 2 + 0.2, r + 0.03, z}, 0.08, 0.08, kGalvanised);
        for (int i = 0; i < per && left > 0; ++i, --left) far.flood({-w / 2 + i * gap, r + 0.28, z - 0.05}, {0, 1, tilt}, H > 12 ? 0.55 : 0.4, kLamp);
    }
    if (H > 12) near.ladder({0, -r - 0.05, 2.5}, {0, -r * 0.6 - 0.05, H - 1}, {1, 0, 0}, {0, -1, 0}, kGalvanised, false);
}

void dugout(Pen far, Pen near, const Thing& t) {  // a bench under a curved shell of clear plastic, open to the right (x)
    const double l = t.length, y = l / 2;
    const Rgb c = bright(t.look());
    std::vector<V3> rib = {{0.75, 0, 2.1}, {0.2, 0, 2.25}, {-0.4, 0, 2.1}, {-0.75, 0, 1.55}, {-0.8, 0, 0}};
    for (int i = 0; i <= 4; ++i) {
        std::vector<V3> r = rib;
        for (V3& q : r) q[1] = -y + l * i / 4;
        far.tube(kPaint, r, 0.03, kPaintWhite, 6);
    }
    for (size_t i = 0; i + 1 < rib.size(); ++i)
        sheet(far, kPane, {rib[i][0], -y, rib[i][2]}, {rib[i][0], y, rib[i][2]}, {rib[i + 1][0], y, rib[i + 1][2]}, {rib[i + 1][0], -y, rib[i + 1][2]}, {1, 1, 1});
    near.box("wood", -0.35, 0, 0.42, 0.4, l - 0.3, 0.05, {0.45f, 0.33f, 0.2f});
    for (int i = 0; i < int(l / 0.6); ++i) {
        const double q = -y + 0.45 + i * 0.6;
        near.box("plastic", -0.35, q, 0.47, 0.42, 0.44, 0.06, c);
        near.box("plastic", -0.55, q, 0.53, 0.05, 0.44, 0.34, c);
    }
}

void stand(Pen far, Pen near, const Thing& t) {  // rows of seats that look to the right (x)
    const double L = t.length, W = t.width, y = L / 2;
    const int rows = std::max(3, int(W / 0.85));
    const double deep = W / rows, rise = 0.42;
    const Rgb seat = bright(t.look() + 1), second = t.groupPart(6) < 0.5 ? kPaintWhite : seat;
    for (int i = 0; i < rows; ++i) far.box(kCourt, W / 2 - (i + 0.5) * deep, 0, -0.3, deep, L, 0.3 + 0.35 + i * rise, kConcrete, false);
    Pen f = near.fine();
    for (int i = 0; i < rows; ++i) {
        const double x = W / 2 - (i + 0.62) * deep, z = 0.35 + i * rise;
        const int n = int(L / 0.52);
        near.bar("plastic", {x - 0.18, -y + 0.1, z + 0.36}, {x - 0.18, y - 0.1, z + 0.36}, 0.04, 0.22, tint(seat, 0.8));
        for (int k = 0; k < n; ++k) {
            const double q = -y + 0.3 + k * 0.52;
            if (std::abs(q) < 0.65) continue;                             // the steps in the middle
            const Rgb& c = (k / 9) % 2 ? second : seat;
            f.box("plastic", x, q, z, 0.38, 0.42, 0.12, c, false);
            f.box("plastic", x - 0.19, q, z + 0.1, 0.05, 0.42, 0.36, c, false);
        }
        near.box("concrete", W / 2 - (i + 0.25) * deep, 0, z - 0.02, deep * 0.45, 1.1, rise * 0.5, kConcrete, false);
    }
    near.railing({{W / 2, -y, 0.35}, {W / 2, y, 0.35}}, kGalvanised, 2.0, 0.9);
    const double top = 0.35 + (rows - 1) * rise;
    near.railing({{-W / 2 + 0.05, -y, top}, {-W / 2 + 0.05, y, top}}, kGalvanised, 2.0, 1.05);
    for (double e : {-1.0, 1.0}) near.railing({{W / 2, e * (y - 0.03), 0.35}, {-W / 2, e * (y - 0.03), top}}, kGalvanised, 2.0, 1.05);
    if (t.design != "roofed") return;
    const int bays = std::max(2, int(L / 6));
    const double h = top + 3.4;
    for (int i = 0; i <= bays; ++i) {
        const double q = -y + 0.3 + (L - 0.6) * i / bays;
        far.bar(kPaint, {-W / 2 + 0.2, q, -0.2}, {-W / 2 + 0.2, q, h}, 0.22, 0.3, kPaintWhite, {0, 1, 0});
        far.bar(kPaint, {-W / 2 + 0.1, q, h}, {W / 2 + 0.4, q, h + 0.7}, 0.14, 0.34, kPaintWhite);
        near.rod("steel", {-W / 2 + 0.2, q, h - 1.6}, {W * 0.02, q, h + 0.1}, 0.05, kPaintWhite, 6);
    }
    for (double up : {0.2, 0.24}) {
        const V3 a{-W / 2 - 0.3, -y - 0.2, h + up}, b{W / 2 + 0.6, -y - 0.2, h + 0.72 + up}, c{W / 2 + 0.6, y + 0.2, h + 0.72 + up}, d{-W / 2 - 0.3, y + 0.2, h + up};
        if (up > 0.22) far.face("metal_sheet#clad", a, b, c, d, kPale); else far.face("metal_sheet#clad", d, c, b, a, kPale);
    }
    far.bar(kPaint, {W / 2 + 0.6, -y - 0.2, h + 0.9}, {W / 2 + 0.6, y + 0.2, h + 0.9}, 0.06, 0.3, seat);
}

// --- playgrounds --------------------------------------------------------------------------------------------------------
// A chute from (0, y0, z) down along y to the ground, w wide.
void chute(Pen far, Pen near, double x, double y0, double z, double run, double w, const Rgb& c) {
    std::vector<Pt> line = {{y0, z}, {y0 + 0.35, z - 0.03}, {y0 + run * 0.75, 0.42}, {y0 + run * 0.9, 0.30}, {y0 + run, 0.28}};
    for (size_t i = 0; i + 1 < line.size(); ++i) {
        far.bar("steel", {x, line[i][0], line[i][1]}, {x, line[i + 1][0], line[i + 1][1]}, w, 0.03, kGalvanised);
        for (double e : {-1.0, 1.0}) far.bar("plastic", {x + e * w / 2, line[i][0], line[i][1] + 0.10}, {x + e * w / 2, line[i + 1][0], line[i + 1][1] + 0.10}, 0.05, 0.24, c);
    }
    for (double e : {-1.0, 1.0}) near.rod("steel", {x + e * w * 0.4, y0 + run * 0.85, 0}, {x + e * w * 0.4, y0 + run * 0.85, 0.34}, 0.03, kGalvanised, 5);
}

void tower(Pen far, Pen near, const Thing& t) {
    const int k = t.look();
    const Rgb a = bright(k), b = bright(k + 1), c = bright(k + 2), wood{0.42f, 0.29f, 0.17f};
    const bool timber = t.groupPart(9) < 0.4;
    const std::string post = timber ? "wood" : kPaint;
    const Rgb pc = timber ? wood : c;
    auto deck = [&](double cy, double z, const Rgb& roof, bool top) {
        for (double e : {-1.0, 1.0}) for (double f : {-1.0, 1.0}) far.column(post, {e * 0.65, cy + f * 0.65, -0.2}, {e * 0.65, cy + f * 0.65, z + (top ? 2.1 : 1.0)}, 0.055, 0.055, pc, 8);
        far.box("wood", 0, cy, z - 0.07, 1.4, 1.4, 0.07, wood);
        if (top) {
            const double r = 1.05, h = z + 2.05;
            const V3 q[4] = {{-r, cy - r, h}, {r, cy - r, h}, {r, cy + r, h}, {-r, cy + r, h}};
            for (int s = 0; s < 4; ++s) {
                const V3 &u = q[s], &v = q[(s + 1) % 4], tip{0, cy, h + 0.85}, below{0, cy, h + 0.8};
                far.face("plastic", u, v, tip, tip, roof);
                far.face("plastic", v, u, below, below, tint(roof, 0.6));
            }
        }
    };
    deck(-1.7, 1.5, a, true);
    deck(0.9, 1.0, b, t.part(4) < 0.5);
    far.box("wood", 0, -0.4, 1.12, 0.9, 1.25, 0.06, wood);                 // the bridge
    for (double e : {-1.0, 1.0}) {
        near.railing({{e * 0.45, -1.05, 1.5}, {e * 0.45, 0.25, 1.05}}, pc, 0.45, 0.8);
        far.box("plastic", e * 0.66, -1.7, 1.55, 0.04, 1.2, 0.75, b);
        far.box("plastic", e * 0.66, 0.9, 1.05, 0.04, 1.2, 0.7, a);
    }
    chute(far, near, 0, 1.6, 1.0, 2.3, 0.5, a);
    if (t.part(5) < 0.6) {
        Pen q = far;                                                        // a second slide to the side
        q.o = far.at(0, -1.7, 0); q.x = far.y; q.y = {-far.x[0], -far.x[1]};
        // (its rails replace the panel of that side)
        chute(q, Pen{near.m, q}, 0, 0.7, 1.5, 2.6, 0.5, c);
    }
    for (int i = 0; i < 6; ++i) near.rod("steel", {-0.45, -2.42 - (5 - i) * 0.09, 0.2 + i * 0.25}, {0.45, -2.42 - (5 - i) * 0.09, 0.2 + i * 0.25}, 0.022, kGalvanised, 5);
    for (double e : {-1.0, 1.0}) near.rod(kPaint, {e * 0.45, -2.95, 0}, {e * 0.45, -2.38, 1.75}, 0.03, c, 6);
}

void swings(Pen far, Pen near, const Thing& t) {
    const Rgb a = bright(t.look()), b = bright(t.look() + 2);
    const double h = 2.35, y = 1.9;
    for (double e : {-1.0, 1.0}) for (double f : {-1.0, 1.0}) far.column(kPaint, {f * 1.05, e * (y + 0.1), -0.2}, {0, e * y, h}, 0.05, 0.05, a, 8);
    far.rod(kPaint, {0, -y - 0.1, h}, {0, y + 0.1, h}, 0.055, b, 8);
    for (int i = 0; i < 2; ++i) {
        const double q = -0.85 + 1.7 * i, sway = 0.25 * (t.part(10 + i) - 0.5);
        const bool baby = t.part(20 + i) < 0.4;
        for (double e : {-1.0, 1.0}) near.rod("steel", {0, q + e * 0.24, h - 0.04}, {sway, q + e * 0.21, 0.5}, 0.008, kGalvanised, 4);
        near.box("rubber", sway, q, 0.45, 0.2, 0.46, 0.04, kDark);
        if (baby) for (double e : {-1.0, 1.0}) { near.box("rubber", sway + e * 0.13, q, 0.49, 0.03, 0.40, 0.2, kDark); near.box("rubber", sway, q + e * 0.2, 0.49, 0.26, 0.03, 0.2, kDark); }
    }
}

void springer(Pen far, Pen near, const Thing& t) {
    const int k = int(t.part(1) * 6);
    const Rgb a = bright(k), b = bright(k + 2);
    std::vector<V3> coil;
    for (int i = 0; i <= 30; ++i) coil.push_back({0.09 * std::cos(i * 0.9), 0.09 * std::sin(i * 0.9), 0.02 + i * 0.012});
    near.tube("steel", coil, 0.014, kDark, 4);
    far.box("plastic", 0, 0, 0.38, 0.24, 0.62, 0.05, b);
    for (double e : {-1.0, 1.0}) {                                          // the two sides of the animal: neck and head
        far.bar("plastic", {e * 0.12, -0.42, 0.55}, {e * 0.12, 0.40, 0.55}, 0.03, 0.30, a);
        far.bar("plastic", {e * 0.12, 0.28, 0.66}, {e * 0.12, 0.46, 0.95}, 0.03, 0.22, a, {0, 1, 0});
        far.bar("plastic", {e * 0.12, 0.40, 0.95}, {e * 0.12, 0.66, 0.92}, 0.03, 0.17, a);
        near.box("plastic", e * 0.138, 0.50, 0.95, 0.01, 0.05, 0.05, kInk);
    }
    near.rod("steel", {-0.24, 0.30, 0.78}, {0.24, 0.30, 0.78}, 0.015, kPaintWhite, 5);
    near.rod("steel", {-0.24, 0.12, 0.34}, {0.24, 0.12, 0.34}, 0.015, kPaintWhite, 5);
}

void seesaw(Pen far, Pen near, const Thing& t) {
    const Rgb a = bright(t.look() + 1), b = bright(t.look());
    const double dip = t.part(3) < 0.5 ? 0.24 : -0.24, l = 1.55;
    far.box(kPaint, 0, 0, 0, 0.28, 0.3, 0.5, b);
    far.bar(kPaint, {0, -l, 0.55 - dip}, {0, l, 0.55 + dip}, 0.12, 0.09, a);
    for (double e : {-1.0, 1.0}) {
        const double z = 0.55 + e * dip;
        far.box("plastic", 0, e * (l - 0.2), z + 0.05, 0.3, 0.36, 0.05, b);
        near.rod("steel", {-0.2, e * (l - 0.5), z + 0.36}, {0.2, e * (l - 0.5), z + 0.36}, 0.016, kGalvanised, 5);
        near.rod("steel", {0, e * (l - 0.5), z}, {0, e * (l - 0.5), z + 0.36}, 0.02, kGalvanised, 5);
        near.wheel("rubber", {-0.06, e * (l - 0.1), 0.1}, {0.06, e * (l - 0.1), 0.1}, 0.12, kTyre, 10);
    }
}

void ropeNet(Pen far, Pen near, const Thing& t) {  // a pyramid of ropes on a mast
    const double H = 4.0, R = 3.0;
    const Rgb rope = t.part(2) < 0.6 ? kRed : kBlue;
    far.column(kPaint, {0, 0, -0.2}, {0, 0, H}, 0.07, 0.06, bright(t.look() + 1), 10);
    far.column(kPaint, {0, 0, H}, {0, 0, H + 0.12}, 0.13, 0.05, bright(t.look()), 10);
    const int n = 8, m = 6;
    auto at = [&](int i, int j) { const double f = 1 - double(j) / (m + 0.6); return polar(R * f, 2 * kPi * i / n, H * (1 - f)); };
    for (int i = 0; i < n; ++i) {
        far.rod("rubber", at(i, 0), {0, 0, H - 0.05}, 0.012, rope, 4);
        for (int j = 1; j < m; ++j) near.rod("rubber", at(i, j), at(i + 1, j), 0.010, rope, 4);
        for (int j = 1; j + 1 < m; ++j) near.rod("rubber", mul(add(at(i, j), at(i + 1, j)), 0.5), mul(add(at(i, j + 1), at(i + 1, j + 1)), 0.5), 0.009, rope, 4);
        far.column("concrete", {at(i, 0)[0], at(i, 0)[1], -0.1}, {at(i, 0)[0], at(i, 0)[1], 0.06}, 0.14, 0.12, kConcrete, 8);
    }
}

void carousel(Pen far, Pen near, const Thing& t) {
    const Rgb a = bright(t.look() + 1);
    far.lathe("metal_sheet", 0, 0, {{0.9, 0.06}, {0.9, 0.14}, {0, 0.14}}, a, 24);
    far.column("steel", {0, 0, 0.1}, {0, 0, 0.8}, 0.04, 0.04, kGalvanised, 8);
    near.lathe(kPaint, 0, 0, {{0.24, 0.72}, {0.24, 0.76}, {0.0, 0.76}}, bright(t.look()), 14);
    for (int i = 0; i < 4; ++i) {
        const double q = kPi * i / 2 + t.part(1);
        near.tube("steel", {polar(0.05, q, 0.75), polar(0.6, q, 0.75), polar(0.82, q, 0.6), polar(0.84, q, 0.14)}, 0.018, kPaintWhite, 6);
        near.box("plastic", 0.52 * std::cos(q + kPi / 4), 0.52 * std::sin(q + kPi / 4), 0.35, 0.3, 0.3, 0.05, bright(t.look() + 2));
    }
}

void slide(Pen far, Pen near, const Thing& t) {
    const Rgb a = bright(t.look());
    chute(far, near, 0, -0.9, 1.7, 3.2, 0.5, a);
    for (double e : {-1.0, 1.0}) {
        far.rod(kPaint, {e * 0.27, -2.2, 0}, {e * 0.27, -0.95, 1.7}, 0.03, a, 6);
        far.rod(kPaint, {e * 0.27, -0.9, -0.1}, {e * 0.27, -0.9, 2.4}, 0.03, a, 6);
        near.tube(kPaint, {{e * 0.27, -2.0, 0.9}, {e * 0.27, -1.0, 2.35}, {e * 0.27, -0.6, 2.3}}, 0.02, a, 5);
    }
    for (int i = 1; i < 7; ++i) near.rod("steel", {-0.27, -2.2 + 1.25 * i / 7, 1.7 * i / 7}, {0.27, -2.2 + 1.25 * i / 7, 1.7 * i / 7}, 0.02, kGalvanised, 5);
    far.rod(kPaint, {-0.27, -0.9, 2.4}, {0.27, -0.9, 2.4}, 0.03, a, 6);
}

void house(Pen far, Pen near, const Thing& t) {
    const Rgb a = bright(t.look()), b = bright(t.look() + 2), wood{0.42f, 0.29f, 0.17f};
    for (double e : {-1.0, 1.0}) for (double f : {-1.0, 1.0}) far.box("wood", e * 0.7, f * 0.7, -0.1, 0.09, 0.09, 1.5, wood);
    far.box("plastic", 0, 0.7, 0.0, 1.3, 0.03, 0.55, a);
    far.box("plastic", -0.7, 0, 0.0, 0.03, 1.3, 1.3, a);
    far.box("plastic", 0.7, 0, 0.0, 0.03, 1.3, 0.55, b);
    near.box("wood", 0.72, 0, 0.55, 0.3, 1.3, 0.04, wood);
    const double r = 0.95, z = 1.4;
    for (double e : {-1.0, 1.0}) {
        const V3 p{e * r, -r, z}, q{e * r, r, z}, k{0, r, z + 0.7}, l{0, -r, z + 0.7};
        if (e > 0) { far.face("plastic", p, q, k, l, b); far.face("plastic", l, k, q, p, tint(b, 0.6)); }
        else { far.face("plastic", q, p, l, k, b); far.face("plastic", k, l, p, q, tint(b, 0.6)); }
    }
    near.box("wood", -0.35, 0, 0.32, 0.3, 1.2, 0.04, wood);
}

void playBars(Pen far, Pen near, const Thing& t) {
    const Rgb a = bright(t.look() + 3);
    const double y[4] = {-1.95, -0.65, 0.65, 1.95}, h[3] = {1.0, 1.4, 1.9};
    for (int i = 0; i < 4; ++i) far.column(kPaint, {0, y[i], -0.2}, {0, y[i], h[std::min(2, i)] + 0.1}, 0.045, 0.045, a, 8);
    for (int i = 0; i < 3; ++i) near.rod("steel", {0, y[i], h[i]}, {0, y[i + 1], h[i]}, 0.018, kGalvanised, 6);
}

void tableTennis(Pen far, Pen near, const Thing& t) {
    const Rgb top = t.part(1) < 0.5 ? Rgb{0.03f, 0.13f, 0.09f} : Rgb{0.03f, 0.10f, 0.25f};
    far.box(kCourt, 0, 0, 0.70, 1.525, 2.74, 0.06, top);
    for (double e : {-1.0, 1.0}) far.box(kCourt, 0, e * 0.8, -0.05, 1.0, 0.18, 0.75, kConcrete);
    Brush b{near, kPaintWhite, 0.02, 0.762};
    b.rect(-0.752, -1.36, 0.752, 1.36);
    b.line(0, -1.36, 0, 1.36);
    near.box("steel", 0, 0, 0.76, 1.6, 0.012, 0.15, kGalvanised);
}

void gymItem(Pen far, Pen near, const Thing& t) {
    const Rgb a = t.groupPart(5) < 0.5 ? kGreenPost : t.groupPart(5) < 0.8 ? kBlue : kGalvanised, y = t.groupPart(6) < 0.5 ? kLineYellow : kGalvanised;
    const std::string& d = t.design;
    if (d == "bars") {
        for (double e : {-1.0, 1.0}) for (double f : {-1.0, 0.0, 1.0}) far.column(kPaint, {e * 0.55, f * 1.7, -0.2}, {e * 0.55, f * 1.7, f == 0 ? 2.4 : 2.1}, 0.045, 0.045, a, 8);
        for (double e : {-1.0, 1.0}) near.rod("steel", {e * 0.55, -1.7, 2.1}, {e * 0.55, 1.7, 2.1}, 0.02, y, 6);
        for (int i = 0; i < 7; ++i) near.rod("steel", {-0.55, -1.7 + i * 0.283 * 1.0, 2.1}, {0.55, -1.7 + i * 0.283, 2.1}, 0.017, y, 6);
        near.rod("steel", {-0.55, 0, 2.38}, {0.55, 0, 2.38}, 0.02, y, 6);
        return;
    }
    if (d == "bench") {
        far.bar("wood", {0, -0.9, 0.35}, {0, 0.9, 0.75}, 0.35, 0.05, {0.42f, 0.29f, 0.17f});
        for (double q : {-0.8, 0.8}) far.box(kPaint, 0, q, 0, 0.3, 0.06, q < 0 ? 0.35 : 0.7, a);
        return;
    }
    far.column(kPaint, {0, 0, -0.2}, {0, 0, d == "wheel" ? 1.5 : 1.35}, 0.055, 0.055, a, 10);
    far.column(kPaint, {0, 0, d == "wheel" ? 1.5 : 1.35}, {0, 0, d == "wheel" ? 1.55 : 1.4}, 0.06, 0.03, y, 10);
    if (d == "wheel") {
        for (double e : {-1.0, 1.0}) {
            std::vector<V3> r;
            for (int i = 0; i <= 14; ++i) r.push_back({e * 0.12, 0.32 * std::cos(i * kPi / 7), 1.2 + 0.32 * std::sin(i * kPi / 7)});
            near.tube("steel", r, 0.016, y, 5);
            near.rod("steel", {e * 0.12, -0.32, 1.2}, {e * 0.12, 0.32, 1.2}, 0.012, y, 4);
            near.rod("steel", {0, 0, 1.2}, {e * 0.12, 0, 1.2}, 0.03, a, 6);
        }
        return;
    }
    const double sw = 0.5 * (t.part(3) - 0.5);
    for (double e : {-1.0, 1.0}) {
        near.rod("steel", {e * 0.18, 0, 1.2}, {e * 0.22, sw * e, 0.25}, 0.025, y, 6);
        near.box("rubber", e * 0.22, sw * e, 0.2, 0.14, 0.34, 0.05, kDark);
        near.rod("steel", {e * 0.18, 0, 1.0}, {e * 0.3, 0.55 - sw * e, 1.45}, 0.02, y, 6);
    }
    near.rod("steel", {-0.22, 0, 1.2}, {0.22, 0, 1.2}, 0.035, a, 8);
    if (d == "press") { near.box("plastic", 0, -0.75, 0.5, 0.4, 0.4, 0.05, y); near.box("plastic", 0, -0.95, 0.55, 0.4, 0.05, 0.6, y); near.rod("steel", {0, 0, 0.35}, {0, -0.75, 0.5}, 0.03, a, 6); }
}

void skate(Pen far, Pen near, const Thing& t) {
    const double l = t.length, w = t.width, h = t.height, x = w / 2, y = l / 2;
    const Rgb c = tint(kConcrete, 0.75);
    auto wedge = [&](double y0, double y1, double z0, double z1) {          // a slab of ramp between two lines across, on the ground
        far.face(kCourt, {-x, y0, z0}, {x, y0, z0}, {x, y1, z1}, {-x, y1, z1}, c);
        far.face(kCourt, {x, y0, -0.1}, {x, y1, -0.1}, {x, y1, z1}, {x, y0, z0}, c);
        far.face(kCourt, {-x, y1, -0.1}, {-x, y0, -0.1}, {-x, y0, z0}, {-x, y1, z1}, c);
    };
    auto back = [&](double q, double z) { far.face(kCourt, {x, q, -0.1}, {-x, q, -0.1}, {-x, q, z}, {x, q, z}, c); };
    if (t.design == "rail") {
        far.rod("steel", {0, -y, 0.4}, {0, y, 0.4}, 0.03, kLineYellow, 8);
        for (double q : {-y + 0.3, 0.0, y - 0.3}) near.rod("steel", {0, q, 0}, {0, q, 0.4}, 0.025, kLineYellow, 6);
    } else if (t.design == "box") {
        far.box(kCourt, 0, 0, -0.1, w, l, 0.5, c);
        for (double e : {-1.0, 1.0}) near.bar("steel", {e * (x - 0.02), -y, 0.39}, {e * (x - 0.02), y, 0.39}, 0.05, 0.05, kGalvanised);
    } else if (t.design == "funbox") {
        wedge(-y, -y * 0.35, 0, h); wedge(-y * 0.35, y * 0.35, h, h); wedge(y * 0.35, y, h, 0);
        near.rod("steel", {0, -y * 0.3, h + 0.35}, {0, y * 0.3, h + 0.35}, 0.03, kGalvanised, 8);
        for (double e : {-1.0, 1.0}) near.rod("steel", {0, e * y * 0.25, h}, {0, e * y * 0.25, h + 0.35}, 0.025, kGalvanised, 6);
    } else if (t.design == "bank") {
        wedge(-y, y, 0, 1.0);
        back(y, 1.0);
    } else {                                                                // a quarter pipe rising along y
        const int n = 8;
        const double r = l * 0.72;
        double y0 = -y, z0 = 0;
        for (int i = 1; i <= n; ++i) {
            const double a = std::min(1.35, std::acos(std::max(-1.0, 1 - h / (r * 1.0)))) * i / n, yy = -y + r * std::sin(a), zz = r * (1 - std::cos(a));
            wedge(y0, yy, z0, zz);
            y0 = yy; z0 = zz;
        }
        near.rod("steel", {-x, y0, z0}, {x, y0, z0}, 0.03, kGalvanised, 8);
        wedge(y0, y, z0, z0);
        back(y, z0);
        near.railing({{-x, y0 + 0.1, z0}, {-x, y - 0.05, z0}, {x, y - 0.05, z0}, {x, y0 + 0.1, z0}}, kGalvanised, 1.2, 1.1);
    }
}

// --- golf and camping ----------------------------------------------------------------------------------------------------
void golf(Pen far, Pen near, const Thing& t) {
    if (t.design == "marker") { far.lathe("plastic", 0, 0, {{0.07, 0}, {0.08, 0.07}, {0.0, 0.13}}, kPaintWhite, 8, true); return; }
    far.rod("plastic", {0, 0, 0}, {0, 0, 2.2}, 0.015, kLineYellow, 5);
    near.lathe("plastic", 0, 0, {{0.054, 0.012}, {0.0, 0.012}}, kInk, 12);
    const V3 a{0.012, 0, 1.75}, b{0.55, 0.12, 1.78}, c{0.55, 0.12, 2.10}, d{0.012, 0, 2.17};
    far.face("clothing", a, b, c, d, kRed);
    far.face("clothing", d, c, b, a, kRed);
}

// A long body (caravan, van): the profile {y, z} from the front foot over the roof to the back foot, w wide.
void body(Pen& p, const std::string& mat, const std::vector<Pt>& prof, double w, const Rgb& c) {
    const double x = w / 2;
    for (size_t i = 0; i + 1 < prof.size(); ++i) p.face(mat, {x, prof[i][0], prof[i][1]}, {-x, prof[i][0], prof[i][1]}, {-x, prof[i + 1][0], prof[i + 1][1]}, {x, prof[i + 1][0], prof[i + 1][1]}, c);
    double my = 0, mz = 0;
    for (const Pt& q : prof) my += q[0] / double(prof.size()), mz += q[1] / double(prof.size());
    for (size_t i = 0; i < prof.size(); ++i) {
        const Pt &a = prof[i], &b = prof[(i + 1) % prof.size()];
        p.face(mat, {x, a[0], a[1]}, {x, b[0], b[1]}, {x, my, mz}, {x, my, mz}, c);
        p.face(mat, {-x, b[0], b[1]}, {-x, a[0], a[1]}, {-x, my, mz}, {-x, my, mz}, c);
    }
}
void window(Pen& p, double x, double y, double z, double l, double h) { p.box("glass", x, y, z, 0.03, l, h, kGlass); }

void camping(Pen far, Pen near, const Thing& t) {
    const std::string& d = t.design;
    const Rgb a = bright(std::atoi(t.colour.c_str()));
    if (d == "tent") {                                                      // a dome
        const Rgb c = t.part(3) < 0.5 ? a : Rgb{0.10f, 0.16f, 0.09f};
        far.lathe("clothing", 0, 0, {{1.25, 0.0}, {1.18, 0.35}, {0.95, 0.75}, {0.55, 1.08}, {0.0, 1.22}}, c, 12, true);
        near.face("clothing", {1.06, -0.45, 0.02}, {1.12, 0.45, 0.02}, {0.72, 0.18, 0.95}, {0.72, -0.18, 0.95}, tint(c, 0.35));
        near.tube("plastic", {{-1.27, 0, 0}, {-0.96, 0, 0.77}, {0, 0, 1.24}, {0.96, 0, 0.77}, {1.27, 0, 0}}, 0.01, kInk, 4);
        near.tube("plastic", {{0, -1.27, 0}, {0, -0.96, 0.77}, {0, 0, 1.25}, {0, 0.96, 0.77}, {0, 1.27, 0}}, 0.01, kInk, 4);
        return;
    }
    if (d == "big_tent") {                                                  // a tunnel tent with a porch
        const double y = t.length / 2, w = t.width / 2;
        const int n = 9;
        const Rgb c = t.part(3) < 0.5 ? Rgb{0.22f, 0.25f, 0.24f} : t.part(3) < 0.75 ? Rgb{0.05f, 0.13f, 0.19f} : Rgb{0.33f, 0.28f, 0.18f};
        const std::vector<Pt> run = {{-y, 0.25}, {-y * 0.7, 0.95}, {0, 1.0}, {y * 0.75, 1.0}, {y, 0.92}};
        for (size_t k = 0; k + 1 < run.size(); ++k)
            for (int i = 0; i < n; ++i) {
                auto q = [&](int j, const Pt& r) { const double s = kPi * j / n; return V3{w * std::cos(s), r[0], 2.0 * r[1] * std::sin(s)}; };
                far.face("clothing", q(i, run[k]), q(i, run[k + 1]), q(i + 1, run[k + 1]), q(i + 1, run[k]), k % 2 ? c : tint(c, 1.5));
            }
        for (int i = 0; i < n; ++i) {
            auto q = [&](int j, double k) { const double s = kPi * j / n; return V3{w * k * std::cos(s), y - 0.4, 1.9 * k * std::sin(s)}; };
            far.face("clothing", q(i, 1), {0, y - 0.4, 0}, {0, y - 0.4, 0}, q(i + 1, 1), tint(c, 0.4));
        }
        return;
    }
    if (d == "bungalow") {
        const double y = t.length / 2, x = t.width / 2;
        const Rgb wood{0.40f, 0.27f, 0.15f};
        far.box("wood", 0, -0.6, 0.35, t.width, t.length - 1.2, 2.4, wood);
        far.box("wood", 0, y - 0.6, 0.27, t.width, 1.2, 0.08, wood);
        for (double e : {-1.0, 1.0}) far.face("roof_tile", e > 0 ? V3{x + 0.3, -y - 0.3, 2.7} : V3{-x - 0.3, y + 0.3, 2.7}, e > 0 ? V3{x + 0.3, y + 0.3, 2.7} : V3{-x - 0.3, -y - 0.3, 2.7},
                                              e > 0 ? V3{0, y + 0.3, 3.7} : V3{0, -y - 0.3, 3.7}, e > 0 ? V3{0, -y - 0.3, 3.7} : V3{0, y + 0.3, 3.7}, {0.95f, 0.92f, 0.90f});
        for (double e : {-1.0, 1.0}) { far.face("wood", {-e * x, e > 0 ? y - 1.2 : -y, 2.7}, {-e * x, e > 0 ? y - 1.2 : -y, 2.7}, {e * x, e > 0 ? y - 1.2 : -y, 2.7}, {0, e > 0 ? y - 1.2 : -y, 3.65}, wood);
            far.box("wood", e * (x - 0.1), y - 0.1, 0, 0.12, 0.12, 2.7, wood); }
        near.box("wood", 0.8, y - 1.18, 0.35, 0.85, 0.05, 2.0, tint(wood, 0.6));
        near.box("glass", -1.0, y - 1.18, 1.1, 1.1, 0.05, 1.0, kGlass);
        return;
    }
    const bool van = d == "motorhome";
    const double w = 2.25, y = van ? 3.35 : 2.4;
    const Rgb white{0.78f, 0.78f, 0.75f};
    if (van) {
        far.box(kPaint, 0, -0.75, 0.45, w, 5.0, 2.35, white);
        body(far, kPaint, {{y, 0.45}, {y, 1.05}, {y - 0.75, 1.3}, {y - 1.35, 2.0}, {1.75, 2.0}, {1.75, 0.45}}, 1.95, white);
        far.box(kPaint, 0, 1.85, 2.05, w - 0.1, 1.2, 0.72, white);           // the bed over the cab
        near.face("glass", {-0.85, y - 0.74, 1.32}, {-0.85, y - 0.74, 1.32}, {0.85, y - 0.74, 1.32}, {0.0, y - 1.32, 1.98}, kGlass);
        far.face("glass", {0.86, y - 0.74, 1.33}, {-0.86, y - 0.74, 1.33}, {-0.80, y - 1.3, 1.98}, {0.80, y - 1.3, 1.98}, kGlass);
        for (double e : {-1.0, 1.0}) far.box("glass", e * 0.975, 2.0, 1.25, 0.03, 0.7, 0.6, kGlass);
    } else {
        body(far, kPaint, {{y, 0.45}, {y + 0.05, 1.3}, {y - 0.35, 2.45}, {-y + 0.35, 2.5}, {-y - 0.05, 1.3}, {-y, 0.45}}, w, white);
        near.bar("steel", {-0.5, y, 0.5}, {0, y + 1.1, 0.5}, 0.07, 0.09, kDark);
        near.bar("steel", {0.5, y, 0.5}, {0, y + 1.1, 0.5}, 0.07, 0.09, kDark);
        near.rod("steel", {0, y + 1.0, 0}, {0, y + 1.0, 0.6}, 0.03, kGalvanised, 6);
        far.box("glass", 0, y - 0.02, 1.35, 1.5, 0.1, 0.55, kGlass);
        if (t.part(4) < 0.7) {                                             // the awning
            const Rgb c = tint(a, 0.8);
            const double x0 = w / 2, x1 = x0 + 2.4;
            far.face("clothing", {x0, -1.7, 2.35}, {x1, -1.7, 2.0}, {x1, 1.7, 2.0}, {x0, 1.7, 2.35}, c);
            far.face("clothing", {x0, 1.7, 2.35}, {x1, 1.7, 2.0}, {x1, -1.7, 2.0}, {x0, -1.7, 2.35}, tint(c, 0.6));
            for (double e : {-1.7, 1.7}) near.rod("aluminium", {x1, e, 0}, {x1, e, 2.0}, 0.015, kGalvanised, 5);
            near.box("plastic", x0 + 1.4, 0.2, 0.68, 0.7, 1.1, 0.04, kPaintWhite);
            for (double e : {-1.0, 1.0}) { near.rod("steel", {x0 + 1.4, 0.2 + e * 0.45, 0}, {x0 + 1.4, 0.2 + e * 0.45, 0.68}, 0.02, kGalvanised, 4);
                near.box("plastic", x0 + 1.4, 0.2 + e * 0.95, 0.42, 0.45, 0.45, 0.04, a); near.box("plastic", x0 + 1.4, 0.2 + e * 1.17, 0.42, 0.45, 0.04, 0.5, a);
                for (double g : {-1.0, 1.0}) near.box("aluminium", x0 + 1.4 + g * 0.2, 0.2 + e * 0.95, 0, 0.03, 0.4, 0.42, kGalvanised); }
        }
    }
    for (double e : {-1.0, 1.0}) {
        const double x = e * (w / 2 + 0.005);
        window(far, x, -0.2 * y, 1.35, 1.2, 0.55);
        window(far, x, -0.75 * y, 1.35, 0.7, 0.5);
        near.box(kPaint, x, -0.3 * y, 0.85, 0.012, y * 1.5, 0.12, tint(a, 0.8));
        for (double q : van ? std::vector<double>{y - 0.95, -1.75} : std::vector<double>{0.0}) far.wheel("rubber", {e * (w / 2 - 0.28), q, 0.33}, {e * (w / 2 - 0.05), q, 0.33}, 0.33, kTyre, 14);
    }
    near.box(kPaint, w / 2 + 0.012, 0.42 * y * (van ? 0.2 : 1), 0.55, 0.02, 0.6, 1.8, tint(white, 0.85));
}

// --- bullrings -------------------------------------------------------------------------------------------------------------
void bullring(Pen far, Pen near, const Thing& t) {
    const double R = t.length;                                              // of the sand
    const Rgb wood{0.42f, 0.05f, 0.035f};
    const int n = std::max(24, int(R * 2.2));
    // the fence round the sand, 1.6 m, red with a white line, and its step
    far.lathe("wood", 0, 0, {{R + 0.04, 0}, {R + 0.04, 1.55}, {R - 0.04, 1.55}, {R - 0.04, 0}}, wood, n);
    near.lathe("wood", 0, 0, {{R + 0.055, 0.42}, {R + 0.055, 0.50}}, kPaintWhite, n);
    near.lathe("wood", 0, 0, {{R - 0.055, 0.50}, {R - 0.055, 0.42}}, kPaintWhite, n);
    for (double k : {R * 0.66, R * 0.78}) {                                 // the two circles on the sand
        Brush b{far};
        b.w = 0.10;
        b.arc(0, 0, k, 0, 360);
    }
    for (int i = 0; i < 4; ++i) {                                          // shelters in front of the fence
        const double a = kPi / 4 + i * kPi / 2;
        const V3 c = polar(R - 0.45, a, 0), s{-std::sin(a) * 0.8, std::cos(a) * 0.8, 0};
        far.bar("wood", add(sub(c, s), {0, 0, 0.8}), add(add(c, s), {0, 0, 0.8}), 0.07, 1.6, wood);
    }
    if (t.design != "stands") return;
    const double out = t.radius, in = R + 1.9, H = t.height, first = 2.1;
    const bool brick = t.groupPart(2) < 0.55;
    const Rgb wall = brick ? Rgb{0.36f, 0.14f, 0.075f} : kPaintWhite, trim = brick ? Rgb{0.62f, 0.55f, 0.42f} : Rgb{0.60f, 0.38f, 0.10f};
    const std::string mat = brick ? "brick" : "plaster";
    const int sides = std::max(32, int(out * 2));
    std::vector<Pt> steps = {{in, 0}, {in, first}};                         // seen from the sand: from the bottom outwards; a wall, then the rows
    const double roof = std::min(4.5, (out - in) * 0.3), back = out - roof;
    const int rows = std::max(3, int((back - in) / 0.75));
    const double rise = std::min(0.42, (H * 0.62 - first) / rows);
    for (int i = 0; i < rows; ++i) {
        const double z = first + i * rise, r = in + (back - in) * i / rows, r1 = in + (back - in) * (i + 1) / rows;
        steps.push_back({r1, z});
        if (i + 1 < rows) steps.push_back({r1, z + rise});
        (void)r;
    }
    std::vector<Pt> inner(steps.rbegin(), steps.rend());                    // (a profile that runs down is seen from inside)
    far.lathe("concrete", 0, 0, inner, {0.62f, 0.60f, 0.54f}, sides);
    const double deck = first + (rows - 1) * rise;
    far.lathe(mat, 0, 0, {{out - 0.5, deck}, {back, deck}}, trim, sides);
    far.lathe(mat, 0, 0, {{out - 0.5, H - 0.6}, {out - 0.5, deck}}, wall, sides);
    far.lathe(mat, 0, 0, {{out, -1.0}, {out, H}, {out - 0.5, H}}, wall, sides);
    far.lathe("roof_tile", 0, 0, {{out + 0.35, H - 0.05}, {back - 0.2, H - 1.0}}, {0.95f, 0.92f, 0.90f}, sides);
    far.lathe("wood", 0, 0, {{back - 0.2, H - 1.08}, {out + 0.35, H - 0.13}}, tint(wood, 0.6), sides);
    // arches in two storeys, pilasters and cornices
    const int bays = std::max(16, int(2 * kPi * out / 4.6));
    const double storey = H / 2;
    for (int s = 0; s < 2; ++s) {
        near.lathe(mat, 0, 0, {{out + 0.02, (s + 1) * storey - 0.35}, {out + 0.22, (s + 1) * storey - 0.2}, {out + 0.22, (s + 1) * storey}, {out, (s + 1) * storey}}, trim, sides);
        for (int i = 0; i < bays; ++i) {
            const double a = 2 * kPi * (i + 0.5) / bays, half = 1.15, z0 = s ? storey + 0.7 : 0.0, spring = z0 + storey * 0.48;
            const V3 c = polar(out + 0.05, a, 0), u{-std::sin(a), std::cos(a), 0};
            std::vector<V3> arch = {add(c, add(mul(u, -half), {0, 0, z0})), add(c, add(mul(u, half), {0, 0, z0}))};
            for (int k = 0; k <= 6; ++k) arch.push_back(add(c, add(mul(u, half * std::cos(kPi * k / 6)), {0, 0, spring + half * std::sin(kPi * k / 6)})));
            const V3 mid = add(c, {0, 0, spring});
            const Rgb dark = s ? Rgb{0.05f, 0.05f, 0.055f} : wood;
            for (size_t k = 0; k < arch.size(); ++k) far.face(s ? "glass" : "wood", arch[k], arch[(k + 1) % arch.size()], mid, mid, dark);
            Pen fine = near;
            for (int k = 0; k < 6; ++k) fine.bar(mat, arch[size_t(k) + 2], arch[size_t(k) + 3], 0.12, 0.22, trim, u);
            const double b = 2 * kPi * i / bays;
            fine.bar(mat, polar(out + 0.08, b, s * storey), polar(out + 0.08, b, (s + 1) * storey - 0.3), 0.45, 0.22, trim, {-std::sin(b), std::cos(b), 0});
            if (s) fine.bar("wood", polar(back, b, deck), polar(back, b, H - 1.1), 0.14, 0.14, wood, {-std::sin(b), std::cos(b), 0});  // the posts of the gallery
        }
    }
    near.railing(arc(in + 0.05, 0, 2 * kPi, first, first), kGalvanised, 2.4, 0.9);
}

}  // namespace

nlohmann::json paneMaterial() {
    return {{"name", kPane}, {"pbrMetallicRoughness", {{"baseColorFactor", {0.75, 0.88, 0.84, 0.16}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.05}}},
            {"alphaMode", "BLEND"}, {"doubleSided", true}, {"extras", {{"surface_material", "glass"}}}};
}
nlohmann::json lampMaterial() {
    auto m = lights::material({"light_sport", {1.0f, 0.97f, 0.90f}, 7.0, "sports/apron", {70, 70}, {}, {0, 0, 0}, "night", 4.0});
    m["name"] = kLamp;
    m["extras"]["surface_material"] = "light";
    return m;
}

double topOf(const Thing& t) {
    if (t.kind == "crane") return t.height + 7.5;
    if (t.kind == "court") return t.design == "rugby" ? 11 : t.design == "fronton" ? std::min(10.0, t.length * 0.33) + 0.1 : t.design == "padel" ? 4 : t.design == "basketball" || t.design == "multi" ? 3.95 : 2.5;
    if (t.kind == "stand") return t.design == "roofed" ? 8 : 4.5;
    return std::isfinite(t.height) && t.height > 0 ? t.height : 3.0;
}

void emitSports(Mesh& farMesh, Mesh& nearMesh, const Thing& t) {
    const Pen far{farMesh, t.p, t.ground, t.heading}, near{nearMesh, far};
    static const std::map<std::string, void (*)(Pen, Pen, const Thing&)> kinds = {
        {"court", court}, {"light_mast", lightMast}, {"dugout", dugout}, {"stand", stand}, {"gym", gymItem}, {"skate", skate}, {"golf", golf}, {"camp", camping}, {"bullring", bullring}};
    static const std::map<std::string, void (*)(Pen, Pen, const Thing&)> play = {
        {"tower", tower}, {"swings", swings}, {"springer", springer}, {"seesaw", seesaw}, {"net", ropeNet}, {"carousel", carousel}, {"slide", slide}, {"house", house},
        {"bars", playBars}, {"table_tennis", tableTennis}};
    if (t.kind == "play") { if (const auto it = play.find(t.design); it != play.end()) it->second(far, near, t); }
    else if (const auto it = kinds.find(t.kind); it != kinds.end()) it->second(far, near, t);
}

}  // namespace st::grounds
