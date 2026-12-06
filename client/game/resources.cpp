#include "resources.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace mdmp::game {
namespace {

constexpr float kFarUnder = 1000000.0f;  // as far under the world as the game moves what is taken
constexpr size_t kMovesPerFrame = 40;
constexpr uint64_t kPickEveryMs = 100;
constexpr uint64_t kCheckEveryMs = 5000;  // whether the layers are all still there
constexpr int32_t kMostInstances = 2000000;
constexpr size_t kInstanceBytes = 64;     // FInstancedStaticMeshInstanceData: a matrix, its last row the place
constexpr float kFallRange = 15000;       // cm: a tree farther from the camera is only gone
constexpr uint64_t kLiesMs = 9000;        // a felled tree falls within a few seconds, then lies this long altogether

struct Vector3 {
    float x, y, z;
};
struct Rotator {
    float pitch, yaw, roll;
};

}  // namespace

void WorldResources::Forget() {
    world_ = 0;
    searched_ = false;
    layers_.clear();
    components_.clear();
    reading_.clear();
    writing_.clear();
    grid_.Clear();
    out_.clear();
    toTake_.clear();
    toRestore_.clear();
    falling_.clear();
    revision_ = 0;
    target_ = {};
}

bool WorldResources::Topple(Unreal& unreal, const PlayerObjects& objects, const ResourceSpot& spot, const Log& log) {
    const Component& component = components_[spot.layer];
    if (!unreal.Alive(component.ref) || !objects.pawn) return false;
    const uintptr_t object = component.ref.object;
    const uintptr_t stage = unreal.Member(object, "StageClass");  // only trees have one: the falling tree
    if (!stage) return false;
    float eye[3], way[3];
    if (!Camera(unreal, objects, eye, way)) return false;
    const float dx = spot.x - eye[0], dy = spot.y - eye[1];
    if (dx * dx + dy * dy > kFallRange * kFallRange) return false;
    const Function spawn = unreal.Describe(unreal.FindFunction(object, "SpawnActorFromMasterFoliage(SERVERONLY)"));
    Call call(spawn);
    call.Set("InstanceIndex", spot.index).Set("BaseCharacter", objects.pawn);
    if (!call.Valid()) {
        log("resources: the game's falling of a tree is not as expected");
        return false;
    }
    bool done = false;
    const auto made = unreal.Made(stage, [&] { done = unreal.Invoke(object, call); });
    const uint64_t until = GetTickCount64() + kLiesMs;
    for (const uintptr_t actor : made)
        if (fallen_.size() < 64) fallen_.push_back({unreal.Reference(actor), until});
    log("resources: a tree falls (" + std::to_string(made.size()) + (done ? ")" : ", refused)"));
    return done;
}

void WorldResources::ClearFallen(Unreal& unreal) {
    const uint64_t now = GetTickCount64();
    for (size_t i = 0; i < fallen_.size();) {
        if (now < fallen_[i].until && unreal.Alive(fallen_[i].actor)) {
            i++;
            continue;
        }
        if (unreal.Alive(fallen_[i].actor)) {
            const Function end = unreal.Describe(unreal.FindFunction(fallen_[i].actor.object, "K2_DestroyActor"));
            Call call(end);
            if (call.Valid()) unreal.Invoke(fallen_[i].actor.object, call);
        }
        fallen_.erase(fallen_.begin() + static_cast<ptrdiff_t>(i));
    }
}

bool WorldResources::FindLayers(Unreal& unreal, const Log& log) {
    if (searched_) return !components_.empty();
    searched_ = true;
    std::map<std::string, uint16_t> numbers;
    for (const uintptr_t object : unreal.FindSubclassInstances("BP_MasterFoliage_C")) {
        Component component;
        component.ref = unreal.Reference(object);
        component.data = unreal.PropertyOffset(object, "PerInstanceSMData");
        const std::string name = unreal.ClassName(object);
        if (component.data < 0 || !IsResourceLayer(name) || components_.size() >= 4096) continue;
        auto known = numbers.find(name);
        if (known == numbers.end()) {
            known = numbers.emplace(name, static_cast<uint16_t>(layers_.size())).first;
            layers_.push_back({name, false});
        }
        component.layer = known->second;
        components_.push_back(std::move(component));
    }
    log("resources: " + std::to_string(components_.size()) + " layers of the world found");
    return !components_.empty();
}

// Reads where the instances of the wanted layers stand, once for each layer in a world.
void WorldResources::Index(Unreal& unreal, const std::set<std::string>& wanted, const Log& log) {
    std::vector<uint16_t> missing;
    for (uint16_t i = 0; i < layers_.size(); i++)
        if (!layers_[i].indexed && wanted.count(layers_[i].name)) missing.push_back(i);
    if (missing.empty()) return;
    const uint64_t start = GetTickCount64();
    const size_t before = grid_.Size();
    std::vector<uint8_t> block;
    for (uint16_t number = 0; number < components_.size(); number++) {
        const Component& component = components_[number];
        if (std::find(missing.begin(), missing.end(), component.layer) == missing.end()) continue;
        if (!unreal.Alive(component.ref)) continue;
        uintptr_t data = 0;
        int32_t count = 0;
        if (!unreal.Read(component.ref.object + component.data, &data, 8) ||
            !unreal.Read(component.ref.object + component.data + 8, &count, 4) || !data || count <= 0 || count > kMostInstances)
            continue;
        for (int32_t first = 0; first < count; first += 4096) {
            const int32_t some = std::min(4096, count - first);
            block.resize(static_cast<size_t>(some) * kInstanceBytes);
            if (!unreal.Read(data + kInstanceBytes * static_cast<size_t>(first), block.data(), block.size())) break;
            for (int32_t i = 0; i < some; i++) {
                float place[3];
                std::memcpy(place, block.data() + i * kInstanceBytes + 48, sizeof(place));
                grid_.Add({place[0], place[1], place[2], number, first + i});
            }
        }
    }
    for (const uint16_t layer : missing) layers_[layer].indexed = true;
    log("resources: read " + std::to_string(grid_.Size() - before) + " places in " + std::to_string(missing.size()) +
        " layers (" + std::to_string(GetTickCount64() - start) + " ms)");
}

bool WorldResources::CurrentPlace(Unreal& unreal, const Component& component, int32_t index, float* x, float* y,
                                  float* z) const {
    uintptr_t data = 0;
    int32_t count = 0;
    float place[3];
    if (!unreal.Alive(component.ref) || !unreal.Read(component.ref.object + component.data, &data, 8) ||
        !unreal.Read(component.ref.object + component.data + 8, &count, 4) || !data || index < 0 || index >= count ||
        !unreal.Read(data + kInstanceBytes * static_cast<size_t>(index) + 48, place, sizeof(place)))
        return false;
    *x = place[0];
    *y = place[1];
    *z = place[2];
    return true;
}

// Moves one instance under the world (remembering where it was), or back there.
bool WorldResources::Move(Unreal& unreal, Moved& moved, bool out, const Log& log) {
    const Component& component = components_[moved.component];
    if (!unreal.Alive(component.ref)) return false;
    const uintptr_t object = component.ref.object;
    if (!reading_.count(component.layer)) {
        reading_[component.layer] = unreal.Describe(unreal.FindFunction(object, "GetInstanceTransform"));
        writing_[component.layer] = unreal.Describe(unreal.FindFunction(object, "UpdateInstanceTransform"));
    }
    const Function& get = reading_[component.layer];
    const Function& put = writing_[component.layer];
    const auto outAt = get.params.find("OutInstanceTransform");
    const auto inAt = put.params.find("NewInstanceTransform");
    if (outAt == get.params.end() || inAt == put.params.end() || outAt->second.size != inAt->second.size ||
        inAt->second.size != 48) {
        log("resources: the engine's transform is not as expected");
        return false;
    }
    std::vector<uint8_t> transform = moved.before;
    if (out) {
        Call read(get);
        read.Set("InstanceIndex", moved.index).Set("bWorldSpace", true);
        if (!read.Valid() || !unreal.Invoke(object, read) || !read.Get<bool>("ReturnValue")) return false;
        const uint8_t* at = static_cast<uint8_t*>(read.Data()) + outAt->second.offset;
        moved.before.assign(at, at + 48);
        transform = moved.before;
        float z = 0;
        std::memcpy(&z, transform.data() + 24, 4);  // rotation (16 bytes), then the translation: x, y, z
        z -= kFarUnder;
        std::memcpy(transform.data() + 24, &z, 4);
    }
    if (transform.size() != 48) return false;
    Call write(put);
    write.Set("InstanceIndex", moved.index).Set("bWorldSpace", true).Set("bMarkRenderStateDirty", true).Set("bTeleport", true);
    std::memcpy(static_cast<uint8_t*>(write.Data()) + inAt->second.offset, transform.data(), 48);
    return write.Valid() && unreal.Invoke(object, write) && write.Get<bool>("ReturnValue");
}

void WorldResources::Apply(Unreal& unreal, const PlayerObjects& objects, const std::set<ResourceRef>& taken,
                           uint32_t revision, const Log& log) {
    if (revision != revision_) {
        revision_ = revision;
        toTake_.clear();
        toRestore_.clear();
        for (const ResourceRef& thing : taken)
            if (!out_.count(thing)) toTake_.push_back(thing);
        for (const auto& [thing, moved] : out_)
            if (!taken.count(thing)) toRestore_.push_back(thing);
    }
    if (toTake_.empty() && toRestore_.empty()) return falling_.clear();
    if (!FindLayers(unreal, log)) return;
    size_t left = kMovesPerFrame;
    while (!toRestore_.empty() && left) {
        const ResourceRef thing = toRestore_.back();
        toRestore_.pop_back();
        const auto found = out_.find(thing);
        if (found == out_.end()) continue;
        for (Moved& moved : found->second) {
            Move(unreal, moved, false, log);
            if (left) left--;
        }
        out_.erase(found);
    }
    if (toTake_.empty() || !left) return;
    std::set<std::string> wanted;
    for (const ResourceRef& thing : toTake_) wanted.insert(thing.layer);
    Index(unreal, wanted, log);
    while (!toTake_.empty() && left) {
        const ResourceRef thing = toTake_.back();
        toTake_.pop_back();
        std::vector<Moved>& moved = out_[thing];
        bool falls = falling_.erase(thing) != 0;
        grid_.At(static_cast<float>(thing.x), static_cast<float>(thing.y), [&](const ResourceSpot& spot) {
            if (layers_[components_[spot.layer].layer].name != thing.layer) return;
            float x, y, z;
            // still where it was read: what the game moved itself is left as it is
            if (!CurrentPlace(unreal, components_[spot.layer], spot.index, &x, &y, &z) || std::fabs(z - spot.z) > 1) return;
            if (falls && Topple(unreal, objects, spot, log)) falls = false;  // while it still stands where it grew
            Moved one{spot.layer, spot.index, {}};
            if (Move(unreal, one, true, log)) moved.push_back(std::move(one));
        });
        left -= std::min(left, std::max<size_t>(1, moved.size()));
    }
}

bool WorldResources::Camera(Unreal& unreal, const PlayerObjects& objects, float* place, float* way) {
    const uintptr_t controller = objects.pawn ? unreal.Member(objects.pawn, "Controller") : 0;
    const uintptr_t manager = controller ? unreal.Member(controller, "PlayerCameraManager") : 0;
    if (!manager) return false;
    if (!cameraSought_) {
        cameraSought_ = true;
        const auto found = unreal.FindObjects(
            {{"GetCameraLocation", "PlayerCameraManager"}, {"GetCameraRotation", "PlayerCameraManager"}});
        cameraPlace_ = unreal.Describe(found[0]);
        cameraWay_ = unreal.Describe(found[1]);
    }
    if (!cameraPlace_.object || !cameraWay_.object) return false;
    Call from(cameraPlace_), turned(cameraWay_);
    if (!unreal.Invoke(manager, from) || !unreal.Invoke(manager, turned)) return false;
    const Vector3 at = from.Get<Vector3>("ReturnValue");
    const Rotator r = turned.Get<Rotator>("ReturnValue");
    const float pitch = r.pitch * 3.14159265f / 180, yaw = r.yaw * 3.14159265f / 180;
    place[0] = at.x;
    place[1] = at.y;
    place[2] = at.z;
    way[0] = std::cos(pitch) * std::cos(yaw);
    way[1] = std::cos(pitch) * std::sin(yaw);
    way[2] = std::sin(pitch);
    return true;
}

WorldResources::Target WorldResources::Tick(Unreal& unreal, const PlayerObjects& objects,
                                            const std::vector<ResourceKind>& kinds, const std::set<ResourceRef>& taken,
                                            uint32_t takenRevision, bool usable, const Log& log) {
    if (!unreal.CallsEnabled() || !objects.world) return {};
    if (objects.world != world_) {
        Forget();
        world_ = objects.world;
    }
    const uint64_t now = GetTickCount64();
    if (now >= nextCheck_ && searched_) {
        nextCheck_ = now + kCheckEveryMs;
        for (const Component& component : components_)
            if (!unreal.Alive(component.ref)) {  // the game loaded or unloaded parts of the world: from the start
                log("resources: a layer of the world is gone: looking at the world again");
                const uintptr_t world = world_;
                Forget();
                world_ = world;
                break;
            }
    }
    ClearFallen(unreal);
    Apply(unreal, objects, taken, takenRevision, log);
    if (!usable || kinds.empty()) return target_ = {};
    if (now < nextPick_) return target_;
    nextPick_ = now + kPickEveryMs;
    target_ = {};
    if (!FindLayers(unreal, log)) return target_;
    std::map<std::string, const ResourceKind*> named;
    std::set<std::string> wanted;
    float most = 0;
    for (const ResourceKind& kind : kinds) {
        named[kind.layer] = &kind;
        wanted.insert(kind.layer);
        most = std::max(most, static_cast<float>(kind.reach));
    }
    Index(unreal, wanted, log);
    float place[3], way[3];
    if (!Camera(unreal, objects, place, way)) return target_;
    const auto kindOf = [&](const ResourceSpot& spot) -> const ResourceKind* {
        const auto found = named.find(layers_[components_[spot.layer].layer].name);
        return found == named.end() ? nullptr : found->second;
    };
    const ResourceSpot* spot = grid_.Pick(
        place[0], place[1], place[2], way[0], way[1], way[2], most,
        [&](const ResourceSpot& s) {
            const ResourceKind* kind = kindOf(s);
            return kind ? static_cast<float>(kind->reach) : 0.0f;
        },
        [&](const ResourceSpot& s) {
            const ResourceRef thing{layers_[components_[s.layer].layer].name, static_cast<int32_t>(std::lround(s.x)),
                                    static_cast<int32_t>(std::lround(s.y))};
            if (taken.count(thing)) return false;
            float x, y, z;
            return CurrentPlace(unreal, components_[s.layer], s.index, &x, &y, &z) && std::fabs(z - s.z) <= 1;
        });
    if (!spot) return target_;
    const ResourceKind* kind = kindOf(*spot);
    target_ = {true, kind->layer, kind->prompt, spot->x, spot->y, spot->z};
    return target_;
}

}  // namespace mdmp::game
