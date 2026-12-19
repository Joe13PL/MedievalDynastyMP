// One stroke of a brush on a map's own terrain (TerrainEdit): the server applies it to its ground grid, every client to the
// vertices of the pieces it shows, with this one function, so both have the same ground.
#pragma once
#include <cmath>
#include <cstdint>

namespace mdmp {

constexpr uint8_t kBrushRaise = 0;    // amount: cm up in the middle (negative: down)
constexpr uint8_t kBrushFlatten = 1;  // amount: the height (cm) the middle goes to
constexpr uint8_t kBrushes = 2;
constexpr float kMinBrush = 100, kMaxBrush = 5000;  // radius, cm
constexpr float kMaxBrushAmount = 30000;            // cm either way
constexpr float kMaxBrushHeight = 32000;            // no stroke takes the ground past this (the server's grid)
constexpr size_t kMaxTerrainEdits = 4000;           // strokes of one terrain
constexpr size_t kTerrainEditsPerPacket = 400;

struct TerrainEdit {
    uint8_t op = kBrushRaise;
    float x = 0, y = 0, radius = 0, amount = 0;
};

inline bool Valid(const TerrainEdit& e) {
    return e.op < kBrushes && std::isfinite(e.x) && std::isfinite(e.y) && std::fabs(e.x) < 1e7f && std::fabs(e.y) < 1e7f &&
           e.radius >= kMinBrush && e.radius <= kMaxBrush && e.amount >= -kMaxBrushAmount && e.amount <= kMaxBrushAmount;
}

// the height at (x, y), which was z, after the stroke
inline float Brushed(const TerrainEdit& e, float x, float y, float z) {
    const float dx = x - e.x, dy = y - e.y, d2 = dx * dx + dy * dy, r2 = e.radius * e.radius;
    if (d2 >= r2) return z;
    const float inside = 1 - d2 / r2, weight = inside * inside;  // smooth to the rim
    const float to = e.op == kBrushRaise ? z + e.amount * weight : z + (e.amount - z) * weight;
    return to > kMaxBrushHeight ? kMaxBrushHeight : to < -kMaxBrushHeight ? -kMaxBrushHeight : to;
}

}  // namespace mdmp
