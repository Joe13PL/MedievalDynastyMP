// The server's buildings in a multiplayer world (shared/protocol.h, Buildings), and a player's placing of one with the
// game's own ghost (Placing, Placed). A building is made as the game makes its villages' houses: the actor of the class
// the game's table of buildings names, built from the start, and the game puts its modules and doors on it. What is not
// built of it yet is unseen and passable. The game's own building stays blocked: no ghost of the game's becomes one of
// its buildings (client/game/game_rules.cpp), and its village learns of none of ours (docs/plan-v2.md, N8).
//
// The server's furniture is among them (Building's `furniture`): an actor of the class the game's table of furniture
// names, built from the start, and then DisableGhost, which gives it its looks. Its placing is the game's furniture
// ghost with two things set right while it is there (docs/plan-v2.md, "Meble"): the line that leads it is traced on the
// game's terrain channel, which no building part blocks, so nearby parts block it until the ghost is gone; and the
// ghost carries the rules of its class's own row of the table, so what the server's row asks is written into it.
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
    int across = 0, along = 0;  // a field: its size in squares (x, y: its corner of the least of both)
};
// why the game's ghost says no (its BuildingWarningType), in words
const char* WhyNot(uint8_t warning);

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
                                     const std::string& row, uint8_t flags, uint32_t request, const PlaceKeys& keys,
                                     const Log& log);
    const std::string& Hint() const { return hint_; }  // what the player is told while placing; "" when not
    // The world is gone (or another): its buildings and its ghost went with it.
    void Forget();
    bool Owns(uintptr_t actor) const;  // one of the server's buildings or furniture (not the ghost)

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

    bool SpawnPiece(Unreal& unreal, const PlayerObjects& objects, Standing& standing, const Log& log);
    uintptr_t Begin(Unreal& unreal, const PlayerObjects& objects, uintptr_t actorClass, const Building& b,
                    const std::function<void(uintptr_t actor)>& settings);

    bool StartGhost(Unreal& unreal, const PlayerObjects& objects, const std::string& row, const Log& log);
    bool StartPieceGhost(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects,
                         const std::string& row, const Log& log);
    // no materials asked (the server takes them) and the rules of the server's row, on the ghost
    bool SetPieceGhost(Unreal& unreal, uintptr_t ghost, const std::string& row, const Log& log);
    // while a piece is placed, the parts of the buildings near it stop the line that leads its ghost; close: all as it was
    void OpenFloors(Unreal& unreal, const LocalPlayer& player, const Log& log);
    void CloseFloors(Unreal& unreal);
    // the mesh answers that channel so from now on; kept to be put back
    void Answers(Unreal& unreal, uintptr_t mesh, uint8_t channel, uint8_t response);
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
    uint8_t flags_ = 0;    // ... and what it is (PlaceFlag)
    ObjectRef ghost_;      // the furniture ghost the rules were written into
    struct Changed {
        ObjectRef mesh;
        uint8_t channel, before;
    };
    std::vector<Changed> floors_;                        // building meshes changed
    float floorsX_ = 0, floorsY_ = 0;                    // where the character stood when they were last looked for
    uint64_t floorsAt_ = 0;
    uint32_t floorsRevision_ = 0;
    uint32_t request_ = 0;
    std::string hint_;
    std::vector<std::pair<uintptr_t, int32_t>> limits_;  // address -> what it was
};

}  // namespace mdmp::game
