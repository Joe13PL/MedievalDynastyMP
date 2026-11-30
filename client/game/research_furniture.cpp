#include "research_furniture.h"

#ifdef MDMP_RESEARCH
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mdmp::game {
namespace {

// of DT_ListOfFurniture: a chest, a bed, a table, a campfire (a workshop), a workbench, a shelf (hangs on a wall)
const char* const kFurniture[] = {"SimpleChest",      "SimpleBed",     "SimpleWoodenTable",
                                  "SimpleCampfire",   "WoodworkingTable", "Shelf_A"};
const char* const kWarnings[] = {"none",          "restricted area", "obstacle",      "on terrain",  "on water",
                                 "too uneven",    "in a cave",       "cost",          "size limit",  "too short",
                                 "upgrade",       "beyond the map",  "trap limit",    "building limit",
                                 "pillar limit",  "village sign limit"};
constexpr uint8_t kAlwaysSpawn = 1;
constexpr float kFeet = 90.0f;

struct Transform {  // FTransform
    float rotation[4];
    float translation[4];
    float scale[4];
};
struct RowHandle {  // FDataTableRowHandle
    uintptr_t table;
    uint64_t row;
};

std::string Text(const char* format, ...) {
    char text[600];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    return text;
}

int Flag(Unreal& unreal, uintptr_t object, const char* property) {
    bool value = false;
    return unreal.GetBool(object, property, &value) ? value : -1;
}

int Byte(Unreal& unreal, uintptr_t object, const char* property) {
    const int32_t at = unreal.PropertyOffset(object, property);
    uint8_t value = 255;
    if (at >= 0) unreal.Read(object + at, &value, 1);
    return value;
}

bool Place3(Unreal& unreal, uintptr_t actor, float* place, float* turn) {
    const uintptr_t root = unreal.Member(actor, "RootComponent");
    const int32_t at = root ? unreal.PropertyOffset(root, "RelativeLocation") : -1;
    const int32_t rotation = root ? unreal.PropertyOffset(root, "RelativeRotation") : -1;
    return at >= 0 && rotation >= 0 && unreal.Read(root + at, place, 12) && unreal.Read(root + rotation, turn, 12);
}

const char* Warning(int value) {
    return value >= 0 && value < static_cast<int>(std::size(kWarnings)) ? kWarnings[value] : "?";
}

}  // namespace

bool FurnitureResearch::Prepare(Unreal& unreal, const Log& log) {
    if (statics_) return true;
    std::string why;
    if (!data_.Prepare(unreal, &why)) {
        log("furniture: " + why);
        return false;
    }
    const auto found = unreal.FindObjects({{"Default__GameplayStatics", "/Script/Engine"},
                                           {"BeginDeferredActorSpawnFromClass", "GameplayStatics"},
                                           {"FinishSpawningActor", "GameplayStatics"}});
    begin_ = unreal.Describe(found[1]);
    finish_ = unreal.Describe(found[2]);
    if (!found[0] || !begin_.object || !finish_.object) {
        log("furniture: the game has no way to create actors");
        return false;
    }
    statics_ = found[0];
    return true;
}

uintptr_t FurnitureResearch::Table(Unreal& unreal) {
    if (unreal.Alive(table_)) return table_.object;
    uintptr_t table = data_.Load(unreal, "/Game/Blueprints/DataTables/DT_ListOfFurniture");
    if (!table || unreal.ClassName(table) != "DataTable")
        for (const uintptr_t one : unreal.FindSubclassInstances("DataTable"))
            if (unreal.ObjectName(one) == "DT_ListOfFurniture") table = one;
    if (table) table_ = unreal.Reference(table);
    return table;
}

uintptr_t FurnitureResearch::Component(Unreal& unreal, const PlayerObjects& objects) {
    return objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
}

uintptr_t FurnitureResearch::Ghost(Unreal& unreal, const PlayerObjects& objects) {
    const uintptr_t component = Component(unreal, objects);
    return component ? unreal.Member(component, "Ghost_Furniture") : 0;
}

std::string FurnitureResearch::RowOf(Unreal& unreal, uintptr_t furniture) {
    const int32_t at = unreal.PropertyOffset(furniture, "Furniture");  // FDataTableRowHandle
    return at >= 0 ? unreal.NameAt(furniture + at + 8) : std::string();
}

void FurnitureResearch::Describe(Unreal& unreal, uintptr_t actor, const char* when, const Log& log) {
    float place[3]{}, turn[3]{};
    Place3(unreal, actor, place, turn);
    const uintptr_t module = unreal.Member(actor, "Module Reference");
    const uintptr_t root = unreal.Member(actor, "RootComponent");
    const uintptr_t parent = root ? unreal.Member(root, "AttachParent") : 0;
    log(Text("furniture %s (%s) row=%s ghost=%d constructed=%d atBeginning=%d interactable=%d interior=%d owner=%d "
             "placeable=%d warning=%s module=%s attached=%s at %.0f %.0f %.0f yaw %.0f",
             unreal.ClassName(actor).c_str(), when, RowOf(unreal, actor).c_str(), Flag(unreal, actor, "Ghost"),
             Flag(unreal, actor, "Constructed"), Flag(unreal, actor, "BuildAtTheBeginning"),
             Flag(unreal, actor, "Interactable"), Flag(unreal, actor, "Interior"), Byte(unreal, actor, "Ownership"),
             Flag(unreal, actor, "Placeable"), Warning(Byte(unreal, actor, "BuildingWarningType")),
             module ? unreal.ClassName(module).c_str() : "none",
             parent ? unreal.ClassName(unreal.Pointer(parent + 0x20)).c_str() : "none", place[0], place[1], place[2],
             turn[1]));
}

void FurnitureResearch::Place(Unreal& unreal, const PlayerObjects& objects, int which, const Log& log) {
    const uintptr_t component = Component(unreal, objects);
    const uintptr_t table = Table(unreal);
    const uint64_t row = data_.MakeName(unreal, kFurniture[which]);
    if (!component || !table || !row) return log("furniture: no building component, table or name");
    const Function spawn = unreal.Describe(unreal.FindFunction(component, "SpawnFurnitureGhost"));
    Call call(spawn);
    call.Set("FurnitureType", RowHandle{table, row}).Set("Continue", false);
    const bool done = call.Valid() && unreal.Invoke(component, call);
    bool mode = false;
    unreal.GetBool(objects.pawn, "InBuildingMode", &mode);
    const uintptr_t ghost = Ghost(unreal, objects);
    log(Text("furniture: SpawnFurnitureGhost %s %s; in building mode %d, ghost %s", kFurniture[which],
             done ? "done" : "refused", mode, ghost ? unreal.ClassName(ghost).c_str() : "none"));
    placing_ = ghost != 0;
    saidGhost_.clear();
}

void FurnitureResearch::Tick(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log) {
    if (!placing_) return;
    const uint64_t now = GetTickCount64();
    if (now - watched_ < 200) return;
    watched_ = now;
    const uintptr_t ghost = Ghost(unreal, objects);
    if (!ghost) {
        placing_ = false;
        return log("furniture: the ghost is gone");
    }
    float place[3]{}, turn[3]{};
    Place3(unreal, ghost, place, turn);
    const float dx = place[0] - player.x, dy = place[1] - player.y;
    const std::string text = Text("placeable=%d (%s) interior=%d at %.0f %.0f %.0f yaw %.0f, %.1f m from the character, "
                                  "%.0f cm above its feet, module %s",
                                  Flag(unreal, ghost, "Placeable"), Warning(Byte(unreal, ghost, "BuildingWarningType")),
                                  Flag(unreal, ghost, "Interior"), std::round(place[0] / 20) * 20,
                                  std::round(place[1] / 20) * 20, std::round(place[2] / 10) * 10,
                                  std::round(turn[1] / 5) * 5, std::round(std::sqrt(dx * dx + dy * dy) / 50) / 2,
                                  std::round((place[2] - (player.z - kFeet)) / 20) * 20,
                                  unreal.Member(ghost, "Module Reference")
                                      ? unreal.ClassName(unreal.Member(ghost, "Module Reference")).c_str()
                                      : "none");
    if (text == saidGhost_ || now - said_ < 600) return;
    saidGhost_ = text;
    said_ = now;
    log("furniture ghost: " + text);
}

void FurnitureResearch::Spawn(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, int which,
                              float distance, float height, const Log& log) {
    Table(unreal);
    const uintptr_t actorClass = data_.RowClass(unreal, "DT_ListOfFurniture", table_, kFurniture[which]);
    if (!actorClass) return log(std::string("furniture: no class of ") + kFurniture[which]);
    const float turn = player.yaw * 3.14159265f / 180;
    const Transform where{{0, 0, std::sin(turn / 2), std::cos(turn / 2)},
                          {player.x + std::cos(turn) * distance, player.y + std::sin(turn) * distance,
                           height != 0 ? height : player.z - kFeet, 0},
                          {1, 1, 1, 0}};
    Call begin(begin_);
    begin.Set("WorldContextObject", objects.world).Set("ActorClass", actorClass).Set("SpawnTransform", where)
        .Set("CollisionHandlingOverride", kAlwaysSpawn);
    if (!unreal.Invoke(statics_, begin)) return log("furniture: BeginDeferredActorSpawnFromClass failed");
    const uintptr_t actor = begin.Get<uintptr_t>("ReturnValue");
    if (!actor) return log("furniture: no actor");
    const bool set = unreal.SetBool(actor, "BuildAtTheBeginning", true) && unreal.SetBool(actor, "Ghost", false);
    const uint8_t players = 0;
    if (const int32_t at = unreal.PropertyOffset(actor, "Ownership"); at >= 0) unreal.Write(actor + at, &players, 1);
    // which row of the table it is: the game's functions ask it
    if (const int32_t at = unreal.PropertyOffset(actor, "Furniture"); at >= 0) {
        const RowHandle handle{Table(unreal), data_.MakeName(unreal, kFurniture[which])};
        unreal.Write(actor + at, &handle, sizeof(handle));
    }
    Call finish(finish_);
    finish.Set("Actor", actor).Set("SpawnTransform", where);
    if (!unreal.Invoke(statics_, finish)) return log("furniture: FinishSpawningActor failed");
    spawned_.push_back(unreal.Reference(actor));
    log(Text("furniture: %s spawned%s", kFurniture[which], set ? "" : " (not every setting written)"));
    Describe(unreal, actor, "as it began", log);
}

void FurnitureResearch::Stop(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const Function destroy = unreal.Describe(unreal.FindFunction(objects.pawn, "DestroyFurnitureGhostServer"));
    Call gone(destroy);
    log(std::string("furniture: DestroyFurnitureGhostServer ") +
        (gone.Valid() && unreal.Invoke(objects.pawn, gone) ? "done" : "refused"));
    const Function mode = unreal.Describe(unreal.FindFunction(objects.pawn, "SetInBuildingMode"));
    Call off(mode);
    off.Set("Active", false);
    const bool done = off.Valid() && unreal.Invoke(objects.pawn, off);
    log(Text("furniture: SetInBuildingMode(false) %s; ghost %d", done ? "done" : "refused",
             Ghost(unreal, objects) != 0));
    placing_ = false;
}

void FurnitureResearch::Order(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects,
                              const std::string& name, const std::vector<int64_t>& arguments, const Log& log) {
    if (!Prepare(unreal, log)) return;
    const int first = arguments.empty() ? 0 : static_cast<int>(arguments[0]);
    const int which = std::clamp(first, 0, static_cast<int>(std::size(kFurniture)) - 1);
    while (!spawned_.empty() && !unreal.Alive(spawned_.back())) spawned_.pop_back();
    if (name == "place") {
        Place(unreal, objects, which, log);
    } else if (name == "turn") {
        const uintptr_t ghost = Ghost(unreal, objects);
        log(std::string("furniture: Rotation ") +
            (ghost && unreal.SetFloat(ghost, "Rotation", static_cast<float>(first)) ? "set" : "not set"));
    } else if (name == "free") {
        // the ghost's own copy of its table row: with no materials asked, what else keeps it from standing shows
        const uintptr_t ghost = Ghost(unreal, objects);
        const uintptr_t field = ghost ? unreal.FieldOf(unreal.Pointer(ghost + 0x10), "FurnitureData") : 0;
        const uintptr_t inner = field ? unreal.FieldOf(unreal.FieldStruct(field), "Resources") : 0;
        if (!inner) return log("furniture: no ghost, or no list of materials on it");
        const uintptr_t count = ghost + unreal.FieldOffset(field) + unreal.FieldOffset(inner) + 8;
        int32_t before = -1;
        unreal.Read(count, &before, 4);
        const int32_t none = 0;
        const bool done = before >= 0 && before < 100 && unreal.Write(count, &none, 4);
        log(Text("furniture: the ghost asked for %d materials, now for none: %s", before, done ? "written" : "not written"));
    } else if (name == "finish") {
        // the game's own end of building a piece, as when its materials are all in (as loaded: no character, no effects)
        if (spawned_.empty()) return log("furniture: there is none");
        const uintptr_t actor = spawned_.back().object;
        const Function function = unreal.Describe(unreal.FindFunction(actor, "FinishFurniture"));
        Call call(function);
        call.Set("load", true);
        const bool done = call.Valid() && unreal.Invoke(actor, call);
        log(std::string("furniture: FinishFurniture ") + (done ? "done" : "refused"));
        Describe(unreal, actor, "finished", log);
    } else if (name == "check") {
        // each of the game's checks of the ghost, on its own
        const uintptr_t ghost = Ghost(unreal, objects);
        if (!ghost) return log("furniture: there is no ghost");
        const std::pair<const char*, const char*> checks[] = {{"CheckPlaceability", "PlacementPossible"},
                                                             {"CheckObstruction", "CanBePlaced?"},
                                                             {"CheckLandscape", "Success"},
                                                             {"CheckBlockingRadius", "CanBePlaced?"},
                                                             {"CheckEnoughResources", "Success"}};
        for (const auto& [function, result] : checks) {
            const Function description = unreal.Describe(unreal.FindFunction(ghost, function));
            Call call(description);
            if (call.Valid() && unreal.Invoke(ghost, call))
                log(Text("furniture: %s says %d", function, call.Get<bool>(result)));
            else
                log(Text("furniture: %s refused", function));
        }
    } else if (name == "fn") {
        // one of the piece's own functions that may finish how it looks, on the last spawned one
        if (spawned_.empty()) return log("furniture: there is none");
        const uintptr_t actor = spawned_.back().object;
        const char* const functions[] = {"DisableGhost", "OnConstructed", "OnRep_Constructed", "SetMaterialParameters",
                                         "EnableGhost", "ExecuteFinishVisuals"};
        const int index = std::clamp(first, 0, static_cast<int>(std::size(functions)) - 1);
        if (index == 2 && !unreal.SetBool(actor, "Constructed", true)) log("furniture: Constructed cannot be written");
        const Function function = unreal.Describe(unreal.FindFunction(actor, functions[index]));
        Call call(function);
        const bool done = call.Valid() && unreal.Invoke(actor, call);
        log(std::string("furniture: ") + functions[index] + (done ? " done" : " refused"));
        Describe(unreal, actor, "after it", log);
    } else if (name == "stop") {
        Stop(unreal, objects, log);
    } else if (name == "spawn") {
        Spawn(unreal, player, objects, which, arguments.size() > 1 ? static_cast<float>(arguments[1]) : 250.0f,
              arguments.size() > 2 ? static_cast<float>(arguments[2]) : 0.0f, log);
    } else if (name == "look") {
        for (const ObjectRef& one : spawned_)
            if (unreal.Alive(one)) Describe(unreal, one.object, "now", log);
        log(Text("furniture: %zu spawned", spawned_.size()));
    } else if (name == "near") {
        const float within = first > 0 ? static_cast<float>(first) : 800.0f;
        int found = 0;
        for (const uintptr_t one : unreal.FindSubclassInstances("BP_MasterFurniture_C")) {
            float place[3]{}, turn[3]{};
            if (!Place3(unreal, one, place, turn)) continue;
            if (std::hypot(place[0] - player.x, place[1] - player.y) > within) continue;
            if (found++ < 20) Describe(unreal, one, "near", log);
        }
        log(Text("furniture: %d within %.0f cm", found, within));
    } else if (name == "remove") {
        if (spawned_.empty()) return log("furniture: there is none");
        const Function description = unreal.Describe(unreal.FindFunction(spawned_.back().object, "K2_DestroyActor"));
        Call call(description);
        const bool done = call.Valid() && unreal.Invoke(spawned_.back().object, call);
        log(std::string("furniture: K2_DestroyActor ") + (done ? "done" : "refused"));
        if (done) spawned_.pop_back();
    } else {
        log("furniture: no order " + name);
    }
}

}  // namespace mdmp::game
#endif
