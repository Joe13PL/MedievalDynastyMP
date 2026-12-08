// The reader of clothes and armour from servers (client/game/glb.h): what it makes of a good file, and that it refuses a
// bad one as a whole and never reads past what it was given. With a path as argument it also reads that file and tells
// what is in it (for a model made in Blender).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include "../client/game/glb.h"

using mdmp::game::PictureSize;
using mdmp::game::ReadGlb;
using mdmp::game::SkinnedModel;

namespace {

int g_checks = 0, g_failures = 0;
#define CHECK(x)                                               \
    do {                                                       \
        g_checks++;                                            \
        if (!(x)) {                                            \
            g_failures++;                                      \
            std::printf("FAILED line %d: %s\n", __LINE__, #x); \
        }                                                      \
    } while (0)

template <class T>
void Put(std::string* bin, const std::vector<T>& values) {
    while (bin->size() % 4) bin->push_back('\0');
    bin->append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(T));
}

std::string Glb(std::string json, std::string bin) {
    while (json.size() % 4) json.push_back(' ');
    while (bin.size() % 4) bin.push_back('\0');
    std::string out;
    auto word = [&](uint32_t v) { out.append(reinterpret_cast<const char*>(&v), 4); };
    word(0x46546C67);
    word(2);
    word(static_cast<uint32_t>(12 + 8 + json.size() + 8 + bin.size()));
    word(static_cast<uint32_t>(json.size()));
    word(0x4E4F534A);
    out += json;
    word(static_cast<uint32_t>(bin.size()));
    word(0x004E4942);
    out += bin;
    return out;
}

// The start of a PNG picture that says it is width x height.
std::string Png(uint32_t width, uint32_t height) {
    std::string out = std::string("\x89PNG\r\n\x1a\n", 8) + std::string("\0\0\0\x0dIHDR", 8);
    for (const uint32_t v : {width, height})
        for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>((v >> shift) & 0xFF);
    return out + "rest";
}

// One triangle facing glTF's +Z (the template's front, the engine's +Y), on three joints Root > spine_01 > head, with a
// picture. `change` edits the JSON text before it is packed.
std::string Sample(const std::string& from = "", const std::string& to = "", const std::string& picture = Png(64, 32)) {
    std::string bin;
    Put(&bin, std::vector<float>{0, 1, 0, 1, 1, 0, 0, 2, 0});  // positions (m), counter-clockwise seen from +Z
    Put(&bin, std::vector<float>{0, 0, 1, 1, 0.5f, 0});        // texture places
    Put(&bin, std::vector<uint8_t>{0, 1, 0, 0, 1, 2, 0, 0, 2, 0, 0, 0});  // joints
    Put(&bin, std::vector<float>{0.5f, 0.5f, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0});  // weights (the last vertex: none)
    Put(&bin, std::vector<uint16_t>{0, 1, 2, 0});  // indices (and padding)
    Put(&bin, std::vector<char>(picture.begin(), picture.end()));
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,3]}],
"nodes":[{"name":"Root","children":[1]},{"name":"spine_01","children":[2]},{"name":"head"},{"name":"Kirys","mesh":0,"skin":0}],
"skins":[{"joints":[0,1,2]}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1,"JOINTS_0":2,"WEIGHTS_0":3},"indices":4,"material":0}]}],
"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
"textures":[{"source":0}],"images":[{"bufferView":5,"mimeType":"image/png"}],
"buffers":[{"byteLength":BINLENGTH}],
"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24},
{"buffer":0,"byteOffset":60,"byteLength":12},{"buffer":0,"byteOffset":72,"byteLength":48},
{"buffer":0,"byteOffset":120,"byteLength":6},{"buffer":0,"byteOffset":128,"byteLength":PICTURELENGTH}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
{"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},
{"bufferView":2,"componentType":5121,"count":3,"type":"VEC4"},
{"bufferView":3,"componentType":5126,"count":3,"type":"VEC4"},
{"bufferView":4,"componentType":5123,"count":3,"type":"SCALAR"}]})";
    while (bin.size() % 4) bin.push_back('\0');
    json.replace(json.find("BINLENGTH"), 9, std::to_string(bin.size()));
    json.replace(json.find("PICTURELENGTH"), 13, std::to_string(picture.size()));
    if (!from.empty()) {
        const size_t at = json.find(from);
        if (at == std::string::npos) std::printf("the sample has no %s\n", from.c_str());
        else json.replace(at, from.size(), to);
    }
    return Glb(json, bin);
}

bool Near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

void Good() {
    SkinnedModel m;
    std::string why;
    CHECK(ReadGlb(Sample(), &m, &why));
    if (!why.empty()) std::printf("  %s\n", why.c_str());
    CHECK(m.positions.size() == 9 && m.indices.size() == 3 && m.joints.size() == 12 && m.weights.size() == 12);
    // (x, y, z) m of glTF is (x, z, y) cm of the engine
    CHECK(Near(m.positions[3], 100) && Near(m.positions[4], 0) && Near(m.positions[5], 100));
    CHECK(Near(m.positions[6], 0) && Near(m.positions[7], 0) && Near(m.positions[8], 200));
    // the triangle faced glTF's +Z: the engine's +Y
    for (int v = 0; v < 3; v++) CHECK(Near(m.normals[v * 3], 0) && Near(m.normals[v * 3 + 1], 1) && Near(m.normals[v * 3 + 2], 0));
    CHECK(m.indices[0] == 0 && m.indices[1] == 1 && m.indices[2] == 2);  // the order stays: the mirror turns it round
    CHECK(Near(m.uv[2], 1) && Near(m.uv[3], 1));
    // weights in whole numbers adding up to 255; a vertex with none hangs on its first joint
    CHECK(m.weights[0] + m.weights[1] == 255 && m.weights[0] >= 127 && m.weights[1] >= 127);
    CHECK(m.joints[0] == 0 && m.joints[1] == 1 && m.joints[4] == 1 && m.weights[4] == 255);
    CHECK(m.weights[8] == 255 && m.joints[8] == 2);
    CHECK(m.skeleton.size() == 3 && m.skeleton[0].name == "Root" && m.skeleton[0].parent == -1 && m.skeleton[1].parent == 0 &&
          m.skeleton[2].name == "head" && m.skeleton[2].parent == 1);
    CHECK(m.picture.size() == 28 && m.picture[1] == 'P');
}

// A model that stands still (a piece of a map's terrain from tools/map_editor.py): no skin, no joints; a skinned file is
// not one, and a static file is not clothing.
void Static() {
    // the sample without its skin: the joint nodes stay as plain nodes
    const std::string still = Sample("\"mesh\":0,\"skin\":0", "\"mesh\":0");
    SkinnedModel m;
    std::string why;
    const std::string plain = Glb(R"({"asset":{"version":"2.0"},"nodes":[{"mesh":0}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"buffers":[{"byteLength":36}],
"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}]})",
                                  std::string(reinterpret_cast<const char*>(std::vector<float>{0, 0, 0, 0, 0, 1, 1, 0, 0}.data()), 36));
    CHECK(ReadStaticGlb(plain, &m, &why));
    CHECK(m.positions.size() == 9 && m.indices.size() == 3 && m.joints.empty() && m.weights.empty() && m.skeleton.empty());
    // a ground triangle of glTF (y up, counter-clockwise from above) faces the engine's +Z
    for (int v = 0; v < 3; v++) CHECK(Near(m.normals[v * 3 + 2], 1));
    CHECK(Near(m.positions[4], 100) && Near(m.positions[5], 0) && Near(m.positions[6], 100));  // (x, z, y) * 100
    CHECK(!ReadStaticGlb(Sample(), &m, &why) && why == "a static model has a skin");
    CHECK(!ReadGlb(plain, &m, &why));
    // the attributes a skin needs may be there: they are not read
    CHECK(!ReadGlb(still, &m, &why) && ReadStaticGlb(still, &m, &why) && m.joints.empty() && m.picture.size() == 28);
}

// The sizes of pictures, and that one too large (or saying none) is left out while the model is read.
void Pictures() {
    uint32_t w = 0, h = 0;
    CHECK(PictureSize(Png(4096, 1), &w, &h) && w == 4096 && h == 1);
    const std::string jpeg = std::string("\xFF\xD8\xFF\xE0\x00\x04xx\xFF\xC0\x00\x11\x08\x02\x00\x01\x80", 17);
    CHECK(PictureSize(jpeg, &w, &h) && w == 384 && h == 512);
    CHECK(!PictureSize(std::string("\xFF\xD8\xFF\xDA\x00\x04", 6), &w, &h));  // data before any frame
    CHECK(!PictureSize(std::string("\xFF\xD8\xFF\xE0\x00\x40", 6), &w, &h));  // a segment past the end
    CHECK(!PictureSize("GIF89a", &w, &h));
    SkinnedModel m;
    std::string why;
    CHECK(ReadGlb(Sample("", "", Png(4097, 16)), &m, &why) && m.picture.empty());
    CHECK(ReadGlb(Sample("", "", Png(0, 16)), &m, &why) && m.picture.empty());
    CHECK(ReadGlb(Sample("", "", jpeg), &m, &why) && m.picture.size() == jpeg.size());
}

void Bad() {
    SkinnedModel m;
    std::string why;
    const std::string good = Sample();
    auto refused = [&](const std::string& file, const char* what) {
        const bool ok = ReadGlb(file, &m, &why);
        if (ok) std::printf("  accepted: %s\n", what);
        return !ok && m.positions.empty() && !why.empty();
    };
    CHECK(refused("", "empty"));
    CHECK(refused(good.substr(0, good.size() - 4), "cut short"));
    CHECK(refused(good + "xxxx", "longer than it says"));
    std::string magic = good;
    magic[0] = 'x';
    CHECK(refused(magic, "another magic"));
    CHECK(refused(Sample(R"("count":3,"type":"VEC3")", R"("count":4,"type":"VEC3")"), "accessor past its view"));
    CHECK(refused(Sample(R"("byteOffset":120,"byteLength":6)", R"("byteOffset":120,"byteLength":600)"), "view past the buffer"));
    CHECK(refused(Sample(R"("joints":[0,1,2])", R"("joints":[0])"), "a vertex on a joint the skin lacks"));
    CHECK(refused(Sample(R"("joints":[0,1,2])", R"("joints":[0,1,99])"), "a joint that is no node"));
    CHECK(refused(Sample(R"("count":3,"type":"SCALAR")", R"("count":2,"type":"SCALAR")"), "triangles not whole"));
    CHECK(refused(Sample(R"("asset")", R"("extensionsRequired":["KHR_draco_mesh_compression"],"asset")"), "compression"));
    CHECK(refused(Sample(R"("count":3,"type":"VEC3"})", R"("count":3,"type":"VEC3","sparse":{}})"), "sparse"));
    CHECK(refused(Sample(R"("buffers":[{)", R"("buffers":[{"uri":"http://example.invalid/x.bin",)"), "an outside buffer"));
    CHECK(refused(Sample(R"("mesh":0,"skin":0)", R"("mesh":0)"), "a mesh without skin"));
    CHECK(refused(Sample(R"("indices":4,)", R"("indices":4,"mode":1,)"), "lines"));
    CHECK(refused(Sample(R"("componentType":5121,"count":3,"type":"VEC4")", R"("componentType":5120,"count":3,"type":"VEC4")"),
                  "signed joints"));
    CHECK(refused(Sample(R"("children":[2])", R"("children":[1])"), "a node its own child"));
    CHECK(refused(Sample(R"({"name":"Root","children":[1]})", R"({"name":"Root","children":[1,1]})"), "a child twice"));
    // a vertex index past the triangle's vertices: index 0 becomes 7
    std::string far = good;
    const size_t indexAt = 20 + static_cast<size_t>(*reinterpret_cast<const uint32_t*>(good.data() + 12)) + 8 + 120;
    far[indexAt] = 7;
    CHECK(refused(far, "an index past the vertices"));
    // a position that is not a number
    std::string nan = good;
    const float notNumber = NAN;
    std::memcpy(&nan[20 + *reinterpret_cast<const uint32_t*>(good.data() + 12) + 8], &notNumber, 4);
    CHECK(refused(nan, "NaN"));
}

// Bytes changed at random: each file is read or refused, never more (with sanitizers, never past its end).
void Shaken() {
    const std::string good = Sample();
    std::mt19937 random(7);
    int read = 0;
    for (int round = 0; round < 20000; round++) {
        std::string file = good;
        const int changes = 1 + static_cast<int>(random() % 4);
        for (int k = 0; k < changes; k++) file[random() % file.size()] = static_cast<char>(random());
        if (random() % 8 == 0) file.resize(random() % file.size());
        SkinnedModel m;
        std::string why;
        if (ReadGlb(file, &m, &why)) {
            read++;
            bool sane = m.positions.size() == m.normals.size() && m.uv.size() / 2 == m.positions.size() / 3 &&
                        m.joints.size() / 4 == m.positions.size() / 3 && m.weights.size() == m.joints.size() && m.indices.size() % 3 == 0;
            for (uint32_t index : m.indices) sane = sane && index < m.positions.size() / 3;
            for (uint16_t joint : m.joints) sane = sane && joint < m.skeleton.size();
            for (size_t v = 0; v + 4 <= m.weights.size(); v += 4)
                sane = sane && m.weights[v] + m.weights[v + 1] + m.weights[v + 2] + m.weights[v + 3] == 255;
            CHECK(sane);
        }
    }
    std::printf("shaken: %d of 20000 changed files still read\n", read);
}

}  // namespace

int main(int argc, char** argv) {
    Good();
    Static();
    Bad();
    Pictures();
    Shaken();
    if (argc > 1) {
        std::ifstream file(argv[1], std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        SkinnedModel m;
        std::string why;
        const bool ok = ReadGlb(bytes, &m, &why);
        std::printf("%s: %s, %zu vertices, %zu triangles, %zu joints, picture %zu bytes\n", argv[1], ok ? "read" : why.c_str(),
                    m.positions.size() / 3, m.indices.size() / 3, m.skeleton.size(), m.picture.size());
        float low[3] = {1e9f, 1e9f, 1e9f}, high[3] = {-1e9f, -1e9f, -1e9f};
        for (size_t i = 0; i < m.positions.size(); i++) {
            low[i % 3] = std::min(low[i % 3], m.positions[i]);
            high[i % 3] = std::max(high[i % 3], m.positions[i]);
        }
        if (ok) std::printf("  engine space: x %.1f..%.1f  y %.1f..%.1f  z %.1f..%.1f cm\n", low[0], high[0], low[1], high[1], low[2], high[2]);
        std::vector<int> used(m.skeleton.size(), 0);
        for (size_t i = 0; i < m.joints.size(); i++)
            if (m.weights[i]) used[m.joints[i]]++;
        for (size_t j = 0; j < used.size(); j++)
            if (used[j]) std::printf("  %s: %d\n", m.skeleton[j].name.c_str(), used[j]);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
