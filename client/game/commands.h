// What the network thread and the game thread tell each other: two queues, each of a bounded length. Commands are never
// dropped or merged: when the game does not keep up, the queue is full and the client leaves the server.
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "../../shared/protocol.h"

namespace mdmp::game {

constexpr size_t kMaxQueued = 256;  // a loading map holds the game thread for a while

struct Command {  // network -> game
    enum class Kind {
        Welcome,     // a server has let this session in
        Features,    // the features of the game that are on
        Enter,       // be in the world there (EnterWorld)
        Correct,     // put the character back there (the server did not accept its movement)
        Life,        // the character died, or lives again
        Frozen,      // the character is held where it stands, or free again
        Hand,        // the character takes `row` into its hand; empty: nothing any more
        Carry,       // the character carries `count` of `row` on its shoulder; empty: nothing any more
        Wear,        // the character wears the models `worn` over its body (none: nothing any more), dressed in the game's
                     // clothes `outfit` when `outfitted`
        ServerGone,  // there is no server any more
        Creator,     // the character creator's preview: on or off, with these choices
        Placing,     // place a building of the row `row` with the game's ghost; empty: no longer
        Armed,       // the character fights with what is in its hand (`alive`), or not any more
        Attack,      // the own character winds a blow up (`phase` kSwingReady), lets it go (kSwingRelease) or gives it up
                     // (kSwingStop), in the direction `blow`
        Guard,       // the player's right button: the weapon held up to block (`alive`) on the side `blow`, or lowered
        Hurt,        // the character was hit: `frozen` = the blow was blocked, `amount` = how much
        PlayerSwing, // the player `player` (its wire id) winds up, swings or stops (`phase`, `blow`)
        PlayerGuard, // the player `player` holds its weapon up to block (`alive`) on the side `blow`, or lowers it
        Arrow,       // an arrow leaves: `arrowId`, from `player` (its wire id), `arrow` = where (x y z) and how fast (vx vy vz)
        Ride,        // the character sits on its horse of the game (`alive`), or does not any more
        ArrowEnd,    // that arrow is done: `how` (kArrowLost, kArrowStuck, kArrowHit) at the place `arrow` (x y z)
        Terrain,     // the map's own terrain: `pieces` (none: the game's own world), the game's world hidden (`alive`)
        TerrainEdits,  // brush strokes on it: `strokes`; `alive`: the earlier ones are gone
    };
    Kind kind;
    std::set<std::string> features{};
    bool alive = true;
    bool frozen = false;
    bool swing = false;
    uint32_t epoch = 0;
    SpawnPlace place{};
    bool creatorOn = false;
    uint8_t camera = 0;  // a number in kCreatorCameras
    CreatorLook creator{};
    std::string row{};
    uint8_t count = 0;       // Carry
    std::vector<std::string> worn{};  // Wear: asset paths of .glb files
    bool outfitted = false;           // Wear: dressed in the game's clothes `outfit` (rows of its table of items)
    std::vector<std::string> outfit{};
    uint8_t placeFlags = 0;  // Placing: what is to be placed (PlaceFlag)
    float amount = 0;        // Hurt
    uint16_t player = 0;     // PlayerSwing, PlayerGuard: whose (wire id)
    uint8_t phase = 0;       // Attack, PlayerSwing
    Blow blow = Blow::Right; // Attack, Guard, PlayerSwing, PlayerGuard
    uint32_t windupMs = 0;   // Armed: the least wind-up
    bool ranged = false;     // Armed: a bow (drawn, not swung; no block)
    uint32_t arrowId = 0;    // Arrow, ArrowEnd
    std::array<float, 6> arrow{};  // Arrow, ArrowEnd
    uint8_t how = 0;         // ArrowEnd
    std::vector<std::pair<std::string, bool>> pieces{};  // Terrain: asset paths of .glb files, solid
    std::vector<TerrainEdit> strokes{};                  // TerrainEdits
};

struct Report {  // game -> network
    enum class Kind {
        Arrived,    // in the world, as the entry with this number asked
        LeftWorld,  // the player took the game back to the main menu
        Corrected,  // the character was put back, as the correction with this number asked
        Placed,     // the end of a placing: `row`, and where it is to stand (`confirmed`), or given up
        GotOff,     // the character is not on its horse any more (the game's own key, or the horse could not be made)
    };
    Kind kind;
    uint32_t epoch = 0;
    std::string row{};
    bool confirmed = false;
    SpawnPlace place{};
    int across = 0, along = 0;  // Placed: a field's size in squares
};

template <class T>
class BoundedQueue {
public:
    explicit BoundedQueue(size_t limit = kMaxQueued) : limit_(limit) {}
    bool Push(T item) {  // false: full, and nothing was put in
        std::lock_guard<std::mutex> lock(mutex_);
        if (items_.size() >= limit_) return false;
        items_.push_back(std::move(item));
        return true;
    }
    std::deque<T> TakeAll() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::deque<T> out;
        out.swap(items_);
        return out;
    }

private:
    std::mutex mutex_;
    std::deque<T> items_;
    const size_t limit_;
};

}  // namespace mdmp::game
