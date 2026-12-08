#include "glb.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../ui/json.h"

namespace mdmp::game {
namespace {

using ui::Json;

constexpr uint32_t kMagic = 0x46546C67, kChunkJson = 0x4E4F534A, kChunkBin = 0x004E4942;

uint32_t Word(std::string_view bytes, size_t at) {
    uint32_t v;
    std::memcpy(&v, bytes.data() + at, 4);
    return v;
}

// A whole number of a JSON value, in [low, high]; false when it is not one.
bool Whole(const Json* value, int64_t low, int64_t high, int64_t* out) {
    if (!value) return false;
    int64_t n;
    if (value->type == Json::Type::Integer) {
        n = value->integer;
    } else if (value->type == Json::Type::Number && std::isfinite(value->number) && std::floor(value->number) == value->number &&
               std::fabs(value->number) < 9e15) {
        n = static_cast<int64_t>(value->number);
    } else {
        return false;
    }
    if (n < low || n > high) return false;
    *out = n;
    return true;
}

const Json* Item(const Json& root, const char* list, int64_t index) {
    const Json* items = root.Find(list);
    if (!items || items->type != Json::Type::Array || index < 0 || static_cast<size_t>(index) >= items->items.size()) return nullptr;
    const Json* item = &items->items[static_cast<size_t>(index)];
    return item->type == Json::Type::Object ? item : nullptr;
}

size_t Count(const Json& root, const char* list) {
    const Json* items = root.Find(list);
    return items && items->type == Json::Type::Array ? items->items.size() : 0;
}

struct Reader {
    const Json& root;
    std::string_view bin;
    std::string* why;

    bool Fail(const std::string& text) {
        *why = text;
        return false;
    }

    // The bytes of a buffer view: only the file's own binary chunk (buffer 0, without uri).
    bool View(int64_t index, std::string_view* out, uint32_t* stride) {
        const Json* view = Item(root, "bufferViews", index);
        if (!view) return Fail("no buffer view " + std::to_string(index));
        int64_t buffer = 0, offset = 0, length = 0, step = 0;
        if (!Whole(view->Find("buffer"), 0, 0, &buffer)) return Fail("a buffer view is not in the file's own buffer");
        const Json* first = Item(root, "buffers", 0);
        int64_t declared = 0;
        if (!first || first->Find("uri") || !Whole(first->Find("byteLength"), 0, static_cast<int64_t>(bin.size()), &declared))
            return Fail("the buffer is not the file's own");
        if (view->Find("byteOffset") && !Whole(view->Find("byteOffset"), 0, declared, &offset)) return Fail("a buffer view's offset is wrong");
        if (!Whole(view->Find("byteLength"), 1, declared - offset, &length)) return Fail("a buffer view's length is wrong");
        if (view->Find("byteStride") && (!Whole(view->Find("byteStride"), 4, 252, &step) || step % 4))
            return Fail("a buffer view's stride is wrong");
        *out = bin.substr(static_cast<size_t>(offset), static_cast<size_t>(length));
        *stride = static_cast<uint32_t>(step);
        return true;
    }

    // An accessor's values as numbers (normalized integers as 0..1 or -1..1, others as they are), `components` per item.
    bool Values(int64_t index, const char* type, int components, bool integer, uint32_t limit, std::vector<double>* out,
                uint32_t* count) {
        const Json* accessor = Item(root, "accessors", index);
        if (!accessor) return Fail("no accessor " + std::to_string(index));
        if (accessor->Find("sparse")) return Fail("sparse accessors are not read");
        const Json* kind = accessor->Find("type");
        if (!kind || kind->type != Json::Type::String || kind->text != type) return Fail(std::string("an accessor is not ") + type);
        int64_t component = 0, items = 0, offset = 0, view = 0;
        if (!Whole(accessor->Find("componentType"), 5120, 5126, &component) || component == 5124)
            return Fail("an accessor's component type is wrong");
        if (!Whole(accessor->Find("count"), 1, limit, &items)) return Fail("an accessor has too many or no items");
        if (accessor->Find("byteOffset") && !Whole(accessor->Find("byteOffset"), 0, INT32_MAX, &offset))
            return Fail("an accessor's offset is wrong");
        if (!Whole(accessor->Find("bufferView"), 0, INT32_MAX, &view)) return Fail("an accessor without data");
        const bool normalized = accessor->Find("normalized") && accessor->Find("normalized")->type == Json::Type::Bool &&
                                accessor->Find("normalized")->boolean;
        // whole numbers (joints, indices) unsigned only; the others as floats or normalized integers
        if (integer ? (component == 5126 || component == 5120 || component == 5122 || normalized) : (component != 5126 && !normalized))
            return Fail("an accessor's numbers are of the wrong kind");
        const size_t size = component == 5126 || component == 5125 ? 4 : component >= 5122 ? 2 : 1;
        if (offset % static_cast<int64_t>(size)) return Fail("an accessor is not aligned");
        std::string_view data;
        uint32_t stride = 0;
        if (!View(view, &data, &stride)) return false;
        const size_t element = size * static_cast<size_t>(components);
        const size_t step = stride ? stride : element;
        if (step < element) return Fail("an accessor's items overlap");
        const size_t end = static_cast<size_t>(offset) + step * static_cast<size_t>(items - 1) + element;
        if (end > data.size()) return Fail("an accessor reaches past its buffer view");
        out->resize(static_cast<size_t>(items) * static_cast<size_t>(components));
        for (size_t i = 0; i < static_cast<size_t>(items); i++)
            for (int c = 0; c < components; c++) {
                const char* at = data.data() + static_cast<size_t>(offset) + i * step + static_cast<size_t>(c) * size;
                double v = 0;
                switch (component) {
                    case 5120: v = normalized ? std::max(static_cast<int8_t>(*at) / 127.0, -1.0) : static_cast<int8_t>(*at); break;
                    case 5121: v = normalized ? static_cast<uint8_t>(*at) / 255.0 : static_cast<uint8_t>(*at); break;
                    case 5122: {
                        int16_t n;
                        std::memcpy(&n, at, 2);
                        v = normalized ? std::max(n / 32767.0, -1.0) : n;
                        break;
                    }
                    case 5123: {
                        uint16_t n;
                        std::memcpy(&n, at, 2);
                        v = normalized ? n / 65535.0 : n;
                        break;
                    }
                    case 5125: {
                        uint32_t n;
                        std::memcpy(&n, at, 4);
                        if (normalized) return Fail("an accessor's numbers are of the wrong kind");
                        v = n;
                        break;
                    }
                    default: {
                        float f;
                        std::memcpy(&f, at, 4);
                        if (!std::isfinite(f) || std::fabs(f) > 1e6f) return Fail("an accessor has a number out of range");
                        v = f;
                    }
                }
                (*out)[i * static_cast<size_t>(components) + static_cast<size_t>(c)] = v;
            }
        *count = static_cast<uint32_t>(items);
        return true;
    }
};

uint32_t Big16(std::string_view d, size_t at) {
    return (static_cast<uint32_t>(static_cast<uint8_t>(d[at])) << 8) | static_cast<uint8_t>(d[at + 1]);
}

}  // namespace

bool PictureSize(std::string_view d, uint32_t* width, uint32_t* height) {
    if (d.size() >= 24 && std::memcmp(d.data(), "\x89PNG\r\n\x1a\n", 8) == 0) {
        if (std::memcmp(d.data() + 12, "IHDR", 4) != 0) return false;
        *width = (Big16(d, 16) << 16) | Big16(d, 18);
        *height = (Big16(d, 20) << 16) | Big16(d, 22);
        return true;
    }
    if (d.size() < 4 || std::memcmp(d.data(), "\xFF\xD8", 2) != 0) return false;
    for (size_t at = 2; at + 4 <= d.size();) {  // the segments, up to the first frame header
        if (static_cast<uint8_t>(d[at]) != 0xFF) return false;
        const uint8_t marker = static_cast<uint8_t>(d[at + 1]);
        if (marker == 0xFF) {  // fill
            at++;
            continue;
        }
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {  // without a length
            at += 2;
            continue;
        }
        if (marker == 0xD9 || marker == 0xDA) return false;  // the end, or the picture's data, before any frame header
        const uint32_t length = Big16(d, at + 2);
        if (length < 2) return false;
        const bool frame = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
        if (frame) {
            if (length < 7 || at + 9 > d.size()) return false;
            *height = Big16(d, at + 5);
            *width = Big16(d, at + 7);
            return true;
        }
        at += 2 + length;
    }
    return false;
}

namespace {

// The picture of the first material's base colour, when it is inside the file, and of a size the engine is given
// (kMaxGlbPicture on a side at most); another one is left out.
void Picture(Reader& reader, int64_t material, std::vector<uint8_t>* out) {
    const Json* m = Item(reader.root, "materials", material);
    const Json* pbr = m ? m->Find("pbrMetallicRoughness") : nullptr;
    const Json* base = pbr && pbr->type == Json::Type::Object ? pbr->Find("baseColorTexture") : nullptr;
    int64_t texture = 0, image = 0, view = 0;
    if (!base || base->type != Json::Type::Object || !Whole(base->Find("index"), 0, INT32_MAX, &texture)) return;
    const Json* t = Item(reader.root, "textures", texture);
    if (!t || !Whole(t->Find("source"), 0, INT32_MAX, &image)) return;
    const Json* i = Item(reader.root, "images", image);
    if (!i || i->Find("uri") || !Whole(i->Find("bufferView"), 0, INT32_MAX, &view)) return;
    std::string_view data;
    uint32_t stride = 0;
    std::string ignored;
    Reader quiet{reader.root, reader.bin, &ignored};
    if (!quiet.View(view, &data, &stride) || stride) return;
    const bool png = data.size() > 8 && std::memcmp(data.data(), "\x89PNG\r\n\x1a\n", 8) == 0;
    const bool jpeg = data.size() > 3 && std::memcmp(data.data(), "\xFF\xD8\xFF", 3) == 0;
    uint32_t width = 0, height = 0;
    if ((png || jpeg) && PictureSize(data, &width, &height) && width >= 1 && height >= 1 && width <= kMaxGlbPicture &&
        height <= kMaxGlbPicture)
        out->assign(data.begin(), data.end());
}

}  // namespace

namespace {

bool Read(std::string_view bytes, bool skinned, SkinnedModel* out, std::string* why) {
    *out = SkinnedModel{};
    auto fail = [&](const std::string& text) {
        *why = text;
        *out = SkinnedModel{};
        return false;
    };
    if (bytes.size() > kMaxGlbBytes) return fail("the file is too big");
    if (bytes.size() < 20 || Word(bytes, 0) != kMagic || Word(bytes, 4) != 2) return fail("not a glTF 2.0 binary file");
    if (Word(bytes, 8) != bytes.size()) return fail("the file's length is not what it says");
    const uint32_t jsonLength = Word(bytes, 12);
    if (Word(bytes, 16) != kChunkJson || jsonLength > bytes.size() - 20) return fail("the file does not start with its JSON");
    std::string_view bin;
    const size_t next = 20 + static_cast<size_t>(jsonLength);
    if (next + 8 <= bytes.size()) {
        const uint32_t binLength = Word(bytes, next);
        if (Word(bytes, next + 4) != kChunkBin || binLength > bytes.size() - next - 8) return fail("the binary chunk is wrong");
        bin = bytes.substr(next + 8, binLength);
    }
    Json root;
    std::string problem;
    if (!ui::ParseJson(bytes.substr(20, jsonLength), &root, &problem) || root.type != Json::Type::Object)
        return fail("the file's JSON is wrong: " + problem);
    if (root.Find("extensionsRequired")) return fail("the file needs extensions (such as compression) that are not read");
    Reader reader{root, bin, why};

    // the nodes' parents, for the joints' hierarchy
    const size_t nodes = Count(root, "nodes");
    if (nodes == 0 || nodes > 10000) return fail("the file has no nodes or too many");
    std::vector<int64_t> parentOf(nodes, -1);
    for (size_t n = 0; n < nodes; n++) {
        const Json* node = Item(root, "nodes", static_cast<int64_t>(n));
        if (!node) return fail("a node is not an object");
        const Json* children = node->Find("children");
        if (!children) continue;
        if (children->type != Json::Type::Array) return fail("a node's children are wrong");
        for (const Json& child : children->items) {
            int64_t c = 0;
            if (!Whole(&child, 0, static_cast<int64_t>(nodes) - 1, &c) || static_cast<size_t>(c) == n || parentOf[c] != -1)
                return fail("a node's children are wrong");
            parentOf[c] = static_cast<int64_t>(n);
        }
    }

    int64_t skinIndex = -1;
    std::vector<int64_t> jointNodes;
    int64_t firstMaterial = -1;
    for (size_t n = 0; n < nodes; n++) {
        const Json* node = Item(root, "nodes", static_cast<int64_t>(n));
        int64_t meshIndex = 0, skin = 0;
        if (!node->Find("mesh")) continue;
        if (!Whole(node->Find("mesh"), 0, INT32_MAX, &meshIndex)) return fail("a node's mesh is wrong");
        if (!skinned) {
            if (node->Find("skin")) return fail("a static model has a skin");
        } else if (!node->Find("skin")) {
            return fail("a mesh is not skinned to the template's skeleton");
        }
        if (skinned && (!Whole(node->Find("skin"), 0, INT32_MAX, &skin) || (skinIndex >= 0 && skin != skinIndex)))
            return fail("the meshes are not skinned to one skeleton");
        if (skinned && skinIndex < 0) {
            skinIndex = skin;
            const Json* s = Item(root, "skins", skin);
            const Json* joints = s ? s->Find("joints") : nullptr;
            if (!joints || joints->type != Json::Type::Array || joints->items.empty() || joints->items.size() > kMaxGlbJoints)
                return fail("the skin's joints are wrong");
            for (const Json& j : joints->items) {
                int64_t at = 0;
                if (!Whole(&j, 0, static_cast<int64_t>(nodes) - 1, &at)) return fail("the skin's joints are wrong");
                jointNodes.push_back(at);
            }
        }
        const Json* mesh = Item(root, "meshes", meshIndex);
        const Json* primitives = mesh ? mesh->Find("primitives") : nullptr;
        if (!primitives || primitives->type != Json::Type::Array || primitives->items.empty()) return fail("a mesh has no primitives");
        for (const Json& primitive : primitives->items) {
            if (primitive.type != Json::Type::Object) return fail("a primitive is wrong");
            int64_t mode = 4, material = -1;
            if (primitive.Find("mode") && !Whole(primitive.Find("mode"), 0, 6, &mode)) return fail("a primitive's mode is wrong");
            if (mode != 4) return fail("only triangles are read");
            if (primitive.Find("targets")) return fail("morph targets are not read");
            if (primitive.Find("material") && Whole(primitive.Find("material"), 0, INT32_MAX, &material) && firstMaterial < 0)
                firstMaterial = material;
            const Json* attributes = primitive.Find("attributes");
            if (!attributes || attributes->type != Json::Type::Object) return fail("a primitive has no attributes");
            int64_t position = 0, normal = -1, uv = -1, joints = 0, weights = 0;
            if (!Whole(attributes->Find("POSITION"), 0, INT32_MAX, &position)) return fail("a primitive has no positions");
            if (skinned && (!Whole(attributes->Find("JOINTS_0"), 0, INT32_MAX, &joints) ||
                            !Whole(attributes->Find("WEIGHTS_0"), 0, INT32_MAX, &weights)))
                return fail("a primitive has no weights");
            if (attributes->Find("NORMAL") && !Whole(attributes->Find("NORMAL"), 0, INT32_MAX, &normal)) return fail("a primitive's normals are wrong");
            if (attributes->Find("TEXCOORD_0") && !Whole(attributes->Find("TEXCOORD_0"), 0, INT32_MAX, &uv))
                return fail("a primitive's texture places are wrong");

            const uint32_t base = static_cast<uint32_t>(out->positions.size() / 3);
            const uint32_t room = kMaxGlbVertices - base;
            if (room == 0) return fail("the model has too many vertices");
            std::vector<double> values;
            uint32_t count = 0, other = 0;
            if (!reader.Values(position, "VEC3", 3, false, room, &values, &count)) return fail(*why);
            for (uint32_t v = 0; v < count; v++) {
                out->positions.push_back(static_cast<float>(values[v * 3] * 100));
                out->positions.push_back(static_cast<float>(values[v * 3 + 2] * 100));
                out->positions.push_back(static_cast<float>(values[v * 3 + 1] * 100));
            }
            if (normal >= 0) {
                if (!reader.Values(normal, "VEC3", 3, false, room, &values, &other)) return fail(*why);
                if (other != count) return fail("a primitive's normals do not match its positions");
                for (uint32_t v = 0; v < count; v++) {
                    out->normals.push_back(static_cast<float>(values[v * 3]));
                    out->normals.push_back(static_cast<float>(values[v * 3 + 2]));
                    out->normals.push_back(static_cast<float>(values[v * 3 + 1]));
                }
            } else {
                out->normals.resize(out->positions.size(), 0.0f);  // made below from the triangles
            }
            if (uv >= 0) {
                if (!reader.Values(uv, "VEC2", 2, false, room, &values, &other)) return fail(*why);
                if (other != count) return fail("a primitive's texture places do not match its positions");
                for (double value : values) out->uv.push_back(static_cast<float>(value));
            } else {
                out->uv.resize(static_cast<size_t>(base + count) * 2, 0.0f);
            }
            std::vector<double> numbers;
            if (skinned) {
                if (!reader.Values(joints, "VEC4", 4, true, room, &numbers, &other)) return fail(*why);
                if (other != count) return fail("a primitive's joints do not match its positions");
                if (!reader.Values(weights, "VEC4", 4, false, room, &values, &other)) return fail(*why);
                if (other != count) return fail("a primitive's weights do not match its positions");
                for (uint32_t v = 0; v < count; v++) {
                    double w[4], total = 0;
                    for (int k = 0; k < 4; k++) {
                        const double joint = numbers[v * 4 + k];
                        w[k] = std::max(0.0, values[v * 4 + k]);
                        if (joint >= static_cast<double>(jointNodes.size()) && w[k] > 0) return fail("a vertex hangs on a joint the skin does not have");
                        out->joints.push_back(joint < static_cast<double>(jointNodes.size()) ? static_cast<uint16_t>(joint) : 0);
                        total += w[k];
                    }
                    // whole numbers adding up to 255: rounded down, the rest to the heaviest
                    uint8_t q[4] = {255, 0, 0, 0};
                    if (total > 0) {
                        int sum = 0, heaviest = 0;
                        for (int k = 0; k < 4; k++) {
                            q[k] = static_cast<uint8_t>(std::floor(w[k] / total * 255.0));
                            sum += q[k];
                            if (w[k] > w[heaviest]) heaviest = k;
                        }
                        q[heaviest] = static_cast<uint8_t>(q[heaviest] + (255 - sum));
                    }
                    out->weights.insert(out->weights.end(), q, q + 4);
                }
            }
            int64_t indexAccessor = -1;
            if (primitive.Find("indices") && !Whole(primitive.Find("indices"), 0, INT32_MAX, &indexAccessor)) return fail("a primitive's indices are wrong");
            const size_t before = out->indices.size();
            if (indexAccessor >= 0) {
                if (!reader.Values(indexAccessor, "SCALAR", 1, true, static_cast<uint32_t>(kMaxGlbIndices - before), &numbers, &other))
                    return fail(*why);
                for (double index : numbers) {
                    if (index >= count) return fail("a triangle names a vertex that is not there");
                    out->indices.push_back(base + static_cast<uint32_t>(index));
                }
            } else {
                if (before + count > kMaxGlbIndices) return fail("the model has too many triangles");
                for (uint32_t v = 0; v < count; v++) out->indices.push_back(base + v);
            }
            if ((out->indices.size() - before) % 3) return fail("a primitive's triangles are not whole");
        }
    }
    if (skinned && (skinIndex < 0 || out->indices.empty())) return fail("the file has no skinned mesh");
    if (out->indices.empty()) return fail("the file has no mesh");

    // the joints: names and parents among themselves
    for (const int64_t node : jointNodes) {
        GlbJoint joint;
        const Json* name = Item(root, "nodes", node)->Find("name");
        if (name && name->type == Json::Type::String) joint.name = name->text.substr(0, 128);
        int64_t up = parentOf[node];
        for (int guard = 0; up >= 0 && guard < 10000; guard++, up = parentOf[up]) {
            const auto found = std::find(jointNodes.begin(), jointNodes.end(), up);
            if (found != jointNodes.end()) {
                joint.parent = static_cast<int32_t>(found - jointNodes.begin());
                break;
            }
        }
        out->skeleton.push_back(joint);
    }

    // normals made from the triangles where the file has none, and every normal of length 1
    const size_t vertices = out->positions.size() / 3;
    std::vector<bool> given(vertices, false);
    for (size_t v = 0; v < vertices; v++)
        given[v] = out->normals[v * 3] != 0 || out->normals[v * 3 + 1] != 0 || out->normals[v * 3 + 2] != 0;
    for (size_t t = 0; t + 2 < out->indices.size(); t += 3) {
        const float* a = &out->positions[out->indices[t] * 3];
        const float* b = &out->positions[out->indices[t + 1] * 3];
        const float* c = &out->positions[out->indices[t + 2] * 3];
        const float e[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, f[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        // in the engine's (left-handed) space the front's corners go the other way round: the face looks along f x e
        const float n[3] = {f[1] * e[2] - f[2] * e[1], f[2] * e[0] - f[0] * e[2], f[0] * e[1] - f[1] * e[0]};
        for (int k = 0; k < 3; k++) {
            const uint32_t v = out->indices[t + k];
            if (given[v]) continue;
            for (int i = 0; i < 3; i++) out->normals[v * 3 + i] += n[i];
        }
    }
    for (size_t v = 0; v < vertices; v++) {
        float* n = &out->normals[v * 3];
        const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length > 1e-12f) {
            n[0] /= length, n[1] /= length, n[2] /= length;
        } else {
            n[0] = 0, n[1] = 0, n[2] = 1;
        }
    }
    if (firstMaterial >= 0) Picture(reader, firstMaterial, &out->picture);
    return true;
}

}  // namespace

bool ReadGlb(std::string_view bytes, SkinnedModel* out, std::string* why) { return Read(bytes, true, out, why); }

bool ReadStaticGlb(std::string_view bytes, SkinnedModel* out, std::string* why) { return Read(bytes, false, out, why); }

}  // namespace mdmp::game
