// tiler horizon, tiler horizon_water: the land and the water around the area, out to where the haze takes it.
//
// The build step horizon leaves a few nested levels of coarse rasters (norm/horizon/<n>_*.tif, the finest first), fitted to
// the area's own ground and photo. Here they become one quadtree of ground tiles like the terrain's, finer near the area,
// with the area itself cut out along the same polygon as the layers terrain and water: nothing overlaps.
//
// The sea is part of horizon_water, at the height the layer water gives it and named "coastline" like there, so a client
// draws both as one sea. Lakes and reservoirs follow in the tiles near enough to tell them from their photo. The ground keeps
// under both: it never shows through, however coarse its mesh.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>

#include <gdal_priv.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "ground_tile.hpp"
#include "mask.hpp"
#include "rtin.hpp"
#include "water_material.hpp"
#include "workspace.hpp"

namespace st {

namespace {

enum : uint8_t { kLand = 0, kSea = 1, kLake = 2, kRiver = 3 };  // as the build step writes them
constexpr double kOverLow = 0.5;   // m: how close the mesh keeps to land hardly above the sea
constexpr double kLowLand = 1.0;   // m: next to the sea no land is lower than this above it, or the sea's edge would cover it
constexpr double kShoreDepth = 6.0;  // m: where the mask has the last cell of sea the ground is this deep, so the coast runs smoothly between cells
constexpr double kLakeBed = 3.0;   // m under the surface

// One raster, whole, in memory: every tile reads it, and the largest has some ten million cells.
template <class T>
struct Grid {
    int w = 0, h = 0, bands = 1;
    double x0 = 0, y0 = 0, dx = 0, dy = 0;  // degrees; row 0 = north, dy > 0
    std::vector<T> v;                       // band after band

    static Grid load(const fs::path& p) {
        Grid g;
        GDALDataset* ds = GDALDataset::FromHandle(GDALOpen(p.string().c_str(), GA_ReadOnly));
        if (!ds) throw std::runtime_error("cannot read " + p.string());
        g.w = ds->GetRasterXSize(); g.h = ds->GetRasterYSize(); g.bands = ds->GetRasterCount();
        double t[6];
        ds->GetGeoTransform(t);
        g.x0 = t[0]; g.dx = t[1]; g.y0 = t[3]; g.dy = -t[5];
        g.v.resize(size_t(g.w) * g.h * g.bands);
        const GDALDataType type = std::is_same_v<T, float> ? GDT_Float32 : GDT_Byte;
        const CPLErr err = ds->RasterIO(GF_Read, 0, 0, g.w, g.h, g.v.data(), g.w, g.h, type, g.bands, nullptr, 0, 0, 0);
        GDALClose(ds);
        if (err != CE_None) throw std::runtime_error("cannot read " + p.string());
        return g;
    }
    double cellM() const { return dy * 111320.0; }
    bool covers(double lon, double lat) const { return lon >= x0 && lon <= x0 + w * dx && lat <= y0 && lat >= y0 - h * dy; }
    T nearest(double lon, double lat, int band = 0) const {
        const int x = std::clamp(int((lon - x0) / dx), 0, w - 1), y = std::clamp(int((y0 - lat) / dy), 0, h - 1);
        return v[(size_t(band) * h + y) * w + x];
    }
    double bilinear(double lon, double lat, int band = 0) const {
        const double fx = std::clamp((lon - x0) / dx - 0.5, 0.0, w - 1.0), fy = std::clamp((y0 - lat) / dy - 0.5, 0.0, h - 1.0);
        const int x = std::min(int(fx), w - 2), y = std::min(int(fy), h - 2);
        const double tx = fx - x, ty = fy - y;
        const T* p = &v[(size_t(band) * h + y) * w + x];
        return (p[0] * (1 - tx) + p[1] * tx) * (1 - ty) + (p[w] * (1 - tx) + p[w + 1] * tx) * ty;
    }
};

// The levels of one kind of raster, finest first; each covers the ones before it.
template <class T>
struct Levels {
    std::vector<Grid<T>> g;
    // The coarsest that still resolves `res` metres at this place, else the finest there is; null beyond the last.
    const Grid<T>* at(double lon, double lat, double res) const {
        for (size_t i = g.size(); i-- > 0;)
            if (g[i].cellM() <= res * 1.05 && g[i].covers(lon, lat)) return &g[i];
        for (auto& l : g)
            if (l.covers(lon, lat)) return &l;
        return nullptr;
    }
};

// The mask's sea, blurred a little: its half-way line is a coast without the steps of the cells.
Grid<uint8_t> softSea(const Grid<uint8_t>& water) {
    Grid<uint8_t> out = water;
    std::vector<uint8_t>& v = out.v;
    const int w = out.w, h = out.h;
    for (auto& x : v) x = x == kSea ? 255 : 0;
    std::vector<uint8_t> t(v.size());
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = &v[size_t(y) * w];
                t[size_t(y) * w + x] = uint8_t((p[std::max(0, x - 1)] + 2 * p[x] + p[std::min(w - 1, x + 1)] + 2) / 4);
            }
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                v[size_t(y) * w + x] = uint8_t((t[size_t(std::max(0, y - 1)) * w + x] + 2 * t[size_t(y) * w + x] + t[size_t(std::min(h - 1, y + 1)) * w + x] + 2) / 4);
    }
    return out;
}

struct Data {
    Levels<float> height;
    Levels<uint8_t> water, sea, photo, classes;  // sea: its share (0 to 255) of the cells around
    Grid<float> geoid;
    GeoRect reach{};

    static bool there(const Workspace& ws) { return fs::exists(ws.root / "norm" / "horizon" / "0_height.tif"); }
    static Data load(const Workspace& ws) {
        const fs::path dir = ws.root / "norm" / "horizon";
        Data d;
        for (int i = 0; fs::exists(dir / (std::to_string(i) + "_height.tif")); ++i) {
            const std::string n = std::to_string(i);
            d.height.g.push_back(Grid<float>::load(dir / (n + "_height.tif")));
            d.water.g.push_back(Grid<uint8_t>::load(dir / (n + "_water.tif")));
            d.sea.g.push_back(softSea(d.water.g.back()));
            d.photo.g.push_back(Grid<uint8_t>::load(dir / (n + "_photo.tif")));
            d.classes.g.push_back(Grid<uint8_t>::load(dir / (n + "_classes.tif")));
        }
        d.geoid = Grid<float>::load(dir / "geoid.tif");
        const Grid<float>& l = d.height.g.back();
        d.reach = {l.x0, l.y0 - l.h * l.dy, l.x0 + l.w * l.dx, l.y0};
        return d;
    }
};

// The tiles: down to the level whose texels match the rasters of the ring they lie in.
struct Plan {
    std::vector<std::vector<TileId>> levels;  // [z - first]
    int first = 0;
    std::vector<TileId> all;
};

double distanceM(const GeoRect& a, const GeoRect& b) {
    const double lat = (b.south + b.north) / 2;
    const double dx = std::max({0.0, a.west - b.east, b.west - a.east}) * 111320.0 * std::cos(lat * kDeg);
    const double dy = std::max({0.0, a.south - b.north, b.south - a.north}) * 111320.0;
    return std::hypot(dx, dy);
}

Plan planTiles(const Data& d, const GeoRect& area, const AreaMask& mask, int tex) {
    // the photo's level i ends where level i + 1 takes over
    auto finest = [&](double dist) {
        double cell = d.photo.g.back().cellM();
        for (auto& l : d.photo.g) {
            const double half = std::min((area.west - l.x0) * std::cos(area.south * kDeg), l.y0 - area.north) * 111320.0;
            if (dist < 0.9 * half) { cell = l.cellM(); break; }
        }
        int z = 0;
        while (tileHeightM(z) / tex > 1.2 * cell) ++z;
        return z;
    };
    Plan p;
    while (tilesCovering(p.first + 1, d.reach).size() <= 12) ++p.first;
    auto wanted = [&](const TileId& t) {
        const GeoRect r = tileRect(t);
        if (!d.reach.intersects(r)) return false;
        return !mask.edgesNear(r).empty() || mask.kept((r.west + r.east) / 2, (r.south + r.north) / 2);
    };
    std::vector<TileId> cur;
    for (auto& t : tilesCovering(p.first, d.reach)) if (wanted(t)) cur.push_back(t);
    for (int z = p.first; !cur.empty(); ++z) {
        p.levels.push_back(cur);
        p.all.insert(p.all.end(), cur.begin(), cur.end());
        std::vector<TileId> next;
        for (auto& t : cur)
            if (z < finest(distanceM(tileRect(t), area)))
                for (auto& c : t.children()) if (wanted(c)) next.push_back(c);  // (all four: they replace their parent)
        cur = std::move(next);
    }
    return p;
}

// The surface of one tile on an n x n grid, row 0 = north.
struct Relief {
    int n = 0;
    std::vector<float> h;        // ellipsoidal; NaN beyond the data. Lakes: their bed
    std::vector<uint8_t> water;  // kLand, kSea, kLake
    std::vector<float> top;      // the water's surface, where there is water
    bool sea = false, lake = false;
};

Relief relief(const Data& d, const GeoRect& r, int n, bool lakes, bool rivers) {
    Relief o;
    o.n = n;
    const size_t nn = size_t(n) * n;
    o.h.assign(nn, NAN); o.water.assign(nn, kLand); o.top.assign(nn, NAN);
    const double dLon = r.width() / (n - 1), dLat = r.height() / (n - 1), res = dLat * 111320.0;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const size_t k = size_t(j) * n + i;
            const double lon = r.west + i * dLon, lat = r.north - j * dLat;
            const Grid<float>* g = d.height.at(lon, lat, res);
            if (!g) continue;
            o.h[k] = float(g->bilinear(lon, lat));
            if (const double sea = d.sea.at(lon, lat, res)->bilinear(lon, lat) / 255.0; sea > 0.01) {
                // from the last land over the middle of the coast, where the mesh cuts the surface, down to the floor
                const double N = d.geoid.bilinear(lon, lat), t = 1 - 2 * sea;
                o.h[k] = float(t > 0 ? N + t * std::max(kLowLand, g->nearest(lon, lat) - N) : N + t * kShoreDepth);
                if (sea > 0.05) { o.water[k] = kSea; o.top[k] = float(N); o.sea = true; }
                continue;
            }
            const uint8_t what = d.water.at(lon, lat, res)->nearest(lon, lat);
            if ((what == kLake && lakes) || (what == kRiver && rivers)) {
                o.water[k] = kLake; o.top[k] = g->nearest(lon, lat); o.lake = true;
                o.h[k] = float(o.top[k] - kLakeBed);
            }
        }
    return o;
}

// The ground next to the area takes the area's own height on the seam.
void joinSeam(std::vector<MaskVertex>& vs, const std::vector<MaskSeg>& segs, const Projector& proj, DemCache& dem) {
    for (MaskVertex& v : vs) {
        if (!onSegments(segs, v.lon, v.lat)) continue;
        double x = v.lon, y = v.lat;
        proj.toUtm(x, y);
        if (const double h = dem.bed(x, y); std::isfinite(h)) v.h = h;
    }
}

int gridOf(int z) { return z >= 13 ? 129 : 257; }

struct Making {
    const HorizonOptions& o;
    const Workspace& ws;
    const Data& data;
    const AreaMask& mask;
    fs::path dir;
    GeoRect area;
    double meshErrorAt(int z) const {  // about as much as a texel of its photo sees
        return std::clamp(tileHeightM(z) / o.tex * o.meshTexels * (z >= 12 ? 0.5 : 1.0), 1.0, 60.0);
    }
    double errorAt(int z, double lat) const {
        return std::max(meshErrorAt(z), std::max(tileHeightM(z), tileWidthM(z, lat)) / o.tex * o.texelError);
    }
    // The mask's edges near a tile; false when nothing of the tile is left.
    bool near(const GeoRect& r, std::vector<MaskSeg>& segs) const {
        segs = mask.edgesNear(r);
        return !segs.empty() || mask.kept((r.west + r.east) / 2, (r.south + r.north) / 2);
    }
};

TileResult groundTile(const Making& m, const TileId& t, const Rtin& rtin, const Projector& proj, DemCache& dem) {
    const GeoRect r = tileRect(t);
    GroundTile g;
    g.id = t;
    if (!m.near(r, g.segs)) return {};
    const int n = gridOf(t.z);
    Relief f = relief(m.data, r, n, t.z >= m.o.lakeLevel, t.z >= m.o.riverLevel);
    if (f.sea && std::find(f.water.begin(), f.water.end(), kLand) == f.water.end()) return {};  // open sea: nobody sees its floor
    double err = m.meshErrorAt(t.z);
    if (t.z >= 11 && distanceM(r, m.area) < m.o.townsM) err = std::min(err, 2.5);  // houses stand on it (around.cpp)
    std::vector<float> up, both;
    if (f.sea || f.lake) {
        up.assign(f.h.size(), 1.f);
        both.assign(f.h.size(), 1.f);
        for (size_t k = 0; k < f.h.size(); ++k) {
            if (!std::isfinite(f.h[k])) continue;
            if (f.water[k] == kLake) up[k] = float(std::max(1.0, err / kLakeBed * 1.5));  // it stays under the water
            else if (f.sea) {
                const double N = m.data.geoid.bilinear(r.west + r.width() * double(k % n) / (n - 1), r.north - r.height() * double(k / n) / (n - 1));
                // and low land over it; the coast lies where the two meet
                if (f.h[k] > N - 0.9 * kShoreDepth && f.h[k] < N + err + kLowLand) both[k] = float(std::max(1.0, err / kOverLow));
                else if (f.water[k] == kSea) up[k] = float(std::max(1.0, err / kLakeBed * 1.5));
            }
        }
    }
    std::vector<uint8_t> valid;
    markHoles(f.h, valid);
    const Rtin::Mesh mesh = rtin.build(f.h, float(err), up.empty() ? nullptr : &up, both.empty() ? nullptr : &both);
    std::vector<int64_t> index(mesh.vertices.size() / 2, -1);
    auto cell = [&](uint32_t v) { return size_t(mesh.vertices[2 * v + 1]) * n + mesh.vertices[2 * v]; };
    for (size_t i = 0; i < mesh.triangles.size(); i += 3) {
        const uint32_t* q = &mesh.triangles[i];
        if (!valid[cell(q[0])] || !valid[cell(q[1])] || !valid[cell(q[2])]) continue;
        for (int k = 0; k < 3; ++k) {
            const uint32_t v = q[k];
            if (index[v] < 0) {
                index[v] = int64_t(g.vs.size());
                g.vs.push_back({r.west + mesh.vertices[2 * v] * r.width() / (n - 1), r.north - mesh.vertices[2 * v + 1] * r.height() / (n - 1), f.h[cell(v)]});
            }
            g.tris.push_back(uint32_t(index[v]));
        }
    }
    if (!g.segs.empty() && !g.tris.empty()) {
        clipMesh(m.mask, g.segs, g.vs, g.tris);
        joinSeam(g.vs, g.segs, proj, dem);
    }
    if (g.tris.empty()) return {};
    g.skirt = 3 * err + 10;

    // pictures: means over the cells under a texel
    g.tex = m.o.tex; g.classTex = m.o.classTex; g.normalPx = m.o.normalPx;
    g.jpegQuality = m.o.jpegQuality; g.ktx2 = Compression::ktx2;
    g.rgb.resize(size_t(g.tex) * g.tex * 3);
    const double px = r.height() / g.tex, py = r.width() / g.tex, res = px * 111320.0;
    for (int y = 0; y < g.tex; ++y)
        for (int x = 0; x < g.tex; ++x) {
            const double lon = r.west + (x + 0.5) * py, lat = r.north - (y + 0.5) * px;
            const Grid<uint8_t>* p = m.data.photo.at(lon, lat, res);
            if (!p) continue;
            const int s = std::clamp(int(std::lround(res / p->cellM())), 1, 4);
            for (int c = 0; c < 3; ++c) {
                double sum = 0;
                for (int b = 0; b < s; ++b)
                    for (int a = 0; a < s; ++a) sum += p->bilinear(lon + ((a + 0.5) / s - 0.5) * py, lat - ((b + 0.5) / s - 0.5) * px, c);
                g.rgb[(size_t(y) * g.tex + x) * 3 + c] = uint8_t(std::lround(sum / (s * s)));
            }
        }
    g.cls.resize(size_t(g.classTex) * g.classTex);
    for (int y = 0; y < g.classTex; ++y)
        for (int x = 0; x < g.classTex; ++x) {
            const double lon = r.west + (x + 0.5) * r.width() / g.classTex, lat = r.north - (y + 0.5) * r.height() / g.classTex;
            if (const Grid<uint8_t>* p = m.data.classes.at(lon, lat, r.height() / g.classTex * 111320.0)) g.cls[size_t(y) * g.classTex + x] = p->nearest(lon, lat);
        }
    if (g.normalPx > 0) g.normals = normalMap(r, t.z, g.normalPx, relief(m.data, r, g.normalPx + 1, false, false).h);
    return writeGroundTile(g, m.ws, m.dir);
}

// The water of a tile: every triangle of a simplified grid that touches any. The land around stands over its edge.
struct Sheet {
    std::vector<MaskVertex> vs;
    std::vector<uint32_t> tris;
};
Sheet sheet(const Relief& f, const GeoRect& r, uint8_t what, const Rtin& rtin, const Making& m, const std::vector<MaskSeg>& segs) {
    constexpr float kWall = 1e4f;  // land: the mesh is as fine as the grid along the water's edge
    Sheet s;
    const int n = f.n;
    const double dLon = r.width() / (n - 1), dLat = r.height() / (n - 1);
    const double mx = dLon * 111320.0 * std::cos((r.south + r.north) / 2 * kDeg), my = dLat * 111320.0;
    std::vector<float> field(f.top);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const size_t k = size_t(j) * n + i;
            if (f.water[k] != what) { field[k] = kWall; continue; }
            // (a long flat triangle dips under the round sea)
            field[k] -= float(((i - n / 2) * mx * (i - n / 2) * mx + (j - n / 2) * my * (j - n / 2) * my) / (2 * kA));
        }
    const Rtin::Mesh mesh = rtin.build(field, float(std::max(0.02, r.height() * 111320.0 / (what == kSea ? 1e5 : 2e4))));
    std::vector<int64_t> index(mesh.vertices.size() / 2, -1);
    auto level = [&](int i, int j) {  // of the water here, or beside it
        if (what == kSea) return m.data.geoid.bilinear(r.west + i * dLon, r.north - j * dLat);
        double h = 0;
        int count = 0;
        for (int ring = 0; ring <= 2 && !count; ++ring)
            for (int y = std::max(0, j - ring); y <= std::min(n - 1, j + ring); ++y)
                for (int x = std::max(0, i - ring); x <= std::min(n - 1, i + ring); ++x)
                    if (const size_t k = size_t(y) * n + x; f.water[k] == what) { h += f.top[k]; ++count; }
        return h / std::max(count, 1);
    };
    for (size_t t = 0; t < mesh.triangles.size(); t += 3) {
        const uint32_t* q = &mesh.triangles[t];
        auto wet = [&](uint32_t v) { return f.water[size_t(mesh.vertices[2 * v + 1]) * n + mesh.vertices[2 * v]] == what; };
        if (!wet(q[0]) && !wet(q[1]) && !wet(q[2])) continue;
        for (int k = 0; k < 3; ++k) {
            int64_t& v = index[q[k]];
            if (v < 0) {
                const int i = mesh.vertices[2 * q[k]], j = mesh.vertices[2 * q[k] + 1];
                v = int64_t(s.vs.size());
                s.vs.push_back({r.west + i * dLon, r.north - j * dLat, level(i, j) + m.o.surfaceOffset});
            }
            s.tris.push_back(uint32_t(v));
        }
    }
    if (!segs.empty() && !s.tris.empty()) clipMesh(m.mask, segs, s.vs, s.tris);
    // The neighbour can be a coarser tile, whose edge runs a little higher or lower: a strip hangs down from the edges where the
    // sheet is cut, at the tile's sides and at the area, so that no gap shows between them. (The shore is under the land.)
    // It also reaches a few metres under the neighbour: two outlines of the area can differ by a hand's breadth.
    struct Side { int uses = 0; uint32_t third = 0; };
    std::map<std::pair<uint32_t, uint32_t>, Side> sides;
    for (size_t t = 0; t < s.tris.size(); t += 3)
        for (int k = 0; k < 3; ++k) {
            Side& side = sides[std::minmax(s.tris[t + k], s.tris[t + (k + 1) % 3])];
            ++side.uses;
            side.third = s.tris[t + (k + 2) % 3];
        }
    auto cut = [&](const MaskVertex& a, const MaskVertex& b) {
        const double ax = (a.lon - r.west) / dLon, ay = (r.north - a.lat) / dLat, bx = (b.lon - r.west) / dLon, by = (r.north - b.lat) / dLat;
        auto near = [](double u, double v) { return std::abs(u - v) < 1e-3; };
        for (const double side : {0.0, double(n - 1)})
            if ((near(ax, side) && near(bx, side)) || (near(ay, side) && near(by, side))) return true;
        auto whole = [&](double u) { return near(u, std::round(u)); };
        return !(whole(ax) && whole(ay) && whole(bx) && whole(by));
    };
    const double depth = 1.0 + 6 * r.height() * 111320.0 / (what == kSea ? 1e5 : 2e4);
    constexpr double kUnder = 6.0;  // metres
    const double lonM = 111320.0 * std::cos((r.south + r.north) / 2 * kDeg), latM = 111320.0;
    std::map<uint32_t, uint32_t> below;
    auto under = [&](uint32_t v, double x, double y) {  // (x, y): away from the sheet; at a corner both ways
        const auto [it, fresh] = below.try_emplace(v, uint32_t(s.vs.size()));
        if (fresh) { MaskVertex w = s.vs[v]; w.h -= depth; s.vs.push_back(w); }
        MaskVertex& w = s.vs[it->second];
        const double dx = (w.lon - s.vs[v].lon) * lonM, dy = (w.lat - s.vs[v].lat) * latM;
        if (dx * x + dy * y < 0.9 * kUnder) { w.lon += x * kUnder / lonM; w.lat += y * kUnder / latM; }
        return it->second;
    };
    for (const auto& [edge, side] : sides) {
        const auto [a, b] = edge;
        if (side.uses != 1 || !cut(s.vs[a], s.vs[b])) continue;
        const double ex = (s.vs[b].lon - s.vs[a].lon) * lonM, ey = (s.vs[b].lat - s.vs[a].lat) * latM, len = std::hypot(ex, ey);
        if (len < 1e-3) continue;
        const double tx = (s.vs[side.third].lon - s.vs[a].lon) * lonM, ty = (s.vs[side.third].lat - s.vs[a].lat) * latM;
        const double turn = (tx * ey - ty * ex) > 0 ? -1.0 : 1.0;
        const uint32_t c = under(a, turn * ey / len, -turn * ex / len), d = under(b, turn * ey / len, -turn * ex / len);
        s.tris.insert(s.tris.end(), {a, b, d, a, d, c});
    }
    return s;
}

// Every sheet its own file: a client gives a whole file of sea to its sea.
std::vector<uint8_t> sheetGlb(const Sheet& s, bool sea, double offset, const Workspace& ws, const Projector& proj, const std::array<double, 2>& uvOrigin) {
    Vec3 center{0, 0, 0};
    double level = 0;
    for (auto& v : s.vs) { center = center + geodeticToEcef(v.lon, v.lat, v.h); level += v.h; }
    center = center * (1.0 / double(s.vs.size()));
    std::vector<float> pos, nrm, uv, flow, col, fid(s.vs.size(), 0.f);
    for (auto& v : s.vs) {
        const Vec3 p = toYUp(geodeticToEcef(v.lon, v.lat, v.h) - center), up = toYUp(ellipsoidNormal(v.lon, v.lat));
        pos.insert(pos.end(), {float(p[0]), float(p[1]), float(p[2])});
        nrm.insert(nrm.end(), {float(up[0]), float(up[1]), float(up[2])});
        double e = v.lon, n = v.lat;
        proj.toUtm(e, n);
        uv.insert(uv.end(), {float(e - uvOrigin[0]), float(n - uvOrigin[1])});
        flow.insert(flow.end(), {0.f, 0.f});
        col.insert(col.end(), {1.f, 1.f, 1.f, 0.97f});  // deep: the bed is not to be seen
    }
    std::vector<uint32_t> tris = s.tris;
    const Vec3 up = toYUp(ellipsoidNormal(s.vs[0].lon, s.vs[0].lat));
    auto P = [&](uint32_t i) { return Vec3{pos[3 * i], pos[3 * i + 1], pos[3 * i + 2]}; };
    for (size_t i = 0; i < tris.size(); i += 3)
        if (dot(cross(P(tris[i + 1]) - P(tris[i]), P(tris[i + 2]) - P(tris[i])), up) < 0) std::swap(tris[i + 1], tris[i + 2]);
    GltfBuilder g;
    json attributes = {{"POSITION", g.addVec3(pos, true)}, {"NORMAL", g.addVec3(nrm, false)}, {"TEXCOORD_0", g.addVec2(uv)},
                       {"TEXCOORD_1", g.addVec2(flow)}, {"_FEATURE_ID_0", g.addScalarF(fid)}};
    if (!sea) attributes["COLOR_0"] = g.addVec4(col);
    const int idx = g.addIndices(tris, uint32_t(s.vs.size()));
    const int mat = g.addMaterial(waterMaterial(false, offset, ws.crs));
    const std::string name = sea ? "coastline" : "horizon";
    g.doc()["extensions"]["EXT_structural_metadata"] = {
        {"schema", {{"id", "water"}, {"classes", {{"water", {{"name", "Water body"}, {"properties", {
            {"osm_id", {{"type", "STRING"}, {"description", "coastline (the sea) or horizon (lakes and reservoirs around the area)"}}},
            {"source", {{"type", "STRING"}, {"description", "copernicus: the water mask of the Copernicus DEM"}}},
            {"water_type", {{"type", "STRING"}, {"description", "standing"}}}}}}}}}}},
        {"propertyTables", json::array({{{"class", "water"}, {"count", 1}, {"properties", {
            {"osm_id", g.stringColumn({name})}, {"source", g.stringColumn({"copernicus"})}, {"water_type", g.stringColumn({"standing"})}}}}})}};
    g.useExtension("EXT_mesh_features");
    g.useExtension("EXT_structural_metadata");
    json prim = {{"attributes", attributes}, {"indices", idx}, {"material", mat}, {"mode", 4},
                 {"extensions", {{"EXT_mesh_features", {{"featureIds", json::array({{{"featureCount", 1}, {"attribute", 0}, {"propertyTable", 0}, {"label", "water"}}})}}}}}};
    const int mesh = g.addMesh({{"name", "water"}, {"primitives", json::array({prim})}});
    const Vec3 c = toYUp(center);
    g.addNode({{"mesh", mesh}, {"translation", {c[0], c[1], c[2]}}});
    return g.toGlb();
}

struct WaterTile {
    TileResult sea, lake;
};
WaterTile waterTile(const Making& m, const TileId& t, const Rtin& rtin, const Projector& proj, const std::array<double, 2>& uvOrigin) {
    const GeoRect r = tileRect(t);
    std::vector<MaskSeg> segs;
    WaterTile out;
    if (!m.near(r, segs)) return out;
    const Relief f = relief(m.data, r, gridOf(t.z), t.z >= m.o.lakeLevel, t.z >= m.o.riverLevel);
    auto write = [&](uint8_t what, const char* end) {
        TileResult res;
        const Sheet s = sheet(f, r, what, rtin, m, segs);
        if (s.tris.empty()) return res;
        const auto glb = sheetGlb(s, what == kSea, m.o.surfaceOffset, m.ws, proj, uvOrigin);
        writeFile(m.dir / (t.path() + end + ".glb"), glb);
        res.ok = true;
        for (auto& v : s.vs) { res.region.addRect({v.lon, v.lat, v.lon, v.lat}); res.region.addHeight(v.h); }
        res.region.lo -= 1; res.region.hi += 1;
        res.vertices = s.vs.size(); res.triangles = s.tris.size() / 3; res.bytes = glb.size();
        return res;
    };
    if (f.sea) out.sea = write(kSea, "");
    if (f.lake) out.lake = write(kLake, "_lakes");
    return out;
}

AreaMask cutOut(const HorizonOptions& o, const Workspace& ws) {
    AreaMask mask;
    mask.drop.push_back(o.clip.empty() ? ws.aoiBuffered : readMaskPolygons(o.clip));
    for (auto& e : o.exclude) mask.drop.push_back(readMaskPolygons(e));
    return mask;
}

// The tree of the plan's tiles: those without anything to draw stay in it without content, as their children may have some.
json treeOf(const Plan& p, const Making& m, double lat, std::map<TileId, Region>& regions, const std::map<TileId, std::string>& files, Region& total) {
    for (size_t l = p.levels.size(); l-- > 1;)
        for (auto& id : p.levels[l])
            if (auto it = regions.find(id); it != regions.end()) regions[id.parent()].add(Region(it->second));
    std::function<json(const TileId&)> node = [&](const TileId& id) -> json {
        const json volume = regions.at(id).toJson();
        json kids = json::array();
        for (auto& c : id.children()) if (regions.count(c)) kids.push_back(node(c));
        json j = {{"boundingVolume", volume}, {"geometricError", kids.empty() ? 0.0 : m.errorAt(id.z, lat)}, {"refine", "REPLACE"}};
        if (auto f = files.find(id); f != files.end()) j["content"] = {{"uri", f->second}};
        if (!kids.empty()) j["children"] = kids;
        return j;
    };
    json roots = json::array();
    for (auto& id : p.levels[0])
        if (regions.count(id)) {
            roots.push_back(node(id));
            total.add(regions.at(id));
        }
    return roots;
}

int runRing(const HorizonOptions& o, bool water) {
    Timer timer;
    const char* layer = water ? "horizon_water" : "horizon";
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / layer;
    fs::remove_all(out);
    if (!Data::there(ws)) {
        std::printf("%s: the workspace has no horizon, layer not written\n", layer);
        return 0;
    }
    fs::create_directories(out);
    const Data data = Data::load(ws);
    const AreaMask mask = cutOut(o, ws);
    const GeoRect area = ws.aoiBuffered.bounds();
    const double lat = (area.south + area.north) / 2;
    const Plan plan = planTiles(data, area, mask, o.tex);
    const Making m{o, ws, data, mask, out, area};
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    std::vector<std::unique_ptr<Sampler>> samplers;
    std::vector<std::unique_ptr<DemCache>> dems;
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned i = 0; i < threads; ++i) {
        samplers.push_back(std::make_unique<Sampler>(ws));
        dems.push_back(std::make_unique<DemCache>(*samplers.back()));
        projs.push_back(std::make_unique<Projector>(ws));
    }
    std::array<double, 2> uvOrigin{(area.west + area.east) / 2, lat};
    projs[0]->toUtm(uvOrigin[0], uvOrigin[1]);
    for (double& v : uvOrigin) v = std::floor(v / 1000) * 1000;
    const Rtin fine(129), coarse(257);
    std::vector<WaterTile> results(plan.all.size());
    std::atomic<size_t> failed{0};
    Progress prog(std::string(layer) + " tiles", plan.all.size());
    parallelFor(plan.all.size(), threads, [&](size_t i, unsigned t) {
        const TileId& id = plan.all[i];
        try {
            const Rtin& rtin = gridOf(id.z) == 129 ? fine : coarse;
            if (water) results[i] = waterTile(m, id, rtin, *projs[t], uvOrigin);
            else results[i].sea = groundTile(m, id, rtin, *projs[t], *dems[t]);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "tile %s failed: %s\n", id.path().c_str(), e.what());
            ++failed;
        }
        prog.tick();
    });
    if (failed) throw std::runtime_error(std::to_string(failed.load()) + " tiles failed (above)");
    size_t n = 0, tris = 0, bytes = 0;
    Region total;
    json trees = json::array();  // lakes are files of their own, and a tree beside the sea's: clients read one content a tile
    for (auto [part, end] : {std::pair{&WaterTile::sea, ""}, {&WaterTile::lake, "_lakes"}}) {
        std::map<TileId, Region> regions;
        std::map<TileId, std::string> files;
        for (size_t i = 0; i < plan.all.size(); ++i)
            if (const TileResult& res = results[i].*part; res.ok) {
                regions[plan.all[i]].add(res.region);
                files[plan.all[i]] = plan.all[i].path() + end + ".glb";
                ++n; tris += res.triangles; bytes += res.bytes;
            }
        if (files.empty()) continue;
        Region here;
        const json roots = treeOf(plan, m, lat, regions, files, here);
        total.add(here);
        // the error of drawing nothing (see terrain)
        trees.push_back({{"boundingVolume", here.toJson()}, {"geometricError", std::max(here.diagonalM(), 2 * m.errorAt(plan.first, lat))},
                         {"refine", "REPLACE"}, {"children", roots}});
    }
    if (!n) {
        std::printf("%s: nothing around the area, layer not written\n", layer);
        fs::remove_all(out);
        return 0;
    }
    double rootErr = 0;
    for (auto& t : trees) rootErr = std::max(rootErr, t["geometricError"].get<double>());
    const json root = trees.size() == 1 ? trees[0]
                                        : json{{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "ADD"}, {"children", trees}};
    json extras = {{"layer", layer}, {"root_level", plan.first}, {"leaf_level", plan.first + int(plan.levels.size()) - 1}};
    if (water) extras["surface_offset_m"] = o.surfaceOffset;
    else extras["landcover_classes"] = "../landcover_classes.json";
    writeJson(out / "tileset.json", tilesetDoc(root, rootErr, extras), 1);
    std::printf("%s: %zu tiles (%zu triangles, %.1f MB) in %.1fs\n", layer, n, tris, bytes / 1e6, timer.seconds());
    return 0;
}

}  // namespace

int runHorizon(const HorizonOptions& o) { return runRing(o, false); }
int runHorizonWater(const HorizonOptions& o) { return runRing(o, true); }

}  // namespace st
