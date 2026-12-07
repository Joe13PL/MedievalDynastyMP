// Research (CMake -DMDMP_RESEARCH=ON only): the skeletal meshes of the engine made at run time (client/game/skin_mesh.h),
// tried by hand (hooks.cfg, client/game/research_model.cpp), and the export of the character's skeleton and clothes for
// the template in Blender (tools/skeleton_template.py).
#include "avatars.h"
#include "glb.h"
#include "skin_mesh.h"

#ifdef MDMP_RESEARCH
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <type_traits>

namespace mdmp::game {
namespace {

using namespace skin;

struct V3 {
    float x, y, z;
};
struct Quat {
    float x, y, z, w;
};

Quat Multiply(const Quat& a, const Quat& b) {  // a * b: b first, then a
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
V3 Rotate(const Quat& q, const V3& v) {
    const V3 u{q.x, q.y, q.z};
    const V3 t{2 * (u.y * v.z - u.z * v.y), 2 * (u.z * v.x - u.x * v.z), 2 * (u.x * v.y - u.y * v.x)};
    return {v.x + q.w * t.x + (u.y * t.z - u.z * t.y), v.y + q.w * t.y + (u.z * t.x - u.x * t.z),
            v.z + q.w * t.z + (u.x * t.y - u.y * t.x)};
}

// Where a bone of the reference skeleton is in the mesh's space, and how it is turned.
bool BonePlace(Unreal& unreal, uintptr_t mesh, int bone, V3* where, Quat* turn) {
    RawArray infos{}, poses{};
    if (!unreal.Read(mesh + kMeshRefSkeleton + kRawBoneInfo, &infos, sizeof(infos)) ||
        !unreal.Read(mesh + kMeshRefSkeleton + kRawBonePose, &poses, sizeof(poses)) || bone < 0 || bone >= infos.num ||
        infos.num != poses.num)
        return false;
    V3 position{0, 0, 0};
    Quat rotation{0, 0, 0, 1};
    std::vector<int> chain;
    for (int at = bone, guard = 0; at >= 0 && guard < 1000; guard++) {
        chain.push_back(at);
        int32_t parent = -1;
        if (!unreal.Read(reinterpret_cast<uintptr_t>(infos.data) + at * kBoneInfoSize + 8, &parent, sizeof(parent))) return false;
        at = parent;
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {  // from the root down
        float t[12];
        if (!unreal.Read(reinterpret_cast<uintptr_t>(poses.data) + *it * kTransformSize, t, sizeof(t))) return false;
        const Quat local{t[0], t[1], t[2], t[3]};
        const V3 moved = Rotate(rotation, V3{t[4], t[5], t[6]});
        position = {position.x + moved.x, position.y + moved.y, position.z + moved.z};
        rotation = Multiply(rotation, local);
    }
    *where = position;
    *turn = rotation;
    return true;
}

// Read with checks (the game's memory, through Unreal::Read): a vector of `count` items of `size` bytes at `address`.
template <class T>
bool ReadMany(Unreal& unreal, uintptr_t address, size_t count, std::vector<T>* out) {
    out->resize(count);
    return count == 0 || (address && unreal.Read(address, out->data(), count * sizeof(T)));
}

template <class T>
void JsonList(std::string* json, const std::vector<T>& values) {
    *json += "[";
    for (size_t i = 0; i < values.size(); i++) {
        if (i) *json += ",";
        if constexpr (std::is_floating_point_v<T>) {
            char text[32];
            std::snprintf(text, sizeof(text), "%.6g", static_cast<double>(values[i]));
            *json += text;
        } else {
            *json += std::to_string(values[i]);
        }
    }
    *json += "]";
}

}  // namespace

// The skeleton of the character's body (and, where the game keeps a copy of it in memory, the geometry of the body and
// the clothes on it, with their weights) into %LOCALAPPDATA%\MDMP\skeleton.json: what tools/skeleton_template.py makes the
// template for Blender of. Coordinates as the engine has them (cm, Z up, left-handed).
void Avatars::ExportSkeleton(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const uintptr_t body = objects.pawn ? unreal.Member(objects.pawn, "Mesh") : 0;
    const uintptr_t source = body ? unreal.Member(body, "SkeletalMesh") : 0;
    RawArray infos{}, poses{};
    if (!source || !unreal.Read(source + kMeshRefSkeleton + kRawBoneInfo, &infos, sizeof(infos)) ||
        !unreal.Read(source + kMeshRefSkeleton + kRawBonePose, &poses, sizeof(poses)) || infos.num <= 0 || infos.num > 1000 ||
        infos.num != poses.num)
        return log("skeleton: the body's skeleton cannot be read");
    std::string json = "{\"mesh\":\"" + unreal.ObjectName(source) + "\",\"bones\":[";
    for (int32_t i = 0; i < infos.num; i++) {
        const uintptr_t info = reinterpret_cast<uintptr_t>(infos.data) + i * kBoneInfoSize;
        int32_t parent = -1;
        float t[12] = {};
        unreal.Read(info + 8, &parent, sizeof(parent));
        unreal.Read(reinterpret_cast<uintptr_t>(poses.data) + i * kTransformSize, t, sizeof(t));
        if (i) json += ",";
        json += "{\"name\":\"" + unreal.NameAt(info) + "\",\"parent\":" + std::to_string(parent) + ",\"q\":";
        JsonList(&json, std::vector<float>{t[0], t[1], t[2], t[3]});
        json += ",\"t\":";
        JsonList(&json, std::vector<float>{t[4], t[5], t[6]});
        json += ",\"s\":";
        JsonList(&json, std::vector<float>{t[8], t[9], t[10]});
        json += "}";
    }
    json += "],\"parts\":[";
    std::vector<std::string> bodyBones(static_cast<size_t>(infos.num));
    for (int32_t i = 0; i < infos.num; i++) bodyBones[i] = unreal.NameAt(reinterpret_cast<uintptr_t>(infos.data) + i * kBoneInfoSize);
    int parts = 0;
    // the meshes on the character, and every other mesh loaded on its skeleton (the game glues the clothes into one mesh
    // at run time, of which it keeps no copy, but the pieces it glued are loaded on their own)
    std::vector<std::pair<std::string, uintptr_t>> wanted;
    for (const char* part : {"Mesh", "Torso", "Hair", "Hat", "Beard"}) {
        const uintptr_t component = unreal.Member(objects.pawn, part);
        if (const uintptr_t mesh = component ? unreal.Member(component, "SkeletalMesh") : 0) wanted.emplace_back(part, mesh);
    }
    const uintptr_t skeleton = unreal.Pointer(source + kMeshSkeleton);
    for (const uintptr_t mesh : unreal.FindInstances("SkeletalMesh"))
        if (unreal.Pointer(mesh + kMeshSkeleton) == skeleton &&
            std::none_of(wanted.begin(), wanted.end(), [&](const auto& w) { return w.second == mesh; }))
            wanted.emplace_back(unreal.ObjectName(mesh), mesh);
    for (const auto& [label, mesh] : wanted) {
        const char* part = label.c_str();
        const uintptr_t renderData = mesh ? unreal.Pointer(mesh + kMeshRenderData) : 0;
        RawArray lods{};
        if (!renderData || !unreal.Read(renderData + kRdLods, &lods, sizeof(lods)) || lods.num <= 0) continue;
        const uintptr_t lod = unreal.Pointer(reinterpret_cast<uintptr_t>(lods.data));
        const uintptr_t positions = unreal.Pointer(lod + kLodPositions + 0x28);
        const uint32_t vertices = unreal.Pointer(lod + kLodPositions + 0x34) & 0xFFFFFFFF;
        const uintptr_t texcoords = unreal.Pointer(lod + kLodStatic + kSmTexcoordPtr);
        const uint32_t texStride = unreal.Pointer(lod + kLodStatic + kSmTexcoordStride) & 0xFFFFFFFF;
        const uint32_t texCount = unreal.Pointer(lod + kLodStatic + 0x78) & 0xFFFFFFFF;
        const uintptr_t skin = lod + kLodSkin;
        const uintptr_t weightData = unreal.Pointer(skin + 0x38);
        const uint32_t influences = unreal.Pointer(skin + 0x24) & 0xFFFFFFFF;
        uint8_t wide = 0, variable = 0, indexSize = 0;
        unreal.Read(skin + 0x28, &wide, 1);
        unreal.Read(skin + 0x21, &variable, 1);
        unreal.Read(lod + kLodIndices, &indexSize, 1);
        const uintptr_t indexBuffer = unreal.Pointer(lod + kLodIndices + 8);
        RawArray indexArray{};
        if (indexBuffer) unreal.Read(indexBuffer + 0x28, &indexArray, sizeof(indexArray));
        log(std::string("skeleton: ") + part + " " + unreal.ObjectName(mesh) + ": " + std::to_string(vertices) + " vertices, positions " +
            (positions ? "in memory" : "not kept") + ", texture places " + (texcoords ? "in memory" : "not kept") + " (stride " +
            std::to_string(texStride) + ", " + std::to_string(texCount) + "), weights " + (weightData ? "in memory" : "not kept") +
            " (" + std::to_string(influences) + (wide ? ", 16-bit" : "") + (variable ? ", variable" : "") + "), indices " +
            std::to_string(indexArray.num) + " of " + std::to_string(indexSize) + " bytes");
        if (!positions || !weightData || !indexArray.data || variable || vertices == 0 || vertices > 500000 || influences == 0 ||
            influences > 12 || indexArray.num <= 0 || indexArray.num > 3000000 || (indexSize != 2 && indexSize != 4))
            continue;
        std::vector<float> position;
        auto failed = [&](const char* what) { log(std::string("skeleton: ") + part + ": " + what + " cannot be read"); };
        if (!ReadMany(unreal, positions, size_t{vertices} * 3, &position)) {
            failed("the positions");
            continue;
        }
        // a copy the game let go of holds someone else's bytes by now: such positions are not kept
        const bool sane = std::all_of(position.begin(), position.end(), [](float f) { return std::isfinite(f) && std::fabs(f) < 400; });
        if (!sane) {
            failed("sane positions");
            continue;
        }
        std::vector<float> uv(size_t{vertices} * 2, 0.0f);
        if (texcoords && texCount > 0 && (texStride == 8 || texStride == 4)) {
            std::vector<uint8_t> raw;
            if (ReadMany(unreal, texcoords, size_t{vertices} * texCount * texStride, &raw))
                for (uint32_t v = 0; v < vertices; v++) {
                    const uint8_t* at = raw.data() + size_t{v} * texCount * texStride;  // the first set of each vertex
                    if (texStride == 8) {
                        std::memcpy(&uv[v * 2], at, 8);
                    } else {
                        for (int k = 0; k < 2; k++) {  // half floats
                            uint16_t h;
                            std::memcpy(&h, at + k * 2, 2);
                            const uint32_t sign = (h & 0x8000u) << 16, exponent = (h >> 10) & 0x1F, fraction = h & 0x3FF;
                            uint32_t bits = exponent == 0 ? sign : sign | ((exponent - 15 + 127) << 23) | (fraction << 13);
                            std::memcpy(&uv[v * 2 + k], &bits, 4);
                        }
                    }
                }
        }
        std::vector<uint32_t> indices(static_cast<size_t>(indexArray.num));
        if (indexSize == 2) {
            std::vector<uint16_t> narrow;
            if (!ReadMany(unreal, reinterpret_cast<uintptr_t>(indexArray.data), indices.size(), &narrow)) {
                failed("the indices");
                continue;
            }
            for (size_t k = 0; k < narrow.size(); k++) indices[k] = narrow[k];
        } else if (!ReadMany(unreal, reinterpret_cast<uintptr_t>(indexArray.data), indices.size(), &indices)) {
            failed("the indices");
            continue;
        }
        // the weights: per vertex `influences` bone numbers of its section's bone map, then as many weights
        const size_t boneBytes = wide ? 2 : 1, stride = influences * (boneBytes + 1);
        std::vector<uint8_t> raw;
        if (!ReadMany(unreal, weightData, size_t{vertices} * stride, &raw)) {
            failed("the weights");
            continue;
        }
        // each mesh numbers the bones of its own reference skeleton: to the body's numbers by name (none = the root)
        RawArray own{};
        std::vector<int32_t> toBody;
        if (unreal.Read(mesh + kMeshRefSkeleton + kRawBoneInfo, &own, sizeof(own)) && own.num > 0 && own.num <= 1000)
            for (int32_t i = 0; i < own.num; i++) {
                const auto at = std::find(bodyBones.begin(), bodyBones.end(),
                                          unreal.NameAt(reinterpret_cast<uintptr_t>(own.data) + i * kBoneInfoSize));
                toBody.push_back(at == bodyBones.end() ? 0 : static_cast<int32_t>(at - bodyBones.begin()));
            }
        if (toBody.empty()) {
            failed("the bones");
            continue;
        }
        std::vector<int32_t> joints(size_t{vertices} * 4, 0);
        std::vector<int32_t> weights(size_t{vertices} * 4, 0);
        RawArray sections{};
        unreal.Read(lod + kLodSections, &sections, sizeof(sections));
        std::vector<int32_t> materialOf;
        for (int32_t s = 0; s < sections.num && s < 64; s++) {
            const uintptr_t section = reinterpret_cast<uintptr_t>(sections.data) + s * kSectionSize;
            uint32_t base = 0, count = 0;
            uint16_t material = 0;
            RawArray boneMap{};
            unreal.Read(section + kSecBaseVertex, &base, 4);
            unreal.Read(section + kSecVertices, &count, 4);
            unreal.Read(section + kSecMaterial, &material, 2);
            unreal.Read(section + kSecBoneMap, &boneMap, sizeof(boneMap));
            std::vector<uint16_t> map;
            if (boneMap.num <= 0 || boneMap.num > 1000 || !ReadMany(unreal, reinterpret_cast<uintptr_t>(boneMap.data), boneMap.num, &map)) continue;
            materialOf.push_back(material);
            for (uint32_t v = base; v < base + count && v < vertices; v++) {
                const uint8_t* at = raw.data() + size_t{v} * stride;
                // the four heaviest are enough for a reference
                for (uint32_t k = 0; k < influences && k < 4; k++) {
                    uint32_t local = boneBytes == 2 ? (at[k * 2] | (at[k * 2 + 1] << 8)) : at[k];
                    const uint16_t bone = local < map.size() ? map[local] : 0;
                    joints[v * 4 + k] = bone < toBody.size() ? toBody[bone] : 0;
                    weights[v * 4 + k] = at[influences * boneBytes + k];
                }
            }
        }
        json += std::string(parts++ ? "," : "") + "{\"part\":\"" + part + "\",\"mesh\":\"" + unreal.ObjectName(mesh) + "\",\"positions\":";
        JsonList(&json, position);
        json += ",\"uv\":";
        JsonList(&json, uv);
        json += ",\"indices\":";
        JsonList(&json, indices);
        json += ",\"joints\":";
        JsonList(&json, joints);
        json += ",\"weights\":";
        JsonList(&json, weights);
        json += "}";
    }
    json += "]}";
    wchar_t folder[MAX_PATH] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", folder, MAX_PATH);
    std::ofstream file(std::wstring(folder) + L"\\MDMP\\skeleton.json", std::ios::binary);
    file << json;
    log("skeleton: " + std::to_string(infos.num) + " bones and " + std::to_string(parts) + " part(s) with geometry written, " +
        std::to_string(json.size()) + " bytes");
}

void Avatars::SkinBones(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const uintptr_t body = objects.pawn ? unreal.Member(objects.pawn, "Mesh") : 0;
    const uintptr_t mesh = body ? unreal.Member(body, "SkeletalMesh") : 0;
    RawArray infos{};
    if (!mesh || !unreal.Read(mesh + kMeshRefSkeleton + kRawBoneInfo, &infos, sizeof(infos)) || infos.num <= 0 || infos.num > 1000)
        return log("skin: the body's skeleton cannot be read");
    std::string line = "skin: " + unreal.ObjectName(mesh) + " has " + std::to_string(infos.num) + " bones:";
    for (int32_t i = 0; i < infos.num; i++) {
        const uintptr_t info = reinterpret_cast<uintptr_t>(infos.data) + i * kBoneInfoSize;
        int32_t parent = -1;
        unreal.Read(info + 8, &parent, sizeof(parent));
        line += " " + std::to_string(i) + "=" + unreal.NameAt(info) + "<" + std::to_string(parent);
        if (line.size() > 900) {
            log(line);
            line = "skin:";
        }
    }
    log(line);
    // the materials of the character's parts, which are made for skeletal meshes: added to model.materials' list
    for (const char* part : {"Mesh", "Torso", "Hair", "Hat", "Beard"}) {
        const uintptr_t component = unreal.Member(objects.pawn, part);
        if (!component) continue;
        Call count(numMaterials_);
        if (!unreal.Invoke(component, count)) continue;
        for (int32_t i = 0; i < std::min(count.Get<int32_t>("ReturnValue"), 8); i++) {
            Call get(getMaterial_);
            get.Set("ElementIndex", i);
            // the material and its parents: an instance's own texture parameters are those it sets
            uintptr_t material = unreal.Invoke(component, get) ? get.Get<uintptr_t>("ReturnValue") : 0;
            for (int depth = 0; material && depth < 6; depth++, material = unreal.Member(material, "Parent")) {
                const int32_t at = unreal.PropertyOffset(material, "TextureParameterValues");
                RawArray values{};
                std::string text = std::string("skin: (") + part + " " + std::to_string(i) + " depth " + std::to_string(depth) + ") " +
                                   unreal.ClassName(material) + " " + unreal.ObjectName(material);
                if (at < 0 || !unreal.Read(material + at, &values, sizeof(values)) || values.num <= 0 || values.num > 64) {
                    log(text);
                    if (at < 0) break;  // a material, not an instance: the top
                    continue;
                }
                text += " is material " + std::to_string(model_.materials.size()) + ":";
                for (int32_t k = 0; k < values.num && k < 8; k++)
                    text += " " + std::to_string(k) + "=" + unreal.NameAt(reinterpret_cast<uintptr_t>(values.data) + k * 40);
                model_.materials.push_back(unreal.Reference(material));
                log(text);
            }
        }
    }
}

// A material of the game made for the character's clothes (skeletal meshes) with a texture parameter "Diffuse": its
// number in model.materials' list (added there) and the parameter's place; -1 = none.
int Avatars::FabricMaterial(Unreal& unreal, const PlayerObjects& objects, int* slot) {
    const uintptr_t torso = objects.pawn ? unreal.Member(objects.pawn, "Torso") : 0;
    Call count(numMaterials_);
    if (!torso || !unreal.Invoke(torso, count)) return -1;
    for (int32_t i = 0; i < std::min(count.Get<int32_t>("ReturnValue"), 8); i++) {
        Call get(getMaterial_);
        get.Set("ElementIndex", i);
        uintptr_t material = unreal.Invoke(torso, get) ? get.Get<uintptr_t>("ReturnValue") : 0;
        for (int depth = 0; material && depth < 6; depth++, material = unreal.Member(material, "Parent")) {
            const int32_t at = unreal.PropertyOffset(material, "TextureParameterValues");
            RawArray values{};
            if (at < 0) break;
            if (!unreal.Read(material + at, &values, sizeof(values)) || values.num <= 0 || values.num > 64) continue;
            for (int32_t k = 0; k < values.num; k++)
                if (unreal.NameAt(reinterpret_cast<uintptr_t>(values.data) + k * 40) == "Diffuse") {
                    model_.materials.push_back(unreal.Reference(material));
                    *slot = k;
                    return static_cast<int>(model_.materials.size()) - 1;
                }
        }
    }
    return -1;
}

void Avatars::SpawnSkin(Unreal& unreal, const PlayerObjects& objects, int bone, float size, int material, int slot, const Log& log) {
    const uintptr_t body = objects.pawn ? unreal.Member(objects.pawn, "Mesh") : 0;
    const uintptr_t source = body ? unreal.Member(body, "SkeletalMesh") : 0;
    V3 at{};
    Quat turn{};
    RawArray infos{};
    if (!source || !BonePlace(unreal, source, bone, &at, &turn) ||
        !unreal.Read(source + kMeshRefSkeleton + kRawBoneInfo, &infos, sizeof(infos)))
        return log("skin: no bone " + std::to_string(bone));

    // a cube about the bone, turned as the bone is: four corners a face, each with the face's normal
    SkinnedModel cube;
    cube.skeleton.push_back({unreal.NameAt(reinterpret_cast<uintptr_t>(infos.data) + bone * kBoneInfoSize), -1});
    const float h = size / 2;
    const float faces[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const auto& n : faces) {
        float u[3], v[3];
        if (n[2] != 0) u[0] = 1, u[1] = 0, u[2] = 0;
        else u[0] = 0, u[1] = 0, u[2] = 1;
        v[0] = n[1] * u[2] - n[2] * u[1], v[1] = n[2] * u[0] - n[0] * u[2], v[2] = n[0] * u[1] - n[1] * u[0];
        const uint32_t first = static_cast<uint32_t>(cube.positions.size() / 3);
        const V3 normal = Rotate(turn, V3{n[0], n[1], n[2]});
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (const auto& c : corners) {
            const V3 local{h * (n[0] + c[0] * u[0] + c[1] * v[0]), h * (n[1] + c[0] * u[1] + c[1] * v[1]),
                           h * (n[2] + c[0] * u[2] + c[1] * v[2])};
            const V3 r = Rotate(turn, local);
            cube.positions.insert(cube.positions.end(), {at.x + r.x, at.y + r.y, at.z + r.z});
            cube.normals.insert(cube.normals.end(), {normal.x, normal.y, normal.z});
            cube.uv.insert(cube.uv.end(), {(c[0] + 1) / 2, (1 - c[1]) / 2});
            cube.joints.insert(cube.joints.end(), {0, 0, 0, 0});
            cube.weights.insert(cube.weights.end(), {255, 0, 0, 0});
        }
        for (const uint32_t i : {0u, 2u, 1u, 0u, 3u, 2u}) cube.indices.push_back(first + i);
    }
    ShowSkinned(unreal, objects, cube, material, slot, log);
}

// %LOCALAPPDATA%\MDMP\test.glb (a model made in Blender on the template) on the character, with its own picture on a
// material of the game's clothes (or material N, parameter P of model.materials).
void Avatars::SpawnGlb(Unreal& unreal, const PlayerObjects& objects, int material, int slot, const Log& log) {
    wchar_t folder[MAX_PATH] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", folder, MAX_PATH);
    std::ifstream file(std::wstring(folder) + L"\\MDMP\\test.glb", std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    SkinnedModel model;
    std::string why;
    if (!ReadGlb(bytes, &model, &why)) return log("glb: test.glb: " + why);
    log("glb: test.glb has " + std::to_string(model.positions.size() / 3) + " vertices, " + std::to_string(model.indices.size() / 3) +
        " triangles, " + std::to_string(model.skeleton.size()) + " joints, a picture of " + std::to_string(model.picture.size()) + " bytes");
    if (material < 0) material = FabricMaterial(unreal, objects, &slot);
    ShowSkinned(unreal, objects, model, material, slot, log);
}

void Avatars::ShowSkinned(Unreal& unreal, const PlayerObjects& objects, const SkinnedModel& model, int material, int slot,
                          const Log& log) {
    std::string why;
    if (!skin::Supported(&why)) return log("skin: " + why);
    if (!model_.spawnObject.object || !model_.skeletalMeshClass) return log("skin: the game has no GameplayStatics.SpawnObject");
    const uintptr_t body = objects.pawn ? unreal.Member(objects.pawn, "Mesh") : 0;
    const uintptr_t source = body ? unreal.Member(body, "SkeletalMesh") : 0;
    skin::Prepared prepared;
    if (!skin::Prepare(unreal, source, model, &prepared, &why)) return log("skin: " + why);
    if (!prepared.unknown.empty()) log("skin: joints the game's skeleton lacks (on a parent or the root):" + prepared.unknown);

    // an empty skeletal mesh of the engine, kept by the world until something holds it
    Call spawn(model_.spawnObject);
    spawn.Set("ObjectClass", model_.skeletalMeshClass).Set("Outer", objects.world);
    const uintptr_t mesh = unreal.Invoke(gameplayStatics_, spawn) ? spawn.Get<uintptr_t>("ReturnValue") : 0;
    if (!mesh) return log("skin: SpawnObject made no mesh");
    const bool built = skin::Fill(mesh, source, prepared, &why);
    log("skin: native build " + std::string(built ? "done" : "failed: " + why) + "; " + std::to_string(prepared.boneMap.size()) +
        " bone(s)");
    if (!built) return;

    // shown by a mesh actor that goes with the body and takes its pose
    MoveState state{};
    uintptr_t component = 0;
    const uintptr_t actor = SpawnMesh(unreal, objects.world, mesh, state, &component, log);
    if (!actor) return;
    model_.spawned.push_back(unreal.Reference(actor));
    if (!component) return;
    Follow(unreal, actor, component, body, "skin", log);
    log("skin: " + std::to_string(model.positions.size() / 3) + " vertices on the character, mesh " + unreal.ObjectName(mesh));
    PutTexture(unreal, objects, component, material, slot, log, model.picture.empty() ? nullptr : &model.picture);
}

}  // namespace mdmp::game
#endif
