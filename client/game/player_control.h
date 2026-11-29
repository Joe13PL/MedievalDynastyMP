// What a multiplayer world does to the local character (docs/roadmap.md, S1, S2 and M5): the game's own simulation of
// needs, damage and death is off (the server will keep those). Unless the server turns a feature on
// (client/game/features.h), the game's inventory is kept empty, a pause is taken back (the others play on), the game's HUD
// is hidden and sprinting ends. The character can be put somewhere (the server's way into the world) or frozen in place
// (until the server asks for that, only a research build does: hooks.cfg, "do player.freeze").
//
// Everything runs on the game thread. Nothing here is undone: it is used only in a game that has entered a multiplayer
// world, and that game keeps it until it is closed.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "features.h"
#include "unreal.h"

namespace mdmp::game {

class PlayerControl {
public:
    using Log = std::function<void(const std::string&)>;
    explicit PlayerControl(const FeatureSwitches& features) : features_(features) {}

    // Whether one of the game's screens may be open (its menu, the book): its state is not "in the game".
    static bool ScreenOpen(Unreal& unreal, const PlayerObjects& objects);

    // Every frame while the character is in a multiplayer world.
    void Tick(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    // Every such frame too. `taken`: a window of the server takes the mouse and keyboard (GameUi::InputTaken). The
    // character then does not walk and the camera does not turn, also by ways the windows cannot catch (they only get the
    // window's messages, not a controller): the engine's own counted switches, given back when the window goes.
    void HoldInput(Unreal& unreal, const PlayerObjects& objects, bool taken, const Log& log);

    // Orders. Teleport happens at once (false = refused); freezing is kept up by Tick. turnView: the camera too looks the
    // way the character faces there.
    bool Teleport(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z, float yaw, const Log& log,
                  bool turnView = true);
    // The server's correction: the character back at that place and standing still; the camera is left as it is.
    bool PutBack(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z, float yaw, const Log& log);
    // Where a place in the world is on the screen, in the viewport's pixels, by the game's own projection with the
    // camera of the frame before. False when it cannot be said, as for a place behind the camera. For markers and name
    // labels (stages M11 and M13).
    bool Project(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z, float* screenX, float* screenY);
    // Whether nothing of the world stands between the camera and the place (a line the game traces; avatars, which have
    // no collision, never do). True when it cannot be asked.
    bool Sees(Unreal& unreal, const PlayerObjects& objects, float x, float y, float z);
    // The world's time of day, as the server says it (on: whether it does; seconds from midnight), and its calendar
    // (season kNoSeason: the game's own). While it does, the game's own time stands and is set to the server's; when it
    // stops saying, the game's time goes on again.
    void KeepTime(Unreal& unreal, bool on, double seconds, const Calendar& date, const Log& log);
    // Turns the view (degrees).
    bool Look(Unreal& unreal, const PlayerObjects& objects, float pitch, float yaw, const Log& log);
    void Freeze(bool frozen) { frozen_ = frozen; }
    // The server says the character died, or lives again. A dead one falls as the game's characters do after a hard
    // landing (its ragdoll), cannot move, and stays down until the server brings it back. Kept up by Tick.
    void SetDead(bool dead) { dead_ = dead; }

private:
    bool CallOn(Unreal& unreal, uintptr_t object, const char* function, const std::function<void(Call&)>& set, const Log& log);
    // "yes" / "no" / "?": what a function of the object that only answers says
    const char* Ask(Unreal& unreal, uintptr_t object, const char* function, const Log& log);
    ObjectRef heldInput_;  // the controller whose moving and looking are held for a window
    uint64_t nextHoldCheck_ = 0;
    void KeepSimulationOff(Unreal& unreal, uintptr_t state, const Log& log);
    void KeepHud(Unreal& unreal, uintptr_t hud, const Log& log);
    void KeepFrozen(Unreal& unreal, uintptr_t pawn, uintptr_t controller, const Log& log);
    void KeepRunning(Unreal& unreal, uintptr_t world, const Log& log);
    void KeepInventoryEmpty(Unreal& unreal, uintptr_t pawn, const Log& log);
    void KeepDead(Unreal& unreal, uintptr_t pawn, uintptr_t controller, const Log& log);
    bool dead_ = false;
    ObjectRef deadPawn_;       // the character laid down, and the controller that holds its moving
    ObjectRef deadController_;
    uint64_t nextDeathCheck_ = 0;
    int gettingUp_ = 0;  // how many times the game was asked to let the character get up
    static constexpr int kGetUpTries = 6;

    ObjectRef projectOn_;      // the controller whose projection is described below
    Function project_;
    uintptr_t systemLibrary_ = 0;  // the engine's object that traces lines
    Function trace_, camera_;
    bool traceSought_ = false;
    ObjectRef timeManager_;    // the game's keeper of time
    uint64_t nextTimeCheck_ = 0, nextTimeSearch_ = 0;
    bool timeStopped_ = false;  // the game's own time is held while the server's is set
    int timeShown_ = -1;        // the minute of the day set last
    Calendar dateShown_;        // ... and the calendar
    const FeatureSwitches& features_;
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
