// Where the things of the game's resource layers (trees, plants, stones) stand, kept in a grid, and which of them a
// player means by looking. Nothing of the game is touched here: the tests use it too.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mdmp::game {

constexpr float kGridCell = 1000;       // cm
constexpr float kPickAcross = 90;       // how far beside the camera's line a thing may stand to be meant
constexpr float kPickAbove = 250;       // how far above the camera its foot may be ...
constexpr float kPickBelow = 400;       // ... and below it
constexpr float kSamePlace = 1.5f;      // two places this close (cm, x and y) are one
constexpr float kTakenOut = -100000;    // what the game (or this client) has taken out of the world stands under this

struct ResourceSpot {
    float x = 0, y = 0, z = 0;
    uint16_t layer = 0;  // the caller's number of the component it is an instance of
    int32_t index = 0;   // its number in that component
};

class ResourceGrid {
public:
    void Clear() {
        cells_.clear();
        count_ = 0;
    }
    size_t Size() const { return count_; }
    void Add(const ResourceSpot& spot) {
        if (!std::isfinite(spot.x) || !std::isfinite(spot.y) || !std::isfinite(spot.z) || spot.z <= kTakenOut) return;
        cells_[Key(Cell(spot.x), Cell(spot.y))].push_back(spot);
        count_++;
    }
    // every spot at that place (x and y within kSamePlace), whatever its layer
    void At(float x, float y, const std::function<void(const ResourceSpot&)>& visit) const {
        Around(x, y, kSamePlace, [&](const ResourceSpot& s) {
            if (std::fabs(s.x - x) <= kSamePlace && std::fabs(s.y - y) <= kSamePlace) visit(s);
        });
    }

    // The thing a player at the camera, looking `way` (a unit vector), means: among those before it within their reach
    // (reach(spot) in cm; 0 = not one that can be meant), the nearest to the line, those near first. valid(spot) is asked
    // from the best on: the first that is still there is it. Null: none.
    const ResourceSpot* Pick(float cx, float cy, float cz, float wx, float wy, float wz, float mostReach,
                             const std::function<float(const ResourceSpot&)>& reach,
                             const std::function<bool(const ResourceSpot&)>& valid) const {
        const float flat = std::sqrt(wx * wx + wy * wy);
        const float fx = flat > 0.05f ? wx / flat : 1, fy = flat > 0.05f ? wy / flat : 0;
        std::vector<std::pair<float, const ResourceSpot*>> found;
        Around(cx, cy, mostReach + kPickAcross, [&](const ResourceSpot& s) {
            const float dx = s.x - cx, dy = s.y - cy, dz = s.z - cz;
            const float along = dx * fx + dy * fy, across = std::fabs(dx * fy - dy * fx);
            if (along < -20 || across > kPickAcross || dz > kPickAbove || dz < -kPickBelow) return;
            const float most = reach(s);
            if (most <= 0 || along > most) return;
            // where the line is above that place, against the foot of the thing: looking down at a plant brings it nearer
            const float line = flat > 0.05f ? cz + wz * (along / flat) : s.z;
            const float below = std::max(0.0f, s.z - line);
            found.emplace_back(across + below + along * 0.15f, &s);
        });
        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
            if (a.first != b.first) return a.first < b.first;
            return a.second->layer != b.second->layer ? a.second->layer < b.second->layer : a.second->index < b.second->index;
        });
        for (const auto& [score, spot] : found)
            if (valid(*spot)) return spot;
        return nullptr;
    }

private:
    static int32_t Cell(float v) { return static_cast<int32_t>(std::floor(v / kGridCell)); }
    static uint64_t Key(int32_t x, int32_t y) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(y);
    }
    template <class Visit>
    void Around(float x, float y, float range, const Visit& visit) const {
        for (int32_t cx = Cell(x - range); cx <= Cell(x + range); cx++)
            for (int32_t cy = Cell(y - range); cy <= Cell(y + range); cy++)
                if (const auto found = cells_.find(Key(cx, cy)); found != cells_.end())
                    for (const ResourceSpot& spot : found->second) visit(spot);
    }
    std::unordered_map<uint64_t, std::vector<ResourceSpot>> cells_;
    size_t count_ = 0;
};

}  // namespace mdmp::game
