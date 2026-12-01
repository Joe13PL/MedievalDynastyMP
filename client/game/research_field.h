// Research (CMake -DMDMP_RESEARCH=ON only; docs/plan-v2.md, farming): a field of the game's put into the running world.
// The game's villages have their fields built from the start (BP_Field with BuildAtTheBeginning and InitSize): here the
// same is asked of it while it runs, and what a server would decide (each square's state and plants) is written into it.
// A field is squares ("chunks") of 2 x 2 m with 4 places for plants each. hooks.cfg:
//     do field.spawn 600 400 500   a field of 600 x 400 cm, its first corner 500 cm in front; a fourth number: the
//                                  height it stands at (cm), else the player's feet
//     do field.look 0              what the spawned ones are like now: squares, plant places, instances of plant models
//     do field.near 3000           the fields within 3000 cm of the character
//     do field.call 1 0            one of the field's own steps on the last one, with its numbers: 0 InitField,
//                                  1 CreateField, 2 CreateChunks fertility load, 3 InitMeshes, 4 InitInstances,
//                                  5 UpdateAllInstances, 6 UpdateFieldGround, 7 CreateField_Client, 8 ClearFoliages,
//                                  9 CreateAreaMarkers, 10 UpdateMeshes, 11 RemoveFoliage, 12 SetPlaceable,
//                                  13 InitTaskList, 14 SetMeshCollisions, 15 DisableInspector,
//                                  16 FillChunkDataAfterLoad
//     do field.server 0            the character's CreateFieldServer (1: InitFieldServer) with the last one
//     do field.link 0              gives the last one the link to the game's systems that the villages' fields have
//     do field.template 0          logs how a village field lays out one square: its corners and plant places
//     do field.add 0               (not needed: CreateChunks makes them once linked; never run to its end) adds the squares and plant places of the last one's grid itself (AddPlantSlot,
//                                  AddChunk) in that layout, then InitInstances
//     do field.corner 1 0 0 0      the ghost's first (2: second) corner at x y z, as the player's click would set it
//     do field.confirm 0           CreateFieldServer with the ghost: how the player's placing ends
//     do field.state 3 0 0         every square gets state 3 (0 not cleared, 1 unploughed, 2 unploughed with manure,
//                                  3 ploughed, 4 growing, 5 ready), plant stage 0 (EPlantStage) and seed 0 (ESeeds),
//                                  then the game's UpdateChunkGround and UpdateChunkInstances; a fourth number: only
//                                  that many squares, from the first
//     do field.plants 19           every plant place gets stage 19 through the game's UpdateInstance
//     do field.season 0            the game's own SeasonalChanges on the last field: what it would do by itself
//     do field.ghost 0             the game's own placing of a field (0) or orchard (1): its ghost; what it says is
//                                  logged as it changes
//     do field.stop 0              the game ends its placing
//     do field.remove 0            the last spawned one goes (K2_DestroyActor)
#pragma once
#ifdef MDMP_RESEARCH
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "game_data.h"
#include "unreal.h"

namespace mdmp::game {

class FieldResearch {
public:
    struct Transform {  // FTransform
        float rotation[4];
        float translation[4];
        float scale[4];
    };
    using Log = std::function<void(const std::string&)>;
    void Order(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const std::string& name,
               const std::vector<int64_t>& arguments, const Log& log);
    void Forget() { spawned_.clear(), placing_ = false; }  // another world: they went with the old one
    // every frame: while the game places a field, what its ghost says
    void Tick(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log);

private:
    bool Prepare(Unreal& unreal, const Log& log);
    void Spawn(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, float width, float length,
               float distance, float height, const Log& log);
    void Describe(Unreal& unreal, uintptr_t field, const char* when, const Log& log);
    // calls a function of the field that takes whole numbers only; false when refused
    bool Ask(Unreal& unreal, uintptr_t object, const char* name, const std::vector<int64_t>& arguments);
    void State(Unreal& unreal, uintptr_t field, uint8_t state, uint8_t stage, uint8_t seed, int count, const Log& log);
    void Plants(Unreal& unreal, uintptr_t field, uint8_t stage, const Log& log);
    uintptr_t Ghost(Unreal& unreal, const PlayerObjects& objects);
    bool Template(Unreal& unreal, const Log& log);
    void Add(Unreal& unreal, uintptr_t field, const Log& log);

    GameData data_;
    uintptr_t statics_ = 0;  // Default__GameplayStatics
    Function begin_, finish_;
    std::vector<ObjectRef> spawned_;
    bool placing_ = false;
    uint64_t watched_ = 0, said_ = 0;
    std::string saidGhost_;
    // how a village field lays out one square, from its middle: its corners and its plant places
    std::vector<std::array<float, 2>> corners_;
    std::vector<Transform> places_;
};

}  // namespace mdmp::game
#endif
