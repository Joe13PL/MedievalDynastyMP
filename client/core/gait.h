// Which locomotion animation fits a remote player's movement.
#pragma once
#include <algorithm>
#include <cmath>

#include "../../shared/protocol.h"

namespace mdmp {

enum class Gait { Idle, Walk, Run, Sprint, WalkBack, RunBack, Count };

// The speed (cm/s) each animation was made for: played at speed / reference the feet match the ground.
inline float GaitSpeed(Gait gait) {
    switch (gait) {
    case Gait::Walk:
    case Gait::WalkBack: return 150.0f;
    case Gait::Run:
    case Gait::RunBack: return 375.0f;
    case Gait::Sprint: return 600.0f;
    default: return 0.0f;
    }
}

// `current` gives a margin around each limit, so a speed at a limit does not switch back and forth.
inline Gait PickGait(const MoveState& s, Gait current) {
    const float speed = std::sqrt(s.vx * s.vx + s.vy * s.vy);
    const bool moving = current != Gait::Idle;
    if (speed < (moving ? 15.0f : 35.0f)) return Gait::Idle;
    // the angle between where the player moves and where they look
    float angle = std::atan2(s.vy, s.vx) * 57.29578f - s.yaw;
    angle = std::fmod(angle, 360.0f);
    if (angle > 180.0f) angle -= 360.0f;
    if (angle < -180.0f) angle += 360.0f;
    const bool wasBack = current == Gait::WalkBack || current == Gait::RunBack;
    const bool back = std::fabs(angle) > (wasBack ? 105.0f : 125.0f);
    const bool wasFast = current == Gait::Run || current == Gait::RunBack || current == Gait::Sprint;
    const bool fast = speed > (wasFast ? 235.0f : 265.0f);
    if (back) return fast ? Gait::RunBack : Gait::WalkBack;
    if (speed > (current == Gait::Sprint ? 480.0f : 520.0f)) return Gait::Sprint;
    return fast ? Gait::Run : Gait::Walk;
}

inline float PlayRate(Gait gait, const MoveState& s) {
    const float reference = GaitSpeed(gait);
    if (reference <= 0.0f) return 1.0f;
    return std::clamp(std::sqrt(s.vx * s.vx + s.vy * s.vy) / reference, 0.6f, 1.4f);
}

}  // namespace mdmp
