#include "research_building.h"

#ifdef MDMP_RESEARCH
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace mdmp::game {
namespace {

const char* const kBuildings[] = {"BP_Building_House_1", "BP_Building_House_2", "BP_Building_Smithy",
                                  "BP_Building_Well",    "BP_Building_Woodshed", "BP_Building_FoodStorage"};
const char* const kFolder = "/Game/Blueprints/Buildings/Buildings/";
// what the game says keeps a ghost from being placed (E_BuildingWarningType, by its values)
const char* const kWarnings[] = {"none",          "restricted area", "obstacle",      "on terrain",  "on water",
                                 "too uneven",    "in a cave",       "cost",          "size limit",  "too short",
                                 "upgrade",       "beyond the map",  "trap limit",    "building limit",
                                 "pillar limit",  "village sign limit"};
const char* const kRows[] = {"House1", "House2", "Smithy1", "Well", "Woodshed1", "FoodStorage1"};  // of DT_ListOfBuildings
constexpr uint8_t kAlwaysSpawn = 1;  // ESpawnActorCollisionHandlingMethod::AlwaysSpawn
constexpr float kFeet = 90.0f;       // from the middle of a standing character down to the ground

struct Transform {  // FTransform
    float rotation[4];
    float translation[4];
    float scale[4];
};

std::string Text(const char* format, ...) {
    char text[600];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    return text;
}

int32_t Integer(Unreal& unreal, uintptr_t object, const char* property, size_t further = 0) {
    const int32_t at = unreal.PropertyOffset(object, property);
    int32_t value = -999;
    if (at >= 0) unreal.Read(object + at + further, &value, 4);
    return value;
}

int Flag(Unreal& unreal, uintptr_t object, const char* property) {
    bool value = false;
    return unreal.GetBool(object, property, &value) ? value : -1;
}

// one call of a function of the object's, found by its name; `fill` sets the inputs, `read` takes what came back
template <class Fill, class Read>
bool Run(Unreal& unreal, uintptr_t object, const char* name, Fill fill, Read read) {
    if (!object) return false;
    const Function description = unreal.Describe(unreal.FindFunction(object, name));
    Call call(description);
    fill(call);
    if (!call.Valid() || !unreal.Invoke(object, call)) return false;
    read(call);
    return true;
}

struct Place3 {
    float x = 0, y = 0, z = 0;
};

Place3 Where(Unreal& unreal, uintptr_t component) {
    Place3 at{};
    Run(unreal, component, "K2_GetComponentLocation", [](Call&) {}, [&](Call& c) { at = c.Get<Place3>("ReturnValue"); });
    return at;
}

float TurnOf(Unreal& unreal, uintptr_t component) {  // the yaw in the world
    Place3 turn{0, -999, 0};  // pitch, yaw, roll
    Run(unreal, component, "K2_GetComponentRotation", [](Call&) {}, [&](Call& c) { turn = c.Get<Place3>("ReturnValue"); });
    return turn.y;
}

int ByteOf(Unreal& unreal, uintptr_t component, const char* function, int channel = -1) {
    uint8_t value = 255;
    Run(unreal, component, function,
        [&](Call& c) {
            if (channel >= 0) c.Set("Channel", static_cast<uint8_t>(channel));
        },
        [&](Call& c) { value = c.Get<uint8_t>("ReturnValue"); });
    return value;
}

std::string Collision(Unreal& unreal, uintptr_t component) {
    bool simulates = false;
    Run(unreal, component, "IsSimulatingPhysics", [](Call& c) { c.Set("BoneName", uint64_t{0}); },
        [&](Call& c) { simulates = c.Get<bool>("ReturnValue"); });
    return Text("simulates=%d enabled=%d channel=%d, answers WorldDynamic=%d Pawn=%d PhysicsBody=%d", simulates,
                ByteOf(unreal, component, "GetCollisionEnabled"), ByteOf(unreal, component, "GetCollisionObjectType"),
                ByteOf(unreal, component, "GetCollisionResponseToChannel", 1),
                ByteOf(unreal, component, "GetCollisionResponseToChannel", 2),
                ByteOf(unreal, component, "GetCollisionResponseToChannel", 5));
}

}  // namespace

uintptr_t BuildingResearch::NearestDoor(Unreal& unreal, float x, float y, float z) {
    uintptr_t best = 0;
    float least = 1e12f;
    for (const uintptr_t one : unreal.FindSubclassInstances("BP_FurnitureActivity_Door_A_C")) {
        const Place3 at = Where(unreal, unreal.Member(one, "Door"));
        const float away = (at.x - x) * (at.x - x) + (at.y - y) * (at.y - y) + (at.z - z) * (at.z - z);
        if (away < least) least = away, best = one;
    }
    return best;
}

void BuildingResearch::Doors(Unreal& unreal, const LocalPlayer& player, const Log& log) {
    int listed = 0;
    const auto doors = unreal.FindSubclassInstances("BP_FurnitureActivity_Door_A_C");
    for (const uintptr_t one : doors) {
        const uintptr_t leaf = unreal.Member(one, "Door"), hinge = unreal.Member(one, "Hinge");
        const Place3 at = Where(unreal, leaf), pin = Where(unreal, hinge);
        const float dx = at.x - player.x, dy = at.y - player.y;
        if (dx * dx + dy * dy > 3000.0f * 3000.0f || listed >= 6) continue;
        listed++;
        Place3 origin{}, extent{};
        Run(unreal, one, "GetActorBounds",
            [](Call& c) { c.Set("bOnlyCollidingComponents", false); },
            [&](Call& c) { origin = c.Get<Place3>("Origin"), extent = c.Get<Place3>("BoxExtent"); });
        log(Text("door %d: %s leaf at %.0f %.0f %.0f yaw %.1f, hinge at %.0f %.0f %.0f yaw %.1f; bounds %.0f %.0f %.0f +- "
                 "%.0f %.0f %.0f",
                 listed, unreal.ClassName(one).c_str(), at.x, at.y, at.z, TurnOf(unreal, leaf), pin.x, pin.y, pin.z,
                 TurnOf(unreal, hinge), origin.x, origin.y, origin.z, extent.x, extent.y, extent.z));
        log(Text("door %d: leaf %s", listed, Collision(unreal, leaf).c_str()));
    }
    log(Text("door: %d within 30 m, %zu in the world; player at %.0f %.0f %.0f", listed, doors.size(), player.x, player.y,
             player.z));
}

void BuildingResearch::Pusher(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, int channel,
                              const Log& log) {
    if (unreal.Alive(pusher_)) {
        Destroy(unreal, pusher_.object);
        pusher_ = ObjectRef{};
    }
    const uintptr_t own = unreal.Member(objects.pawn, "CapsuleComponent");
    float radius = 30, half = 90;
    unreal.GetFloat(own, "CapsuleRadius", &radius);
    unreal.GetFloat(own, "CapsuleHalfHeight", &half);
    log(Text("pusher: the character's capsule %.0f x %.0f, %s", radius, half, Collision(unreal, own).c_str()));
    const uintptr_t door = NearestDoor(unreal, player.x, player.y, player.z);
    const int doors = door ? ByteOf(unreal, unreal.Member(door, "Door"), "GetCollisionObjectType") : 5;
    const uintptr_t actorClass = unreal.FindObjects({{"TriggerCapsule", "/Script/Engine"}})[0];
    if (!actorClass) return log("pusher: the engine has no TriggerCapsule");
    Transform where{{0, 0, 0, 1}, {player.x, player.y, player.z, 0}, {1, 1, 1, 0}};
    Call begin(begin_);
    begin.Set("WorldContextObject", objects.world).Set("ActorClass", actorClass).Set("SpawnTransform", where)
        .Set("CollisionHandlingOverride", kAlwaysSpawn);
    if (!unreal.Invoke(statics_, begin)) return log("pusher: spawning was refused");
    const uintptr_t actor = begin.Get<uintptr_t>("ReturnValue");
    Call finish(finish_);
    finish.Set("Actor", actor).Set("SpawnTransform", where);
    if (!actor || !unreal.Invoke(statics_, finish)) return log("pusher: it did not begin");
    pusher_ = unreal.Reference(actor);
    const uintptr_t body = unreal.Member(actor, "CollisionComponent");
    const auto nothing = [](Call&) {};
    const bool moves = Run(unreal, body, "SetMobility", [](Call& c) { c.Set("NewMobility", uint8_t{2}); }, nothing);
    const bool sized = Run(unreal, body, "SetCapsuleSize",
                           [&](Call& c) { c.Set("InRadius", radius).Set("InHalfHeight", half).Set("bUpdateOverlaps", false); },
                           nothing);
    const bool typed = Run(unreal, body, "SetCollisionObjectType",
                           [&](Call& c) { c.Set("Channel", static_cast<uint8_t>(channel)); }, nothing);
    const bool deaf = Run(unreal, body, "SetCollisionResponseToAllChannels",
                          [](Call& c) { c.Set("NewResponse", uint8_t{0}); }, nothing);
    const bool hears = Run(unreal, body, "SetCollisionResponseToChannel",
                           [&](Call& c) { c.Set("Channel", static_cast<uint8_t>(doors)).Set("NewResponse", uint8_t{2}); },
                           nothing);
    const bool solid = Run(unreal, body, "SetCollisionEnabled", [](Call& c) { c.Set("NewType", uint8_t{3}); }, nothing);
    log(Text("pusher: %s made; mobility %d size %d channel %d ignore %d block %d (channel %d) enabled %d; now %s",
             unreal.ClassName(actor).c_str(), moves, sized, typed, deaf, hears, doors, solid,
             Collision(unreal, body).c_str()));
}

void BuildingResearch::Push(Unreal& unreal, const LocalPlayer& player, float distance, uint64_t time, const Log& log) {
    if (!unreal.Alive(pusher_)) return log("pusher: there is none (do building.pusher 2)");
    const float turn = player.yaw * 3.14159265f / 180;
    from_[0] = player.x, from_[1] = player.y, from_[2] = player.z;
    along_[0] = std::cos(turn), along_[1] = std::sin(turn);
    pushDistance_ = distance;
    pushTime_ = std::max<uint64_t>(time, 100);
    const uintptr_t door = NearestDoor(unreal, player.x + along_[0] * distance / 2, player.y + along_[1] * distance / 2,
                                       player.z);
    door_ = door ? unreal.Reference(door) : ObjectRef{};
    doorYaw_ = door ? TurnOf(unreal, unreal.Member(door, "Door")) : 0;
    pushStart_ = GetTickCount64();
    pushSaid_ = 0;
    log(Text("push: from %.0f %.0f %.0f, %.0f cm along yaw %.0f in %llu ms; door yaw now %.1f", from_[0], from_[1], from_[2],
             distance, player.yaw, pushTime_, doorYaw_));
}

void BuildingResearch::PushTick(Unreal& unreal, const LocalPlayer& player, const Log& log) {
    if (!pushStart_) return;
    const uint64_t passed = GetTickCount64() - pushStart_;
    if (!unreal.Alive(pusher_)) {
        pushStart_ = 0;
        return log("push: the capsule is gone");
    }
    bool moved = true;
    if (passed <= pushTime_ + 100) {
        const float part = std::min(1.0f, static_cast<float>(passed) / static_cast<float>(pushTime_));
        const Place3 to{from_[0] + along_[0] * pushDistance_ * part, from_[1] + along_[1] * pushDistance_ * part, from_[2]};
        // not a teleport: the body is moved there, and what it meets on the way is pushed
        moved = Run(unreal, pusher_.object, "K2_SetActorLocation",
                    [&](Call& c) { c.Set("NewLocation", to).Set("bSweep", false).Set("bTeleport", false); }, [](Call&) {});
    }
    if (passed < pushSaid_ + 250 && moved) return;
    pushSaid_ = passed;
    const Place3 at = Where(unreal, unreal.Member(pusher_.object, "CollisionComponent"));
    const float now = unreal.Alive(door_) ? TurnOf(unreal, unreal.Member(door_.object, "Door")) : 0;
    float swung = now - doorYaw_;
    while (swung > 180) swung -= 360;
    while (swung < -180) swung += 360;
    log(Text("push: %4llu ms capsule at %.0f %.0f%s; door yaw %.1f (swung %.1f); player at %.0f %.0f", passed, at.x, at.y,
             moved ? "" : " (not moved)", now, swung, player.x, player.y));
    if (passed > pushTime_ + 6000 || !moved) pushStart_ = 0;
}

void BuildingResearch::WatchTick(Unreal& unreal, const LocalPlayer& player, const Log& log) {
    if (!watchUntil_) return;
    const uint64_t now = GetTickCount64();
    if (now > watchUntil_ || !unreal.Alive(watchedDoor_)) {
        watchUntil_ = 0;
        return log(Text("watch: over; the door swung at most %.1f", watchMost_));
    }
    const float yaw = TurnOf(unreal, unreal.Member(watchedDoor_.object, "Door"));
    float swung = yaw - watchStart_;
    while (swung > 180) swung -= 360;
    while (swung < -180) swung += 360;
    if (std::fabs(swung) > std::fabs(watchMost_)) watchMost_ = swung;
    if (std::fabs(yaw - watchYaw_) < 3 || now < watchSaid_ + 200) return;
    watchYaw_ = yaw;
    watchSaid_ = now;
    log(Text("watch: door yaw %.1f (swung %.1f); player at %.0f %.0f", yaw, swung, player.x, player.y));
}

bool BuildingResearch::Prepare(Unreal& unreal, const Log& log) {
    if (statics_) return true;
    std::string why;
    if (!data_.Prepare(unreal, &why)) {
        log("building: " + why);
        return false;
    }
    const auto found = unreal.FindObjects({{"Default__GameplayStatics", "/Script/Engine"},
                                           {"BeginDeferredActorSpawnFromClass", "GameplayStatics"},
                                           {"FinishSpawningActor", "GameplayStatics"}});
    begin_ = unreal.Describe(found[1]);
    finish_ = unreal.Describe(found[2]);
    if (!found[0] || !begin_.object || !finish_.object) {
        log("building: the game has no way to create actors");
        return false;
    }
    statics_ = found[0];
    return true;
}

void BuildingResearch::Describe(Unreal& unreal, uintptr_t actor, const char* when, const Log& log) {
    uint8_t owner = 255;
    if (const int32_t at = unreal.PropertyOffset(actor, "Ownership"); at >= 0) unreal.Read(actor + at, &owner, 1);
    log(Text("building %s (%s): %s ghost=%d atBeginning=%d base=%d frame=%d constructed=%d modules=%d (built %d, "
             "unbuilt %d) baseModule=%d frameModule=%d furniture=%d owner=%d level=%d visible=%d",
             unreal.ClassName(actor).c_str(), when, unreal.ObjectName(actor).c_str(), Flag(unreal, actor, "Ghost"),
             Flag(unreal, actor, "BuildAtTheBeginning"), Flag(unreal, actor, "BaseConstructed"),
             Flag(unreal, actor, "FrameConstructed"), Flag(unreal, actor, "BuildingConstructed"),
             Integer(unreal, actor, "BuildingModules", 8), Integer(unreal, actor, "NumberOfConstructedModules"),
             Integer(unreal, actor, "NumberOfUnconstructedModules"), unreal.Member(actor, "BuildingBaseModule") != 0,
             unreal.Member(actor, "BuildingFrameModule") != 0, Integer(unreal, actor, "FurnitureActors", 8), owner,
             Integer(unreal, actor, "CurrentBuildingLevel"), Flag(unreal, actor, "BuildingVisible")));
    std::string hung;
    for (const uintptr_t one : Furniture(unreal, actor)) hung += " " + unreal.ClassName(one);
    log("building: hung on it:" + (hung.empty() ? std::string(" nothing") : hung));
}

void BuildingResearch::Spawn(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, int which,
                             float distance, int level, float height, bool ghost, const Log& log) {
    const std::string name = kBuildings[which];
    const uintptr_t actorClass = data_.LoadClass(unreal, kFolder + name);
    if (!actorClass) return log("building: the class " + name + " cannot be loaded");
    const float turn = player.yaw * 3.14159265f / 180;
    Transform where{{0, 0, std::sin(turn / 2), std::cos(turn / 2)},
                    {player.x + std::cos(turn) * distance, player.y + std::sin(turn) * distance,
                     height != 0 ? height : player.z - kFeet, 0},
                    {1, 1, 1, 0}};
    const uint64_t started = GetTickCount64();
    Call begin(begin_);
    begin.Set("WorldContextObject", objects.world).Set("ActorClass", actorClass).Set("SpawnTransform", where)
        .Set("CollisionHandlingOverride", kAlwaysSpawn);
    if (!unreal.Invoke(statics_, begin)) return log("building: BeginDeferredActorSpawnFromClass was refused or failed");
    const uintptr_t actor = begin.Get<uintptr_t>("ReturnValue");
    if (!actor) return log("building: the game did not create an actor");
    // as the game's own villages' buildings are set up: built from the start, no ghost, its trees left alone. Ownership 0
    // is the player's (what the game's own ghost has); a building made this way is still in none of the game's lists
    const bool set = (ghost || (unreal.SetBool(actor, "BuildAtTheBeginning", true) &&
                                unreal.SetBool(actor, "Ghost", false))) &&
                     unreal.SetBool(actor, "IgnoreFoliageRemoval", true) && unreal.SetBool(actor, "Destroyable", false);
    const uint8_t players = 0;
    if (const int32_t at = unreal.PropertyOffset(actor, "Ownership"); at >= 0) unreal.Write(actor + at, &players, 1);
    if (const int32_t at = unreal.PropertyOffset(actor, "OverrideInitialModulesLevel"); at >= 0)
        unreal.Write(actor + at, &level, 4);
    if (!set) log("building: not every setting could be written");
    Describe(unreal, actor, "before it begins", log);
    Call finish(finish_);
    finish.Set("Actor", actor).Set("SpawnTransform", where);
    if (!unreal.Invoke(statics_, finish)) return log("building: FinishSpawningActor was refused or failed");
    spawned_.push_back(unreal.Reference(actor));
    log(Text("building: %s spawned at %.0f %.0f %.0f yaw %.0f in %llu ms", name.c_str(), where.translation[0],
             where.translation[1], where.translation[2], player.yaw, GetTickCount64() - started));
    Describe(unreal, actor, "as it began", log);
}

void BuildingResearch::Build(Unreal& unreal, uintptr_t actor, const Log& log) {
    for (const char* function : {"GenerateBuildingBase", "GenerateBuildingFrame", "GenerateBuildingModules"}) {
        const Function description = unreal.Describe(unreal.FindFunction(actor, function));
        Call call(description);
        call.Set("Init", true);  // the rest stays false, and the list of loaded modules empty
        const bool done = call.Valid() && unreal.Invoke(actor, call);
        log(std::string("building: ") + function + (done ? " done" : " refused"));
        if (!done) return;
    }
    Describe(unreal, actor, "generated", log);
}

void BuildingResearch::Stage(Unreal& unreal, uintptr_t building, int count, bool built, const Log& log) {
    const int32_t at = unreal.PropertyOffset(building, "BuildingModules");
    if (at < 0) return log("building: it has no list of modules");
    const uintptr_t data = unreal.Pointer(building + at);
    int32_t modules = 0;
    unreal.Read(building + at + 8, &modules, 4);
    const char* function = built ? "ConstructedModule" : "UnconstructedModule";
    int done = 0;
    for (int32_t i = 0; data && i < std::min({modules, count, 64}); i++) {
        const uintptr_t module = unreal.Pointer(data + 8 * i);
        const Function description = unreal.Describe(unreal.FindFunction(module, function));
        Call call(description);  // load, Upgrade and SpawnFX stay false
        if (call.Valid() && unreal.Invoke(module, call)) {
            done++;
            log("building: " + unreal.ClassName(module) + " " + function + " -> constructed=" +
                std::to_string(Flag(unreal, module, "Constructed")));
        }
    }
    log(Text("building: %s on %d of %d modules", function, done, modules));
}

void BuildingResearch::Hide(Unreal& unreal, uintptr_t building, int count, bool hidden, const Log& log) {
    const int32_t at = unreal.PropertyOffset(building, "BuildingModules");
    if (at < 0) return log("building: it has no list of modules");
    const uintptr_t data = unreal.Pointer(building + at);
    int32_t modules = 0;
    unreal.Read(building + at + 8, &modules, 4);
    const std::vector<uintptr_t> hung = Furniture(unreal, building);
    int done = 0;
    for (int32_t i = 0; data && i < std::min({modules, count, 64}); i++) {
        const uintptr_t module = unreal.Pointer(data + 8 * i);
        if (hidden)
            for (const uintptr_t one : hung) {
                const uintptr_t root = unreal.Member(one, "RootComponent");
                const uintptr_t parent = root ? unreal.Member(root, "AttachParent") : 0;
                if (parent && unreal.Pointer(parent + 0x20) == module) Destroy(unreal, one);
            }
        const Function hide = unreal.Describe(unreal.FindFunction(module, "SetActorHiddenInGame"));
        const Function pass = unreal.Describe(unreal.FindFunction(module, "SetActorEnableCollision"));
        Call unseen(hide), passable(pass);
        unseen.Set("bNewHidden", hidden);
        passable.Set("bNewActorEnableCollision", !hidden);
        if (unseen.Valid() && passable.Valid() && unreal.Invoke(module, unseen) && unreal.Invoke(module, passable)) done++;
    }
    log(Text("building: %d of %d modules %s", done, modules, hidden ? "hidden" : "shown"));
}

std::vector<uintptr_t> BuildingResearch::Furniture(Unreal& unreal, uintptr_t building) {
    std::vector<uintptr_t> modules{unreal.Member(building, "BuildingBaseModule"),
                                   unreal.Member(building, "BuildingFrameModule")};
    if (const int32_t at = unreal.PropertyOffset(building, "BuildingModules"); at >= 0) {
        const uintptr_t data = unreal.Pointer(building + at);
        int32_t count = 0;
        unreal.Read(building + at + 8, &count, 4);
        for (int32_t i = 0; data && i < std::clamp(count, 0, 256); i++) modules.push_back(unreal.Pointer(data + 8 * i));
    }
    std::vector<uintptr_t> out;
    for (const uintptr_t furniture : unreal.FindSubclassInstances("BP_MasterFurniture_C")) {
        const uintptr_t root = unreal.Member(furniture, "RootComponent");
        const uintptr_t parent = root ? unreal.Member(root, "AttachParent") : 0;
        const uintptr_t owner = parent ? unreal.Pointer(parent + 0x20) : 0;  // UObject::OuterPrivate: its actor
        if (owner && std::find(modules.begin(), modules.end(), owner) != modules.end()) out.push_back(furniture);
    }
    return out;
}

bool BuildingResearch::Destroy(Unreal& unreal, uintptr_t actor) {
    const Function description = unreal.Describe(unreal.FindFunction(actor, "K2_DestroyActor"));
    Call call(description);
    return call.Valid() && unreal.Invoke(actor, call);
}

void BuildingResearch::Remove(Unreal& unreal, bool byTheGame, const Log& log) {
    while (!spawned_.empty() && !unreal.Alive(spawned_.back())) spawned_.pop_back();
    if (spawned_.empty()) return log("building: there is none to remove");
    const uintptr_t actor = spawned_.back().object;
    const char* function = byTheGame ? "DestroyBuilding" : "K2_DestroyActor";
    if (!byTheGame) {
        const uint64_t started = GetTickCount64();
        const std::vector<uintptr_t> hung = Furniture(unreal, actor);
        for (const uintptr_t one : hung) {
            const std::string kind = unreal.ClassName(one);
            log("building: " + kind + (Destroy(unreal, one) ? " destroyed with it" : " could not be destroyed"));
        }
        log(Text("building: %zu things hung on it (%llu ms)", hung.size(), GetTickCount64() - started));
    }
    const Function description = unreal.Describe(unreal.FindFunction(actor, function));
    Call call(description);
    if (byTheGame) call.Set("Cheat", true);
    const bool done = call.Valid() && unreal.Invoke(actor, call);
    log(std::string("building: ") + function + (done ? " done" : " refused"));
    if (done) spawned_.pop_back();
}

uintptr_t BuildingResearch::Ghost(Unreal& unreal, const PlayerObjects& objects) {
    const uintptr_t component = objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
    return component ? unreal.Member(component, "Ghost_Building") : 0;
}

void BuildingResearch::Place(Unreal& unreal, const PlayerObjects& objects, int which, const Log& log) {
    const uintptr_t component = objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
    if (!component) return log("building: the character has no building component");
    uintptr_t table = 0;
    for (const uintptr_t one : unreal.FindSubclassInstances("DataTable"))
        if (unreal.ObjectName(one) == "DT_ListOfBuildings") table = one;
    const uint64_t row = data_.MakeName(unreal, kRows[which]);
    if (!table || !row) return log("building: the game's table of buildings is not here");
    struct RowHandle {  // FDataTableRowHandle
        uintptr_t table;
        uint64_t row;
    };
    const Function spawn = unreal.Describe(unreal.FindFunction(component, "SpawnBuildingGhost"));
    Call call(spawn);
    call.Set("BuildingType", RowHandle{table, row}).Set("OverrideHousePreset", -1);
    const bool done = call.Valid() && unreal.Invoke(component, call);
    bool mode = false;
    unreal.GetBool(objects.pawn, "InBuildingMode", &mode);
    const uintptr_t ghost = Ghost(unreal, objects);
    log(Text("building: SpawnBuildingGhost %s %s; in building mode %d, ghost %s", kRows[which],
             done ? "done" : "refused", mode, ghost ? unreal.ClassName(ghost).c_str() : "none"));
    placing_ = ghost != 0;
    saidGhost_.clear();
}

void BuildingResearch::Tick(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log) {
    PushTick(unreal, player, log);
    WatchTick(unreal, player, log);
    if (!placing_) return;
    const uint64_t now = GetTickCount64();
    if (now - watched_ < 200) return;
    watched_ = now;
    const uintptr_t ghost = Ghost(unreal, objects);
    if (!ghost) {
        placing_ = false;
        return log("building: the ghost is gone");
    }
    const uintptr_t root = unreal.Member(ghost, "RootComponent");
    float place[3]{}, turn[3]{};
    if (const int32_t at = root ? unreal.PropertyOffset(root, "RelativeLocation") : -1; at >= 0)
        unreal.Read(root + at, place, sizeof(place));
    if (const int32_t at = root ? unreal.PropertyOffset(root, "RelativeRotation") : -1; at >= 0)
        unreal.Read(root + at, turn, sizeof(turn));
    const float dx = place[0] - player.x, dy = place[1] - player.y;
    // rounded, so that only a change is said
    uint8_t warning = 0;
    if (const int32_t at = unreal.PropertyOffset(ghost, "BuildingWarningType"); at >= 0) unreal.Read(ghost + at, &warning, 1);
    const std::string text = Text("placeable=%d (%s) at %.0f %.0f %.0f yaw %.0f, %.1f m from the character, %.0f cm above its feet",
                                  Flag(unreal, ghost, "Placeable"),
                                  warning < std::size(kWarnings) ? kWarnings[warning] : "?", std::round(place[0] / 20) * 20,
                                  std::round(place[1] / 20) * 20, std::round(place[2] / 10) * 10,
                                  std::round(turn[1] / 5) * 5, std::round(std::sqrt(dx * dx + dy * dy) / 50) / 2,
                                  std::round((place[2] - (player.z - kFeet)) / 20) * 20);
    if (text == saidGhost_ || now - said_ < 600) return;
    saidGhost_ = text;
    said_ = now;
    log("building ghost: " + text);
}

void BuildingResearch::Check(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const uintptr_t ghost = Ghost(unreal, objects);
    if (!ghost) return log("building: there is no ghost");
    const Function basement = unreal.Describe(unreal.FindFunction(ghost, "CheckBasementPlaceability"));
    Call ground(basement);
    if (basement.object && unreal.Invoke(ghost, ground))
        log(Text("building: CheckBasementPlaceability possible=%d min=%.1f", ground.Get<bool>("PlacementPossible"),
                 ground.Get<float>("Min")));
    else
        log("building: CheckBasementPlaceability refused");
    const Function obstruction = unreal.Describe(unreal.FindFunction(ghost, "CheckObstruction"));
    Call things(obstruction);
    if (obstruction.object && unreal.Invoke(ghost, things))
        log(Text("building: CheckObstruction can be placed=%d", things.Get<bool>("CanBePlaced?")));
    else
        log("building: CheckObstruction refused");
}

void BuildingResearch::Update(Unreal& unreal, const PlayerObjects& objects, bool whole, const Log& log) {
    const uintptr_t ghost = Ghost(unreal, objects);
    if (!ghost) return log("building: there is no ghost");
    const int before = Flag(unreal, ghost, "Placeable");
    const char* function = whole ? "UpdateGhost" : "UpdatePlacement";
    const Function description = unreal.Describe(unreal.FindFunction(ghost, function));
    Call call(description);
    if (whole)
        call.Set("CheckPlacement", true);
    else
        call.Set("DeltaTime", 0.016f);
    const bool done = call.Valid() && unreal.Invoke(ghost, call);
    log(Text("building: %s %s; placeable %d -> %d", function, done ? "done" : "refused", before,
             Flag(unreal, ghost, "Placeable")));
}

void BuildingResearch::Limit(Unreal& unreal, int limit, const Log& log) {
    const auto managers = unreal.FindInstances("BP_VillageManager_C");
    if (managers.empty()) return log("building: there is no village manager");
    const uintptr_t manager = managers.front();
    for (const char* stage : {"UnlockedVillageStage", "CurrentVillageStage"}) {
        const uintptr_t field = unreal.FieldOf(unreal.Pointer(manager + 0x10), stage);  // 0x10: UObject's class
        const uintptr_t structure = field ? unreal.FieldStruct(field) : 0;
        const uintptr_t inner = structure ? unreal.FieldOf(structure, "BuildingLimit") : 0;
        if (!inner || unreal.FieldSize(inner) != 4) {
            log(std::string("building: ") + stage + " has no BuildingLimit");
            continue;
        }
        const uintptr_t at = manager + unreal.FieldOffset(field) + unreal.FieldOffset(inner);
        int32_t before = -1;
        unreal.Read(at, &before, 4);
        const bool written = unreal.Write(at, &limit, 4);
        log(Text("building: %s.BuildingLimit %d -> %d %s", stage, before, limit, written ? "written" : "not written"));
    }
}

void BuildingResearch::Stop(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const Function destroy = unreal.Describe(unreal.FindFunction(objects.pawn, "DestroyBuildingGhostServer"));
    Call gone(destroy);
    log(std::string("building: DestroyBuildingGhostServer ") +
        (gone.Valid() && unreal.Invoke(objects.pawn, gone) ? "done" : "refused"));
    const Function mode = unreal.Describe(unreal.FindFunction(objects.pawn, "SetInBuildingMode"));
    Call off(mode);
    off.Set("Active", false);
    const bool done = off.Valid() && unreal.Invoke(objects.pawn, off);
    bool still = false;
    unreal.GetBool(objects.pawn, "InBuildingMode", &still);
    log(Text("building: SetInBuildingMode(false) %s; in building mode %d, ghost %d", done ? "done" : "refused", still,
             Ghost(unreal, objects) != 0));
    placing_ = false;
}

void BuildingResearch::Order(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects,
                             const std::string& name, const std::vector<int64_t>& arguments, const Log& log) {
    if (!Prepare(unreal, log)) return;
    const int first = arguments.empty() ? 0 : static_cast<int>(arguments[0]);
    if (name == "spawn") {
        const int which = std::clamp(first, 0, static_cast<int>(std::size(kBuildings)) - 1);
        const float distance = arguments.size() > 1 ? static_cast<float>(arguments[1]) : 700.0f;
        const int level = arguments.size() > 2 ? std::clamp(static_cast<int>(arguments[2]), -1, 2) : -1;
        const float height = arguments.size() > 3 ? static_cast<float>(arguments[3]) : 0.0f;
        Spawn(unreal, player, objects, which, distance, level, height, false, log);
    } else if (name == "ghost") {
        const int which = std::clamp(first, 0, static_cast<int>(std::size(kBuildings)) - 1);
        const float distance = arguments.size() > 1 ? static_cast<float>(arguments[1]) : 700.0f;
        const float height = arguments.size() > 2 ? static_cast<float>(arguments[2]) : 0.0f;
        Spawn(unreal, player, objects, which, distance, -1, height, true, log);
    } else if (name == "place") {
        Place(unreal, objects, std::clamp(first, 0, static_cast<int>(std::size(kRows)) - 1), log);
    } else if (name == "turn") {
        const uintptr_t ghost = Ghost(unreal, objects);
        log(std::string("building: BuildingRotation ") +
            (ghost && unreal.SetFloat(ghost, "BuildingRotation", static_cast<float>(first)) ? "set" : "not set"));
    } else if (name == "check") {
        Check(unreal, objects, log);
    } else if (name == "update") {
        Update(unreal, objects, first != 0, log);
    } else if (name == "limit") {
        Limit(unreal, std::clamp(first, 0, 100000), log);
    } else if (name == "stop") {
        Stop(unreal, objects, log);
    } else if (name == "hide") {
        while (!spawned_.empty() && !unreal.Alive(spawned_.back())) spawned_.pop_back();
        if (spawned_.empty()) return log("building: there is none");
        Hide(unreal, spawned_.back().object, first, arguments.size() > 1 && arguments[1] != 0, log);
    } else if (name == "unbuild" || name == "rebuild") {
        while (!spawned_.empty() && !unreal.Alive(spawned_.back())) spawned_.pop_back();
        if (spawned_.empty()) return log("building: there is none");
        Stage(unreal, spawned_.back().object, first, name == "rebuild", log);
        Describe(unreal, spawned_.back().object, name.c_str(), log);
    } else if (name == "look") {
        size_t alive = 0;
        for (const ObjectRef& one : spawned_)
            if (unreal.Alive(one)) {
                Describe(unreal, one.object, "now", log);
                alive++;
            }
        log(Text("building: %zu of mine in the world; %zu buildings in all", alive,
                 unreal.FindSubclassInstances("BP_MasterBuilding_C").size()));
    } else if (name == "build") {
        while (!spawned_.empty() && !unreal.Alive(spawned_.back())) spawned_.pop_back();
        if (spawned_.empty()) return log("building: there is none to build");
        Build(unreal, spawned_.back().object, log);
    } else if (name == "remove") {
        Remove(unreal, first != 0, log);
    } else if (name == "doors") {
        Doors(unreal, player, log);
    } else if (name == "pusher") {
        Pusher(unreal, player, objects, std::clamp(first, 0, 31), log);
    } else if (name == "push") {
        const int time = arguments.size() > 1 ? std::clamp(static_cast<int>(arguments[1]), 100, 30000) : 2000;
        Push(unreal, player, static_cast<float>(std::clamp(first, -2000, 2000)), static_cast<uint64_t>(time), log);
    } else if (name == "watch") {
        const uintptr_t door = NearestDoor(unreal, player.x, player.y, player.z);
        if (!door) return log("watch: there is no door");
        watchedDoor_ = unreal.Reference(door);
        watchStart_ = watchYaw_ = TurnOf(unreal, unreal.Member(door, "Door"));
        watchMost_ = 0;
        watchUntil_ = GetTickCount64() + static_cast<uint64_t>(std::clamp(first, 1000, 600000));
        log(Text("watch: door yaw %.1f", watchStart_));
    } else if (name == "nopusher") {
        if (unreal.Alive(pusher_)) Destroy(unreal, pusher_.object);
        pusher_ = ObjectRef{};
        log("pusher: gone");
    } else {
        log("order building." + name + " is not known");
    }
}

}  // namespace mdmp::game
#endif
