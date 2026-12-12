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
    } else if (name == "arrow" && a.size() >= 5) {
        // an arrow standing at x y z, yaw and pitch in degrees, for a minute
        ArrowFlies(0x7000 + static_cast<uint32_t>(arrows_.size()), 0,
                   {at(0), at(1), at(2), std::cos(at(3) * 0.017453293f), std::sin(at(3) * 0.017453293f), 0});
        ArrowEnded(arrows_.back().id, kArrowStuck, {at(0), at(1), at(2), 0, 0, 0});
        arrows_.back().endPitch = at(4);
        arrows_.back().gone = GetTickCount64() + 60000;
        return log("arrow: put at " + std::to_string(a[0]) + " " + std::to_string(a[1]) + " " + std::to_string(a[2]));
    } else if (name == "bow" && !a.empty()) {
        own_.bowDraw = a[0] < 0 ? -1.0f : at(0) / 100.0f;  // a forced draw in percent (the real one overrides it each tick)
        forcedBow_ = a[0] >= 0;
        return log("bow: draw " + std::to_string(a[0]) + " %");
    } else if (name == "bowl" && a.size() >= 3) {
        for (size_t i = 0; i < 3; i++) bow_.left[i] = at(i);
    } else if (name == "bowlp" && direction(bow_.leftPole)) {
    } else if (name == "bowlr" && !a.empty()) {
        bow_.leftRoll = at(0);
    } else if (name == "bowf" && a.size() >= 3) {
        for (size_t i = 0; i < 3; i++) bow_.from[i] = at(i);
    } else if (name == "bowr" && a.size() >= 3) {
        for (size_t i = 0; i < 3; i++) bow_.right[i] = at(i);
    } else if (name == "bowrp" && direction(bow_.rightPole)) {
    } else if (name == "bowrr" && !a.empty()) {
        bow_.rightRoll = at(0);
    } else if (name == "fence" && !a.empty()) {
        // a forced pose of the sword's arm: dir (0..3), phase in hundredths (0..300), block 0/1; dir -1 lets it go
        own_.fenceDir = a[0] < 0 ? -1 : static_cast<int>(a[0]);
        own_.fencePhase = at(1) / 100.0f;
        own_.fenceBlock = a.size() > 2 && a[2] != 0;
        forcedFence_ = a[0] >= 0;
        return log("fence: dir " + std::to_string(a[0]));
    } else if (name == "fencew" && a.size() >= 4 && a[0] >= 0 && a[0] < kBlows) {
        for (size_t i = 0; i < 3; i++) fence_.wind[a[0]][i] = at(i + 1);
    } else if (name == "fences" && a.size() >= 4 && a[0] >= 0 && a[0] < kBlows) {
        for (size_t i = 0; i < 3; i++) fence_.strike[a[0]][i] = at(i + 1);
    } else if (name == "fencer" && a.size() >= 3) {
        for (size_t i = 0; i < 3; i++) fence_.rest[i] = at(i);
    } else if (name == "fencep" && direction(fence_.pole)) {
    } else if (name == "fencel" && a.size() >= 3) {
        for (size_t i = 0; i < 3; i++) fence_.left[i] = at(i);
    } else if (name == "fencelp" && direction(fence_.leftPole)) {
    } else if (name == "fencelr" && !a.empty()) {
        fence_.leftRoll = at(0);
    } else if (name == "fencerr" && !a.empty()) {
        fence_.restRoll = at(0);
    } else if (name == "fencerw" && a.size() >= 2 && a[0] >= 0 && a[0] < kBlows) {
        fence_.windRoll[a[0]] = at(1);
    } else if (name == "fencers" && a.size() >= 2 && a[0] >= 0 && a[0] < kBlows) {
        fence_.strikeRoll[a[0]] = at(1);
    } else if (name == "seat" && a.size() >= 2) {
        SetRiderSeat(at(0), at(1));
        return log("rider: seat " + std::to_string(a[0]) + " forward, " + std::to_string(a[1]) + " up");
    } else if (name == "probe") {
        probe_ = true;
        return;
    } else {
        return log("order carry." + name + " is not known or lacks arguments");
    }
    tuningRevision_++;
    log("carry: tuned (" + name + ")");
}

void Avatars::ProbeOwn(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const auto visible = unreal.Describe(unreal.FindObjects({{"IsVisible", "SceneComponent"}})[0]);
    const char* names[] = {"Mesh", "Torso", "Hair", "Hat", "Beard", "FirstPersonMesh", "FPMesh", "Hands", "Arms", "FP_Mesh", "Legs"};
    const char* flags[] = {"bVisible", "bHiddenInGame", "bOwnerNoSee", "bOnlyOwnerSee"};
    for (const char* name : names) {
        const uintptr_t part = objects.pawn ? unreal.Member(objects.pawn, name) : 0;
        if (!part) continue;
        std::string line = std::string("probe ") + name + ":";
        if (visible.object) {
            Call ask(visible);
            line += unreal.Invoke(part, ask) ? (ask.Get<bool>("ReturnValue") ? " visible" : " hidden") : " ?";
        }
        for (const char* flag : flags) {
            const int32_t at = unreal.PropertyOffset(part, flag);
            uint8_t byte = 0;
            char text[64];
            if (at >= 0 && unreal.Read(part + at, &byte, 1)) std::snprintf(text, sizeof(text), " %s@%d=0x%02x", flag, at, byte);
            else std::snprintf(text, sizeof(text), " %s=-", flag);
            line += text;
        }
        log(line);
    }
}

}  // namespace mdmp::game
#endif
