// How other players look in this game: one engine SkeletalMeshActor per body part, without logic, AI or collision.
// For now every avatar copies the local player's own meshes (appearance is not sent yet). It plays one of the game's own
// locomotion animations (idle, walk, run, sprint, backwards), without blending between them.
// Everything here runs on the game thread.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../../shared/protocol.h"
#include "../core/gait.h"
#include "unreal.h"

namespace mdmp::game {

class Avatars {
public:
    using Log = std::function<void(const std::string&)>;
    // Looks up the game's functions. Call once, after Unreal::Attach.
    bool Prepare(Unreal& unreal, std::string* why);
    // Makes the world show exactly the players in `wanted` (wire id -> where it is now). `objects` says what the local
    // player is in; with another world than before every avatar is forgotten (the old world took them with it).
    void Update(Unreal& unreal, const PlayerObjects& objects, const std::map<uint16_t, MoveState>& wanted, const Log& log);
    void RemoveAll(Unreal& unreal, const Log& log);
    void Forget();  // without touching the game
    size_t Count() const { return avatars_.size(); }
#ifdef MDMP_RESEARCH
    // A probe for appearance from data (stage M13): from now on avatars are built from the game's villager modules of the
    // "Male" row of DT_NPCMeshesGen, by number: head, torso, hands, legs, feet, hair. Existing avatars are made again.
    void TryVillagerLook(Unreal& unreal, const std::vector<int64_t>& numbers, const Log& log);
#endif

private:
    struct Avatar {
        std::vector<ObjectRef> parts;  // parts[0] carries the others
        ObjectRef body;                // its mesh component: the one that is animated
        Gait gait = Gait::Count;       // Count = no animation set yet
        float rate = 1.0f;
    };
    void LoadAnimations(Unreal& unreal, uintptr_t mesh, const Log& log);
    void Animate(Unreal& unreal, Avatar& avatar, const MoveState& state);
    bool Spawn(Unreal& unreal, const PlayerObjects& objects, const MoveState& state, Avatar* out, const Log& log);
    uintptr_t SpawnPart(Unreal& unreal, uintptr_t world, uintptr_t sourceComponent, const MoveState& state, uintptr_t* component,
                        const Log& log);
    // An actor that shows `mesh`, with the mesh's own materials.
    uintptr_t SpawnMesh(Unreal& unreal, uintptr_t world, uintptr_t mesh, const MoveState& state, uintptr_t* component,
                        const Log& log);
    void Follow(Unreal& unreal, uintptr_t actor, uintptr_t component, uintptr_t body, const char* what, const Log& log);
    bool Move(Unreal& unreal, const Avatar& avatar, const MoveState& state);
    void Destroy(Unreal& unreal, Avatar& avatar);

#ifdef MDMP_RESEARCH
    std::vector<ObjectRef> villager_;  // the probe's meshes: the first carries the others; empty = copy the local player
#endif
    std::map<uint16_t, Avatar> avatars_;
    std::set<uint16_t> failed_;  // do not try again in this world
    ObjectRef world_;
    // the local character's mesh sits below the capsule centre and is turned
    float meshZ_ = -92.0f, meshYaw_ = -90.0f;

    // loaded once per world: the game loads and unloads assets with its maps
    ObjectRef animations_[static_cast<int>(Gait::Count)];
    bool animationsLoaded_ = false;
    Function playAnimation_, setPlayRate_;

    uintptr_t gameplayStatics_ = 0, actorClass_ = 0;
    Function begin_, finish_, setLocation_, destroy_, setCollision_, setMesh_, setMasterPose_, attach_, numMaterials_, getMaterial_,
        setMaterial_;
};

}  // namespace mdmp::game
