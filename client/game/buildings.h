// The server's buildings in a multiplayer world (shared/protocol.h, Buildings), and a player's placing of one with the
// game's own ghost (Placing, Placed). A building is made as the game makes its villages' houses: the actor of the class
// the game's table of buildings names, built from the start, and the game puts its modules and doors on it. What is not
// built of it yet is unseen and passable. The game's own building stays blocked: no ghost of the game's becomes one of
// its buildings (client/game/game_rules.cpp), and its village learns of none of ours (docs/plan-v2.md, N8).
//
// Everything runs on the game thread.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "../../shared/protocol.h"
#include "game_data.h"
#include "unreal.h"

namespace mdmp::game {

// What the player pressed while placing, since the last time it was asked.
struct PlaceKeys {
    int turns = 0;  // of kTurnStep each
    bool confirm = false, cancel = false;
};
constexpr float kTurnStep = 15;  // degrees

// The player's answer to a placing.
struct PlaceAnswer {
    bool confirmed = false;
    std::string row;
    float x = 0, y = 0, z = 0, yaw = 0;
};

class WorldBuildings {
public:
    using Log = std::function<void(const std::string&)>;
    // Every frame while the character is in a multiplayer world: builds what the server has (one at a time), changes
    // what is built of them and takes away what is gone.
    void Tick(Unreal& unreal, const PlayerObjects& objects, const std::map<uint32_t, Building>& wanted, uint32_t revision,
              const Log& log);
    // Every such frame too. `row`: what the server asks the player to place ("" = nothing), `request` grows with each
    // asking. An answer comes once for each asking that is not taken back.
    std::optional<PlaceAnswer> Place(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects,
                                     const std::string& row, uint32_t request, const PlaceKeys& keys, const Log& log);
    const std::string& Hint() const { return hint_; }  // what the player is told while placing; "" when not
    // The world is gone (or another): its buildings and its ghost went with it.
    void Forget();

private:
    struct Standing {
        Building building;
        ObjectRef actor;
        uint64_t settleUntil = 0, settledAt = 0;  // applying what is built again while the game adds doors
    };
    bool Prepare(Unreal& unreal, const Log& log);
    bool Spawn(Unreal& unreal, const PlayerObjects& objects, Standing& standing, const Log& log);
    void Apply(Unreal& unreal, const Standing& standing);          // shows what is built, hides the rest
    void Remove(Unreal& unreal, Standing& standing, const Log& log);
    // the actors hung on the module (its doors): attached under its components
    std::vector<uintptr_t> Attached(Unreal& unreal, uintptr_t module) const;
    void Show(Unreal& unreal, uintptr_t actor, bool shown);
    bool Call0(Unreal& unreal, uintptr_t object, const char* function);

    bool StartGhost(Unreal& unreal, const PlayerObjects& objects, const std::string& row, const Log& log);
    void EndGhost(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    uintptr_t Ghost(Unreal& unreal, const PlayerObjects& objects) const;
    // the game's limit of the player's buildings, which is 0 in a multiplayer world and so lets no ghost stand: raised
    // while placing (the server keeps the real limit), and put back after
    void Limit(Unreal& unreal, bool raise, const Log& log);

    GameData data_;
    bool prepared_ = false, preparable_ = true;
    uintptr_t statics_ = 0;  // Default__GameplayStatics
    Function begin_, finish_;
    uintptr_t world_ = 0;
    std::map<uint32_t, Standing> standing_;
    std::vector<uint32_t> failed_;  // ids that could not be built: not tried again until they change
    uint32_t revision_ = 0;
    uint64_t nextSpawn_ = 0;

    std::string placing_;  // the row being placed with a ghost now
    uint32_t request_ = 0;
    std::string hint_;
    std::vector<std::pair<uintptr_t, int32_t>> limits_;  // address -> what it was
};

}  // namespace mdmp::game
