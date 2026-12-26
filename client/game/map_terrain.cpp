// The map's own terrain on a player's screen: see client/game/map_terrain.h. The way of making a piece is the one the
// research tried on 2026-12-08 (docs/plan-v2.md, "Własny teren mapy zamiast terenu gry"): a ProceduralMeshComponent with
// collision cooked from its triangles.
#include "map_terrain.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

#include "avatars.h"

namespace mdmp::game {

namespace {
// a 4 x 4 PNG of a flat normal (the game reads an imported picture as sRGB, so 188 stands for one half)
constexpr uint8_t kFlatNormal[] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 4, 0, 0, 0, 4, 8, 2, 0, 0, 0, 38, 147, 9, 41, 0, 0, 0, 17, 73, 68, 65, 84, 120, 218, 99, 216, 179, 231, 63, 28, 49, 16, 199, 1, 0, 253, 145, 39, 113, 5, 188, 61, 20, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130};
}  // namespace
namespace {

constexpr uint8_t kAlwaysSpawn = 1;          // ESpawnActorCollisionHandlingMethod::AlwaysSpawn
constexpr ULONGLONG kFrameMs = 8;            // pieces are made until this much of a frame is spent
constexpr ULONGLONG kFileWaitMs = 180000;    // a piece's file not downloaded after this long: the terrain is given up
struct RawArray {  // TArray as the engine lays it out
    const void* data;
    int32_t num, max;
};
template <class T>
RawArray ArrayOf(const std::vector<T>& v) {
    return {v.empty() ? nullptr : v.data(), static_cast<int32_t>(v.size()), static_cast<int32_t>(v.size())};
}
struct alignas(16) Transform {  // FTransform
    float qx, qy, qz, qw, tx, ty, tz, pad1, sx, sy, sz, pad2;
};
constexpr Transform kIdentity{0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0};
struct V3 {
    float x, y, z;
};
struct V2 {
    float x, y;
};

}  // namespace

void MapTerrain::Want(Pieces pieces, bool hideGame) {
    if (pieces == wanted_ && hideGame == hideWanted_) return;
    if (pieces != wanted_) Edit({}, true);  // another terrain: the server sends its own strokes after it
    wanted_ = std::move(pieces);
    hideWanted_ = hideGame;
    done_ = false;
    restart_ = true;  // pieces of an earlier list being made go
    keptNoted_ = false;
}

void MapTerrain::Stale(const TerrainEdit& stroke) {
    for (auto* list : {&standing_, &making_})
        for (Piece& piece : *list)
            if (piece.solid && (stroke.op == kBrushCover ||
                                (stroke.x + stroke.radius >= piece.x0 && stroke.x - stroke.radius <= piece.x1 &&
                                 stroke.y + stroke.radius >= piece.y0 && stroke.y - stroke.radius <= piece.y1)))
                piece.stale = true;
}

void MapTerrain::Edit(const std::vector<TerrainEdit>& strokes, bool reset) {
    if (reset) {
        for (const TerrainEdit& stroke : strokes_) Stale(stroke);  // what they had changed goes back
        strokes_.clear();
    }
    for (const TerrainEdit& stroke : strokes) {
        if (strokes_.size() >= kMaxTerrainEdits) break;
        strokes_.push_back(stroke);
        Stale(stroke);
    }
}

bool MapTerrain::Owns(uintptr_t actor) const {
    for (const auto* list : {&standing_, &making_})
        for (const Piece& piece : *list)
            if (piece.actor.object == actor) return true;
    return false;
}

void MapTerrain::Forget() {
    standing_.clear();
    making_.clear();
    standingFor_.clear();
    hides_ = false;
    next_ = 0;
    world_ = 0;
    done_ = wanted_.empty();
}

void MapTerrain::Remove(Unreal& unreal, std::vector<Piece>& pieces) {
    for (Piece& piece : pieces)
        if (unreal.Alive(piece.actor)) {
            Call destroy(destroy_);
            unreal.Invoke(piece.actor.object, destroy);
        }
    pieces.clear();
}

bool MapTerrain::Prepare(Unreal& unreal, const Log& log) {
    if (prepared_) return true;
    if (!preparable_) return false;
    preparable_ = false;  // once: what the game lacks it lacks for good
    const std::vector<std::pair<std::string, std::string>> wanted = {
        {"Default__GameplayStatics", "/Script/Engine"},
        {"SkeletalMeshActor", "/Script/Engine"},
        {"ProceduralMeshComponent", "/Script/ProceduralMeshComponent"},
        {"Default__KismetRenderingLibrary", "/Script/Engine"},
        {"BeginDeferredActorSpawnFromClass", "GameplayStatics"},
        {"FinishSpawningActor", "GameplayStatics"},
        {"AddComponentByClass", "Actor"},
        {"CreateMeshSection", "ProceduralMeshComponent"},
        {"SetActorEnableCollision", "Actor"},
        {"K2_DestroyActor", "Actor"},
        {"ImportBufferAsTexture2D", "KismetRenderingLibrary"},
        {"CreateDynamicMaterialInstance", "PrimitiveComponent"},
        {"SetTextureParameterValue", "MaterialInstanceDynamic"},
        {"SetScalarParameterValue", "MaterialInstanceDynamic"},
        {"ClearAllMeshSections", "ProceduralMeshComponent"}};  // without it no ground is painted
    const auto found = unreal.FindObjects(wanted);
    for (size_t i = 0; i < 10; i++)  // the rest only paint it
        if (!found[i]) {
            log("terrain: the game has no " + wanted[i].second + "." + wanted[i].first + ": the map's terrain is not shown");
            return false;
        }
    statics_ = found[0];
    actorClass_ = found[1];
    meshClass_ = found[2];
    rendering_ = found[3];
    Function* functions[] = {&begin_, &finish_, &addComponent_, &section_, &collide_, &destroy_, &import_, &dynamic_, &setTexture_, &setScalar_, &clear_};
    for (size_t i = 0; i < std::size(functions); i++) *functions[i] = unreal.Describe(found[i + 4]);
    if (!begin_.object || !finish_.object || !addComponent_.object || !section_.object || !collide_.object || !destroy_.object) {
        log("terrain: a function of the game cannot be described: the map's terrain is not shown");
        return false;
    }
    prepared_ = true;
    return true;
}

bool MapTerrain::Read(const std::filesystem::path& file, SkinnedModel* model, const Log& log) {
    std::ifstream in(file, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string why;
    if (ReadStaticGlb(bytes, model, &why)) return true;
    log("terrain: " + file.filename().string() + ": " + why);
    return false;
}

void MapTerrain::Brush(SkinnedModel& model) const {
    const size_t count = model.positions.size() / 3;
    // only the strokes that reach the piece: a big map is a thousand pieces
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    for (size_t v = 0; v < count; v++) {
        const float x = model.positions[v * 3], y = model.positions[v * 3 + 1];
        if (!v) x0 = x1 = x, y0 = y1 = y;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    std::vector<TerrainEdit> here;
    for (const TerrainEdit& s : strokes_)
        if (s.op < kBrushPaint && s.x + s.radius >= x0 && s.x - s.radius <= x1 && s.y + s.radius >= y0 &&
            s.y - s.radius <= y1)
            here.push_back(s);
    if (here.empty()) return;
    // The normals from the piece's own and the strokes' slope, not from its triangles: two pieces meeting at a
    // border then shade alike.
    constexpr float kStep = 50;
    const auto ground = [&](float x, float y, float z) {
        for (const TerrainEdit& stroke : here) z = Brushed(stroke, x, y, z);
        return z;
    };
    for (size_t v = 0; v < count; v++) {
        float* p = &model.positions[v * 3];
        const float x = p[0], y = p[1], z = p[2];
        bool near_ = false;
        for (const TerrainEdit& s : here) {
            const float dx = x - s.x, dy = y - s.y, reach = s.radius + kStep;
            near_ = near_ || dx * dx + dy * dy < reach * reach;
        }
        if (!near_) continue;
        p[2] = ground(x, y, z);
        float* n = &model.normals[v * 3];
        if (n[2] < 0.01f) continue;  // a wall or an underside
        const float sx = -n[0] / n[2], sy = -n[1] / n[2];
        const float newX = (ground(x + kStep, y, z + sx * kStep) - ground(x - kStep, y, z - sx * kStep)) / (2 * kStep);
        const float newY = (ground(x, y + kStep, z + sy * kStep) - ground(x, y - kStep, z - sy * kStep)) / (2 * kStep);
        const float length = std::sqrt(newX * newX + newY * newY + 1);
        n[0] = -newX / length, n[1] = -newY / length, n[2] = 1 / length;
    }
}

bool MapTerrain::Shape(Unreal& unreal, uintptr_t mesh, const SkinnedModel& model, bool solid, uint32_t* sections) {
    constexpr float kGroundTile = 400;  // cm one picture of a ground covers
    // each triangle's ground: the last stroke that paints where its middle is (0: the piece's own picture)
    std::vector<TerrainEdit> painted;
    if (solid && clear_.object)
        for (const TerrainEdit& s : strokes_)
            if (s.op >= kBrushPaint) painted.push_back(s);
    std::vector<std::vector<uint32_t>> parts(1 + kGroundCount);
    for (size_t t = 0; t + 2 < model.indices.size(); t += 3) {
        size_t part = 0;
        if (!painted.empty()) {
            float x = 0, y = 0;
            for (int k = 0; k < 3; k++) x += model.positions[model.indices[t + k] * 3] / 3, y += model.positions[model.indices[t + k] * 3 + 1] / 3;
            for (size_t p = painted.size(); p-- > 0;) {
                const TerrainEdit& s = painted[p];
                const float dx = x - s.x, dy = y - s.y;
                if (s.op == kBrushCover || dx * dx + dy * dy < s.radius * s.radius) {
                    part = 1 + static_cast<size_t>(s.amount);
                    break;
                }
            }
        }
        for (int k = 0; k < 3; k++) parts[part].push_back(model.indices[t + k]);
    }
    if (clear_.object) {
        Call clear(clear_);
        unreal.Invoke(mesh, clear);
    }
    *sections = 0;
    const size_t count = model.positions.size() / 3;
    std::vector<int32_t> as(count);
    for (size_t part = 0; part < parts.size(); part++) {
        if (parts[part].empty()) continue;
        std::vector<V3> vertices, normals;
        std::vector<V2> uv;
        std::vector<int32_t> indices;
        indices.reserve(parts[part].size());
        std::fill(as.begin(), as.end(), -1);
        for (const uint32_t v : parts[part]) {
            if (as[v] < 0) {
                as[v] = static_cast<int32_t>(vertices.size());
                const float* p = &model.positions[v * 3];
                vertices.push_back({p[0], p[1], p[2]});
                normals.push_back({model.normals[v * 3], model.normals[v * 3 + 1], model.normals[v * 3 + 2]});
                uv.push_back(part ? V2{p[0] / kGroundTile, p[1] / kGroundTile} : V2{model.uv[v * 2], model.uv[v * 2 + 1]});
            }
            indices.push_back(as[v]);
        }
        const std::vector<uint32_t> colors;
        const std::vector<uint8_t> tangents;
        Call section(section_);
        section.Set("SectionIndex", static_cast<int32_t>(part)).Set("Vertices", ArrayOf(vertices))
            .Set("Triangles", ArrayOf(indices)).Set("Normals", ArrayOf(normals)).Set("UV0", ArrayOf(uv))
            .Set("VertexColors", ArrayOf(colors)).Set("Tangents", ArrayOf(tangents)).Set("bCreateCollision", solid);
        if (!unreal.Invoke(mesh, section)) return false;
        *sections |= 1u << part;
    }
    return true;
}

// The pictures on a material of the game's clothes; without one the sections keep the engine's.
void MapTerrain::Dress(Unreal& unreal, const PlayerObjects& objects, Avatars& avatars, Piece& piece,
                       const SkinnedModel& model, uint32_t sections, const Log& log) {
    if (!(sections & ~piece.dressed)) return;
    uintptr_t material = 0;
    uint64_t parameter = 0;
    if (!import_.object || !dynamic_.object || !setTexture_.object || !avatars.Fabric(unreal, objects, &material, &parameter, log))
        return;
    const uint64_t normal = avatars.FabricName(unreal, "TextureParameterValues", 40, "Normal");
    const auto imported = [&](const std::vector<uint8_t>& bytes) {
        Call load(import_);
        load.Set("WorldContextObject", objects.world).Set("Buffer", ArrayOf(bytes));
        return unreal.Invoke(rendering_, load) ? load.Get<uintptr_t>("ReturnValue") : uintptr_t{0};
    };
    const auto put = [&](uintptr_t instance, uint64_t name, uintptr_t texture) {
        if (!name || !texture) return;
        Call set(setTexture_);
        set.Set("ParameterName", name).Set("Value", texture);
        unreal.Invoke(instance, set);
    };
    for (uint32_t part = 0; part <= kGroundCount; part++) {
        if (!(sections >> part & 1) || piece.dressed >> part & 1) continue;
        uintptr_t texture = 0, relief = 0;
        if (part) {
            std::string why;
            if (!groundReady_) groundReady_ = ground_.Prepare(unreal, &why);
            if (groundReady_) {
                const Ground& g = kGrounds[part - 1];
                const std::string stem = std::string("/Game/GFX/Textures/Landscape/") + g.folder + "/T_" + g.name;
                texture = ground_.Load(unreal, stem + "_diff");
                relief = ground_.Load(unreal, stem + "_nrm");
            }
            if (!texture) log(std::string("terrain: the game has no ground ") + kGrounds[part - 1].name + " to paint with");
        } else if (!model.picture.empty()) {
            texture = imported(model.picture);
        }
        piece.dressed |= 1u << part;
        if (!texture) continue;
        Call dynamic(dynamic_);
        dynamic.Set("ElementIndex", static_cast<int32_t>(part)).Set("SourceMaterial", material).Set("OptionalName", uint64_t{0});
        const uintptr_t instance = unreal.Invoke(piece.mesh.object, dynamic) ? dynamic.Get<uintptr_t>("ReturnValue") : 0;
        if (!instance) continue;
        put(instance, parameter, texture);
        // The clothes' own relief (a shoe's normal map, a weave repeated by the detail tiling) stretched over hundreds of
        // metres makes ripples on the ground: the ground's own or a flat normal map, and no tiling.
        put(instance, normal, relief ? relief : imported({std::begin(kFlatNormal), std::end(kFlatNormal)}));
        if (setScalar_.object)
            for (const char* tiling : {"Detail U tilling", "Detail V Tilling"}) {
                const uint64_t name = avatars.FabricName(unreal, "ScalarParameterValues", 36, tiling);
                if (!name) continue;
                Call none(setScalar_);
                none.Set("ParameterName", name).Set("Value", 0.0f);
                unreal.Invoke(instance, none);
            }
    }
}

void MapTerrain::Reshape(Unreal& unreal, const PlayerObjects& objects, Avatars& avatars, const Log& log) {
    const ULONGLONG start = GetTickCount64();
    size_t made = 0;
    ULONGLONG longest = 0;
    const auto told = [&] {
        if (made) log("terrain: reshaped " + std::to_string(made) + " piece(s), the longest " + std::to_string(longest) + " ms");
    };
    for (Piece& piece : standing_) {
        if (!piece.stale) continue;
        if (GetTickCount64() - start >= kFrameMs) return told();
        piece.stale = false;
        const auto file = files_.find(piece.path);
        SkinnedModel model;
        if (file == files_.end() || !unreal.Alive(piece.mesh) || !Read(file->second, &model, log)) continue;
        const ULONGLONG before = GetTickCount64();
        Brush(model);
        uint32_t sections = 0;
        if (Shape(unreal, piece.mesh.object, model, piece.solid, &sections))
            Dress(unreal, objects, avatars, piece, model, sections, log);
        longest = std::max(longest, GetTickCount64() - before);
        made++;
    }
    told();
}

MapTerrain::Piece MapTerrain::Make(Unreal& unreal, const PlayerObjects& objects, Avatars& avatars,
                                   const std::filesystem::path& file, bool solid, const Log& log) {
    SkinnedModel model;
    if (!Read(file, &model, log)) return {};
    Piece piece;
    piece.solid = solid;
    for (size_t v = 0; v + 2 < model.positions.size(); v += 3) {
        const float x = model.positions[v], y = model.positions[v + 1];
        if (!v) piece.x0 = piece.x1 = x, piece.y0 = piece.y1 = y;
        piece.x0 = std::min(piece.x0, x), piece.x1 = std::max(piece.x1, x);
        piece.y0 = std::min(piece.y0, y), piece.y1 = std::max(piece.y1, y);
    }
    if (solid) Brush(model);  // not the water
    Call begin(begin_);
    begin.Set("WorldContextObject", objects.world).Set("ActorClass", actorClass_).Set("SpawnTransform", kIdentity)
        .Set("CollisionHandlingOverride", kAlwaysSpawn);
    const uintptr_t actor = unreal.Invoke(statics_, begin) ? begin.Get<uintptr_t>("ReturnValue") : 0;
    if (!actor) {
        log("terrain: the game made no actor for a piece");
        return {};
    }
    Call finish(finish_);
    finish.Set("Actor", actor).Set("SpawnTransform", kIdentity);
    unreal.Invoke(statics_, finish);
    piece.actor = unreal.Reference(actor);
    Call add(addComponent_);
    add.Set("Class", meshClass_).Set("bManualAttachment", false).Set("RelativeTransform", kIdentity).Set("bDeferredFinish", false);
    const uintptr_t mesh = unreal.Invoke(actor, add) ? add.Get<uintptr_t>("ReturnValue") : 0;
    if (!mesh) {
        log("terrain: a piece got no ProceduralMeshComponent");
        return piece;
    }
    piece.mesh = unreal.Reference(mesh);
    uint32_t sections = 0;
    if (!Shape(unreal, mesh, model, solid, &sections)) {
        log("terrain: CreateMeshSection failed for " + file.filename().string());
        return piece;
    }
    Call collide(collide_);
    collide.Set("bNewActorEnableCollision", solid);
    unreal.Invoke(actor, collide);
    triangles_ += model.indices.size() / 3;
    Dress(unreal, objects, avatars, piece, model, sections, log);
    return piece;
}

bool MapTerrain::Tick(Unreal& unreal, const PlayerObjects& objects, Avatars& avatars, const Log& log) {
    if (objects.world != world_) {
        Forget();
        world_ = objects.world;
    }
    if (restart_) {
        restart_ = false;
        Remove(unreal, making_);
        next_ = 0;
    }
    if (done_) {
        Reshape(unreal, objects, avatars, log);
        return true;
    }
    if (wanted_.empty()) {
        if (hides_) {  // the game's ground of this world is gone: the terrain stays under the character
            if (!keptNoted_) log("terrain: the server wants the game's own world, which comes back the next time the world is loaded");
            keptNoted_ = true;
        } else {
            Remove(unreal, standing_);
            standingFor_.clear();
        }
        Remove(unreal, making_);
        next_ = 0;
        done_ = true;
        return true;
    }
    if (wanted_ == standingFor_) {  // only whether the game's world is hidden changed
        hides_ = hides_ || hideWanted_;
        done_ = true;
        return true;
    }
    if (!Prepare(unreal, log)) {
        done_ = true;
        return true;
    }
    const ULONGLONG now = GetTickCount64();
    if (next_ == 0 && making_.empty()) {
        started_ = now;
        triangles_ = 0;
        longest_ = 0;
        log("terrain: " + std::to_string(wanted_.size()) + " piece(s) to stand");
    }
    while (next_ < wanted_.size() && GetTickCount64() - now < kFrameMs) {
        const auto& [path, solid] = wanted_[next_];
        const auto file = files_.find(path);
        if (file == files_.end()) {  // not downloaded yet
            if (now - started_ < kFileWaitMs) return false;
            log("terrain: " + path + " was not downloaded: the map's terrain is not shown");
            Remove(unreal, making_);
            next_ = 0;
            done_ = true;
            return true;
        }
        const ULONGLONG before = GetTickCount64();
        Piece piece = Make(unreal, objects, avatars, file->second, solid, log);
        longest_ = std::max(longest_, GetTickCount64() - before);
        piece.path = path;
        if (piece.actor.object) making_.push_back(std::move(piece));
        next_++;
    }
    if (next_ < wanted_.size()) return false;
    Remove(unreal, standing_);  // the old list goes only now: the character never stands on nothing
    standing_ = std::move(making_);
    making_.clear();
    standingFor_ = wanted_;
    next_ = 0;
    done_ = true;
    hides_ = hides_ || (hideWanted_ && !standing_.empty());
    log("terrain: " + std::to_string(standing_.size()) + " of " + std::to_string(wanted_.size()) + " piece(s) stand, " +
        std::to_string(triangles_) + " triangles, in " + std::to_string(GetTickCount64() - started_) + " ms, the longest piece " + std::to_string(longest_) + " ms");
    return true;
}

}  // namespace mdmp::game
