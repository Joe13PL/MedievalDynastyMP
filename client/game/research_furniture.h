// Research (CMake -DMDMP_RESEARCH=ON only; docs/plan-v2.md, furniture): the game's furniture in the running world, one
// call of the game's at a time, as the building trial did (research_building.h). hooks.cfg:
//     do furniture.place 0          the game's own placing of furniture kFurniture[0]: its ghost, which it leads itself;
//                                   where it stands and whether the game lets it stand there is logged as it changes
//     do furniture.turn 90          the ghost's own rotation, in degrees
//     do furniture.free 0           the ghost asks no materials (the server's to take): other reasons then show
//     do furniture.land 0           the ghost's "must stand on the terrain" flag (0 or 1)
//     do furniture.finish 0         the game's FinishFurniture on the last spawned one
//     do furniture.check 0          each of the game's checks of the ghost, on its own
//     do furniture.fn 0             one of the piece's functions on the last spawned one: 0 DisableGhost, 1
//                                   OnConstructed, 2 Constructed=true + OnRep_Constructed, 3 SetMaterialParameters,
//                                   4 EnableGhost, 5 ExecuteFinishVisuals
//     do furniture.stop 0           the game ends its placing
//     do furniture.lines 100        what a line straight down, 100 cm in front, hits on each of the engine's trace types
//     do furniture.floor 1500       the floors within 1500 cm stop the line that leads the ghost (a second number 1: every
//                                   part of the buildings); 0 puts all back as it was
//     do furniture.spawn 0 250 0    furniture 0 made in the world as the game's villages have theirs (built from the
//                                   start, no ghost), 250 cm in front; the third number: its height (cm), 0: the feet
//     do furniture.look 0           what the spawned ones are like now
//     do furniture.near 800         the furniture actors within 800 cm of the character, with their rows of the table
//     do furniture.remove 0         the last spawned one goes (K2_DestroyActor)
#pragma once
#ifdef MDMP_RESEARCH
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "game_data.h"
#include "unreal.h"

namespace mdmp::game {

class FurnitureResearch {
public:
    using Log = std::function<void(const std::string&)>;
    void Order(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const std::string& name,
               const std::vector<int64_t>& arguments, const Log& log);
    void Forget() { spawned_.clear(), floors_.clear(); }
    void Tick(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log);

private:
    bool Prepare(Unreal& unreal, const Log& log);
    uintptr_t Table(Unreal& unreal);
    uintptr_t Component(Unreal& unreal, const PlayerObjects& objects);
    uintptr_t Ghost(Unreal& unreal, const PlayerObjects& objects);
    std::string RowOf(Unreal& unreal, uintptr_t furniture);
    void Describe(Unreal& unreal, uintptr_t actor, const char* when, const Log& log);
    void Place(Unreal& unreal, const PlayerObjects& objects, int which, const Log& log);
    void Spawn(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, int which, float distance,
               float height, const Log& log);
    void Stop(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void Lines(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, float distance, const Log& log);
    void Floors(Unreal& unreal, const LocalPlayer& player, float within, bool everything, const Log& log);

    GameData data_;
    ObjectRef table_;
    uintptr_t statics_ = 0;
    Function begin_, finish_;
    std::vector<ObjectRef> spawned_;
    std::vector<std::pair<ObjectRef, uint8_t>> floors_;  // building meshes changed, with their response before
    bool placing_ = false;
    uint64_t watched_ = 0, said_ = 0;
    std::string saidGhost_;
};

}  // namespace mdmp::game
#endif
