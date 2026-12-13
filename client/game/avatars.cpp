#include "avatars.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "creator.h"
#include "swing_anim.h"
#include "fence.h"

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
constexpr float kArrowMeshYaw = 0;    // degrees: how the arrow's mesh lies along its own axis (tuned in the game)
constexpr uint8_t kMovable = 2;       // EComponentMobility::Movable
// the unseen body beside an avatar (ECollisionChannel, ECollisionResponse, ECollisionEnabled)
constexpr uint8_t kPawnChannel = 2, kPhysicsChannel = 5;  // a character is a pawn; doors and loose things are physics bodies
constexpr uint8_t kIgnore = 0, kBlock = 2, kQueryAndPhysics = 3;
// farther than this in one frame is no walk (a teleport, a correction, a long stall): the body is not swept through
// what lies between, which would throw it about
constexpr float kPushJump = 100.0f;
// the local character's parts, as properties of the pawn: the first one is the body that carries the others
constexpr const char* kParts[] = {"Mesh", "Torso", "Hair", "Hat", "Beard"};
// the creator's face: the renderer of the game's creator, made far under the world for a moment
constexpr const char* kRendererClass = "/Game/Blueprints/CharacterRenderer/BP_CharacterRenderer";
constexpr const char* kHeadParts[] = {"MainMesh", "AdditionalMesh1", "AdditionalMesh4"};  // head, hair, beard
// they would light the world around while the renderer is there
constexpr const char* kRendererLights[] = {"Inventory_DirectionalMainLight", "Inventory_DirectionalAdditionalLight",
                                           "Inventory_PointFillLight"};
constexpr float kRendererDepth = 50000;
constexpr ULONGLONG kHeadSettleMs = 600, kHeadMs = 6000;  // its meshes come a little later

// The game's own animations (it uses the "ALS" locomotion set), per gait: the first one that can be had and fits wins.
// A woman's have the same names in another folder; two of them have a "2" at the end.
struct AnimationChoice {
    Gait gait;
    const char* name;
};
constexpr AnimationChoice kAnimations[] = {
    {Gait::Idle, "Idles/NPC/Standing/Idle_HipsWeightShift_NPC"},
    {Gait::Idle, "Idles/ALS_N_Idle_Pose"},
    {Gait::Walk, "Locomotion/ALS_N_Walk_F"},
    {Gait::Walk, "Locomotion/ALS_N_Walk_F2"},
    {Gait::Run, "Locomotion/ALS_N_Run_F"},
    {Gait::Sprint, "Locomotion/ALS_N_Sprint_F"},
    {Gait::WalkBack, "Locomotion/ALS_N_Walk_B"},
    {Gait::WalkBack, "Locomotion/ALS_N_Walk_B2"},
    {Gait::RunBack, "Locomotion/ALS_N_Run_B"},
};
constexpr const char* kAnimationFolders[] = {"/Game/GFX/Characters/Male/Mature/Animations/",
                                             "/Game/GFX/Characters/Female/Mature/Animations/"};
constexpr const char* kGaitNames[] = {"idle", "walk", "run", "sprint", "walk back", "run back"};

// the quaternion of a rotator in degrees, as the engine makes it
void QuaternionOf(float pitch, float yaw, float roll, float* q) {
    const float k = 3.14159265f / 360.0f;
    const float sp = std::sin(pitch * k), cp = std::cos(pitch * k), sy = std::sin(yaw * k), cy = std::cos(yaw * k),
                sr = std::sin(roll * k), cr = std::cos(roll * k);
    q[0] = cr * sp * sy - sr * cp * cy;
    q[1] = -cr * sp * cy - sr * cp * sy;
    q[2] = cr * cp * sy - sr * sp * cy;
    q[3] = cr * cp * cy + sr * sp * sy;
}
// q * v for a unit quaternion q = (x, y, z, w)
void Rotate(const float* q, const float* v, float* out) {
    const float tx = 2 * (q[1] * v[2] - q[2] * v[1]), ty = 2 * (q[2] * v[0] - q[0] * v[2]), tz = 2 * (q[0] * v[1] - q[1] * v[0]);
    out[0] = v[0] + q[3] * tx + (q[1] * tz - q[2] * ty);
    out[1] = v[1] + q[3] * ty + (q[2] * tx - q[0] * tz);
    out[2] = v[2] + q[3] * tz + (q[0] * ty - q[1] * tx);
}
// the product a * b of two quaternions: b first, then a
void Multiply(const float* a, const float* b, float* out) {
    out[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    out[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    out[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    out[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}
// the turn that takes the unit vector `from` to the unit vector `to` the short way
void ShortestTurn(const float* from, const float* to, float* q) {
    const float dot = from[0] * to[0] + from[1] * to[1] + from[2] * to[2];
    if (dot < -0.9999f) {  // opposite: a half turn across
        q[0] = 0, q[1] = 0, q[2] = 1, q[3] = 0;
        return;
    }
    q[0] = from[1] * to[2] - from[2] * to[1];
    q[1] = from[2] * to[0] - from[0] * to[2];
    q[2] = from[0] * to[1] - from[1] * to[0];
    q[3] = 1 + dot;
    const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; i++) q[i] /= length;
}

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
    // dressing and what is held: without these every avatar copies the local player and holds nothing
    const auto more = unreal.FindObjects({{"StaticMeshActor", "/Script/Engine"},
                                          {"SetMobility", "StaticMeshActor"},
                                          {"SetStaticMesh", "StaticMeshComponent"},
                                          {"K2_SetActorRelativeTransform", "Actor"}});
    staticActorClass_ = more[0];
    setMobility_ = unreal.Describe(more[1]);
    setStaticMesh_ = unreal.Describe(more[2]);
    setRelative_ = unreal.Describe(more[3]);
    setHidden_ = unreal.Describe(unreal.FindObjects({{"SetActorHiddenInGame", "Actor"}})[0]);
    // doors for other players: without these they open only for whoever walks into them
    const auto bodies = unreal.FindObjects({{"TriggerCapsule", "/Script/Engine"}, {"K2_SetActorLocation", "Actor"}});
    place_ = unreal.Describe(bodies[1]);
    capsuleClass_ = place_.object ? bodies[0] : 0;
    std::string problem;
    dressing_ = data_.Prepare(unreal, &problem);
    // carrying: without these a log still lies on the shoulder, but the arm hangs
    const auto pose = unreal.FindObjects({{"PoseableMeshComponent", "/Script/Engine"},
                                          {"AddComponentByClass", "Actor"},
                                          {"CopyPoseFromSkeletalComponent", "PoseableMeshComponent"},
                                          {"GetBoneTransformByName", "PoseableMeshComponent"},
                                          {"SetBoneTransformByName", "PoseableMeshComponent"},
                                          {"SetVisibility", "SceneComponent"},
                                          {"IsVisible", "SceneComponent"}});
    addComponent_ = unreal.Describe(pose[1]);
    copyPose_ = unreal.Describe(pose[2]);
    getBone_ = unreal.Describe(pose[3]);
    setBone_ = unreal.Describe(pose[4]);
    setVisible_ = unreal.Describe(pose[5]);
    isVisible_ = unreal.Describe(pose[6]);
    const auto donor = unreal.FindObjects({{"SetAnimClass", "SkeletalMeshComponent"},
                                           {"LinkAnimClassLayers", "SkeletalMeshComponent"},
                                           {"GetSocketTransform", "SceneComponent"},
                                           {"SetCollisionEnabled", "PrimitiveComponent"}});
    setAnimClass_ = unreal.Describe(donor[0]);
    linkLayers_ = unreal.Describe(donor[1]);
    socketAt_ = unreal.Describe(donor[2]);
    noCollision_ = unreal.Describe(donor[3]);
    poseableClass_ = addComponent_.object && copyPose_.object && getBone_.object && setBone_.object && setVisible_.object ? pose[0] : 0;
    PrepareClothes(unreal);
    return true;
}

void Avatars::LoadAnimations(Unreal& unreal, uintptr_t mesh, bool female, const Log& log) {  // female: the women's set
    animationsLoaded_[female] = true;
    if (!dressing_) return log("animations: the game's loading functions are not there");
    const ULONGLONG started = GetTickCount64();
    // an animation only fits meshes of its own skeleton
    const uintptr_t skeleton = unreal.Member(mesh, "Skeleton");
    for (auto& slot : animations_[female])
        if (!unreal.Alive(slot)) slot = ObjectRef{};
    for (const AnimationChoice& choice : kAnimations) {
        ObjectRef& slot = animations_[female][static_cast<int>(choice.gait)];
        if (slot.object || !unreal.CallsEnabled()) continue;
        const uintptr_t found = data_.Load(unreal, std::string(kAnimationFolders[female]) + choice.name);
        if (found && skeleton && unreal.Member(found, "Skeleton") == skeleton) slot = unreal.Reference(found);
    }
    std::string missing;
    for (int gait = 0; gait < static_cast<int>(Gait::Count); gait++)
        if (!animations_[female][gait].object) missing += std::string(missing.empty() ? "" : ", ") + kGaitNames[gait];
    log(std::string(female ? "a woman's" : "a man's") + " animations looked up in " +
        std::to_string(GetTickCount64() - started) + " ms" +
        (missing.empty() ? std::string(", all found") : ", missing: " + missing));
}

void Avatars::Animate(Unreal& unreal, Avatar& avatar, const MoveState& state, const Log& log) {
    if (!playAnimation_.object || !unreal.Alive(avatar.body) || GetTickCount64() < avatar.actingUntil) return;
    const Gait gait = PickGait(state, avatar.gait == Gait::Count ? Gait::Idle : avatar.gait);
    const float rate = PlayRate(gait, state);
    const bool change = gait != avatar.gait;
    if (change) {
        avatar.gait = gait;
        const ObjectRef& animation = animations_[avatar.womanMoves][static_cast<int>(gait)];
        // One that no avatar plays is let go by the game after a while, as nothing else of it may use it (a woman's, in
        // a world without villagers): it is loaded again.
        if (animation.object && !unreal.Alive(animation)) {
            const uintptr_t mesh = unreal.Member(avatar.body.object, "SkeletalMesh");
            if (mesh) LoadAnimations(unreal, mesh, avatar.womanMoves, log);
        }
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

#ifdef MDMP_RESEARCH
// research: where riders sit, instead of the creature's own seat (do carry.seat forward up, in cm)
static bool gSeatTuned = false;
static float gSeatForward = 0, gSeatUp = 0;
#endif

// Where a rider's body is: on its animal, a little forward of the animal's middle and up from it.
static MoveState Seated(const MoveState& state, const std::string& mount) {
    const Creature* horse = mount.empty() ? nullptr : FindCreature(mount);
    if (!horse || !horse->riderIdle) return state;
    MoveState seated = state;
    const float yaw = state.yaw * 0.017453293f;
    float forward = horse->seatForward, up = horse->seatUp;
#ifdef MDMP_RESEARCH
    if (gSeatTuned) forward = gSeatForward, up = gSeatUp;
#endif
    seated.x += std::cos(yaw) * forward;
    seated.y += std::sin(yaw) * forward;
    seated.z += up;
    return seated;
}

uintptr_t Avatars::SpawnActor(Unreal& unreal, uintptr_t world, uintptr_t actorClass, const MoveState& state, const Log& log) {
    const Transform where = MakeTransform(state.x, state.y, state.z + meshZ_, state.yaw + meshYaw_);

    Call begin(begin_);
    begin.Set("WorldContextObject", world).Set("ActorClass", actorClass).Set("SpawnTransform", where)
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
    return actor;
}

uintptr_t Avatars::SpawnMesh(Unreal& unreal, uintptr_t world, uintptr_t mesh, const MoveState& state, uintptr_t* component,
                             const Log& log) {
    if (!mesh) return 0;
    const uintptr_t actor = SpawnActor(unreal, world, actorClass_, state, log);
    if (!actor) return 0;
    *component = unreal.Member(actor, "SkeletalMeshComponent");
    if (!*component) {
        log("spawn: the actor has no mesh component");
        return actor;
    }
    Call setMesh(setMesh_);
    setMesh.Set("NewMesh", mesh).Set("bReinitPose", true);
    if (!unreal.Invoke(*component, setMesh)) log("spawn: SetSkeletalMesh failed");
    return actor;
}

uintptr_t Avatars::SpawnPart(Unreal& unreal, uintptr_t world, uintptr_t sourceComponent, const MoveState& state, uintptr_t* component,
                             const Log& log) {
    const uintptr_t actor = SpawnMesh(unreal, world, unreal.Member(sourceComponent, "SkeletalMesh"), state, component, log);
    if (!actor || !*component) return actor;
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

bool Avatars::Spawn(Unreal& unreal, const PlayerObjects& objects, const Remote& remote, Avatar* out, const Log& log) {
    const MoveState& state = remote.state;
    out->look = remote.look;
    // where the body sits under the character, as the local one does
    const uintptr_t own = unreal.Member(objects.pawn, kParts[0]);
    const int32_t location = own ? unreal.PropertyOffset(own, "RelativeLocation") : -1;
    const int32_t rotation = own ? unreal.PropertyOffset(own, "RelativeRotation") : -1;
    Vector offset{};
    Rotator turn{};
    if (location > 0 && rotation > 0 && unreal.Read(own + location, &offset, sizeof(offset)) &&
        unreal.Read(own + rotation, &turn, sizeof(turn)) && std::fabs(offset.z) < 300 && std::fabs(turn.yaw) <= 360) {
        meshZ_ = offset.z;
        meshYaw_ = turn.yaw;
    }
    if (const Creature* creature = FindCreature(remote.look.creature))
        return SpawnCreature(unreal, objects, *creature, remote, out, log);
    if (!remote.look.dressed || !dressing_) return SpawnCopy(unreal, objects, state, out, log);
    PlayerLook body = remote.look;
    if (body.created) {
        // the head and hair come from the creator, a moment later (MakeHeads)
        body.parts[0] = body.parts[6] = kNoPart;
        out->wantsHead = true;
    }
    auto modules = body.outfitted ? data_.Outfit(unreal, body, log) : data_.Modules(unreal, body, log);
    if (body.outfitted && !modules.empty()) {
        // the game's clothes make the body; the head and hair are still the villagers' (or the creator's, later)
        PlayerLook head = body;
        head.parts.fill(kNoPart);
        head.parts[0] = body.parts[0];
        head.parts[6] = body.parts[6];
        for (const auto& module : data_.Modules(unreal, head, log)) modules.push_back(module);
    }
    if (modules.empty()) {
        log("spawn: nothing of the look can be had; a copy of the local player instead");
        out->wantsHead = false;
        return unreal.CallsEnabled() && SpawnCopy(unreal, objects, state, out, log);
    }
    out->female = remote.look.female;
    out->womanMoves = out->female && !body.outfitted;
    uintptr_t carrier = 0;
    std::string names;
    for (const auto& [name, mesh] : modules) {
        if (!unreal.CallsEnabled()) break;
        uintptr_t component = 0;
        const uintptr_t actor = SpawnMesh(unreal, objects.world, mesh, state, &component, log);
        if (!actor) continue;
        out->parts.push_back(unreal.Reference(actor));
        names += std::string(names.empty() ? "" : ", ") + name + " " + unreal.ObjectName(mesh);
        if (!carrier) {
            carrier = component;
            out->body = unreal.Reference(component);
            if (!animationsLoaded_[out->womanMoves]) LoadAnimations(unreal, mesh, out->womanMoves, log);
        } else if (component) {
            Follow(unreal, actor, component, carrier, name, log);
        }
    }
    log("spawned a " + std::string(out->female ? "woman" : "man") + " of " + std::to_string(out->parts.size()) +
        " module(s): " + names);
    return carrier && unreal.CallsEnabled();
}

void Avatars::VillagerHead(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const Remote& remote,
                           const Log& log) {
    if (!unreal.Alive(avatar.body)) return;
    PlayerLook head = remote.look;
    head.parts.fill(kNoPart);
    head.parts[0] = remote.look.parts[0];
    head.parts[6] = remote.look.parts[6];
    for (const auto& [name, mesh] : data_.Modules(unreal, head, log)) {
        if (!unreal.CallsEnabled()) return;
        uintptr_t component = 0;
        const uintptr_t actor = SpawnMesh(unreal, objects.world, mesh, remote.state, &component, log);
        if (!actor) continue;
        avatar.parts.push_back(unreal.Reference(actor));
        if (component) Follow(unreal, actor, component, avatar.body.object, name, log);
        if (component) FollowPose(unreal, avatar, component);
    }
}

bool Avatars::StartHead(Unreal& unreal, const PlayerObjects& objects, uint16_t id, const Remote& remote, const Log& log) {
    if (!unreal.Alive(rendererClass_)) {
        const uintptr_t found = data_.LoadClass(unreal, kRendererClass);
        if (!found) {
            log("a creator's face: the renderer of the game's creator cannot be had");
            return false;
        }
        rendererClass_ = unreal.Reference(found);
    }
    MoveState below = remote.state;
    below.z -= kRendererDepth;
    const uintptr_t renderer = SpawnActor(unreal, objects.world, rendererClass_.object, below, log);
    if (!renderer) return false;
    HeadJob job{id, remote.look, unreal.Reference(renderer), GetTickCount64()};
    Call hide(setHidden_);
    hide.Set("bNewHidden", true);
    unreal.Invoke(renderer, hide);
    // as the creator's own window does with a renderer it makes
    const Function init = unreal.Describe(unreal.FindFunction(renderer, "InitCharacterRenderer"));
    Call start(init);
    start.Set("RendererType", uint8_t{1}).Set("CharacterType", uint8_t{0})
        .Set("sex", static_cast<uint8_t>(remote.look.female ? 1 : 0));
    if (!unreal.Invoke(renderer, start) || !ApplyCreatorLook(unreal, data_, renderer, remote.look.creator, log)) {
        log("a creator's face: the renderer did not take the look");
        Remove(unreal, job.renderer);
        return false;
    }
    for (const char* name : kRendererLights) {
        const uintptr_t light = unreal.Member(renderer, name);
        if (!light) continue;
        const Function off = unreal.Describe(unreal.FindFunction(light, "SetVisibility"));
        Call call(off);
        call.Set("bNewVisibility", false).Set("bPropagateToChildren", false);
        unreal.Invoke(light, call);
    }
    job_ = std::move(job);
    return true;
}

void Avatars::CopyHead(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, uintptr_t renderer,
                       const MoveState& state, const Log& log) {
    std::string names;
    for (const char* name : kHeadParts) {
        if (!unreal.CallsEnabled() || !unreal.Alive(avatar.body)) return;
        const uintptr_t source = unreal.Member(renderer, name);
        if (!source || !unreal.Member(source, "SkeletalMesh")) continue;
        uintptr_t component = 0;
        const uintptr_t actor = SpawnPart(unreal, objects.world, source, state, &component, log);
        if (!actor) continue;
        avatar.parts.push_back(unreal.Reference(actor));
        if (component) Follow(unreal, actor, component, avatar.body.object, name, log);
        if (component) FollowPose(unreal, avatar, component);
        names += std::string(names.empty() ? "" : ", ") + unreal.ObjectName(unreal.Member(source, "SkeletalMesh"));
    }
    log("a creator's face put on: " + names);
}

void Avatars::MakeHeads(Unreal& unreal, const PlayerObjects& objects, const std::map<uint16_t, Remote>& wanted,
                        const Log& log) {
    if (job_) {
        const auto avatar = avatars_.find(job_->player);
        const auto remote = wanted.find(job_->player);
        if (avatar == avatars_.end() || remote == wanted.end() || !avatar->second.look.SameBody(job_->look) ||
            !unreal.Alive(job_->renderer)) {
            Remove(unreal, job_->renderer);
            job_.reset();
            return;
        }
        const uintptr_t renderer = job_->renderer.object;
        const ULONGLONG age = GetTickCount64() - job_->started;
        const uintptr_t head = unreal.Member(renderer, "MainMesh");
        const bool there = head && unreal.Member(head, "SkeletalMesh");
        if (age < kHeadSettleMs || (!there && age < kHeadMs)) return;
        if (there) {
            CopyHead(unreal, objects, avatar->second, renderer, remote->second.state, log);
        } else {
            log("a creator's face did not come; a villager's head instead");
            VillagerHead(unreal, objects, avatar->second, remote->second, log);
        }
        avatar->second.wantsHead = false;
        Remove(unreal, job_->renderer);
        job_.reset();
        return;
    }
    for (auto& [id, avatar] : avatars_) {
        const auto remote = wanted.find(id);
        if (!avatar.wantsHead || remote == wanted.end()) continue;
        if (!StartHead(unreal, objects, id, remote->second, log)) {
            avatar.wantsHead = false;
            VillagerHead(unreal, objects, avatar, remote->second, log);
        }
        return;  // one at a time
    }
}

bool Avatars::SpawnCopy(Unreal& unreal, const PlayerObjects& objects, const MoveState& state, Avatar* out, const Log& log) {
    const uintptr_t body = unreal.Member(objects.pawn, kParts[0]);
    if (!body) {
        log("spawn: the local character has no mesh to copy");
        return false;
    }
    uintptr_t bodyComponent = 0;
    const uintptr_t first = SpawnPart(unreal, objects.world, body, state, &bodyComponent, log);
    if (!first) return false;
    out->parts.push_back(unreal.Reference(first));
    if (!bodyComponent) return false;
    out->body = unreal.Reference(bodyComponent);
    if (!animationsLoaded_[0]) LoadAnimations(unreal, unreal.Member(body, "SkeletalMesh"), false, log);
    std::string names = kParts[0];
    for (size_t i = 1; i < std::size(kParts) && unreal.CallsEnabled(); i++) {
        const uintptr_t source = unreal.Member(objects.pawn, kParts[i]);
        if (!source || !unreal.Member(source, "SkeletalMesh")) continue;
        uintptr_t component = 0;
        const uintptr_t actor = SpawnPart(unreal, objects.world, source, state, &component, log);
        if (!actor) continue;
        out->parts.push_back(unreal.Reference(actor));
        if (!component) continue;
        Follow(unreal, actor, component, bodyComponent, kParts[i], log);
        names += std::string(", ") + kParts[i];
    }
    log("spawned an avatar with " + std::to_string(out->parts.size()) + " part(s): " + names);
    return unreal.CallsEnabled();
}

bool Avatars::Attach(Unreal& unreal, uintptr_t actor, uintptr_t component, uint64_t socket) {
    Call attach(attach_);
    attach.Set("Parent", component).Set("SocketName", socket).Set("LocationRule", kSnapToTarget)
        .Set("RotationRule", kSnapToTarget).Set("ScaleRule", kSnapToTarget).Set("bWeldSimulatedBodies", false);
    return unreal.Invoke(actor, attach);
}

// A part goes where the carrier goes and moves as it does.
void Avatars::Follow(Unreal& unreal, uintptr_t actor, uintptr_t component, uintptr_t body, const char* what, const Log& log) {
    if (!Attach(unreal, actor, body, 0)) log(std::string("spawn: cannot attach ") + what);
    Call pose(setMasterPose_);
    pose.Set("NewMasterBoneComponent", body).Set("bForceUpdate", true);
    unreal.Invoke(component, pose);
}

void Avatars::FollowPose(Unreal& unreal, const Avatar& avatar, uintptr_t component) {
    if (!unreal.Alive(avatar.poseable)) return;
    Call pose(setMasterPose_);
    pose.Set("NewMasterBoneComponent", avatar.poseable.object).Set("bForceUpdate", true);
    unreal.Invoke(component, pose);
}

void Avatars::Hold(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const Remote& remote, const Log& log) {
    avatar.held = remote.look.held;
    avatar.handTool = false;
    avatar.handOn = ObjectRef{};
    Remove(unreal, avatar.inHand);
    if (avatar.held.empty() || !dressing_ || !unreal.Alive(avatar.body)) return;
    if (!staticActorClass_ || !setMobility_.object || !setStaticMesh_.object || !setRelative_.object)
        return log("in a hand: the game lacks a function this takes");
    Grip grip;
    if (!data_.Held(unreal, avatar.held, &grip, log) || !unreal.Alive(grip.mesh) || !unreal.CallsEnabled()) return;
    const uintptr_t actor = SpawnActor(unreal, objects.world, staticActorClass_, remote.state, log);
    if (!actor) return;
    avatar.inHand = unreal.Reference(actor);
    avatar.handSocket = grip.socket;
    avatar.handTool = unreal.Alive(grip.holdable);
    // a rider's goes on the body that is drawn (KeepRiderArm)
    const uintptr_t on = LeadsArm(avatar) && unreal.Alive(avatar.poseable) ? avatar.poseable.object : avatar.body.object;
    avatar.handOn = unreal.Reference(on);
    // it has to be able to move before it gets its model and goes into the hand
    Call mobility(setMobility_);
    mobility.Set("InMobility", kMovable);
    const uintptr_t component = unreal.Member(actor, "StaticMeshComponent");
    Call mesh(setStaticMesh_);
    mesh.Set("NewMesh", grip.mesh.object);
    if (!unreal.Invoke(actor, mobility) || !component || !unreal.Invoke(component, mesh) ||
        !Attach(unreal, actor, on, grip.socket)) {
        log("in a hand: " + avatar.held + " could not be put there");
        return Remove(unreal, avatar.inHand);
    }
    if (!grip.placed) return;
    const std::array<float, 12>& place = avatar.female ? grip.female : grip.male;
    Transform relative{};
    std::memcpy(&relative, place.data(), sizeof(relative));
    Call set(setRelative_);
    set.Set("NewRelativeTransform", relative).Set("bSweep", false).Set("bTeleport", true);
    if (!unreal.Invoke(actor, set)) log("in a hand: " + avatar.held + " could not be turned as the game holds it");
}

void Avatars::MakePusher(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const MoveState& state,
                         const Log& log) {
    if (!capsuleClass_ || !unreal.CallsEnabled()) return;
    // the size of the local character's own capsule
    float radius = 30, half = 90;
    if (const uintptr_t own = unreal.Member(objects.pawn, "CapsuleComponent")) {
        float r = 0, h = 0;
        if (unreal.GetFloat(own, "CapsuleRadius", &r) && r >= 15 && r <= 60) radius = r;
        if (unreal.GetFloat(own, "CapsuleHalfHeight", &h) && h >= 40 && h <= 130) half = h;
    }
    const Transform where = MakeTransform(state.x, state.y, state.z, 0);
    Call begin(begin_);
    begin.Set("WorldContextObject", objects.world).Set("ActorClass", capsuleClass_).Set("SpawnTransform", where)
        .Set("CollisionHandlingOverride", kAlwaysSpawn);
    if (!unreal.Invoke(gameplayStatics_, begin)) return log("doors: the unseen body could not be made");
    const uintptr_t actor = begin.Get<uintptr_t>("ReturnValue");
    const uintptr_t body = actor ? unreal.Member(actor, "CollisionComponent") : 0;
    const auto set = [&](const char* function, auto fill) {
        if (!body || !unreal.CallsEnabled()) return false;
        const Function description = unreal.Describe(unreal.FindFunction(body, function));
        Call call(description);
        fill(call);
        return call.Valid() && unreal.Invoke(body, call);
    };
    // all of it before the actor begins: it is never in the world as the trigger the class makes it
    const bool made =
        set("SetMobility", [](Call& c) { c.Set("NewMobility", kMovable); }) &&
        set("SetCapsuleSize",
            [&](Call& c) { c.Set("InRadius", radius).Set("InHalfHeight", half).Set("bUpdateOverlaps", false); }) &&
        set("SetCollisionResponseToAllChannels", [](Call& c) { c.Set("NewResponse", kIgnore); }) &&
        set("SetCollisionResponseToChannel",
            [](Call& c) { c.Set("Channel", kPhysicsChannel).Set("NewResponse", kBlock); }) &&
        set("SetCollisionObjectType", [](Call& c) { c.Set("Channel", kPawnChannel); }) &&
        set("SetCollisionEnabled", [](Call& c) { c.Set("NewType", kQueryAndPhysics); });
    if (!actor || !unreal.CallsEnabled()) return log("doors: the unseen body could not be made");
    Call finish(finish_);
    finish.Set("Actor", actor).Set("SpawnTransform", where);
    if (!unreal.Invoke(gameplayStatics_, finish)) return log("doors: the unseen body did not begin");
    avatar.pusher = unreal.Reference(actor);
    avatar.pushed[0] = state.x, avatar.pushed[1] = state.y, avatar.pushed[2] = state.z;
    if (!made) {
        // as a trigger with other settings it might stand in someone's way
        log("doors: the unseen body did not take its settings; there is none");
        Remove(unreal, avatar.pusher);
    }
}

void Avatars::Push(Unreal& unreal, Avatar& avatar, const MoveState& state) {
    if (!unreal.Alive(avatar.pusher)) return;
    const float dx = state.x - avatar.pushed[0], dy = state.y - avatar.pushed[1], dz = state.z - avatar.pushed[2];
    const float way = dx * dx + dy * dy + dz * dz;
    if (way < 0.01f) return;
    Call move(place_);
    // moved, not teleported, unless it jumps: only a moved body pushes what it meets
    move.Set("NewLocation", Vector{state.x, state.y, state.z}).Set("bSweep", false)
        .Set("bTeleport", way > kPushJump * kPushJump);
    if (unreal.Invoke(avatar.pusher.object, move))
        avatar.pushed[0] = state.x, avatar.pushed[1] = state.y, avatar.pushed[2] = state.z;
}

bool Avatars::Move(Unreal& unreal, const Avatar& avatar, const MoveState& state) {
    if (avatar.parts.empty() || !unreal.Alive(avatar.parts[0])) return false;
    Call move(setLocation_);
    // an animal lies dead on its side: turned about its own length (the mesh's length is the actor's Y)
    const bool lying = avatar.creature && avatar.dead;
    move.Set("NewLocation", Vector{state.x, state.y, state.z + meshZ_ + (lying ? avatar.creature->lying : 0.0f)})
        .Set("NewRotation", Rotator{lying ? 90.0f : 0.0f, state.yaw + meshYaw_, 0})
        .Set("bSweep", false)
        .Set("bTeleport", true);
    return unreal.Invoke(avatar.parts[0].object, move);
}

void Avatars::Remove(Unreal& unreal, ObjectRef& actor) {
    if (unreal.Alive(actor)) {
        Call destroy(destroy_);
        unreal.Invoke(actor.object, destroy);
    }
    actor = ObjectRef{};
}

void Avatars::Destroy(Unreal& unreal, Avatar& avatar) {
    Undress(unreal, avatar.clothes);
    for (ObjectRef& one : avatar.logs) Remove(unreal, one);
    avatar.logs.clear();
    Remove(unreal, avatar.poseActor);
    Remove(unreal, avatar.inHand);
    Remove(unreal, avatar.pusher);
    for (auto it = avatar.parts.rbegin(); it != avatar.parts.rend(); ++it) Remove(unreal, *it);
    avatar.parts.clear();
}

// ---- carrying on the shoulder ----
// The game has no animation for it. A log lies on the upper spine (the game's own Log model, smaller), and the right arm
// is held up to it: that cannot be an animation, so the body that is seen is a poseable one that copies the animated
// body every frame and then turns the two bones of the arm, while the animated one, hidden, goes on walking.

void Avatars::CarryOwn(const std::string& item, uint8_t count) {
    if (own_.item == item && own_.count == count) return;
    own_.item = item;
    own_.count = count;
    own_.dirty = true;
}

std::vector<ObjectRef> Avatars::PutLogs(Unreal& unreal, const PlayerObjects& objects, const std::string& item, uint8_t count,
                                        uintptr_t on, const MoveState& state, const Log& log) {
    std::vector<ObjectRef> made;
    if (!dressing_ || !staticActorClass_ || !setMobility_.object || !setStaticMesh_.object || !setRelative_.object || !on) return made;
    Grip grip;
    if (!data_.Held(unreal, item, &grip, log) || !unreal.Alive(grip.mesh) || !unreal.CallsEnabled()) return made;
    if (!boneSpine_) {
        boneSpine_ = data_.MakeName(unreal, "spine_03");
        boneUpper_ = data_.MakeName(unreal, "upperarm_r");
        boneFore_ = data_.MakeName(unreal, "lowerarm_r1");
        boneHand_ = data_.MakeName(unreal, "hand_r");
    }
    if (!boneSpine_) return made;
    for (uint8_t i = 0; i < std::min<uint8_t>(count, kMaxCarried); i++) {
        const uintptr_t actor = SpawnActor(unreal, objects.world, staticActorClass_, state, log);
        if (!actor) break;
        made.push_back(unreal.Reference(actor));
        Call mobility(setMobility_);
        mobility.Set("InMobility", kMovable);
        const uintptr_t component = unreal.Member(actor, "StaticMeshComponent");
        Call mesh(setStaticMesh_);
        mesh.Set("NewMesh", grip.mesh.object);
        if (!unreal.Invoke(actor, mobility) || !component || !unreal.Invoke(component, mesh) ||
            !Attach(unreal, actor, on, boneSpine_)) {
            log("carrying: " + item + " could not be put on the shoulder");
            break;
        }
        const CarryTuning::LogPlace& place = tuning_.logs[i];
        Transform relative{};
        QuaternionOf(place.pitch, place.yaw, place.roll, &relative.qx);
        relative.tx = place.up, relative.ty = place.forward, relative.tz = place.right;
        relative.sx = relative.sy = relative.sz = place.scale;
        Call set(setRelative_);
        set.Set("NewRelativeTransform", relative).Set("bSweep", false).Set("bTeleport", true);
        unreal.Invoke(actor, set);
    }
    if (made.size() < std::min<uint8_t>(count, kMaxCarried)) {
        for (ObjectRef& one : made) Remove(unreal, one);
        made.clear();
    }
    return made;
}

void Avatars::Carry(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const Remote& remote, const Log& log) {
    avatar.carried = remote.look.carried;
    avatar.carriedCount = remote.look.carriedCount;
    avatar.tuned = tuningRevision_;
    for (ObjectRef& one : avatar.logs) Remove(unreal, one);
    avatar.logs.clear();
    if (!avatar.carriedCount || !unreal.Alive(avatar.body)) return DropPose(unreal, avatar);
    avatar.logs = PutLogs(unreal, objects, avatar.carried, avatar.carriedCount, avatar.body.object, remote.state, log);
    if (avatar.logs.empty()) return DropPose(unreal, avatar);  // nothing to hold up an arm to
    if (!unreal.Alive(avatar.poseable) && !MakePose(unreal, objects, avatar, remote.state, log))
        log("carrying: the arm will hang: no poseable body");
}

bool Avatars::MakePose(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const MoveState& state, const Log& log) {
    if (!poseableClass_ || !unreal.CallsEnabled() || !unreal.Alive(avatar.body)) return false;
    const uintptr_t source = avatar.body.object;
    const uintptr_t mesh = unreal.Member(source, "SkeletalMesh");
    if (!mesh) return false;
    const uintptr_t actor = SpawnActor(unreal, objects.world, actorClass_, state, log);
    if (!actor) return false;
    avatar.poseActor = unreal.Reference(actor);
    const Transform identity{0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0};
    Call add(addComponent_);
    add.Set("Class", poseableClass_).Set("bManualAttachment", false).Set("RelativeTransform", identity).Set("bDeferredFinish", false);
    const uintptr_t component = unreal.Invoke(actor, add) ? add.Get<uintptr_t>("ReturnValue") : 0;
    if (!component) {
        Remove(unreal, avatar.poseActor);
        return false;
    }
    Call setMesh(setMesh_);
    setMesh.Set("NewMesh", mesh).Set("bReinitPose", true);
    unreal.Invoke(component, setMesh);
    // the skin of the animated body
    Call count(numMaterials_);
    if (unreal.Invoke(source, count)) {
        const int32_t materials = std::min(count.Get<int32_t>("ReturnValue"), 64);
        for (int32_t i = 0; i < materials; i++) {
            Call get(getMaterial_);
            get.Set("ElementIndex", i);
            if (!unreal.Invoke(source, get)) break;
            const uintptr_t material = get.Get<uintptr_t>("ReturnValue");
            if (!material) continue;
            Call put(setMaterial_);
            put.Set("ElementIndex", i).Set("Material", material);
            if (!unreal.Invoke(component, put)) break;
        }
    }
    // it goes where the animated body goes
    Attach(unreal, actor, source, 0);
    avatar.poseable = unreal.Reference(component);
    // A body that is not drawn stops animating unless it is told to go on (EVisibilityBasedAnimTickOption 0, always).
    if (const int32_t at = unreal.PropertyOffset(source, "VisibilityBasedAnimTickOption"); at >= 0) {
        const uint8_t always = 0;
        unreal.Write(source + at, &always, 1);
    }
    Call hide(setVisible_);
    hide.Set("bNewVisibility", false).Set("bPropagateToChildren", false);
    unreal.Invoke(source, hide);
    // hair, hat and beard follow the poseable body now
    for (const uintptr_t part : Followers(unreal, avatar)) {
        Call pose(setMasterPose_);
        pose.Set("NewMasterBoneComponent", component).Set("bForceUpdate", true);
        unreal.Invoke(part, pose);
    }
    Pose(unreal, avatar, log);
    return true;
}

void Avatars::DropPose(Unreal& unreal, Avatar& avatar) {
    if (!avatar.poseActor.object) return;
    Remove(unreal, avatar.poseActor);
    avatar.poseable = ObjectRef{};
    if (!unreal.Alive(avatar.body)) return;
    for (const uintptr_t part : Followers(unreal, avatar)) {
        Call pose(setMasterPose_);
        pose.Set("NewMasterBoneComponent", avatar.body.object).Set("bForceUpdate", true);
        unreal.Invoke(part, pose);
        if (avatar.own) {  // back from the first person view's widened bounds (SetOwnView)
            const Function wider = unreal.Describe(unreal.FindFunction(part, "SetBoundsScale"));
            if (wider.object) {
                Call one(wider);
                one.Set("NewBoundsScale", 1.0f);
                unreal.Invoke(part, one);
            }
        }
    }
    Call show(setVisible_);
    show.Set("bNewVisibility", true).Set("bPropagateToChildren", false);
    unreal.Invoke(avatar.body.object, show);
}

// the bone's own X axis (along it) turned to `direction`, the short way from what the animation made of it
void Avatars::Aim(Unreal& unreal, uintptr_t poseable, uint64_t bone, const float* direction) {
    constexpr uint8_t kComponentSpace = 1;  // EBoneSpaces
    Call get(getBone_);
    get.Set("BoneName", bone).Set("BoneSpace", kComponentSpace);
    if (!unreal.Invoke(poseable, get)) return;
    Transform now = get.Get<Transform>("ReturnValue");
    const float along[3] = {1, 0, 0};
    float where[3], turn[4], result[4];
    Rotate(&now.qx, along, where);
    ShortestTurn(where, direction, turn);
    Multiply(turn, &now.qx, result);
    now.qx = result[0], now.qy = result[1], now.qz = result[2], now.qw = result[3];
    Call set(setBone_);
    set.Set("BoneName", bone).Set("InTransform", now).Set("BoneSpace", kComponentSpace);
    unreal.Invoke(poseable, set);
}

// The arm reaches the log: the hand goes where `grip` says on the log, as far as the bones of this body reach, with
// the elbow towards `pole` (two bones, so the angle at the elbow follows from the lengths).
void Avatars::Pose(Unreal& unreal, Avatar& avatar, const Log& log) {
    if (!avatar.poseable.object || !unreal.Alive(avatar.poseable) || !unreal.Alive(avatar.body)) return;
    Call copy(copyPose_);
    copy.Set("InComponentToCopy", avatar.body.object);
    if (!unreal.Invoke(avatar.poseable.object, copy)) return;
    if (LeadsArm(avatar)) return PoseRider(unreal, avatar, log);
    const uintptr_t poseable = avatar.poseable.object;
    const auto boneAt = [&](uint64_t bone, Transform* out) {
        Call get(getBone_);
        get.Set("BoneName", bone).Set("BoneSpace", uint8_t{1});  // EBoneSpaces: the space of the component
        if (!unreal.Invoke(poseable, get)) return false;
        *out = get.Get<Transform>("ReturnValue");
        return true;
    };
    Transform spine, shoulder, elbow, hand;
    if (!boneAt(boneSpine_, &spine) || !boneAt(boneUpper_, &shoulder) || !boneAt(boneFore_, &elbow) || !boneAt(boneHand_, &hand))
        return;
    const auto length = [](const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
    const auto between = [&](const float* from, const float* to, float* out) {
        for (int i = 0; i < 3; i++) out[i] = to[i] - from[i];
    };
    const float s[3] = {shoulder.tx, shoulder.ty, shoulder.tz}, e[3] = {elbow.tx, elbow.ty, elbow.tz},
                h[3] = {hand.tx, hand.ty, hand.tz};
    float arm[3], fore[3];
    between(s, e, arm);
    between(e, h, fore);
    const float upper = length(arm), lower = length(fore);
    if (upper < 1 || lower < 1) return;
    // where the hand is to be: the log's middle on the bone of the spine, and the grip from there
    const float axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};  // up the spine, forward, to the right
    const CarryTuning::LogPlace& place = tuning_.logs[0];
    const float along[3] = {place.up + tuning_.grip[0], place.forward + tuning_.grip[1], place.right + tuning_.grip[2]};
    float target[3] = {spine.tx, spine.ty, spine.tz};
    for (int axis = 0; axis < 3; axis++) {
        float turned[3];
        Rotate(&spine.qx, axes[axis], turned);
        for (int i = 0; i < 3; i++) target[i] += turned[i] * along[axis];
    }
    float to[3];
    between(s, target, to);
    const float distance = length(to);
    if (distance < 1) return;
    float direction[3];
    for (int i = 0; i < 3; i++) direction[i] = to[i] / distance;
    const float reach = std::min(std::max(distance, std::fabs(upper - lower) + 0.5f), upper + lower - 0.5f);
    const float back = (upper * upper - lower * lower + reach * reach) / (2 * reach);
    const float bend = std::sqrt(std::max(0.0f, upper * upper - back * back));
    // the elbow's side: `pole` without what points along the arm
    float side[3] = {tuning_.pole[0], tuning_.pole[1], tuning_.pole[2]};
    const float along_dot = side[0] * direction[0] + side[1] * direction[1] + side[2] * direction[2];
    for (int i = 0; i < 3; i++) side[i] -= direction[i] * along_dot;
    const float sideLength = length(side);
    if (sideLength < 0.01f) return;
    float bone[3], newElbow[3], reached[3];
    for (int i = 0; i < 3; i++) {
        newElbow[i] = s[i] + direction[i] * back + side[i] / sideLength * bend;
        reached[i] = s[i] + direction[i] * reach;
    }
    between(s, newElbow, bone);
    float upperDirection[3] = {bone[0] / upper, bone[1] / upper, bone[2] / upper};
    between(newElbow, reached, bone);
    const float lowerLength = length(bone);
    if (lowerLength < 1) return;
    float lowerDirection[3] = {bone[0] / lowerLength, bone[1] / lowerLength, bone[2] / lowerLength};
    Aim(unreal, poseable, boneUpper_, upperDirection);
    Aim(unreal, poseable, boneFore_, lowerDirection);
    // the fingers bent at the wrist over the log (where `finger` says, in the frame of the spine)
    float fingerDirection[3] = {lowerDirection[0], lowerDirection[1], lowerDirection[2]};
    if (boneHand_ && length(tuning_.finger) > 0.01f) {
        float wanted[3] = {0, 0, 0};
        for (int axis = 0; axis < 3; axis++) {
            float turned[3];
            Rotate(&spine.qx, axes[axis], turned);
            for (int i = 0; i < 3; i++) wanted[i] += turned[i] * tuning_.finger[axis];
        }
        const float size = length(wanted);
        for (int i = 0; i < 3; i++) fingerDirection[i] = wanted[i] / size;
        Aim(unreal, poseable, boneHand_, fingerDirection);
    }
    if (tuning_.roll != 0 && boneHand_) {
        // the hand turned about its length, so that its palm lies flat on the log and the thumb is not in it
        Transform now;
        if (boneAt(boneHand_, &now)) {
            const float half = tuning_.roll * 3.14159265f / 360.0f, sine = std::sin(half);
            const float turn[4] = {fingerDirection[0] * sine, fingerDirection[1] * sine, fingerDirection[2] * sine, std::cos(half)};
            float result[4];
            Multiply(turn, &now.qx, result);
            now.qx = result[0], now.qy = result[1], now.qz = result[2], now.qw = result[3];
            Call set(setBone_);
            set.Set("BoneName", boneHand_).Set("InTransform", now).Set("BoneSpace", uint8_t{1});
            unreal.Invoke(poseable, set);
        }
    }
}

// The arm reaches `target` (in the space of the component; from the shoulder when `relativeToShoulder`): the hand goes as
// far as the two bones reach, the elbow towards `pole`; the hand is turned about the forearm by `roll` degrees.
void Avatars::ReachArm(Unreal& unreal, uintptr_t poseable, uint64_t upperBone, uint64_t foreBone, uint64_t handBone, const float* want,
                       const float* pole, float roll, bool relativeToShoulder) {
    const auto boneAt = [&](uint64_t bone, Transform* out) {
        Call get(getBone_);
        get.Set("BoneName", bone).Set("BoneSpace", uint8_t{1});
        if (!unreal.Invoke(poseable, get)) return false;
        *out = get.Get<Transform>("ReturnValue");
        return true;
    };
    Transform shoulder, elbow, hand;
    if (!boneAt(upperBone, &shoulder) || !boneAt(foreBone, &elbow) || !boneAt(handBone, &hand)) return;
    const auto length = [](const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
    const float s[3] = {shoulder.tx, shoulder.ty, shoulder.tz}, e[3] = {elbow.tx, elbow.ty, elbow.tz}, h[3] = {hand.tx, hand.ty, hand.tz};
    float arm[3], fore[3];
    for (int i = 0; i < 3; i++) arm[i] = e[i] - s[i], fore[i] = h[i] - e[i];
    const float upper = length(arm), lower = length(fore);
    if (upper < 1 || lower < 1) return;
    float to[3];
    for (int i = 0; i < 3; i++) to[i] = (relativeToShoulder ? s[i] : 0.0f) + want[i] - s[i];
    const float distance = length(to);
    if (distance < 1) return;
    float direction[3];
    for (int i = 0; i < 3; i++) direction[i] = to[i] / distance;
    const float reach = std::min(std::max(distance, std::fabs(upper - lower) + 0.5f), upper + lower - 0.5f);
    const float back = (upper * upper - lower * lower + reach * reach) / (2 * reach);
    const float bend = std::sqrt(std::max(0.0f, upper * upper - back * back));
    float side[3] = {pole[0], pole[1], pole[2]};
    const float along = side[0] * direction[0] + side[1] * direction[1] + side[2] * direction[2];
    for (int i = 0; i < 3; i++) side[i] -= direction[i] * along;
    const float sideLength = length(side);
    if (sideLength < 0.01f) return;
    float newElbow[3], reached[3], bone[3];
    for (int i = 0; i < 3; i++) {
        newElbow[i] = s[i] + direction[i] * back + side[i] / sideLength * bend;
        reached[i] = s[i] + direction[i] * reach;
    }
    for (int i = 0; i < 3; i++) bone[i] = newElbow[i] - s[i];
    float upperDirection[3] = {bone[0] / upper, bone[1] / upper, bone[2] / upper};
    for (int i = 0; i < 3; i++) bone[i] = reached[i] - newElbow[i];
    const float lowerLength = length(bone);
    if (lowerLength < 1) return;
    float lowerDirection[3] = {bone[0] / lowerLength, bone[1] / lowerLength, bone[2] / lowerLength};
    Aim(unreal, poseable, upperBone, upperDirection);
    Aim(unreal, poseable, foreBone, lowerDirection);
    Aim(unreal, poseable, handBone, lowerDirection);
    if (roll != 0) {
        Transform now;
        if (boneAt(handBone, &now)) {
            const float half = roll * 3.14159265f / 360.0f, sine = std::sin(half);
            const float turn[4] = {lowerDirection[0] * sine, lowerDirection[1] * sine, lowerDirection[2] * sine, std::cos(half)};
            float result[4];
            Multiply(turn, &now.qx, result);
            now.qx = result[0], now.qy = result[1], now.qz = result[2], now.qw = result[3];
            Call set(setBone_);
            set.Set("BoneName", handBone).Set("InTransform", now).Set("BoneSpace", uint8_t{1});
            unreal.Invoke(poseable, set);
        }
    }
}

// Both arms with the bow: the left hand holds it out in front, the right one draws the string back to the face as `draw`
// goes from 0 to 1.
void Avatars::PoseBow(Unreal& unreal, Avatar& avatar, float draw) {
    if (!avatar.poseable.object || !unreal.Alive(avatar.poseable) || !unreal.Alive(avatar.body) || !EnsureBones(unreal)) return;
    Call copy(copyPose_);
    copy.Set("InComponentToCopy", avatar.body.object);
    if (!unreal.Invoke(avatar.poseable.object, copy)) return;
    const uintptr_t poseable = avatar.poseable.object;
    ReachArm(unreal, poseable, boneUpperL_, boneForeL_, boneHandL_, bow_.left, bow_.leftPole, bow_.leftRoll, true);
    float string[3];
    const float t = std::clamp(draw, 0.0f, 1.0f);
    for (int i = 0; i < 3; i++) string[i] = bow_.from[i] + (bow_.right[i] - bow_.from[i]) * t;
    ReachArm(unreal, poseable, boneUpper_, boneFore_, boneHand_, string, bow_.rightPole, bow_.rightRoll, true);
}

std::vector<uintptr_t> Avatars::Followers(Unreal& unreal, const Avatar& avatar) {
    std::vector<uintptr_t> out = ClothesComponents(unreal, avatar.own ? own_.clothes : avatar.clothes);
    if (avatar.own) {
        for (const ObjectRef& one : avatar.ownParts)
            if (unreal.Alive(one)) out.push_back(one.object);
        return out;
    }
    for (size_t i = 1; i < avatar.parts.size(); i++) {
        if (!unreal.Alive(avatar.parts[i])) continue;
        const uintptr_t part = unreal.Member(avatar.parts[i].object, "SkeletalMeshComponent");
        if (part) out.push_back(part);
    }
    return out;
}

// The player's own character: its logs on the body that is its own (and, in first person, hidden from its own eyes by
// the game), and its arm held up to them.
void Avatars::KeepOwnCarry(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    KeepOwnLogs(unreal, objects, log);
    KeepOwnPose(unreal, objects, log);
    KeepNock(unreal, objects, log);
}

// Whether the game draws the local character's body for its owner now (third person): it hides the body's mesh, hair, hat
// and beard in first person with the flag "hidden in game", which IsVisible reads; the torso stays, as the arms of the view.
bool Avatars::OwnBodyShown(Unreal& unreal, uintptr_t pawn) {
    for (int i = 2; i < 5; i++) {
        const uintptr_t part = unreal.Member(pawn, kParts[i]);
        if (!part) continue;
        Call ask(isVisible_);
        if (unreal.Invoke(part, ask) && ask.Get<bool>("ReturnValue")) return true;
    }
    return false;
}

void Avatars::SetOwnView(Unreal& unreal, Avatar& pose, int view) {
    const uintptr_t leader = view ? pose.poseable.object : pose.body.object;
    for (const uintptr_t part : Followers(unreal, pose)) {
        Call set(setMasterPose_);
        set.Set("NewMasterBoneComponent", leader).Set("bForceUpdate", true);
        unreal.Invoke(part, set);
        // A part takes its bounds from what it follows, here the posed copy of the head's mesh: a box round the head, which
        // in the first person view is behind the camera, so the arms were not drawn. Widened, they are.
        if (pose.own) {
            const Function wider = unreal.Describe(unreal.FindFunction(part, "SetBoundsScale"));
            if (wider.object) {
                Call one(wider);
                one.Set("NewBoundsScale", view == 2 ? 12.0f : 1.0f);
                unreal.Invoke(part, one);
            }
        }
    }
    Call show(setVisible_);
    show.Set("bNewVisibility", view == 1).Set("bPropagateToChildren", false);
    unreal.Invoke(pose.poseable.object, show);
}

void Avatars::KeepOwnPose(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    Avatar& pose = own_.pose;
    const uintptr_t mesh = objects.pawn ? unreal.Member(objects.pawn, kParts[0]) : 0;
    const bool bow = own_.bowDraw >= 0;
    const bool sword = !bow && own_.sword;  // in the saddle, in both views
    const bool carrying = own_.count && !own_.logs.empty() && unreal.Alive(own_.mesh) && own_.mesh.object == mesh;
    const bool want = mesh && poseableClass_ && isVisible_.object && (carrying || bow || sword);
    const bool have = pose.poseActor.object && unreal.Alive(pose.poseActor) && unreal.Alive(pose.poseable) && pose.body.object == mesh;
    if (pose.poseActor.object && (!want || !have)) {  // not wanted any more, or the body went
        if (have) BowToHand(unreal, objects.pawn, 0);
        DropPose(unreal, pose);
        pose = Avatar{};
        own_.view = 1;
    }
    if (!bow && !sword) DropDonor(unreal);
    if (mesh && !pose.poseActor.object) KeepLed(unreal, objects, mesh, log);
    if (bow && !want) log("own arms: no bow arms: " + std::string(!mesh ? "no mesh" : !poseableClass_ ? "no poseable class" : "no visibility call"));
    if (!want) return;
    if (!pose.poseActor.object) {
        if (GetTickCount64() < own_.poseTry) return;
        pose.own = true;
        pose.body = unreal.Reference(mesh);
        for (size_t i = 1; i < std::size(kParts); i++)
            if (const uintptr_t part = unreal.Member(objects.pawn, kParts[i])) pose.ownParts.push_back(unreal.Reference(part));
        if (!MakePose(unreal, objects, pose, MoveState{}, log)) {
            log("carrying: the arm of the own character will hang: no poseable body");
            Remove(unreal, pose.poseActor);
            pose = Avatar{};
            own_.poseTry = GetTickCount64() + 5000;
            return;
        }
        own_.view = 1;
        log("own arms: the poseable body is made");
    }
    const bool third = OwnBodyShown(unreal, objects.pawn);
    const int view = third ? 1 : (bow || sword) ? 2 : 0;
    if (view != own_.view) {
        SetOwnView(unreal, pose, view);
        own_.view = view;
        log("own arms: view " + std::to_string(view) + (bow ? " (bow)" : sword ? " (sword)" : ""));
    }
    if (bow && view) {
        if (!PoseFromDonor(unreal, objects, pose, own_.bowDraw, view == 2, false, log)) {  // the arms bent to the bow by hand
            PoseBow(unreal, pose, own_.bowDraw);
            TurnToView(unreal, objects.pawn, pose.poseable.object);
        }
        BowToHand(unreal, objects.pawn, pose.poseable.object);
    } else if (sword && view) {
        if (!PoseFromDonor(unreal, objects, pose, 0, view == 2, true, log)) Pose(unreal, pose, log);  // the rider as it sits
        BowToHand(unreal, objects.pawn, pose.poseable.object, true);
    } else {
        if (view == 1 || (view && carrying)) Pose(unreal, pose, log);
        BowToHand(unreal, objects.pawn, 0);
    }
}

// The own character's parts follow its body's animation. Seen in the game: after getting off a horse with the bow's pose
// on, they were left following nothing, and stood with their arms out (not seen in the first person, where the arms were
// simply gone). Looked at twice a second while nothing of ours poses them.
void Avatars::KeepLed(Unreal& unreal, const PlayerObjects& objects, uintptr_t mesh, const Log& log) {
    const uint64_t now = GetTickCount64();
    if (now < ledNext_ || !setMasterPose_.object) return;
    ledNext_ = now + 500;
    for (size_t i = 1; i < std::size(kParts); i++) {
        const uintptr_t part = unreal.Member(objects.pawn, kParts[i]);
        if (!part) continue;
        const int32_t at = unreal.PropertyOffset(part, "MasterPoseComponent");
        int32_t leader[2]{};  // a weak pointer: the object's index and its serial number
        if (at <= 0 || !unreal.Read(part + static_cast<uintptr_t>(at), leader, sizeof(leader)) || leader[1] != 0) continue;
        Call set(setMasterPose_);
        set.Set("NewMasterBoneComponent", mesh).Set("bForceUpdate", true);
        unreal.Invoke(part, set);
        if (!ledSaid_) log(std::string("own arms: the part ") + kParts[i] + " followed nothing: it follows the body again");
        ledSaid_ = true;
    }
}

// The donor has no character behind it, so its animation blueprint and the layers know nothing of one: left so, it plays
// the third person with empty hands. It is told what the blueprint of a character on foot has with that weapon out
// (read in the running game: the view mode, what is in the hand, the aim offset).
void Avatars::TellDonor(Unreal& unreal, uintptr_t pawn, uintptr_t donor, uintptr_t anim, bool first, bool sword) {
    const uintptr_t mesh = unreal.Member(pawn, kParts[0]);
    const uintptr_t own = mesh ? unreal.Member(mesh, "AnimScriptInstance") : 0;
    const uintptr_t offset = own ? unreal.Member(own, "FullBodyAimOffset") : 0;
    const auto ofCharacter = [&](const char* name, uint8_t otherwise) {
        const int32_t at = own ? unreal.PropertyOffset(own, name) : -1;
        uint8_t value = 0;
        return at > 0 && unreal.Read(own + static_cast<uintptr_t>(at), &value, 1) && value ? value : otherwise;
    };
    // the game's tool types and the hand it holds them in: a bow 4 in the left (1), a one-handed sword 32 in the right (0)
    const uint8_t view = first ? 1 : 0, tool = sword ? ofCharacter("ToolType", 32) : 4, hand = sword ? 0 : 1;
    const auto write = [&](uintptr_t instance, const char* name, const void* value, size_t size) {
        const int32_t at = unreal.PropertyOffset(instance, name);
        if (at > 0) unreal.Write(instance + static_cast<uintptr_t>(at), value, size);
    };
    const auto tell = [&](uintptr_t instance) {
        const float clavicle = sword ? 0.0f : -11.35f;
        // the additive layer over the pose leans the trunk back with the bow; the torch's blend is full
        const float additive = sword ? 1.0f : 0.0f, whole = 1;
        write(instance, "ALS_ViewMode", &view, 1);
        write(instance, "ViewMode", &view, 1);
        write(instance, "ToolType", &tool, 1);
        write(instance, "HolsterHand", &hand, 1);
        write(instance, "ClavicleRotationMultiplier", &clavicle, sizeof(clavicle));
        write(instance, "AdditiveBlend", &additive, sizeof(additive));
        write(instance, "TorchBlendWeight", &whole, sizeof(whole));
        if (offset) write(instance, "FullBodyAimOffset", &offset, sizeof(offset)), write(instance, "MontageAimOffset", &offset, sizeof(offset));
        unreal.SetBool(instance, "IsHoldingBow", !sword);
        unreal.SetBool(instance, "HeldItem", true);
        if (sword) unreal.SetBool(instance, "isBlocking", own_.fenceBlock);
    };
    tell(anim);
    const int32_t at = unreal.PropertyOffset(donor, "LinkedInstances");
    uintptr_t data = 0;
    int32_t count = 0;
    if (at <= 0 || !unreal.Read(donor + at, &data, sizeof(data)) || !unreal.Read(donor + at + sizeof(data), &count, sizeof(count))) return;
    for (int32_t i = 0; i < std::clamp(count, 0, 64); i++)
        if (const uintptr_t instance = unreal.Pointer(data + i * sizeof(uintptr_t))) {
            const std::string layer = unreal.ClassName(instance);  // those of a torch and of picking things up stay as they are
            if (layer != "Player_HoldingTorch_AnimBP_C" && layer != "Player_Picking_AnimBP_C") tell(instance);
        }
}

// The sword in the saddle: the game has no blows of a rider, and its one-handed ones on foot do not cut down across. So
// the arm is led by hand: the grip goes a way given from the eyes (cm forward, right and up of where the view looks), the
// blade turned as given, the elbow bent towards `pole`. A blow from a side starts high on that side and ends low on the
// other. The numbers were set looking at it in the game, twice: what looks right from the rider's own eyes (where the
// arm has to stay in the picture) is a stretched arm seen from outside, so there are the ways of both views.
namespace {
struct BladeKey {
    float hand[3], blade[3];
};
struct BladePath {
    BladeKey wind, mid, end;
    float edge[3], pole[3];  // which way the edge leads, and where the elbow points
};
constexpr BladePath kBladePaths[kBlows] = {
    // from the right: held up at the right side, out at full reach, down across to the left
    {{{48, 30, -20}, {0.12f, 0.35f, 0.93f}}, {{54, 16, -18}, {0.65f, -0.50f, 0.57f}}, {{46, -10, -13}, {0.55f, -0.71f, -0.44f}},
     {0, -0.71f, -0.71f}, {-0.2f, 1.0f, -0.5f}},
    // from the left, the sword hand across the body: held up at the left, out, down across to the right
    {{{50, -10, -24}, {0.15f, -0.55f, 0.82f}}, {{54, -2, -18}, {0.65f, 0.45f, 0.61f}}, {{46, 28, -13}, {0.55f, 0.71f, -0.44f}},
     {0, 0.71f, -0.71f}, {0.2f, 0.6f, -0.8f}},
    // from above (not struck from a horse)
    {{{24, 22, 8}, {-0.60f, 0.05f, 0.80f}}, {{52, 16, -10}, {0.75f, 0.0f, 0.66f}}, {{46, 14, -30}, {0.70f, -0.1f, -0.70f}},
     {0, 0, -1}, {-0.2f, 1.0f, -0.4f}},
    // the thrust
    {{{30, 22, -18}, {0.98f, 0.0f, 0.18f}}, {{48, 18, -16}, {1.0f, 0.0f, 0.06f}}, {{68, 10, -15}, {1.0f, -0.05f, 0.0f}},
     {0, 0, -1}, {-0.4f, 1.0f, -0.5f}},
};
// seen from outside: the wind-up beside the head, the blow out at reach and down past the other side of the horse's neck
constexpr BladePath kBladePathsOutside[kBlows] = {
    {{{8, 38, 0}, {-0.35f, 0.35f, 0.87f}}, {{46, 28, -24}, {0.70f, 0.70f, 0.12f}}, {{36, -12, -42}, {0.40f, -0.70f, -0.59f}},
     {0, -0.71f, -0.71f}, {-0.2f, 1.0f, -0.5f}},
    {{{22, -20, -8}, {-0.35f, -0.50f, 0.79f}}, {{48, 2, -24}, {0.70f, -0.70f, 0.12f}}, {{36, 38, -44}, {0.40f, 0.70f, -0.59f}},
     {0, 0.71f, -0.71f}, {0.2f, 0.6f, -0.8f}},
    {{{24, 22, 8}, {-0.60f, 0.05f, 0.80f}}, {{52, 16, -10}, {0.75f, 0.0f, 0.66f}}, {{46, 14, -30}, {0.70f, -0.1f, -0.70f}},
     {0, 0, -1}, {-0.2f, 1.0f, -0.4f}},
    {{{-2, 28, -30}, {0.99f, 0.0f, 0.10f}}, {{32, 22, -28}, {1.0f, 0.0f, 0.04f}}, {{62, 14, -24}, {1.0f, -0.05f, 0.0f}},
     {0, 0, -1}, {-0.6f, 1.0f, -0.4f}},
};
// the sword only carried: from the eyes low ahead, clear of the view; seen from outside down by the rider's side
constexpr BladeKey kBladeCarry = {{40, 26, -28}, {0.96f, 0.16f, -0.23f}};
constexpr float kCarryEdge[3] = {0.23f, 0.0f, 0.97f}, kCarryPole[3] = {-0.4f, 1.0f, -0.5f};
constexpr BladeKey kBladeCarryOutside = {{12, 30, -56}, {0.78f, 0.22f, -0.58f}};
constexpr float kCarryEdgeOutside[3] = {0.58f, 0.0f, 0.81f}, kCarryPoleOutside[3] = {-1.0f, 0.6f, -0.2f};
// the sword held against a blow of each direction
constexpr BladeKey kBladeGuards[kBlows] = {
    {{40, 28, -16}, {0.25f, -0.15f, 0.96f}},
    {{40, -10, -16}, {0.25f, 0.15f, 0.96f}},
    {{42, 26, -2}, {0.15f, -0.95f, 0.27f}},
    {{42, 24, -12}, {0.15f, -0.95f, 0.27f}},
};
// The trunk goes with a blow from a side: round and over to that side with the wind-up, through to the other with the
// blow, as a rider throws the body into it. Degrees towards the side the blow comes from: the shoulders' turn and the
// lean; false when the stroke is none such.
bool TrunkWithBlow(int dir, float phase, bool block, float* round, float* lean) {
    if (block || (dir != static_cast<int>(Blow::Right) && dir != static_cast<int>(Blow::Left))) return false;
    const float p = std::clamp(phase, 0.0f, 3.0f), side = dir == static_cast<int>(Blow::Right) ? 1.0f : -1.0f;
    *round = side * (p < 1 ? 40 * p : p < 2 ? 40 - 75 * (p - 1) : -35 * (3 - p));
    *lean = side * (p < 1 ? 10 * p : p < 2 ? 10 - 24 * (p - 1) : -14 * (3 - p));
    return true;
}
}  // namespace

void Avatars::LeadBlade(Unreal& unreal, uintptr_t body, uintptr_t root, uint64_t socket, const Stroke& stroke, Blade& sword,
                        uintptr_t poseable, const float* eyes, const float* turn, const Log& log) {
    const int which = stroke.dir;
    if (which >= kBlows) return;
    const float p = std::clamp(stroke.phase, 0.0f, 3.0f);
    const auto ease = [](float t) { return t * t * (3 - 2 * t); };
    if (!body || !root || !socket) return;

    // the item's mesh: the root itself, or what hangs on it (the game's weapons have a bare root)
    const auto childrenOf = [&](uintptr_t component) {
        std::vector<uintptr_t> children;
        const int32_t at = unreal.PropertyOffset(component, "AttachChildren");
        uintptr_t data = 0;
        int32_t count = 0;
        if (at > 0 && unreal.Read(component + at, &data, sizeof(data)) && unreal.Read(component + at + sizeof(data), &count, sizeof(count)))
            for (int32_t i = 0; i < std::clamp(count, 0, 16); i++)
                if (const uintptr_t child = unreal.Pointer(data + i * sizeof(uintptr_t))) children.push_back(child);
        return children;
    };
    // the blade's axes in the item: its longest side from the grip, and the next one across
    if (!unreal.Alive(sword.of) || sword.of.object != root || (sword.mesh.object && !unreal.Alive(sword.mesh))) {
        sword.of = unreal.Reference(root);
        sword.mesh = ObjectRef{};
        struct Point {
            float x, y, z;
        };
        const float along[3] = {0, 0, 1}, across[3] = {1, 0, 0};
        std::copy(along, along + 3, sword.along);
        std::copy(across, across + 3, sword.across);
        std::vector<uintptr_t> parts{root};
        for (size_t i = 0; i < parts.size() && i < 16; i++)
            for (const uintptr_t child : childrenOf(parts[i])) parts.push_back(child);
        for (const uintptr_t part : parts) {
            const Function bounds = unreal.Describe(unreal.FindFunction(part, "GetLocalBounds"));
            Call measure(bounds);
            if (!bounds.object || !unreal.Invoke(part, measure)) continue;
            const Point low = measure.Get<Point>("Min"), high = measure.Get<Point>("Max");
            const float size[3] = {high.x - low.x, high.y - low.y, high.z - low.z};
            const float middle[3] = {high.x + low.x, high.y + low.y, high.z + low.z};
            const int longest = static_cast<int>(std::max_element(size, size + 3) - size);
            if (size[longest] < 20) continue;  // nothing as long as a blade
            int next = longest == 0 ? 1 : 0;
            for (int i = 0; i < 3; i++)
                if (i != longest && size[i] > size[next]) next = i;
            for (int i = 0; i < 3; i++)
                sword.along[i] = i == longest ? (middle[i] < 0 ? -1.0f : 1.0f) : 0.0f, sword.across[i] = i == next ? 1.0f : 0.0f;
            sword.mesh = unreal.Reference(part);
            log("sword arm: the blade lies along " + std::to_string(longest) + " of " + unreal.ClassName(part) + " (" +
                std::to_string(size[0]) + " x " + std::to_string(size[1]) + " x " + std::to_string(size[2]) + ", middle " +
                std::to_string(middle[longest] / 2) + ")");
            break;
        }
        if (!sword.mesh.object) {
            std::string classes;
            for (const uintptr_t part : parts) classes += " " + unreal.ClassName(part);
            log("sword arm: the blade is not measured, of" + classes);
        }
    }

    // where the grip goes and how the blade is turned, from the eyes
    const BladeKey& carry = stroke.outside ? kBladeCarryOutside : kBladeCarry;
    BladeKey key = carry;
    const float *edge = stroke.outside ? kCarryEdgeOutside : kCarryEdge, *pole = stroke.outside ? kCarryPoleOutside : kCarryPole;
    static constexpr float kGuardEdge[3] = {1, 0, 0}, kGuardPole[3] = {-0.3f, 1.0f, -0.7f};
    const auto between = [](const BladeKey& a, const BladeKey& b, float t) {
        BladeKey out{};
        for (int i = 0; i < 3; i++)
            out.hand[i] = a.hand[i] + (b.hand[i] - a.hand[i]) * t, out.blade[i] = a.blade[i] + (b.blade[i] - a.blade[i]) * t;
        return out;
    };
    if (which < 0) {
        // only carried
    } else if (stroke.block) {
        key = kBladeGuards[which];
        edge = kGuardEdge, pole = kGuardPole;
    } else {
        const BladePath& path = (stroke.outside ? kBladePathsOutside : kBladePaths)[which];
        edge = path.edge, pole = path.pole;
        if (p <= 1) {
            key = between(carry, path.wind, ease(p));
        } else if (p >= 2) {
            key = between(path.end, carry, ease(p - 2));
        } else {
            // a curve through the three: it passes the middle one half way, fastest there
            const float t = ease(p - 1);
            const auto curve = [t](float a, float m, float b) {
                const float pull = 2 * m - (a + b) / 2;
                return (1 - t) * (1 - t) * a + 2 * (1 - t) * t * pull + t * t * b;
            };
            for (int i = 0; i < 3; i++)
                key.hand[i] = curve(path.wind.hand[i], path.mid.hand[i], path.end.hand[i]),
                key.blade[i] = curve(path.wind.blade[i], path.mid.blade[i], path.end.blade[i]);
        }
    }
    // forward, right, up of the view, as the drawn body has them: its mesh looks along +y and its right is -x
    const auto inBody = [turn](const float* view, float* out) {
        const float mesh[3] = {-view[1], view[0], view[2]};
        Rotate(turn, mesh, out);
    };
    float hand[3], blade[3], lead[3], elbow[3];
    inBody(key.hand, hand);
    inBody(key.blade, blade);
    inBody(edge, lead);
    inBody(pole, elbow);

    const auto boneAt = [&](uint64_t bone, Transform* out) {
        Call get(getBone_);
        get.Set("BoneName", bone).Set("BoneSpace", uint8_t{1});
        if (!unreal.Invoke(poseable, get)) return false;
        *out = get.Get<Transform>("ReturnValue");
        return true;
    };
    // How the item sits to the hand's bone: the socket the game holds it by, seen from that bone. Asked of the animated
    // body, both the same way: the posed one is read a frame late, and a turn taken from it fed on itself.
    const auto socketOf = [&](uint64_t name, Transform* out) {
        Call get(socketAt_);
        get.Set("InSocketName", name).Set("TransformSpace", uint8_t{2});  // in the component's space
        if (!body || !unreal.Invoke(body, get)) return false;
        *out = get.Get<Transform>("ReturnValue");
        return true;
    };
    Transform palm, grip;
    if (!socketOf(boneHand_, &palm) || !socketOf(socket, &grip)) return;
    const float unhand[4] = {-palm.qx, -palm.qy, -palm.qz, palm.qw};
    float sits[4];
    Multiply(unhand, &grip.qx, sits);
    if (sits[0] * sits[0] + sits[1] * sits[1] + sits[2] * sits[2] + sits[3] * sits[3] < 0.5f) return;  // no pose yet
    // ... and the turns from the item's root down to the mesh the blade was measured on
    std::vector<uintptr_t> chain;
    for (uintptr_t part = sword.mesh.object; part && part != root && chain.size() < 4; part = unreal.Member(part, "AttachParent"))
        chain.push_back(part);
    chain.push_back(root);
    for (auto part = chain.rbegin(); part != chain.rend(); ++part) {
        const int32_t at = unreal.PropertyOffset(*part, "RelativeRotation");
        struct Rotator {
            float pitch, yaw, roll;
        } relative{};
        if (at <= 0 || !unreal.Read(*part + static_cast<uintptr_t>(at), &relative, sizeof(relative))) continue;
        float turned[4], down[4];
        QuaternionOf(relative.pitch, relative.yaw, relative.roll, turned);
        Multiply(sits, turned, down);
        std::copy(down, down + 4, sits);
    }

    float want[3];
    for (int i = 0; i < 3; i++) want[i] = eyes[i] + hand[i];
    ReachArm(unreal, poseable, boneUpper_, boneFore_, boneHand_, want, elbow, 0, false);

    // the turn of the item that lays its long side along the blade and the one across it where the edge leads
    const auto unit = [](float* v) {
        const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (length < 0.001f) return false;
        v[0] /= length, v[1] /= length, v[2] /= length;
        return true;
    };
    const auto cross = [](const float* a, const float* b, float* out) {
        out[0] = a[1] * b[2] - a[2] * b[1], out[1] = a[2] * b[0] - a[0] * b[2], out[2] = a[0] * b[1] - a[1] * b[0];
    };
    float third[3], itemThird[3];
    if (!unit(blade)) return;
    const float along = lead[0] * blade[0] + lead[1] * blade[1] + lead[2] * blade[2];
    for (int i = 0; i < 3; i++) lead[i] -= blade[i] * along;
    if (!unit(lead)) return;
    cross(blade, lead, third);
    cross(sword.along, sword.across, itemThird);
    float m[3][3];
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 3; k++) m[r][k] = blade[r] * sword.along[k] + lead[r] * sword.across[k] + third[r] * itemThird[k];
    float item[4];  // the matrix as a quaternion, from its largest part
    const float trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0) {
        const float s = std::sqrt(trace + 1) * 2;
        item[0] = (m[2][1] - m[1][2]) / s, item[1] = (m[0][2] - m[2][0]) / s, item[2] = (m[1][0] - m[0][1]) / s, item[3] = s / 4;
    } else {
        const int i = m[0][0] > m[1][1] && m[0][0] > m[2][2] ? 0 : m[1][1] > m[2][2] ? 1 : 2, j = (i + 1) % 3, k = (i + 2) % 3;
        const float s = std::sqrt(std::max(0.0f, 1 + m[i][i] - m[j][j] - m[k][k])) * 2;
        if (s < 0.001f) return;
        item[i] = s / 4, item[j] = (m[j][i] + m[i][j]) / s, item[k] = (m[k][i] + m[i][k]) / s, item[3] = (m[k][j] - m[j][k]) / s;
    }
    const float unsit[4] = {-sits[0], -sits[1], -sits[2], sits[3]};
    float aimed[4];
    Multiply(item, unsit, aimed);
    Transform now;
    if (!boneAt(boneHand_, &now)) return;
    now.qx = aimed[0], now.qy = aimed[1], now.qz = aimed[2], now.qw = aimed[3];
    Call set(setBone_);
    set.Set("BoneName", boneHand_).Set("InTransform", now).Set("BoneSpace", uint8_t{1});
    unreal.Invoke(poseable, set);
}

void Avatars::DropDonor(Unreal& unreal) {
    if (own_.donorActor.object) Remove(unreal, own_.donorActor);
    own_.donor = own_.donorActor = ObjectRef{};
}

bool Avatars::PoseFromDonor(Unreal& unreal, const PlayerObjects& objects, Avatar& pose, float draw, bool eyes, bool sword,
                             const Log& log) {
    constexpr uint8_t kComponentSpace = 1, kSocketComponentSpace = 2;  // EBoneSpaces, ERelativeTransformSpace
    constexpr float kFullDraw = 5000;  // the draw's strength at its full, as the game's animation blueprints count it
    const uintptr_t pawn = objects.pawn, body = pose.body.object;
    const uintptr_t held = unreal.Member(pawn, "HeldItem");
    if (!held || !setAnimClass_.object || !linkLayers_.object || !socketAt_.object || !EnsureBones(unreal)) return false;
    if (own_.donor.object && !unreal.Alive(own_.donor)) own_.donor = ObjectRef{};
    if (own_.donor.object && own_.donorSword != sword) DropDonor(unreal);
    const auto call = [&](uintptr_t object, const char* name, const std::function<void(Call&)>& set) {
        const Function function = unreal.Describe(unreal.FindFunction(object, name));
        if (!function.object) return false;
        Call one(function);
        if (set) set(one);
        return unreal.Invoke(object, one);
    };
    // the class of the layer of this name as the game has linked it to the component
    const auto linked = [&](uintptr_t component, const char* name) -> uintptr_t {
        const int32_t at = unreal.PropertyOffset(component, "LinkedInstances");
        uintptr_t data = 0;
        int32_t count = 0;
        if (at <= 0 || !unreal.Read(component + at, &data, sizeof(data)) || !unreal.Read(component + at + sizeof(data), &count, sizeof(count)))
            return 0;
        for (int32_t i = 0; i < std::clamp(count, 0, 64); i++) {
            const uintptr_t instance = unreal.Pointer(data + i * sizeof(uintptr_t));
            if (instance && unreal.ClassName(instance) == name) return unreal.Pointer(instance + 0x10);  // its class
        }
        return 0;
    };
    // the layer of the weapon in the hand: of those linked to the character, the one that is not always there
    const auto weapon = [&](uintptr_t component) -> uintptr_t {
        const int32_t at = unreal.PropertyOffset(component, "LinkedInstances");
        uintptr_t data = 0;
        int32_t count = 0;
        if (at <= 0 || !unreal.Read(component + at, &data, sizeof(data)) || !unreal.Read(component + at + sizeof(data), &count, sizeof(count)))
            return 0;
        for (int32_t i = 0; i < std::clamp(count, 0, 64); i++) {
            const uintptr_t instance = unreal.Pointer(data + i * sizeof(uintptr_t));
            if (!instance) continue;
            const std::string name = unreal.ClassName(instance);
            bool always = false;
            for (const char* one : {"Player_Rider_AnimBP_C", "Player_Headbobbing_AnimBP_C", "Player_HoldingTorch_AnimBP_C",
                                    "Player_Picking_AnimBP_C", "Player_FistAttack_AnimBP_C", "Player_AimOffset_AnimBP_C"})
                always = always || name == one;
            if (!always) return unreal.Pointer(instance + 0x10);  // its class
        }
        return 0;
    };
    if (!own_.donor.object) {
        const uintptr_t layer = sword ? weapon(body) : linked(body, "Player_Bow_AnimBP_C");
        const uintptr_t mesh = unreal.Member(body, "SkeletalMesh"), animation = unreal.Member(body, "AnimClass");
        if (!layer || !mesh || !animation) return false;
        const Transform identity{0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0};
        DropDonor(unreal);
        const uintptr_t actor = SpawnActor(unreal, objects.world, actorClass_, MoveState{}, log);
        if (!actor) return false;
        own_.donorActor = unreal.Reference(actor);
        Call add(addComponent_);
        add.Set("Class", unreal.Pointer(body + 0x10)).Set("bManualAttachment", false).Set("RelativeTransform", identity)
            .Set("bDeferredFinish", false);
        const uintptr_t donor = unreal.Invoke(actor, add) ? add.Get<uintptr_t>("ReturnValue") : 0;
        if (!donor) {
            DropDonor(unreal);
            return false;
        }
        own_.donor = unreal.Reference(donor);
        Call hide(setVisible_);
        hide.Set("bNewVisibility", false).Set("bPropagateToChildren", false);
        unreal.Invoke(donor, hide);
        if (noCollision_.object) {
            Call none(noCollision_);
            none.Set("NewType", uint8_t{0});
            unreal.Invoke(donor, none);
        }
        if (const int32_t tick = unreal.PropertyOffset(donor, "VisibilityBasedAnimTickOption"); tick >= 0) {
            const uint8_t always = 0;
            unreal.Write(donor + tick, &always, 1);
        }
        Call set(setMesh_);
        set.Set("NewMesh", mesh).Set("bReinitPose", true);
        unreal.Invoke(donor, set);
        Call animate(setAnimClass_);
        animate.Set("NewClass", animation);
        unreal.Invoke(donor, animate);
        Call link(linkLayers_);
        link.Set("InClass", layer);
        unreal.Invoke(donor, link);
        Attach(unreal, actor, body, 0);
        own_.donorSword = sword;
        log(std::string("own arms: the donor body of the ") + (sword ? "sword" : "bow") + " is made");
    }
    const uintptr_t donor = own_.donor.object, poseable = pose.poseable.object;
    const uintptr_t anim = unreal.Member(donor, "AnimScriptInstance");
    if (!anim) return false;
    if (sword) {
        TellDonor(unreal, pawn, donor, anim, eyes, true);
    } else {
        // drawn: the game's aiming pose; only in the hand: the one it walks with
        call(anim, own_.bowAiming ? "StartAiming" : "StopAiming", {});
        unreal.SetBool(anim, "isAiming", own_.bowAiming);
        const float strength = kFullDraw * std::clamp(draw, 0.0f, 1.0f);
        call(anim, "Set Range Strength", [&](Call& c) { c.Set("Strength", strength); });
        if (eyes) TellDonor(unreal, pawn, donor, anim, true, false);
        if (const uintptr_t bowMesh = unreal.Member(held, "SkeletalMesh"))
            if (const uintptr_t bowAnim = unreal.Member(bowMesh, "AnimScriptInstance"))
                call(bowAnim, "SetAnimBowStretch", [&](Call& c) { c.Set("Stretch", strength); });
    }

    Call copy(copyPose_);
    copy.Set("InComponentToCopy", donor);
    if (!unreal.Invoke(poseable, copy)) return false;
    const auto boneAt = [&](uint64_t bone, Transform* out) {
        Call get(getBone_);
        get.Set("BoneName", bone).Set("BoneSpace", kComponentSpace);
        if (!unreal.Invoke(poseable, get)) return false;
        *out = get.Get<Transform>("ReturnValue");
        return true;
    };
    const auto place = [&](uint64_t bone, const Transform& where) {
        Call set(setBone_);
        set.Set("BoneName", bone).Set("InTransform", where).Set("BoneSpace", kComponentSpace);
        unreal.Invoke(poseable, set);
    };
    Transform waist, headAsCopied;
    if (!boneAt(boneWaist_, &waist) || !boneAt(boneEyes_, &headAsCopied)) return false;
    // the hips and legs as the rider sits, each after its parent
    for (const uint64_t bone : boneLegs_) {
        Call get(socketAt_);
        get.Set("InSocketName", bone).Set("TransformSpace", kSocketComponentSpace);
        if (unreal.Invoke(body, get)) place(bone, get.Get<Transform>("ReturnValue"));
    }
    // The upper body stands as the bow's pose has it: upright in the world, as on foot, however the model sits on the horse
    // (it leans with it), and turned to where the view looks.
    const uintptr_t controller = unreal.Member(pawn, "Controller");
    const int32_t at = controller ? unreal.PropertyOffset(controller, "ControlRotation") : -1;
    Rotator view{};
    const Function toWorld = unreal.Describe(unreal.FindFunction(body, "K2_GetComponentToWorld"));
    if (at <= 0 || !toWorld.object || !unreal.Read(controller + static_cast<uintptr_t>(at), &view, sizeof(view))) return true;
    Call placed(toWorld);
    if (!unreal.Invoke(body, placed)) return true;
    const Transform model = placed.Get<Transform>("ReturnValue");
    // which way the body really stands: the drawn model's own turn in the world, which looks along its +y. (The
    // character's turn follows the view while it sits on a horse, and says nothing about the model.)
    const float ahead[3] = {0, 1, 0};
    float looks[3];
    Rotate(&model.qx, ahead, looks);
    const float facing = std::atan2(looks[1], looks[0]) * 57.29578f;
    const float yaw = std::remainder(view.yaw - facing, 360.0f), pitch = std::remainder(view.pitch, 360.0f);
    Transform now;
    if (!std::isfinite(yaw) || !std::isfinite(pitch) || !boneAt(boneWaist_, &now)) return true;
    // The turn follows the view at a pace, and never goes round behind the back: from far to one side to far to the other
    // it swings over the front, instead of jumping.
    const uint64_t moment = GetTickCount64();
    const float step = own_.twisted && moment - own_.twisted < 500 ? std::min(1.0f, static_cast<float>(moment - own_.twisted) * 0.012f) : 1.0f;
    own_.twisted = moment;
    own_.twist += (yaw - own_.twist) * step;
    const float back[4] = {-model.qx, -model.qy, -model.qz, model.qw};
    // a turn of the world, as the component sees it: the mesh looks along its +y, so a pitch of the view is a roll there
    const auto inModel = [&](float lift, float out[4]) {
        float world[4];
        QuaternionOf(0, facing - 90.0f + own_.twist, -lift, world);
        Multiply(back, world, out);
    };
    float turn[4], rotation[4];
    // in the first person the arms hold to the camera at any pitch, as on foot; seen from outside the trunk bends less
    inModel(eyes ? pitch : std::clamp(pitch, -60.0f, 60.0f), turn);
    // Seen from outside, the trunk goes with a blow (TrunkWithBlow).
    float bent[4] = {turn[0], turn[1], turn[2], turn[3]};
    float round = 0, lean = 0;
    if (sword && !eyes && TrunkWithBlow(own_.fenceDir, own_.fencePhase, own_.fenceBlock, &round, &lean)) {
        float world[4];
        // (the mesh looks along its +y, so a lean to its side is a pitch here, as a pitch of the view is a roll)
        QuaternionOf(lean, facing - 90.0f + own_.twist + round, -std::clamp(pitch, -60.0f, 60.0f), world);
        Multiply(back, world, bent);
    }
    Multiply(bent, &waist.qx, rotation);
    now.qx = rotation[0], now.qy = rotation[1], now.qz = rotation[2], now.qw = rotation[3];
    if (eyes) {
        // the camera, seen from the body: the eyes of the donor go to it, the trunk with them round it, as on foot
        constexpr float kEyeRight = 1, kEyeAhead = 10, kEyeAbove = 5;  // cm from the head bone to the eyes, measured on foot
        const uintptr_t manager = unreal.Member(controller, "PlayerCameraManager");
        const Function camera = unreal.Describe(unreal.FindFunction(manager, "GetCameraLocation"));
        if (!camera.object) return true;
        Call where(camera);
        if (!unreal.Invoke(manager, where)) return true;
        struct Point {
            float x, y, z;
        };
        const Point seen = where.Get<Point>("ReturnValue");
        const float away[3] = {seen.x - model.tx, seen.y - model.ty, seen.z - model.tz};
        float local[3];
        Rotate(back, away, local);
        const float fromEyes[3] = {waist.tx - (headAsCopied.tx - kEyeRight),  // the mesh's right is its -x
                                   waist.ty - (headAsCopied.ty + kEyeAhead), waist.tz - (headAsCopied.tz + kEyeAbove)};
        float tilted[4], offset[3];
        inModel(pitch, tilted);  // the body goes round the eyes with the view
        Rotate(tilted, fromEyes, offset);
        now.tx = local[0] + offset[0], now.ty = local[1] + offset[1], now.tz = local[2] + offset[2];
    }
    place(boneWaist_, now);
    if (sword) {
        // where the eyes are now the trunk is placed: what the blade's way is measured from
        const float toEyes[3] = {headAsCopied.tx - 1 - waist.tx, headAsCopied.ty + 10 - waist.ty, headAsCopied.tz + 5 - waist.tz};
        float turned[3];
        Rotate(turn, toEyes, turned);
        const float eyesAt[3] = {now.tx + turned[0], now.ty + turned[1], now.tz + turned[2]};
        const uintptr_t root = unreal.Member(held, "RootComponent");
        LeadBlade(unreal, body, root, gripSocket_, {own_.fenceDir, own_.fencePhase, own_.fenceBlock, !eyes}, own_.blade, poseable,
                  eyesAt, turn, log);
    }
    return true;
}

// The arms of the first person view follow the view. The body they are posed on sits on the horse and faces the way the horse
// does, so without this the arms stayed there when the rider looked aside, and filled the view. Everything above the pelvis is
// turned about the head (where the eyes are) by the view's yaw from the body and by its pitch.
void Avatars::TurnToView(Unreal& unreal, uintptr_t pawn, uintptr_t poseable) {
    const uintptr_t controller = unreal.Member(pawn, "Controller");
    const int32_t at = controller ? unreal.PropertyOffset(controller, "ControlRotation") : -1;
    Rotator view{}, body{};
    if (at <= 0 || !unreal.Read(controller + static_cast<uintptr_t>(at), &view, sizeof(view))) return;
    const Function ask = unreal.Describe(unreal.FindFunction(pawn, "K2_GetActorRotation"));
    if (!ask.object) return;
    Call get(ask);
    if (!unreal.Invoke(pawn, get)) return;
    body = get.Get<Rotator>("ReturnValue");
    const float yaw = std::remainder(view.yaw - body.yaw, 360.0f), pitch = std::remainder(view.pitch, 360.0f);
    if (!std::isfinite(yaw) || !std::isfinite(pitch)) return;
    const auto boneAt = [&](uint64_t bone, Transform* out) {
        Call one(getBone_);
        one.Set("BoneName", bone).Set("BoneSpace", uint8_t{1});
        if (!unreal.Invoke(poseable, one)) return false;
        *out = one.Get<Transform>("ReturnValue");
        return true;
    };
    Transform eyes, pelvis;
    if (!boneAt(boneEyes_, &eyes) || !boneAt(bonePelvis_, &pelvis)) return;
    float turn[4], from[3] = {pelvis.tx - eyes.tx, pelvis.ty - eyes.ty, pelvis.tz - eyes.tz}, to[3], rotation[4];
    QuaternionOf(0, yaw, -pitch, turn);  // the mesh looks along its +y: there a pitch of the view is a roll
    Rotate(turn, from, to);
    Multiply(turn, &pelvis.qx, rotation);
    pelvis.tx = eyes.tx + to[0], pelvis.ty = eyes.ty + to[1], pelvis.tz = eyes.tz + to[2];
    pelvis.qx = rotation[0], pelvis.qy = rotation[1], pelvis.qz = rotation[2], pelvis.qw = rotation[3];
    Call set(setBone_);
    set.Set("BoneName", bonePelvis_).Set("InTransform", pelvis).Set("BoneSpace", uint8_t{1});
    unreal.Invoke(poseable, set);
}

bool Avatars::EnsureBones(Unreal& unreal) {
    if (boneUpperL_) return true;
    std::string why;
    if (!data_.Prepare(unreal, &why)) return false;
    boneUpperL_ = data_.MakeName(unreal, "upperarm_l");
    boneForeL_ = data_.MakeName(unreal, "lowerarm_l1");
    boneHandL_ = data_.MakeName(unreal, "hand_l");
    socketLeft_ = data_.MakeName(unreal, "Socket_LeftHand");
    bonePelvis_ = data_.MakeName(unreal, "pelvis");
    boneEyes_ = data_.MakeName(unreal, "head");
    boneWaist_ = data_.MakeName(unreal, "spine_01");
    const char* legs[] = {"pelvis", "thigh_l", "calf_l", "foot_l", "thigh_r", "calf_r", "foot_r"};
    for (size_t i = 0; i < std::size(legs); i++) boneLegs_[i] = data_.MakeName(unreal, legs[i]);
    if (!boneSpine_) {
        boneSpine_ = data_.MakeName(unreal, "spine_03");
        boneUpper_ = data_.MakeName(unreal, "upperarm_r");
        boneFore_ = data_.MakeName(unreal, "lowerarm_r1");
        boneHand_ = data_.MakeName(unreal, "hand_r");
    }
    return boneUpperL_ && boneSpine_;
}

// The held bow goes to the left hand of the poseable body while its arms are drawn (`poseable` set), and back to the
// animated body's hand after (0). The game keeps it on the left hand's socket of the animated body.
void Avatars::BowToHand(Unreal& unreal, uintptr_t pawn, uintptr_t poseable, bool sword) {
    const uintptr_t held = pawn ? unreal.Member(pawn, "HeldItem") : 0;
    const uintptr_t root = held ? unreal.Member(held, "RootComponent") : 0;
    if (!root || !EnsureBones(unreal)) return;
    const uintptr_t parent = unreal.Member(root, "AttachParent");
    const uintptr_t mesh = unreal.Member(pawn, kParts[0]);
    const uintptr_t wanted = poseable ? poseable : mesh;
    // the socket the game holds it by, read while it is on the animated body
    if (parent == mesh) {
        const int32_t at = unreal.PropertyOffset(root, "AttachSocketName");
        uint64_t name = 0;
        if (at > 0 && unreal.Read(root + static_cast<uintptr_t>(at), &name, sizeof(name))) gripSocket_ = name;
    }
    if (!wanted || parent == wanted) return;
    if (!poseable && unreal.ObjectName(parent).find("Poseable") == std::string::npos && unreal.ClassName(parent) != "PoseableMeshComponent") return;
    // back to the hand the game holds it in; on the drawn body the bow goes to the left one, where the pose has it
    Attach(unreal, held, wanted, (sword || !poseable) && gripSocket_ ? gripSocket_ : socketLeft_);
}

void Avatars::KeepOwnLogs(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const uintptr_t mesh = objects.pawn ? unreal.Member(objects.pawn, kParts[0]) : 0;
#ifdef MDMP_RESEARCH
    RunModelOrders(unreal, objects, log);
    ResearchCombatTick(unreal, log);
    if (probe_) {
        probe_ = false;
        ProbeOwn(unreal, objects, log);
    }
#endif
    bool there = !own_.logs.empty() && own_.mesh.object == mesh && unreal.Alive(own_.mesh);
    for (const ObjectRef& one : own_.logs) there = there && unreal.Alive(one);
    if (!own_.dirty && own_.tuned == tuningRevision_ && (own_.count ? there || GetTickCount64() < own_.nextTry : own_.logs.empty())) return;
    own_.dirty = false;
    own_.tuned = tuningRevision_;
    for (ObjectRef& one : own_.logs) Remove(unreal, one);
    own_.logs.clear();
    own_.mesh = mesh ? unreal.Reference(mesh) : ObjectRef{};
    if (!own_.count || !mesh) return;
    own_.logs = PutLogs(unreal, objects, own_.item, own_.count, mesh, MoveState{}, log);
    if (own_.logs.empty()) own_.nextTry = GetTickCount64() + 3000;  // not again at once: the game may lack the model
}

void Avatars::Update(Unreal& unreal, const PlayerObjects& objects, const std::map<uint16_t, Remote>& wanted, const Log& log) {
    if (!unreal.Alive(world_) || world_.object != objects.world) {
        Forget();
        world_ = unreal.Reference(objects.world);
    }
    if (!unreal.CallsEnabled()) return;
    KeepOwnCarry(unreal, objects, log);
    KeepOwnClothes(unreal, objects, log);
    KeepOwnOutfit(unreal, objects, log);
    for (auto it = avatars_.begin(); it != avatars_.end();) {
        const auto still = wanted.find(it->first);
        // another body means another avatar: it is built again
        if (still != wanted.end() && still->second.look.SameBody(it->second.look)) {
            ++it;
            continue;
        }
        Destroy(unreal, it->second);
        log("removed the avatar of player " + std::to_string(it->first));
        it = avatars_.erase(it);
    }
    for (const auto& [id, remote] : wanted) {
        if (!unreal.CallsEnabled()) break;
        const auto found = avatars_.find(id);
        if (found == avatars_.end()) {
            if (failed_.count(id)) continue;
            Avatar avatar;
            log("spawning an avatar for player " + std::to_string(id));
            const bool spawned = Spawn(unreal, objects, remote, &avatar, log);
            if (spawned && avatar.creature) {
                AnimateCreature(unreal, avatar, remote.state, remote.look.dead);
                avatars_.emplace(id, std::move(avatar));
            } else if (spawned) {
                Animate(unreal, avatar, remote.state, log);
                if (!remote.look.held.empty()) Hold(unreal, objects, avatar, remote, log);
                if (remote.look.carriedCount) Carry(unreal, objects, avatar, remote, log);
                if (!remote.look.activity.empty()) Act(unreal, objects, avatar, remote.look.activity, log);
                Dress(unreal, objects, avatar.clothes, remote.look.worn, avatar.body.object,
                      unreal.Alive(avatar.poseable) ? avatar.poseable.object : avatar.body.object, log);
                MakePusher(unreal, objects, avatar, remote.state, log);
                avatars_.emplace(id, std::move(avatar));
            } else {
                failed_.insert(id);
                if (unreal.CallsEnabled()) Destroy(unreal, avatar);
            }
        } else if (!Move(unreal, found->second, Seated(remote.state, remote.look.mount))) {
            log("lost the avatar of player " + std::to_string(id));
            if (unreal.CallsEnabled()) Destroy(unreal, found->second);
            avatars_.erase(found);
            failed_.insert(id);
        } else if (found->second.creature) {
            AnimateCreature(unreal, found->second, remote.state, remote.look.dead);
        } else {
            Push(unreal, found->second, Seated(remote.state, remote.look.mount));
            if (found->second.held != remote.look.held) {
                Hold(unreal, objects, found->second, remote, log);
                found->second.activity.clear();  // played again below: a swing is the held tool's
            }
            Avatar& shown = found->second;
            if (shown.carried != remote.look.carried || shown.carriedCount != remote.look.carriedCount ||
                (shown.carriedCount && shown.tuned != tuningRevision_))
                Carry(unreal, objects, shown, remote, log);
            if (shown.activity != remote.look.activity) {
                Act(unreal, objects, shown, remote.look.activity, log);
            } else if (shown.activityLoops) {
                // a looping one is done standing: while the character goes somewhere it walks, and the activity waits
                // for it to stand again (as after something else, a swing, broke it off)
                const bool moving = std::hypot(remote.state.vx, remote.state.vy) > 50;
                if (moving && (shown.actingUntil == UINT64_MAX || shown.activityIntro)) {
                    shown.actingUntil = 0;
                    shown.activityIntro = false;
                    shown.gait = Gait::Count;
                } else if (!moving && GetTickCount64() >= shown.actingUntil) {
                    // after the way in, the rest; after a walk, from the way in again
                    Act(unreal, objects, shown, remote.look.activity, log, shown.activityIntro);
                }
            }
            if (unreal.Alive(shown.body))
                Dress(unreal, objects, shown.clothes, remote.look.worn, shown.body.object,
                      unreal.Alive(shown.poseable) ? shown.poseable.object : shown.body.object, log);
            KeepFight(unreal, shown);
            const Creature* horse = remote.look.mount.empty() ? nullptr : FindCreature(remote.look.mount);
            if (horse && horse->riderIdle && !shown.womanMoves) {
                shown.mount = remote.look.mount;
                AnimateRider(unreal, found->second, remote.state, *horse, log);
            } else {
                if (!shown.mount.empty()) {  // got off: its own walk and stand again
                    shown.mount.clear();
                    shown.riding = -1;
                    shown.gait = Gait::Count;
                    shown.actingUntil = 0;
                }
                Animate(unreal, found->second, remote.state, log);
            }
            KeepRiderArm(unreal, objects, shown, remote, log);
            Pose(unreal, shown, log);
        }
    }
    if (unreal.CallsEnabled() && !arrows_.empty()) KeepArrows(unreal, objects, log);
    if (unreal.CallsEnabled()) MakeHeads(unreal, objects, wanted, log);
    if (unreal.CallsEnabled() && !fights_.empty()) PlayFights(unreal, log);
    if (!unreal.CallsEnabled()) log("a game call raised an exception: no further calls into the game until restart");
}

namespace {
// The game's blows of the third person, one for each direction (Blow), and its blocks. Which of the game's one-handed
// swings goes which way was measured on a body (the right hand's path, docs/plan-v2.md, I): its first swing from the
// right and from the left go across, its third from the right comes down from above, and the pike's attack is a
// thrust. `top`: seconds in, where the wind-up is highest, held until the blow goes.
struct FightClipPath {
    const char* path;  // under /Game/GFX/Characters/Male/Mature/Animations/
    float top;
};
constexpr FightClipPath kFightClips[kBlows + 2] = {
    {"Combat/TP/AOH/AM_AOH_ComboFromRight_1_TP", 0.35f},
    {"Combat/TP/AOH/AM_AOH_ComboFromLeft_1_TP", 0.35f},
    {"Combat/TP/AOH/AM_AOH_ComboFromRight_3_TP", 0.38f},
    {"Pike/TP/AM_Pike_Attack_TP", 0.22f},
    {"Combat/TP/Block/AOH_Block_TP", 0},             // a block to the sides and below
    {"Combat/TP/AOH/AOH_HoldUp_NonAdditive_TP", 0},  // ... and above: the weapon held high
};
constexpr int kBlockClip = kBlows, kBlockUpClip = kBlows + 1;
}  // namespace

// One that no avatar plays is let go by the game after a while (nothing of the game holds these): loaded again then.
const Avatars::Clip* Avatars::FightClip(Unreal& unreal, int which, const Log& log) {
    Clip& clip = fightClips_[which];
    if (unreal.Alive(clip.main)) return &clip;
    const uintptr_t asset = data_.Load(unreal, std::string("/Game/GFX/Characters/Male/Mature/Animations/") + kFightClips[which].path);
    float length = 0;
    const uintptr_t sequence = asset && unreal.ClassName(asset) == "AnimMontage" ? SwingSequence(unreal, asset, &length) : asset;
    if (!sequence) {
        if (!clip.length) log(std::string("fighting: the game's ") + kFightClips[which].path + " cannot be had: not shown");
        clip.length = -1;
        return nullptr;
    }
    clip.main = unreal.Reference(sequence);
    clip.length = length;
    return &clip;
}

// ---- another rider's sword arm ----
// A rider has none of the game's blows: its body keeps sitting as it did, and a poseable copy of it has the sword arm led
// by hand along the same ways as the own character's (LeadBlade), the trunk going with the blow.
bool Avatars::LeadsArm(const Avatar& avatar) {
    std::string held = avatar.held;
    std::transform(held.begin(), held.end(), held.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return !avatar.mount.empty() && !avatar.carriedCount && avatar.handTool && held.find("bow") == std::string::npos;
}

void Avatars::KeepRiderArm(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const Remote& remote, const Log& log) {
    if (avatar.carriedCount) return;  // the poseable body is the carry's
    const bool leads = LeadsArm(avatar);
    if (!leads) {
        avatar.fenceDir = -1, avatar.fenceBlock = false;
        if (!avatar.poseActor.object) return;
        DropPose(unreal, avatar);
    } else if (!unreal.Alive(avatar.poseable)) {
        if (GetTickCount64() < avatar.riderTry) return;
        if (!EnsureBones(unreal) || !socketAt_.object || !MakePose(unreal, objects, avatar, remote.state, log)) {
            avatar.riderTry = GetTickCount64() + 5000;
            return log("sword arm: no poseable body for a rider");
        }
        log("sword arm: a rider's is led by hand");
    }
    // what is held hangs on the body that is drawn
    const uintptr_t drawn = leads && unreal.Alive(avatar.poseable) ? avatar.poseable.object : avatar.body.object;
    if (unreal.Alive(avatar.inHand) && avatar.handOn.object != drawn) Hold(unreal, objects, avatar, remote, log);
}

void Avatars::PoseRider(Unreal& unreal, Avatar& avatar, const Log& log) {
    if (!LeadsArm(avatar) || !unreal.Alive(avatar.inHand) || !socketAt_.object || !EnsureBones(unreal)) return;
    const uint64_t now = GetTickCount64();
    // a blow that is over, or a wind-up that was never let go
    if (avatar.fenceRelease && static_cast<float>(now - avatar.fenceRelease) >= kFenceEndMs) avatar.fenceDir = -1;
    if (!avatar.fenceRelease && !avatar.fenceBlock && avatar.fenceDir >= 0 && now - avatar.fenceFrom > 20000) avatar.fenceDir = -1;
    if (avatar.fenceDir < 0 && !avatar.fenceBlock) avatar.fenceRelease = 0;
    Stroke stroke{avatar.fenceDir, 0, avatar.fenceBlock};
    if (stroke.dir >= 0 && !stroke.block) stroke.phase = FencePhase(now, avatar.fenceFrom, avatar.fenceRelease);
    const uintptr_t poseable = avatar.poseable.object;
    const auto boneAt = [&](uint64_t bone, Transform* out) {
        Call get(getBone_);
        get.Set("BoneName", bone).Set("BoneSpace", uint8_t{1});  // the space of the component
        if (!unreal.Invoke(poseable, get)) return false;
        *out = get.Get<Transform>("ReturnValue");
        return true;
    };
    Transform waist, head;
    if (!boneAt(boneWaist_, &waist) || !boneAt(boneEyes_, &head)) return;
    // where the eyes are, before the trunk turns: the ways of the blade are measured from there
    const float eyes[3] = {head.tx - 1, head.ty + 10, head.tz + 5}, ahead[4] = {0, 0, 0, 1};
    float round = 0, lean = 0;
    if (TrunkWithBlow(stroke.dir, stroke.phase, stroke.block, &round, &lean)) {
        float turn[4], rotation[4];
        QuaternionOf(lean, round, 0, turn);
        Multiply(turn, &waist.qx, rotation);
        waist.qx = rotation[0], waist.qy = rotation[1], waist.qz = rotation[2], waist.qw = rotation[3];
        Call set(setBone_);
        set.Set("BoneName", boneWaist_).Set("InTransform", waist).Set("BoneSpace", uint8_t{1});
        unreal.Invoke(poseable, set);
    }
    const uintptr_t item = unreal.Member(avatar.inHand.object, "RootComponent");
    LeadBlade(unreal, avatar.body.object, item, avatar.handSocket, stroke, avatar.blade, poseable, eyes, ahead, log);
}

// Others' wind-ups, blows and blocks. A body that moves as the villager women do has another skeleton: it does not
// fight (the player's meshes have the man's skeleton, a woman's too).
void Avatars::PlayFights(Unreal& unreal, const Log& log) {
    std::vector<Fight> fights;
    fights.swap(fights_);
    const uint64_t now = GetTickCount64();
    for (const Fight& fight : fights) {
        const auto found = avatars_.find(fight.id);
        if (found == avatars_.end() || !playAnimation_.object) continue;
        Avatar& avatar = found->second;
        if (avatar.womanMoves || !unreal.Alive(avatar.body)) continue;
        const auto rate = [&](float value) {
            if (!setPlayRate_.object) return;
            Call set(setPlayRate_);
            set.Set("Rate", value);
            unreal.Invoke(avatar.body.object, set);
            avatar.rate = value;
        };
        const auto done = [&] {  // its walk or stand again
            avatar.pauseAt = 0;
            avatar.actingUntil = 0;
            avatar.gait = Gait::Count;
        };
        if (!avatar.mount.empty()) {  // in the saddle: the body sits on, the arm is led (PoseRider)
            const int blow = static_cast<int>(fight.blow) % kBlows;
            if (fight.guard) {
                avatar.guarding = avatar.fenceBlock = fight.phase != 0;
                avatar.fenceDir = avatar.fenceBlock ? blow : -1;
                avatar.fenceRelease = 0;
            } else if (avatar.fenceBlock) {
                // nothing is struck while the block is up
            } else if (fight.phase == kSwingStop) {
                avatar.fenceDir = -1;
            } else if (fight.phase == kSwingReady) {
                avatar.fenceDir = blow, avatar.fenceFrom = now, avatar.fenceRelease = 0;
            } else {  // the blow goes; seen without its wind-up (it came into sight): from its top
                if (avatar.fenceDir < 0 || avatar.fenceRelease) avatar.fenceFrom = now - kFenceWindMs;
                avatar.fenceDir = blow, avatar.fenceRelease = now;
            }
            continue;
        }
        if (fight.guard) {
            avatar.guarding = fight.phase != 0;
            if (!avatar.guarding) {
                done();
                continue;
            }
            const Clip* clip = FightClip(unreal, fight.blow == Blow::Overhead ? kBlockUpClip : kBlockClip, log);
            if (!clip) continue;
            Call play(playAnimation_);
            play.Set("NewAnimToPlay", clip->main.object).Set("bLooping", true);
            if (!unreal.Invoke(avatar.body.object, play)) continue;
            rate(1);
            avatar.pauseAt = 0;
            avatar.actingUntil = UINT64_MAX;
            continue;
        }
        const int which = static_cast<int>(fight.blow) % kBlows;
        if (fight.phase == kSwingStop) {
            if (!avatar.guarding) done();
            continue;
        }
        if (fight.phase == kSwingRelease && avatar.pauseAt) {  // held at the top of its wind-up: on with it
            const Clip* clip = FightClip(unreal, which, log);
            avatar.pauseAt = 0;
            rate(1);
            avatar.actingUntil = now + static_cast<uint64_t>(std::clamp((clip ? clip->length : 1) - kFightClips[which].top, 0.2f, 3.0f) * 1000);
            continue;
        }
        const Clip* clip = FightClip(unreal, which, log);
        if (!clip) continue;
        Call play(playAnimation_);
        play.Set("NewAnimToPlay", clip->main.object).Set("bLooping", false);
        if (!play.Valid() || !unreal.Invoke(avatar.body.object, play)) continue;
        rate(1);
        if (fight.phase == kSwingReady) {
            avatar.pauseAt = now + static_cast<uint64_t>(kFightClips[which].top * 1000);
            avatar.actingUntil = now + 20000;  // a wind-up held so long is given up by its player or the server
        } else {  // a blow seen without its wind-up (it came into sight): whole
            avatar.pauseAt = 0;
            avatar.actingUntil = now + static_cast<uint64_t>(std::clamp(clip->length, 0.3f, 3.0f) * 1000);
        }
    }
}

void Avatars::KeepFight(Unreal& unreal, Avatar& avatar) {
    if (!avatar.pauseAt || GetTickCount64() < avatar.pauseAt || !setPlayRate_.object || avatar.rate == 0) return;
    Call set(setPlayRate_);
    set.Set("Rate", 0.0f);
    if (unreal.Invoke(avatar.body.object, set)) avatar.rate = 0;
}

const Avatars::Clip* Avatars::ActivityAnimation(Unreal& unreal, const Avatar& avatar, const Activity& activity,
                                                const Log& log) {
    std::string path;
    uintptr_t montage = 0;
    if (!activity.man) {  // "swing": the held tool's own swing of the third person
        Grip grip;
        if (avatar.held.empty() || !data_.Held(unreal, avatar.held, &grip, log) || !unreal.Alive(grip.holdable)) return nullptr;
        const uintptr_t defaults = unreal.Pointer(grip.holdable.object + kClassDefaultObject);
        path = "swing:" + avatar.held;
        const auto known = activityAnimations_.find(path);
        if (known != activityAnimations_.end() && unreal.Alive(known->second.main)) return &known->second;
        montage = SwingMontage(unreal, defaults, avatar.female ? "InitialComboMontages_Female_TP" : "InitialComboMontages_Male_TP", 0,
                               nullptr);
        if (!montage) montage = SwingMontage(unreal, defaults, "InitialComboMontages_Male_TP", 0, nullptr);
    } else {
        const char* which = avatar.female && activity.woman ? activity.woman : activity.man;
        path = std::string("/Game/GFX/Characters/Male/Mature/Animations/") + which;
        const auto known = activityAnimations_.find(path);
        if (known != activityAnimations_.end() && unreal.Alive(known->second.main)) return &known->second;
        montage = data_.Load(unreal, path);
    }
    Clip clip;
    uintptr_t intro = 0, sequence = montage;
    if (montage && unreal.ClassName(montage) == "AnimMontage") {
        const auto segments = MontageSegments(unreal, montage);
        std::string all;
        for (const auto& [one, time] : segments) {
            char took[24];
            std::snprintf(took, sizeof(took), " %.2f s", time);
            all += (all.empty() ? "" : ", ") + (one ? unreal.ObjectName(one) : std::string("?")) + took;
        }
        log("activity " + std::string(activity.key) + ": " + unreal.ObjectName(montage) + " plays " + all);
        // one that goes on (lying) keeps its last part going, after the way in; a one-off plays its first part
        if (segments.size() > 1 && activity.loop) {
            intro = segments.front().first;
            clip.introLength = segments.front().second;
            sequence = segments.back().first;
            clip.length = segments.back().second;
        } else {
            sequence = segments.empty() ? 0 : segments.front().first;
            clip.length = segments.empty() ? 0 : segments.front().second;
        }
    } else if (montage) {
        const int32_t at = unreal.PropertyOffset(montage, "SequenceLength");
        if (at > 0) unreal.Read(montage + at, &clip.length, sizeof(clip.length));
    }
    if (!sequence) {
        log("activity " + std::string(activity.key) + ": the game has no animation at " + path);
        return nullptr;
    }
    // an animation only fits meshes of its own skeleton
    const uintptr_t mesh = unreal.Member(avatar.body.object, "SkeletalMesh");
    const uintptr_t skeleton = mesh ? unreal.Member(mesh, "Skeleton") : 0;
    if (!skeleton || unreal.Member(sequence, "Skeleton") != skeleton) {
        log("activity " + std::string(activity.key) + ": " + unreal.ObjectName(sequence) + " is of another skeleton");
        return nullptr;
    }
    clip.main = unreal.Reference(sequence);
    if (intro && unreal.Member(intro, "Skeleton") == skeleton) clip.intro = unreal.Reference(intro);
    return &(activityAnimations_[path] = clip);
}

void Avatars::Act(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const std::string& key, const Log& log,
                  bool skipIntro) {
    (void)objects;
    avatar.activity = key;
    avatar.activityLoops = false;
    avatar.activityIntro = false;
    avatar.actingUntil = 0;
    avatar.gait = Gait::Count;  // its walk or stand again, unless something is played now
    const Activity* activity = key.empty() ? nullptr : FindActivity(key);
    if (!activity || !playAnimation_.object || !unreal.Alive(avatar.body)) return;
    const Clip* clip = ActivityAnimation(unreal, avatar, *activity, log);
    if (!clip) return;
    const bool intro = !skipIntro && unreal.Alive(clip->intro);
    Call play(playAnimation_);
    play.Set("NewAnimToPlay", intro ? clip->intro.object : clip->main.object).Set("bLooping", activity->loop && !intro);
    if (!play.Valid() || !unreal.Invoke(avatar.body.object, play)) return;
    if (setPlayRate_.object) {
        avatar.rate = 1.0f;
        Call set(setPlayRate_);
        set.Set("Rate", 1.0f);
        unreal.Invoke(avatar.body.object, set);
    }
    avatar.activityLoops = activity->loop;
    avatar.activityIntro = intro;
    const float seconds = intro ? clip->introLength : clip->length;
    avatar.actingUntil = activity->loop && !intro
                             ? UINT64_MAX
                             : GetTickCount64() + static_cast<uint64_t>(std::clamp(seconds, 0.3f, 20.0f) * 1000);
}

// ---- animals ----
// The game's own mesh in an actor of the engine, as a character's body is, and the animations of its blend space of
// walking and running, one at a time, played faster or slower to fit how fast the server moves it. Dead, it lies on its
// side (Move) with its standing pose held still.
bool Avatars::SpawnCreature(Unreal& unreal, const PlayerObjects& objects, const Creature& creature, const Remote& remote,
                            Avatar* out, const Log& log) {
    out->look = remote.look;
    out->creature = &creature;
    if (!dressing_) return false;
    const uintptr_t mesh = data_.Load(unreal, creature.mesh);
    if (!mesh) {
        log(std::string("animal ") + creature.key + ": the game has no mesh at " + creature.mesh);
        return false;
    }
    uintptr_t component = 0;
    const uintptr_t actor = SpawnMesh(unreal, objects.world, mesh, remote.state, &component, log);
    if (!actor) return false;
    out->parts.push_back(unreal.Reference(actor));
    if (!component) return false;
    out->body = unreal.Reference(component);
    auto& animations = creatureAnimations_[creature.key];
    bool missing = false;
    const uintptr_t skeleton = unreal.Member(mesh, "Skeleton");
    const char* paths[4] = {creature.idle, creature.walk, creature.trot, creature.run};
    for (int i = 0; i < 4; i++) {
        if (!paths[i] || unreal.Alive(animations[i])) continue;
        const uintptr_t found = data_.Load(unreal, paths[i]);
        if (found && skeleton && unreal.Member(found, "Skeleton") == skeleton) animations[i] = unreal.Reference(found);
        else missing = true;
    }
    if (missing) log(std::string("animal ") + creature.key + ": some of its animations cannot be had");
    return true;
}

void Avatars::AnimateCreature(Unreal& unreal, Avatar& avatar, const MoveState& state, bool dead) {
    const Creature& creature = *avatar.creature;
    if (!playAnimation_.object || !unreal.Alive(avatar.body)) return;
    avatar.dead = dead;
    const auto& animations = creatureAnimations_[creature.key];
    const float speed = std::hypot(state.vx, state.vy);
    int gait = 0;
    float natural = 0;
    if (dead) {
        gait = 4;
    } else if (speed > 25) {
        // the one whose own speed is nearest
        const float speeds[4] = {0, creature.walkSpeed, creature.trot ? creature.trotSpeed : 0, creature.runSpeed};
        float nearest = 1e9f;
        for (int i = 1; i < 4; i++) {
            if (speeds[i] <= 0 || !unreal.Alive(animations[i])) continue;
            const float off = std::fabs(std::log(speed / speeds[i]));
            if (off < nearest) nearest = off, gait = i, natural = speeds[i];
        }
    }
    const float rate = gait == 4 ? 0.0f : natural > 0 ? std::clamp(speed / natural, 0.6f, 1.8f) : 1.0f;
    if (gait != avatar.creatureGait) {
        const ObjectRef& animation = animations[gait == 4 ? 0 : gait];
        if (!unreal.Alive(animation)) return;
        Call play(playAnimation_);
        play.Set("NewAnimToPlay", animation.object).Set("bLooping", gait != 4);
        if (!unreal.Invoke(avatar.body.object, play)) return;
        avatar.creatureGait = gait;
        avatar.rate = -1;  // the rate is set below
    }
    if (setPlayRate_.object && std::fabs(rate - avatar.rate) > 0.08f) {
        avatar.rate = rate;
        Call set(setPlayRate_);
        set.Set("Rate", rate);
        unreal.Invoke(avatar.body.object, set);
    }
}

void Avatars::AnimateRider(Unreal& unreal, Avatar& avatar, const MoveState& state, const Creature& horse, const Log& log) {
    if (!playAnimation_.object || !unreal.Alive(avatar.body) || GetTickCount64() < avatar.actingUntil) return;
    auto& animations = riderAnimations_[horse.key];
    const char* paths[4] = {horse.riderIdle, horse.riderWalk, horse.riderTrot, horse.riderRun};
    const uintptr_t skeleton = unreal.Member(unreal.Member(avatar.body.object, "SkeletalMesh"), "Skeleton");
    for (int i = 0; i < 4; i++) {
        if (!paths[i] || unreal.Alive(animations[i])) continue;
        const uintptr_t found = data_.Load(unreal, paths[i]);
        if (found && skeleton && unreal.Member(found, "Skeleton") == skeleton) animations[i] = unreal.Reference(found);
        else log(std::string("rider: the animation ") + paths[i] + " does not fit this body");
    }
    const float speed = std::hypot(state.vx, state.vy);
    int gait = 0;
    float natural = 0;
    if (speed > 25) {
        const float speeds[4] = {0, horse.walkSpeed, horse.trot ? horse.trotSpeed : 0, horse.runSpeed};
        float nearest = 1e9f;
        for (int i = 1; i < 4; i++) {
            if (speeds[i] <= 0 || !unreal.Alive(animations[i])) continue;
            const float off = std::fabs(std::log(speed / speeds[i]));
            if (off < nearest) nearest = off, gait = i, natural = speeds[i];
        }
    }
    const float rate = natural > 0 ? std::clamp(speed / natural, 0.6f, 1.8f) : 1.0f;
    if (gait != avatar.riding) {
        if (!unreal.Alive(animations[gait])) return;
        Call play(playAnimation_);
        play.Set("NewAnimToPlay", animations[gait].object).Set("bLooping", true);
        if (!unreal.Invoke(avatar.body.object, play)) return;
        avatar.riding = gait;
        avatar.rate = -1;
    }
    if (setPlayRate_.object && std::fabs(rate - avatar.rate) > 0.08f) {
        avatar.rate = rate;
        Call set(setPlayRate_);
        set.Set("Rate", rate);
        unreal.Invoke(avatar.body.object, set);
    }
}

void Avatars::RemoveAll(Unreal& unreal, const Log& log) {
    if (unreal.Alive(world_)) {
        for (ObjectRef& one : own_.logs) Remove(unreal, one);
        Undress(unreal, own_.clothes);
        if (own_.pose.poseActor.object) DropPose(unreal, own_.pose);
        DropDonor(unreal);
        own_.pose = Avatar{};
        own_.view = 1;
        if (job_) Remove(unreal, job_->renderer);
        for (auto& kv : avatars_) Destroy(unreal, kv.second);
    }
    if (!avatars_.empty()) log("removed " + std::to_string(avatars_.size()) + " avatar(s)");
    Forget();
}

void Avatars::ArrowFlies(uint32_t id, uint16_t, const std::array<float, 6>& where) {
    if (arrows_.size() >= 64) return;
    FlyingArrow arrow;
    arrow.id = id;
    arrow.from = where;
    arrow.born = GetTickCount64();
    arrows_.push_back(std::move(arrow));
}

void Avatars::ArrowEnded(uint32_t id, uint8_t how, const std::array<float, 6>& where) {
    for (FlyingArrow& arrow : arrows_) {
        if (arrow.id != id || arrow.how != 0xFF) continue;
        arrow.how = how;
        arrow.end = {where[0], where[1], where[2]};
        const float t = static_cast<float>(GetTickCount64() - arrow.born) * 0.001f;
        arrow.endPitch = std::atan2(arrow.from[5] - kArrowGravity * t, std::hypot(arrow.from[3], arrow.from[4])) * 57.29578f;
        // one that stuck stays a while; any other goes at once
        arrow.gone = GetTickCount64() + (how == kArrowStuck ? 10000 : 0);
        return;
    }
}

// The arrows: each is an actor of the game's static mesh of the stone arrow, put where its curve is every frame.
void Avatars::KeepArrows(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const uint64_t now = GetTickCount64();
    for (auto it = arrows_.begin(); it != arrows_.end();) {
        FlyingArrow& arrow = *it;
        const bool over = arrow.how != 0xFF && now >= arrow.gone;
        const bool stale = arrow.how == 0xFF && now - arrow.born > 9000;  // the end was never told
        if (over || stale || arrow.failed) {
            Remove(unreal, arrow.actor);
            it = arrows_.erase(it);
            continue;
        }
        float x, y, z, pitch, yaw;
        if (arrow.how == 0xFF) {
            const float t = static_cast<float>(now - arrow.born) * 0.001f;
            x = arrow.from[0] + arrow.from[3] * t;
            y = arrow.from[1] + arrow.from[4] * t;
            z = arrow.from[2] + arrow.from[5] * t - 0.5f * kArrowGravity * t * t;
            const float vz = arrow.from[5] - kArrowGravity * t;
            yaw = std::atan2(arrow.from[4], arrow.from[3]) * 57.29578f;
            pitch = std::atan2(vz, std::hypot(arrow.from[3], arrow.from[4])) * 57.29578f;
        } else {
            x = arrow.end[0], y = arrow.end[1], z = arrow.end[2];
            // it stands in what it hit, the way it was going
            yaw = std::atan2(arrow.from[4], arrow.from[3]) * 57.29578f;
            pitch = arrow.endPitch;
        }
        if (!arrow.actor.object) {
            if (!staticActorClass_ || !setMobility_.object || !setStaticMesh_.object || !dressing_) {
                arrow.failed = true;
                ++it;
                continue;
            }
            Grip grip;
            if (!data_.Held(unreal, "StoneArrow", &grip, log) || !unreal.Alive(grip.mesh)) {
                arrow.failed = true;
                ++it;
                continue;
            }
            MoveState at;
            at.x = x, at.y = y, at.z = z - meshZ_;  // SpawnActor adds meshZ_
            const uintptr_t actor = SpawnActor(unreal, objects.world, staticActorClass_, at, log);
            if (!actor) {
                arrow.failed = true;
                ++it;
                continue;
            }
            arrow.actor = unreal.Reference(actor);
            log("arrow " + std::to_string(arrow.id) + ": shown at " + std::to_string(static_cast<int>(x)) + " " +
                std::to_string(static_cast<int>(y)) + " " + std::to_string(static_cast<int>(z)));
            Call mobility(setMobility_);
            mobility.Set("InMobility", kMovable);
            const uintptr_t component = unreal.Member(actor, "StaticMeshComponent");
            Call mesh(setStaticMesh_);
            mesh.Set("NewMesh", grip.mesh.object);
            if (!unreal.Invoke(actor, mobility) || !component || !unreal.Invoke(component, mesh)) {
                log("arrow: the game's stone arrow could not be shown");
                arrow.failed = true;
                ++it;
                continue;
            }
        }
        Call move(setLocation_);
        move.Set("NewLocation", Vector{x, y, z}).Set("NewRotation", Rotator{pitch, yaw + kArrowMeshYaw, 0})
            .Set("bSweep", false).Set("bTeleport", true);
        if (!unreal.Invoke(arrow.actor.object, move)) {
            log("arrow " + std::to_string(arrow.id) + ": could not be moved");
            arrow.failed = true;
        } else if (!arrow.checked) {
            arrow.checked = true;
            const Function where = unreal.Describe(unreal.FindFunction(arrow.actor.object, "K2_GetActorLocation"));
            Call place(where);
            const uintptr_t component = unreal.Member(arrow.actor.object, "StaticMeshComponent");
            bool visible = false;
            if (component) unreal.GetBool(component, "bVisible", &visible);
            if (unreal.Invoke(arrow.actor.object, place)) {
                const Vector at = place.Get<Vector>("ReturnValue");
                log("arrow " + std::to_string(arrow.id) + ": " + unreal.ClassName(arrow.actor.object) + " at " +
                    std::to_string(static_cast<int>(at.x)) + " " + std::to_string(static_cast<int>(at.y)) + " " +
                    std::to_string(static_cast<int>(at.z)) + ", mesh " +
                    (component ? unreal.ObjectName(unreal.Member(component, "StaticMesh")) : std::string("none")) +
                    ", visible " + std::to_string(visible));
            }
            const Function bounds = unreal.Describe(unreal.FindFunction(arrow.actor.object, "GetActorBounds"));
            Call box(bounds);
            box.Set("bOnlyCollidingComponents", false);
            if (unreal.Invoke(arrow.actor.object, box)) {
                const Vector extent = box.Get<Vector>("BoxExtent");
                log("arrow " + std::to_string(arrow.id) + ": half size, turned " + std::to_string(static_cast<int>(yaw)) + "/" +
                    std::to_string(static_cast<int>(pitch)) + ": " + std::to_string(extent.x) + " " + std::to_string(extent.y) +
                    " " + std::to_string(extent.z));
            }
        }
        ++it;
    }
}

void Avatars::KeepNock(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    constexpr float kAimFar = 3000;  // cm: the arrow is aimed at what is this far along the middle of the screen
    shotReady_ = false;
    const uintptr_t held = objects.pawn ? unreal.Member(objects.pawn, "HeldItem") : 0;
    const uintptr_t arrow = held && nock_ >= 0 ? unreal.Member(held, "Arrow") : 0;
    const uintptr_t pivot = arrow ? unreal.Member(held, "ArrowPivot") : 0;
    const auto call = [&](uintptr_t object, const char* name, const std::function<void(Call&)>& set) {
        const Function function = unreal.Describe(unreal.FindFunction(object, name));
        if (!function.object) return false;
        Call one(function);
        if (set) set(one);
        return unreal.Invoke(object, one);
    };
    const auto show = [&](uintptr_t part, bool on) {
        if (!setVisible_.object) return;
        Call one(setVisible_);
        one.Set("bNewVisibility", on).Set("bPropagateToChildren", false);
        unreal.Invoke(part, one);
    };
    if (nocked_.object && (!pivot || nocked_.object != arrow)) {
        if (unreal.Alive(nocked_)) show(nocked_.object, false);
        if (unreal.Alive(nockPivot_)) show(nockPivot_.object, false);
        nocked_ = nockPivot_ = ObjectRef{};
    }
    if (!pivot) return;
    if (!nocked_.object) {
        Grip grip;
        if (setStaticMesh_.object && dressing_ && data_.Held(unreal, "StoneArrow", &grip, log) && unreal.Alive(grip.mesh)) {
            Call mesh(setStaticMesh_);
            mesh.Set("NewMesh", grip.mesh.object);
            unreal.Invoke(arrow, mesh);
        }
        nocked_ = unreal.Reference(arrow);
        nockPivot_ = unreal.Reference(pivot);
    }
    show(pivot, true);
    show(arrow, true);
    // the game turns the arrow's holder along as the string goes back
    struct Point {
        float x, y, z;
    };
    Point from{}, to{};
    const int32_t first = unreal.PropertyOffset(held, "InitialArrowPivotRot"), last = unreal.PropertyOffset(held, "FinalArrowPivotRot");
    if (first > 0 && last > 0 && unreal.Read(held + static_cast<uintptr_t>(first), &from, sizeof(from)) &&
        unreal.Read(held + static_cast<uintptr_t>(last), &to, sizeof(to))) {
        const float draw = std::clamp(nock_, 0.0f, 1.0f);
        const Rotator turned{from.x + (to.x - from.x) * draw, from.y + (to.y - from.y) * draw, from.z + (to.z - from.z) * draw};
        call(pivot, "K2_SetRelativeRotation", [&](Call& c) { c.Set("NewRotation", turned).Set("bSweep", false).Set("bTeleport", true); });
    }
    const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
    const uintptr_t manager = controller ? unreal.Member(controller, "PlayerCameraManager") : 0;
    const Function where = unreal.Describe(unreal.FindFunction(arrow, "K2_GetComponentLocation"));
    const Function eye = unreal.Describe(manager ? unreal.FindFunction(manager, "GetCameraLocation") : 0);
    const Function look = unreal.Describe(manager ? unreal.FindFunction(manager, "GetCameraRotation") : 0);
    if (!where.object || !eye.object || !look.object) return;
    Call here(where), seen(eye), way(look);
    if (!unreal.Invoke(arrow, here) || !unreal.Invoke(manager, seen) || !unreal.Invoke(manager, way)) return;
    const Point at = here.Get<Point>("ReturnValue"), camera = seen.Get<Point>("ReturnValue");
    const Rotator view = way.Get<Rotator>("ReturnValue");
    const float pitch = view.pitch * 0.017453293f, yaw = view.yaw * 0.017453293f;
    const float dx = camera.x + std::cos(pitch) * std::cos(yaw) * kAimFar - at.x,
                dy = camera.y + std::cos(pitch) * std::sin(yaw) * kAimFar - at.y,
                dz = camera.z + std::sin(pitch) * kAimFar - at.z;
    shot_ = {at.x, at.y, at.z, std::atan2(dz, std::hypot(dx, dy)) * 57.29578f, std::atan2(dy, dx) * 57.29578f};
    shotReady_ = std::isfinite(shot_.x + shot_.y + shot_.z + shot_.pitch + shot_.yaw);
    if (!shotReady_) return;
    if (!nockSaid_) {
        nockSaid_ = true;
        log("bow: an arrow is on the string at " + std::to_string(static_cast<int>(at.x)) + " " +
            std::to_string(static_cast<int>(at.y)) + " " + std::to_string(static_cast<int>(at.z)) + ", the camera at " +
            std::to_string(static_cast<int>(camera.x)) + " " + std::to_string(static_cast<int>(camera.y)) + " " +
            std::to_string(static_cast<int>(camera.z)));
    }
}

void Avatars::Forget() {
    nocked_ = nockPivot_ = ObjectRef{};
    shotReady_ = false;
    arrows_.clear();
    own_.logs.clear();
    own_.pose = Avatar{};
    own_.donor = own_.donorActor = ObjectRef{};
    own_.view = 1;
    own_.mesh = ObjectRef{};
    own_.dirty = true;
    own_.clothes = Clothes{};
    own_.clothesShown = true;
    own_.outfitDone = 0;  // the character there is new: dressed again
    own_.outfitProblem.clear();
    meshes_.clear();
    for (auto& kv : models_) kv.second.texture = ObjectRef{};
    fabric_ = ObjectRef{};
    fabricLooked_ = false;
    avatars_.clear();
    failed_.clear();
    job_.reset();
    rendererClass_ = ObjectRef{};
    world_ = ObjectRef{};
    for (auto& body : animations_)
        for (auto& animation : body) animation = ObjectRef{};
    animationsLoaded_[0] = animationsLoaded_[1] = false;
    data_.Forget();
}

#ifdef MDMP_RESEARCH
void SetRiderSeat(float forward, float up) {
    gSeatTuned = true;
    gSeatForward = forward;
    gSeatUp = up;
}
#endif

}  // namespace mdmp::game
