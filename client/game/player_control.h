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
#include <algorithm>
#include <cstdint>
#include <functional>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include "features.h"
#include "game_data.h"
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
    // `swing`: while held, it works with the tool in its hand: the game's own swing, again and again (only while the
    // feature "combat" is off: then the hit leaves the world as it is, client/game/features.h).
    void Freeze(bool frozen, bool swing = false) {
        frozen_ = frozen;
        swing_ = frozen && swing;
    }
    // What the server says is in the character's hand (a row of the game's table of items; empty: nothing). It is taken
    // out as the game does it, from its first quick slot: the game's inventory then holds that one thing. Kept up by
    // Tick while the inventory is not a feature the server turned on (then the player's hands are the player's).
    void Hold(const std::string& item) {
        if (item != hand_) handFailures_ = 0;
        hand_ = item;
    }
#ifdef MDMP_RESEARCH
    void KeepItems(bool keep) { keepItems_ = keep; }  // research_tools: what it put in stays
#endif
    // Fighting (shared/protocol.h, Armed). While armed, the left button winds a blow up in the direction the mouse went
    // last and lets it go: the game's first person blow of that direction (kOwnBlows), held at the top of its wind-up
    // until it goes; the right one holds the weapon up to block (the game's own block). The server decides what a
    // blow hits. Hurt: the character shows it was hit, the game's flinch or the blow on its weapon. Kept up by Tick.
    // `ranged`: a bow, which is drawn (the same button) and has no block
    void Arm(bool armed, bool ranged = false) {
        armed_ = armed;
        ranged_ = armed && ranged;
        if (!armed) guardWanted_ = false, fenceDir_ = -1;
    }
    void Attack(uint8_t phase, Blow blow) { attacks_.push_back({phase, blow}); }
    void Guard(bool on) { guardWanted_ = armed_ && on; }
    // The direction the mouse went last (the view's turn over the last moments): of the next blow or block.
    Blow AimedBlow() const { return aimed_; }
    bool Mounted() const { return mounted_; }  // the rider's animation says it sits on a horse (no blow from above there)
    // For the compass of the blows (own_windows.h, kBlowsDoc): a weapon of blows is out (not a bow), and the block is up.
    bool Fencing() const { return armed_ && !ranged_; }
    bool Blocking() const { return guardWanted_; }
    // How far the bow is drawn on a horse (where the rider's animation has no bow poses and Avatars draws the arms), 0 to 1;
    // negative when it is not.
    float BowDraw() const;  // on a horse: 0 to 1 while drawn, 0 with the bow only in the hand, negative: no bow there
    bool RiderDraws() const { return drawing_; }
    float Nocked() const;  // the draw while an arrow is on the string, on foot or on a horse; negative: none
    bool Aiming() const { return drawing_ || bowUp_; }  // a bow is being drawn, in the saddle or on foot
    // A sword in the saddle, where the rider's animation has none of the game's blows: Avatars draws the arms
    // (OwnSword). False when there is none; else the blow's number (negative: the sword is only held), the phase (0 rest,
    // 1 the top of the wind-up, 2 the blow's end, 3 rest again) and whether it is a block.
    bool Fence(int* dir, float* phase, bool* block) const;
    // where the view looks, tenths of a degree, up positive (what a bow is aimed by)
    int16_t AimPitch() const { return static_cast<int16_t>(std::clamp(viewPitch_ * 10.0f, -900.0f, 900.0f)); }
    int16_t AimYaw() const { return armed_ ? static_cast<int16_t>(std::clamp(viewYaw_ * 10.0f, -1800.0f, 1800.0f)) : kAimAhead; }
    void Hurt(bool blocked, float amount) { hurts_.push_back({blocked, amount}); }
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
    void KeepHand(Unreal& unreal, uintptr_t pawn, const Log& log);
    void KeepSwinging(Unreal& unreal, uintptr_t pawn, const Log& log);
    void KeepFighting(Unreal& unreal, uintptr_t pawn, const Log& log);
    bool armed_ = false;
    std::vector<std::pair<uint8_t, Blow>> attacks_;  // wind-ups, blows and stops not yet given to the game
    struct OwnBlow {
        ObjectRef montage;  // playing; paused at its top until it goes
        Blow blow = Blow::Right;
        uint64_t topAt = 0;  // 0: not held there
        bool paused = false;
    } own_;
    ObjectRef ownBlows_[kBlows];  // the game's first person blows, loaded when first wanted
    bool blowsTold_ = false;      // a blow not shown was written down once
    uint32_t blowsPlayed_ = 0;    // which blows were written down, played or refused
    void KeepAim(Unreal& unreal, uintptr_t controller, const Log& log);
    struct ViewTurn {
        uint64_t at;
        float pitch, yaw;
    };
    std::deque<ViewTurn> looks_;  // the view's turns of the last moments
    Blow aimed_ = Blow::Right;
    bool mounted_ = false;
    float viewYaw_ = 0;    // degrees, -180..180
    float viewPitch_ = 0;  // degrees, up positive, of the control rotation as last read
    bool ranged_ = false;
    // A bow drawn from a horse (the rider's animation has no bow poses): the arms are drawn by Avatars (OwnBow) from this.
    int fenceDir_ = -1;  // the blow on a horse that is wound up or going (Fence)
    uint64_t fenceFrom_ = 0, fenceRelease_ = 0;
    bool fenceMounted_ = false;
    Blow guardSide_ = Blow::Right;
    bool drawing_ = false;
    bool riderBow_ = false;  // on a horse with a bow in the hand
    uint64_t drawFrom_ = 0, drawEnd_ = 0;
    bool bowUp_ = false;       // the game's bow is held up (its aiming pose: the arms only), for the draw
    uint64_t bowDownAt_ = 0;   // when it is let down after the arrow has gone
    bool guardWanted_ = false, guardShown_ = false;
    std::vector<std::pair<bool, float>> hurts_;  // hits to show: blocked, how much
    bool swing_ = false;
    uint64_t nextSwing_ = 0;
    int swings_ = 0;           // of this work: which of the tool's swings is next
    bool swingsNone_ = false;  // this tool has no swing: said once
    bool TakeOut(Unreal& unreal, uintptr_t pawn, const Log& log);  // hand_ into the quick slot and drawn
    // "" = the bare hands, or nothing is there
    std::string HeldClass(Unreal& unreal, uintptr_t pawn);
    void EmptyHand(Unreal& unreal, uintptr_t pawn, const Log& log);  // the slot and the inventory cleared
    enum class Hand { Free, Out, PuttingAway };
    std::string hand_;       // what the server wants held
    std::string out_;        // what was taken out
    Hand handState_ = Hand::Free;
    ObjectRef handPawn_;     // the character it was done on
    uint64_t handNext_ = 0;  // when it is looked at again
    uint64_t handSince_ = 0;  // PuttingAway: since when
    int handFailures_ = 0;   // how often hand_ did not come out
    static constexpr int kHandTries = 3;
    GameData names_;         // for the game's names
    bool namesReady_ = false;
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
    bool keepItems_ = false;      // research only: the inventory is not emptied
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
