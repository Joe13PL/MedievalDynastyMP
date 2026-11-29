// Research (CMake -DMDMP_RESEARCH=ON only; docs/plan-v2.md, N8): a building of the game's put into the running world, one
// call of the game's at a time. The game builds its own villages' houses by creating their actor with
// BuildAtTheBeginning set: here the same is asked of it while it runs. hooks.cfg:
//     do building.spawn 0 700 -1   building number 0 of kBuildings, 700 cm in front, walls of level -1 (the class's own),
//                                  0, 1 or 2; a fourth number: the height it stands at (cm), else the player's feet
//     do building.ghost 0 1400 6748 the same building as the class makes it: a ghost, nothing set to be built
//     do building.unbuild 4 0      the game's UnconstructedModule on the first 4 modules of the last one (walls, roofs);
//     do building.rebuild 2 0      ... and ConstructedModule on the first 2 of them again
//     do building.hide 11 1        the first 11 modules of the last one unseen and passable (1), or back (0); what the
//                                  game hung on a hidden one (its door) goes
//     do building.place 0          the game's own placing of building kRows[0]: its ghost, which it leads itself; where
//                                  it stands and whether the game lets it stand there is logged as it changes
//     do building.turn 90          the ghost's own rotation, in degrees
//     do building.check 0          the game's CheckBasementPlaceability and CheckObstruction on the ghost, as they are now
//     do building.update 0         the game's UpdatePlacement (0) or UpdateGhost(true) (1) on the ghost, and what it
//                                  says then
//     do building.limit 1000       how many buildings the game lets the player have: BuildingLimit of the village stage
//                                  unlocked (0 in the multiplayer world, so every ghost says "building limit")
//     do building.stop 0           the game ends its placing
//     do building.look 0           logs what the spawned buildings are like now
//     do building.build 0          the game's own GenerateBuildingBase, Frame and Modules on the last one (if it did not
//                                  build itself)
//     do building.remove 0         the last one goes: 0 what hangs on it first, then K2_DestroyActor; 1 the game's
//                                  DestroyBuilding(Cheat) alone (it leaves the doors standing)
#pragma once
#ifdef MDMP_RESEARCH
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "game_data.h"
#include "unreal.h"

namespace mdmp::game {

class BuildingResearch {
public:
    using Log = std::function<void(const std::string&)>;
    void Order(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const std::string& name,
               const std::vector<int64_t>& arguments, const Log& log);
    void Forget() { spawned_.clear(); }  // another world: they went with the old one
    // every frame: while the game places a building, where its ghost is and whether it may stand there
    void Tick(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log);

private:
    bool Prepare(Unreal& unreal, const Log& log);
    void Spawn(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, int which, float distance,
               int level, float height, bool ghost, const Log& log);
    void Stage(Unreal& unreal, uintptr_t building, int count, bool built, const Log& log);
    void Hide(Unreal& unreal, uintptr_t building, int count, bool hidden, const Log& log);
    void Describe(Unreal& unreal, uintptr_t actor, const char* when, const Log& log);
    void Build(Unreal& unreal, uintptr_t actor, const Log& log);
    // the furniture the game hung on the building's modules (its doors): actors of their own
    std::vector<uintptr_t> Furniture(Unreal& unreal, uintptr_t building);
    bool Destroy(Unreal& unreal, uintptr_t actor);
    void Remove(Unreal& unreal, bool byTheGame, const Log& log);

    void Place(Unreal& unreal, const PlayerObjects& objects, int which, const Log& log);
    uintptr_t Ghost(Unreal& unreal, const PlayerObjects& objects);  // the ghost the game is placing; 0 = none
    void Check(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void Update(Unreal& unreal, const PlayerObjects& objects, bool whole, const Log& log);
    void Limit(Unreal& unreal, int limit, const Log& log);
    void Stop(Unreal& unreal, const PlayerObjects& objects, const Log& log);

    GameData data_;
    bool placing_ = false;
    uint64_t watched_ = 0, said_ = 0;
    std::string saidGhost_;
    uintptr_t statics_ = 0;  // Default__GameplayStatics
    Function begin_, finish_;
    std::vector<ObjectRef> spawned_;
};

}  // namespace mdmp::game
#endif
