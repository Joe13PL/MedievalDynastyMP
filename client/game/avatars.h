// How other players look in this game: one engine SkeletalMeshActor per body part, without logic, AI or collision, and
// a StaticMeshActor for what they hold. Beside them goes an unseen body, a TriggerCapsule of the character's size, that
// collides with loose physics things only: so the doors of buildings open for another player here as they do for this
// one (docs/plan-v2.md, "Drzwi u wszystkich"). A player the server dressed (shared/protocol.h, PlayerLook) is built from the
// game's own villager modules, with the head, hair and beard of the game's character creator when the look has its
// choices; any other copies the local player's own meshes. It plays one of the game's own locomotion
// animations (idle, walk, run, sprint, backwards, a man's or a woman's), without blending between them.
// Everything here runs on the game thread.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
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

struct SkinnedModel;  // client/game/glb.h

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
    // What the player's own character carries on its shoulder: `count` of the item (a row of the game's table of items;
    // empty and 0: nothing). The models are put on the character's own body: in first person (the game hides it) the
    // player sees the log at the edge of the view; in third person the body is drawn by a poseable copy that holds the
    // arm up to the log, as other players' bodies are (KeepOwnPose).
    void CarryOwn(const std::string& item, uint8_t count);
    // The own character's arms with a bow drawn on a horse, where the rider's animation has none: `draw` 0 to 1, negative
    // when the bow is not drawn there. A poseable copy of the body holds both arms up (the bow's hand out in front, the
    // string's hand back to the face) and the arms of the view follow it.
    void OwnBow(float draw, bool aiming) {
        if (!forcedBow_) own_.bowDraw = draw, own_.bowAiming = aiming;
    }
    // The own character's drawn bow, on foot or on a horse: `draw` 0 to 1 while an arrow is on the string (negative:
    // none). The game's bow has an arrow of its own there, hidden; it is shown, as the server's arrows look.
    void OwnNock(float draw) { nock_ = draw; }
    // Where the arrow on the string is, and the way it has to leave to pass what the middle of the screen is on.
    struct Shot {
        float x = 0, y = 0, z = 0;    // world, cm
        float pitch = 0, yaw = 0;     // degrees
    };
    bool OwnShot(Shot* out) const {
        if (shotReady_) *out = shot_;
        return shotReady_;
    }
    // The own character's sword on a horse, where the rider's animation has none of the game's blows: `held` it is in the
    // hand there, `dir` the blow (Blow's number; negative: none), `phase` 0 to 3 (0 at rest, 1 the top of the wind-up, 2
    // the blow's end, 3 at rest again), `block` the block. The body stands as the bow's does; the arm is led by hand.
    void OwnSword(bool held, int dir, float phase, bool block) {
        own_.sword = held;
        if (forcedSwing_) return;
        own_.fenceDir = dir, own_.fencePhase = phase, own_.fenceBlock = block;
    }
    // What the player's own character wears over its body: the server's models of clothes (asset paths of .glb files;
    // none: nothing). They go on its body as on the others'; the owner sees them while the game shows the body (third
    // person), not from inside it. When `outfitted`, it is dressed in the game's clothes `outfit` (rows of the game's
    // table of items) by the game's own equipment, as the game dresses it: what the server says is put on each place
    // of the body and what is not comes off (KeepOwnOutfit).
    void WearOwn(const std::vector<std::string>& worn, bool outfitted, const std::vector<std::string>& outfit);
    // That player (wire id) winds a blow up in a direction, lets it go or stops (shared/protocol.h, PlayerSwing): its
    // body plays the game's blow of the third person for that direction, held at the top of its wind-up until it goes
    // (kFightClips), then walks or stands again. Or it holds its weapon up to block on a side, or lowers it.
    void Swing(uint16_t id, uint8_t phase, Blow blow) {
        if (fights_.size() < 64) fights_.push_back({id, false, phase, blow});
    }
    void Guard(uint16_t id, bool on, Blow side) {
        if (fights_.size() < 64) fights_.push_back({id, true, static_cast<uint8_t>(on ? 1 : 0), side});
    }
    // An arrow the server flew (shared/protocol.h, Arrow, ArrowEnd): the game's stone arrow, drawn on the same curve the
    // server flies it on (a start, a velocity, gravity); on the end it is gone, or when it stuck it stays a while.
    void ArrowFlies(uint32_t id, uint16_t shooter, const std::array<float, 6>& where);
    void ArrowEnded(uint32_t id, uint8_t how, const std::array<float, 6>& where);
    // Where the server's models of clothes lie on this computer (asset path -> file in the cache), whenever that changes.
    void SetFiles(const std::map<std::string, std::filesystem::path>& files);
    // A material of the game's clothes that takes a picture (its texture parameter's FName in `parameter`), found among
    // the own character's materials once; false: none (the models keep the material they have).
    bool Fabric(Unreal& unreal, const PlayerObjects& objects, uintptr_t* material, uint64_t* parameter, const Log& log);
    // the FName of another parameter of that material, by its name; 0 = it has none
    uint64_t FabricName(Unreal& unreal, const char* list, int32_t size, const char* name) const;
#ifdef MDMP_RESEARCH
    // Research (client/game/research_carry.cpp): the places of the carried logs and the turns of the arm, tried while
    // somebody carries (hooks.cfg):
    //     do carry.log N x y z p y r s    log N (only 0): up the spine, forward, to the right (cm), rotation (degrees),
    //                                     scale in percent
    //     do carry.grip x y z             where the hand is, from the log's middle: up, forward, right (cm)
    //     do carry.pole dx dy dz          where the elbow points, in hundredths: x = left, y = forward, z = up
    //     do carry.roll degrees           the hand turned about its own length
    //     do carry.finger dx dy dz        where the fingers point, in hundredths: up the spine, forward, right (0 0 0: as the forearm)
    void Research(const std::string& name, const std::vector<int64_t>& arguments, const Log& log);
    void ResearchModel(const std::string& name, const std::vector<int64_t>& arguments);  // research_model.cpp
    //     do carry.seat forward up        where riders sit on their animal (cm), instead of the animal's own seat
    //     do carry.probe 0                logs how the game keeps the local character's body parts (visible, the flags that hide
    //                                     them from the owner), to be compared between the two cameras
#endif

private:
    // ---- clothes and armour of the server's own (client/game/clothing.cpp) ----
    // Models made in Blender (client/game/glb.h), each a skeletal mesh of the engine made here (client/game/skin_mesh.h)
    // shown by an actor of its own that hangs on a body and takes its pose, with its picture on a material of the game's
    // clothes.
    struct Clothes {
        std::vector<std::string> worn;  // what was put on (also when it could not be)
        uint32_t files = 0;             // the list of files it was made with
        std::vector<ObjectRef> actors;  // one for each model that could be made
        ObjectRef body;                 // the body they hang on
        ULONGLONG retry = 0;            // lost ones are made again not before this
    };
    // the measure of what a sword's arm holds (LeadBlade), taken once for each item
    struct Blade {
        ObjectRef of;                // the item's root whose blade these are: ...
        ObjectRef mesh;              // ... the part of it that has the blade, ...
        float along[3] = {0, 0, 1};  // ... its long axis, from the grip to the point, ...
        float across[3] = {1, 0, 0}; // ... and the one across it, where the edge is
    };
    // what a sword's arm does this frame (OwnSword's dir, phase and block)
    struct Stroke {
        int dir = -1;
        float phase = 0;
        bool block = false;
        bool outside = true;  // seen from outside, not from the rider's own eyes
    };
    struct Avatar {
        std::vector<ObjectRef> parts;  // parts[0] carries the others
        ObjectRef body;                // its mesh component: the one that is animated
        PlayerLook look;               // what the body was built for
        bool wantsHead = false;        // the creator's face is still to be put on (MakeHeads)
        bool female = false;           // which place in the hand
        // the women's animations: they fit the villager women's skeleton only. The game's own clothes (setPlayerOutfit)
        // are the player's meshes, a woman's too, and those have the man's skeleton.
        bool womanMoves = false;
        std::string held;              // what was put into the hand, also when that could not be done
        ObjectRef inHand;              // its actor
        ObjectRef handOn;              // the body it hangs on
        uint64_t handSocket = 0;       // the FName of the socket there ...
        bool handTool = false;         // ... and whether it is a tool of the game's (it has swings)
        ObjectRef pusher;              // the unseen body that pushes doors
        float pushed[3]{};             // where it was put last
        Gait gait = Gait::Count;       // Count = no animation set yet
        uint64_t actingUntil = 0;      // something else is played on the body until then (a swing): no walk or stand
        uint64_t pauseAt = 0;          // a wind-up: its blow stops at its top then, until it goes
        bool guarding = false;         // holds its weapon up to block
        std::string activity;          // what it is seen doing (shared/activities.h), as last played; empty = nothing
        bool activityLoops = false;    // ... and it goes on until the server says otherwise
        bool activityIntro = false;    // ... and its way in (lying down) plays now: then the rest, without the way in
        float rate = 1.0f;
        std::string carried;           // what was put on the shoulder (also when it could not be done) ...
        uint8_t carriedCount = 0;      // ... and how many
        uint32_t tuned = 0;            // the places of the logs it was made with
        std::vector<ObjectRef> logs;   // their actors
        ObjectRef poseActor, poseable;  // the body that holds an arm up while carrying: it copies the animated one
        bool own = false;               // the local character's: its parts are components of the pawn, not actors
        std::vector<ObjectRef> ownParts;  // those that follow the body (torso, hair, hat, beard)
        Clothes clothes;                // the server's models over the body
        // an animal of the game's (shared/creatures.h) in place of a character: none of the above but the body
        const Creature* creature = nullptr;
        std::string mount;              // the creature key it rides (PlayerLook.mount); empty: on foot
        int riding = -1;                // what the rider plays: 0 sits, 1 walks, 2 trots, 3 gallops; -1 nothing yet
        // a rider's blow or block: its sword arm is led by hand, as the own character's (KeepRiderArm)
        int fenceDir = -1;              // Blow's number; negative: the weapon is only held
        uint64_t fenceFrom = 0, fenceRelease = 0;  // ms: the wind-up began; the blow was let go (0: it was not yet)
        bool fenceBlock = false;
        Blade blade;
        uint64_t riderTry = 0;          // no poseable body for it is tried again before this
        int creatureGait = -1;          // what it plays: 0 stands, 1 walks, 2 trots, 3 runs, 4 lies dead; -1 nothing yet
        bool dead = false;              // as it is drawn: lying on its side
    };
    struct ClothingModel {
        std::filesystem::path file;                 // the file it was read from (named by its content)
        std::shared_ptr<const SkinnedModel> model;  // none: the file could not be read
        ObjectRef texture;                          // its picture, made into a texture of the engine
    };
    struct BuiltMesh {
        std::filesystem::path file;
        ObjectRef source, mesh;  // the body mesh whose skeleton it was made on, and the mesh
    };
    // ---- swings (client/game/swing_anim.h) ----
    void PlayFights(Unreal& unreal, const Log& log);
    // ---- what a character is seen doing (shared/activities.h) ----
    // Plays the game's animation of `key` on the body, over and over or once; empty: it walks or stands again.
    // skipIntro: the way in (lying down) was played already: straight to the rest
    void Act(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const std::string& key, const Log& log,
             bool skipIntro = false);
    // the animation (a sequence) of an activity for that body, loaded once; 0 = none fits it
    // what an activity plays: a montage of several parts (lying down, then lying) has its way in and the last part
    struct Clip {
        ObjectRef intro;          // none: one part only
        float introLength = 0;
        ObjectRef main;
        float length = 0;
    };
    const Clip* ActivityAnimation(Unreal& unreal, const Avatar& avatar, const Activity& activity, const Log& log);
    std::map<std::string, Clip> activityAnimations_;  // by path
    struct Fight {
        uint16_t id;
        bool guard;     // a block (phase: on) rather than a blow
        uint8_t phase;
        Blow blow;
    };
    std::vector<Fight> fights_;
    struct FlyingArrow {
        uint32_t id = 0;
        ObjectRef actor;
        bool failed = false;           // no model or no actor: not drawn
        bool checked = false;          // where it really is was logged once
        std::array<float, 6> from{};   // where it left and how fast
        uint64_t born = 0;             // ms
        uint8_t how = 0xFF;            // how it ended (kArrowLost, ...); 0xFF: flying
        std::array<float, 3> end{};    // where it ended
        float endPitch = 0;            // the way it pointed then, degrees
        uint64_t gone = 0;             // ms: when a stuck one is taken away
    };
    std::vector<FlyingArrow> arrows_;
    void KeepArrows(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    float nock_ = -1;  // see OwnNock
    ObjectRef nocked_, nockPivot_;  // the parts of the held bow that are shown
    bool shotReady_ = false, nockSaid_ = false;
    Shot shot_;
    void KeepNock(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void KeepLed(Unreal& unreal, const PlayerObjects& objects, uintptr_t mesh, const Log& log);
    uint64_t ledNext_ = 0;
    bool ledSaid_ = false;
    // the game's animations of fighting in the third person (kFightClips): each blow, then the two blocks
    Clip fightClips_[kBlows + 2]{};
    const Clip* FightClip(Unreal& unreal, int which, const Log& log);
    void KeepFight(Unreal& unreal, Avatar& avatar);  // a wind-up stops at its top
    void PrepareClothes(Unreal& unreal);
    // Makes `clothes` what `worn` says, hanging on `body` (a mesh component) and taking the pose of `leader` (the body, or
    // the poseable one drawn in its place). True when they were made anew.
    bool Dress(Unreal& unreal, const PlayerObjects& objects, Clothes& clothes, const std::vector<std::string>& worn,
               uintptr_t body, uintptr_t leader, const Log& log);
    void Undress(Unreal& unreal, Clothes& clothes);
    uintptr_t ClothingMesh(Unreal& unreal, const PlayerObjects& objects, const std::string& path, uintptr_t source,
                           const Log& log);
    void PaintClothing(Unreal& unreal, const PlayerObjects& objects, uintptr_t component, ClothingModel& model, const Log& log);
    void KeepOwnClothes(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    // the game's clothes the server says on the game's own equipment of the local character, checked once a second
    void KeepOwnOutfit(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    Function equipped_, clearArmor_, addArmor_, updateMeshes_;  // InventoryComponent's
    std::vector<uintptr_t> ClothesComponents(Unreal& unreal, const Clothes& clothes);
    std::map<std::string, std::filesystem::path> files_;
    uint32_t filesRevision_ = 1;
    std::map<std::string, ClothingModel> models_;  // by asset path
    std::vector<BuiltMesh> meshes_;
    bool clothesReady_ = false;   // the game has what making them takes
    bool clothesBroken_ = false;  // the engine failed to build one: no more are tried until restart
    Function spawnObject_, importTexture_, dynamicMaterial_, setTexture_;
    uintptr_t skeletalMeshClass_ = 0, renderingLibrary_ = 0;
    ObjectRef fabric_;              // a material of the game's clothes with a picture parameter ... (Fabric)
    uint64_t fabricParameter_ = 0;  // ... this one (its FName)
    bool fabricLooked_ = false;
    // ---- carrying on the shoulder ----
    // Where a log lies on the bone of the upper spine: up the spine, forward, to the right (cm); a turn in degrees; a
    // scale. The arm is put so that its hand is at `grip` (up, forward, right of the log's middle, cm; the same axes), the
    // elbow towards `pole` (a direction in the space of the body's mesh: x the body's left, y forward, z up).
    struct CarryTuning {
        struct LogPlace {
            float up, forward, right, pitch, yaw, roll, scale;
        };
        // tuned on the screen: the log lies on top of the right shoulder, clear of the arm; the hand lies on it, towards
        // its front but not at its end (set by hand with tools/carry_tuner.py)
        LogPlace logs[kMaxCarried] = {{21, 31, 16, 0, 90, 0, 0.38f}};
        float grip[3] = {-9, 16, 12};
        float pole[3] = {-0.55f, 0.03f, -1.00f};
        float finger[3] = {1.00f, 0.07f, -0.16f};  // where the fingers point (spine frame: up, forward, right); zeros: on along the forearm
        float roll = -71;  // the hand turned about its own length, degrees: the palm flat on the log
    };
    void Carry(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const Remote& remote, const Log& log);
    // The models on `on` (a mesh with the bone), as many as are carried; empty when the game has none of this item.
    std::vector<ObjectRef> PutLogs(Unreal& unreal, const PlayerObjects& objects, const std::string& item, uint8_t count,
                                   uintptr_t on, const MoveState& state, const Log& log);
    bool MakePose(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const MoveState& state, const Log& log);
    void DropPose(Unreal& unreal, Avatar& avatar);
    void Pose(Unreal& unreal, Avatar& avatar, const Log& log);  // every frame while there is a poseable body
    void Aim(Unreal& unreal, uintptr_t poseable, uint64_t bone, const float* direction);
    void KeepOwnCarry(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void KeepOwnLogs(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    // The local character's arm: while a log is on its shoulder and the game shows its body (third person), the body is
    // drawn by a poseable copy, as other players' are; in first person (the game hides the body) it is left alone.
    void KeepOwnPose(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    bool OwnBodyShown(Unreal& unreal, uintptr_t pawn);
    void SetOwnView(Unreal& unreal, Avatar& pose, int view);  // 0 the animated body, 1 the poseable one drawn, 2 it holds the arms of the view only
    // the own arms drawn for a bow (KeepOwnPose), and the game's bow in the hand they hold
    struct BowTuning {
        // where a hand goes, from its shoulder, in the space of the body's mesh (x the body's left, y forward, z up; cm), and
        // where its elbow points; the string's hand goes from `from` to `right` as the bow is drawn
        // tuned on the screen in first person on a horse (carry.bow*): the bow upright in the left hand, the right one at the
        // bottom of the view where the string is drawn to
        float left[3] = {-4, 54, 22}, leftPole[3] = {0.5f, 0, -1}, leftRoll = 90;
        float from[3] = {22, 40, 0}, right[3] = {6, 24, 44}, rightPole[3] = {-0.91f, -0.18f, 0.27f}, rightRoll = 0;
    };
    void PoseBow(Unreal& unreal, Avatar& avatar, float draw);
    // The drawn bow on a horse as on foot: the rider's animation layer leaves the weapon's poses out, so a second body of
    // the character, not drawn and on an actor of its own (on the character itself its animation links the rider's layer
    // again), is animated as on foot with the bow's layer. The poseable body takes its pose, keeps the
    // hips and legs of the rider and turns at the waist towards the view. False when that body cannot be made.
    // `eyes`: in first person the upper body is moved so that its head is where the rider's is, at the camera.
    bool PoseFromDonor(Unreal& unreal, const PlayerObjects& objects, Avatar& pose, float draw, bool eyes, bool sword, const Log& log);
    // The sword's arm in the saddle, for the blow or the block being made: the grip goes its way from the eyes (`eyes`, in
    // the drawn body's space, `turn` the view there) and the blade is turned with it.
    // `body` is the animated body, `item` the root of what is held, on the body's socket `socket`; `blade` keeps its measure.
    void LeadBlade(Unreal& unreal, uintptr_t body, uintptr_t item, uint64_t socket, const Stroke& stroke, Blade& blade,
                   uintptr_t poseable, const float* eyes, const float* turn, const Log& log);
    // ---- another rider's sword arm ----
    static bool LeadsArm(const Avatar& avatar);  // it rides, with a tool in its hand that is no bow
    // Gives such a rider a poseable body (and takes it away when it is none any more), and what is held hangs on the body
    // that is drawn.
    void KeepRiderArm(Unreal& unreal, const PlayerObjects& objects, Avatar& avatar, const Remote& remote, const Log& log);
    void PoseRider(Unreal& unreal, Avatar& avatar, const Log& log);  // every frame, on the poseable body
    void DropDonor(Unreal& unreal);
    void TellDonor(Unreal& unreal, uintptr_t pawn, uintptr_t donor, uintptr_t anim, bool first, bool sword);
    Function setAnimClass_, linkLayers_, socketAt_, noCollision_;
    uint64_t boneWaist_ = 0, boneLegs_[7] = {};  // spine_01; the pelvis and the legs
    void TurnToView(Unreal& unreal, uintptr_t pawn, uintptr_t poseable);  // the own drawn arms follow the view
    void ReachArm(Unreal& unreal, uintptr_t poseable, uint64_t upper, uint64_t fore, uint64_t hand, const float* target,
                  const float* pole, float roll, bool relativeToShoulder);
    // `sword`: the item goes to the socket the game holds it by (read when it is on the animated body), not the left hand's
    void BowToHand(Unreal& unreal, uintptr_t pawn, uintptr_t poseable, bool sword = false);  // the bow in the hand of the poseable body, or of the animated one
    bool EnsureBones(Unreal& unreal);
    // the components that go with the body's pose (an avatar's parts, or the local character's)
    std::vector<uintptr_t> Followers(Unreal& unreal, const Avatar& avatar);
#ifdef MDMP_RESEARCH
    void ProbeOwn(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    bool probe_ = false;
    // models made at run time (client/game/research_model.cpp)
    void RunModelOrders(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void SpawnCube(Unreal& unreal, const PlayerObjects& objects, float size, int material, int slot, const Log& log);
    // a map's own terrain (research_model.cpp): the pieces of tools/map_editor.py, and the game's world hidden or shown
    void SpawnTerrain(Unreal& unreal, const PlayerObjects& objects, int material, int slot, float dz, const Log& log);
    void HideWorld(Unreal& unreal, const PlayerObjects& objects, int64_t mode, int64_t kinds, const Log& log);
    // the picture of model_test.png on material `material` of model.materials, texture parameter `slot`, of `component`
    void PutTexture(Unreal& unreal, const PlayerObjects& objects, uintptr_t component, int material, int slot, const Log& log,
                    const std::vector<uint8_t>* picture = nullptr);
    // a skeletal mesh of the engine made at run time (client/game/research_skin.cpp)
    void SkinBones(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void ExportSkeleton(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void SpawnSkin(Unreal& unreal, const PlayerObjects& objects, int bone, float size, int material, int slot, const Log& log);
    void SpawnGlb(Unreal& unreal, const PlayerObjects& objects, int material, int slot, const Log& log);
    void ShowSkinned(Unreal& unreal, const PlayerObjects& objects, const SkinnedModel& model, int material, int slot,
                     const Log& log);
    int FabricMaterial(Unreal& unreal, const PlayerObjects& objects, int* slot);
    // the game's own equipment on the local character (client/game/research_outfit.cpp)
    void ResearchOutfit(Unreal& unreal, const PlayerObjects& objects, const std::string& name, const std::vector<int64_t>& a,
                        const Log& log);
    // fighting with the game's weapons (client/game/research_combat.cpp)
    void ResearchCombatTick(Unreal& unreal, const Log& log);  // research_combat.cpp
    void ResearchCombat(Unreal& unreal, const PlayerObjects& objects, const std::string& name, const std::vector<int64_t>& a,
                        const Log& log);
    // the game's wild animals as figures of the server's (client/game/research_animal.cpp)
    void ResearchAnimal(Unreal& unreal, const PlayerObjects& objects, const std::string& name, const std::vector<int64_t>& a,
                        const Log& log);
    struct AnimalResearch {
        ObjectRef mesh, animClass, body, instance;
        float meshOffset = 0, meshYaw = 0;
        std::vector<ObjectRef> animations, spawned;
        std::vector<uintptr_t> variables;  // fields of the animation blueprint
        Function setClass;                 // SkeletalMeshComponent.SetAnimInstanceClass
    } animal_;
    std::vector<std::pair<std::string, std::vector<int64_t>>> modelOrders_;
    struct ModelResearch {
        bool ready = false;
        uintptr_t meshClass = 0, rendering = 0;
        Function section, importBuffer, dynamic, setTexture, collide;
        std::vector<ObjectRef> materials, spawned;
        Function spawnObject;           // GameplayStatics.SpawnObject
        uintptr_t skeletalMeshClass = 0;
        Function hide, solid;            // Actor.SetActorHiddenInGame, PrimitiveComponent.SetCollisionEnabled
        std::vector<ObjectRef> hidden;   // the game's actors model.world hid
        std::vector<ObjectRef> unsolid;  // the landscape's collision components model.world turned off
    } model_;
#endif

    void LoadAnimations(Unreal& unreal, uintptr_t mesh, bool womanMoves, const Log& log);
    void Animate(Unreal& unreal, Avatar& avatar, const MoveState& state, const Log& log);
    bool Spawn(Unreal& unreal, const PlayerObjects& objects, const Remote& remote, Avatar* out, const Log& log);
    // ---- animals (shared/creatures.h): the game's mesh and the animations of its walking, no game animal behind ----
    bool SpawnCreature(Unreal& unreal, const PlayerObjects& objects, const Creature& creature, const Remote& remote,
                       Avatar* out, const Log& log);
    void AnimateCreature(Unreal& unreal, Avatar& avatar, const MoveState& state, bool dead);
    // A rider (PlayerLook.mount): sits on the animal and plays the game's rider animations, as fast as the animal goes.
    void AnimateRider(Unreal& unreal, Avatar& avatar, const MoveState& state, const Creature& horse, const Log& log);
    std::map<std::string, std::array<ObjectRef, 4>> riderAnimations_;  // by creature key: sits, walks, trots, gallops
    std::map<std::string, std::array<ObjectRef, 4>> creatureAnimations_;  // by key: stands, walks, trots, runs
    bool SpawnCopy(Unreal& unreal, const PlayerObjects& objects, const MoveState& state, Avatar* out, const Log& log);
    // A new actor of the class at that place, without collision.
    uintptr_t SpawnActor(Unreal& unreal, uintptr_t world, uintptr_t actorClass, const MoveState& state, const Log& log);
    uintptr_t SpawnPart(Unreal& unreal, uintptr_t world, uintptr_t sourceComponent, const MoveState& state, uintptr_t* component,
                        const Log& log);
    // An actor that shows `mesh`, with the mesh's own materials.
    uintptr_t SpawnMesh(Unreal& unreal, uintptr_t world, uintptr_t mesh, const MoveState& state, uintptr_t* component,
                        const Log& log);
    void Follow(Unreal& unreal, uintptr_t actor, uintptr_t component, uintptr_t body, const char* what, const Log& log);
    void FollowPose(Unreal& unreal, const Avatar& avatar, uintptr_t component);  // takes the poseable body's pose, if any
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

    // carrying: the game's poseable mesh, which an animated body cannot be turned into, so it copies the animated one
    uintptr_t poseableClass_ = 0;  // 0 = the game has none: the arm hangs
    Function addComponent_, copyPose_, getBone_, setBone_, setVisible_, isVisible_;
    uint64_t boneSpine_ = 0, boneUpper_ = 0, boneFore_ = 0, boneHand_ = 0;  // FNames of spine_03, upperarm_r, lowerarm_r1, hand_r
    CarryTuning tuning_;
    BowTuning bow_;
    bool forcedSwing_ = false;  // research: the blow is held by hand (carry.swing)
    uint64_t gripSocket_ = 0;   // the socket the game holds a weapon by
    bool forcedBow_ = false;  // research: the draw is set by hand (carry.bow)
    uint64_t boneUpperL_ = 0, boneForeL_ = 0, boneHandL_ = 0, socketLeft_ = 0;  // FNames of upperarm_l, lowerarm_l1, hand_l, Socket_LeftHand
    uint64_t bonePelvis_ = 0, boneEyes_ = 0;  // FNames of pelvis, head
    uint32_t tuningRevision_ = 1;
    struct OwnCarry {
        std::string item;
        uint8_t count = 0;
        std::vector<ObjectRef> logs;
        ObjectRef mesh;      // the body they are on
        bool dirty = true;   // to be made anew
        uint32_t tuned = 0;
        ULONGLONG nextTry = 0;
        Avatar pose;         // the poseable body that holds the arm up (see KeepOwnPose)
        int view = 1;        // what the owner sees: 0 the animated body, 1 the poseable one, 2 the poseable one only as the arms of the view
        float bowDraw = -1;  // see OwnBow
        bool bowAiming = false;
        float twist = 0;         // degrees: how far the upper body is turned from the way the body stands
        uint64_t twisted = 0;    // when `twist` was last moved
        bool sword = false;  // see OwnSword
        int fenceDir = -1;
        float fencePhase = 0;
        bool fenceBlock = false;
        Blade blade;
        bool donorSword = false;              // which weapon the donor is made for
        ULONGLONG poseTry = 0;
        ObjectRef donor, donorActor;     // see PoseFromDonor
        std::vector<std::string> worn;  // the server's models over the body ...
        Clothes clothes;                // ... as they were made
        bool clothesShown = true;       // whether they are drawn now (the game shows the body)
        ULONGLONG viewChecked = 0;
        bool outfitted = false;           // the game's clothes the server says ...
        std::vector<std::string> outfit;
        uint32_t outfitSaid = 1, outfitDone = 0;  // ... when they were said, and put on
        ULONGLONG outfitChecked = 0;
        std::string outfitProblem;        // said once
    } own_;
};

#ifdef MDMP_RESEARCH
void SetRiderSeat(float forward, float up);  // research: where riders sit (cm)
#endif

}  // namespace mdmp::game
