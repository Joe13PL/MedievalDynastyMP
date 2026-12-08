// A reader of the clothes and armour a server sends: glTF 2.0 binary files (.glb) made in Blender on the template of the
// character's skeleton (tools/skeleton_template.py). Nothing of the game in here: the tests use it too.
//
// The file comes from a server, so nothing in it is trusted: every index, count, offset and size is checked, and anything
// this reader does not understand is refused as a whole, never guessed at. What it reads: the meshes of the nodes that
// have a skin (triangles; positions, normals, the first set of texture places, four joints and weights a vertex), the
// names of the skin's joints and their parents, and the picture of the first material's base colour (PNG or JPEG, inside
// the file, up to kMaxGlbPicture pixels on a side). Everything else (animations, cameras, morph targets, other pictures)
// is left out.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mdmp::game {

constexpr size_t kMaxGlbBytes = 16u << 20;  // as a file a server may send (shared/assets.h)
constexpr uint32_t kMaxGlbVertices = 200000;
constexpr uint32_t kMaxGlbIndices = 1200000;
constexpr uint32_t kMaxGlbJoints = 1024;
constexpr uint32_t kMaxGlbPicture = 4096;  // pixels on a side

struct GlbJoint {
    std::string name;
    int32_t parent = -1;  // another joint of the list; -1 = none of them
};

// In the engine's space: centimetres, Z up, left-handed (a point (x, y, z) of glTF is (x, z, y) * 100).
struct SkinnedModel {
    std::vector<float> positions;  // x, y, z per vertex
    std::vector<float> normals;    // x, y, z per vertex, of length 1 (made from the triangles when the file has none)
    std::vector<float> uv;         // u, v per vertex (0, 0 when the file has none)
    std::vector<uint16_t> joints;  // four per vertex, numbers of `skeleton`
    std::vector<uint8_t> weights;  // four per vertex, adding up to 255
    std::vector<uint32_t> indices;  // three per triangle, in the order the engine draws the front
    std::vector<GlbJoint> skeleton;
    std::vector<uint8_t> picture;  // the base colour's PNG or JPEG; empty = none
};

// The width and height a PNG or JPEG picture says it has; false when it says none (or is neither).
bool PictureSize(std::string_view picture, uint32_t* width, uint32_t* height);

// False, with `why`, for a file that is not one of these or has anything wrong in it.
bool ReadGlb(std::string_view bytes, SkinnedModel* out, std::string* why);

// The same for a model that stands still (a piece of a map's terrain, a rock, a house): its meshes have no skin, and
// `joints`, `weights` and `skeleton` stay empty. Node transforms are not read: the points are where the file has them.
bool ReadStaticGlb(std::string_view bytes, SkinnedModel* out, std::string* why);

}  // namespace mdmp::game
