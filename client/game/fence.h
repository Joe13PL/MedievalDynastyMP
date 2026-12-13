// The blow of a sword's arm in the saddle, by time (client/game/avatars.cpp, LeadBlade), the own character's and another
// rider's alike. The phase is 0 at rest, 1 at the top of the wind-up, 2 at the blow's end and 3 at rest again.
#pragma once
#include <algorithm>
#include <cstdint>

namespace mdmp::game {

constexpr uint64_t kFenceWindMs = 350;  // the wind-up ...
constexpr float kFenceStrikeMs = 220;   // ... the blow ...
constexpr float kFenceEndMs = 600;      // ... and when the arm is back at rest, from the release

// `from`: when the wind-up began; `release`: when the blow was let go (0: it is still held); ms.
inline float FencePhase(uint64_t now, uint64_t from, uint64_t release) {
    const uint64_t wound = (release ? release : now) - from;
    const float up = std::clamp(static_cast<float>(wound) / static_cast<float>(kFenceWindMs), 0.0f, 1.0f);
    if (!release) return up;
    const float since = static_cast<float>(now - release);
    if (since < kFenceStrikeMs) return up + (2 - up) * (since / kFenceStrikeMs);
    return 2 + std::clamp((since - kFenceStrikeMs) / (kFenceEndMs - kFenceStrikeMs), 0.0f, 1.0f);
}

}  // namespace mdmp::game
