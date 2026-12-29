// What grows on farmland (the build step crops): where its plants stand, for the layers that leave them their place.
#pragma once
#include <cstdint>
#include <unordered_set>

namespace st {

struct Workspace;

// The ground under and next to the crop trees and rows, in squares of 4 m: `tiler trees` puts no trees of the canopy map there.
class CropGround {
public:
    static CropGround load(const Workspace& ws);  // empty without the step
    void add(double x, double y, double reach);
    bool covers(double x, double y) const { return !cells_.empty() && cells_.contains(key(x, y)); }
    bool empty() const { return cells_.empty(); }

private:
    static constexpr double kCell = 4.0;
    static int64_t key(double x, double y);
    std::unordered_set<int64_t> cells_;
};

}  // namespace st
