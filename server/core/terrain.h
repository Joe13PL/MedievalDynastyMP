// The ground of a map as the server knows it, for the figures it moves (NPCs): the height of the ground at a place, where a
// walker can stand, and a way from one place to another. The server has no game, so this comes from a grid the owner makes
// from their copy of the game (client research scan -> tools/make_terrain_grid.py): <data>/terrain/<map>.bin. Without the
// file nothing here is ready and figures walk in straight lines at the height they were given.
//
// File: a line of JSON (x0, y0, step, width, height), then width*height int16 heights in cm (row after row from y0, each from
// x0; -32768 = no ground), then width*height bytes of flags (kGround, kBlocked, kSteep, kRoad, kEdge).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <queue>
#include <string>
#include <unordered_map>
#include <vector>

#include "../../shared/terrain_brush.h"

namespace mdmp::core {

class Terrain {
public:
    static constexpr uint8_t kGround = 1, kBlocked = 2, kSteep = 4, kRoad = 8, kEdge = 16;
    static constexpr int16_t kNoGround = -32768;
    static constexpr float kStand = 110;  // a standing character's middle above the ground (cm)
    struct Point {
        float x, y, z;  // z: the ground's height
    };

    // False, with why, when the file is not there or not what it should be; the terrain stays as it was then.
    bool Load(const std::string& path, std::string* why) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return Fail(why, "no such file");
        std::string head;
        std::getline(in, head);
        Terrain next;
        if (!Number(head, "x0", &next.x0_) || !Number(head, "y0", &next.y0_) || !Number(head, "step", &next.step_) ||
            !Number(head, "width", &next.width_) || !Number(head, "height", &next.height_))
            return Fail(why, "the first line does not say x0, y0, step, width and height");
        if (next.step_ < 10 || next.step_ > 5000 || next.width_ < 2 || next.height_ < 2 ||
            static_cast<int64_t>(next.width_) * next.height_ > 100000000)
            return Fail(why, "a size that cannot be right");
        const size_t n = static_cast<size_t>(next.width_) * static_cast<size_t>(next.height_);
        next.heights_.resize(n);
        next.flags_.resize(n);
        in.read(reinterpret_cast<char*>(next.heights_.data()), static_cast<std::streamsize>(n * 2));
        in.read(reinterpret_cast<char*>(next.flags_.data()), static_cast<std::streamsize>(n));
        if (!in) return Fail(why, "the file is shorter than its first line says");
        *this = std::move(next);
        return true;
    }
    // For tests and tools: a grid made in memory.
    void Make(int x0, int y0, int step, int width, int height, std::vector<int16_t> heights, std::vector<uint8_t> flags) {
        x0_ = x0, y0_ = y0, step_ = step, width_ = width, height_ = height;
        heights_ = std::move(heights);
        flags_ = std::move(flags);
    }
    bool Ready() const { return !heights_.empty(); }
    // whether the whole circle lies on the grid
    bool Holds(float x, float y, float radius) const {
        return Ready() && x - radius >= static_cast<float>(x0_) && y - radius >= static_cast<float>(y0_) &&
               x + radius <= static_cast<float>(x0_ + (width_ - 1) * step_) &&
               y + radius <= static_cast<float>(y0_ + (height_ - 1) * step_);
    }
    // a brush stroke on a map's own terrain (shared/terrain_brush.h): the same points change as in the players' pieces
    void Apply(const TerrainEdit& edit) {
        if (!Ready()) return;
        const float step = static_cast<float>(step_);
        const int i0 = std::max(0, static_cast<int>((edit.x - edit.radius - static_cast<float>(x0_)) / step));
        const int j0 = std::max(0, static_cast<int>((edit.y - edit.radius - static_cast<float>(y0_)) / step));
        const int i1 = std::min(width_ - 1, static_cast<int>((edit.x + edit.radius - static_cast<float>(x0_)) / step) + 1);
        const int j1 = std::min(height_ - 1, static_cast<int>((edit.y + edit.radius - static_cast<float>(y0_)) / step) + 1);
        for (int j = j0; j <= j1; j++)
            for (int i = i0; i <= i1; i++) {
                int16_t& h = heights_[Index(i, j)];
                if (h == kNoGround) continue;
                const float z = Brushed(edit, static_cast<float>(x0_ + i * step_), static_cast<float>(y0_ + j * step_),
                                        static_cast<float>(h));
                h = static_cast<int16_t>(std::lround(z));
            }
    }
    int Step() const { return step_; }
    int Width() const { return width_; }
    int Height() const { return height_; }

    // The ground's height at the place (the four cells around it, weighted); false outside the map or where there is none.
    bool Ground(float x, float y, float* z) const {
        if (!Ready()) return false;
        const float fx = (x - static_cast<float>(x0_)) / static_cast<float>(step_);
        const float fy = (y - static_cast<float>(y0_)) / static_cast<float>(step_);
        if (!(fx >= 0 && fy >= 0 && fx <= static_cast<float>(width_ - 1) && fy <= static_cast<float>(height_ - 1))) return false;
        const int cx = std::min(static_cast<int>(fx), width_ - 2), cy = std::min(static_cast<int>(fy), height_ - 2);
        const float tx = fx - static_cast<float>(cx), ty = fy - static_cast<float>(cy);
        float sum = 0, weight = 0;
        for (int j = 0; j < 2; j++)
            for (int i = 0; i < 2; i++) {
                const int16_t h = heights_[Index(cx + i, cy + j)];
                if (h == kNoGround) continue;
                const float w = (i ? tx : 1 - tx) * (j ? ty : 1 - ty);
                sum += w * static_cast<float>(h);
                weight += w;
            }
        if (weight < 0.01f) return false;
        *z = sum / weight;
        return true;
    }
    // Whether a walker can stand at the place: ground, nothing above it that stops, not steep, not at the map's edge.
    bool Walkable(float x, float y) const {
        int cx, cy;
        return Cell(x, y, &cx, &cy) && Free(cx, cy);
    }
    // Whether the straight way between two places is walkable along its whole length.
    bool Clear(float ax, float ay, float bx, float by) const {
        const float length = std::hypot(bx - ax, by - ay);
        const int steps = std::max(1, static_cast<int>(length / (static_cast<float>(step_) * 0.5f)));
        for (int i = 0; i <= steps; i++) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            if (!Walkable(ax + (bx - ax) * t, ay + (by - ay) * t)) return false;
        }
        return true;
    }
    // A way from (sx, sy) to (gx, gy): the places to go through (the goal last, the start not in), each with the ground's
    // height. Empty, with why, when there is none: a place off the map or not walkable (the nearest walkable one within
    // 6 cells is taken instead), no way, or a way too long to look for. Roads are easier to walk than open ground and steep
    // places are not walked at all, so the way follows what a person would take.
    std::vector<Point> Path(float sx, float sy, float gx, float gy, std::string* why, size_t maxExpanded = 300000) const {
        std::vector<Point> out;
        int s, g;
        if (!Ready()) return Fail(why, "the server has no ground of this map"), out;
        if (!Nearest(sx, sy, &s) || !Nearest(gx, gy, &g)) return Fail(why, "a place that is off the map or has no walkable ground near"), out;
        if (s == g) return out;
        struct Node {
            float cost;
            int cell;
            bool operator<(const Node& o) const { return cost > o.cost; }
        };
        const auto heuristic = [&](int c) {
            return std::hypot(static_cast<float>(c % width_ - g % width_), static_cast<float>(c / width_ - g / width_)) * 0.7f;
        };
        std::priority_queue<Node> open;
        std::unordered_map<int, float> best;
        std::unordered_map<int, int> from;
        best[s] = 0;
        open.push({heuristic(s), s});
        size_t expanded = 0;
        bool found = false;
        while (!open.empty()) {
            const Node top = open.top();
            open.pop();
            if (top.cell == g) {
                found = true;
                break;
            }
            if (top.cost - heuristic(top.cell) > best[top.cell] + 1e-3f) continue;  // an older, worse entry
            if (++expanded > maxExpanded) break;
            const int cx = top.cell % width_, cy = top.cell / width_;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    if (!dx && !dy) continue;
                    const int nx = cx + dx, ny = cy + dy;
                    if (nx < 0 || ny < 0 || nx >= width_ || ny >= height_ || !Free(nx, ny)) continue;
                    if (dx && dy && (!Free(cx + dx, cy) || !Free(cx, cy + dy))) continue;  // no cutting of corners
                    const int next = Index(nx, ny);
                    float step = (dx && dy) ? 1.4142f : 1.0f;
                    if (flags_[next] & kRoad) step *= 0.7f;
                    const float cost = best[top.cell] + step;
                    const auto known = best.find(next);
                    if (known != best.end() && known->second <= cost) continue;
                    best[next] = cost;
                    from[next] = top.cell;
                    open.push({cost + heuristic(next), next});
                }
        }
        if (!found) return Fail(why, expanded > maxExpanded ? "the way is too long to look for" : "there is no way"), out;
        std::vector<int> cells;
        for (int c = g; c != s; c = from[c]) cells.push_back(c);
        cells.push_back(s);
        std::reverse(cells.begin(), cells.end());
        // string pulling: from each point to the farthest one that can be walked to in a straight line
        std::vector<Point> centers;
        for (int c : cells) centers.push_back(Place(c));
        size_t at = 0;
        while (at + 1 < centers.size()) {
            size_t farthest = at + 1;
            for (size_t i = centers.size() - 1; i > at + 1; i--)
                if (Clear(centers[at].x, centers[at].y, centers[i].x, centers[i].y)) {
                    farthest = i;
                    break;
                }
            out.push_back(centers[farthest]);
            at = farthest;
        }
        // the goal is where it was asked for, when that is walkable itself
        if (Walkable(gx, gy) && !out.empty()) {
            float z;
            out.back() = {gx, gy, Ground(gx, gy, &z) ? z : out.back().z};
        }
        return out;
    }

private:
    static bool Fail(std::string* why, const char* text) {
        if (why) *why = text;
        return false;
    }
    static bool Number(const std::string& json, const char* key, int* out) {
        const std::string wanted = std::string("\"") + key + "\":";
        const size_t at = json.find(wanted);
        if (at == std::string::npos) return false;
        return std::sscanf(json.c_str() + at + wanted.size(), "%d", out) == 1;
    }
    int Index(int cx, int cy) const { return cy * width_ + cx; }
    bool Cell(float x, float y, int* cx, int* cy) const {
        if (!Ready()) return false;
        const int i = static_cast<int>(std::lround((x - static_cast<float>(x0_)) / static_cast<float>(step_)));
        const int j = static_cast<int>(std::lround((y - static_cast<float>(y0_)) / static_cast<float>(step_)));
        if (i < 0 || j < 0 || i >= width_ || j >= height_) return false;
        *cx = i, *cy = j;
        return true;
    }
    bool Free(int cx, int cy) const {
        const uint8_t f = flags_[Index(cx, cy)];
        return (f & kGround) && !(f & (kBlocked | kSteep | kEdge));
    }
    Point Place(int cell) const {
        return {static_cast<float>(x0_ + (cell % width_) * step_), static_cast<float>(y0_ + (cell / width_) * step_),
                static_cast<float>(heights_[cell])};
    }
    // The walkable cell nearest to the place, within 6 cells.
    bool Nearest(float x, float y, int* out) const {
        int cx, cy;
        if (!Cell(x, y, &cx, &cy)) return false;
        float bestDistance = 1e30f;
        bool found = false;
        for (int dy = -6; dy <= 6; dy++)
            for (int dx = -6; dx <= 6; dx++) {
                const int nx = cx + dx, ny = cy + dy;
                if (nx < 0 || ny < 0 || nx >= width_ || ny >= height_ || !Free(nx, ny)) continue;
                const float d = static_cast<float>(dx * dx + dy * dy);
                if (d < bestDistance) bestDistance = d, *out = Index(nx, ny), found = true;
            }
        return found;
    }

    int x0_ = 0, y0_ = 0, step_ = 250, width_ = 0, height_ = 0;
    std::vector<int16_t> heights_;
    std::vector<uint8_t> flags_;
};

}  // namespace mdmp::core
