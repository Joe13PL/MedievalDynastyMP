// The way into the world and out of it, as the server asks (docs/protocol.md): into the world from the main menu, onto
// another map by way of the main menu, back to the menu once there is no server, and never into a world after the player
// has left. It only decides; client/game/adapter.cpp does it in the game. Nothing of the game in here: the tests use it.
#pragma once
#include <cstdint>
#include <string>

#include "../../shared/protocol.h"

namespace mdmp::game {

constexpr uint64_t kMenuSettleMs = 3500;     // the main menu gets this long before we leave it for a world
constexpr uint64_t kEnterSettleMs = 1000;    // a character in the world gets this long before it is put somewhere
constexpr uint64_t kReturnAgainMs = 20000;   // how long the way back to the menu may take before it is asked for again

class Entry {
public:
    struct Situation {
        uint64_t now = 0;
        bool mainMenu = false;     // the game shows its main menu
        uint64_t menuFor = 0;      // ... for this long (ms)
        bool inWorld = false;      // the character is in a world
        bool rulesInPlace = false; // every built-in block is on: only then may a world be loaded
        bool groundReady = true;   // the map's own terrain stands (or there is none): only then is the character put there
    };
    struct Action {
        enum class Kind {
            None,
            JoinMap,       // from the main menu into a new game on `map`
            ReturnToMenu,  // the game's own way back to its main menu
            Arrive,        // in the world on the asked map: put the character at `place`, then say so
            Left,          // the player took the game to the main menu: tell the server (once)
        };
        Kind kind = Kind::None;
        std::string map;
        uint32_t epoch = 0;
        SpawnPlace place;
        std::string why;  // for the log
    };

    void Ask(uint32_t epoch, const SpawnPlace& place);  // EnterWorld
    void ServerGone();
    // What to do now; called every frame. At most one action at a time.
    Action Step(const Situation& situation);

    bool Left() const { return left_; }            // the multiplayer world is over for this game
    bool Switching() const { return switching_; }  // on the way to another map
    const std::string& JoinedMap() const { return map_; }

private:
    Action Return(const Situation& s, const char* why);

    bool asked_ = false;  // an entry waits to be done
    uint32_t epoch_ = 0;
    SpawnPlace place_;
    std::string map_;      // the map the game was taken to ("" = no world yet)
    bool loading_ = false; // a world is being loaded
    bool wasInWorld_ = false, switching_ = false, left_ = false, gone_ = false, rulesNoted_ = false;
    uint64_t inWorldSince_ = 0, nextReturn_ = 0;
};

}  // namespace mdmp::game
