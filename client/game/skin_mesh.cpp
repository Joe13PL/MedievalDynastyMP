// A skeletal mesh of the engine made at run time (see skin_mesh.h).
#include "skin_mesh.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <mutex>

#include "glb.h"

namespace mdmp::game::skin {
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
constexpr size_t kIndexLengthPairSize = 8;
constexpr size_t kMaxBones = 1000;

struct SkinWeight {  // FSkinWeightInfo: bones of the section's bone map, and weights that add up to 255
    uint16_t bones[12];
    uint8_t weights[12];
};
static_assert(sizeof(SkinWeight) == 0x24);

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

uintptr_t Base() { return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)); }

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

// What the native part needs, all of it made beforehand, so that the part itself holds nothing to unwind.
struct Build {
    uintptr_t base;
    uintptr_t mesh, source;
    const Prepared* p;
    uint32_t vertices, indexCount;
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
    const Prepared& p = *b.p;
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
    const int32_t mapped = static_cast<int32_t>(p.boneMap.size());
    if (!EngineArray(b, section + kSecBoneMap, sizeof(uint16_t), mapped)) return false;
    std::memcpy(At<RawArray>(section, kSecBoneMap).data, p.boneMap.data(), sizeof(uint16_t) * p.boneMap.size());
    At<uint32_t>(section, kSecVertices) = b.vertices;
    At<int32_t>(section, kSecMaxInfluences) = 4;
    At<bool>(section, kSecDisabled) = false;
    // the duplicated vertices of recomputed tangents: the engine makes GPU buffers of them, and an empty one is refused
    Fn<void (*)(uintptr_t, uint32_t)>(b, kResizeDupVert)(section + kSecDupVert, 1);
    Fn<void (*)(uintptr_t, uint32_t)>(b, kResizeDupIndex)(section + kSecDupIndex, b.vertices);
    auto data = Fn<uint8_t* (*)(uintptr_t)>(b, kGetDataPointer);
    if (uint8_t* d = data(section + kSecDupVert)) std::memset(d, 0, sizeof(uint32_t));
    if (uint8_t* d = data(section + kSecDupIndex)) std::memset(d, 0, kIndexLengthPairSize * b.vertices);
    At<RawArray>(lod, kLodSections) = {reinterpret_cast<void*>(section), 1, 1};

    b.failedAt = 3;  // positions (copied by the engine)
    RawArray positions{const_cast<float*>(p.positions.data()), static_cast<int32_t>(b.vertices), static_cast<int32_t>(b.vertices)};
    Fn<void (*)(uintptr_t, const RawArray*, bool)>(b, kPositionInit)(lod + kLodPositions, &positions, true);

    b.failedAt = 4;  // tangents and texture places: full precision texture places, if the game keeps them so
    const uintptr_t staticBuffer = lod + kLodStatic;
    At<bool>(staticBuffer, kSmFullPrecisionUVs) = true;
    Fn<void (*)(uintptr_t, uint32_t, uint32_t, bool)>(b, kStaticInit)(staticBuffer, b.vertices, 1, true);
    const uint32_t tangentsStride = At<uint32_t>(staticBuffer, kSmTangentsStride);
    const uint32_t texcoordStride = At<uint32_t>(staticBuffer, kSmTexcoordStride);
    uint8_t* tangents = At<uint8_t*>(staticBuffer, kSmTangentsPtr);
    uint8_t* texcoords = At<uint8_t*>(staticBuffer, kSmTexcoordPtr);
    if (!tangents || !texcoords || tangentsStride != 8 || (texcoordStride != 8 && texcoordStride != 4)) return false;
    for (uint32_t v = 0; v < b.vertices; v++) {
        std::memcpy(tangents + v * 8, p.tangents.data() + v * 8, 8);
        if (texcoordStride == 8) {
            std::memcpy(texcoords + v * 8, p.uv.data() + v * 2, 8);
        } else {
            const uint16_t half[2] = {Half(p.uv[v * 2]), Half(p.uv[v * 2 + 1])};
            std::memcpy(texcoords + v * 4, half, 4);
        }
    }

    b.failedAt = 5;  // skin weights: four bones a vertex at most, 8-bit bone numbers (copied by the engine)
    Fn<void (*)(uintptr_t, uint32_t)>(b, kSetMaxBoneInfluences)(lod + kLodSkin, 4);
    RawArray weights{const_cast<uint8_t*>(p.weights.data()), static_cast<int32_t>(b.vertices), static_cast<int32_t>(b.vertices)};
    Fn<void* (*)(uintptr_t, const RawArray*)>(b, kSkinAssign)(lod + kLodSkin, &weights);

    b.failedAt = 6;  // indices (copied by the engine)
    RawArray indices{const_cast<uint32_t*>(p.indices.data()), static_cast<int32_t>(b.indexCount), static_cast<int32_t>(b.indexCount)};
    Fn<void (*)(uintptr_t, uint8_t, const RawArray*)>(b, kRebuildIndex)(lod + kLodIndices, b.vertices > 0xFFFF ? 4 : 2, &indices);

    b.failedAt = 7;  // the bones the level of detail moves: all of the skeleton, in order
    if (!EngineArray(b, lod + kLodActiveBones, sizeof(uint16_t), p.boneCount) ||
        !EngineArray(b, lod + kLodRequiredBones, sizeof(uint16_t), p.boneCount))
        return false;
    for (int32_t i = 0; i < p.boneCount; i++) {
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

// The native part, with the game's exceptions caught: a fault there is reported, not a crash.
bool BuildGuarded(Build& b, DWORD* code) {
    __try {
        return BuildSkin(b);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *code = GetExceptionCode();
        return false;
    }
}

std::string Lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

}  // namespace

bool Supported(std::string* why) {
    static std::once_flag once;
    static bool supported = false;
    static std::string reason;
    std::call_once(once, [] { supported = CheckBuild(Base(), &reason); });
    if (!supported && why) *why = reason;
    return supported;
}

bool Prepare(Unreal& unreal, uintptr_t body, const SkinnedModel& model, Prepared* out, std::string* why) {
    const size_t vertices = model.positions.size() / 3;
    if (vertices == 0 || model.indices.empty() || model.indices.size() % 3 || model.normals.size() != vertices * 3 ||
        model.uv.size() != vertices * 2 || model.joints.size() != vertices * 4 || model.weights.size() != vertices * 4 ||
        vertices > kMaxGlbVertices || model.indices.size() > kMaxGlbIndices)
        return *why = "the model is empty or not whole", false;
    for (const uint32_t index : model.indices)
        if (index >= vertices) return *why = "the model's triangles point past its vertices", false;
    RawArray infos{};
    if (!body || !unreal.Read(body + kMeshRefSkeleton + kRawBoneInfo, &infos, sizeof(infos)) || infos.num <= 0 ||
        static_cast<size_t>(infos.num) > kMaxBones)
        return *why = "the body's skeleton cannot be read", false;
    std::vector<std::string> names;
    for (int32_t i = 0; i < infos.num; i++) names.push_back(Lower(unreal.NameAt(reinterpret_cast<uintptr_t>(infos.data) + i * kBoneInfoSize)));

    Prepared& p = *out;
    p = Prepared{};
    p.boneCount = infos.num;
    std::vector<uint8_t> local(model.skeleton.size(), 0);  // joint -> place in the bone map
    for (size_t j = 0; j < model.skeleton.size(); j++) {
        int game = -1;
        for (int at = static_cast<int>(j), guard = 0; at >= 0 && at < static_cast<int>(model.skeleton.size()) && game < 0 &&
                                                       guard < static_cast<int>(kMaxGlbJoints) + 1;
             guard++) {
            const auto found = std::find(names.begin(), names.end(), Lower(model.skeleton[at].name));
            if (found != names.end()) game = static_cast<int>(found - names.begin());
            else at = model.skeleton[at].parent;
        }
        if (game < 0) {
            game = 0;
            if (p.unknown.size() < 400) p.unknown += " " + model.skeleton[j].name;
        }
        auto inMap = std::find(p.boneMap.begin(), p.boneMap.end(), static_cast<uint16_t>(game));
        if (inMap == p.boneMap.end()) {
            if (p.boneMap.size() >= 255) return *why = "the model moves with more than 255 bones", false;
            p.boneMap.push_back(static_cast<uint16_t>(game));
            inMap = p.boneMap.end() - 1;
        }
        local[j] = static_cast<uint8_t>(inMap - p.boneMap.begin());
    }
    if (p.boneMap.empty()) p.boneMap.push_back(0);

    p.positions = model.positions;
    p.uv = model.uv;
    p.indices = model.indices;
    p.tangents.resize(vertices * 8);
    p.weights.resize(vertices * sizeof(SkinWeight));
    for (size_t v = 0; v < vertices; v++) {
        const float n[3] = {model.normals[v * 3], model.normals[v * 3 + 1], model.normals[v * 3 + 2]};
        // a tangent across the normal: along the ground where it can be, else along X
        float t[3] = {-n[1], n[0], 0};
        if (std::fabs(n[2]) >= 0.9f) t[0] = 0, t[1] = -n[2], t[2] = n[1];
        const float length = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
        if (length > 1e-6f)
            for (float& c : t) c /= length;
        const int8_t packed[8] = {Pack(t[0]), Pack(t[1]), Pack(t[2]), 127, Pack(n[0]), Pack(n[1]), Pack(n[2]), 127};
        std::memcpy(&p.tangents[v * 8], packed, 8);
        SkinWeight w{};
        for (int k = 0; k < 4; k++) {
            const uint16_t joint = model.joints[v * 4 + k];
            w.bones[k] = joint < local.size() ? local[joint] : 0;
            w.weights[k] = model.weights[v * 4 + k];
        }
        std::memcpy(&p.weights[v * sizeof(SkinWeight)], &w, sizeof(w));
    }
    return true;
}

bool Fill(uintptr_t mesh, uintptr_t body, const Prepared& prepared, std::string* why) {
    if (!Supported(why)) return false;
    if (!mesh || !body) return *why = "no mesh", false;
    Build b{};
    b.base = Base();
    b.mesh = mesh;
    b.source = body;
    b.p = &prepared;
    b.vertices = static_cast<uint32_t>(prepared.positions.size() / 3);
    b.indexCount = static_cast<uint32_t>(prepared.indices.size());
    DWORD code = 0;
    if (BuildGuarded(b, &code)) return true;
    *why = "the engine's build failed at step " + std::to_string(b.failedAt) + (code ? ", exception " + std::to_string(code) : std::string());
    return false;
}

}  // namespace mdmp::game::skin
