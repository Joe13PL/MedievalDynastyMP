// How other players look in this game: one engine SkeletalMeshActor per body part, without logic, AI or collision, and
// a StaticMeshActor for what they hold. Beside them goes an unseen body, a TriggerCapsule of the character's size, that
// collides with loose physics things only: so the doors of buildings open for another player here as they do for this
// one (docs/plan-v2.md, "Drzwi u wszystkich"). A player the server dressed (shared/protocol.h, PlayerLook) is built from the
// game's own villager modules, with the head, hair and beard of the game's character creator when the look has its
// choices; any other copies the local player's own meshes. It plays one of the game's own locomotion
// animations (idle, walk, run, sprint, backwards, a man's or a woman's), without blending between them.
// Everything here runs on the game thread.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../shared/protocol.h"
#include "../core/gait.h"
#include "game_data.h"
#include "unreal.h"

namespace mdmp::game {

// Another player as this client is to show them.
struct Remote {
    MoveState state;
    PlayerLook look;
};

class Avatars {
public:
    using Log = std::function<void(const std::string&)>;
    // Looks up the game's functions. Call once, after Unreal::Attach.
    bool Prepare(Unreal& unreal, std::string* why);
    // Makes the world show exactly the players in `wanted` (wire id -> where they are now and how they look).
    // `objects` says what the local player is in; with another world than before every avatar is forgotten (the old
    // world took them with it).
    void Update(Unreal& unreal, const PlayerObjects& objects, const std::map<uint16_t, Remote>& wanted, const Log& log);
    void RemoveAll(Unreal& unreal, const Log& log);
    void Forget();  // without touching the game
    size_t Count() const { return avatars_.size(); }
    bool Shows(uint16_t id) const { return avatars_.count(id) != 0; }

private:
    struct Avatar {
        std::vector<ObjectRef> parts;  // parts[0] carries the others
        ObjectRef body;                // its mesh component: the one that is animated
        PlayerLook look;               // what the body was built for
        bool wantsHead = false;        // the creator's face is still to be put on (MakeHeads)
        bool female = false;           // which animations and which place in the hand
        std::string held;              // what was put into the hand, also when that could not be done
        ObjectRef inHand;              // its actor
        ObjectRef pusher;              // the unseen body that pushes doors
        float pushed[3]{};             // where it was put last
        Gait gait = Gait::Count;       // Count = no animation set yet
        float rate = 1.0f;
    };
    void LoadAnimations(Unreal& unreal, uintptr_t mesh, bool female, const Log& log);
    void Animate(Unreal& unreal, Avatar& avatar, const MoveState& state, const Log& log);
    bool Spawn(Unreal& unreal, const PlayerObjects& objects, const Remote& remote, Avatar* out, const Log& log);
    bool SpawnCopy(Unreal& unreal, const PlayerObjects& objects, const MoveState& state, Avatar* out, const Log& log);
    // A new actor of the class at that place, without collision.
    uintptr_t SpawnActor(Unreal& unreal, uintptr_t world, uintptr_t actorClass, const MoveState& state, const Log& log);
    uintptr_t SpawnPart(Unreal& unreal, uintptr_t world, uintptr_t sourceComponent, const MoveState& state, uintptr_t* component,
                        const Log& log);
    // An actor that shows `mesh`, with the mesh's own materials.
    uintptr_t SpawnMesh(Unreal& unreal, uintptr_t world, uintptr_t mesh, const MoveState& state, uintptr_t* component,
                        const Log& log);
    void Follow(Unreal& unreal, uintptr_t actor, uintptr_t component, uintptr_t body, const char* what, const Log& log);
    bool Attach(Unreal& unreal, uintptr_t actor, uintptr_t component, uint64_t socket);
    // Puts what the avatar is to hold into its hand, or takes it away.
    void Hold(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const Remote& remote, const Log& log);
    bool Move(Unreal& unreal, const Avatar& avatar, const MoveState& state);
    // The unseen body of an avatar: made with it, and moved to where it is every frame.
    void MakePusher(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const MoveState& state, const Log& log);
    void Push(Unreal& unreal, Avatar& avatar, const MoveState& state);
    void Remove(Unreal& unreal, ObjectRef& actor);
    void Destroy(Unreal& unreal, Avatar& avatar);

    GameData data_;
    // The creator's faces: one at a time, a renderer of the game's creator is made out of sight, given the look and,
    // once its meshes are there, its head, hair and beard are copied onto the avatar; then it goes again.
    void MakeHeads(Unreal& unreal, const PlayerObjects& objects, const std::map<uint16_t, Remote>& wanted, const Log& log);
    bool StartHead(Unreal& unreal, const PlayerObjects& objects, uint16_t id, const Remote& remote, const Log& log);
    void CopyHead(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, uintptr_t renderer, const MoveState& state,
                  const Log& log);
    // the villagers' head and hair, when the creator's face cannot be had
    void VillagerHead(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const Remote& remote, const Log& log);
    struct HeadJob {
        uint16_t player = 0;
        PlayerLook look;
        ObjectRef renderer;
        ULONGLONG started = 0;
    };
    std::optional<HeadJob> job_;
    Function setHidden_, initRenderer_;
    ObjectRef rendererClass_;

    bool dressing_ = false;  // the game has what building a villager and a held item takes
    std::map<uint16_t, Avatar> avatars_;
    std::set<uint16_t> failed_;  // do not try again in this world
    ObjectRef world_;
    // the local character's mesh sits below the capsule centre and is turned
    float meshZ_ = -92.0f, meshYaw_ = -90.0f;

    // for a man's body and a woman's, loaded when first needed in a world, and again when the game has let them go
    ObjectRef animations_[2][static_cast<int>(Gait::Count)];
    bool animationsLoaded_[2] = {false, false};
    Function playAnimation_, setPlayRate_;

    uintptr_t gameplayStatics_ = 0, actorClass_ = 0, staticActorClass_ = 0;
    Function begin_, finish_, setLocation_, destroy_, setCollision_, setMesh_, setMasterPose_, attach_, numMaterials_, getMaterial_,
        setMaterial_;
    Function setMobility_, setStaticMesh_, setRelative_;  // for what is held
    uintptr_t capsuleClass_ = 0;  // engine's TriggerCapsule; 0 = no unseen bodies
    Function place_;              // Actor.K2_SetActorLocation
};

}  // namespace mdmp::game
