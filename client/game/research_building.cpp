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

}  // namespace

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
    // as the game's own villages' buildings are set up: built from the start, no ghost, its trees left alone, nobody's
    const bool set = (ghost || (unreal.SetBool(actor, "BuildAtTheBeginning", true) &&
                                unreal.SetBool(actor, "Ghost", false))) &&
                     unreal.SetBool(actor, "IgnoreFoliageRemoval", true) && unreal.SetBool(actor, "Destroyable", false);
    const uint8_t nobody = 0;
    if (const int32_t at = unreal.PropertyOffset(actor, "Ownership"); at >= 0) unreal.Write(actor + at, &nobody, 1);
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
    } else {
        log("order building." + name + " is not known");
    }
}

}  // namespace mdmp::game
#endif
