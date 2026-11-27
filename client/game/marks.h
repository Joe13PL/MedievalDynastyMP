// The places of the world the server has told of: what is drawn over them, and which one the interaction key is about.
// Nothing of the game is touched here: where a place is on the screen is asked through a function, so the tests use this
// too. The window itself is the client's own (client/game/own_windows.h, kMarksRml), under the server's windows.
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
};

// Where a place of the world is on the screen, in pixels; false when it cannot be said (behind the camera).
using OnScreen = std::function<bool(float x, float y, float z, float* screenX, float* screenY)>;

constexpr size_t kMarksDrawn = 24;  // the nearest ones

struct MarksView {
    uint32_t target = 0;  // the place the key is about; 0 = none
    std::string data;     // of the window: {"marks":[{"x":..,"y":..,"label":"..","near":..}],"prompt":".."}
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
inline MarksView NoMarks() { return {0, "{\"marks\":[],\"prompt\":\"\"}"}; }

// player: where the character is; usable: whether it may use anything now. screen: asked for each place that is drawn.
inline MarksView ViewMarks(const std::map<uint32_t, Mark>& marks, float px, float py, float pz, bool usable,
                           const OnScreen& screen) {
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
        target = mark;  // the nearest that can be used, seen or not
        break;
    }
    struct Drawn {
        int x, y;
        const Mark* mark;
    };
    std::vector<Drawn> drawn;
    for (const auto& [distance, mark] : byDistance) {
        if (drawn.size() >= kMarksDrawn) break;
        float x = 0, y = 0;
        if (!screen(mark->x, mark->y, mark->z, &x, &y) || !std::isfinite(x) || !std::isfinite(y) || std::fabs(x) > 1.0e5f ||
            std::fabs(y) > 1.0e5f)
            continue;
        drawn.push_back({static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)), mark});
    }
    view.data = "{\"marks\":[";
    // the nearest last: it is drawn over the others
    for (size_t i = drawn.size(); i-- > 0;) {
        view.data += "{\"x\":" + std::to_string(drawn[i].x) + ",\"y\":" + std::to_string(drawn[i].y) +
                     ",\"label\":" + JsonText(drawn[i].mark->label) + ",\"near\":" + (drawn[i].mark == target ? "true" : "false") +
                     "}" + (i ? "," : "");
    }
    view.target = target ? target->id : 0;
    view.data += "],\"prompt\":" + JsonText(target ? target->prompt : std::string()) + "}";
    return view;
}

}  // namespace mdmp::game
