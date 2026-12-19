// Research (CMake -DMDMP_RESEARCH=ON only): can a server's own models be shown without the game's packages? A mesh made
// at run time (the engine's ProceduralMeshComponent, which the game has), a picture turned into a texture from bytes
// (KismetRenderingLibrary.ImportBufferAsTexture2D) and put on a material of the game (a dynamic instance of one of its
// material instances, through one of its texture parameters). Orders (hooks.cfg):
//     do model.materials 0      logs the loaded material instances that take a texture, numbered for model.cube
//     do model.cube 200 N P     a cube of 200 cm, 4 m in front of the character, with material N of model.materials (-1:
//                               the engine's default), the picture as its texture parameter number P (0: the first) and %LOCALAPPDATA%\MDMP\model_test.png on it; it collides
//     do model.remove 0         the cubes (and the skins of model.skin) go
//     do model.skeleton 0       writes the body's skeleton (and geometry, where kept) to %LOCALAPPDATA%\MDMP\skeleton.json
//     do model.glb 0            %LOCALAPPDATA%\MDMP\test.glb (made in Blender on the template) on the character
//     do model.bones 0          logs the bones of the character's body (client/game/research_skin.cpp)
//     do model.skin B S [N P]   a cube of S cm made as a skeletal mesh of the engine, weighted to bone B of the body and
//                               following its pose; with N P the picture on it as for model.cube
//     do model.world 2 0        logs the classes of the world's actors, the most numerous first
//     do model.world 1 K        hides the game's actors of the kinds K (1 the landscape, 2 foliage, 4 static meshes,
//                               8 water, 16 the rest that is drawn, without lights, sky, fog and characters) and their
//                               collision (K + 32: the landscape's collision destroyed); do model.world 0 0 shows them again
//     do model.terrain N P DZ   the pieces of a map's terrain written by tools/map_editor.py (%LOCALAPPDATA%\MDMP\terrain\
//                               c_*.glb, water.glb) where the files have them, DZ cm higher, with their pictures on
//                               material N's parameter P (N = -1: the one model.glb takes); they collide
#include "avatars.h"

#ifdef MDMP_RESEARCH
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

#include "glb.h"

namespace mdmp::game {
namespace {
struct RawArray {  // TArray as the engine lays it out
    const void* data;
    int32_t num, max;
};
template <class T>
RawArray ArrayOf(const std::vector<T>& v) {
    return {v.empty() ? nullptr : v.data(), static_cast<int32_t>(v.size()), static_cast<int32_t>(v.size())};
}
struct alignas(16) Transform {  // FTransform, as client/game/avatars.cpp has it
    float qx, qy, qz, qw, tx, ty, tz, pad1, sx, sy, sz, pad2;
};
struct V3 {
    float x, y, z;
};
struct V2 {
    float x, y;
};
struct Vec {
    float x, y, z;
};
struct Rot {
    float pitch, yaw, roll;
};
constexpr int32_t kParameterSize = 40;  // FTextureParameterValue: FMaterialParameterInfo (16), UTexture* (8), FGuid (16)
}  // namespace

void Avatars::ResearchModel(const std::string& name, const std::vector<int64_t>& arguments) {
    modelOrders_.emplace_back(name, arguments);
}

void Avatars::RunModelOrders(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    if (modelOrders_.empty() || !unreal.CallsEnabled()) return;
    auto orders = std::move(modelOrders_);
    modelOrders_.clear();
    if (!model_.ready) {
        const auto found = unreal.FindObjects({{"ProceduralMeshComponent", "/Script/ProceduralMeshComponent"},
                                               {"CreateMeshSection", "ProceduralMeshComponent"},
                                               {"Default__KismetRenderingLibrary", "/Script/Engine"},
                                               {"ImportBufferAsTexture2D", "KismetRenderingLibrary"},
                                               {"CreateDynamicMaterialInstance", "PrimitiveComponent"},
                                               {"SetTextureParameterValue", "MaterialInstanceDynamic"},
                                               {"SetActorEnableCollision", "Actor"}});
        std::string missing;
        const char* names[] = {"ProceduralMeshComponent", "CreateMeshSection", "KismetRenderingLibrary", "ImportBufferAsTexture2D",
                               "CreateDynamicMaterialInstance", "SetTextureParameterValue", "SetActorEnableCollision"};
        for (size_t i = 0; i < found.size(); i++)
            if (!found[i]) missing += std::string(" ") + names[i];
        if (!missing.empty()) return log("model: the game lacks" + missing);
        model_.meshClass = found[0];
        model_.section = unreal.Describe(found[1]);
        model_.rendering = found[2];
        model_.importBuffer = unreal.Describe(found[3]);
        model_.dynamic = unreal.Describe(found[4]);
        model_.setTexture = unreal.Describe(found[5]);
        model_.collide = unreal.Describe(found[6]);
        model_.ready = true;
        const auto skin = unreal.FindObjects({{"SpawnObject", "GameplayStatics"}, {"SkeletalMesh", "/Script/Engine"}});
        model_.spawnObject = unreal.Describe(skin[0]);
        model_.skeletalMeshClass = skin[1];
        std::string params;
        for (const auto& [n, p] : model_.section.params) params += " " + n + ":" + p.type;
        log("model: CreateMeshSection takes" + params);
    }
    for (const auto& [name, a] : orders) {
        if (name == "materials") {
            model_.materials.clear();
            for (const uintptr_t mic : unreal.FindInstances("MaterialInstanceConstant")) {
                const int32_t at = unreal.PropertyOffset(mic, "TextureParameterValues");
                RawArray values{};
                if (at < 0 || !unreal.Read(mic + at, &values, sizeof(values)) || values.num <= 0 || values.num > 64) continue;
                std::string line = "model: material " + std::to_string(model_.materials.size()) + " " + unreal.ObjectName(mic) + ":";
                for (int32_t i = 0; i < values.num && i < 6; i++) {
                    const uintptr_t item = reinterpret_cast<uintptr_t>(values.data) + static_cast<uintptr_t>(i) * kParameterSize;
                    const uintptr_t texture = unreal.Pointer(item + 16);
                    line += " " + unreal.NameAt(item) + "=" + (texture ? unreal.ObjectName(texture) : std::string("-"));
                }
                model_.materials.push_back(unreal.Reference(mic));
                log(line);
            }
            log("model: " + std::to_string(model_.materials.size()) + " material instance(s) with textures");
        } else if (name == "fabric") {  // every parameter the clothes' material and its parents set
            const uintptr_t torso = objects.pawn ? unreal.Member(objects.pawn, "Torso") : 0;
            Call get(getMaterial_);
            get.Set("ElementIndex", int32_t{0});
            uintptr_t material = torso && unreal.Invoke(torso, get) ? get.Get<uintptr_t>("ReturnValue") : 0;
            for (int depth = 0; material && depth < 8; depth++, material = unreal.Member(material, "Parent")) {
                log("model: fabric " + std::to_string(depth) + " " + unreal.ClassName(material) + " " + unreal.ObjectName(material));
                const struct { const char* property; int32_t size; int kind; } lists[] = {
                    {"TextureParameterValues", 40, 0}, {"ScalarParameterValues", 36, 1}, {"VectorParameterValues", 48, 2}};
                for (const auto& list : lists) {
                    const int32_t at = unreal.PropertyOffset(material, list.property);
                    RawArray values{};
                    if (at < 0 || !unreal.Read(material + at, &values, sizeof(values)) || values.num <= 0 || values.num > 128) continue;
                    for (int32_t i = 0; i < values.num; i++) {
                        const uintptr_t item = reinterpret_cast<uintptr_t>(values.data) + static_cast<uintptr_t>(i) * list.size;
                        std::string line = "model: fabric   " + unreal.NameAt(item);
                        if (list.kind == 0) {
                            const uintptr_t texture = unreal.Pointer(item + 16);
                            line += " texture " + (texture ? unreal.ObjectName(texture) : std::string("-"));
                        } else {
                            float v[4] = {};
                            unreal.Read(item + 16, v, list.kind == 1 ? 4 : 16);
                            line += " = " + std::to_string(v[0]);
                            if (list.kind == 2) line += " " + std::to_string(v[1]) + " " + std::to_string(v[2]) + " " + std::to_string(v[3]);
                        }
                        log(line);
                    }
                }
            }
        } else if (name == "remove") {
            for (ObjectRef& one : model_.spawned) Remove(unreal, one);
            model_.spawned.clear();
        } else if (name == "skeleton") {
            ExportSkeleton(unreal, objects, log);
        } else if (name == "glb") {
            SpawnGlb(unreal, objects, a.size() > 1 ? static_cast<int>(a[0]) : -1, a.size() > 1 ? static_cast<int>(a[1]) : 0, log);
        } else if (name == "outfit" || name == "unwear" || name == "remove" || name == "wear" || name == "meshes") {
            ResearchOutfit(unreal, objects, name, a, log);
        } else if (name == "weapons" || name == "swing" || name == "block" || name == "hurt" || name == "aswing" || name == "lmb" || name == "fn" ||
                   name == "combos" || name == "cplay" || name == "cload" || name == "aplay" || name == "find" || name == "bowdraw") {
            ResearchCombat(unreal, objects, name, a, log);
        } else if (name == "animal" || name == "aim" || name == "horse" || name == "hview" || name == "hplayer" || name == "hstate" || name == "pstate" || name == "ranim" || name == "pcam" || name == "pdetach" || name == "pmount" || name == "pquery" || name == "hbpi" || name == "hmode" || name == "hrc" || name == "cride" || name == "cdis" || name == "hkey" || name == "fin" || name == "ccam" || name == "rel" || name == "hctl" || name == "hposs" || name == "prep" || name == "hcan" || name == "hsummon" || name == "hint" || name == "hdrive" || name == "hcams" || name == "hmove" || name == "dis" || name == "hbuy" || name == "hcam" || name == "ride" || name == "unride" || name == "abp" || name == "aspawn" || name == "avar" || name == "aplay" || name == "aremove") {
            ResearchAnimal(unreal, objects, name, a, log);
        } else if (name == "bones") {
            SkinBones(unreal, objects, log);
        } else if (name == "skin" && a.size() >= 2) {
            SpawnSkin(unreal, objects, static_cast<int>(a[0]), static_cast<float>(a[1]), a.size() > 3 ? static_cast<int>(a[2]) : -1,
                      a.size() > 3 ? static_cast<int>(a[3]) : 0, log);
        } else if (name == "world" && a.size() >= 2) {
            HideWorld(unreal, objects, a[0], a[1], log);
        } else if (name == "terrain" && a.size() >= 2) {
            SpawnTerrain(unreal, objects, static_cast<int>(a[0]), static_cast<int>(a[1]), a.size() > 2 ? static_cast<float>(a[2]) : 0.0f, log);
        } else if (name == "cube" && a.size() >= 2) {
            SpawnCube(unreal, objects, static_cast<float>(a[0]), static_cast<int>(a[1]), a.size() > 2 ? static_cast<int>(a[2]) : 0, log);
        } else {
            log("order model." + name + " is not known or lacks arguments");
        }
    }
}

void Avatars::SpawnCube(Unreal& unreal, const PlayerObjects& objects, float size, int material, int slot, const Log& log) {
    const uintptr_t root = objects.pawn ? unreal.Member(objects.pawn, "RootComponent") : 0;
    const int32_t atLocation = root ? unreal.PropertyOffset(root, "RelativeLocation") : -1;
    const int32_t atRotation = root ? unreal.PropertyOffset(root, "RelativeRotation") : -1;
    Vec where{};
    Rot turn{};
    if (atLocation < 0 || atRotation < 0 || !unreal.Read(root + atLocation, &where, sizeof(where)) ||
        !unreal.Read(root + atRotation, &turn, sizeof(turn)))
        return log("model: where the character is cannot be read");
    const float yaw = turn.yaw * 3.14159265f / 180.0f;
    MoveState state{};
    state.x = where.x + std::cos(yaw) * 400;
    state.y = where.y + std::sin(yaw) * 400;
    state.z = where.z - 90 - meshZ_;  // SpawnActor puts the actor meshZ_ below: the cube stands on the ground
    state.yaw = turn.yaw - meshYaw_;
    const uintptr_t actor = SpawnActor(unreal, objects.world, actorClass_, state, log);
    if (!actor) return;
    model_.spawned.push_back(unreal.Reference(actor));
    const Transform identity{0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0};
    Call add(addComponent_);
    add.Set("Class", model_.meshClass).Set("bManualAttachment", false).Set("RelativeTransform", identity).Set("bDeferredFinish", false);
    const uintptr_t mesh = unreal.Invoke(actor, add) ? add.Get<uintptr_t>("ReturnValue") : 0;
    if (!mesh) return log("model: no ProceduralMeshComponent was added");

    // six faces, four corners each (their own normals and texture places), two triangles each
    std::vector<V3> vertices, normals;
    std::vector<V2> uv;
    std::vector<int32_t> triangles;
    const float h = size / 2;
    const float faces[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const auto& n : faces) {
        // two axes across the face, so that (u x v) points along the normal
        float u[3], v[3];
        if (n[2] != 0) u[0] = 1, u[1] = 0, u[2] = 0;
        else u[0] = 0, u[1] = 0, u[2] = 1;
        v[0] = n[1] * u[2] - n[2] * u[1], v[1] = n[2] * u[0] - n[0] * u[2], v[2] = n[0] * u[1] - n[1] * u[0];
        const int32_t first = static_cast<int32_t>(vertices.size());
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (const auto& c : corners) {
            vertices.push_back({h * (n[0] + c[0] * u[0] + c[1] * v[0]), h * (n[1] + c[0] * u[1] + c[1] * v[1]),
                                h + h * (n[2] + c[0] * u[2] + c[1] * v[2])});
            normals.push_back({n[0], n[1], n[2]});
            uv.push_back({(c[0] + 1) / 2, (1 - c[1]) / 2});
        }
        // the engine draws the side whose corners go clockwise as seen from outside
        for (const int32_t i : {0, 2, 1, 0, 3, 2}) triangles.push_back(first + i);
    }
    const std::vector<uint32_t> colors;
    const std::vector<uint8_t> tangents;
    Call section(model_.section);
    section.Set("SectionIndex", int32_t{0}).Set("Vertices", ArrayOf(vertices)).Set("Triangles", ArrayOf(triangles))
        .Set("Normals", ArrayOf(normals)).Set("UV0", ArrayOf(uv)).Set("VertexColors", ArrayOf(colors))
        .Set("Tangents", ArrayOf(tangents)).Set("bCreateCollision", true);
    if (!unreal.Invoke(mesh, section)) return log("model: CreateMeshSection failed");
    Call collide(model_.collide);
    collide.Set("bNewActorEnableCollision", true);
    unreal.Invoke(actor, collide);
    log("model: a cube of " + std::to_string(static_cast<int>(size)) + " cm, " + std::to_string(triangles.size() / 3) + " triangles");

    PutTexture(unreal, objects, mesh, material, slot, log);
}

// Which of model.world's kinds an actor of this class is: 0 = none (kept: lights, sky, fog, characters, the game's own
// machinery and what we made).
int64_t WorldKind(const std::string& cls) {
    auto has = [&](const char* part) { return cls.find(part) != std::string::npos; };
    if (has("Landscape")) return 1;
    if (has("Foliage") || has("Grass")) return 2;
    if (cls == "StaticMeshActor" || has("HLOD") || cls == "LODActor") return 4;
    if (has("Water") || has("Ocean") || has("River") || has("Lake")) return 8;
    for (const char* keep : {"Light", "Sky", "Fog", "Atmosphere", "PostProcess", "Character", "Pawn", "Controller", "Camera", "HUD",
                             "Game", "Player", "WorldSettings", "Info", "Volume", "Manager", "Audio", "Sound", "Reflection", "Brush",
                             "Emitter", "Niagara", "Weather", "Season", "Time", "Spawner", "Avatar"})
        if (has(keep)) return 0;
    return 16;
}

void Avatars::HideWorld(Unreal& unreal, const PlayerObjects& objects, int64_t mode, int64_t kinds, const Log& log) {
    if (!model_.hide.object) {
        const auto found = unreal.FindObjects({{"SetActorHiddenInGame", "Actor"}, {"SetCollisionEnabled", "PrimitiveComponent"}});
        if (!found[0] || !found[1]) return log("world: the game has no Actor.SetActorHiddenInGame or SetCollisionEnabled");
        model_.hide = unreal.Describe(found[0]);
        model_.solid = unreal.Describe(found[1]);
    }
    // the landscape's ground does not follow its actor's collision: its collision components are turned off themselves
    // (kinds & 32: the components are destroyed instead, for good: the map has to be entered again to have them back)
    auto solid = [&](uintptr_t component, bool on) {
        if (!on && (kinds & 32)) {
            const Function how = unreal.Describe(unreal.FindFunction(component, "K2_DestroyComponent"));
            Call destroy(how);
            destroy.Set("Object", component);
            return destroy.Valid() && unreal.Invoke(component, destroy);
        }
        Call call(model_.solid);
        call.Set("NewType", uint8_t{on ? uint8_t{3} : uint8_t{0}});  // ECollisionEnabled: QueryAndPhysics / NoCollision
        const bool done = unreal.Invoke(component, call);
        std::string why;
        // ECollisionResponse: Ignore / Block, to every channel
        const bool answered = unreal.CallByName(component, "SetCollisionResponseToAllChannels", {on ? 2 : 0}, &why);
        static bool told = false;
        if (!answered && !told) told = true, log("world: SetCollisionResponseToAllChannels: " + why);
        return done || answered;
    };
    if (mode == 0) {  // back as it was
        size_t back = 0;
        for (ObjectRef& one : model_.hidden) {
            if (!unreal.Alive(one)) continue;
            Call hide(model_.hide);
            hide.Set("bNewHidden", false);
            unreal.Invoke(one.object, hide);
            Call collide(model_.collide);
            collide.Set("bNewActorEnableCollision", true);
            unreal.Invoke(one.object, collide);
            back++;
        }
        model_.hidden.clear();
        size_t ground = 0;
        for (ObjectRef& one : model_.unsolid)
            if (unreal.Alive(one) && solid(one.object, true)) ground++;
        model_.unsolid.clear();
        return log("world: " + std::to_string(back) + " actor(s) of the game shown again, " + std::to_string(ground) +
                   " piece(s) of the landscape's ground solid again");
    }
    std::map<std::string, int> classes;
    std::map<int64_t, int> hidden;
    std::map<std::string, int> names;  // the landscape's classes that were hidden
    std::vector<uintptr_t> ours;
    for (const ObjectRef& one : model_.spawned)
        if (unreal.Alive(one)) ours.push_back(one.object);
    for (const uintptr_t actor : unreal.FindSubclassInstances("Actor", size_t{1} << 20)) {
        const std::string cls = unreal.ClassName(actor);
        if (cls.rfind("Default__", 0) == 0 || unreal.ObjectName(actor).rfind("Default__", 0) == 0) continue;
        classes[cls]++;
        if (mode != 1 || actor == objects.pawn || std::find(ours.begin(), ours.end(), actor) != ours.end()) continue;
        const int64_t kind = WorldKind(cls);
        if (!(kind & kinds)) continue;
        Call hide(model_.hide);
        hide.Set("bNewHidden", true);
        if (!unreal.Invoke(actor, hide)) continue;
        Call collide(model_.collide);
        collide.Set("bNewActorEnableCollision", false);
        unreal.Invoke(actor, collide);
        model_.hidden.push_back(unreal.Reference(actor));
        hidden[kind]++;
        if (kind == 1) names[cls]++;
    }
    size_t ground = 0;
    if (mode == 1 && (kinds & 1))
        for (const uintptr_t component : unreal.FindSubclassInstances("LandscapeHeightfieldCollisionComponent")) {
            if (unreal.ObjectName(component).rfind("Default__", 0) == 0 || !solid(component, false)) continue;
            model_.unsolid.push_back(unreal.Reference(component));
            ground++;
        }
    if (mode == 2) {
        std::vector<std::pair<int, std::string>> top;
        for (const auto& [cls, n] : classes) top.emplace_back(n, cls);
        std::sort(top.rbegin(), top.rend());
        std::string line;
        for (size_t i = 0; i < top.size(); i++)
            line += " " + top[i].second + "=" + std::to_string(top[i].first) + "(k" + std::to_string(WorldKind(top[i].second)) + ")";
        return log("world: " + std::to_string(top.size()) + " classes of actors:" + line);
    }
    std::string line;
    for (const auto& [kind, n] : hidden) line += " kind " + std::to_string(kind) + ": " + std::to_string(n);
    for (const auto& [cls, n] : names) line += " " + cls + "=" + std::to_string(n);
    log("world: hidden" + (line.empty() ? std::string(" nothing") : line) + "; the landscape's ground off in " +
        std::to_string(ground) + " piece(s)");
}

void Avatars::SpawnTerrain(Unreal& unreal, const PlayerObjects& objects, int material, int slot, float dz, const Log& log) {
    wchar_t folder[MAX_PATH] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", folder, MAX_PATH);
    const std::filesystem::path where = std::filesystem::path(folder) / L"MDMP" / L"terrain";
    std::error_code ec;
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(where, ec))
        if (entry.path().extension() == L".glb") files.push_back(entry.path());
    if (files.empty()) return log("terrain: no .glb in %LOCALAPPDATA%\\MDMP\\terrain");
    std::sort(files.begin(), files.end());
    if (material < 0) material = FabricMaterial(unreal, objects, &slot);
    size_t pieces = 0, triangles = 0;
    float low = 1e9f, high = -1e9f;
    for (const auto& path : files) {
        std::ifstream file(path, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        SkinnedModel model;
        std::string why;
        if (!ReadStaticGlb(bytes, &model, &why)) {
            log("terrain: " + path.filename().string() + ": " + why);
            continue;
        }
        const bool water = path.stem() == L"water";
        MoveState state{};
        state.z = -meshZ_;  // SpawnActor lifts by meshZ_ and turns by meshYaw_: the actor stands at the world's origin
        state.yaw = -meshYaw_;
        const uintptr_t actor = SpawnActor(unreal, objects.world, actorClass_, state, log);
        if (!actor) return;
        model_.spawned.push_back(unreal.Reference(actor));
        const Transform identity{0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0};
        Call add(addComponent_);
        add.Set("Class", model_.meshClass).Set("bManualAttachment", false).Set("RelativeTransform", identity).Set("bDeferredFinish", false);
        const uintptr_t mesh = unreal.Invoke(actor, add) ? add.Get<uintptr_t>("ReturnValue") : 0;
        if (!mesh) return log("terrain: no ProceduralMeshComponent was added");
        std::vector<V3> vertices, normals;
        std::vector<V2> uv;
        std::vector<int32_t> indices(model.indices.begin(), model.indices.end());
        for (size_t v = 0; v * 3 < model.positions.size(); v++) {
            vertices.push_back({model.positions[v * 3], model.positions[v * 3 + 1], model.positions[v * 3 + 2] + dz});
            normals.push_back({model.normals[v * 3], model.normals[v * 3 + 1], model.normals[v * 3 + 2]});
            uv.push_back({model.uv[v * 2], model.uv[v * 2 + 1]});
            low = std::min(low, vertices.back().z), high = std::max(high, vertices.back().z);
        }
        const std::vector<uint32_t> colors;
        const std::vector<uint8_t> tangents;
        Call section(model_.section);
        section.Set("SectionIndex", int32_t{0}).Set("Vertices", ArrayOf(vertices)).Set("Triangles", ArrayOf(indices))
            .Set("Normals", ArrayOf(normals)).Set("UV0", ArrayOf(uv)).Set("VertexColors", ArrayOf(colors))
            .Set("Tangents", ArrayOf(tangents)).Set("bCreateCollision", !water);
        if (!unreal.Invoke(mesh, section)) return log("terrain: CreateMeshSection failed");
        if (!water) {
            Call collide(model_.collide);
            collide.Set("bNewActorEnableCollision", true);
            unreal.Invoke(actor, collide);
        }
        if (!model.picture.empty()) PutTexture(unreal, objects, mesh, material, slot, log, &model.picture);
        pieces++;
        triangles += indices.size() / 3;
    }
    log("terrain: " + std::to_string(pieces) + " piece(s), " + std::to_string(triangles) + " triangles, heights " +
        std::to_string(static_cast<int>(low)) + ".." + std::to_string(static_cast<int>(high)) + " cm");
}

void Avatars::PutTexture(Unreal& unreal, const PlayerObjects& objects, uintptr_t mesh, int material, int slot, const Log& log,
                         const std::vector<uint8_t>* picture) {
    if (material < 0 || material >= static_cast<int>(model_.materials.size()) || !unreal.Alive(model_.materials[material])) return;
    const uintptr_t mic = model_.materials[material].object;
    const int32_t at = unreal.PropertyOffset(mic, "TextureParameterValues");
    RawArray values{};
    if (at < 0 || !unreal.Read(mic + at, &values, sizeof(values)) || slot < 0 || slot >= values.num)
        return log("model: that material has no such texture parameter");
    const uintptr_t chosen = reinterpret_cast<uintptr_t>(values.data) + static_cast<uintptr_t>(slot) * kParameterSize;
    uint64_t parameter = 0;  // the FName of the chosen texture parameter
    unreal.Read(chosen, &parameter, sizeof(parameter));
    Call dynamic(model_.dynamic);
    dynamic.Set("ElementIndex", int32_t{0}).Set("SourceMaterial", mic).Set("OptionalName", uint64_t{0});
    const uintptr_t instance = unreal.Invoke(mesh, dynamic) ? dynamic.Get<uintptr_t>("ReturnValue") : 0;
    if (!instance) return log("model: no dynamic material");
    wchar_t folder[MAX_PATH] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", folder, MAX_PATH);
    std::ifstream file(std::wstring(folder) + L"\\MDMP\\model_test.png", std::ios::binary);
    const std::vector<uint8_t> bytes = picture ? *picture
                                               : std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return log("model: no model_test.png");
    Call import(model_.importBuffer);
    import.Set("WorldContextObject", objects.world).Set("Buffer", ArrayOf(bytes));
    const uintptr_t texture = unreal.Invoke(model_.rendering, import) ? import.Get<uintptr_t>("ReturnValue") : 0;
    if (!texture) return log("model: the picture did not become a texture");
    Call set(model_.setTexture);
    set.Set("ParameterName", parameter).Set("Value", texture);
    unreal.Invoke(instance, set);
    log("model: texture " + unreal.ObjectName(texture) + " on " + unreal.ObjectName(mic) + " as " + unreal.NameAt(chosen));
}

}  // namespace mdmp::game
#endif
