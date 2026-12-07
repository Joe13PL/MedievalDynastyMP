// Research (CMake -DMDMP_RESEARCH=ON only): can a skeletal mesh of the engine be made at run time, without the game's
// packages and without the editor, so that a server could bring its own clothes and armour (made in Blender) that move with
// the character? As glTFRuntime does it: an empty USkeletalMesh (GameplayStatics.SpawnObject), the skeleton of the
// character's body copied onto it, and render data built by hand: vertex buffers, skin weights, indices, one section; then
// USkeletalMesh::InitResources. A component shows it and follows the body's pose (SetMasterPoseComponent).
//
// Nothing of this is reachable through the engine's reflection, so it calls the engine's own native functions, at the
// addresses the game's own symbol file (Medieval_Dynasty-Win64-Shipping.pdb, which comes with the game) gives for exactly
// this build of the game; the layouts of the structs are from that file too. Before anything is called the running game is
// checked to be that build (the identity of the symbol file written into the exe), and every address to be the start of a
// function. Another build: nothing is called.
#include "avatars.h"
#include "glb.h"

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

// ---- the build of the game this was read for: its symbol file's identity (RSDS record of the exe) ----
constexpr GUID kPdbGuid = {0x4a4425c4, 0xcd38, 0x4534, {0x8b, 0x2d, 0x3f, 0x26, 0xda, 0xf0, 0x59, 0xae}};
constexpr DWORD kPdbAge = 1;

// ---- native functions (RVA in Medieval_Dynasty-Win64-Shipping.exe) ----
enum Native : int {
    kMalloc,                   // FMemory::Malloc(SIZE_T, uint32 alignment)
    kRenderDataCtor,           // FSkeletalMeshRenderData::FSkeletalMeshRenderData()
    kLodCtor,                  // FSkeletalMeshLODRenderData::FSkeletalMeshLODRenderData(bool bAddRef)
    kSectionCtor,              // FSkelMeshRenderSection::FSkelMeshRenderSection()
    kSetMaxBoneInfluences,     // FSkinWeightDataVertexBuffer::SetMaxBoneInfluences(uint32)
    kPositionInit,             // FPositionVertexBuffer::Init(const TArray<FVector>&, bool bNeedsCPUAccess)
    kStaticInit,               // FStaticMeshVertexBuffer::Init(uint32 vertices, uint32 texcoords, bool bNeedsCPUAccess)
    kSkinAssign,               // FSkinWeightVertexBuffer::operator=(const TArray<FSkinWeightInfo>&)
    kRebuildIndex,             // FMultiSizeIndexContainer::RebuildIndexBuffer(uint8 size, const TArray<uint32>&)
    kMeshInitResources,        // USkeletalMesh::InitResources()
    kCalculateInvRefMatrices,  // USkeletalMesh::CalculateInvRefMatrices()
    kRefSkeletonAssign,        // FReferenceSkeleton::operator=(const FReferenceSkeleton&)
    kResizeDupVert,            // TSkeletalMeshVertexData<uint32>::ResizeBuffer(uint32)
    kResizeDupIndex,           // TSkeletalMeshVertexData<FIndexLengthPair>::ResizeBuffer(uint32)
    kGetDataPointer,           // TSkeletalMeshVertexData<...>::GetDataPointer() (one body for all of them)
    kNativeCount
};
constexpr uint32_t kRva[kNativeCount] = {0x00F95310, 0x02DE5850, 0x02DE4C00, 0x02DE4AE0, 0x02D6B070, 0x02D2F0D0, 0x02D5A060, 0x02D44EA0,
                                         0x02D32C20, 0x02DC38E0, 0x02DB5120, 0x02DE6AA0, 0x02E037F0, 0x02E03850, 0x0230BE00};

// ---- layouts (UE 4.27 as this game builds it, from its symbol file) ----
constexpr size_t kRenderDataSize = 0x18, kLodSize = 0x4A8, kSectionSize = 0xE8, kLodInfoSize = 0xB8, kMaterialSize = 0x28;
constexpr size_t kBoneInfoSize = 0xC, kTransformSize = 0x30;
// USkeletalMesh
constexpr size_t kMeshStreamingBits = 0x54, kMeshRenderData = 0x78, kMeshSkeleton = 0x80, kMeshImportedBounds = 0x88,
                 kMeshExtendedBounds = 0xA4, kMeshMaterials = 0xD8, kMeshLodInfo = 0xF8, kMeshRefSkeleton = 0x1B0;
constexpr size_t kBoundsSize = 0x1C;
// FReferenceSkeleton
constexpr size_t kRawBoneInfo = 0x0, kRawBonePose = 0x10;
// FSkeletalMeshRenderData
constexpr size_t kRdLods = 0x0, kRdInlined = 0x11, kRdNonOptional = 0x12;
// FSkeletalMeshLODRenderData
constexpr size_t kLodSections = 0x10, kLodIndices = 0x20, kLodStatic = 0x40, kLodPositions = 0x40 + 0x88, kLodSkin = 0x148,
                 kLodActiveBones = 0x3A0, kLodRequiredBones = 0x3B0;
// FStaticMeshVertexBuffer
constexpr size_t kSmTangentsPtr = 0x60, kSmTexcoordPtr = 0x68, kSmTangentsStride = 0x70, kSmTexcoordStride = 0x74,
                 kSmFullPrecisionUVs = 0x80;
// FSkelMeshRenderSection
constexpr size_t kSecMaterial = 0x0, kSecBaseIndex = 0x4, kSecTriangles = 0x8, kSecCastShadow = 0xD, kSecBaseVertex = 0x10,
                 kSecBoneMap = 0x28, kSecVertices = 0x38, kSecMaxInfluences = 0x3C, kSecDupVert = 0x58 + 0x30,
                 kSecDupIndex = 0x58 + 0x58, kSecDisabled = 0xE0;
constexpr size_t kIndexLengthPairSize = 8;

struct RawArray {  // TArray as the engine lays it out
    void* data;
    int32_t num, max;
};
struct V3 {
    float x, y, z;
};
struct Quat {
    float x, y, z, w;
};
struct SkinWeight {  // FSkinWeightInfo: bones of the section's bone map, and weights that add up to 255
    uint16_t bones[12];
    uint8_t weights[12];
};
static_assert(sizeof(SkinWeight) == 0x24);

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
int8_t Pack(float f) {  // FPackedNormal: -1..1 as -127..127
    const long n = std::lround(f * 127.0f);
    return static_cast<int8_t>(n < -127 ? -127 : n > 127 ? 127 : n);
}
uint16_t Half(float f) {  // FFloat16, for when the game keeps texture places at half precision
    uint32_t b;
    std::memcpy(&b, &f, 4);
    const uint32_t sign = (b >> 16) & 0x8000;
    const int32_t exponent = static_cast<int32_t>((b >> 23) & 0xFF) - 127 + 15;
    if (exponent <= 0) return static_cast<uint16_t>(sign);
    if (exponent >= 31) return static_cast<uint16_t>(sign | 0x7C00);
    return static_cast<uint16_t>(sign | (exponent << 10) | ((b >> 13) & 0x3FF));
}

// Is the running game the build whose symbols are above, and is every address the start of a function (a function before
// it ends in int3 padding)? Reads the exe's own image in memory.
bool CheckBuild(uintptr_t base, std::string* why) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& debug = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
    bool same = false;
    const auto* entries = reinterpret_cast<const IMAGE_DEBUG_DIRECTORY*>(base + debug.VirtualAddress);
    for (DWORD i = 0; i < debug.Size / sizeof(IMAGE_DEBUG_DIRECTORY); i++) {
        if (entries[i].Type != IMAGE_DEBUG_TYPE_CODEVIEW || entries[i].SizeOfData < 24) continue;
        const auto* record = reinterpret_cast<const uint8_t*>(base + entries[i].AddressOfRawData);
        GUID guid;
        DWORD age;
        std::memcpy(&guid, record + 4, sizeof(guid));
        std::memcpy(&age, record + 20, sizeof(age));
        same = std::memcmp(record, "RSDS", 4) == 0 && guid == kPdbGuid && age == kPdbAge;
    }
    if (!same) return *why = "the game is another build than the one its symbols were read from", false;
    const DWORD imageSize = nt->OptionalHeader.SizeOfImage;
    for (int i = 0; i < kNativeCount; i++)
        if (kRva[i] >= imageSize || *reinterpret_cast<const uint8_t*>(base + kRva[i] - 1) != 0xCC)
            return *why = "native function " + std::to_string(i) + " is not where the symbols say", false;
    return true;
}

// What the native part builds from: all prepared beforehand, so that the part itself holds nothing to unwind.
struct Build {
    uintptr_t base;
    uintptr_t mesh, source;  // the new USkeletalMesh, and the body's, whose skeleton, material and bounds it takes
    const V3* positions;
    const uint8_t* tangents;  // per vertex: TangentX, TangentZ as FPackedNormal (8 bytes)
    const float* uv;          // per vertex: u, v
    const SkinWeight* weights;
    const uint32_t* indices;
    uint32_t vertices, indexCount;
    const uint16_t* boneMap;  // the bones of the reference skeleton the weights' numbers stand for
    int32_t boneMapCount;
    int32_t boneCount;
    // filled in
    uint32_t tangentsStride, texcoordStride;
    int failedAt;
};

template <class F>
F Fn(const Build& b, Native n) {
    return reinterpret_cast<F>(b.base + kRva[n]);
}
void* Allocate(const Build& b, size_t size, uint32_t alignment = 16) {
    void* p = Fn<void* (*)(size_t, uint32_t)>(b, kMalloc)(size, alignment);
    if (p) std::memset(p, 0, size);
    return p;
}
template <class T>
T& At(uintptr_t object, size_t offset) {
    return *reinterpret_cast<T*>(object + offset);
}
// an engine array (its memory from the engine's allocator, as the engine will free or grow it)
bool EngineArray(const Build& b, uintptr_t where, size_t elementSize, int32_t count) {
    void* data = Allocate(b, elementSize * static_cast<size_t>(count));
    if (!data) return false;
    At<RawArray>(where, 0) = {data, count, count};
    return true;
}

bool BuildSkin(Build& b) {
    b.failedAt = 1;
    const uintptr_t renderData = reinterpret_cast<uintptr_t>(Allocate(b, kRenderDataSize));
    const uintptr_t lod = reinterpret_cast<uintptr_t>(Allocate(b, kLodSize));
    const uintptr_t section = reinterpret_cast<uintptr_t>(Allocate(b, kSectionSize));
    if (!renderData || !lod || !section) return false;
    Fn<void (*)(uintptr_t)>(b, kRenderDataCtor)(renderData);
    Fn<void (*)(uintptr_t, bool)>(b, kLodCtor)(lod, true);
    Fn<void (*)(uintptr_t)>(b, kSectionCtor)(section);

    b.failedAt = 2;  // the section: every triangle and vertex
    At<uint16_t>(section, kSecMaterial) = 0;
    At<uint32_t>(section, kSecBaseIndex) = 0;
    At<uint32_t>(section, kSecTriangles) = b.indexCount / 3;
    At<bool>(section, kSecCastShadow) = true;
    At<uint32_t>(section, kSecBaseVertex) = 0;
    if (!EngineArray(b, section + kSecBoneMap, sizeof(uint16_t), b.boneMapCount)) return false;
    std::memcpy(At<RawArray>(section, kSecBoneMap).data, b.boneMap, sizeof(uint16_t) * b.boneMapCount);
    At<uint32_t>(section, kSecVertices) = b.vertices;
    At<int32_t>(section, kSecMaxInfluences) = 4;
    At<bool>(section, kSecDisabled) = false;
    // the duplicated vertices of recomputed tangents: the engine makes GPU buffers of them, and an empty one is refused
    Fn<void (*)(uintptr_t, uint32_t)>(b, kResizeDupVert)(section + kSecDupVert, 1);
    Fn<void (*)(uintptr_t, uint32_t)>(b, kResizeDupIndex)(section + kSecDupIndex, b.vertices);
    auto data = Fn<uint8_t* (*)(uintptr_t)>(b, kGetDataPointer);
    if (uint8_t* p = data(section + kSecDupVert)) std::memset(p, 0, sizeof(uint32_t));
    if (uint8_t* p = data(section + kSecDupIndex)) std::memset(p, 0, kIndexLengthPairSize * b.vertices);
    At<RawArray>(lod, kLodSections) = {reinterpret_cast<void*>(section), 1, 1};

    b.failedAt = 3;  // positions
    RawArray positions{const_cast<V3*>(b.positions), static_cast<int32_t>(b.vertices), static_cast<int32_t>(b.vertices)};
    Fn<void (*)(uintptr_t, const RawArray*, bool)>(b, kPositionInit)(lod + kLodPositions, &positions, true);

    b.failedAt = 4;  // tangents and texture places: full precision texture places, if the game keeps them so
    const uintptr_t staticBuffer = lod + kLodStatic;
    At<bool>(staticBuffer, kSmFullPrecisionUVs) = true;
    Fn<void (*)(uintptr_t, uint32_t, uint32_t, bool)>(b, kStaticInit)(staticBuffer, b.vertices, 1, true);
    b.tangentsStride = At<uint32_t>(staticBuffer, kSmTangentsStride);
    b.texcoordStride = At<uint32_t>(staticBuffer, kSmTexcoordStride);
    uint8_t* tangents = At<uint8_t*>(staticBuffer, kSmTangentsPtr);
    uint8_t* texcoords = At<uint8_t*>(staticBuffer, kSmTexcoordPtr);
    if (!tangents || !texcoords || b.tangentsStride != 8 || (b.texcoordStride != 8 && b.texcoordStride != 4)) return false;
    for (uint32_t v = 0; v < b.vertices; v++) {
        std::memcpy(tangents + v * 8, b.tangents + v * 8, 8);
        if (b.texcoordStride == 8) {
            std::memcpy(texcoords + v * 8, b.uv + v * 2, 8);
        } else {
            const uint16_t half[2] = {Half(b.uv[v * 2]), Half(b.uv[v * 2 + 1])};
            std::memcpy(texcoords + v * 4, half, 4);
        }
    }

    b.failedAt = 5;  // skin weights: four bones a vertex at most, 8-bit bone numbers
    Fn<void (*)(uintptr_t, uint32_t)>(b, kSetMaxBoneInfluences)(lod + kLodSkin, 4);
    RawArray weights{const_cast<SkinWeight*>(b.weights), static_cast<int32_t>(b.vertices), static_cast<int32_t>(b.vertices)};
    Fn<void* (*)(uintptr_t, const RawArray*)>(b, kSkinAssign)(lod + kLodSkin, &weights);

    b.failedAt = 6;  // indices
    RawArray indices{const_cast<uint32_t*>(b.indices), static_cast<int32_t>(b.indexCount), static_cast<int32_t>(b.indexCount)};
    Fn<void (*)(uintptr_t, uint8_t, const RawArray*)>(b, kRebuildIndex)(lod + kLodIndices, b.vertices > 0xFFFF ? 4 : 2, &indices);

    b.failedAt = 7;  // the bones the level of detail moves: all of the skeleton, in order
    if (!EngineArray(b, lod + kLodActiveBones, sizeof(uint16_t), b.boneCount) ||
        !EngineArray(b, lod + kLodRequiredBones, sizeof(uint16_t), b.boneCount))
        return false;
    for (int32_t i = 0; i < b.boneCount; i++) {
        static_cast<uint16_t*>(At<RawArray>(lod, kLodActiveBones).data)[i] = static_cast<uint16_t>(i);
        static_cast<uint16_t*>(At<RawArray>(lod, kLodRequiredBones).data)[i] = static_cast<uint16_t>(i);
    }

    b.failedAt = 8;  // the render data: this one level of detail, kept in memory (not streamed)
    if (!EngineArray(b, renderData + kRdLods, sizeof(void*), 1)) return false;
    *static_cast<uintptr_t*>(At<RawArray>(renderData, kRdLods).data) = lod;
    At<uint8_t>(renderData, kRdInlined) = 1;
    At<uint8_t>(renderData, kRdNonOptional) = 1;

    b.failedAt = 9;  // the mesh: the body's skeleton, first material and bounds; one level of detail
    const uintptr_t mesh = b.mesh, source = b.source;
    At<uint8_t>(mesh, kMeshStreamingBits) |= 1;  // NeverStream
    At<uintptr_t>(mesh, kMeshSkeleton) = At<uintptr_t>(source, kMeshSkeleton);
    std::memcpy(reinterpret_cast<void*>(mesh + kMeshImportedBounds), reinterpret_cast<void*>(source + kMeshImportedBounds), kBoundsSize);
    std::memcpy(reinterpret_cast<void*>(mesh + kMeshExtendedBounds), reinterpret_cast<void*>(source + kMeshExtendedBounds), kBoundsSize);
    const RawArray& sourceMaterials = At<RawArray>(source, kMeshMaterials);
    if (sourceMaterials.num < 1 || !EngineArray(b, mesh + kMeshMaterials, kMaterialSize, 1)) return false;
    std::memcpy(At<RawArray>(mesh, kMeshMaterials).data, sourceMaterials.data, kMaterialSize);  // a pointer and names: plain data
    if (!EngineArray(b, mesh + kMeshLodInfo, kLodInfoSize, 1)) return false;
    *static_cast<float*>(At<RawArray>(mesh, kMeshLodInfo).data) = 1.0f;  // ScreenSize
    Fn<void* (*)(uintptr_t, uintptr_t)>(b, kRefSkeletonAssign)(mesh + kMeshRefSkeleton, source + kMeshRefSkeleton);
    Fn<void (*)(uintptr_t)>(b, kCalculateInvRefMatrices)(mesh);
    At<uintptr_t>(mesh, kMeshRenderData) = renderData;

    b.failedAt = 10;  // to the renderer
    Fn<void (*)(uintptr_t)>(b, kMeshInitResources)(mesh);
    b.failedAt = 0;
    return true;
}

// The native part, with the game's exceptions caught: a fault there is reported, not a crash (what was built stays).
bool BuildGuarded(Build& b, DWORD* code) {
    __try {
        return BuildSkin(b);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *code = GetExceptionCode();
        return false;
    }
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
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    std::string why;
    if (!CheckBuild(base, &why)) return log("skin: " + why);
    if (!model_.spawnObject.object || !model_.skeletalMeshClass) return log("skin: the game has no GameplayStatics.SpawnObject");
    const uintptr_t body = objects.pawn ? unreal.Member(objects.pawn, "Mesh") : 0;
    const uintptr_t source = body ? unreal.Member(body, "SkeletalMesh") : 0;
    RawArray infos{};
    if (!source || !unreal.Read(source + kMeshRefSkeleton + kRawBoneInfo, &infos, sizeof(infos)) || infos.num <= 0 || infos.num > 1000)
        return log("skin: the character has no body mesh");

    // the model's joints to the bones of the game's skeleton, by name (capitals aside); a joint the game lacks hangs on the
    // nearest of its parents the game has, or on the root
    std::vector<std::string> names;
    for (int32_t i = 0; i < infos.num; i++) {
        std::string name = unreal.NameAt(reinterpret_cast<uintptr_t>(infos.data) + i * kBoneInfoSize);
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        names.push_back(name);
    }
    std::vector<uint16_t> boneMap;
    std::vector<uint8_t> local(model.skeleton.size(), 0);  // joint -> place in the bone map
    std::string unknown;
    for (size_t j = 0; j < model.skeleton.size(); j++) {
        int game = -1;
        for (int at = static_cast<int>(j), guard = 0; at >= 0 && game < 0 && guard < 2000; guard++) {
            std::string name = model.skeleton[at].name;
            for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const auto found = std::find(names.begin(), names.end(), name);
            if (found != names.end()) game = static_cast<int>(found - names.begin());
            else at = model.skeleton[at].parent;
        }
        if (game < 0) {
            game = 0;
            unknown += " " + model.skeleton[j].name;
        }
        auto inMap = std::find(boneMap.begin(), boneMap.end(), static_cast<uint16_t>(game));
        if (inMap == boneMap.end()) {
            if (boneMap.size() >= 255) return log("skin: the model uses more than 255 bones");
            boneMap.push_back(static_cast<uint16_t>(game));
            inMap = boneMap.end() - 1;
        }
        local[j] = static_cast<uint8_t>(inMap - boneMap.begin());
    }
    if (!unknown.empty()) log("skin: joints the game's skeleton lacks (on a parent or the root):" + unknown.substr(0, 400));

    const size_t vertices = model.positions.size() / 3;
    std::vector<V3> positions(vertices);
    std::vector<uint8_t> tangents(vertices * 8);
    std::vector<SkinWeight> weights(vertices);
    for (size_t v = 0; v < vertices; v++) {
        positions[v] = {model.positions[v * 3], model.positions[v * 3 + 1], model.positions[v * 3 + 2]};
        const V3 n{model.normals[v * 3], model.normals[v * 3 + 1], model.normals[v * 3 + 2]};
        // a tangent across the normal: along the ground where it can be, else along X
        V3 t = std::fabs(n.z) < 0.9f ? V3{-n.y, n.x, 0} : V3{0, -n.z, n.y};
        const float length = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
        t = {t.x / length, t.y / length, t.z / length};
        const int8_t packed[8] = {Pack(t.x), Pack(t.y), Pack(t.z), 127, Pack(n.x), Pack(n.y), Pack(n.z), 127};
        std::memcpy(&tangents[v * 8], packed, 8);
        for (int k = 0; k < 4; k++) {
            weights[v].bones[k] = local[model.joints[v * 4 + k]];
            weights[v].weights[k] = model.weights[v * 4 + k];
        }
    }

    // an empty skeletal mesh of the engine, kept by the world until something holds it
    Call spawn(model_.spawnObject);
    spawn.Set("ObjectClass", model_.skeletalMeshClass).Set("Outer", objects.world);
    const uintptr_t mesh = unreal.Invoke(gameplayStatics_, spawn) ? spawn.Get<uintptr_t>("ReturnValue") : 0;
    if (!spawn.Valid()) {
        std::string params;
        for (const auto& [n, p] : model_.spawnObject.params) params += " " + n + ":" + p.type;
        return log("skin: SpawnObject takes" + params);
    }
    if (!mesh) return log("skin: SpawnObject made no mesh");

    Build b{};
    b.base = base;
    b.mesh = mesh;
    b.source = source;
    b.positions = positions.data();
    b.tangents = tangents.data();
    b.uv = model.uv.data();
    b.weights = weights.data();
    b.indices = model.indices.data();
    b.vertices = static_cast<uint32_t>(vertices);
    b.indexCount = static_cast<uint32_t>(model.indices.size());
    b.boneMap = boneMap.data();
    b.boneMapCount = static_cast<int32_t>(boneMap.size());
    b.boneCount = infos.num;
    DWORD code = 0;
    const bool built = BuildGuarded(b, &code);
    log("skin: native build " + std::string(built ? "done" : "failed") + " at step " + std::to_string(b.failedAt) +
        (code ? " exception " + std::to_string(code) : std::string()) + "; " + std::to_string(boneMap.size()) + " bone(s)");
    if (!built) return;

    // shown by a mesh actor that goes with the body and takes its pose
    MoveState state{};
    uintptr_t component = 0;
    const uintptr_t actor = SpawnMesh(unreal, objects.world, mesh, state, &component, log);
    if (!actor) return;
    model_.spawned.push_back(unreal.Reference(actor));
    if (!component) return;
    Follow(unreal, actor, component, body, "skin", log);
    log("skin: " + std::to_string(vertices) + " vertices on the character, mesh " + unreal.ObjectName(mesh));
    PutTexture(unreal, objects, component, material, slot, log, model.picture.empty() ? nullptr : &model.picture);
}

}  // namespace mdmp::game
#endif
