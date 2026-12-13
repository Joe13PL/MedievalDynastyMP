#include "player_control.h"

#include <windows.h>

#include <algorithm>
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
    if (handState_ != Hand::Free && entries == 1) return;  // what is in the hand
    handState_ = Hand::Free;  // more than that came in: all of it goes, and the hand is filled anew
    CallOn(unreal, inventory, "ClearArmorSlot", [](Call& call) { call.Set("ArmorSlot", kTorchSlot); }, log);
    if (!CallOn(unreal, inventory, "ClearInventory_BPI", [](Call& call) { call.Set("JustClearInventoryMap", true); }, log)) return;
    if (unreal.Read(inventory + at + sizeof(uintptr_t), &entries, sizeof(entries)) && entries == 0)
        log("player control: the game's inventory was emptied");
    else
        Problem("the inventory is not empty after the game's own ClearInventory_BPI", log);
}

std::string PlayerControl::HeldClass(Unreal& unreal, uintptr_t pawn) {
    const uintptr_t held = unreal.Member(pawn, "HeldItem");
    const std::string name = held ? unreal.ClassName(held) : std::string();
    return name.find("_Hands") == std::string::npos ? name : std::string();
}

bool PlayerControl::TakeOut(Unreal& unreal, uintptr_t pawn, const Log& log) {
    const uintptr_t inventory = unreal.Member(pawn, "InventoryComponent");
    if (!namesReady_) {
        std::string why;
        namesReady_ = names_.Prepare(unreal, &why);
        if (!namesReady_) Problem("in the hand: " + why, log);
    }
    const uint64_t row = namesReady_ && inventory ? names_.MakeName(unreal, hand_) : 0;
    if (!row) return false;
    if (!CallOn(unreal, inventory, "ClearInventory_BPI", [](Call& c) { c.Set("JustClearInventoryMap", true); }, log)) return false;
    const bool given = CallOn(unreal, inventory, "AddItemToInventory_BPI", [row](Call& c) {
        c.Set("Server", true).Set("ItemId", row).Set("Count", int32_t{1}).Set("PassCondition", false)
            .Set("CurrentHP", 0.0f).Set("MaxHP", 0.0f).Set("Capacity", int32_t{0}).Set("Freshness", 1.0f)
            .Set("Ownership", uint8_t{0}).Set("DisplayNotification", false).Set("UpdateInventory", true)
            .Set("CountAsPickUp", false).Set("NotificationDelay", 0.0f);
    }, log);
    return given &&
           CallOn(unreal, inventory, "AssignToQuickSlot_NoSplit", [row](Call& c) {
               c.Set("QuickSlotID", int32_t{0}).Set("ItemName", row).Set("ArrayID", int32_t{0});
           }, log) &&
           CallOn(unreal, pawn, "SelectQuickSlot",
                  [](Call& c) { c.Set("SelectedQuickSlotID", int32_t{0}).Set("DrawWeapon?", true); }, log);
}

void PlayerControl::EmptyHand(Unreal& unreal, uintptr_t pawn, const Log& log) {
    handState_ = Hand::Free;
    const uintptr_t inventory = unreal.Member(pawn, "InventoryComponent");
    if (!inventory) return;
    CallOn(unreal, inventory, "ClearQuickSlot", [](Call& c) { c.Set("QuickSlotID", int32_t{0}); }, log);
    CallOn(unreal, inventory, "ClearInventory_BPI", [](Call& c) { c.Set("JustClearInventoryMap", true); }, log);
}

// The server's thing in the hand, drawn and put away with the game's own animations.
void PlayerControl::KeepHand(Unreal& unreal, uintptr_t pawn, const Log& log) {
    const uint64_t now = GetTickCount64();
    if (handPawn_.object != pawn || !unreal.Alive(handPawn_)) {
        handPawn_ = unreal.Reference(pawn);  // another character (another world): nothing was taken out on it
        handState_ = Hand::Free;
        handFailures_ = 0;
        handNext_ = now + 1000;
    }
    if (features_.On("inventory")) {
        handState_ = Hand::Free;
        return;
    }
    switch (handState_) {
    case Hand::Free:
        if (hand_.empty() || dead_ || handFailures_ >= kHandTries || now < handNext_) return;
        if (TakeOut(unreal, pawn, log)) {
            out_ = hand_;
            handState_ = Hand::Out;
            log("player control: " + out_ + " is taken into the hand");
        } else {
            handFailures_++;
        }
        handNext_ = now + 1500;  // the drawing takes a moment
        return;
    case Hand::Out:
        if (hand_ != out_) {
            if (!HeldClass(unreal, pawn).empty()) CallOn(unreal, pawn, "PressedInput_HolsterHoldableItem", {}, log);
            handState_ = Hand::PuttingAway;
            handSince_ = now;
            handNext_ = now + 200;
            return;
        }
        if (now < handNext_) return;
        handNext_ = now + 1500;
        if (!HeldClass(unreal, pawn).empty()) {
            handFailures_ = 0;
            return;
        }
        // it did not come out, or something put it away
        if (++handFailures_ >= kHandTries) {
            log("player control: " + out_ + " cannot be taken into the hand in this game");
            EmptyHand(unreal, pawn, log);
            return;
        }
        CallOn(unreal, pawn, "SelectQuickSlot",
               [](Call& c) { c.Set("SelectedQuickSlotID", int32_t{0}).Set("DrawWeapon?", true); }, log);
        return;
    case Hand::PuttingAway:
        if (now < handNext_) return;
        handNext_ = now + 200;
        if (!HeldClass(unreal, pawn).empty()) {
            if (now - handSince_ < 3000) return;
            CallOn(unreal, pawn, "DestroyHeldItem", {}, log);
        }
        EmptyHand(unreal, pawn, log);
        handNext_ = now + 200;
        return;
    }
}

namespace {
// The game's blows of the first person, one for each direction (Blow): its one-handed swings that go that way in the
// third person (client/game/avatars.cpp, kFightClips). It has no thrust of the first person with one hand: the quick
// second swing from the right stands for it. `top`: seconds in, where the wind-up is highest.
struct OwnBlowPath {
    const char* path;  // under /Game/GFX/Characters/Male/Mature/Animations/
    float top;
};
constexpr OwnBlowPath kOwnBlows[kBlows] = {
    {"Combat/FP/AttackOneHand/AM_AOH_ComboFromRight_1", 0.35f},
    {"Combat/FP/AttackOneHand/AM_AOH_ComboFromLeft_1", 0.35f},
    {"Combat/FP/AttackOneHand/AM_AOH_ComboFromRight_3", 0.38f},
    {"Combat/FP/AttackOneHand/AM_AOH_ComboFromRight_2", 0.06f},
};
constexpr uint64_t kFenceWindMs = 350;    // the sword's arm on a horse: the wind-up ...
constexpr float kFenceStrikeMs = 220;     // ... the blow ...
constexpr float kFenceEndMs = 600;        // ... and when the arm is back at rest, from the release
constexpr float kBowDrawMs = 700;    // the draw of the game's bow from rest to full
constexpr float kFullDraw = 5000;    // the strength of a full draw, to the character's and to the bow's animation blueprint
constexpr float kBowDrawnAt = 0.5f;  // seconds into the thrust where the arm holds the bow out, for a draw on a horse
constexpr uint64_t kAimWindowMs = 250;  // the mouse's way over this long ...
constexpr float kAimLeastTurn = 1.5f;   // ... is a direction when the view turned this many degrees
}  // namespace

// A swing is one of the held tool's first combo swings, played as an animation. Its hit comes with it, as in the game,
// with its sound; what it would do to the tree or rock is blocked (BP_MasterFoliage_C.ToolInteract).
void PlayerControl::KeepSwinging(Unreal& unreal, uintptr_t pawn, const Log& log) {
    const uint64_t now = GetTickCount64();
    if (!swing_ || dead_ || features_.On("combat")) {
        swings_ = 0;
        swingsNone_ = false;
        nextSwing_ = now + 300;
        return;
    }
    // once the tool is out
    if (handState_ != Hand::Out || hand_ != out_ || HeldClass(unreal, pawn).empty()) {
        if (nextSwing_ < now + 600) nextSwing_ = now + 600;
        return;
    }
    if (now < nextSwing_) return;
    nextSwing_ = now + 2000;
    const uintptr_t held = unreal.Member(pawn, "HeldItem");
    uintptr_t montage = 0;
    for (const char* list : {"InitialComboMontages_Male_FP", "InitialComboMontages_Female_FP"}) {
        const int32_t at = held ? unreal.PropertyOffset(held, list) : -1;
        uintptr_t data = 0;
        int32_t count = 0;
        if (at < 0 || !unreal.Read(held + at, &data, sizeof(data)) ||
            !unreal.Read(held + at + sizeof(uintptr_t), &count, sizeof(count)) || !data || count <= 0 || count > 16)
            continue;
        if (unreal.Read(data + sizeof(uintptr_t) * static_cast<size_t>(swings_ % count), &montage, sizeof(montage)) && montage)
            break;
    }
    if (!montage) {
        if (!swingsNone_) log("player control: " + out_ + " has no swing");
        swingsNone_ = true;
        return;
    }
    const Function play = unreal.Describe(unreal.FindFunction(pawn, "PlayAnimMontage"));
    Call call(play);
    call.Set("AnimMontage", montage).Set("InPlayRate", 1.0f).Set("StartSectionName", uint64_t{0});
    if (!call.Valid() || !unreal.Invoke(pawn, call)) return Problem("the swing was refused", log);
    const float seconds = call.Get<float>("ReturnValue");
    if (seconds > 0.2f && seconds < 10) nextSwing_ = now + static_cast<uint64_t>(seconds * 1000) + 200;
    if (!swings_) log("player control: working with " + out_);
    swings_++;
}

// The weapon in the hand, swung as the game's own left button does it (its attack, its combo), held up as its right one
// does; the game's hit itself leaves the world alone (the feature "combat" is off) and does not reach the others'
// characters: what a swing hits is the server's. Only while the weapon is out.
void PlayerControl::KeepFighting(Unreal& unreal, uintptr_t pawn, const Log& log) {
    for (const auto& [blocked, amount] : hurts_) {
        const float shown = std::clamp(amount, 0.0f, 100.0f);
        CallOn(unreal, pawn, blocked ? "OnHitBlocked" : "OnHitNotBlocked", [shown](Call& c) { c.Set("ReceivedDamage", shown); },
               log);
    }
    hurts_.clear();
    const bool out = !dead_ && handState_ == Hand::Out && hand_ == out_ && !HeldClass(unreal, pawn).empty();
    const uintptr_t held = out ? unreal.Member(pawn, "HeldItem") : 0;
    const uintptr_t mesh = unreal.Member(pawn, "Mesh");
    const uintptr_t instance = mesh ? unreal.Member(mesh, "AnimScriptInstance") : 0;
    const auto onMontage = [&](const char* function, const std::function<void(Call&)>& set) {
        return instance && unreal.Alive(own_.montage) && CallOn(unreal, instance, function, set, log);
    };
    const uint64_t now = GetTickCount64();
    bool mounted = false;
    if (instance) {
        const int32_t at = unreal.PropertyOffset(instance, "IsMounted");
        uint8_t flag = 0;
        mounted = at > 0 && unreal.Read(instance + static_cast<uintptr_t>(at), &flag, 1) && flag;
    }
    fenceMounted_ = mounted && held && !ranged_ && !frozen_;
    riderBow_ = mounted && held && ranged_ && !frozen_;
    mounted_ = mounted;
    if (mounted && aimed_ == Blow::Overhead) aimed_ = Blow::Thrust;
    for (const auto& [phase, blow] : attacks_) {
        if (fenceMounted_) {
            // a sword on a horse: no montage (the rider's animation has none of the game's blows), Avatars draws the arm
            if (phase == kSwingReady) {
                fenceDir_ = static_cast<int>(blow) % kBlows;
                fenceFrom_ = now;
                fenceRelease_ = 0;
                if (!(blowsPlayed_ & (1u << 8))) log(std::string("player control: the sword's arm on a horse, the blow ") + kBlowNames[fenceDir_]);
                blowsPlayed_ |= 1u << 8;
            } else if (phase == kSwingRelease) {
                if (fenceDir_ >= 0 && !fenceRelease_) fenceRelease_ = now;
            } else {
                fenceDir_ = -1;
            }
            continue;
        }
        if (ranged_ && held && !frozen_ && mounted) {
            // a bow on a horse: no montage, Avatars draws the arms (BowDraw)
            if (phase == kSwingReady) {
                if (!drawing_) log("player control: the bow is drawn on a horse");
                drawing_ = true, drawFrom_ = now, drawEnd_ = 0;
                continue;
            }
            if (drawing_ && phase == kSwingRelease) {
                drawEnd_ = now + 350;  // the arrow goes with the release
                continue;
            }
            if (drawing_) {  // a draw that was let down without the shot
                drawing_ = false;
                continue;
            }
        }
        if (ranged_ && held && !frozen_ && !mounted && phase == kSwingReady) {
            // a bow is not swung: the game's own aiming pose lifts it, with the arms only. On a horse the rider's animation
            // blueprint takes the arms to the reins and leaves out the weapon's poses (seen in the game): there the
            // drawn bow is the thrust of the first person held at its far end, below
            for (const uintptr_t target : {held, pawn}) CallOn(unreal, target, "StartAiming", {}, log);
            if (!bowUp_) log("player control: the bow is held up for the draw");
            if (!bowUp_ || bowDownAt_) drawFrom_ = now;
            bowUp_ = true;
            bowDownAt_ = 0;
            continue;
        }
        if (bowUp_ && phase == kSwingRelease) {
            bowDownAt_ = now + 350;  // the arrow goes with the release; the bow stays up a moment
            continue;
        }
        if (bowUp_ && phase != kSwingReady) {  // a draw that was let down without the shot
            bowDownAt_ = now;
            continue;
        }
        if (phase == kSwingReady) {
            if (!held || !armed_ || frozen_) {
                if (!blowsTold_) log(std::string("player control: no blow shown: ") + (!held ? "nothing in the hand" : !armed_ ? "unarmed" : "held still"));
                blowsTold_ = true;
                continue;
            }
            const int which = static_cast<int>(blow) % kBlows;
            if (!unreal.Alive(ownBlows_[which])) {
                std::string why;
                if (!namesReady_) namesReady_ = names_.Prepare(unreal, &why);
                const uintptr_t montage =
                    namesReady_ ? names_.Load(unreal, std::string("/Game/GFX/Characters/Male/Mature/Animations/") + kOwnBlows[which].path) : 0;
                if (!montage) {
                    log(std::string("player control: the game's blow ") + kOwnBlows[which].path + " cannot be had");
                    continue;
                }
                ownBlows_[which] = unreal.Reference(montage);
            }
            const uintptr_t montage = ownBlows_[which].object;
            const Function play = unreal.Describe(unreal.FindFunction(pawn, "PlayAnimMontage"));
            Call call(play);
            call.Set("AnimMontage", montage).Set("InPlayRate", 1.0f).Set("StartSectionName", uint64_t{0});
            const bool played = call.Valid() && unreal.Invoke(pawn, call) && call.Get<float>("ReturnValue") > 0;
            if (!(blowsPlayed_ & (1u << which))) {
                blowsPlayed_ |= 1u << which;
                log(std::string("player control: the blow ") + kBlowNames[which] + (played ? " plays (" + std::to_string(call.Get<float>("ReturnValue")) + " s)" : std::string(" was refused")));
            }
            if (!played) continue;
            const float top = ranged_ ? kBowDrawnAt : kOwnBlows[which].top;
            own_ = {ownBlows_[which], blow, now + static_cast<uint64_t>(top * 1000), false};
        } else if (phase == kSwingRelease) {
            if (own_.paused) onMontage("Montage_Resume", [&](Call& c) { c.Set("Montage", own_.montage.object); });
            own_.topAt = 0;
            own_.paused = false;
        } else {
            onMontage("Montage_Stop", [&](Call& c) { c.Set("InBlendOutTime", 0.25f).Set("Montage", own_.montage.object); });
            own_ = {};
        }
    }
    attacks_.clear();
    if (fenceDir_ >= 0 && (!fenceMounted_ || (fenceRelease_ && static_cast<float>(now - fenceRelease_) >= kFenceEndMs))) fenceDir_ = -1;
    if (drawing_ && (!held || !ranged_ || !mounted || (drawEnd_ && now >= drawEnd_))) drawing_ = false;
    // The draw itself is the game's: its strength makes the character's arms pull, and the stretch of the bow's own
    // animation blueprint bends it and takes the string along. Both go from nothing to full over the draw and back at once
    // when the arrow goes, and are given every tick while the bow is up. (The bow's "Set Bow Stretch" is not used: it
    // works out the value from the speed of the game's arrow, which is not the one flying here.)
    if (bowUp_ && held && ranged_) {
        const float draw =
            bowDownAt_ ? 0.0f : kFullDraw * std::clamp(static_cast<float>(now - drawFrom_) / kBowDrawMs, 0.0f, 1.0f);
        CallOn(unreal, pawn, "Update Range Strength", [draw](Call& c) { c.Set("Strength", draw); }, log);
        if (const uintptr_t bowMesh = unreal.Member(held, "SkeletalMesh"))
            if (const uintptr_t anim = unreal.Member(bowMesh, "AnimScriptInstance"))
                CallOn(unreal, anim, "SetAnimBowStretch", [draw](Call& c) { c.Set("Stretch", draw); }, log);
    }
    if (bowUp_ && (!held || !ranged_ || (bowDownAt_ && now >= bowDownAt_))) {
        if (const uintptr_t bow = held ? held : unreal.Member(pawn, "HeldItem")) CallOn(unreal, bow, "StopAiming", {}, log);
        CallOn(unreal, pawn, "StopAiming", {}, log);
        bowUp_ = false;
        bowDownAt_ = 0;
    }
    if (own_.topAt && !own_.paused && now >= own_.topAt) {  // the top of the wind-up: held there until the blow goes
        own_.paused = true;
        onMontage("Montage_Pause", [&](Call& c) { c.Set("Montage", own_.montage.object); });
    }
    const bool guard = guardWanted_ && armed_ && held && !frozen_;
    if (guard != guardShown_) {
        guardShown_ = guard;
        if (guard) guardSide_ = aimed_;
        CallOn(unreal, pawn, "SetBlocking_Event", [guard](Call& c) { c.Set("Blocking", guard); }, log);
    }
}

bool PlayerControl::Fence(int* dir, float* phase, bool* block) const {
    if (!fenceMounted_) return false;
    *dir = -1, *phase = 0, *block = guardShown_;
    if (guardShown_) *dir = static_cast<int>(guardSide_) % kBlows;
    if (guardShown_ || fenceDir_ < 0) return true;
    const uint64_t now = GetTickCount64();
    *dir = fenceDir_;
    if (!fenceRelease_) {
        *phase = std::clamp(static_cast<float>(now - fenceFrom_) / static_cast<float>(kFenceWindMs), 0.0f, 1.0f);
        return true;
    }
    const float wound = std::clamp(static_cast<float>(fenceRelease_ - fenceFrom_) / static_cast<float>(kFenceWindMs), 0.0f, 1.0f);
    const float r = static_cast<float>(now - fenceRelease_);
    if (r < kFenceStrikeMs) *phase = wound + (2 - wound) * (r / kFenceStrikeMs);
    else *phase = 2 + std::clamp((r - kFenceStrikeMs) / (kFenceEndMs - kFenceStrikeMs), 0.0f, 1.0f);
    return true;
}

float PlayerControl::BowDraw() const {
    if (!drawing_) return riderBow_ ? 0.0f : -1.0f;
    const uint64_t now = GetTickCount64();
    const float drawn = std::clamp(static_cast<float>((drawEnd_ ? drawEnd_ - 350 : now) - drawFrom_) / 600.0f, 0.0f, 1.0f);
    if (!drawEnd_) return drawn;
    return drawn * (1 - std::clamp(static_cast<float>(now - (drawEnd_ - 350)) / 150.0f, 0.0f, 1.0f));
}

float PlayerControl::Nocked() const {
    if (!ranged_ || frozen_) return -1;
    if (drawing_ && !drawEnd_) return BowDraw();
    if (bowUp_ && !bowDownAt_) return std::clamp(static_cast<float>(GetTickCount64() - drawFrom_) / kBowDrawMs, 0.0f, 1.0f);
    return -1;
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

// Which way the mouse went last, as Mount & Blade reads it: the view's turn over the last moments, the larger of across
// and up or down; a turn too small to tell keeps what was chosen before. Right: a blow from the right (the mouse went
// right), Overhead: up, Thrust: down. For a block the same: the side the mouse went to.
void PlayerControl::KeepAim(Unreal& unreal, uintptr_t controller, const Log& log) {
    struct Rotation {
        float pitch, yaw, roll;
    } view{};
    const int32_t at = unreal.PropertyOffset(controller, "ControlRotation");
    if (at < 0 || !unreal.Read(controller + at, &view, sizeof(view)) || !std::isfinite(view.pitch) || !std::isfinite(view.yaw)) return;
    if (mounted_) {
        // on a horse the mouse may turn the camera without the controller's rotation (the rider's input goes to the mount):
        // what the camera does is then the view the mouse chose the direction by
        const uintptr_t manager = unreal.Member(controller, "PlayerCameraManager");
        const Function ask = unreal.Describe(manager ? unreal.FindFunction(manager, "GetCameraRotation") : 0);
        if (ask.object) {
            Call call(ask);
            if (unreal.Invoke(manager, call)) {
                const Rotator camera = call.Get<Rotator>("ReturnValue");
                if (std::isfinite(camera.pitch) && std::isfinite(camera.yaw)) view.pitch = camera.pitch, view.yaw = camera.yaw;
            }
        }
    }
    const uint64_t now = GetTickCount64();
    viewPitch_ = std::remainder(view.pitch, 360.0f);
    viewYaw_ = std::remainder(view.yaw, 360.0f);
    looks_.push_back({now, view.pitch, view.yaw});
    while (looks_.size() > 2 && now - looks_.front().at > kAimWindowMs) looks_.pop_front();
    const auto turn = [](float to, float from) { return std::remainder(to - from, 360.0f); };
    const float across = turn(view.yaw, looks_.front().yaw), up = turn(view.pitch, looks_.front().pitch);
    if (std::max(std::fabs(across), std::fabs(up)) < kAimLeastTurn) return;
    const Blow before = aimed_;
    if (std::fabs(across) >= std::fabs(up)) aimed_ = across > 0 ? Blow::Right : Blow::Left;
    else aimed_ = up > 0 && !mounted_ ? Blow::Overhead : Blow::Thrust;  // on a horse there is no blow from above
    if (aimed_ != before) log(std::string("player control: the mouse chose the direction ") + kBlowNames[static_cast<int>(aimed_) % kBlows]);
}

void PlayerControl::Tick(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    if (!objects.pawn || !unreal.CallsEnabled()) return;
    if (!features_.On("pause")) KeepRunning(unreal, objects.world, log);  // every frame: a pause stops all the others see
    const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
    if (!controller) return;
    if (armed_) KeepAim(unreal, controller, log);
    if (frozen_ || frozenPawn_.object) KeepFrozen(unreal, objects.pawn, controller, log);  // every frame while it matters
    if (!hand_.empty() || handState_ != Hand::Free) KeepHand(unreal, objects.pawn, log);
    if (swing_ || swings_ || swingsNone_) KeepSwinging(unreal, objects.pawn, log);
    if (armed_ || guardShown_ || !attacks_.empty() || !hurts_.empty()) KeepFighting(unreal, objects.pawn, log);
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
    if (!features_.On("inventory") && !keepItems_) KeepInventoryEmpty(unreal, objects.pawn, log);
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
