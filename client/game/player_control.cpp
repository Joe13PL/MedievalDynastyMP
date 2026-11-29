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
struct Vector2 {
    float x, y;
};
constexpr uint8_t kMoveNone = 0, kMoveWalking = 1;  // EMovementMode
constexpr uint64_t kCheckEveryMs = 500;
// E_EquipmentCategories: the slot in which a new game puts its torch (read in the game on 2026-11-26; 1 to 3 are the
// shoes, trousers and shirt).
constexpr uint8_t kTorchSlot = 8;
constexpr uint8_t kStateInGame = 4;  // MD_GameState (UGI_MedievalDynastyBase::MDGameState)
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

const char* PlayerControl::Ask(Unreal& unreal, uintptr_t object, const char* function, const Log& log) {
    const Function description = unreal.Describe(unreal.FindFunction(object, function));
    if (!description.object) {
        Problem(std::string("no function ") + function, log);
        return "?";
    }
    Call call(description);
    if (!call.Valid() || !unreal.Invoke(object, call)) return "?";
    return call.Get<bool>("ReturnValue") ? "yes" : "no";
}

void PlayerControl::HoldInput(Unreal& unreal, const PlayerObjects& objects, bool taken, const Log& log) {
    if (!objects.pawn || !unreal.CallsEnabled()) return;
    const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
    // the controller counts these: one "no longer" for the one "ignore"
    const auto ignore = [&](uintptr_t on, bool value) {
        const bool move = CallOn(unreal, on, "SetIgnoreMoveInput", [value](Call& c) { c.Set("bNewMoveInput", value); }, log);
        const bool look = CallOn(unreal, on, "SetIgnoreLookInput", [value](Call& c) { c.Set("bNewLookInput", value); }, log);
        return move && look;
    };
    const auto say = [&](uintptr_t on, const std::string& what) {
        log("player control: " + what + " (the game ignores moving: " + Ask(unreal, on, "IsMoveInputIgnored", log) +
            ", looking: " + Ask(unreal, on, "IsLookInputIgnored", log) + ")");
    };
    const bool held = unreal.Alive(heldInput_);
    if (held && (!taken || heldInput_.object != controller)) {
        ignore(heldInput_.object, false);
        say(heldInput_.object, "moving and looking are the player's again");
        heldInput_ = {};
    }
    if (!taken || !controller) return;
    const uint64_t now = GetTickCount64();
    if (!unreal.Alive(heldInput_)) {
        if (!ignore(controller, true)) return;
        heldInput_ = unreal.Reference(controller);
        nextHoldCheck_ = now + kCheckEveryMs;
        say(controller, "moving and looking are held while a window takes the input");
    } else if (now >= nextHoldCheck_) {
        nextHoldCheck_ = now + kCheckEveryMs;
        // the game may reset the counters (ResetIgnoreInputFlags): then ours are set again
        if (std::string_view(Ask(unreal, controller, "IsLookInputIgnored", log)) == "no" && ignore(controller, true))
            say(controller, "the game had let moving and looking go; held again");
    }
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

bool PlayerControl::ScreenOpen(Unreal& unreal, const PlayerObjects& objects) {
    const int32_t at = objects.gameInstance ? unreal.PropertyOffset(objects.gameInstance, "MDGameState") : -1;
    uint8_t state = kStateInGame;
    return at > 0 && unreal.Read(objects.gameInstance + at, &state, 1) && state != kStateInGame;
}

void PlayerControl::KeepHud(Unreal& unreal, uintptr_t hud, const Log& log) {
    const bool hide = !features_.On("hud");
    const bool sameHud = unreal.Alive(hud_) && hud_.object == hud;
    if (sameHud && hudHidden_ == hide) return;
    if (!sameHud && !hide) return;  // a new HUD shows itself
    // the game's own hiding, as its menu's button does; false = no note on the screen about it
    if (!CallOn(unreal, hud, hide ? "HideHUD" : "ShowHUD", [](Call& call) { call.Set("WithNotifications?", false); }, log)) return;
    hud_ = unreal.Reference(hud);
    hudHidden_ = hide;
    log(hide ? "player control: the game's HUD is hidden" : "player control: the game's HUD is shown");
}

// The ragdoll is the game's own: the one after a hard landing, which Space ends. So it is looked at again and again,
// and started anew whenever it has ended while the character is dead. Its moving is ignored too (a counted switch of the
// controller, given back once).
void PlayerControl::KeepDead(Unreal& unreal, uintptr_t pawn, uintptr_t controller, const Log& log) {
    const bool laid = unreal.Alive(deadPawn_) && deadPawn_.object == pawn;
    const uint64_t now = GetTickCount64();
    const auto ignore = [&](uintptr_t on, bool value) {
        return CallOn(unreal, on, "SetIgnoreMoveInput", [value](Call& c) { c.Set("bNewMoveInput", value); }, log);
    };
    const auto lies = [&] { return std::string_view(Ask(unreal, pawn, "IsRagdolling", log)) == "yes"; };
    if (!dead_) {
        if (!deadPawn_.object) return;
        if (laid) {
            if (gettingUp_ && now < nextDeathCheck_) return;
            // the game's own way up, without its animation: the character may be moved at once. Looked at again a moment
            // later, and asked once more while the game says it still lies.
            if (lies() && gettingUp_ < kGetUpTries) {
                gettingUp_++;
                nextDeathCheck_ = now + kCheckEveryMs;
                CallOn(unreal, pawn, "Un_Ragdoll Event", [](Call& c) { c.Set("SkipAnim", true); }, log);
                return;
            }
            log(std::string("player control: the character is up (the game says it lies: ") + (lies() ? "yes" : "no") + ")");
        }
        if (unreal.Alive(deadController_)) ignore(deadController_.object, false);
        deadPawn_ = {};
        deadController_ = {};
        gettingUp_ = 0;
        return;
    }
    gettingUp_ = 0;
    if (!laid) {
        if (!ignore(controller, true)) return;
        deadPawn_ = unreal.Reference(pawn);
        deadController_ = unreal.Reference(controller);
        nextDeathCheck_ = 0;
        log("player control: the character is dead");
    }
    if (now < nextDeathCheck_) return;
    nextDeathCheck_ = now + kCheckEveryMs;
    // the game may reset the counted switches (its ragdoll did, once): then ours is set again
    if (std::string_view(Ask(unreal, controller, "IsMoveInputIgnored", log)) == "no") ignore(controller, true);
    if (!lies()) {
        CallOn(unreal, pawn, "Ragdoll", {}, log);
        log("player control: the character falls");
    }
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

// The game pauses in single player: its menu under Esc does, and a few of its windows. Here the others play on, so a pause
// is taken back in the next frame, by the engine's own SetGamePaused (the function the game pauses with). The engine
// keeps who paused in the world's settings.
void PlayerControl::KeepRunning(Unreal& unreal, uintptr_t world, const Log& log) {
    const uintptr_t settings = unreal.Member(unreal.Member(world, "PersistentLevel"), "WorldSettings");
    if (!settings || !unreal.Member(settings, "PauserPlayerState")) return;
    if (!unreal.Alive(gameplayStatics_)) {
        const auto found = unreal.FindObjects({{"Default__GameplayStatics", "/Script/Engine"}});
        if (!found[0]) {
            Problem("the game is paused and the engine's SetGamePaused was not found", log);
            return;
        }
        gameplayStatics_ = unreal.Reference(found[0]);
    }
    if (!CallOn(unreal, gameplayStatics_.object, "SetGamePaused", [world](Call& call) {
            call.Set("WorldContextObject", world);
            call.Set("bPaused", false);
        }, log))
        return;
    if (unreal.Member(settings, "PauserPlayerState")) {
        Problem("the game stays paused although it was told to go on", log);
        return;
    }
    unpaused_++;
    const uint64_t now = GetTickCount64();
    if (now >= nextUnpauseLog_) {
        nextUnpauseLog_ = now + 10000;
        log("player control: the game paused itself; it goes on (" + std::to_string(unpaused_) + " time(s))");
        unpaused_ = 0;
    }
}

// What the character carries will be the server's (stage M10). Until then, nothing: what a new game gives, and anything
// that gets in later, is taken out by the game's own function. Only the list of items is emptied: the game's
// ClearInventory also took the clothes off the character, and other players are drawn with copies of its meshes
// (client/game/avatars.h). This way the IsEmpty flag stays false, so the list itself is looked at. The torch is worn like
// the clothes and would still come out with its key, so its slot is cleared first.
void PlayerControl::KeepInventoryEmpty(Unreal& unreal, uintptr_t pawn, const Log& log) {
    const uintptr_t inventory = unreal.Member(pawn, "InventoryComponent");
    const int32_t at = inventory ? unreal.PropertyOffset(inventory, "Inventory_New") : -1;
    // a TMap begins with the array of its entries: a pointer, then their number (0 once the map has been cleared)
    int32_t entries = 0;
    if (at < 0 || !unreal.Read(inventory + at + sizeof(uintptr_t), &entries, sizeof(entries))) {
        Problem("the character has no inventory to keep empty", log);
        return;
    }
    if (entries == 0) return;
    CallOn(unreal, inventory, "ClearArmorSlot", [](Call& call) { call.Set("ArmorSlot", kTorchSlot); }, log);
    if (!CallOn(unreal, inventory, "ClearInventory_BPI", [](Call& call) { call.Set("JustClearInventoryMap", true); }, log)) return;
    if (unreal.Read(inventory + at + sizeof(uintptr_t), &entries, sizeof(entries)) && entries == 0)
        log("player control: the game's inventory was emptied");
    else
        Problem("the inventory is not empty after the game's own ClearInventory_BPI", log);
}

namespace {
// the game's ST_Time, in the order of its fields
struct GameTime {
    int32_t hour, minute, second, day, season, year;
};
}  // namespace

// BP_TimeManager_C keeps the game's time: StopTimer and StartTimer hold it and let it go, SetTimeAndWeather sets the time
// and the sky with it, the season too (the leaves, the snow, the temperature: seen in the game, docs/plan-v2.md, N7).
// The time of day is the server's, and its calendar when it says one; else the day, season and year stay the game's.
void PlayerControl::KeepTime(Unreal& unreal, bool on, double seconds, const Calendar& date, const Log& log) {
    const uint64_t now = GetTickCount64();
    if (now < nextTimeCheck_) return;
    nextTimeCheck_ = now + kCheckEveryMs;
    if (!on && !timeStopped_) return;
    if (!unreal.Alive(timeManager_)) {
        timeStopped_ = false;  // another world: its time was not touched yet
        timeShown_ = -1;
        if (now < nextTimeSearch_) return;
        nextTimeSearch_ = now + 3000;  // looking for it goes through every object of the game
        const std::vector<uintptr_t> found = unreal.FindInstances("BP_TimeManager_C");
        if (found.empty()) return;
        timeManager_ = unreal.Reference(found.front());
    }
    const uintptr_t keeper = timeManager_.object;
    if (!on) {
        if (CallOn(unreal, keeper, "StartTimer", {}, log)) log("player control: the game's own time goes on again");
        timeStopped_ = false;
        timeShown_ = -1;
        return;
    }
    if (!timeStopped_) {
        if (!CallOn(unreal, keeper, "StopTimer", {}, log)) return;
        timeStopped_ = true;
    }
    const int minute = static_cast<int>(seconds / 60) % 1440;
    GameTime time{};
    const int32_t offset = unreal.PropertyOffset(keeper, "Time");
    if (offset < 0 || !unreal.Read(keeper + offset, &time, sizeof(time))) return Problem("the game's time cannot be read", log);
    const bool dated = date.season != kNoSeason;
    // the game counts days from 0 within the season
    if (time.hour == minute / 60 && time.minute == minute % 60 && timeShown_ == minute &&
        (!dated || (date == dateShown_ && time.season == date.season)))
        return;
    time.hour = minute / 60;
    time.minute = minute % 60;
    time.second = 0;
    int32_t variation = 0;  // of the day's weather: the game's own
    if (const int32_t at = unreal.PropertyOffset(keeper, "StartWeatherVariation"); at >= 0)
        unreal.Read(keeper + at, &variation, sizeof(variation));
    if (dated) {
        time.season = date.season;
        time.day = date.day - 1;
        time.year = date.year;
        variation = date.weather;
        if (!(date == dateShown_)) log("player control: the server's season in the game: " + std::string(kSeasons[date.season]));
    }
    if (!CallOn(unreal, keeper, "SetTimeAndWeather",
                [&](Call& c) { c.Set("Time", time).Set("DayVariation", variation); }, log))
        return;
    if (timeShown_ < 0) {
        char text[80];
        std::snprintf(text, sizeof(text), "player control: the server's time in the game: %02d:%02d", time.hour, time.minute);
        log(text);
    }
    timeShown_ = minute;
    dateShown_ = date;
}

bool PlayerControl::Project(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z, float* screenX,
                            float* screenY) {
    const uintptr_t controller = objects.pawn ? unreal.Member(objects.pawn, "Controller") : 0;
    if (!controller) return false;
    // asked for many places every frame: what the function takes is read once for each controller
    if (!unreal.Alive(projectOn_) || projectOn_.object != controller) {
        project_ = unreal.Describe(unreal.FindFunction(controller, "ProjectWorldLocationToScreen"));
        projectOn_ = unreal.Reference(controller);
    }
    Call call(project_);
    call.Set("WorldLocation", Vector3{x, y, z});
    call.Set("bPlayerViewportRelative", false);
    if (!call.Valid() || !unreal.Invoke(controller, call) || !call.Get<bool>("ReturnValue")) return false;
    const Vector2 at = call.Get<Vector2>("ScreenLocation");
    *screenX = at.x;
    *screenY = at.y;
    return std::isfinite(at.x) && std::isfinite(at.y);
}

bool PlayerControl::Sees(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z) {
    const uintptr_t controller = objects.pawn ? unreal.Member(objects.pawn, "Controller") : 0;
    const uintptr_t cameraManager = controller ? unreal.Member(controller, "PlayerCameraManager") : 0;
    if (!cameraManager) return true;
    if (!traceSought_) {
        traceSought_ = true;
        const auto found = unreal.FindObjects({{"Default__KismetSystemLibrary", "/Script/Engine"},
                                               {"LineTraceSingle", "KismetSystemLibrary"},
                                               {"GetCameraLocation", "PlayerCameraManager"}});
        systemLibrary_ = found[0];
        trace_ = unreal.Describe(found[1]);
        camera_ = unreal.Describe(found[2]);
    }
    if (!systemLibrary_ || !trace_.object || !camera_.object) return true;
    Call from(camera_);
    if (!unreal.Invoke(cameraManager, from)) return true;
    // the visibility channel, simple shapes, nothing drawn; the player's own character does not stand in the way
    Call trace(trace_);
    trace.Set("WorldContextObject", objects.pawn).Set("Start", from.Get<Vector3>("ReturnValue")).Set("End", Vector3{x, y, z})
        .Set("TraceChannel", uint8_t{0}).Set("bTraceComplex", false).Set("DrawDebugType", uint8_t{0}).Set("bIgnoreSelf", true);
    return !trace.Valid() || !unreal.Invoke(systemLibrary_, trace) || !trace.Get<bool>("ReturnValue");
}

bool PlayerControl::Look(Unreal& unreal, const PlayerObjects& objects, float pitch, float yaw, const Log& log) {
    const uintptr_t controller = objects.pawn ? unreal.Member(objects.pawn, "Controller") : 0;
    return controller && std::isfinite(pitch) && std::isfinite(yaw) &&
           CallOn(unreal, controller, "SetControlRotation", [pitch, yaw](Call& c) { c.Set("NewRotation", Rotator{pitch, yaw, 0}); },
                  log);
}

void PlayerControl::Tick(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    if (!objects.pawn || !unreal.CallsEnabled()) return;
    if (!features_.On("pause")) KeepRunning(unreal, objects.world, log);  // every frame: a pause stops all the others see
    const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
    if (!controller) return;
    if (frozen_ || frozenPawn_.object) KeepFrozen(unreal, objects.pawn, controller, log);  // every frame while it matters
    if (dead_ || deadPawn_.object) KeepDead(unreal, objects.pawn, controller, log);
    if (features_.On("sprint")) {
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
    if (!features_.On("inventory")) KeepInventoryEmpty(unreal, objects.pawn, log);
    if (const uintptr_t hud = unreal.Member(controller, "UI_PlayerHUDReference")) KeepHud(unreal, hud, log);
}

bool PlayerControl::PutBack(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z, float yaw,
                            const Log& log) {
    if (!objects.pawn) return false;
    // what moves it there must not carry it on from the new place
    CallOn(unreal, unreal.Member(objects.pawn, "CharacterMovement"), "StopMovementImmediately", {}, log);
    return Teleport(unreal, objects, x, y, z, yaw, log, false);
}

bool PlayerControl::Teleport(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z, float yaw, const Log& log,
                             bool turnView) {
    if (!objects.pawn || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(yaw)) return false;
    const Function description = unreal.Describe(unreal.FindFunction(objects.pawn, "K2_TeleportTo"));
    // The game refuses a place inside something, as where the ground lies higher than the place asked for: then a
    // little higher is tried, and the character drops from there. The server allows that much (kPlaceSlack and more).
    for (const float lift : {0.0f, 80.0f, 160.0f, 300.0f}) {
        Call call(description);
        call.Set("DestLocation", Vector3{x, y, z + lift});
        call.Set("DestRotation", Rotator{0, yaw, 0});
        if (!call.Valid() || !unreal.Invoke(objects.pawn, call)) break;
        if (!call.Get<bool>("ReturnValue")) continue;
        if (turnView) Look(unreal, objects, 0, yaw, log);  // the camera looks the way the character now faces
        char text[160];
        std::snprintf(text, sizeof(text), "player control: teleported to %.0f %.0f %.0f (%.0f higher than asked)", x, y,
                      z + lift, lift);
        log(text);
        return true;
    }
    log("player control: the teleport was refused (is the place inside something?)");
    return false;
}

}  // namespace mdmp::game
