// Research (CMake -DMDMP_RESEARCH=ON only): the places of the carried logs and the turns of the arm, tried on whoever
// carries (a bot, or the player's own character) without building the client anew. See avatars.h.
#include "avatars.h"

#ifdef MDMP_RESEARCH
#include <cmath>
#include <cstdio>

namespace mdmp::game {

void Avatars::Research(const std::string& name, const std::vector<int64_t>& a, const Log& log) {
    const auto at = [&](size_t i) { return i < a.size() ? static_cast<float>(a[i]) : 0.0f; };
    const auto direction = [&](float* out) {
        const float length = std::sqrt(at(0) * at(0) + at(1) * at(1) + at(2) * at(2));
        if (length < 1) return false;
        for (int i = 0; i < 3; i++) out[i] = at(static_cast<size_t>(i)) / length;
        return true;
    };
    if (name == "log" && a.size() >= 8 && a[0] >= 0 && a[0] < kMaxCarried) {
        tuning_.logs[a[0]] = {at(1), at(2), at(3), at(4), at(5), at(6), at(7) / 100.0f};
    } else if (name == "grip" && a.size() >= 3) {
        for (size_t i = 0; i < 3; i++) tuning_.grip[i] = at(i);
    } else if (name == "roll" && !a.empty()) {
        tuning_.roll = at(0);
    } else if (name == "pole" && direction(tuning_.pole)) {
    } else if (name == "finger" && a.size() >= 3) {
        if (!direction(tuning_.finger)) tuning_.finger[0] = tuning_.finger[1] = tuning_.finger[2] = 0;
    } else {
        return log("order carry." + name + " is not known or lacks arguments");
    }
    tuningRevision_++;
    log("carry: tuned (" + name + ")");
}

}  // namespace mdmp::game
#endif
