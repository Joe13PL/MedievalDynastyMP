#include "avatars.h"

#include <algorithm>
#include <cmath>

namespace mdmp::game {

namespace {
struct Vector {
    float x, y, z;
};
struct Rotator {
    float pitch, yaw, roll;
};
struct alignas(16) Transform {  // FTransform: rotation quaternion, translation, scale, each in 16 bytes
    float qx, qy, qz, qw;
    float tx, ty, tz, tw;
    float sx, sy, sz, sw;
};
static_assert(sizeof(Transform) == 48);

constexpr uint8_t kAlwaysSpawn = 1;   // ESpawnActorCollisionHandlingMethod::AlwaysSpawn
constexpr uint8_t kSnapToTarget = 2;  // EAttachmentRule::SnapToTarget
// the local character's parts, as properties of the pawn: the first one is the body that carries the others
constexpr const char* kParts[] = {"Mesh", "Torso", "Hair", "Hat", "Beard"};

// The game's own animations (it uses the "ALS" locomotion set), per gait: the first one that is loaded and fits wins.
struct AnimationChoice {
    Gait gait;
    const char* name;
    const char* package;
};
#define MDMP_ANIMS "/Game/GFX/Characters/Male/Mature/Animations/"
constexpr AnimationChoice kAnimations[] = {
    {Gait::Idle, "Idle_HipsWeightShift_NPC", MDMP_ANIMS "Idles/NPC/Standing/Idle_HipsWeightShift_NPC"},
    {Gait::Idle, "ALS_N_Idle_Pose", MDMP_ANIMS "Idles/ALS_N_Idle_Pose"},
    {Gait::Walk, "ALS_N_Walk_F", MDMP_ANIMS "Locomotion/ALS_N_Walk_F"},
    {Gait::Run, "ALS_N_Run_F", MDMP_ANIMS "Locomotion/ALS_N_Run_F"},
    {Gait::Sprint, "ALS_N_Sprint_F", MDMP_ANIMS "Locomotion/ALS_N_Sprint_F"},
    {Gait::WalkBack, "ALS_N_Walk_B", MDMP_ANIMS "Locomotion/ALS_N_Walk_B"},
    {Gait::RunBack, "ALS_N_Run_B", MDMP_ANIMS "Locomotion/ALS_N_Run_B"},
};
#undef MDMP_ANIMS
constexpr const char* kGaitNames[] = {"idle", "walk", "run", "sprint", "walk back", "run back"};

Transform MakeTransform(float x, float y, float z, float yawDegrees) {
    const float half = yawDegrees * 3.14159265f / 360.0f;
    return Transform{0, 0, std::sin(half), std::cos(half), x, y, z, 0, 1, 1, 1, 0};
}
}  // namespace

bool Avatars::Prepare(Unreal& unreal, std::string* why) {
    if (!unreal.VerifyProcessEvent(why)) return false;
    const std::vector<std::pair<std::string, std::string>> wanted = {
        {"Default__GameplayStatics", "/Script/Engine"},
        {"SkeletalMeshActor", "/Script/Engine"},
        {"BeginDeferredActorSpawnFromClass", "GameplayStatics"},
        {"FinishSpawningActor", "GameplayStatics"},
        {"K2_SetActorLocationAndRotation", "Actor"},
        {"K2_DestroyActor", "Actor"},
        {"SetActorEnableCollision", "Actor"},
        {"SetSkeletalMesh", "SkinnedMeshComponent"},
        {"SetMasterPoseComponent", "SkinnedMeshComponent"},
        {"K2_AttachToComponent", "Actor"},
        {"GetNumMaterials", "PrimitiveComponent"},
        {"GetMaterial", "PrimitiveComponent"},
        {"SetMaterial", "PrimitiveComponent"},
        // animation: without these the avatars still show, standing in the reference pose
        {"PlayAnimation", "SkeletalMeshComponent"},
        {"SetPlayRate", "SkeletalMeshComponent"},
    };
    constexpr size_t kOptional = 2;
    const auto found = unreal.FindObjects(wanted);
    for (size_t i = 0; i < wanted.size() - kOptional; i++)
        if (!found[i]) {
            *why = "the game has no " + wanted[i].second + "." + wanted[i].first;
            return false;
        }
    gameplayStatics_ = found[0];
    actorClass_ = found[1];
    Function* functions[] = {&begin_,    &finish_,        &setLocation_, &destroy_,     &setCollision_, &setMesh_,
                             &setMasterPose_, &attach_, &numMaterials_, &getMaterial_, &setMaterial_};
    for (size_t i = 0; i < std::size(functions); i++) {
        *functions[i] = unreal.Describe(found[i + 2]);
        if (!functions[i]->object) {
            *why = wanted[i + 2].first + " is not a function";
            return false;
        }
    }
    playAnimation_ = unreal.Describe(found[wanted.size() - 2]);
    setPlayRate_ = unreal.Describe(found[wanted.size() - 1]);
    return true;
}

void Avatars::LoadAnimations(Unreal& unreal, uintptr_t mesh, const Log& log) {
    animationsLoaded_ = true;
    std::vector<std::pair<std::string, std::string>> wanted;
    for (const auto& choice : kAnimations) wanted.emplace_back(choice.name, choice.package);
    const ULONGLONG started = GetTickCount64();
    const auto found = unreal.FindObjects(wanted);
    // an animation only fits meshes of its own skeleton
    const uintptr_t skeleton = unreal.Member(mesh, "Skeleton");
    for (size_t i = 0; i < wanted.size(); i++) {
        ObjectRef& slot = animations_[static_cast<int>(kAnimations[i].gait)];
        if (!slot.object && found[i] && skeleton && unreal.Member(found[i], "Skeleton") == skeleton) slot = unreal.Reference(found[i]);
    }
    std::string missing;
    for (int gait = 0; gait < static_cast<int>(Gait::Count); gait++)
        if (!animations_[gait].object) missing += std::string(missing.empty() ? "" : ", ") + kGaitNames[gait];
    log("animations looked up in " + std::to_string(GetTickCount64() - started) + " ms" +
        (missing.empty() ? std::string(", all found") : ", missing: " + missing));
}

void Avatars::Animate(Unreal& unreal, Avatar& avatar, const MoveState& state) {
    if (!playAnimation_.object || !unreal.Alive(avatar.body)) return;
    const Gait gait = PickGait(state, avatar.gait == Gait::Count ? Gait::Idle : avatar.gait);
    const float rate = PlayRate(gait, state);
    const bool change = gait != avatar.gait;
    if (change) {
        avatar.gait = gait;
        const ObjectRef& animation = animations_[static_cast<int>(gait)];
        if (!unreal.Alive(animation)) return;  // keeps what it was doing
        Call play(playAnimation_);
        play.Set("NewAnimToPlay", animation.object).Set("bLooping", true);
        if (!unreal.Invoke(avatar.body.object, play)) return;
    }
    if (setPlayRate_.object && (change || std::fabs(rate - avatar.rate) > 0.08f)) {
        avatar.rate = rate;
        Call set(setPlayRate_);
        set.Set("Rate", rate);
        unreal.Invoke(avatar.body.object, set);
    }
}

uintptr_t Avatars::SpawnPart(Unreal& unreal, uintptr_t world, uintptr_t sourceComponent, const MoveState& state, uintptr_t* component,
                             const Log& log) {
    const uintptr_t mesh = unreal.Member(sourceComponent, "SkeletalMesh");
    if (!mesh) return 0;
    const Transform where = MakeTransform(state.x, state.y, state.z + meshZ_, state.yaw + meshYaw_);

    Call begin(begin_);
    begin.Set("WorldContextObject", world).Set("ActorClass", actorClass_).Set("SpawnTransform", where)
        .Set("CollisionHandlingOverride", kAlwaysSpawn);
    if (!unreal.Invoke(gameplayStatics_, begin)) {
        log("spawn: BeginDeferredActorSpawnFromClass was refused or failed");
        return 0;
    }
    const uintptr_t actor = begin.Get<uintptr_t>("ReturnValue");
    if (!actor) {
        log("spawn: the game did not create an actor");
        return 0;
    }
    Call finish(finish_);
    finish.Set("Actor", actor).Set("SpawnTransform", where);
    if (!unreal.Invoke(gameplayStatics_, finish)) {
        log("spawn: FinishSpawningActor was refused or failed");
        return 0;
    }
    Call collision(setCollision_);
    collision.Set("bNewActorEnableCollision", false);
    unreal.Invoke(actor, collision);

    *component = unreal.Member(actor, "SkeletalMeshComponent");
    if (!*component) {
        log("spawn: the actor has no mesh component");
        return actor;
    }
    Call setMesh(setMesh_);
    setMesh.Set("NewMesh", mesh).Set("bReinitPose", true);
    if (!unreal.Invoke(*component, setMesh)) log("spawn: SetSkeletalMesh failed");

    // the local player's own material instances (skin, cloth colours)
    Call count(numMaterials_);
    if (unreal.Invoke(sourceComponent, count)) {
        const int32_t materials = std::min(count.Get<int32_t>("ReturnValue"), 64);
        for (int32_t i = 0; i < materials; i++) {
            Call get(getMaterial_);
            get.Set("ElementIndex", i);
            if (!unreal.Invoke(sourceComponent, get)) break;
            const uintptr_t material = get.Get<uintptr_t>("ReturnValue");
            if (!material) continue;
            Call set(setMaterial_);
            set.Set("ElementIndex", i).Set("Material", material);
            if (!unreal.Invoke(*component, set)) break;
        }
    }
    return actor;
}

bool Avatars::Spawn(Unreal& unreal, const PlayerObjects& objects, const MoveState& state, Avatar* out, const Log& log) {
    const uintptr_t body = unreal.Member(objects.pawn, kParts[0]);
    if (!body) {
        log("spawn: the local character has no mesh to copy");
        return false;
    }
    const int32_t location = unreal.PropertyOffset(body, "RelativeLocation");
    const int32_t rotation = unreal.PropertyOffset(body, "RelativeRotation");
    Vector offset{};
    Rotator turn{};
    if (location > 0 && rotation > 0 && unreal.Read(body + location, &offset, sizeof(offset)) &&
        unreal.Read(body + rotation, &turn, sizeof(turn)) && std::fabs(offset.z) < 300 && std::fabs(turn.yaw) <= 360) {
        meshZ_ = offset.z;
        meshYaw_ = turn.yaw;
    }

    uintptr_t bodyComponent = 0;
    const uintptr_t first = SpawnPart(unreal, objects.world, body, state, &bodyComponent, log);
    if (!first) return false;
    out->parts.push_back(unreal.Reference(first));
    if (!bodyComponent) return false;
    out->body = unreal.Reference(bodyComponent);
    if (!animationsLoaded_) LoadAnimations(unreal, unreal.Member(body, "SkeletalMesh"), log);
    std::string names = kParts[0];
    for (size_t i = 1; i < std::size(kParts) && unreal.CallsEnabled(); i++) {
        const uintptr_t source = unreal.Member(objects.pawn, kParts[i]);
        if (!source || !unreal.Member(source, "SkeletalMesh")) continue;
        uintptr_t component = 0;
        const uintptr_t actor = SpawnPart(unreal, objects.world, source, state, &component, log);
        if (!actor) continue;
        out->parts.push_back(unreal.Reference(actor));
        if (!component) continue;
        Call attach(attach_);
        attach.Set("Parent", bodyComponent).Set("SocketName", uint64_t{0}).Set("LocationRule", kSnapToTarget)
            .Set("RotationRule", kSnapToTarget).Set("ScaleRule", kSnapToTarget).Set("bWeldSimulatedBodies", false);
        if (!unreal.Invoke(actor, attach)) log(std::string("spawn: cannot attach ") + kParts[i]);
        Call pose(setMasterPose_);
        pose.Set("NewMasterBoneComponent", bodyComponent).Set("bForceUpdate", true);
        unreal.Invoke(component, pose);
        names += std::string(", ") + kParts[i];
    }
    log("spawned an avatar with " + std::to_string(out->parts.size()) + " part(s): " + names);
    return unreal.CallsEnabled();
}

bool Avatars::Move(Unreal& unreal, const Avatar& avatar, const MoveState& state) {
    if (avatar.parts.empty() || !unreal.Alive(avatar.parts[0])) return false;
    Call move(setLocation_);
    move.Set("NewLocation", Vector{state.x, state.y, state.z + meshZ_})
        .Set("NewRotation", Rotator{0, state.yaw + meshYaw_, 0})
        .Set("bSweep", false)
        .Set("bTeleport", true);
    return unreal.Invoke(avatar.parts[0].object, move);
}

void Avatars::Destroy(Unreal& unreal, Avatar& avatar) {
    for (auto it = avatar.parts.rbegin(); it != avatar.parts.rend(); ++it) {
        if (!unreal.Alive(*it)) continue;
        Call destroy(destroy_);
        unreal.Invoke(it->object, destroy);
    }
    avatar.parts.clear();
}

void Avatars::Update(Unreal& unreal, const PlayerObjects& objects, const std::map<uint16_t, MoveState>& wanted, const Log& log) {
    if (!unreal.Alive(world_) || world_.object != objects.world) {
        Forget();
        world_ = unreal.Reference(objects.world);
    }
    if (!unreal.CallsEnabled()) return;
    for (auto it = avatars_.begin(); it != avatars_.end();) {
        if (wanted.count(it->first)) {
            ++it;
            continue;
        }
        Destroy(unreal, it->second);
        log("removed the avatar of player " + std::to_string(it->first));
        it = avatars_.erase(it);
    }
    for (const auto& [id, state] : wanted) {
        if (!unreal.CallsEnabled()) break;
        const auto found = avatars_.find(id);
        if (found == avatars_.end()) {
            if (failed_.count(id)) continue;
            Avatar avatar;
            log("spawning an avatar for player " + std::to_string(id));
            if (Spawn(unreal, objects, state, &avatar, log)) {
                Animate(unreal, avatar, state);
                avatars_.emplace(id, std::move(avatar));
            } else {
                failed_.insert(id);
                if (unreal.CallsEnabled()) Destroy(unreal, avatar);
            }
        } else if (!Move(unreal, found->second, state)) {
            log("lost the avatar of player " + std::to_string(id));
            if (unreal.CallsEnabled()) Destroy(unreal, found->second);
            avatars_.erase(found);
            failed_.insert(id);
        } else {
            Animate(unreal, found->second, state);
        }
    }
    if (!unreal.CallsEnabled()) log("a game call raised an exception: no further calls into the game until restart");
}

void Avatars::RemoveAll(Unreal& unreal, const Log& log) {
    if (unreal.Alive(world_))
        for (auto& kv : avatars_) Destroy(unreal, kv.second);
    if (!avatars_.empty()) log("removed " + std::to_string(avatars_.size()) + " avatar(s)");
    Forget();
}

void Avatars::Forget() {
    avatars_.clear();
    failed_.clear();
    world_ = ObjectRef{};
    for (auto& animation : animations_) animation = ObjectRef{};
    animationsLoaded_ = false;
}

}  // namespace mdmp::game
