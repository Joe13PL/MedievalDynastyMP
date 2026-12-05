#include "research_field.h"

#ifdef MDMP_RESEARCH
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>

namespace mdmp::game {
namespace {

constexpr uint8_t kAlwaysSpawn = 1;
constexpr float kFeet = 90.0f;
// the game's native structs FST_ChunkData and FST_PlantSlot (Medieval Dynasty 2.7.0.5)
constexpr size_t kChunkSize = 0x68, kChunkState = 0x25, kChunkStage = 0x26, kChunkFertility = 0x38, kChunkSeed = 0x3C;
constexpr size_t kSlotSize = 0x40, kSlotChunk = 0x04, kSlotTransform = 0x10;
constexpr size_t kChunkCorners = 0x08, kChunkCenter = 0x18, kChunkSlots = 0x28;
// the field's own steps that take whole numbers only (do field.call N ...)
const char* const kSteps[] = {"InitField",         "CreateField",        "CreateChunks",      "InitMeshes",
                              "InitInstances",     "UpdateAllInstances", "UpdateFieldGround", "CreateField_Client",
                              "ClearFoliages",     "CreateAreaMarkers",  "UpdateMeshes",      "RemoveFoliage",
                              "SetPlaceable",      "InitTaskList",       "SetMeshCollisions", "DisableInspector",
                              "FillChunkDataAfterLoad"};
const char* const kStates[] = {"not cleared", "unploughed", "unploughed with manure", "ploughed", "growing", "ready"};
// the field's own components with the models of plants (BP_Field)
const char* const kMeshes[] = {"Mesh_Wheat_Spring", "Mesh_Wheat_Autumn", "Mesh_Rye",           "Mesh_Oat",
                               "Mesh_Flax",         "Mesh_Beetroot",     "Mesh_Onion",         "Mesh_Cabbage_Spring",
                               "Mesh_Cabbage_Summer", "Mesh_Carrot_Spring", "Mesh_Carrot_Winter", "Mesh_Poppy",
                               "InstancedStaticMesh"};

using Transform = FieldResearch::Transform;
struct Slot {  // FST_PlantSlot
    uint8_t bytes[kSlotSize];
};
struct Array {  // TArray
    uintptr_t data;
    int32_t count, max;
};
struct Chunk {  // FST_ChunkData
    uint8_t bytes[kChunkSize];
};

std::string Text(const char* format, ...) {
    char text[900];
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

template <class T>
T Value(Unreal& unreal, uintptr_t object, const char* property, T otherwise) {
    const int32_t at = unreal.PropertyOffset(object, property);
    T value = otherwise;
    if (at < 0 || !unreal.Read(object + at, &value, sizeof(T))) value = otherwise;
    return value;
}

Array List(Unreal& unreal, uintptr_t object, const char* property) {
    Array list = Value<Array>(unreal, object, property, {0, 0, 0});
    if (!list.data || list.count < 0 || list.count > 5000 || list.max < list.count) list = {0, 0, 0};
    return list;
}

// "value x how many", in the order of the values
std::string Counted(const std::map<int, int>& counted) {
    std::string said;
    for (const auto& [value, count] : counted) said += Text("%s%d x%d", said.empty() ? "" : ", ", value, count);
    return said.empty() ? "-" : said;
}

}  // namespace

bool FieldResearch::Prepare(Unreal& unreal, const Log& log) {
    if (statics_) return true;
    std::string why;
    if (!data_.Prepare(unreal, &why)) {
        log("field: " + why);
        return false;
    }
    const auto found = unreal.FindObjects({{"Default__GameplayStatics", "/Script/Engine"},
                                           {"BeginDeferredActorSpawnFromClass", "GameplayStatics"},
                                           {"FinishSpawningActor", "GameplayStatics"}});
    begin_ = unreal.Describe(found[1]);
    finish_ = unreal.Describe(found[2]);
    if (!found[0] || !begin_.object || !finish_.object) {
        log("field: the game has no way to create actors");
        return false;
    }
    statics_ = found[0];
    return true;
}

bool FieldResearch::Ask(Unreal& unreal, uintptr_t object, const char* name, const std::vector<int64_t>& arguments) {
    std::string why;
    return unreal.CallByName(object, name, arguments, &why);
}

void FieldResearch::Describe(Unreal& unreal, uintptr_t field, const char* when, const Log& log) {
    float place[3]{};
    const uintptr_t root = unreal.Member(field, "RootComponent");
    if (const int32_t at = root ? unreal.PropertyOffset(root, "RelativeLocation") : -1; at >= 0)
        unreal.Read(root + at, place, 12);
    const std::array<float, 3> first = Value<std::array<float, 3>>(unreal, field, "Location1", {}),
                               second = Value<std::array<float, 3>>(unreal, field, "Location2", {});
    const std::array<float, 2> size = Value<std::array<float, 2>>(unreal, field, "InitSize", {});
    const Array chunks = List(unreal, field, "ListOfChunks"), slots = List(unreal, field, "ListOfPlantSlots");
    log(Text("field %s (%s) atBeginning=%d loaded=%d finished=%d owner=%d init %.0f x %.0f, squares %d x %d at %.0f "
             "%.0f %.0f, corners %.0f %.0f %.0f - %.0f %.0f %.0f",
             unreal.ClassName(field).c_str(), when, Flag(unreal, field, "BuildAtTheBeginning"),
             Flag(unreal, field, "Loaded"), Flag(unreal, field, "bFieldFinishedLoading"),
             Value<uint8_t>(unreal, field, "Ownership", 255), size[0], size[1], Value<int32_t>(unreal, field, "XSize", -1),
             Value<int32_t>(unreal, field, "YSize", -1), place[0], place[1], place[2], first[0], first[1], first[2],
             second[0], second[1], second[2]));
    std::map<int, int> states, stages, seeds, plants;
    float fertility = -1;
    for (int32_t i = 0; i < chunks.count; i++) {
        uint8_t chunk[kChunkSize]{};
        if (!unreal.Read(chunks.data + kChunkSize * i, chunk, sizeof(chunk))) break;
        states[chunk[kChunkState]]++;
        stages[chunk[kChunkStage]]++;
        seeds[chunk[kChunkSeed]]++;
        if (i == 0) std::memcpy(&fertility, chunk + kChunkFertility, 4);
    }
    for (int32_t i = 0; i < slots.count; i++) {
        uint8_t stage = 255;
        if (unreal.Read(slots.data + kSlotSize * i, &stage, 1)) plants[stage]++;
    }
    log(Text("field: %d squares: states %s; stages %s; seeds %s; fertility of the first %.2f; %d plant places: stages %s",
             chunks.count, Counted(states).c_str(), Counted(stages).c_str(), Counted(seeds).c_str(), fertility,
             slots.count, Counted(plants).c_str()));
    std::string models;
    for (const char* name : kMeshes) {
        const uintptr_t mesh = unreal.Member(field, name);
        if (!mesh) continue;
        const Function function = unreal.Describe(unreal.FindFunction(mesh, "GetInstanceCount"));
        Call call(function);
        if (!call.Valid() || !unreal.Invoke(mesh, call)) continue;
        const int32_t count = call.Get<int32_t>("ReturnValue");
        if (count > 0) models += Text(" %s %d", name, count);
    }
    log("field: plant models:" + (models.empty() ? std::string(" none") : models));
}

void FieldResearch::Spawn(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, float width,
                          float length, float distance, float height, const Log& log) {
    const uintptr_t actorClass = data_.LoadClass(unreal, "/Game/Blueprints/Fields/BP_Field");
    if (!actorClass) return log("field: BP_Field cannot be loaded");
    const float turn = player.yaw * 3.14159265f / 180;
    // along the world's axes, as the villages' fields stand
    const Transform where{{0, 0, 0, 1},
                          {player.x + std::cos(turn) * distance, player.y + std::sin(turn) * distance,
                           height != 0 ? height : player.z - kFeet, 0},
                          {1, 1, 1, 0}};
    const uint64_t before = GetTickCount64();
    Call begin(begin_);
    begin.Set("WorldContextObject", objects.world).Set("ActorClass", actorClass).Set("SpawnTransform", where)
        .Set("CollisionHandlingOverride", kAlwaysSpawn);
    if (!unreal.Invoke(statics_, begin)) return log("field: BeginDeferredActorSpawnFromClass failed");
    const uintptr_t actor = begin.Get<uintptr_t>("ReturnValue");
    if (!actor) return log("field: no actor");
    bool set = unreal.SetBool(actor, "BuildAtTheBeginning", true);
    const std::array<float, 2> size{width, length};
    const int32_t sizeAt = unreal.PropertyOffset(actor, "InitSize");
    set = set && sizeAt >= 0 && unreal.Write(actor + sizeAt, size.data(), sizeof(size));
    const uint8_t players = 0;
    if (const int32_t at = unreal.PropertyOffset(actor, "Ownership"); at >= 0) unreal.Write(actor + at, &players, 1);
    Call finish(finish_);
    finish.Set("Actor", actor).Set("SpawnTransform", where);
    if (!unreal.Invoke(statics_, finish)) return log("field: FinishSpawningActor failed");
    spawned_.push_back(unreal.Reference(actor));
    log(Text("field: %.0f x %.0f cm spawned in %llu ms%s", width, length, GetTickCount64() - before,
             set ? "" : " (not every setting written)"));
    Describe(unreal, actor, "as it began", log);
}

void FieldResearch::State(Unreal& unreal, uintptr_t field, uint8_t state, uint8_t stage, uint8_t seed, int count,
                          const Log& log) {
    const Array chunks = List(unreal, field, "ListOfChunks");
    const int32_t many = count > 0 && count < chunks.count ? count : chunks.count;
    int written = 0, ground = 0, models = 0;
    for (int32_t i = 0; i < many; i++) {
        const uintptr_t at = chunks.data + kChunkSize * i;
        if (!unreal.Write(at + kChunkState, &state, 1) || !unreal.Write(at + kChunkStage, &stage, 1) ||
            !unreal.Write(at + kChunkSeed, &seed, 1))
            continue;
        written++;
    }
    for (int32_t i = 0; i < many; i++) {
        if (Ask(unreal, field, "UpdateChunkGround", {i})) ground++;
        if (Ask(unreal, field, "UpdateChunkInstances", {i, 0})) models++;
    }
    log(Text("field: state %d (%s), stage %d, seed %d written to %d of %d squares; ground drawn %d times, plants %d",
             state, state < 6 ? kStates[state] : "?", stage, seed, written, many, ground, models));
    Describe(unreal, field, "after it", log);
}

void FieldResearch::Plants(Unreal& unreal, uintptr_t field, uint8_t stage, const Log& log) {
    const Array slots = List(unreal, field, "ListOfPlantSlots");
    const Function update = unreal.Describe(unreal.FindFunction(field, "UpdateInstance"));
    int done = 0;
    for (int32_t i = 0; i < slots.count; i++) {
        Slot slot{};
        if (!unreal.Read(slots.data + kSlotSize * i, &slot, sizeof(slot))) continue;
        Call call(update);
        call.Set("SlotID", i).Set("TargetPlantStage", stage).Set("Slot", slot);
        if (call.Valid() && unreal.Invoke(field, call)) done++;
    }
    log(Text("field: UpdateInstance to stage %d on %d of %d plant places", stage, done, slots.count));
    Describe(unreal, field, "after it", log);
}

// The first square of a village field and its plant places: how the game lays them out around the square's middle.
bool FieldResearch::Template(Unreal& unreal, const Log& log) {
    for (const uintptr_t one : unreal.FindSubclassInstances("BP_Field_C")) {
        if (Value<uint8_t>(unreal, one, "Ownership", 0) == 0) continue;
        const Array chunks = List(unreal, one, "ListOfChunks"), slots = List(unreal, one, "ListOfPlantSlots");
        if (!chunks.count || !slots.count) continue;
        Chunk chunk{};
        Array corners{}, ids{};
        if (!unreal.Read(chunks.data, chunk.bytes, kChunkSize)) continue;
        std::memcpy(&corners, chunk.bytes + kChunkCorners, sizeof(Array));
        std::memcpy(&ids, chunk.bytes + kChunkSlots, sizeof(Array));
        if (corners.count != 4 || ids.count < 1 || ids.count > 8) continue;
        float center[3]{};
        std::memcpy(center, chunk.bytes + kChunkCenter, sizeof(center));
        std::array<float, 8> around{};
        if (!unreal.Read(corners.data, around.data(), sizeof(around))) continue;
        corners_.clear();
        for (int i = 0; i < 4; i++) corners_.push_back({around[2 * i] - center[0], around[2 * i + 1] - center[1]});
        places_.clear();
        std::string said;
        for (int32_t i = 0; i < ids.count; i++) {
            int32_t id = -1;
            unreal.Read(ids.data + 4 * i, &id, 4);
            if (id < 0 || id >= slots.count) continue;
            Slot slot{};
            if (!unreal.Read(slots.data + kSlotSize * id, slot.bytes, kSlotSize)) continue;
            Transform transform{};
            std::memcpy(&transform, slot.bytes + kSlotTransform, sizeof(transform));
            for (int axis = 0; axis < 3; axis++) transform.translation[axis] -= center[axis];
            places_.push_back(transform);
            said += Text(" [%d: %.0f %.0f %.0f scale %.2f]", id, transform.translation[0], transform.translation[1],
                         transform.translation[2], transform.scale[0]);
        }
        log(Text("field: a village square: corners from its middle %.0f %.0f, %.0f %.0f, %.0f %.0f, %.0f %.0f; plant "
                 "places from its middle:",
                 corners_[0][0], corners_[0][1], corners_[1][0], corners_[1][1], corners_[2][0], corners_[2][1],
                 corners_[3][0], corners_[3][1]) +
            said);
        return !places_.empty();
    }
    log("field: no village field to take the layout from");
    return false;
}

// The squares and plant places of the field's grid, added with the game's own AddPlantSlot and AddChunk (native: they
// copy what they are given into the game's own memory, so ours only has to live during the call).
void FieldResearch::Add(Unreal& unreal, uintptr_t field, const Log& log) {
    if (places_.empty() && !Template(unreal, log)) return;
    if (List(unreal, field, "ListOfChunks").count || List(unreal, field, "ListOfPlantSlots").count)
        return log("field: it has squares already");
    const int32_t across = Value<int32_t>(unreal, field, "XSize", 0), along = Value<int32_t>(unreal, field, "YSize", 0);
    if (across < 1 || along < 1 || across * along > 256) return log("field: no grid");
    const std::array<float, 3> first = Value<std::array<float, 3>>(unreal, field, "Location1", {}),
                               second = Value<std::array<float, 3>>(unreal, field, "Location2", {});
    const float left = std::min(first[0], second[0]), top = std::min(first[1], second[1]);
    const float wide = std::fabs(second[0] - first[0]) / across, deep = std::fabs(second[1] - first[1]) / along;
    const Function addSlot = unreal.Describe(unreal.FindFunction(field, "AddPlantSlot"));
    const Function addChunk = unreal.Describe(unreal.FindFunction(field, "AddChunk"));
    int32_t slotId = 0, added = 0, addedSlots = 0;
    for (int32_t x = 0; x < across; x++) {
        for (int32_t y = 0; y < along; y++) {
            const int32_t id = x * along + y;
            const float center[3] = {left + wide * (x + 0.5f), top + deep * (y + 0.5f), first[2]};
            std::vector<int32_t> ids;
            for (const Transform& place : places_) {
                Slot slot{};
                std::memcpy(slot.bytes + kSlotChunk, &id, 4);
                Transform transform = place;
                for (int axis = 0; axis < 3; axis++) transform.translation[axis] += center[axis];
                std::memcpy(slot.bytes + kSlotTransform, &transform, sizeof(transform));
                Call call(addSlot);
                call.Set("NewPlantSlot", slot);
                if (!call.Valid() || !unreal.Invoke(field, call)) continue;
                addedSlots++;
                ids.push_back(slotId++);
            }
            std::array<float, 8> around{};
            for (int i = 0; i < 4; i++) {
                around[2 * i] = center[0] + corners_[i][0];
                around[2 * i + 1] = center[1] + corners_[i][1];
            }
            Chunk chunk{};
            const Array corners{reinterpret_cast<uintptr_t>(around.data()), 4, 4};
            const Array places{reinterpret_cast<uintptr_t>(ids.data()), static_cast<int32_t>(ids.size()),
                               static_cast<int32_t>(ids.size())};
            const float fertility = 1.0f;
            std::memcpy(chunk.bytes, &id, 4);
            std::memcpy(chunk.bytes + kChunkCorners, &corners, sizeof(corners));
            std::memcpy(chunk.bytes + kChunkCenter, center, sizeof(center));
            chunk.bytes[kChunkState] = 1;  // unploughed
            std::memcpy(chunk.bytes + kChunkSlots, &places, sizeof(places));
            std::memcpy(chunk.bytes + kChunkFertility, &fertility, 4);
            Call call(addChunk);
            call.Set("NewChunk", chunk);
            if (call.Valid() && unreal.Invoke(field, call)) added++;
        }
    }
    const bool shown = Ask(unreal, field, "InitInstances", {});
    log(Text("field: %d of %d squares and %d plant places added; InitInstances %s", added, across * along, addedSlots,
             shown ? "done" : "refused"));
    Describe(unreal, field, "after it", log);
}

uintptr_t FieldResearch::Ghost(Unreal& unreal, const PlayerObjects& objects) {
    const uintptr_t component = objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
    return component ? unreal.Member(component, "Ghost_Field") : 0;
}

void FieldResearch::Tick(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log) {
    if (!placing_) return;
    const uint64_t now = GetTickCount64();
    if (now - watched_ < 200) return;
    watched_ = now;
    const uintptr_t ghost = Ghost(unreal, objects);
    if (!ghost) {
        placing_ = false;
        return log("field: the ghost is gone");
    }
    const std::array<float, 3> first = Value<std::array<float, 3>>(unreal, ghost, "Location1", {}),
                               second = Value<std::array<float, 3>>(unreal, ghost, "Location2", {});
    const std::string text = Text(
        "placeable=%d warning=%d firstCorner=%d squares %d x %d, corners %.0f %.0f - %.0f %.0f, %.1f m from the character",
        Flag(unreal, ghost, "Placeable"), Value<uint8_t>(unreal, ghost, "BuildingWarningType", 255),
        Flag(unreal, ghost, "IsFirstCorner"), Value<int32_t>(unreal, ghost, "XSize", -1),
        Value<int32_t>(unreal, ghost, "YSize", -1), std::round(first[0] / 50) * 50, std::round(first[1] / 50) * 50,
        std::round(second[0] / 50) * 50, std::round(second[1] / 50) * 50,
        std::round(std::hypot(first[0] - player.x, first[1] - player.y) / 50) / 2);
    if (text == saidGhost_ || now - said_ < 600) return;
    saidGhost_ = text;
    said_ = now;
    log("field ghost: " + text);
}

void FieldResearch::Order(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects,
                          const std::string& name, const std::vector<int64_t>& arguments, const Log& log) {
    if (!Prepare(unreal, log)) return;
    const auto number = [&](size_t i, int64_t otherwise) { return i < arguments.size() ? arguments[i] : otherwise; };
    while (!spawned_.empty() && !unreal.Alive(spawned_.back())) spawned_.pop_back();
    const uintptr_t last = spawned_.empty() ? 0 : spawned_.back().object;
    if (name == "spawn") {
        Spawn(unreal, player, objects, static_cast<float>(number(0, 600)), static_cast<float>(number(1, 400)),
              static_cast<float>(number(2, 500)), static_cast<float>(number(3, 0)), log);
    } else if (name == "look") {
        for (const ObjectRef& one : spawned_)
            if (unreal.Alive(one)) Describe(unreal, one.object, "now", log);
        log(Text("field: %zu spawned", spawned_.size()));
    } else if (name == "near") {
        const float within = static_cast<float>(number(0, 3000));
        int found = 0;
        for (const uintptr_t one : unreal.FindSubclassInstances("BP_MasterField_C")) {
            const std::array<float, 3> first = Value<std::array<float, 3>>(unreal, one, "Location1", {});
            if (std::hypot(first[0] - player.x, first[1] - player.y) > within) continue;
            if (found++ < 8) Describe(unreal, one, "near", log);
        }
        log(Text("field: %d within %.0f cm", found, within));
    } else if (name == "template") {
        Template(unreal, log);
    } else if (name == "corner") {
        // a corner of the ghost, as the player's click would give it: which (1 or 2), then x y z
        const uintptr_t ghost = Ghost(unreal, objects);
        if (!ghost) return log("field: there is no ghost");
        const char* const function = number(0, 1) == 2 ? "SetSecondCorner" : "SetFirstCorner";
        const Function description = unreal.Describe(unreal.FindFunction(ghost, function));
        Call call(description);
        const std::array<float, 3> place{static_cast<float>(number(1, 0)), static_cast<float>(number(2, 0)),
                                         static_cast<float>(number(3, 0))};
        call.Set("Location", place).Set("load", false);
        log(Text("field: %s %s", function, call.Valid() && unreal.Invoke(ghost, call) ? "done" : "refused"));
        Describe(unreal, ghost, "the ghost after it", log);
    } else if (name == "flag") {
        // the ghost's IsFirstCorner, which the game's own click would set
        const uintptr_t ghost = Ghost(unreal, objects);
        if (!ghost) return log("field: there is no ghost");
        log(Text("field: IsFirstCorner %s",
                 unreal.SetBool(ghost, "IsFirstCorner", number(0, 1) != 0) ? "written" : "not written"));
    } else if (name == "confirm") {
        // how the player's placing ends: the character's CreateFieldServer with the ghost
        const uintptr_t ghost = Ghost(unreal, objects);
        if (!ghost) return log("field: there is no ghost");
        const Function description = unreal.Describe(unreal.FindFunction(objects.pawn, "CreateFieldServer"));
        Call call(description);
        call.Set("FieldReference", ghost);
        const bool done = call.Valid() && unreal.Invoke(objects.pawn, call);
        log(std::string("field: CreateFieldServer with the ghost ") + (done ? "done" : "refused"));
        spawned_.push_back(unreal.Reference(ghost));
        Describe(unreal, ghost, "the ghost after it", log);
    } else if (name == "ghost") {
        const uintptr_t component = objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
        if (!component) return log("field: no building component");
        const Function spawn = unreal.Describe(unreal.FindFunction(component, "SpawnFieldGhost"));
        Call call(spawn);
        call.Set("FieldType", static_cast<uint8_t>(number(0, 0)));
        const bool done = call.Valid() && unreal.Invoke(component, call);
        const uintptr_t ghost = Ghost(unreal, objects);
        log(Text("field: SpawnFieldGhost %s; in building mode %d, ghost %s", done ? "done" : "refused",
                 Flag(unreal, objects.pawn, "InBuildingMode"), ghost ? unreal.ClassName(ghost).c_str() : "none"));
        placing_ = ghost != 0;
        saidGhost_.clear();
    } else if (name == "stop") {
        const Function destroy = unreal.Describe(unreal.FindFunction(objects.pawn, "DestroyFieldGhost_Server"));
        Call gone(destroy);
        const bool destroyed = gone.Valid() && unreal.Invoke(objects.pawn, gone);
        const Function mode = unreal.Describe(unreal.FindFunction(objects.pawn, "SetInBuildingMode"));
        Call off(mode);
        off.Set("Active", false);
        const bool done = off.Valid() && unreal.Invoke(objects.pawn, off);
        log(Text("field: DestroyFieldGhost_Server %s, SetInBuildingMode(false) %s; ghost %d",
                 destroyed ? "done" : "refused", done ? "done" : "refused", Ghost(unreal, objects) != 0));
        placing_ = false;
    } else if (!last) {
        log("field: there is none spawned (or no order " + name + ")");
    } else if (name == "call") {
        const auto step = static_cast<size_t>(number(0, 0));
        if (step >= std::size(kSteps)) return log("field: no such step");
        std::string why;
        const std::vector<int64_t> rest(arguments.begin() + (arguments.empty() ? 0 : 1), arguments.end());
        const bool done = unreal.CallByName(last, kSteps[step], rest, &why);
        log(Text("field: %s %s", kSteps[step], done ? "done" : why.c_str()));
        Describe(unreal, last, "after it", log);
    } else if (name == "link") {
        // what the villages' fields have and a field made while the game runs lacks: its link to the game's systems
        const auto systems = unreal.FindInstances("BP_SystemsManager_C");
        const int32_t at = unreal.PropertyOffset(last, "SystemsManagerReference");
        uintptr_t before = 0;
        if (at >= 0) unreal.Read(last + at, &before, sizeof(before));
        const bool done = at >= 0 && !systems.empty() && unreal.Write(last + at, &systems[0], sizeof(uintptr_t));
        log(Text("field: %zu systems manager(s); the field had %s link; now %s", systems.size(), before ? "a" : "no",
                 done ? "written" : "not written"));
    } else if (name == "add") {
        Add(unreal, last, log);
    } else if (name == "server") {
        // what the game asks the player's character to do when the player has placed a field: 0 CreateFieldServer,
        // 1 InitFieldServer
        const char* const function = number(0, 0) != 0 ? "InitFieldServer" : "CreateFieldServer";
        const Function description = unreal.Describe(unreal.FindFunction(objects.pawn, function));
        Call call(description);
        call.Set("FieldReference", last);
        const bool done = call.Valid() && unreal.Invoke(objects.pawn, call);
        log(Text("field: %s %s", function, done ? "done" : "refused"));
        Describe(unreal, last, "after it", log);
    } else if (name == "state") {
        State(unreal, last, static_cast<uint8_t>(number(0, 3)), static_cast<uint8_t>(number(1, 0)),
              static_cast<uint8_t>(number(2, 0)), static_cast<int>(number(3, 0)), log);
    } else if (name == "plants") {
        Plants(unreal, last, static_cast<uint8_t>(number(0, 0)), log);
    } else if (name == "season") {
        log(std::string("field: SeasonalChanges ") + (Ask(unreal, last, "SeasonalChanges", {}) ? "done" : "refused"));
        Describe(unreal, last, "after it", log);
    } else if (name == "remove") {
        const bool done = Ask(unreal, last, "K2_DestroyActor", {});
        log(std::string("field: K2_DestroyActor ") + (done ? "done" : "refused"));
        if (done) spawned_.pop_back();
    } else {
        log("field: no order " + name);
    }
}

}  // namespace mdmp::game
#endif
