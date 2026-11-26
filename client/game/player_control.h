// What a multiplayer world does to the local character (docs/roadmap.md, S1 and S2): the game's own simulation of needs,
// damage and death is off (the server will keep those), the game's inventory stays empty, the game cannot be paused (the
// others play on), the game's HUD is hidden, and the character can be put somewhere, frozen in place, or kept from
// sprinting. Until the server sends these orders (stage M5), only a research build can give them (hooks.cfg,
// "do player.<order>").
//
// Everything runs on the game thread. Nothing here is undone: it is used only in a game that has entered a multiplayer
// world, and that game keeps it until it is closed.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "unreal.h"

namespace mdmp::game {

class PlayerControl {
public:
    using Log = std::function<void(const std::string&)>;

    // Every frame while the character is in a multiplayer world.
    void Tick(Unreal& unreal, const PlayerObjects& objects, const Log& log);

    // Orders. Teleport happens at once (false = refused); the others are kept up by Tick.
    bool Teleport(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z, float yaw, const Log& log);
    // Where a place in the world is on the screen, in the viewport's pixels, by the game's own projection with the
    // camera of the frame before. False when it cannot be said, as for a place behind the camera. For markers and name
    // labels (stages M11 and M13).
    bool Project(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z, float* screenX, float* screenY);
    // Turns the view (degrees).
    bool Look(Unreal& unreal, const PlayerObjects& objects, float pitch, float yaw, const Log& log);
    void Freeze(bool frozen) { frozen_ = frozen; }
    void HideHud(bool hidden) { hideHud_ = hidden; }
    void BlockSprint(bool blocked) { sprintBlocked_ = blocked; }

    // For the game's blocks that go with these orders (client/game/game_rules.h, AddSwitchedBlock): while the HUD is to
    // be hidden the game must not show it again (its pause menu does when it closes), and while sprinting is blocked the
    // sprint key must do nothing.
    const std::atomic<bool>* HudHidden() const { return &hideHud_; }
    const std::atomic<bool>* SprintBlocked() const { return &sprintBlocked_; }

private:
    bool CallOn(Unreal& unreal, uintptr_t object, const char* function, const std::function<void(Call&)>& set, const Log& log);
    void KeepSimulationOff(Unreal& unreal, uintptr_t state, const Log& log);
    void KeepHud(Unreal& unreal, uintptr_t hud, const Log& log);
    void KeepFrozen(Unreal& unreal, uintptr_t pawn, uintptr_t controller, const Log& log);
    void KeepRunning(Unreal& unreal, uintptr_t world, const Log& log);
    void KeepInventoryEmpty(Unreal& unreal, uintptr_t pawn, const Log& log);

    std::atomic<bool> hideHud_{true}, sprintBlocked_{false};
    bool frozen_ = false;
    bool sprintStopped_ = false;  // the sprint that ran when the block came has been ended
    uint64_t nextCheck_ = 0;
    ObjectRef state_;           // the player state whose switches were set
    ObjectRef hud_;             // the HUD that was hidden or shown last
    bool hudHidden_ = false;    // ... and how
    ObjectRef frozenPawn_;      // the character that is held, if any
    ObjectRef frozenController_;
    ObjectRef gameplayStatics_;  // the engine's object whose functions pause and unpause
    uint64_t nextUnpauseLog_ = 0;
    int unpaused_ = 0;           // since the last line in the log
    std::string lastProblem_;
    void Problem(const std::string& text, const Log& log);
};

}  // namespace mdmp::game
