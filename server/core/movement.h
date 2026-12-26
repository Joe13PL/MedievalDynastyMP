// The server's check of what a client says about where its character is (docs/protocol.md, "Movement").
//
// Only the server's clock counts: since the last position that was accepted, the character can have gone as far as the
// limits allow in the time that passed. The network holds packets back and delivers them together, so a part of the
// allowance is kept for later: a second's worth while the character stands or between ordinary packets, and after a
// silence, on top of that second, as much as the silence lasted (at most five seconds), for the packets that arrive
// together after it and for those whose delay shrinks afterwards. So an honest lag is not corrected, and however a client
// times what it sends, over any stretch of time it goes no faster than the limit, apart from what was kept (a jump of a
// second's walk after standing, or of a silence's walk and that second after it).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

#include "../../shared/protocol.h"

namespace mdmp::core {

enum class MoveMode : uint8_t { Off, Log, Enforce };  // in order of strictness

struct MoveLimits {
    float speed = 800;   // along the ground, in the game's units (cm) a second; the game's sprint is about 650
    float rise = 1000;   // upwards: jumps, steps, slopes
    float fall = 6000;   // downwards: the engine stops a fall at about 4000
    MoveMode mode = MoveMode::Enforce;
};

constexpr uint32_t kMoveBurstMs = 1000;        // movement kept for later while packets come as usual
constexpr uint32_t kMoveStallMs = 5000;        // ... and on top of it after a silence, as much as it lasted, at most this
constexpr uint32_t kMoveStallGraceMs = 750;    // ... for this long, in which what was held back arrives
constexpr float kMoveSlack = 60.0f;            // units a check forgives once, not every time (a step onto a stair)
constexpr float kPlaceSlack = 300.0f;          // how far from a place the server asked for a character may be at first

struct MoveViolation {
    const char* kind;  // "speed", "rise", "fall", or "place": not where the server put the character
    float moved, allowed;
};

class MoveCheck {
public:
    // Nothing to measure from: the next position is taken as it is (a spawn without a place of the server's). `now`: when
    // the character appeared; what is held back from then on may arrive together with the first position.
    void Clear(uint32_t now) {
        known_ = placed_ = false;
        since_ = now;
    }
    // The server spawned the character at this place: the next position has to be near it. Only the server does this, and
    // a correction does not: it puts the character back where it was accepted last, and is measured from there as ever.
    void Place(float x, float y, float z, float yaw, uint32_t now) {
        at_ = {};
        at_.x = x;
        at_.y = y;
        at_.z = z;
        at_.yaw = yaw;
        known_ = placed_ = true;
        since_ = now;
    }
    // Whether a position told at `now` (the server's milliseconds) is within the limits. If so, the next one is measured
    // from it; if not, nothing but the time moves on.
    std::optional<MoveViolation> Check(const MoveState& s, uint32_t now, const MoveLimits& limits) {
        if (!known_) {
            Accept(s, now, limits);
            return std::nullopt;
        }
        const float dx = s.x - at_.x, dy = s.y - at_.y, dz = s.z - at_.z;
        const float flat = std::sqrt(dx * dx + dy * dy), up = std::max(dz, 0.0f), down = std::max(-dz, 0.0f);
        if (placed_) {  // the first since the character was put somewhere: near it, give or take a second's way
            const float second = kMoveBurstMs / 1000.0f;
            const float reach = kPlaceSlack + limits.speed * second;
            if (flat > reach) return MoveViolation{"place", flat, reach};
            if (up > kPlaceSlack + limits.rise * second) return MoveViolation{"place", up, kPlaceSlack + limits.rise * second};
            if (down > kPlaceSlack + limits.fall * second) return MoveViolation{"place", down, kPlaceSlack + limits.fall * second};
            Accept(s, now, limits);
            return std::nullopt;
        }
        const uint32_t passed = now - last_;
        last_ = now;
        if (passed > kMoveBurstMs) {
            stallUntil_ = now + kMoveStallGraceMs;
            stall_ = std::min(passed, kMoveStallMs);
        }
        const uint32_t silence = static_cast<int32_t>(stallUntil_ - now) > 0 ? stall_ : 0;
        const float kept = static_cast<float>(kMoveBurstMs + silence) / 1000.0f;
        const float seconds = static_cast<float>(passed) / 1000.0f;
        Gain(flat_, limits.speed, seconds, kept);
        Gain(up_, limits.rise, seconds, kept);
        Gain(down_, limits.fall, seconds, kept);
        if (flat > flat_ + kMoveSlack) return MoveViolation{"speed", flat, std::max(flat_, 0.0f)};
        if (up > up_ + kMoveSlack) return MoveViolation{"rise", up, std::max(up_, 0.0f)};
        if (down > down_ + kMoveSlack) return MoveViolation{"fall", down, std::max(down_, 0.0f)};
        // what the slack gave goes into debt, paid back before it can give again
        flat_ = std::max(flat_ - flat, -kMoveSlack);
        up_ = std::max(up_ - up, -kMoveSlack);
        down_ = std::max(down_ - down, -kMoveSlack);
        at_ = s;
        return std::nullopt;
    }
    // Takes the position as it is, whatever it is: the first one, or one a gamemode lets stand.
    void Accept(const MoveState& s, uint32_t now, const MoveLimits& limits) {
        const bool first = !known_ || placed_;
        // the first position may come with others held back since the character appeared: that silence counts too
        const uint32_t silence = first ? now - since_ : 0;
        const bool silent = silence > kMoveBurstMs;
        stall_ = silent ? std::min(silence, kMoveStallMs) : 0;
        stallUntil_ = silent ? now + kMoveStallGraceMs : now;
        const float kept = first ? (kMoveBurstMs + stall_) / 1000.0f : 0.0f;
        flat_ = limits.speed * kept;
        up_ = limits.rise * kept;
        down_ = limits.fall * kept;
        at_ = s;
        last_ = now;
        known_ = true;
        placed_ = false;
    }
    bool Known() const { return known_; }
    const MoveState& At() const { return at_; }  // the last accepted position, or the place

private:
    // The allowance grows with time up to what may be kept; it never shrinks what a silence has earned while it lasts.
    static void Gain(float& allowance, float rate, float seconds, float kept) {
        allowance = std::min(allowance + rate * seconds, rate * kept);
    }

    bool known_ = false, placed_ = false;
    MoveState at_;
    uint32_t since_ = 0, last_ = 0, stallUntil_ = 0, stall_ = 0;
    float flat_ = 0, up_ = 0, down_ = 0;
};

// The time a client says it measured a position at is only for playing its movement back on the others, on its own time
// line. That line must not run ahead of the server's clock (a sped-up client would be shown in fast forward, or as
// lagging), nor go back.
class SenderClock {
public:
    void Clear() { known_ = false; }
    uint32_t Take(uint32_t sent, uint32_t now) {
        if (!known_) {
            known_ = true;
            ahead_ = sent - now;
            last_ = sent;
            measured_ = now;
            return sent;
        }
        const uint32_t expected = now + ahead_;
        const int32_t early = static_cast<int32_t>(sent - expected);
        if (early > 0) {
            // clocks drift apart a little: the line may creep forward by a thousandth of the time that passed
            ahead_ += std::min(static_cast<uint32_t>(early), (now - measured_) / 1000);
            if (static_cast<int32_t>(sent - (now + ahead_)) > kEarlyMs) sent = now + ahead_ + kEarlyMs;
        }
        if (now - measured_ >= 1000) measured_ = now;
        if (static_cast<int32_t>(sent - last_) <= 0) sent = last_ + 1;
        return last_ = sent;
    }
    static constexpr int32_t kEarlyMs = 2000;  // jitter: the first packet may have been late, so later ones look early

private:
    bool known_ = false;
    uint32_t ahead_ = 0, last_ = 0, measured_ = 0;
};

}  // namespace mdmp::core
