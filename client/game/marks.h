// The places of the world the server has told of and the names over the other players' heads: what is drawn, and which
// place the interaction key is about. Nothing of the game is touched here: where a place is on the screen is asked
// through a function, so the tests use this too. The window itself is the client's own (client/game/own_windows.h,
// kMarksRml), under the server's windows.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace mdmp::game {

struct Mark {
    uint32_t id = 0;
    float x = 0, y = 0, z = 0;
    float useRange = 0;  // 0 = it cannot be used
    std::string label, prompt;
    bool fallback = false;  // used only when no other place is in reach
};

// Where a place of the world is on the screen, in pixels; false when it cannot be said (behind the camera).
using OnScreen = std::function<bool(float x, float y, float z, float* screenX, float* screenY)>;

constexpr size_t kMarksDrawn = 24;  // the nearest ones

// The words over another player's head (shared/protocol.h, PlayerLook).
struct NameTag {
    float x = 0, y = 0, z = 0;  // where they belong: just over the head
    std::string text;
    uint32_t color = 0xFFFFFF;  // 0xRRGGBB
    float range = 0;            // seen from no further than this
    bool seen = true;           // nothing of the world stands between
};
constexpr size_t kTagsDrawn = 32;  // the nearest ones

// Whether a tag may be drawn at all for a player standing there: close enough.
inline bool TagInRange(const NameTag& tag, float px, float py, float pz) {
    const float dx = tag.x - px, dy = tag.y - py, dz = tag.z - pz;
    return dx * dx + dy * dy + dz * dz <= tag.range * tag.range;
}

struct MarksView {
    uint32_t target = 0;  // the place the key is about; 0 = none
    // of the window: {"marks":[{"x":..,"y":..,"label":"..","near":..}],"prompt":"..",
    //                 "tags":[{"x":..,"y":..,"text":"..","color":"#rrggbb"}],"hint":".."}
    std::string data;
};

// JSON text with what needs it escaped (the server's words, already without control characters).
inline std::string JsonText(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 0x20) {
            char code[8];
            std::snprintf(code, sizeof(code), "\\u%04x", c);
            out += code;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

// A view with nothing in it.
inline MarksView NoMarks() { return {0, "{\"marks\":[],\"prompt\":\"\",\"tags\":[],\"hint\":\"\"}"}; }

// Where something is on the screen, in whole pixels; false when it cannot be drawn.
inline bool Pixel(const OnScreen& screen, float x, float y, float z, int* screenX, int* screenY) {
    float a = 0, b = 0;
    if (!screen(x, y, z, &a, &b) || !std::isfinite(a) || !std::isfinite(b) || std::fabs(a) > 1.0e5f || std::fabs(b) > 1.0e5f)
        return false;
    *screenX = static_cast<int>(std::lround(a));
    *screenY = static_cast<int>(std::lround(b));
    return true;
}

// The names to draw, as a JSON list: those close enough and seen, the nearest last, so that it is drawn over the others.
inline std::string ViewTags(const std::vector<NameTag>& tags, float px, float py, float pz, const OnScreen& screen) {
    std::vector<std::pair<float, const NameTag*>> byDistance;
    for (const NameTag& tag : tags) {
        if (tag.text.empty() || !tag.seen || !TagInRange(tag, px, py, pz)) continue;
        const float dx = tag.x - px, dy = tag.y - py, dz = tag.z - pz;
        byDistance.emplace_back(dx * dx + dy * dy + dz * dz, &tag);
    }
    std::stable_sort(byDistance.begin(), byDistance.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::string> drawn;
    for (const auto& [distance, tag] : byDistance) {
        if (drawn.size() >= kTagsDrawn) break;
        int x = 0, y = 0;
        if (!Pixel(screen, tag->x, tag->y, tag->z, &x, &y)) continue;
        char color[8];
        std::snprintf(color, sizeof(color), "#%06x", tag->color & 0xFFFFFF);
        drawn.push_back("{\"x\":" + std::to_string(x) + ",\"y\":" + std::to_string(y) + ",\"text\":" + JsonText(tag->text) +
                        ",\"color\":\"" + color + "\"}");
    }
    std::string list = "[";
    for (size_t i = drawn.size(); i-- > 0;) list += drawn[i] + (i ? "," : "");
    return list + "]";
}

// player: where the character is; usable: whether it may use anything now. screen: asked for each place that is drawn.
// otherPrompt: what the key is about when no place of the server's is (a tree, plant or stone the player looks at).
inline MarksView ViewMarks(const std::map<uint32_t, Mark>& marks, float px, float py, float pz, bool usable,
                           const OnScreen& screen, const std::vector<NameTag>& tags = {},
                           const std::string& otherPrompt = {}, const std::string& hint = {}) {
    std::vector<std::pair<float, const Mark*>> byDistance;
    byDistance.reserve(marks.size());
    for (const auto& [id, mark] : marks) {
        const float dx = mark.x - px, dy = mark.y - py, dz = mark.z - pz;
        byDistance.emplace_back(dx * dx + dy * dy + dz * dz, &mark);
    }
    std::sort(byDistance.begin(), byDistance.end(),
              [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second->id < b.second->id; });
    MarksView view;
    const Mark* target = nullptr;
    for (const auto& [distance, mark] : byDistance) {
        if (!usable || mark->useRange <= 0 || mark->prompt.empty() || distance > mark->useRange * mark->useRange) continue;
        if (!mark->fallback) {
            target = mark;  // the nearest that can be used, seen or not
            break;
        }
        if (!target) target = mark;  // a fallback, unless another is in reach
    }
    struct Drawn {
        int x, y;
        const Mark* mark;
    };
    std::vector<Drawn> drawn;
    for (const auto& [distance, mark] : byDistance) {
        if (drawn.size() >= kMarksDrawn) break;
        int x = 0, y = 0;
        if (Pixel(screen, mark->x, mark->y, mark->z, &x, &y)) drawn.push_back({x, y, mark});
    }
    view.data = "{\"marks\":[";
    // the nearest last: it is drawn over the others
    for (size_t i = drawn.size(); i-- > 0;) {
        view.data += "{\"x\":" + std::to_string(drawn[i].x) + ",\"y\":" + std::to_string(drawn[i].y) +
                     ",\"label\":" + JsonText(drawn[i].mark->label) + ",\"near\":" + (drawn[i].mark == target ? "true" : "false") +
                     "}" + (i ? "," : "");
    }
    view.target = target ? target->id : 0;
    view.data += "],\"prompt\":" + JsonText(target ? target->prompt : usable ? otherPrompt : std::string()) +
                 ",\"tags\":" + ViewTags(tags, px, py, pz, screen) + ",\"hint\":" + JsonText(hint) + "}";
    return view;
}

}  // namespace mdmp::game
