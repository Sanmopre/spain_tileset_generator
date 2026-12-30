// Reading the vector data of a workspace (GeoPackages) with GDAL. The file closes itself, also when something throws.
#pragma once
#include <cmath>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <ogrsf_frmts.h>

#include "shapes.hpp"

namespace st {

class VectorFile {
public:
    // A file that is not there is empty: every table of a workspace is optional, and low-resolution workspaces have no
    // database. One that is there and cannot be read is an error: its layers would silently be missing.
    explicit VectorFile(const std::filesystem::path& p) {
        if (!std::filesystem::exists(p)) return;
        db_.reset(GDALDataset::FromHandle(GDALOpenEx(p.string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr)));
        if (!db_) throw std::runtime_error("cannot read " + p.string());
    }
    explicit operator bool() const { return db_ != nullptr; }
    OGRLayer* table(const char* name) const { return db_ ? db_->GetLayerByName(name) : nullptr; }  // nullptr: there is none
    // The first of these tables that is there (newer build steps replace the tables of older ones).
    OGRLayer* table(const char* name, const char* otherwise) const {
        OGRLayer* l = table(name);
        return l ? l : table(otherwise);
    }

    // fn(feature, geometry) for every row of a table that has a geometry; nothing without the table.
    template <class Fn>
    void each(const char* name, Fn&& fn) const { each(table(name), fn); }
    template <class Fn>
    static void each(OGRLayer* l, Fn&& fn) {
        if (!l) return;
        for (auto& f : *l)
            if (const OGRGeometry* g = f->GetGeometryRef()) fn(f.get(), g);
    }

private:
    struct Close { void operator()(GDALDataset* d) const { GDALClose(d); } };
    std::unique_ptr<GDALDataset, Close> db_;
};

// --- fields: a missing column, NULL and nan are all "unknown" --------------------------------------------------------
inline std::string text(const OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? const_cast<OGRFeature*>(f)->GetFieldAsString(i) : std::string();
}
inline double number(const OGRFeature* f, const char* name, double unknown = NAN) {
    const int i = f->GetFieldIndex(name);
    if (i < 0 || !f->IsFieldSetAndNotNull(i)) return unknown;
    const double v = f->GetFieldAsDouble(i);
    return std::isfinite(v) ? v : unknown;
}

// --- shapes ----------------------------------------------------------------------------------------------------------
inline Ring2 pointsOf(const OGRSimpleCurve* c) {
    Ring2 out;
    out.reserve(size_t(c->getNumPoints()));
    for (int i = 0; i < c->getNumPoints(); ++i) out.push_back({c->getX(i), c->getY(i)});
    return out;
}
inline Ring2 ringOf(const OGRLinearRing* r) {
    Ring2 out = pointsOf(r);
    if (out.size() > 1 && out.front() == out.back()) out.pop_back();
    return out;
}
// The rings of a polygon, the exterior first; none for an empty polygon.
inline std::vector<Ring2> ringsOf(const OGRPolygon* p) {
    std::vector<Ring2> out;
    if (!p->getExteriorRing()) return out;
    out.push_back(ringOf(p->getExteriorRing()));
    for (int i = 0; i < p->getNumInteriorRings(); ++i) out.push_back(ringOf(p->getInteriorRing(i)));
    return out;
}
// fn(const OGRPolygon*) / fn(const OGRLineString*) for every one in a geometry, whatever it is made of.
template <class Fn>
void eachPolygon(const OGRGeometry* g, Fn&& fn) {
    const auto t = wkbFlatten(g->getGeometryType());
    if (t == wkbPolygon) fn(g->toPolygon());
    else if (OGR_GT_IsSubClassOf(t, wkbGeometryCollection))
        for (const OGRGeometry* part : *g->toGeometryCollection()) eachPolygon(part, fn);
}
template <class Fn>
void eachLine(const OGRGeometry* g, Fn&& fn) {
    const auto t = wkbFlatten(g->getGeometryType());
    if (t == wkbLineString) fn(g->toLineString());
    else if (OGR_GT_IsSubClassOf(t, wkbGeometryCollection))
        for (const OGRGeometry* part : *g->toGeometryCollection()) eachLine(part, fn);
}

}  // namespace st
