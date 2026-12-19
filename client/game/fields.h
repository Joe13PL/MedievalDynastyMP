// The server's fields in a multiplayer world (shared/protocol.h, Fields), a player's marking out of one with the game's
// own ghost (Placing with kPlaceField, Placed), and which square of one the interaction key is about.
//
// A field is made as docs/plan-v2.md ("Rolnictwo") found it works: the game's BP_Field built from the start and, in the
// same frame, given the game's systems manager (without it no squares come), CreateField, CreateChunks; its squares come
// a while later. What the server says of a square is written into the game's data of it, and the game draws its ground
// and plants (UpdateMeshes gives the plants their stage). The game
// changes nothing of that by itself; what the game's own tools might is put back. A field goes by drawing every square
// as not cleared first: destroyed alone it leaves its ploughed ground painted. The ghost never becomes a field of the
// game's own (client/game/game_rules.cpp).
//
// Everything runs on the game thread.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "../../shared/protocol.h"
#include "buildings.h"
#include "game_data.h"
#include "unreal.h"

namespace mdmp::game {

class WorldFields {
public:
    using Log = std::function<void(const std::string&)>;
    // The square the interaction key is about.
    struct Target {
        bool on = false;
        uint32_t field = 0;
        int square = 0;
        std::string prompt;
    };
    // Every frame while the character is in a multiplayer world: makes the fields the server has (one at a time), shows
    // what is in their squares and takes away what is gone.
    void Tick(Unreal& unreal, const PlayerObjects& objects, const std::map<uint32_t, Field>& wanted, uint32_t revision,
              const Log& log);
    // Every such frame too. `row`: not empty while the server asks the player to mark a field out; `request` grows with
    // each asking. An answer comes once for each asking that is not taken back.
    std::optional<PlaceAnswer> Place(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects,
                                     const std::string& row, uint32_t request, const PlaceKeys& keys, const Log& log);
    // The square just ahead of the character, else the one it stands in, when `prompts` offers something for its state.
    static Target At(const LocalPlayer& player, const std::map<uint32_t, Field>& fields,
                     const std::array<std::string, kFieldStates>& prompts);
    const std::string& Hint() const { return hint_; }  // what the player is told while marking out; "" when not
    // The world is gone (or another): its fields and its ghost went with it.
    void Forget();
    bool Owns(uintptr_t actor) const;  // one of the server's fields

private:
    struct Standing {
        Field field;
        ObjectRef actor;
        int step = 0;                // 1 its squares are waited for, 2 they stand, 3 they did not come
        uint64_t next = 0;           // when they are looked for again
        uint64_t since = 0;          // when its squares were asked for
        std::vector<int> chunks;     // the server's square -> the game's, once its squares are there
        bool stale = true;           // what the server says has to be shown again
    };
    bool Prepare(Unreal& unreal, const Log& log);
    bool Spawn(Unreal& unreal, const PlayerObjects& objects, Standing& standing, const Log& log);
    void Grow(Unreal& unreal, Standing& standing, const Log& log);  // looks for the squares asked for
    bool Map(Unreal& unreal, Standing& standing, const Log& log);   // which of the game's squares is which
    void Show(Unreal& unreal, Standing& standing, const Log& log);
    void Remove(Unreal& unreal, Standing& standing, const Log& log);
    bool Ask(Unreal& unreal, uintptr_t object, const char* function, const std::vector<int64_t>& arguments = {});
    uintptr_t Ghost(Unreal& unreal, const PlayerObjects& objects) const;
    bool StartGhost(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void EndGhost(Unreal& unreal, const PlayerObjects& objects);

    GameData data_;
    bool prepared_ = false, preparable_ = true;
    uintptr_t statics_ = 0;  // Default__GameplayStatics
    Function begin_, finish_;
    uintptr_t world_ = 0;
    ObjectRef systems_;      // the world's systems manager
    std::map<uint32_t, Standing> standing_;
    std::vector<uint32_t> failed_;  // ids that could not be made: not tried again until they change
    uint32_t revision_ = 0;
    uint64_t nextSpawn_ = 0, checkedAt_ = 0;

    std::string placing_;  // the row being marked out with the ghost now
    uint32_t request_ = 0;
    bool first_ = false;   // the first corner is set
    std::string hint_, said_;
};

}  // namespace mdmp::game
