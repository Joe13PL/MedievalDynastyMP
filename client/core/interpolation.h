// Smooth movement of a remote player. States arrive about 30 times a second, unevenly; the game draws more often.
//
// Every state carries the time the SENDER measured it, and the player is replayed on that time line, a little in the past.
// When a packet arrives says nothing about when the player was there; it only tells how far the two clocks are apart:
//   offset = arrival (our clock) - measured (their clock) = clock difference + the packet's delay
// The smallest recent offset is the fastest way a packet can take. We replay at that plus a margin that covers the usual
// jitter and the gap between two states. The margin changes only slowly, by playing a few percent faster or slower.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <vector>

#include "../../shared/protocol.h"

namespace mdmp {

constexpr double kMinDelayMs = 60.0;
constexpr double kMaxDelayMs = 300.0;
constexpr double kDelayMarginMs = 12.0;
constexpr double kMaxExtrapolationMs = 100.0;
constexpr double kClockSlew = 0.04;          // replay speed differs by at most this while the delay is corrected
constexpr double kClockSnapMs = 500.0;       // further off than this: jump instead of correcting slowly
constexpr double kRestartMs = 3000.0;        // the sender's time went back by more: their clock started over
constexpr size_t kTimingWindow = 90;         // about 3 s of packets
constexpr float kTeleportDistance = 1000.0f;  // cm: a larger step between two states is a jump, not a walk

inline float LerpAngle(float a, float b, float t) {
    float d = std::fmod(b - a, 360.0f);
    if (d > 180.0f) d -= 360.0f;
    if (d < -180.0f) d += 360.0f;
    return a + d * t;
}

class Track {
public:
    // `arrival` on our clock, `sent` on the sender's. A state we already have (the server repeats the newest) only counts
    // as a sign of life.
    void Add(double arrival, uint32_t sent, const MoveState& state) {
        lastArrival_ = arrival;
        double time = static_cast<double>(sent);
        if (!samples_.empty()) {
            // 32 bit milliseconds, unwrapped against the newest we have
            const double step = static_cast<double>(static_cast<int32_t>(sent - lastSent_));
            if (step <= 0 && step > -kRestartMs) return;
            if (step <= 0) {
                samples_.clear();
                timing_.clear();
                playing_ = false;
            } else {
                time = samples_.back().time + step;
            }
        }
        if (!samples_.empty()) {
            const MoveState& last = samples_.back().state;
            const float dx = state.x - last.x, dy = state.y - last.y, dz = state.z - last.z;
            if (dx * dx + dy * dy + dz * dz > kTeleportDistance * kTeleportDistance) samples_.clear();
        }
        const double gap = samples_.empty() ? 0.0 : time - samples_.back().time;
        lastSent_ = sent;
        samples_.push_back({time, state});
        while (samples_.size() > 64) samples_.pop_front();
        timing_.push_back({arrival - time, gap});
        while (timing_.size() > kTimingWindow) timing_.pop_front();
        Retarget();
    }
    bool Empty() const { return samples_.empty(); }
    double LastArrival() const { return lastArrival_; }
    // How far in the past the player is shown, beyond the fastest packet.
    double Delay() const { return delay_; }

    // Where to show the player at `now` (our clock, not going backwards). False while nothing arrived.
    bool Sample(double now, MoveState* out) {
        if (samples_.empty()) return false;
        if (!playing_ || std::fabs(target_ - offset_) > kClockSnapMs) {
            offset_ = target_;
            playing_ = true;
        } else {
            const double room = std::max(0.0, now - lastSample_) * kClockSlew;
            offset_ += std::clamp(target_ - offset_, -room, room);
        }
        lastSample_ = now;
        const double at = now - offset_;  // on the sender's time line
        if (at <= samples_.front().time) {
            *out = samples_.front().state;
            return true;
        }
        for (size_t i = samples_.size() - 1; i > 0; i--) {
            const Entry &a = samples_[i - 1], &b = samples_[i];
            if (at < a.time || at > b.time) continue;
            const float t = static_cast<float>((at - a.time) / (b.time - a.time));
            *out = b.state;
            out->x = Mix(a.state.x, b.state.x, t);
            out->y = Mix(a.state.y, b.state.y, t);
            out->z = Mix(a.state.z, b.state.z, t);
            out->vx = Mix(a.state.vx, b.state.vx, t);
            out->vy = Mix(a.state.vy, b.state.vy, t);
            out->vz = Mix(a.state.vz, b.state.vz, t);
            out->yaw = LerpAngle(a.state.yaw, b.state.yaw, t);
            return true;
        }
        // newer than everything we have (a late or lost packet): keep walking for a moment, then stand
        const Entry& last = samples_.back();
        const float seconds = static_cast<float>(std::min(at - last.time, kMaxExtrapolationMs) / 1000.0);
        *out = last.state;
        out->x += last.state.vx * seconds;
        out->y += last.state.vy * seconds;
        out->z += last.state.vz * seconds;
        return true;
    }

private:
    static float Mix(float a, float b, float t) { return a + (b - a) * t; }
    // The value that `share` of the given ones do not exceed.
    static double Percentile(std::vector<double>& values, double share) {
        const size_t index = static_cast<size_t>(share * static_cast<double>(values.size() - 1) + 0.5);
        std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index), values.end());
        return values[index];
    }
    void Retarget() {
        double fastest = timing_.front().offset;
        for (const Timing& t : timing_) fastest = std::min(fastest, t.offset);
        std::vector<double> jitter, gaps;
        for (const Timing& t : timing_) {
            jitter.push_back(t.offset - fastest);
            if (t.gap > 0 && t.gap < 500) gaps.push_back(t.gap);
        }
        // before there is something to measure: two states' worth
        const double gap = gaps.size() >= 5 ? Percentile(gaps, 0.95) : 2.0 * kMoveIntervalMs;
        delay_ = std::clamp(gap + Percentile(jitter, 0.95) + kDelayMarginMs, kMinDelayMs, kMaxDelayMs);
        target_ = fastest + delay_;
    }
    struct Entry {
        double time;
        MoveState state;
    };
    struct Timing {
        double offset, gap;
    };
    std::deque<Entry> samples_;
    std::deque<Timing> timing_;
    uint32_t lastSent_ = 0;
    double lastArrival_ = 0, lastSample_ = 0;
    double offset_ = 0, target_ = 0, delay_ = 0;
    bool playing_ = false;
};

}  // namespace mdmp
