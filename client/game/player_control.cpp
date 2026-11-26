#include "player_control.h"

#include <windows.h>

#include <cmath>
#include <cstdio>

namespace mdmp::game {

namespace {
struct Vector3 {
    float x, y, z;
};
struct Rotator {
    float pitch, yaw, roll;
};
constexpr uint8_t kMoveNone = 0, kMoveWalking = 1;  // EMovementMode
constexpr uint64_t kCheckEveryMs = 500;
// AMD_PlayerState's own switches, as the game's custom game settings use them. Tried in the game on 2026-11-26: food
// and water stop falling, and a blow that kills without them takes nothing with bUnlimitedHP.
constexpr const char* kSwitches[] = {"bUnlimitedHP", "bUnlimitedFood", "bUnlimitedWater"};
}  // namespace

void PlayerControl::Problem(const std::string& text, const Log& log) {
    if (text == lastProblem_) return;
    lastProblem_ = text;
    log("player control: " + text);
}

bool PlayerControl::CallOn(Unreal& unreal, uintptr_t object, const char* function, const std::function<void(Call&)>& set,
                           const Log& log) {
    const Function description = unreal.Describe(unreal.FindFunction(object, function));
    if (!description.object) {
        Problem(std::string("no function ") + function, log);
        return false;
    }
    Call call(description);
    if (set) set(call);
    if (!call.Valid() || !unreal.Invoke(object, call)) {
        Problem(std::string("the call of ") + function + " was refused", log);
        return false;
    }
    return true;
}

void PlayerControl::KeepSimulationOff(Unreal& unreal, uintptr_t state, const Log& log) {
    bool changed = false;
    for (const char* name : kSwitches) {
        bool on = false;
        if (!unreal.GetBool(state, name, &on)) {
            Problem(std::string("the player state has no switch ") + name, log);
            return;
        }
        if (!on) changed = unreal.SetBool(state, name, true) || changed;
    }
    if (changed) {
        const bool again = unreal.Alive(state_) && state_.object == state;
        state_ = unreal.Reference(state);
        log(again ? "player control: the game had turned needs or damage back on; off again"
                  : "player control: needs, damage and death are off");
    }
}

void PlayerControl::KeepHud(Unreal& unreal, uintptr_t hud, const Log& log) {
    const bool hide = hideHud_;
    const bool sameHud = unreal.Alive(hud_) && hud_.object == hud;
    if (sameHud && hudHidden_ == hide) return;
    if (!sameHud && !hide) return;  // a new HUD shows itself
    // the game's own hiding, as its menu's button does; false = no note on the screen about it
    if (!CallOn(unreal, hud, hide ? "HideHUD" : "ShowHUD", [](Call& call) { call.Set("WithNotifications?", false); }, log)) return;
    hud_ = unreal.Reference(hud);
    hudHidden_ = hide;
    log(hide ? "player control: the game's HUD is hidden" : "player control: the game's HUD is shown");
}

void PlayerControl::KeepFrozen(Unreal& unreal, uintptr_t pawn, uintptr_t controller, const Log& log) {
    const uintptr_t movement = unreal.Member(pawn, "CharacterMovement");
    const bool held = unreal.Alive(frozenPawn_) && frozenPawn_.object == pawn;
    if (!frozen_) {
        if (!held) return;
        // the controller counts these: one "no longer" for the one "ignore" below
        if (unreal.Alive(frozenController_))
            CallOn(unreal, frozenController_.object, "SetIgnoreMoveInput", [](Call& c) { c.Set("bNewMoveInput", false); }, log);
        CallOn(unreal, movement, "SetMovementMode", [](Call& c) {
            c.Set("NewMovementMode", kMoveWalking);
            c.Set("NewCustomMode", uint8_t{0});
        }, log);
        frozenPawn_ = {};
        log("player control: the character is free again");
        return;
    }
    if (!held) {
        if (!CallOn(unreal, controller, "SetIgnoreMoveInput", [](Call& c) { c.Set("bNewMoveInput", true); }, log)) return;
        frozenPawn_ = unreal.Reference(pawn);
        frozenController_ = unreal.Reference(controller);
        log("player control: the character is frozen");
    }
    // the game's movement states may start the movement again: it is stopped whenever it has
    uint8_t mode = kMoveNone;
    const int32_t at = unreal.PropertyOffset(movement, "MovementMode");
    if (at > 0 && unreal.Read(movement + at, &mode, 1) && mode != kMoveNone) {
        CallOn(unreal, movement, "StopMovementImmediately", {}, log);
        CallOn(unreal, movement, "DisableMovement", {}, log);
    }
}

void PlayerControl::Tick(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    if (!objects.pawn || !unreal.CallsEnabled()) return;
    const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
    if (!controller) return;
    if (frozen_ || frozenPawn_.object) KeepFrozen(unreal, objects.pawn, controller, log);  // every frame while it matters
    if (!sprintBlocked_) {
        sprintStopped_ = false;
    } else if (!sprintStopped_) {
        // a sprint that is running when the block comes ends as when the key is let go
        sprintStopped_ = true;
        CallOn(unreal, objects.pawn, "ReleasedInput_Sprint", {}, log);
        log("player control: sprinting is blocked");
    }
    const uint64_t now = GetTickCount64();
    if (now < nextCheck_) return;
    nextCheck_ = now + kCheckEveryMs;
    if (const uintptr_t state = unreal.Member(controller, "PlayerState")) KeepSimulationOff(unreal, state, log);
    if (const uintptr_t hud = unreal.Member(controller, "UI_PlayerHUDReference")) KeepHud(unreal, hud, log);
}

bool PlayerControl::Teleport(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z, float yaw, const Log& log) {
    if (!objects.pawn || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(yaw)) return false;
    const Function description = unreal.Describe(unreal.FindFunction(objects.pawn, "K2_TeleportTo"));
    Call call(description);
    call.Set("DestLocation", Vector3{x, y, z});
    call.Set("DestRotation", Rotator{0, yaw, 0});
    if (!call.Valid() || !unreal.Invoke(objects.pawn, call) || !call.Get<bool>("ReturnValue")) {
        log("player control: the teleport was refused (is the place inside something?)");
        return false;
    }
    // the camera looks the way the character now faces
    if (const uintptr_t controller = unreal.Member(objects.pawn, "Controller"))
        CallOn(unreal, controller, "SetControlRotation", [yaw](Call& c) { c.Set("NewRotation", Rotator{0, yaw, 0}); }, log);
    char text[128];
    std::snprintf(text, sizeof(text), "player control: teleported to %.0f %.0f %.0f", x, y, z);
    log(text);
    return true;
}

}  // namespace mdmp::game
