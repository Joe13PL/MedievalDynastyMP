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
#include "avatars.h"

#ifdef MDMP_RESEARCH
#include <windows.h>

#include <cmath>
#include <fstream>
#include <iterator>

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
        } else if (name == "remove") {
            for (ObjectRef& one : model_.spawned) Remove(unreal, one);
            model_.spawned.clear();
        } else if (name == "skeleton") {
            ExportSkeleton(unreal, objects, log);
        } else if (name == "glb") {
            SpawnGlb(unreal, objects, a.size() > 1 ? static_cast<int>(a[0]) : -1, a.size() > 1 ? static_cast<int>(a[1]) : 0, log);
        } else if (name == "outfit" || name == "unwear" || name == "remove" || name == "wear" || name == "meshes") {
            ResearchOutfit(unreal, objects, name, a, log);
        } else if (name == "weapons" || name == "swing" || name == "block" || name == "hurt" || name == "aswing" || name == "lmb" || name == "fn") {
            ResearchCombat(unreal, objects, name, a, log);
        } else if (name == "bones") {
            SkinBones(unreal, objects, log);
        } else if (name == "skin" && a.size() >= 2) {
            SpawnSkin(unreal, objects, static_cast<int>(a[0]), static_cast<float>(a[1]), a.size() > 3 ? static_cast<int>(a[2]) : -1,
                      a.size() > 3 ? static_cast<int>(a[3]) : 0, log);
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
