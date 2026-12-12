// Research (CMake -DMDMP_RESEARCH=ON only; docs/roadmap-alpha.md, stage H): can the game's wild animals be shown as
// figures the server moves, as players' bodies are? The game's own animal (a Character with its AI) is not spawned; its
// class only says which mesh and which animation blueprint it has. Orders (hooks.cfg):
//     do model.animal N      loads animal N of kAnimals, logs its mesh, capsule, speeds, the animation blueprint's
//                            variables and the animations it plays (numbered for model.aplay)
//     do model.aspawn N      that mesh 4 m in front of the character, with the animal's own animation blueprint
//     do model.avar I V      the blueprint's variable I (of model.aspawn's list) set to V / 100 (a bool: V != 0)
//     do model.aplay K L     animation K of model.animal played on it (L = 1: over and over); model.aspawn again goes
//                            back to the blueprint
//     do model.aremove 0     the spawned animals go
#include "avatars.h"
#include "game_data.h"

#ifdef MDMP_RESEARCH
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <set>

#include "swing_anim.h"

namespace mdmp::game {
namespace {

// the game's wild animals (DT_ListOfAnimals' Class), as packages
constexpr const char* kAnimals[] = {
    "/Game/Blueprints/Animals/GroundAnimals/Rabbit/BP_Rabbit_Male",
    "/Game/Blueprints/Animals/GroundAnimals/Prey/BP_Prey_Deer_Female",
    "/Game/Blueprints/Animals/GroundAnimals/Prey/BP_Prey_Deer_Male",
    "/Game/Blueprints/Animals/GroundAnimals/Boar/BP_Boar_Male",
    "/Game/Blueprints/Animals/GroundAnimals/Wolf/BP_Wolf_Male",
    "/Game/Blueprints/Animals/GroundAnimals/Fox/BP_Fox_Male",
    "/Game/Blueprints/Animals/GroundAnimals/Bear/BP_Bear_Male",
    "/Game/Blueprints/Animals/GroundAnimals/Wisent/BP_Wisent_Male",
    "/Game/Blueprints/Animals/GroundAnimals/Prey/Moose/BP_Prey_Moose_Male",
    "/Game/Blueprints/Animals/GroundAnimals/Lynx/BP_Lynx_Male",
    "/Game/Blueprints/Animals/GroundAnimals/Badger/BP_Badger_Male",
    "/Game/Blueprints/Animals/GroundAnimals/HusbandryAnimals/Horse/BP_Horse_Male",
    "/Game/Blueprints/Animals/GroundAnimals/HusbandryAnimals/Horse/BP_Horse_Female",
};

struct Vec {
    float x, y, z;
};
struct Rot {
    float pitch, yaw, roll;
};

std::string Asset(Unreal& unreal, uintptr_t object) {
    return object ? unreal.OuterName(object) + " (" + unreal.ClassName(object) + ")" : std::string("-");
}

}  // namespace

namespace {
ObjectRef riderOnFoot;  // the character that mounted last (research)
}

namespace {
uint64_t names_slot_(Unreal& unreal, const char* text) {
    GameData names;
    std::string why;
    return names.Prepare(unreal, &why) ? names.MakeName(unreal, text) : 0;
}
}  // namespace

void Avatars::ResearchAnimal(Unreal& unreal, const PlayerObjects& objects, const std::string& name, const std::vector<int64_t>& a,
                             const Log& log) {
    const auto find = [&](int64_t n) -> uintptr_t {
        if (n < 0 || n >= static_cast<int64_t>(std::size(kAnimals))) return 0;
        const uintptr_t found = data_.LoadClass(unreal, kAnimals[n]);
        if (!found) log(std::string("animal: no class at ") + kAnimals[n]);
        return found;
    };
    const auto meshOf = [&](uintptr_t cls, uintptr_t* component) -> uintptr_t {
        const uintptr_t defaults = cls ? unreal.Pointer(cls + kClassDefaultObject) : 0;
        *component = defaults ? unreal.Member(defaults, "Mesh") : 0;
        return *component ? unreal.Member(*component, "SkeletalMesh") : 0;
    };
    if (name == "animal") {
        const uintptr_t cls = find(a.empty() ? 0 : a[0]);
        if (!cls) return;
        const uintptr_t defaults = unreal.Pointer(cls + kClassDefaultObject);
        uintptr_t component = 0;
        const uintptr_t mesh = meshOf(cls, &component);
        const uintptr_t animClass = component ? unreal.Member(component, "AnimClass") : 0;
        log("animal: " + unreal.ObjectName(cls) + " mesh " + Asset(unreal, mesh) + ", animation blueprint " +
            (animClass ? unreal.ObjectName(animClass) : std::string("-")));
        char line[200];
        Vec offset{};
        Rot turn{};
        if (const int32_t at = component ? unreal.PropertyOffset(component, "RelativeLocation") : -1; at > 0)
            unreal.Read(component + at, &offset, sizeof(offset));
        if (const int32_t at = component ? unreal.PropertyOffset(component, "RelativeRotation") : -1; at > 0)
            unreal.Read(component + at, &turn, sizeof(turn));
        float radius = 0, half = 0, walk = 0;
        if (const uintptr_t capsule = unreal.Member(defaults, "CapsuleComponent")) {
            unreal.GetFloat(capsule, "CapsuleRadius", &radius);
            unreal.GetFloat(capsule, "CapsuleHalfHeight", &half);
        }
        if (const uintptr_t movement = unreal.Member(defaults, "CharacterMovement")) unreal.GetFloat(movement, "MaxWalkSpeed", &walk);
        std::snprintf(line, sizeof(line), "animal: mesh at (%.0f %.0f %.0f) yaw %.0f; capsule r %.0f half %.0f; walks up to %.0f cm/s",
                      offset.x, offset.y, offset.z, turn.yaw, radius, half, walk);
        log(line);
        // the class's own numbers (speeds of walking, running, fleeing ...)
        std::string numbers;
        unreal.ForEachField(cls, true, [&](uintptr_t field) {
            const std::string type = unreal.FieldType(field);
            if (type != "FloatProperty") return true;
            float value = 0;
            const int32_t at = unreal.FieldOffset(field);
            if (at >= 0) unreal.Read(defaults + at, &value, sizeof(value));
            char one[96];
            std::snprintf(one, sizeof(one), " %s=%.1f", unreal.FieldName(field).c_str(), value);
            numbers += one;
            return numbers.size() < 3000;
        });
        log("animal: numbers:" + numbers);
        // the animations: those the blueprint's nodes name, then any loaded one of the same skeleton
        animal_.animations.clear();
        std::set<uintptr_t> seen;
        const auto add = [&](uintptr_t animation, const std::string& where) {
            if (!animation || !seen.insert(animation).second) return;
            float length = 0;
            if (unreal.ClassName(animation) == "AnimSequence") {
                const int32_t at = unreal.PropertyOffset(animation, "SequenceLength");
                if (at > 0) unreal.Read(animation + at, &length, sizeof(length));
            }
            std::snprintf(line, sizeof(line), " %.2f s", length);
            log("animal: animation " + std::to_string(animal_.animations.size()) + " " + Asset(unreal, animation) + line + " " + where);
            animal_.animations.push_back(unreal.Reference(animation));
        };
        // a blend space's samples: each an animation at a place of its axes (the speed, the direction)
        const auto samples = [&](uintptr_t space) {
            const std::string kind = unreal.ClassName(space);
            if (kind != "BlendSpace" && kind != "BlendSpace1D") return;
            const uintptr_t field = unreal.FieldOf(unreal.Pointer(space + 0x10), "SampleData");  // UObject::ClassPrivate
            const uintptr_t item = field ? unreal.FieldItem(field) : 0;
            const uintptr_t structure = item ? unreal.FieldStruct(item) : 0;
            const uintptr_t animationField = structure ? unreal.FieldOf(structure, "Animation") : 0;
            const uintptr_t valueField = structure ? unreal.FieldOf(structure, "SampleValue") : 0;
            const int32_t at = unreal.FieldOffset(field), size = unreal.FieldSize(item);
            struct {
                uintptr_t data;
                int32_t num, max;
            } array{};
            if (!animationField || at < 0 || size <= 0 || !unreal.Read(space + at, &array, sizeof(array))) return;
            for (int32_t i = 0; i < array.num && i < 32; i++) {
                const uintptr_t sample = array.data + static_cast<uintptr_t>(i) * size;
                Vec value{};
                if (valueField) unreal.Read(sample + unreal.FieldOffset(valueField), &value, sizeof(value));
                char place[64];
                std::snprintf(place, sizeof(place), "sample at (%.0f %.0f) of ", value.x, value.y);
                add(unreal.Pointer(sample + unreal.FieldOffset(animationField)), place + unreal.ObjectName(space));
            }
        };
        // what the class itself names: montages of death, of being hit, of attacking ...
        unreal.ForEachField(cls, true, [&](uintptr_t field) {
            const std::string type = unreal.FieldType(field);
            const int32_t at = unreal.FieldOffset(field);
            if (at < 0) return true;
            const auto named = [&](uintptr_t object) {
                const std::string kind = object ? unreal.ClassName(object) : std::string();
                if (kind == "AnimMontage" || kind == "AnimSequence" || kind == "BlendSpace" || kind == "BlendSpace1D")
                    add(object, "in the class's " + unreal.FieldName(field));
            };
            if (type == "ObjectProperty") {
                named(unreal.Pointer(defaults + at));
            } else if (type == "SoftObjectProperty") {
                const std::string path = unreal.NameAt(defaults + at + 0x10);  // TSoftObjectPtr's path
                if (path.find("Anim") != std::string::npos || path.find("AM_") != std::string::npos)
                    log("animal: the class's " + unreal.FieldName(field) + " names " + path);
            } else if (type == "ArrayProperty" && unreal.FieldType(unreal.FieldItem(field)) == "ObjectProperty") {
                struct {
                    uintptr_t data;
                    int32_t num, max;
                } array{};
                if (unreal.Read(defaults + at, &array, sizeof(array)) && array.num > 0 && array.num < 64)
                    for (int32_t i = 0; i < array.num; i++) named(unreal.Pointer(array.data + static_cast<uintptr_t>(i) * 8));
            }
            return true;
        });
        if (animClass) {
            const uintptr_t animDefaults = unreal.Pointer(animClass + kClassDefaultObject);
            unreal.ForEachField(animClass, false, [&](uintptr_t field) {
                const uintptr_t structure = unreal.FieldStruct(field);
                const int32_t at = unreal.FieldOffset(field);
                if (!structure || at < 0) return true;
                for (const char* member : {"Sequence", "BlendSpace"}) {
                    const uintptr_t inner = unreal.FieldOf(structure, member);
                    const int32_t innerAt = inner ? unreal.FieldOffset(inner) : -1;
                    if (innerAt >= 0 && unreal.FieldType(inner) == "ObjectProperty")
                        add(unreal.Pointer(animDefaults + at + innerAt), "in " + unreal.FieldName(field));
                }
                return true;
            });
        }
        for (size_t i = 0; i < animal_.animations.size(); i++) samples(animal_.animations[i].object);
        const uintptr_t skeleton = mesh ? unreal.Member(mesh, "Skeleton") : 0;
        if (skeleton) {
            int more = 0;
            for (const char* kind : {"AnimSequence", "AnimMontage", "BlendSpace", "BlendSpace1D"})
                for (const uintptr_t object : unreal.FindInstances(kind))
                    if (more < 120 && unreal.Member(object, "Skeleton") == skeleton) {
                        add(object, "(loaded)");
                        more++;
                    }
        }
        animal_.mesh = unreal.Reference(mesh);
        animal_.animClass = animClass ? unreal.Reference(animClass) : ObjectRef{};
        animal_.meshOffset = offset.z;
        animal_.meshYaw = turn.yaw;
    } else if (name == "abp") {  // do model.abp 0: the animation blueprint named in the first line of find.txt (a package)
        char folder[MAX_PATH] = {};
        GetEnvironmentVariableA("LOCALAPPDATA", folder, MAX_PATH);
        FILE* file = std::fopen((std::string(folder) + "/MDMP/find.txt").c_str(), "r");
        char line[256] = {};
        if (!file || !std::fgets(line, sizeof(line), file)) return log("abp: no find.txt");
        std::fclose(file);
        std::string path(line);
        while (!path.empty() && static_cast<unsigned char>(path.back()) <= ' ') path.pop_back();
        const uintptr_t animClass = data_.LoadClass(unreal, path);
        if (!animClass) return log("abp: no class at " + path);
        log("abp: " + unreal.ObjectName(animClass));
        const uintptr_t animDefaults = unreal.Pointer(animClass + kClassDefaultObject);
        std::set<uintptr_t> seen;
        unreal.ForEachField(animClass, false, [&](uintptr_t field) {
            const std::string type = unreal.FieldType(field);
            const int32_t at = unreal.FieldOffset(field);
            if (type == "FloatProperty" || type == "BoolProperty" || type == "ByteProperty" || type == "EnumProperty" || type == "IntProperty") {
                log("abp: variable " + unreal.FieldName(field) + " (" + type + ")");
                return true;
            }
            const uintptr_t structure = unreal.FieldStruct(field);
            if (!structure || at < 0) return true;
            for (const char* member : {"Sequence", "BlendSpace"}) {
                const uintptr_t inner = unreal.FieldOf(structure, member);
                const int32_t innerAt = inner ? unreal.FieldOffset(inner) : -1;
                if (innerAt < 0 || unreal.FieldType(inner) != "ObjectProperty") continue;
                const uintptr_t animation = unreal.Pointer(animDefaults + at + innerAt);
                if (animation && seen.insert(animation).second) log("abp: animation " + Asset(unreal, animation) + " in " + unreal.FieldName(field));
            }
            return true;
        });
        const std::vector<uintptr_t> spaces(seen.begin(), seen.end());
        for (const uintptr_t space : spaces) {
            const std::string kind = unreal.ClassName(space);
            if (kind != "BlendSpace" && kind != "BlendSpace1D") continue;
            const uintptr_t field = unreal.FieldOf(unreal.Pointer(space + 0x10), "SampleData");
            const uintptr_t item = field ? unreal.FieldItem(field) : 0;
            const uintptr_t structure = item ? unreal.FieldStruct(item) : 0;
            const uintptr_t animationField = structure ? unreal.FieldOf(structure, "Animation") : 0;
            const uintptr_t valueField = structure ? unreal.FieldOf(structure, "SampleValue") : 0;
            const int32_t at = unreal.FieldOffset(field), size = unreal.FieldSize(item);
            struct {
                uintptr_t data;
                int32_t num, max;
            } array{};
            if (!animationField || at < 0 || size <= 0 || !unreal.Read(space + at, &array, sizeof(array))) continue;
            for (int32_t i = 0; i < array.num && i < 40; i++) {
                const uintptr_t sample = array.data + static_cast<uintptr_t>(i) * size;
                Vec value{};
                if (valueField) unreal.Read(sample + unreal.FieldOffset(valueField), &value, sizeof(value));
                const uintptr_t animation = unreal.Pointer(sample + unreal.FieldOffset(animationField));
                float length = 0;
                if (animation) {
                    const int32_t lengthAt = unreal.PropertyOffset(animation, "SequenceLength");
                    if (lengthAt > 0) unreal.Read(animation + lengthAt, &length, sizeof(length));
                }
                char place[96];
                std::snprintf(place, sizeof(place), " %.2f s at (%.0f %.0f) of ", length, value.x, value.y);
                log("abp:   sample " + Asset(unreal, animation) + place + unreal.ObjectName(space));
            }
        }
    } else if (name == "aspawn") {
        const uintptr_t cls = find(a.empty() ? 0 : a[0]);
        uintptr_t component = 0;
        const uintptr_t mesh = meshOf(cls, &component);
        const uintptr_t animClass = component ? unreal.Member(component, "AnimClass") : 0;
        if (!mesh) return log("animal: no mesh");
        const uintptr_t root = objects.pawn ? unreal.Member(objects.pawn, "RootComponent") : 0;
        const int32_t atLocation = root ? unreal.PropertyOffset(root, "RelativeLocation") : -1;
        const int32_t atRotation = root ? unreal.PropertyOffset(root, "RelativeRotation") : -1;
        Vec where{};
        Rot turn{};
        if (atLocation < 0 || atRotation < 0 || !unreal.Read(root + atLocation, &where, sizeof(where)) ||
            !unreal.Read(root + atRotation, &turn, sizeof(turn)))
            return log("animal: where the character is cannot be read");
        Vec offset{};
        Rot meshTurn{};
        if (const int32_t at = unreal.PropertyOffset(component, "RelativeLocation"); at > 0) unreal.Read(component + at, &offset, sizeof(offset));
        if (const int32_t at = unreal.PropertyOffset(component, "RelativeRotation"); at > 0) unreal.Read(component + at, &meshTurn, sizeof(meshTurn));
        const float yaw = turn.yaw * 3.14159265f / 180.0f;
        MoveState state{};
        state.x = where.x + std::cos(yaw) * 400;
        state.y = where.y + std::sin(yaw) * 400;
        // SpawnActor adds meshZ_ and meshYaw_ (the player's body's): the animal's own instead, on the player's ground
        state.z = where.z - 90 - meshZ_;
        state.yaw = turn.yaw + 90 + meshTurn.yaw - meshYaw_;  // its side to the character
        uintptr_t body = 0;
        const uintptr_t actor = SpawnMesh(unreal, objects.world, mesh, state, &body, log);
        if (!actor) return;
        animal_.spawned.push_back(unreal.Reference(actor));
        animal_.body = body ? unreal.Reference(body) : ObjectRef{};
        if (!body) return;
        if (!animal_.setClass.object) {
            const auto found = unreal.FindObjects({{"SetAnimInstanceClass", "SkeletalMeshComponent"}, {"SetAnimClass", "SkeletalMeshComponent"}});
            animal_.setClass = unreal.Describe(found[0] ? found[0] : found[1]);
            std::string params;
            for (const auto& [n, p] : animal_.setClass.params) params += " " + n + ":" + p.type;
            log(std::string("animal: ") + (found[0] ? "SetAnimInstanceClass" : found[1] ? "SetAnimClass" : "no function") + " takes" + params);
        }
        Call set(animal_.setClass);
        if (!animal_.setClass.params.empty()) set.Set(animal_.setClass.params.begin()->first.c_str(), animClass);
        const bool classed = animClass && set.Valid() && unreal.Invoke(body, set);
        const uintptr_t instance = unreal.Member(body, "AnimScriptInstance");
        animal_.instance = instance ? unreal.Reference(instance) : ObjectRef{};
        log("animal: spawned " + unreal.ObjectName(cls) + (classed ? " with its blueprint" : " without a blueprint") +
            ", instance " + (instance ? unreal.ClassName(instance) : std::string("-")));
        animal_.variables.clear();
        if (instance) {
            unreal.ForEachField(unreal.Pointer(instance + 0x10), false, [&](uintptr_t field) {  // UObject::ClassPrivate
                const std::string type = unreal.FieldType(field);
                if (type != "FloatProperty" && type != "BoolProperty" && type != "ByteProperty" && type != "EnumProperty" &&
                    type != "IntProperty")
                    return true;
                log("animal: variable " + std::to_string(animal_.variables.size()) + " " + unreal.FieldName(field) + " (" + type + ")");
                animal_.variables.push_back(field);
                return animal_.variables.size() < 80;
            });
        }
    } else if (name == "avar" && a.size() >= 2) {
        if (!unreal.Alive(animal_.instance) || a[0] < 0 || a[0] >= static_cast<int64_t>(animal_.variables.size()))
            return log("animal: no such variable");
        const uintptr_t field = animal_.variables[a[0]];
        const std::string type = unreal.FieldType(field);
        const std::string variable = unreal.FieldName(field);
        const uintptr_t instance = animal_.instance.object;
        bool done = false;
        if (type == "FloatProperty") {
            done = unreal.SetFloat(instance, variable.c_str(), static_cast<float>(a[1]) / 100.0f);
        } else if (type == "BoolProperty") {
            done = unreal.SetBool(instance, variable.c_str(), a[1] != 0);
        } else if (const int32_t at = unreal.FieldOffset(field); at >= 0) {
            const int32_t size = std::clamp(unreal.FieldSize(field), 1, 4);
            const int32_t value = static_cast<int32_t>(a[1]);
            done = unreal.Write(instance + at, &value, static_cast<size_t>(size));
        }
        log("animal: " + variable + (done ? " set" : " not set"));
    } else if (name == "aplay" && !a.empty()) {
        if (!unreal.Alive(animal_.body) || a[0] < 0 || a[0] >= static_cast<int64_t>(animal_.animations.size()) ||
            !unreal.Alive(animal_.animations[a[0]]))
            return log("animal: nothing to play it on, or no such animation");
        uintptr_t animation = animal_.animations[a[0]].object;
        if (unreal.ClassName(animation) == "AnimMontage") {
            const auto segments = MontageSegments(unreal, animation);
            animation = segments.empty() ? 0 : segments.front().first;
        }
        Call play(playAnimation_);
        play.Set("NewAnimToPlay", animation).Set("bLooping", a.size() > 1 && a[1] != 0);
        log(std::string("animal: ") + (animation && unreal.Invoke(animal_.body.object, play) ? "plays " : "cannot play ") +
            (animation ? unreal.ObjectName(animation) : std::string("-")));
    } else if (name == "ride" || name == "unride" || name == "horse" || name == "prep") {
        // do model.horse: the game's own horse (BP_Horse_Male) 400 ahead of the character; do model.ride: the character mounts the
        // last one spawned with the game's own function (StartPawnMounting); do model.unride: gets off (StartPawnDismounting)
        if (name == "horse") {
            const uintptr_t cls = find(a.empty() ? 11 : a[0]);
            if (!cls) return;
            const uintptr_t root = objects.pawn ? unreal.Member(objects.pawn, "RootComponent") : 0;
            const int32_t atLocation = root ? unreal.PropertyOffset(root, "RelativeLocation") : -1;
            const int32_t atRotation = root ? unreal.PropertyOffset(root, "RelativeRotation") : -1;
            Vec where{};
            Rot turn{};
            if (atLocation < 0 || atRotation < 0 || !unreal.Read(root + atLocation, &where, sizeof(where)) ||
                !unreal.Read(root + atRotation, &turn, sizeof(turn)))
                return log("horse: where the character is cannot be read");
            const float yaw = turn.yaw * 3.14159265f / 180.0f;
            MoveState state{};
            state.x = where.x + std::cos(yaw) * 300;
            state.y = where.y + std::sin(yaw) * 300;
            state.z = where.z - meshZ_;
            state.yaw = turn.yaw - meshYaw_;
            const uintptr_t actor = SpawnActor(unreal, objects.world, cls, state, log);
            if (!actor) return log("horse: the game did not make it");
            animal_.spawned.push_back(unreal.Reference(actor));
            log("horse: " + unreal.ClassName(actor) + " made at " + std::to_string(static_cast<int>(state.x)) + " " +
                std::to_string(static_cast<int>(state.y)) + " " + std::to_string(static_cast<int>(state.z)));
            return;
        }
        if (animal_.spawned.empty() || !unreal.Alive(animal_.spawned.back())) return log("horse: none made (do model.horse)");
        const size_t pick = (name == "prep" || name == "ride") && !a.empty() && static_cast<size_t>(a[0]) < animal_.spawned.size() ? static_cast<size_t>(a[0]) : animal_.spawned.size() - 1;
        const uintptr_t horse = animal_.spawned[pick].object;
        struct Response {
            uint8_t status, custom, success;
        };
        const char* function = name == "ride" ? "StartPawnMounting" : name == "prep" ? "PrepareToMount" : "StartPawnDismounting";
        const Function description = unreal.Describe(unreal.FindFunction(objects.pawn, function));
        if (!description.object) return log(std::string("horse: the character has no ") + function);
        std::string params;
        for (const auto& [n, p] : description.params)
            params += " " + n + ":" + p.type + "@" + std::to_string(p.offset) + "+" + std::to_string(p.size);
        log(std::string("horse: ") + function + " takes" + params);
        Call call(description);
        if (name == "ride") {
            call.Set("newMountActor", horse).Set("linkedActor", uintptr_t{0});
        } else if (name == "prep") {
            call.Set("mountOrRider", horse).Set("linkedActor", uintptr_t{0});
        } else {
            call.Set("oldPawnMount", horse);
        }
        if (name == "ride") riderOnFoot = unreal.Reference(objects.pawn);
        const bool done = unreal.Invoke(objects.pawn, call);
        const Response response = call.Get<Response>(name == "prep" ? "Response" : "mountingResponse");
        log(std::string("horse: ") + function + (done ? " ran" : " was refused") + ", status " + std::to_string(response.status) +
            " custom " + std::to_string(response.custom) + " success " + std::to_string(response.success));
    } else if (name == "hbuy") {
        // do model.hbuy [OWNERSHIP]: the game's own way to make a horse (the animals manager's SpawnHusbandryAnimal, "Horse_Male")
        const auto managers = unreal.FindSubclassInstances("BP_AnimalsManager_C");
        if (managers.empty()) return log("hbuy: there is no animals manager in this world");
        const uintptr_t manager = managers.front();
        const Function description = unreal.Describe(unreal.FindFunction(manager, "SpawnHusbandryAnimal"));
        if (!description.object) return log("hbuy: the manager has no SpawnHusbandryAnimal");
        std::string params;
        for (const auto& [n, p] : description.params) params += " " + n + ":" + p.type + "@" + std::to_string(p.offset) + "+" + std::to_string(p.size);
        log("hbuy: SpawnHusbandryAnimal takes" + params);
        const uintptr_t root = objects.pawn ? unreal.Member(objects.pawn, "RootComponent") : 0;
        const int32_t atLocation = root ? unreal.PropertyOffset(root, "RelativeLocation") : -1;
        const int32_t atRotation = root ? unreal.PropertyOffset(root, "RelativeRotation") : -1;
        Vec where{};
        Rot turn{};
        if (atLocation < 0 || atRotation < 0 || !unreal.Read(root + atLocation, &where, sizeof(where)) ||
            !unreal.Read(root + atRotation, &turn, sizeof(turn)))
            return log("hbuy: where the character is cannot be read");
        struct Place {
            float rotation[4], translation[4], scale[4];
        };
        const float half = turn.yaw * 3.14159265f / 360.0f, yaw = turn.yaw * 3.14159265f / 180.0f;
        const Place place{{0, 0, std::sin(half), std::cos(half)},
                          {where.x + std::cos(yaw) * 300, where.y + std::sin(yaw) * 300, where.z, 0},
                          {1, 1, 1, 0}};
        bool allowed = false;
        const bool known = unreal.GetBool(manager, "AllowSpawnAnimals", &allowed);
        log(std::string("hbuy: AllowSpawnAnimals ") + (known ? (allowed ? "true" : "false") : "unknown"));
        if (known && !allowed) log(std::string("hbuy: AllowSpawnAnimals set ") + (unreal.SetBool(manager, "AllowSpawnAnimals", true) ? "true" : "failed"));
        for (const int64_t which : {11, 12}) find(which);  // the classes are in memory: a soft class pointer may only be resolved then
        {
            const Function lookup = unreal.Describe(unreal.FindFunction(manager, "GetAnimalDataByName"));
            if (lookup.object) {
                std::string text;
                for (const auto& [n, p] : lookup.params) text += " " + n + ":" + p.type + "@" + std::to_string(p.offset) + "+" + std::to_string(p.size);
                log("hbuy: GetAnimalDataByName takes" + text);
                for (const char* row : {"Horse_Male", "Cow", "Rat"}) {
                    Call call(lookup);
                    call.Set("AnimalName", data_.MakeName(unreal, row));
                    const bool ran = unreal.Invoke(manager, call);
                    log(std::string("hbuy: GetAnimalDataByName ") + row + (ran ? " ran" : " refused") + ", success " +
                        (call.Get<bool>("Success") ? "1" : "0"));
                }
            }
        }
        const auto buildings = unreal.FindSubclassInstances("BP_MasterBuilding_C");
        log("hbuy: " + std::to_string(buildings.size()) + " building(s) in the world");
        for (size_t i = 0; i < buildings.size() && i < 12; i++)
            log("hbuy: building " + std::to_string(i) + " " + unreal.ClassName(buildings[i]) + " " + unreal.ObjectName(buildings[i]));
        for (const char* row : {"Horse_Male"}) {
            const uint64_t horseName = data_.MakeName(unreal, row);
            const bool everyOwnership = !a.empty() && a[0] == 99;
            for (const int variant : {2, 3}) {
              for (int owner = everyOwnership ? 0 : (a.empty() ? 1 : static_cast<int>(a[0])); owner <= (everyOwnership ? 13 : (a.empty() ? 1 : static_cast<int>(a[0]))); owner++) {
                if (variant == 3 && everyOwnership) break;
                const bool save = variant & 1;
                const bool useTransform = variant < 2;
                // the building nearest to the character (the list's order is not the same twice)
                uintptr_t home = 0;
                {
                    Vec me{};
                    const Function mine = unreal.Describe(unreal.FindFunction(objects.pawn, "K2_GetActorLocation"));
                    Call mc(mine);
                    if (mine.object && unreal.Invoke(objects.pawn, mc)) me = mc.Get<Vec>("ReturnValue");
                    double best = 1e18;
                    for (const uintptr_t building : buildings) {
                        const Function f = unreal.Describe(unreal.FindFunction(building, "K2_GetActorLocation"));
                        Call c(f);
                        if (!f.object || !unreal.Invoke(building, c)) continue;
                        const Vec at = c.Get<Vec>("ReturnValue");
                        const double d = (at.x - me.x) * (at.x - me.x) + (at.y - me.y) * (at.y - me.y) + (at.z - me.z) * (at.z - me.z);
                        if (d < best) {
                            best = d;
                            home = building;
                        }
                    }
                    log("hbuy: home " + (home ? unreal.ObjectName(home) : std::string("-")) + " at " + std::to_string(static_cast<int>(std::sqrt(best))) + " cm");
                }
                const int ownership = owner;
                Call call(description);
                const auto set = [&](const char* prefix, const auto& value) {
                    for (const auto& [n, p] : description.params)
                        if (n.rfind(prefix, 0) == 0 && p.size == static_cast<int32_t>(sizeof(value))) {
                            call.Set(n.c_str(), value);
                            return;
                        }
                };
                set("Name", horseName);
                set("Ownership", static_cast<uint8_t>(ownership));
                set("UseTransform", useTransform);
                for (const auto& [n, p] : description.params)
                    if (n.rfind("Home", 0) == 0 && p.size == 8) call.Set(n.c_str(), static_cast<uintptr_t>(home));
                set("SpawnTransform", place);
                set("Save", save);
                set("RandomVariation", true);
                const bool ran = unreal.Invoke(manager, call);
                uintptr_t actor = 0;
                for (const auto& [n, p] : description.params)
                    if (n.rfind("Actor", 0) == 0 && p.size == 8) actor = call.Get<uintptr_t>(n.c_str());
                bool success = false;
                for (const auto& [n, p] : description.params)
                    if (n.rfind("Success", 0) == 0 && p.size == 1) success = call.Get<bool>(n.c_str());
                log(std::string("hbuy: ") + row + " ownership " + std::to_string(ownership) + " save " + (save ? "1" : "0") + " transform " + (useTransform ? "1" : "0") + " home " + (home ? "set" : "none") +
                    (ran ? " ran" : " was refused") + ", success " + (success ? "1" : "0") + ", actor " +
                    (actor ? unreal.ClassName(actor) : std::string("-")));
                if (actor) {
                    animal_.spawned.push_back(unreal.Reference(actor));
                    // beside the character, so that its own E can be tried
                    {
                        const Function put = unreal.Describe(unreal.FindFunction(actor, "K2_SetActorLocation"));
                        if (put.object) {
                            Call pc(put);
                            Vec to{place.translation[0], place.translation[1], place.translation[2]};
                            pc.Set("NewLocation", to);
                            pc.Set("bSweep", false);
                            pc.Set("bTeleport", true);
                            log(std::string("hbuy: the horse is put beside the character: ") + (unreal.Invoke(actor, pc) ? "yes" : "refused"));
                        }
                    }
                    if (!everyOwnership) return;
                }
              }
            }
        }
    } else if (name == "dis") {
        // do model.dis N: what the bytecode of a game function refers to (functions, properties, classes), in order. N: 0 the
        // animals manager's SpawnHusbandryAnimal, 1 its SpawnHusbandryAnimals, 2 the character's StartPawnMounting, 3 its PrepareToMount
        const auto managers = unreal.FindSubclassInstances("BP_AnimalsManager_C");
        const int64_t which = a.empty() ? 0 : a[0];
        const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
        const uintptr_t owner = which < 2 ? (managers.empty() ? 0 : managers.front()) : which >= 4 ? controller : objects.pawn;
        static const char* kFunctions[] = {"SpawnHusbandryAnimal", "SpawnHusbandryAnimals", "StartPawnMounting", "PrepareToMount",
                                           "MoveForwardBackwards", "Autorun", "SummonMount_Pressed"};
        const char* wanted = kFunctions[std::clamp<int64_t>(which, 0, 6)];
        const uintptr_t function = owner ? unreal.FindFunction(owner, wanted) : 0;
        if (!function) return log(std::string("dis: no ") + wanted);
        struct ScriptArray {
            uintptr_t data;
            int32_t num, max;
        } script{};
        if (!unreal.Read(function + 0x50, &script, sizeof(script)) || !script.data || script.num <= 0 || script.num > 200000)
            return log("dis: no bytecode at 0x50");
        std::vector<uint8_t> code(static_cast<size_t>(script.num));
        if (!unreal.Read(script.data, code.data(), code.size())) return log("dis: the bytecode cannot be read");
        log(std::string("dis: ") + wanted + " has " + std::to_string(script.num) + " byte(s) of bytecode");
        std::string last;
        for (size_t i = 0; i + 8 <= code.size(); i++) {
            uintptr_t value = 0;
            std::memcpy(&value, code.data() + i, 8);
            if (value < 0x10000 || value > 0x7FFFFFFFFFFFull || (value & 7)) continue;
            const std::string cls = unreal.ClassName(value);
            if (cls.empty() || cls.size() > 60) continue;
            const std::string text = cls + " " + unreal.OuterName(value) + "." + unreal.ObjectName(value);
            if (text == last) continue;
            last = text;
            log("dis: +" + std::to_string(i) + " " + text);
        }
    } else if (name == "hmove") {
        // do model.hmove: the movement state of the horse that was spawned last (or of the possessed pawn)
        uintptr_t horse = objects.pawn;
        if (!animal_.spawned.empty() && unreal.Alive(animal_.spawned.back())) horse = animal_.spawned.back().object;
        const uintptr_t movement = unreal.Member(horse, "CharacterMovement");
        log("hmove: " + unreal.ClassName(horse) + " movement " + (movement ? unreal.ClassName(movement) : std::string("-")));
        if (movement) {
            uint8_t mode = 0, custom = 0;
            if (const int32_t o = unreal.PropertyOffset(movement, "MovementMode"); o > 0 && unreal.Read(movement + o, &mode, 1))
                log("hmove: MovementMode " + std::to_string(mode));
            if (const int32_t o = unreal.PropertyOffset(movement, "CustomMovementMode"); o > 0 && unreal.Read(movement + o, &custom, 1))
                log("hmove: CustomMovementMode " + std::to_string(custom));
            Vec velocity{};
            if (const int32_t o = unreal.PropertyOffset(movement, "Velocity"); o > 0 && unreal.Read(movement + o, &velocity, sizeof(velocity)))
                log("hmove: Velocity " + std::to_string(static_cast<int>(velocity.x)) + " " + std::to_string(static_cast<int>(velocity.y)) + " " +
                    std::to_string(static_cast<int>(velocity.z)));
            for (const char* variable : {"MaxWalkSpeed", "MaxFlySpeed", "MaxAcceleration", "GravityScale", "JumpZVelocity"}) {
                float value = 0;
                if (unreal.GetFloat(movement, variable, &value)) log(std::string("hmove: ") + variable + " " + std::to_string(value));
            }
            for (const char* question : {"IsFlying", "IsFalling", "IsMovingOnGround", "IsSwimming"}) {
                const uintptr_t fn = unreal.FindFunction(movement, question);
                if (!fn) continue;
                const Function d = unreal.Describe(fn);
                Call c(d);
                if (unreal.Invoke(movement, c)) log(std::string("hmove: ") + question + " " + (c.Get<bool>("ReturnValue") ? "yes" : "no"));
            }
            bool active = false;
            if (unreal.GetBool(movement, "bConstrainToPlane", &active)) log(std::string("hmove: bConstrainToPlane ") + (active ? "1" : "0"));
        }
        for (const char* variable : {"MountedWalkSpeed", "MountedRunningSpeed", "MountedSprintingSpeed"}) {
            float value = 0;
            if (unreal.GetFloat(horse, variable, &value)) log(std::string("hmove: ") + variable + " " + std::to_string(value));
        }
        for (const char* variable : {"MountMovementType", "MountTurnDirection"}) {
            float value = 0;
            if (unreal.GetFloat(horse, variable, &value)) log(std::string("hmove: ") + variable + " " + std::to_string(value));
        }
    } else if (name == "hcams") {
        // do model.hcams: the view target of the camera manager, and every camera component with its owner and place
        const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
        const uintptr_t manager = controller ? unreal.Member(controller, "PlayerCameraManager") : 0;
        if (manager) {
            if (const int32_t o = unreal.PropertyOffset(manager, "ViewTarget"); o > 0) {
                const uintptr_t target = unreal.Pointer(manager + o);
                log("hcams: view target " + (target ? unreal.ClassName(target) + " " + unreal.ObjectName(target) : std::string("-")));
            }
        }
        for (const uintptr_t camera : unreal.FindSubclassInstances("CameraComponent")) {
            Vec at{};
            if (const int32_t o = unreal.PropertyOffset(camera, "RelativeLocation"); o > 0) unreal.Read(camera + o, &at, sizeof(at));
            bool active = false;
            unreal.GetBool(camera, "bIsActive", &active);
            const uintptr_t parent = unreal.Member(camera, "AttachParent");
            log("hcams: " + unreal.ClassName(camera) + " " + unreal.OuterName(camera) + "." + unreal.ObjectName(camera) + " relative " +
                std::to_string(static_cast<int>(at.x)) + " " + std::to_string(static_cast<int>(at.y)) + " " + std::to_string(static_cast<int>(at.z)) +
                (active ? " active" : " inactive") + " parent " + (parent ? unreal.ClassName(parent) + "." + unreal.ObjectName(parent) : std::string("-")));
        }
    } else if (name == "hdrive") {
        // do model.hdrive [AXIS=1] [FUNCTION]: calls the possessed horse's input function with the axis value, ten times
        std::string function = "MoveForward/Backwards_Axis";
        uintptr_t driven = objects.pawn;
        if (a.size() > 1 && a[1] == 2) {  // the controller's own input function, as the key axis calls it
            driven = unreal.Member(objects.pawn, "Controller");
            function = "MoveForwardBackwards";
        }
        if (a.size() > 1 && a[1] == 1 && !animal_.spawned.empty() && unreal.Alive(animal_.spawned.back())) driven = animal_.spawned.back().object;
        {
            const uintptr_t fn2 = unreal.FindFunction(objects.pawn, "GetCharacterMount");
            if (fn2) {
                const Function d2 = unreal.Describe(fn2);
                Call c2(d2);
                if (unreal.Invoke(objects.pawn, c2)) {
                    std::string text;
                    for (const auto& [n, p] : d2.params)
                        if (p.size == 8) text += " " + n + "=" + unreal.ClassName(c2.Get<uintptr_t>(n.c_str()));
                    log("hdrive: GetCharacterMount gives" + text);
                }
            }
        }
        const uintptr_t fn = unreal.FindFunction(driven, function);
        if (!fn) return log("hdrive: the pawn has no " + function);
        const Function description = unreal.Describe(fn);
        std::string text;
        for (const auto& [n, p] : description.params) text += " " + n + ":" + p.type + "@" + std::to_string(p.offset) + "+" + std::to_string(p.size);
        log("hdrive: " + function + " takes" + text);
        const float axis = a.empty() ? 1.0f : static_cast<float>(a[0]);
        for (int i = 0; i < 10; i++) {
            Call call(description);
            for (const auto& [n, p] : description.params)
                if (p.size == 4) call.Set(n.c_str(), axis);
            unreal.Invoke(driven, call);
        }
        log("hdrive: sent axis " + std::to_string(axis));
    } else if (name == "hint") {
        // do model.hint [FUNCTION: 0 Interact, 1 InteractStart, 2 InteractInput(true)]: the horse is interacted with as the player's E does
        const size_t index = a.size() > 1 ? static_cast<size_t>(a[1]) : animal_.spawned.size() - 1;
        if (animal_.spawned.empty() || index >= animal_.spawned.size() || !unreal.Alive(animal_.spawned[index])) return log("hint: no horse");
        const uintptr_t horse = animal_.spawned[index].object;
        static const char* kNames[] = {"Interact", "InteractStart", "InteractInput"};
        const char* wanted = kNames[std::clamp<int64_t>(a.empty() ? 0 : a[0], 0, 2)];
        const uintptr_t fn = unreal.FindFunction(horse, wanted);
        if (!fn) return log(std::string("hint: no ") + wanted);
        const Function description = unreal.Describe(fn);
        Call call(description);
        for (const auto& [n, p] : description.params) {
            if (n.rfind("BaseCharacter", 0) == 0 && p.size == 8) call.Set(n.c_str(), static_cast<uintptr_t>(objects.pawn));
            if (n.rfind("KeyDown", 0) == 0 && p.size == 1) call.Set(n.c_str(), true);
            if (n.rfind("Timer", 0) == 0 && p.size == 1) call.Set(n.c_str(), a.size() > 2 && a[2] == 1);
        }
        const bool ran = unreal.Invoke(horse, call);
        log(std::string("hint: ") + wanted + (ran ? " ran" : " was refused") + " on horse " + std::to_string(index));
        const uintptr_t rider = unreal.Member(objects.pawn, "MountRider");
        bool mounted = false, seated = false, mounting = false;
        if (rider) {
            unreal.GetBool(rider, "bIsMounted", &mounted);
            unreal.GetBool(rider, "bIsSeated", &seated);
        }
        unreal.GetBool(objects.pawn, "IsMounting", &mounting);
        log(std::string("hint: pawn ") + unreal.ClassName(objects.pawn) + " mounted " + (mounted ? "1" : "0") + " seated " + (seated ? "1" : "0") +
            " mounting " + (mounting ? "1" : "0"));
    } else if (name == "hsummon") {
        // do model.hsummon [0 SummonMount, 1 Server_SummonMount]: the game's own call of the player's horse (its key)
        static const char* kNames[] = {"SummonMount", "Server_SummonMount"};
        const char* wanted = kNames[std::clamp<int64_t>(a.empty() ? 0 : a[0], 0, 1)];
        const uintptr_t fn = unreal.FindFunction(objects.pawn, wanted);
        if (!fn) return log(std::string("hsummon: no ") + wanted);
        const Function description = unreal.Describe(fn);
        Call call(description);
        const bool ran = unreal.Invoke(objects.pawn, call);
        log(std::string("hsummon: ") + wanted + (ran ? " ran" : " was refused"));
        for (const uintptr_t horse : unreal.FindSubclassInstances("BP_AnimalBase_C")) {
            if (unreal.ClassName(horse).find("Horse") == std::string::npos) continue;
            uint8_t ownership = 0;
            if (const int32_t o = unreal.PropertyOffset(horse, "Ownership"); o > 0) unreal.Read(horse + o, &ownership, 1);
            Vec at{};
            const Function f = unreal.Describe(unreal.FindFunction(horse, "K2_GetActorLocation"));
            Call c(f);
            if (f.object && unreal.Invoke(horse, c)) at = c.Get<Vec>("ReturnValue");
            log("hsummon: horse " + unreal.ObjectName(horse) + " ownership " + std::to_string(ownership) + " at " +
                std::to_string(static_cast<int>(at.x)) + " " + std::to_string(static_cast<int>(at.y)) + " " + std::to_string(static_cast<int>(at.z)));
        }
    } else if (name == "hcan") {
        // do model.hcan: for each spawned horse what the game says of mounting it (IsMountableByPawn, CanMountActor, IsMountableActor)
        for (size_t i = 0; i < animal_.spawned.size(); i++) {
            if (!unreal.Alive(animal_.spawned[i])) continue;
            const uintptr_t horse = animal_.spawned[i].object;
            std::string text;
            for (const char* name2 : {"IsMountableByPawn", "IsInteractable", "IsSomeonesMount_BPI"}) {
                const uintptr_t fn = unreal.FindFunction(horse, name2);
                if (!fn) continue;
                const Function d = unreal.Describe(fn);
                Call call(d);
                for (const auto& [n, p] : d.params)
                    if ((n.rfind("newRider", 0) == 0 || n.rfind("rider", 0) == 0 || n.rfind("BaseCharacter", 0) == 0) && p.size == 8) call.Set(n.c_str(), static_cast<uintptr_t>(objects.pawn));
                const bool ran = unreal.Invoke(horse, call);
                text += std::string(" ") + name2 + "=";
                if (!ran) { text += "refused"; continue; }
                for (const auto& [n, p] : d.params)
                    if (p.size == 1)
                        text += n + ":" + (call.Get<bool>(n.c_str()) ? "1" : "0") + ",";
            }
            uint8_t ownership = 0;
            if (const int32_t o = unreal.PropertyOffset(horse, "Ownership"); o > 0) unreal.Read(horse + o, &ownership, 1);
            log("hcan: horse " + std::to_string(i) + " ownership " + std::to_string(ownership) + text);
        }
    } else if (name == "hposs") {
        // do model.hposs [0 character takes the controller back, 1 the horse again]: who the controller possesses while the character rides
        if (!unreal.Alive(riderOnFoot)) return log("hposs: no rider was remembered (do model.ride first)");
        const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
        if (!controller) return log("hposs: the pawn has no controller");
        const uintptr_t target = !a.empty() && a[0] == 1 && !animal_.spawned.empty() ? animal_.spawned.back().object : riderOnFoot.object;
        const Function description = unreal.Describe(unreal.FindFunction(controller, "Possess"));
        if (!description.object) return log("hposs: no Possess");
        Call call(description);
        call.Set("InPawn", target);
        const bool ran = unreal.Invoke(controller, call);
        log(std::string("hposs: Possess ") + unreal.ClassName(target) + (ran ? " ran" : " was refused"));
    } else if (name == "hctl") {
        // do model.hctl [1 = stop the horse's AI controller: UnPossess]: who controls the horse that was spawned last
        if (animal_.spawned.empty() || !unreal.Alive(animal_.spawned.back())) return log("hctl: no horse");
        const uintptr_t horse = animal_.spawned.back().object;
        const uintptr_t controller = unreal.Member(horse, "Controller");
        log("hctl: horse controller " + (controller ? unreal.ClassName(controller) : std::string("-")) + ", rider's controller " +
            [&] { const uintptr_t c = unreal.Member(objects.pawn, "Controller"); return c ? unreal.ClassName(c) : std::string("-"); }());
        for (const char* variable : {"bRunPhysicsWithNoController"}) {
            const uintptr_t movement = unreal.Member(horse, "CharacterMovement");
            bool value = false;
            if (movement && unreal.GetBool(movement, variable, &value)) log(std::string("hctl: ") + variable + " " + (value ? "1" : "0"));
        }
        if (!a.empty() && a[0] == 1 && controller) {
            const Function d = unreal.Describe(unreal.FindFunction(controller, "UnPossess"));
            Call c(d);
            log(std::string("hctl: UnPossess ") + (d.object && unreal.Invoke(controller, c) ? "ran" : "refused"));
        }
    } else if (name == "fin" || name == "ccam" || name == "rel") {
        // do model.fin: the character's OnMountingPawnFinished(horse), the last step of the game's mounting (camera change, inputs
        // released, mount stats); do model.ccam [USE_PLAYER_CAMERA=0 BLEND=0.5]: Change Camera; do model.rel: ReleasePlayerInputs.
        const uintptr_t rider = unreal.Alive(riderOnFoot) ? riderOnFoot.object : objects.pawn;
        if (animal_.spawned.empty() || !unreal.Alive(animal_.spawned.back())) return log("fin: no horse");
        const uintptr_t horse = animal_.spawned.back().object;
        const char* function = name == "fin" ? "OnMountingPawnFinished" : name == "ccam" ? "Change Camera" : "ReleasePlayerInputs";
        const uintptr_t fn = unreal.FindFunction(rider, function);
        if (!fn) return log(std::string("fin: no ") + function);
        const Function description = unreal.Describe(fn);
        Call call(description);
        for (const auto& [n, p] : description.params) {
            if (n.rfind("newMountActor", 0) == 0 && p.size == 8) call.Set(n.c_str(), static_cast<uintptr_t>(horse));
            if (n.rfind("bUsePlayerCamera", 0) == 0 && p.size == 1) call.Set(n.c_str(), !a.empty() && a[0] != 0);
            if (n.rfind("BlendTime", 0) == 0 && p.size == 4) call.Set(n.c_str(), 0.5f);
        }
        const bool ran = unreal.Invoke(rider, call);
        log(std::string("fin: ") + function + (ran ? " ran" : " was refused") + " on " + unreal.ClassName(rider));
    } else if (name == "hkey") {
        // do model.hkey [0 press, 1 release]: the game's own E on the character (PressedInput_InteractAction(Key E)), as when the
        // key is pressed while the crosshair is on the horse
        const bool release = !a.empty() && a[0] == 1;
        const char* function = release ? "ReleasedInput_InteractAction" : "PressedInput_InteractAction";
        const uintptr_t fn = unreal.FindFunction(objects.pawn, function);
        if (!fn) return log(std::string("hkey: no ") + function);
        const Function description = unreal.Describe(fn);
        Call call(description);
        for (const auto& [n, p] : description.params) {
            if (n.rfind("Key", 0) != 0) continue;
            if (p.size == 24) {
                std::array<uint8_t, 24> key{};
                const uint64_t keyName = data_.MakeName(unreal, "E");
                std::memcpy(key.data(), &keyName, 8);
                call.Set(n.c_str(), key);
            } else {
                log("hkey: Key has " + std::to_string(p.size) + " byte(s)");
            }
        }
        log(std::string("hkey: ") + function + (unreal.Invoke(objects.pawn, call) ? " ran" : " was refused"));
    } else if (name == "cride" || name == "cdis") {
        // do model.cride [N]: the plugin's own way, through the controller (PC_Player.BeginMountingActor(horse N)); do model.cdis:
        // BeginDismountingActor. The controller keeps the rider as its owned pawn, so its input reaches the horse.
        const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
        if (!controller) return log("cride: the pawn has no controller");
        const bool mount = name == "cride";
        const char* function = mount ? "BeginMountingActor" : "BeginDismountingActor";
        const uintptr_t fn = unreal.FindFunction(controller, function);
        if (!fn) return log(std::string("cride: the controller has no ") + function);
        const Function description = unreal.Describe(fn);
        std::string params;
        for (const auto& [n, p] : description.params) params += " " + n + ":" + p.type + "@" + std::to_string(p.offset) + "+" + std::to_string(p.size);
        log(std::string("cride: ") + function + " takes" + params);
        Call call(description);
        if (mount) {
            if (animal_.spawned.empty()) return log("cride: no horse");
            const size_t pick = !a.empty() && static_cast<size_t>(a[0]) < animal_.spawned.size() ? static_cast<size_t>(a[0]) : animal_.spawned.size() - 1;
            call.Set("newMount", static_cast<uintptr_t>(animal_.spawned[pick].object)).Set("linkedActor", uintptr_t{0});
            riderOnFoot = unreal.Reference(objects.pawn);
        }
        const bool ran = unreal.Invoke(controller, call);
        struct Response {
            uint8_t status, custom, success;
        };
        const Response response = call.Get<Response>(mount ? "mountingResponse" : "Response");
        log(std::string("cride: ") + function + (ran ? " ran" : " was refused") + ", status " + std::to_string(response.status) + " success " +
            std::to_string(response.success));
    } else if (name == "hrc") {
        // do model.hrc: what the controller's rider component holds, and what PC_Player.GetCharacterMount says
        const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
        if (!controller) return log("hrc: no controller");
        log("hrc: controller " + unreal.ClassName(controller) + ", pawn " + unreal.ClassName(objects.pawn));
        const uintptr_t component = unreal.Member(controller, "riderController");
        if (component) {
            for (const char* member : {"ownedPawn", "mountActor", "LinkedMountActor"}) {
                const uintptr_t value = unreal.Member(component, member);
                log(std::string("hrc: riderController.") + member + " = " + (value ? unreal.ClassName(value) : std::string("-")));
            }
        } else {
            log("hrc: no riderController component");
        }
        const uintptr_t fn = unreal.FindFunction(controller, "GetCharacterMount");
        if (fn) {
            const Function d = unreal.Describe(fn);
            Call c(d);
            if (unreal.Invoke(controller, c)) {
                std::string text;
                for (const auto& [n, p] : d.params)
                    if (p.size == 8) text += " " + n + "=" + unreal.ClassName(c.Get<uintptr_t>(n.c_str()));
                log("hrc: GetCharacterMount gives" + text);
            }
        }
        {
            if (const int32_t o = unreal.PropertyOffset(controller, "InputMode"); o > 0) {
                uint8_t mode = 0;
                unreal.Read(controller + o, &mode, 1);
                log("hrc: InputMode " + std::to_string(mode) + " (" + unreal.PropertyType(controller, "InputMode") + ")");
            }
            for (const char* variable : {"PlayerCharacterReference", "SpectatorPawnReference"}) {
                const uintptr_t value = unreal.Member(controller, variable);
                log(std::string("hrc: ") + variable + " = " + (value ? unreal.ClassName(value) : std::string("-")));
            }
            for (const char* variable : {"LockCameraPosition", "IsAutorunOn", "SprintOnHold"}) {
                bool value = false;
                if (unreal.GetBool(controller, variable, &value)) log(std::string("hrc: ") + variable + " " + (value ? "1" : "0"));
            }
        }
        for (const char* question : {"GetWidgetToFocusInputOn", "IsMoveInputIgnored", "IsLookInputIgnored"}) {
            const uintptr_t f2 = unreal.FindFunction(controller, question);
            if (!f2) continue;
            const Function d = unreal.Describe(f2);
            Call c(d);
            if (!unreal.Invoke(controller, c)) continue;
            std::string text;
            for (const auto& [n, p] : d.params) {
                if (p.size == 8) text += " " + n + "=" + (c.Get<uintptr_t>(n.c_str()) ? "set" : "none");
                if (p.size == 1) text += " " + n + "=" + (c.Get<bool>(n.c_str()) ? "1" : "0");
            }
            log(std::string("hrc: ") + question + text);
        }
    } else if (name == "hmode") {
        // do model.hmode N: the controller's InputMode byte set to N (the mounting leaves it at 2 and the controller's
        // forward and backward input checks it)
        const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
        const int32_t o = controller ? unreal.PropertyOffset(controller, "InputMode") : -1;
        if (o <= 0 || a.empty()) return log("hmode: no controller or no value");
        const uint8_t value = static_cast<uint8_t>(a[0]);
        log(std::string("hmode: InputMode := ") + std::to_string(value) + (unreal.Write(controller + o, &value, 1) ? " done" : " failed"));
    } else if (name == "hbpi") {
        // do model.hbpi N: a mount-interface call on the last horse (0 ChangeMountBehvaiorTree_BPI(false), 1 (true), 2 WasMounted_BPI,
        // 3 MountSummon_BPI, 4 MountStop, 5 SetShouldSprint(true), 6 SetPlayerID_BPI(the character's id))
        if (animal_.spawned.empty() || !unreal.Alive(animal_.spawned.back())) return log("hbpi: no horse");
        const uintptr_t horse = animal_.spawned.back().object;
        static const char* kNames[] = {"ChangeMountBehvaiorTree_BPI", "ChangeMountBehvaiorTree_BPI", "WasMounted_BPI", "MountSummon_BPI",
                                       "MountStop", "SetShouldSprint", "SetPlayerID_BPI"};
        const int64_t which = std::clamp<int64_t>(a.empty() ? 0 : a[0], 0, 6);
        const uintptr_t fn = unreal.FindFunction(horse, kNames[which]);
        if (!fn) return log(std::string("hbpi: the horse has no ") + kNames[which]);
        const Function description = unreal.Describe(fn);
        std::string text;
        for (const auto& [n, p] : description.params) text += " " + n + ":" + p.type + "@" + std::to_string(p.offset) + "+" + std::to_string(p.size);
        Call call(description);
        for (const auto& [n, p] : description.params) {
            if (p.size == 1) call.Set(n.c_str(), which == 1 || which == 5);
        }
        const bool ran = unreal.Invoke(horse, call);
        log(std::string("hbpi: ") + kNames[which] + " takes" + text + (ran ? " ran" : " was refused"));
    } else if (name == "hstate") {
        // do model.hstate: what the horse's forward-axis event looks at (HasDriver, PlayerReference and its blocking flags)
        if (animal_.spawned.empty() || !unreal.Alive(animal_.spawned.back())) return log("hstate: no horse");
        const uintptr_t horse = animal_.spawned.back().object;
        const uintptr_t reference = unreal.Member(horse, "PlayerReference");
        log(std::string("hstate: PlayerReference ") + (reference ? unreal.ClassName(reference) : std::string("-")));
        if (const uintptr_t fn = unreal.FindFunction(horse, "HasDriver")) {
            const Function d = unreal.Describe(fn);
            Call c(d);
            if (unreal.Invoke(horse, c)) {
                std::string text;
                for (const auto& [n, p] : d.params) if (p.size == 1) text += " " + n + "=" + (c.Get<bool>(n.c_str()) ? "1" : "0");
                log("hstate: HasDriver" + text);
            }
        }
        float forward = 0;
        if (unreal.GetFloat(horse, "TargetMountInputForward", &forward)) log("hstate: TargetMountInputForward " + std::to_string(forward));
        for (const uintptr_t who : {reference, objects.pawn}) {
            if (!who) continue;
            std::string text;
            for (const char* flag : {"bLockMovement", "Inventory Open", "BlockCraftingMenuMovement", "BlockModificationMenuMovement", "IsCrafting", "InputDisabled", "bIsInDialogue"}) {
                bool value = false;
                if (unreal.GetBool(who, flag, &value)) text += std::string(" ") + flag + "=" + (value ? "1" : "0");
            }
            log("hstate: " + unreal.ClassName(who) + text);
        }
    } else if (name == "pcam") {
        // do model.pcam: the game's camera settings of the pawn and the spring arms (the third person on a horse, with a sword)
        const uintptr_t pawn = objects.pawn;
        if (!pawn) return log("pcam: no pawn");
        std::string text = "pcam:";
        const auto floats = [&](const char* name, int count) {
            const int32_t at = unreal.PropertyOffset(pawn, name);
            float v[64] = {};
            text += std::string(" ") + name + "=";
            if (at <= 0 || count > 64 || !unreal.Read(pawn + static_cast<uintptr_t>(at), v, count * sizeof(float))) { text += "?"; return; }
            for (int i = 0; i < count; i++) text += (i ? "," : "") + std::to_string(v[i]).substr(0, 8);
        };
        floats("CurrentCameraSettings", 5);
        floats("TP_CameraDistance_Temp", 1);
        floats("MountCameraRotation", 3);
        for (const char* arm : {"TP_SpringArm", "FP_SpringArm"}) {
            const uintptr_t on = unreal.Member(pawn, arm);
            float length = -1, lag = -1;
            if (on) unreal.GetFloat(on, "TargetArmLength", &length), unreal.GetFloat(on, "CameraLagSpeed", &lag);
            text += std::string(" ") + arm + ".len=" + std::to_string(length).substr(0, 8);
            for (const char* key : {"SocketOffset", "TargetOffset"}) {
                const int32_t at = on ? unreal.PropertyOffset(on, key) : -1;
                double v[3] = {};
                if (at > 0 && unreal.Read(on + static_cast<uintptr_t>(at), v, sizeof(v))) text += std::string(" ") + key + "=" + std::to_string(static_cast<int>(v[0])) + "," + std::to_string(static_cast<int>(v[1])) + "," + std::to_string(static_cast<int>(v[2]));
            }
        }
        if (const uintptr_t controller = unreal.Member(pawn, "Controller")) {
            if (const uintptr_t manager = unreal.Member(controller, "PlayerCameraManager")) {
                const int32_t at = unreal.PropertyOffset(manager, "ViewTarget");
                uint64_t target = 0;
                if (at > 0 && unreal.Read(manager + static_cast<uintptr_t>(at), &target, sizeof(target)))
                    text += " viewTarget=" + (target ? unreal.ClassName(static_cast<uintptr_t>(target)) : std::string("none")) + (target == pawn ? "(pawn)" : "");
                if (const int32_t o = unreal.PropertyOffset(controller, "ControlRotation"); o > 0) {
                    float r[3] = {};
                    if (unreal.Read(controller + static_cast<uintptr_t>(o), r, sizeof(r)))
                        text += " control=" + std::to_string(static_cast<int>(r[0])) + "," + std::to_string(static_cast<int>(r[1]));
                }
                if (const Function rot = unreal.Describe(unreal.FindFunction(manager, "GetCameraRotation")); rot.object) {
                    Call c(rot);
                    if (unreal.Invoke(manager, c)) {
                        struct Rot3 { float pitch, yaw, roll; };
                        const Rot3 r = c.Get<Rot3>("ReturnValue");
                        text += " cameraRot=" + std::to_string(static_cast<int>(r.pitch)) + "," + std::to_string(static_cast<int>(r.yaw));
                    }
                }
                const Function where = unreal.Describe(unreal.FindFunction(manager, "GetCameraLocation"));
                if (where.object) {
                    Call c(where);
                    if (unreal.Invoke(manager, c)) {
                        struct Vec3 { float x, y, z; };
                        const Vec3 v = c.Get<Vec3>("ReturnValue");
                        text += " camera=" + std::to_string(static_cast<int>(v.x)) + "," + std::to_string(static_cast<int>(v.y)) + "," + std::to_string(static_cast<int>(v.z));
                    }
                }
            }
        }
        {
            const Function where = unreal.Describe(unreal.FindFunction(pawn, "K2_GetActorLocation"));
            if (where.object) {
                Call c(where);
                if (unreal.Invoke(pawn, c)) {
                    struct Vec3 { float x, y, z; };
                        const Vec3 v = c.Get<Vec3>("ReturnValue");
                    text += " pawn=" + std::to_string(static_cast<int>(v.x)) + "," + std::to_string(static_cast<int>(v.y)) + "," + std::to_string(static_cast<int>(v.z));
                }
            }
        }
        if (const uintptr_t controller = unreal.Member(pawn, "Controller")) {
            const uintptr_t component = unreal.Member(controller, "riderController");
            const uintptr_t horse = component ? unreal.Member(component, "mountActor") : 0;
            text += " mount=" + (horse ? unreal.ClassName(horse) : std::string("none"));
            if (const Function rot = unreal.Describe(horse ? unreal.FindFunction(horse, "GetMountCameraRotation") : 0); rot.object) {
                Call c(rot);
                if (unreal.Invoke(horse, c)) {
                    struct Rot3 { float pitch, yaw, roll; };
                    const Rot3 r = c.Get<Rot3>("Rotation");
                    text += " mountCam=" + std::to_string(static_cast<int>(r.pitch)) + "," + std::to_string(static_cast<int>(r.yaw));
                }
            }
            if (horse) {
                if (const uintptr_t hc = unreal.Member(horse, "Controller")) {
                    if (const int32_t o = unreal.PropertyOffset(hc, "ControlRotation"); o > 0) {
                        float r[3] = {};
                        if (unreal.Read(hc + static_cast<uintptr_t>(o), r, sizeof(r)))
                            text += " horseControl=" + std::to_string(static_cast<int>(r[0])) + "," + std::to_string(static_cast<int>(r[1]));
                    }
                }
                for (const char* name : {"SpringArm", "MountSpringArm", "CameraArm", "Camera"}) {
                    if (const uintptr_t arm = unreal.Member(horse, name)) {
                        const int32_t o = unreal.PropertyOffset(arm, "RelativeRotation");
                        float r[3] = {};
                        if (o > 0 && unreal.Read(arm + static_cast<uintptr_t>(o), r, sizeof(r)))
                            text += std::string(" ") + name + "Rel=" + std::to_string(static_cast<int>(r[0])) + "," + std::to_string(static_cast<int>(r[1]));
                    }
                }
            }
        }
        for (const char* flag : {"PlayerCamera", "LimitPlayerCamera"}) {
            bool value = false;
            if (unreal.GetBool(pawn, flag, &value)) text += std::string(" ") + flag + "=" + (value ? "1" : "0");
        }
        log(text);
    } else if (name == "ranim") {
        // do model.ranim: what the rider's animation blueprint and the pawn say about the mount (the rider's pose on a horse)
        const uintptr_t pawn = objects.pawn;
        const uintptr_t mesh = pawn ? unreal.Member(pawn, "Mesh") : 0;
        const uintptr_t instance = mesh ? unreal.Member(mesh, "AnimScriptInstance") : 0;
        std::string text = "ranim: instance " + (instance ? unreal.ClassName(instance) : std::string("none"));
        const auto bytes = [&](uintptr_t on, const char* who, std::initializer_list<const char*> names) {
            for (const char* one : names) {
                const int32_t at = on ? unreal.PropertyOffset(on, one) : -1;
                uint8_t v = 255;
                if (at > 0 && unreal.Read(on + static_cast<uintptr_t>(at), &v, 1)) text += std::string(" ") + who + "." + one + "=" + std::to_string(v);
            }
        };
        const auto floats = [&](uintptr_t on, const char* who, std::initializer_list<const char*> names) {
            for (const char* one : names) {
                float v = -1;
                if (on && unreal.GetFloat(on, one, &v)) text += std::string(" ") + who + "." + one + "=" + std::to_string(v);
            }
        };
        bytes(instance, "anim", {"IsMounted", "IsMountUsingSpecialAnim", "UseMountSpecial", "MountAnimalType", "MountMovementMode"});
        floats(instance, "anim", {"MountMovementType", "MountTurnDirection", "OnMountSpineRotationX"});
        bytes(pawn, "pawn", {"MountAnimalType"});
        floats(pawn, "pawn", {"MountMovementType", "MountTurnDirection"});
        if (mesh) {
            uint8_t mode = 255;
            if (const int32_t o = unreal.PropertyOffset(mesh, "AnimationMode"); o > 0) unreal.Read(mesh + o, &mode, 1);
            text += " AnimationMode=" + std::to_string(mode);
        }
        log(text);
    } else if (name == "pstate") {
        // do model.pstate: why the character on foot does not move (flags of the pawn, its movement, the controller)
        const uintptr_t pawn = objects.pawn;
        if (!pawn) return log("pstate: no pawn");
        std::string text = unreal.ClassName(pawn);
        for (const char* flag : {"IsDismounting", "IsMounting", "bLockMovement", "Inventory Open", "BlockCraftingMenuMovement", "InputDisabled", "bIsInDialogue", "IsAttached", "IsMounted", "ShouldRagdollOnDismount", "IgnoreDismountingAnimation"}) {
            bool value = false;
            if (unreal.GetBool(pawn, flag, &value)) text += std::string(" ") + flag + "=" + (value ? "1" : "0");
        }
        if (const uintptr_t move = unreal.Member(pawn, "CharacterMovement")) {
            uint8_t mode = 255;
            if (const int32_t o = unreal.PropertyOffset(move, "MovementMode"); o > 0) unreal.Read(move + o, &mode, 1);
            float max = -1;
            unreal.GetFloat(move, "MaxWalkSpeed", &max);
            text += " MovementMode=" + std::to_string(mode) + " MaxWalkSpeed=" + std::to_string(max);
        }
        if (const uintptr_t controller = unreal.Member(pawn, "Controller")) {
            uint8_t mode = 255;
            if (const int32_t o = unreal.PropertyOffset(controller, "InputMode"); o > 0) unreal.Read(controller + o, &mode, 1);
            text += " InputMode=" + std::to_string(mode) + " controller=" + unreal.ClassName(controller);
            bool value = false;
            for (const char* flag : {"IgnoreMoveInput", "IgnoreLookInput"})
                if (unreal.GetBool(controller, flag, &value)) text += std::string(" ") + flag + "=" + (value ? "1" : "0");
        }
        const auto ask = [&](uintptr_t on, const char* function) {
            const uintptr_t fn = on ? unreal.FindFunction(on, function) : 0;
            if (!fn) return std::string(" ") + function + "=?";
            const Function d = unreal.Describe(fn);
            Call c(d);
            if (!unreal.Invoke(on, c)) return std::string(" ") + function + "=refused";
            return std::string(" ") + function + (c.Get<bool>("ReturnValue") ? "=1" : "=0");
        };
        const uintptr_t move = unreal.Member(pawn, "CharacterMovement");
        const uintptr_t controller = unreal.Member(pawn, "Controller");
        for (const char* f : {"IsFalling", "IsMovingOnGround", "IsFlying", "IsSwimming", "IsActive", "IsComponentTickEnabled", "IsRegistered"}) text += ask(move, f);
        for (const char* f : {"IsMoveInputIgnored", "IsLookInputIgnored"}) text += ask(controller, f);
        for (const char* component : {"TP_Camera", "FP_Camera", "TP_SpringArm", "FP_SpringArm"})
            text += std::string(" ") + component + ask(unreal.Member(pawn, component), "IsActive");
        if (const uintptr_t root = unreal.Member(pawn, "RootComponent")) {
            const uintptr_t parent = unreal.Member(root, "AttachParent");
            text += " attachedTo=" + (parent ? unreal.ClassName(parent) + "/" + unreal.ObjectName(parent) : std::string("-"));
            for (const char* flag : {"bSimulatePhysics"}) {
                bool value = false;
                if (unreal.GetBool(root, flag, &value)) text += std::string(" ") + flag + "=" + (value ? "1" : "0");
            }
        }
        if (const uintptr_t mesh = unreal.Member(pawn, "Mesh")) {
            const uintptr_t parent = unreal.Member(mesh, "AttachParent");
            text += " meshOn=" + (parent ? unreal.ClassName(parent) + "/" + unreal.ObjectName(parent) : std::string("-"));
        }
        log("pstate: " + text);
        for (const uintptr_t who : unreal.FindSubclassInstances("BP_PlayerCharacter_C")) {
            std::string at = "?";
            if (const uintptr_t fn = unreal.FindFunction(who, "K2_GetActorLocation")) {
                const Function d = unreal.Describe(fn);
                Call c(d);
                if (unreal.Invoke(who, c)) {
                    const Vec v = c.Get<Vec>("ReturnValue");
                    at = std::to_string(static_cast<int>(v.x)) + " " + std::to_string(static_cast<int>(v.y)) + " " + std::to_string(static_cast<int>(v.z));
                }
            }
            const uintptr_t pc = unreal.Member(who, "Controller");
            log("pstate: player pawn " + unreal.ObjectName(who) + (who == pawn ? " (ours)" : "") + " at " + at + " controller " + (pc ? unreal.ClassName(pc) : std::string("-")));
        }
    } else if (name == "pquery") {
        // do model.pquery: what the controller's forward-axis event asks (IsDrunk, IsMounted, GetCharacterMount) and what the game answers
        const uintptr_t pawn = objects.pawn;
        const uintptr_t controller = pawn ? unreal.Member(pawn, "Controller") : 0;
        if (!controller) return log("pquery: no controller");
        for (const uintptr_t on : {controller, pawn}) {
            for (const char* function : {"IsAnyRadialMenuOpen", "IsDrunk", "IsMounted", "GetCharacterMount", "GetCharacterPawn", "IsAnyMenuOpen", "CanSwitchToTP", "IsRagdolling", "IsFalling", "GetIsThirdPerson", "IsThirdPerson", "IsInTP"}) {
                const uintptr_t fn = unreal.FindFunction(on, function);
                if (!fn) continue;
                const Function d = unreal.Describe(fn);
                Call c(d);
                std::string text = unreal.ClassName(on) + "." + function;
                if (!unreal.Invoke(on, c)) { log("pquery: " + text + " refused"); continue; }
                for (const auto& [n, prm] : d.params) {
                    if (prm.size == 1) text += " " + n + "=" + (c.Get<bool>(n.c_str()) ? "1" : "0");
                    else if (prm.size == 8) {
                        const uintptr_t v = c.Get<uintptr_t>(n.c_str());
                        text += " " + n + "=" + (v ? unreal.ClassName(v) : std::string("-"));
                    }
                }
                log("pquery: " + text);
            }
        }
    } else if (name == "pmount") {
        // do model.pmount [N]: the rider component of the pawn (what the game thinks of the mount); N 1 = PawnFinishedDismounting,
        // 2 = Reset, 3 = the pawn's OnDismountingPawnFinished with no mount
        const int64_t what = a.empty() ? 0 : a[0];
        for (const uintptr_t component : unreal.FindSubclassInstances("MountRiderComponent")) {
            bool mounted = false, seated = false;
            unreal.GetBool(component, "bIsMounted", &mounted);
            unreal.GetBool(component, "bIsSeated", &seated);
            const uintptr_t current = unreal.Member(component, "currentMount");
            const uintptr_t previous = unreal.Member(component, "previousMount");
            const uintptr_t owner = unreal.Member(component, "owningPawn");
            log(std::string("pmount: ") + unreal.ObjectName(component) + " mounted=" + (mounted ? "1" : "0") + " seated=" + (seated ? "1" : "0") +
                " current=" + (current ? unreal.ClassName(current) : std::string("-")) + " previous=" + (previous ? unreal.ClassName(previous) : std::string("-")) +
                " owner=" + (owner ? unreal.ClassName(owner) : std::string("-")) + (owner == objects.pawn ? " (ours)" : ""));
            if (owner != objects.pawn && unreal.Member(objects.pawn, "MountRiderComponent") != component) continue;
            const char* function = what == 1 ? "PawnFinishedDismounting" : what == 2 ? "Reset" : nullptr;
            if (!function) continue;
            const uintptr_t fn = unreal.FindFunction(component, function);
            if (!fn) { log(std::string("pmount: no ") + function); continue; }
            const Function d = unreal.Describe(fn);
            Call c(d);
            log(std::string("pmount: ") + function + (unreal.Invoke(component, c) ? " ran" : " refused"));
        }
    } else if (name == "pdetach") {
        // do model.pdetach: the pawn is let go of what it is attached to, and its movement set to walking
        const uintptr_t pawn = objects.pawn;
        if (!pawn) return log("pdetach: no pawn");
        const uintptr_t fn = unreal.FindFunction(pawn, "K2_DetachFromActor");
        if (fn) {
            const Function d = unreal.Describe(fn);
            Call c(d);
            log(std::string("pdetach: ") + (unreal.Invoke(pawn, c) ? "ran" : "refused"));
        } else {
            log("pdetach: no K2_DetachFromActor");
        }
        if (const uintptr_t move = unreal.Member(pawn, "CharacterMovement")) {
            if (const uintptr_t set = unreal.FindFunction(move, "SetMovementMode")) {
                const Function d = unreal.Describe(set);
                Call c(d);
                c.Set("NewMovementMode", static_cast<uint8_t>(1));
                log(std::string("pdetach: SetMovementMode(walking) ") + (unreal.Invoke(move, c) ? "ran" : "refused"));
            }
        }
    } else if (name == "hplayer") {
        // do model.hplayer: the horse's PlayerReference := the rider (what the forward-axis event needs before it takes input)
        if (animal_.spawned.empty() || !unreal.Alive(animal_.spawned.back())) return log("hplayer: no horse");
        const uintptr_t horse = animal_.spawned.back().object;
        const uintptr_t rider = riderOnFoot.object ? static_cast<uintptr_t>(riderOnFoot.object) : 0;
        const int32_t o = unreal.PropertyOffset(horse, "PlayerReference");
        if (o <= 0 || !rider) return log("hplayer: no property or no rider");
        const uint64_t value = rider;
        log(std::string("hplayer: PlayerReference := ") + unreal.ClassName(rider) + (unreal.Write(horse + o, &value, 8) ? " done" : " failed"));
    } else if (name == "aim") {
        // do model.aim [WHAT] [STRETCH x100]: the game's own bow drawing on what the character holds (BPI_RangeHoldable of the
        // held item, and the character's own StartAiming/StopAiming): 0 StartAiming, 1 StopAiming, 2 SetAnimBowStretch,
        // 3 PlayShootMontage, 4 PlayReloadMontage, 5 pawn Aiming := true, 6 Aiming := false, 7 state
        const int64_t what = a.empty() ? 7 : a[0];
        const uintptr_t pawn = objects.pawn;
        const uintptr_t held = pawn ? unreal.Member(pawn, "HeldItem") : 0;
        if (!pawn || !held) return log("aim: nothing is held");
        const auto call = [&](uintptr_t target, const char* function, const std::function<void(Call&)>& set) {
            const Function f = unreal.Describe(unreal.FindFunction(target, function));
            if (!f.object) return log(std::string("aim: ") + unreal.ClassName(target) + " has no " + function);
            Call c(f);
            if (set) set(c);
            log(std::string("aim: ") + unreal.ClassName(target) + "." + function + (unreal.Invoke(target, c) ? " ran" : " was refused"));
        };
        if (what == 0) { call(held, "StartAiming", nullptr); call(pawn, "StartAiming", nullptr); }
        else if (what == 1) { call(held, "StopAiming", nullptr); call(pawn, "StopAiming", nullptr); }
        else if (what == 2) call(held, "SetAnimBowStretch", [&](Call& c) { c.Set("Stretch", (a.size() > 1 ? a[1] : 100) / 100.0f); });
        else if (what == 3) call(held, "PlayShootMontage", nullptr);
        else if (what == 4) call(held, "PlayReloadMontage", nullptr);
        else if (what >= 8 && what <= 11)
            call(held, what < 10 ? "LeftMouseInput" : "RightMouseInput", [&](Call& c) { c.Set("KeyDown", what == 8 || what == 10); });
        else if (what == 18) {
            // the game's own inventory gets arrows (a1 x100 = count, default 10): the bow draws only with one to nock
            GameData names;
            std::string why;
            if (!names.Prepare(unreal, &why)) return log("aim: " + why);
            const uintptr_t inventory = unreal.Member(pawn, "InventoryComponent");
            const uint64_t row = names.MakeName(unreal, "StoneArrow");
            const Function f = unreal.Describe(unreal.FindFunction(inventory, "AddItemToInventory_BPI"));
            if (!inventory || !row || !f.object) return log("aim: no inventory, name or function");
            Call c(f);
            c.Set("Server", true).Set("ItemId", row).Set("Count", static_cast<int32_t>(a.size() > 1 ? a[1] : 10)).Set("PassCondition", false)
                .Set("CurrentHP", 0.0f).Set("MaxHP", 0.0f).Set("Capacity", int32_t{0}).Set("Freshness", 1.0f)
                .Set("Ownership", uint8_t{0}).Set("DisplayNotification", false).Set("UpdateInventory", true)
                .Set("CountAsPickUp", false).Set("NotificationDelay", 0.0f);
            log(std::string("aim: arrows added to the game's inventory: ") + (unreal.Invoke(inventory, c) ? "ran" : "refused"));
        }
        else if (what == 25) {
            // how the held item and the arms of the view are kept: parents and sockets
            const auto describe = [&](const char* label, uintptr_t object) {
                if (!object) return log(std::string("aim: ") + label + " none");
                const uintptr_t actorRoot = unreal.Member(object, "RootComponent");
                const uintptr_t root = actorRoot ? actorRoot : object;
                const uintptr_t parent = root ? unreal.Member(root, "AttachParent") : 0;
                const int32_t socketAt = root ? unreal.PropertyOffset(root, "AttachSocketName") : -1;
                std::string socket = socketAt >= 0 ? unreal.NameAt(root + socketAt) : "?";
                log(std::string("aim: ") + label + " " + unreal.ClassName(object) + " root " + (root ? unreal.ClassName(root) : "-") + " parent " +
                    (parent ? unreal.ObjectName(parent) + "/" + unreal.ClassName(parent) : "-") + " socket " + socket);
            };
            describe("held", held);
            for (const char* part : {"Mesh", "Torso"}) {
                const uintptr_t component = unreal.Member(pawn, part);
                describe(part, component);
                if (!component) continue;
                const uintptr_t master = unreal.Member(component, "MasterPoseComponent");
                const Function isVisible = unreal.Describe(unreal.FindFunction(component, "IsVisible"));
                Call visible(isVisible);
                const bool shown = visible.Valid() && unreal.Invoke(component, visible) && visible.Get<bool>("ReturnValue");
                log(std::string("aim: ") + part + " master " + (master ? unreal.ObjectName(master) : "-") + ", visible " + (shown ? "yes" : "no"));
            }
        }
        else if (what == 24) {
            // plays one of the bow's own montages through the pawn, as the sword's blow is played
            static const char* const kMontages[] = {"AM_Bow_Reload_From_Hold_FP", "AM_Bow_Shoot_FP", "AM_BowNew_Reload_FP",
                                                    "AM_BowNew_Shoot_FP", "AM_BowNew_Reload", "AM_BowNew_Shoot", "AM_TakeOut_Bow_FP"};
            const char* const wanted = kMontages[std::clamp<int64_t>(a.size() > 1 ? a[1] : 0, 0, 6)];
            uintptr_t montage = 0;
            for (const uintptr_t one : unreal.FindSubclassInstances("AnimMontage"))
                if (unreal.ObjectName(one) == wanted) montage = one;
            if (!montage) return log(std::string("aim: no montage ") + wanted);
            const Function play = unreal.Describe(unreal.FindFunction(pawn, "PlayAnimMontage"));
            Call call(play);
            call.Set("AnimMontage", montage).Set("InPlayRate", (a.size() > 2 ? static_cast<float>(a[2]) : 100.0f) / 100.0f).Set("StartSectionName", uint64_t{0});
            const bool ran = call.Valid() && unreal.Invoke(pawn, call);
            log(std::string("aim: montage ") + wanted + (ran ? " plays for " + std::to_string(call.Get<float>("ReturnValue")) + " s" : " was refused"));
        }
        else if (what == 23) {
            // the slot nodes of the character's animation blueprint and their names
            static const uintptr_t kSlots[] = {0x15548, 0x15700, 0x19EC0, 0x1AF98, 0x1C628, 0x1C9E8, 0x1D640, 0x1D688,
                                               0x1D938, 0x1DA58, 0x1DAA0, 0x1F078, 0x1F3C8, 0x27320, 0x27D58, 0x28100};
            const uintptr_t mesh = unreal.Member(pawn, "Mesh");
            const uintptr_t instance = mesh ? unreal.Member(mesh, "AnimScriptInstance") : 0;
            if (!instance) return log("aim: no animation instance");
            for (const uintptr_t node : kSlots) {
                std::string names;
                for (uintptr_t k = 0; k < 0x48; k += 8) {
                    const std::string n = unreal.NameAt(instance + node + k);
                    if (!n.empty() && n != "None") names += " +" + std::to_string(k) + ":" + n;
                }
                char text[300];
                std::snprintf(text, sizeof(text), "aim: slot node 0x%zX:%s", static_cast<size_t>(node), names.c_str());
                log(text);
            }
        }
        else if (what == 22) {
            // the slots the game's own montages play in
            int shown = 0;
            for (const uintptr_t montage : unreal.FindSubclassInstances("AnimMontage")) {
                const std::string n = unreal.ObjectName(montage);
                if (n.find("Bow") == std::string::npos && n.find("Combo") == std::string::npos && n.find("Rider") == std::string::npos) continue;
                const int32_t at = unreal.PropertyOffset(montage, "SlotAnimTracks");
                uintptr_t data = 0;
                int32_t count = 0;
                if (at <= 0 || !unreal.Read(montage + at, &data, 8) || !unreal.Read(montage + at + 8, &count, 4)) continue;
                std::string slots;
                for (int32_t i = 0; i < count && i < 8; i++) slots += " " + unreal.NameAt(data + static_cast<uintptr_t>(i) * 0x18);
                log("aim: montage " + n + " plays in slot(s)" + slots);
                if (++shown >= 40) break;
            }
        }
        else if (what == 20 || what == 21) {
            // 20 K: plays one of the bow's first person poses on the character's mesh as a looped slot animation
            // (K: 0 Bow_Ready_Center_NonAdditive, 1 Bow_Hold_Center_NonAdditive, 2 Bow_Mid_Stretch_NonAdditive); 21: stops it
            static const char* const kPoses[] = {"Bow_Ready_Center_NonAdditive", "Bow_Hold_Center_NonAdditive", "Bow_Mid_Stretch_NonAdditive", "B_HoldPose_TP", "B_MiddlePose_TP_NonAdditive"};
            static const char* const kSlots[] = {"DefaultSlot", "FullBody", "AlwaysFullBody", "LeftHand", "RightHand", "Emote", "FireWeapon", "TakeOutLH"};
            const uintptr_t mesh = unreal.Member(pawn, "Mesh");
            const uintptr_t instance = mesh ? unreal.Member(mesh, "AnimScriptInstance") : 0;
            if (!instance) return log("aim: no animation instance");
            if (what == 21) {
                call(instance, "StopSlotAnimation", [&](Call& c) { c.Set("InBlendOutTime", 0.2f); });
                return;
            }
            const char* const wanted = kPoses[std::clamp<int64_t>(a.size() > 1 ? a[1] : 0, 0, 4)];
            const char* const slot = kSlots[std::clamp<int64_t>(a.size() > 2 ? a[2] : 0, 0, 7)];
            uintptr_t sequence = 0;
            for (const uintptr_t one : unreal.FindSubclassInstances("AnimSequence"))
                if (unreal.ObjectName(one) == wanted) sequence = one;
            if (!sequence) return log(std::string("aim: no sequence ") + wanted);
            const Function f = unreal.Describe(unreal.FindFunction(instance, "PlaySlotAnimationAsDynamicMontage"));
            if (!f.object) return log("aim: no PlaySlotAnimationAsDynamicMontage");
            std::string text;
            for (const auto& [n, p] : f.params) text += " " + n + ":" + p.type + "@" + std::to_string(p.offset) + "+" + std::to_string(p.size);
            Call c(f);
            c.Set("Asset", sequence).Set("SlotNodeName", names_slot_(unreal, slot)).Set("BlendInTime", 0.2f).Set("BlendOutTime", 0.2f)
                .Set("InPlayRate", 1.0f).Set("LoopCount", int32_t{200}).Set("BlendOutTriggerTime", -1.0f).Set("InTimeToStartMontageAt", 0.0f);
            const bool ran = c.Valid() && unreal.Invoke(instance, c);
            log(std::string("aim: ") + wanted + " in slot " + slot + (ran ? " ran" : " was refused") + ":" + text + ", montage " + std::to_string(c.Valid() ? c.Get<uintptr_t>("ReturnValue") : 0));
        }
        else if (what == 19) {
            // the animation assets the bow's animation blueprint plays: its sequence players, blend spaces and montages
            for (const char* klass : {"Player_Bow_AnimBP_C", "Player_Rider_AnimBP_C"}) {
                for (const uintptr_t instance : unreal.FindSubclassInstances(klass)) {
                    int found = 0;
                    for (uintptr_t at = 0x2C0; at < 0x5300; at += 8) {
                        uintptr_t word = 0;
                        if (!unreal.Read(instance + at, &word, sizeof(word)) || !word || (word & 7)) continue;
                        const std::string type = unreal.ClassName(word);
                        if (type == "AnimSequence" || type == "BlendSpace" || type == "BlendSpace1D" || type == "AimOffsetBlendSpace" ||
                            type == "AnimMontage" || type == "AimOffsetBlendSpace1D") {
                            char text[200];
                            std::snprintf(text, sizeof(text), "aim: %s +0x%zX %s %s", klass, static_cast<size_t>(at), type.c_str(), unreal.ObjectName(word).c_str());
                            log(text);
                            found++;
                        }
                    }
                    log(std::string("aim: ") + klass + " instance: " + std::to_string(found) + " assets");
                }
            }
        }
        else if (what == 16 || what == 17) {
            // the rider's animation blueprint says IsMounted: written false, the aiming pose may show on a horse
            const uintptr_t mesh = unreal.Member(pawn, "Mesh");
            const uintptr_t instance = mesh ? unreal.Member(mesh, "AnimScriptInstance") : 0;
            if (!instance) return log("aim: the character's mesh has no animation instance");
            const int32_t at = unreal.PropertyOffset(instance, "IsMounted");
            uint8_t before = 9;
            if (at > 0) unreal.Read(instance + at, &before, 1);
            const uint8_t now = what == 17;
            log("aim: " + unreal.ClassName(instance) + " IsMounted was " + std::to_string(before) + (at > 0 && unreal.Write(instance + at, &now, 1) ? ", written " : ", not written ") + std::to_string(now));
        }
        else if (what >= 12 && what <= 15) {
            static const char* const kStrength[] = {"Set Range Strength", "SetStrengthAlpha", "UpdateStrengthAlpha", "Update Range Strength"};
            const char* const function = kStrength[what - 12];
            const Function f = unreal.Describe(unreal.FindFunction(pawn, function));
            if (!f.object) return log(std::string("aim: the character has no ") + function);
            Call c(f);
            for (const auto& [n, p] : f.params)
                if (p.size == 4) c.Set(n.c_str(), (a.size() > 1 ? a[1] : 100) / 100.0f);
            log(std::string("aim: pawn.") + function + (unreal.Invoke(pawn, c) ? " ran" : " was refused"));
        }
        else if (what == 5 || what == 6) {
            if (const int32_t o = unreal.PropertyOffset(pawn, "Aiming"); o > 0) {
                const uint8_t v = what == 5;
                log(std::string("aim: Aiming := ") + std::to_string(v) + (unreal.Write(pawn + o, &v, 1) ? " done" : " failed"));
            }
            call(pawn, "Set ALS_Aiming BPI", [&](Call& c) { c.Set("Aiming", what == 5); });
        }
        uint8_t aiming = 0;
        if (const int32_t o = unreal.PropertyOffset(pawn, "Aiming"); o > 0) unreal.Read(pawn + o, &aiming, 1);
        log(std::string("aim: held ") + unreal.ClassName(held) + ", pawn Aiming " + std::to_string(aiming));
    } else if (name == "hview") {
        // do model.hview [MODE=1]: horse.UpdateMountCamera(ViewMode, Force=true) (the mount camera by the game's view mode)
        if (animal_.spawned.empty() || !unreal.Alive(animal_.spawned.back())) return log("hview: no horse");
        const uintptr_t horse = animal_.spawned.back().object;
        const uintptr_t fn = unreal.FindFunction(horse, "UpdateMountCamera");
        if (!fn) return log("hview: the horse has no UpdateMountCamera");
        const Function description = unreal.Describe(fn);
        std::string text;
        for (const auto& [n, p] : description.params) text += " " + n + ":" + p.type + "@" + std::to_string(p.offset) + "+" + std::to_string(p.size);
        Call call(description);
        for (const auto& [n, p] : description.params) {
            if (p.size == 1 && p.type == "ByteProperty") call.Set(n.c_str(), static_cast<uint8_t>(a.empty() ? 1 : a[0]));
            else if (p.size == 1) call.Set(n.c_str(), true);
        }
        uint8_t mode = 0;
        if (const int32_t o = unreal.PropertyOffset(horse, "View Mode"); o > 0) unreal.Read(horse + o, &mode, 1);
        const bool ran = unreal.Invoke(horse, call);
        log("hview: UpdateMountCamera takes" + text + (ran ? " ran" : " was refused") + ", horse View Mode was " + std::to_string(mode));
    } else if (name == "hcam") {
        // do model.hcam: where the camera is and what it looks through, now that the character rides
        const auto where = [&](uintptr_t actor, const char* what) {
            const Function f = unreal.Describe(unreal.FindFunction(actor, "K2_GetActorLocation"));
            Call c(f);
            if (f.object && unreal.Invoke(actor, c)) {
                const Vec at = c.Get<Vec>("ReturnValue");
                log(std::string("hcam: ") + what + " " + unreal.ClassName(actor) + " at " + std::to_string(static_cast<int>(at.x)) + " " +
                    std::to_string(static_cast<int>(at.y)) + " " + std::to_string(static_cast<int>(at.z)));
            }
        };
        where(objects.pawn, "pawn");
        const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
        const uintptr_t manager = controller ? unreal.Member(controller, "PlayerCameraManager") : 0;
        if (manager) {
            const Function f = unreal.Describe(unreal.FindFunction(manager, "GetCameraLocation"));
            Call c(f);
            if (f.object && unreal.Invoke(manager, c)) {
                const Vec at = c.Get<Vec>("ReturnValue");
                log("hcam: camera at " + std::to_string(static_cast<int>(at.x)) + " " + std::to_string(static_cast<int>(at.y)) + " " +
                    std::to_string(static_cast<int>(at.z)));
            }
            const Function target = unreal.Describe(unreal.FindFunction(manager, "GetViewTarget"));
            Call t(target);
            if (target.object && unreal.Invoke(manager, t)) {
                const uintptr_t view = t.Get<uintptr_t>("ReturnValue");
                log("hcam: view target " + (view ? unreal.ClassName(view) : std::string("-")));
            }
        }
        for (const ObjectRef& one : animal_.spawned)
            if (unreal.Alive(one)) where(one.object, "spawned");
        for (const uintptr_t rider : unreal.FindSubclassInstances("BP_PlayerCharacter_C")) {
            where(rider, "character");
            bool flag = false;
            std::string line = "hcam: character";
            for (const char* variable : {"IsMounting", "IsDismounting", "IgnoreMountingAnimation"})
                if (unreal.GetBool(rider, variable, &flag)) line += std::string(" ") + variable + "=" + (flag ? "1" : "0");
            if (const uintptr_t component = unreal.Member(rider, "MountRider")) {
                for (const char* variable : {"bIsMounted", "bIsSeated", "bIsDriver"})
                    if (unreal.GetBool(component, variable, &flag)) line += std::string(" ") + variable + "=" + (flag ? "1" : "0");
                const uintptr_t mount = unreal.Member(component, "currentMount");
                line += " currentMount=" + (mount ? unreal.ClassName(mount) : std::string("-"));
            }
            const uintptr_t root = unreal.Member(rider, "RootComponent");
            const uintptr_t parent = root ? unreal.Member(root, "AttachParent") : 0;
            line += " attachedTo=" + (parent ? unreal.ClassName(parent) + "/" + unreal.OuterName(parent) : std::string("-"));
            if (const uintptr_t mesh = unreal.Member(rider, "Mesh")) {
                const uintptr_t instance = unreal.Member(mesh, "AnimScriptInstance");
                line += " anim=" + (instance ? unreal.ClassName(instance) : std::string("-"));
            }
            log(line);
        }
        const Function arm = unreal.Describe(unreal.FindFunction(objects.pawn, "GetMountCameraAndArm"));
        if (arm.object) {
            std::string params;
            for (const auto& [n, p] : arm.params) params += " " + n + ":" + p.type + "@" + std::to_string(p.offset);
            Call c(arm);
            const bool ran = unreal.Invoke(objects.pawn, c);
            log("hcam: GetMountCameraAndArm" + params + (ran ? " ran" : " failed"));
            if (ran) {
                const uintptr_t camera = c.Get<uintptr_t>("Canera"), spring = c.Get<uintptr_t>("SpringArm");
                log("hcam: camera " + (camera ? unreal.ClassName(camera) : std::string("-")) + ", arm " +
                    (spring ? unreal.ClassName(spring) : std::string("-")));
                float length = 0;
                if (spring && a.size() >= 2) {  // do model.hcam LENGTH UP [SIDE]: the arm's length and the camera's height over its end
                    unreal.SetFloat(spring, "TargetArmLength", static_cast<float>(a[0]));
                    const Vec offset{a.size() > 2 ? static_cast<float>(a[2]) : 0.0f, 0.0f, static_cast<float>(a[1])};
                    if (const int32_t o = unreal.PropertyOffset(spring, "SocketOffset"); o > 0) unreal.Write(spring + o, &offset, sizeof(offset));
                    log("hcam: arm set");
                }
                if (spring && unreal.GetFloat(spring, "TargetArmLength", &length)) log("hcam: arm length " + std::to_string(length));
                for (const uintptr_t component : {camera, spring}) {
                    if (!component) continue;
                    Vec at{};
                    if (const int32_t o = unreal.PropertyOffset(component, "RelativeLocation"); o > 0 && unreal.Read(component + o, &at, sizeof(at)))
                        log("hcam: " + unreal.ClassName(component) + " relative " + std::to_string(static_cast<int>(at.x)) + " " +
                            std::to_string(static_cast<int>(at.y)) + " " + std::to_string(static_cast<int>(at.z)));
                }
            }
        }
    } else if (name == "aremove") {
        for (ObjectRef& one : animal_.spawned) Remove(unreal, one);
        animal_.spawned.clear();
        animal_.body = animal_.instance = ObjectRef{};
    } else {
        log("order model." + name + " is not known or lacks arguments");
    }
}

}  // namespace mdmp::game
#endif
