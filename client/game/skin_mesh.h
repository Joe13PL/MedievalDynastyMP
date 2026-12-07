// A skeletal mesh of the engine made at run time from a model a server sent (client/game/glb.h), without the game's
// packages and without the editor: the clothes and armour of a server's own, made in Blender, that move with a character.
// As glTFRuntime does it: an empty USkeletalMesh (GameplayStatics.SpawnObject, by the caller), the skeleton of a body
// copied onto it, and render data built by hand: vertex buffers, skin weights, indices, one section; then
// USkeletalMesh::InitResources. A component shows it and takes the body's pose (SetMasterPoseComponent).
//
// Nothing of this is reachable through the engine's reflection, so it calls the engine's own native functions at the
// addresses the game's own symbol file (Medieval_Dynasty-Win64-Shipping.pdb, which comes with the game) gives for exactly
// this build of the game; the layouts of the structs are from that file too (docs/plan-v2.md, "Ubrania i zbroje z
// Blendera"). Before anything is called the running game is checked to be that build (the identity of the symbol file
// written into the exe), and every address to be the start of a function. Another build: nothing is called, and the
// clothes are not shown.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "unreal.h"

namespace mdmp::game {

struct SkinnedModel;  // client/game/glb.h

namespace skin {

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

struct RawArray {  // TArray as the engine lays it out
    void* data;
    int32_t num, max;
};

// What the native part builds from, made beforehand from a model and the body's skeleton.
struct Prepared {
    std::vector<float> positions;  // x, y, z per vertex
    std::vector<uint8_t> tangents;  // per vertex: TangentX, TangentZ as FPackedNormal (8 bytes)
    std::vector<float> uv;          // u, v per vertex
    std::vector<uint8_t> weights;   // per vertex an FSkinWeightInfo (0x24 bytes)
    std::vector<uint32_t> indices;
    std::vector<uint16_t> boneMap;  // the bones of the body's skeleton the weights' numbers stand for (up to 255)
    int32_t boneCount = 0;          // of the body's skeleton
    std::string unknown;            // joints of the model the skeleton lacks (put on a parent of theirs, or the root)
};

// Whether the running game is the build the addresses are for (asked of the exe once). False, with why, for another.
bool Supported(std::string* why);

// The model's joints on the bones of the skeleton of `body` (a USkeletalMesh), by name with capitals aside; a joint the
// skeleton lacks goes on the nearest of its parents that it has, or on the root. Nothing of the game is called.
bool Prepare(Unreal& unreal, uintptr_t body, const SkinnedModel& model, Prepared* out, std::string* why);

// Makes `mesh` (an empty USkeletalMesh just spawned) the model, on the skeleton, first material and bounds of `body`, and
// hands it to the renderer. Only when Supported. A fault inside the engine is caught and reported (what was made of the
// mesh stays: it is not to be used then).
bool Fill(uintptr_t mesh, uintptr_t body, const Prepared& prepared, std::string* why);

}  // namespace skin
}  // namespace mdmp::game
