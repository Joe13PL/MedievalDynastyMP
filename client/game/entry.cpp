#include "entry.h"

namespace mdmp::game {

void Entry::Ask(uint32_t epoch, const SpawnPlace& place) {
    asked_ = true;
    epoch_ = epoch;
    place_ = place;
}

void Entry::ServerGone() {
    gone_ = true;
    asked_ = false;
}

Entry::Action Entry::Return(const Situation& s, const char* why) {
    if (s.now < nextReturn_) return {};
    nextReturn_ = s.now + kReturnAgainMs;  // if the game has not left by then, ask again
    Action action;
    action.kind = Action::Kind::ReturnToMenu;
    action.why = why;
    return action;
}

Entry::Action Entry::Step(const Situation& s) {
    if (s.mainMenu) nextReturn_ = 0;  // the way back is over: a world entered later is left again at once
    if (!s.inWorld) inWorldSince_ = 0;
    else if (!inWorldSince_) inWorldSince_ = s.now;

    if (s.inWorld && !left_ && !switching_) {
        wasInWorld_ = true;
        loading_ = false;
    }
    if (s.mainMenu && wasInWorld_ && !switching_ && !loading_ && !left_) {
        // the multiplayer world was left without us: the player's choice, or the way back after the server went
        left_ = true;
        asked_ = false;
        if (!gone_) {
            Action action;
            action.kind = Action::Kind::Left;
            return action;
        }
    }
    // never a world without its server, and no other one after leaving: saving stays blocked until the game is closed, so
    // whatever was played there would be lost
    if (s.inWorld && (gone_ || left_)) return Return(s, gone_ ? "no server" : "a world was entered after leaving the multiplayer one");
    if (left_ || gone_) return {};

    if (switching_ && s.mainMenu) {
        switching_ = false;
        wasInWorld_ = false;
        map_.clear();
        nextReturn_ = 0;
    }
    if (switching_) return s.inWorld ? Return(s, "the server asks for another map") : Action{};
    if (!asked_) return {};

    if (s.inWorld) {
        if (map_.empty()) return {};  // a world the player went into on their own: nothing is done there
        if (place_.map != map_) {
            switching_ = true;
            nextReturn_ = 0;
            return Return(s, "the server asks for another map");
        }
        if (s.now - inWorldSince_ < kEnterSettleMs || !s.groundReady) return {};
        asked_ = false;
        Action action;
        action.kind = Action::Kind::Arrive;
        action.epoch = epoch_;
        action.place = place_;
        return action;
    }
    if (s.mainMenu && s.menuFor >= kMenuSettleMs && map_.empty()) {
        if (!s.rulesInPlace) {  // a new game must not write a save over the player's own
            if (rulesNoted_) return {};
            rulesNoted_ = true;
            Action action;
            action.why = "not joining the world: the multiplayer rules are not all in place yet";
            return action;
        }
        map_ = place_.map;
        loading_ = true;
        Action action;
        action.kind = Action::Kind::JoinMap;
        action.map = map_;
        return action;
    }
    return {};
}

}  // namespace mdmp::game
