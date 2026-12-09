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

#ifdef MDMP_RESEARCH
#include <algorithm>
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
