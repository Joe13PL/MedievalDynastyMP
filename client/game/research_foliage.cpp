#include "research_foliage.h"

#ifdef MDMP_RESEARCH
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace mdmp::game {
namespace {

struct Rotator {
    float pitch, yaw, roll;
};

constexpr float kUnder = 1000000.0f;  // as far under the world as the game moves what is taken
constexpr float kAcross = 90.0f;      // how far beside the camera's line an instance may stand to be meant

struct InstanceData {  // FInstancedStaticMeshInstanceData: a matrix, its last row the place
    float m[16];
};

std::string Text(const char* format, ...) {
    char text[400];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    return text;
}

}  // namespace

bool FoliageResearch::Prepare(Unreal& unreal, const Log& log) {
    const uint64_t start = GetTickCount64();
    layers_.clear();
    size_t instances = 0;
    for (const uintptr_t component : unreal.FindSubclassInstances("BP_MasterFoliage_C")) {
        Layer layer;
        layer.component = unreal.Reference(component);
        layer.className = unreal.ClassName(component);
        const int32_t id = unreal.PropertyOffset(component, "ID");
        if (id >= 0) layer.id = unreal.NameAt(component + id);
        const int32_t data = unreal.PropertyOffset(component, "PerInstanceSMData");
        int32_t count = 0;
        if (data >= 0) unreal.Read(component + data + 8, &count, 4);
        instances += count > 0 ? count : 0;
        layers_.push_back(std::move(layer));
    }
    if (!systemLibrary_) {
        const auto found = unreal.FindObjects({{"Default__KismetSystemLibrary", "/Script/Engine"},
                                               {"LineTraceSingle", "KismetSystemLibrary"},
                                               {"Default__GameplayStatics", "/Script/Engine"},
                                               {"BreakHitResult", "GameplayStatics"},
                                               {"GetCameraLocation", "PlayerCameraManager"},
                                               {"GetCameraRotation", "PlayerCameraManager"}});
        systemLibrary_ = found[0];
        trace_ = unreal.Describe(found[1]);
        statics_ = found[2];
        breakHit_ = unreal.Describe(found[3]);
        cameraPlace_ = unreal.Describe(found[4]);
        cameraWay_ = unreal.Describe(found[5]);
    }
    log(Text("foliage: %zu layers, %zu instances (%llu ms)", layers_.size(), instances, GetTickCount64() - start));
    return !layers_.empty();
}

bool FoliageResearch::Camera(Unreal& unreal, const PlayerObjects& objects, Vector3* place, Vector3* way) {
    const uintptr_t controller = objects.pawn ? unreal.Member(objects.pawn, "Controller") : 0;
    const uintptr_t manager = controller ? unreal.Member(controller, "PlayerCameraManager") : 0;
    if (!manager || !cameraPlace_.object || !cameraWay_.object) return false;
    Call from(cameraPlace_), turned(cameraWay_);
    if (!unreal.Invoke(manager, from) || !unreal.Invoke(manager, turned)) return false;
    *place = from.Get<Vector3>("ReturnValue");
    const Rotator r = turned.Get<Rotator>("ReturnValue");
    const float pitch = r.pitch * 3.14159265f / 180, yaw = r.yaw * 3.14159265f / 180;
    *way = Vector3{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
    return true;
}

void FoliageResearch::TraceLine(Unreal& unreal, const PlayerObjects& objects, const Vector3& from, const Vector3& to,
                                const Log& log) {
    if (!systemLibrary_ || !trace_.object || !breakHit_.object) return log("foliage: the engine's line cannot be traced");
    const auto out = trace_.params.find("OutHit");
    const auto in = breakHit_.params.find("Hit");
    if (out == trace_.params.end() || in == breakHit_.params.end() || out->second.size != in->second.size)
        return log("foliage: the engine's hit is not as expected");
    for (const bool complex : {false, true}) {
        Call trace(trace_);
        trace.Set("WorldContextObject", objects.pawn).Set("Start", from).Set("End", to).Set("TraceChannel", uint8_t{0})
            .Set("bTraceComplex", complex).Set("DrawDebugType", uint8_t{0}).Set("bIgnoreSelf", true);
        if (!trace.Valid() || !unreal.Invoke(systemLibrary_, trace)) return log("foliage: the line was refused");
        if (!trace.Get<bool>("ReturnValue")) {
            log(Text("foliage: line (%s shapes): nothing", complex ? "exact" : "simple"));
            continue;
        }
        Call parts(breakHit_);
        std::memcpy(static_cast<uint8_t*>(parts.Data()) + in->second.offset,
                    static_cast<uint8_t*>(trace.Data()) + out->second.offset, static_cast<size_t>(in->second.size));
        if (!unreal.Invoke(statics_, parts)) return log("foliage: the hit cannot be taken apart");
        const uintptr_t component = parts.Get<uintptr_t>("HitComponent");
        const int32_t item = parts.Get<int32_t>("HitItem");
        const Vector3 point = parts.Get<Vector3>("ImpactPoint");
        const std::string className = component ? unreal.ClassName(component) : "-";
        log(Text("foliage: line (%s shapes): %s item %d at %.0f %.0f %.0f", complex ? "exact" : "simple",
                 className.c_str(), item, point.x, point.y, point.z));
    }
}

void FoliageResearch::Pick(Unreal& unreal, const PlayerObjects& objects, float reach, const Log& log) {
    Vector3 from, way;
    if (!Camera(unreal, objects, &from, &way)) return log("foliage: no camera");
    log(Text("foliage: camera at %.0f %.0f %.0f looking %.2f %.2f %.2f", from.x, from.y, from.z, way.x, way.y, way.z));
    TraceLine(unreal, objects, from, Vector3{from.x + way.x * reach, from.y + way.y * reach, from.z + way.z * reach}, log);

    const uint64_t start = GetTickCount64();
    struct Spot {
        float score, across, along;
        const Layer* layer;
        int32_t index;
        float x, y, z;
    };
    std::vector<Spot> spots;
    std::vector<InstanceData> block;
    for (const Layer& layer : layers_) {
        if (!unreal.Alive(layer.component)) continue;
        const uintptr_t component = layer.component.object;
        const int32_t offset = unreal.PropertyOffset(component, "PerInstanceSMData");
        if (offset < 0) continue;
        uintptr_t data = 0;
        int32_t count = 0;
        if (!unreal.Read(component + offset, &data, 8) || !unreal.Read(component + offset + 8, &count, 4)) continue;
        if (!data || count <= 0 || count > 2000000) continue;
        for (int32_t first = 0; first < count; first += 4096) {
            const int32_t some = std::min(4096, count - first);
            block.resize(static_cast<size_t>(some));
            if (!unreal.Read(data + sizeof(InstanceData) * static_cast<size_t>(first), block.data(), sizeof(InstanceData) * block.size()))
                break;
            for (int32_t i = 0; i < some; i++) {
                const float x = block[i].m[12], y = block[i].m[13], z = block[i].m[14];
                const float dx = x - from.x, dy = y - from.y, dz = z - from.z;
                if (dx * dx + dy * dy > (reach + 200) * (reach + 200)) continue;
                // beside the camera's line, measured flat: the place of an instance is at its foot, whatever its height
                const float flat = std::sqrt(way.x * way.x + way.y * way.y);
                const float fx = flat > 0.05f ? way.x / flat : 1, fy = flat > 0.05f ? way.y / flat : 0;
                const float along = dx * fx + dy * fy, across = std::fabs(dx * fy - dy * fx);
                if (along < -20 || along > reach || across > kAcross || dz > 250 || dz < -400) continue;
                // where the line is when it is above that place, against the height of the thing
                const float line = flat > 0.05f ? from.z + way.z * (along / flat) : z;
                const float below = std::max(0.0f, z - line);
                spots.push_back({across + below + along * 0.15f, across, along, &layer, first + i, x, y, z});
            }
        }
    }
    std::sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.score < b.score; });
    log(Text("foliage: %zu instances before the camera (%llu ms)", spots.size(), GetTickCount64() - start));
    for (size_t i = 0; i < spots.size() && i < 6; i++)
        log(Text("foliage:   %zu. %s id %s #%d at %.0f %.0f %.0f (along %.0f, beside %.0f)", i + 1,
                 spots[i].layer->className.c_str(), spots[i].layer->id.c_str(), spots[i].index, spots[i].x, spots[i].y, spots[i].z,
                 spots[i].along, spots[i].across));
    // the layers of the empty stages keep the same places: they are not what is meant
    for (const Spot& one : spots) {
        if (one.layer->className.find("Empty") != std::string::npos) continue;
        if (picked_.hidden) return log("foliage: put the hidden one back before picking another (do foliage.hide 0)");
        picked_ = {one.layer->component, one.layer->className, one.layer->id, one.index, {}, false};
        log(Text("foliage: picked %s id %s #%d", picked_.className.c_str(), picked_.id.c_str(), picked_.index));
        return;
    }
    log("foliage: nothing to pick");
}

void FoliageResearch::Hide(Unreal& unreal, bool hide, const Log& log) {
    if (picked_.index < 0 || !unreal.Alive(picked_.component)) return log("foliage: nothing is picked");
    if (hide == picked_.hidden) return log("foliage: already so");
    const uintptr_t component = picked_.component.object;
    const Function get = unreal.Describe(unreal.FindFunction(component, "GetInstanceTransform"));
    const Function put = unreal.Describe(unreal.FindFunction(component, "UpdateInstanceTransform"));
    const auto outAt = get.params.find("OutInstanceTransform");
    const auto inAt = put.params.find("NewInstanceTransform");
    if (outAt == get.params.end() || inAt == put.params.end() || outAt->second.size != inAt->second.size ||
        inAt->second.size != 48)
        return log("foliage: the engine's transform is not as expected");
    std::vector<uint8_t> transform = picked_.before;
    if (hide) {
        Call read(get);
        read.Set("InstanceIndex", picked_.index).Set("bWorldSpace", true);
        if (!read.Valid() || !unreal.Invoke(component, read) || !read.Get<bool>("ReturnValue"))
            return log("foliage: its place cannot be read");
        const uint8_t* at = static_cast<uint8_t*>(read.Data()) + outAt->second.offset;
        transform.assign(at, at + 48);
        picked_.before = transform;
        float z = 0;
        std::memcpy(&z, transform.data() + 24, 4);  // rotation (16), translation x, y, then z
        z -= kUnder;
        std::memcpy(transform.data() + 24, &z, 4);
    }
    Call write(put);
    write.Set("InstanceIndex", picked_.index).Set("bWorldSpace", true).Set("bMarkRenderStateDirty", true).Set("bTeleport", true);
    std::memcpy(static_cast<uint8_t*>(write.Data()) + inAt->second.offset, transform.data(), 48);
    if (!write.Valid() || !unreal.Invoke(component, write)) return log("foliage: the move was refused");
    const bool done = write.Get<bool>("ReturnValue");
    if (done) picked_.hidden = hide;
    log(Text("foliage: %s %s id %s #%d: %s", hide ? "took out" : "put back", picked_.className.c_str(), picked_.id.c_str(),
             picked_.index, done ? "done" : "refused by the engine"));
}

void FoliageResearch::Falls(Unreal& unreal, bool destroy, const Log& log) {
    log(Text("foliage: %zu falling tree(s) made here", fallen_.size()));
    for (const ObjectRef& one : fallen_) {
        if (!unreal.Alive(one)) {
            log("foliage:   one is gone");
            continue;
        }
        const Function where = unreal.Describe(unreal.FindFunction(one.object, "K2_GetActorLocation"));
        const Function turned = unreal.Describe(unreal.FindFunction(one.object, "K2_GetActorRotation"));
        Call place(where), turn(turned);
        if (!unreal.Invoke(one.object, place) || !unreal.Invoke(one.object, turn)) continue;
        const Vector3 at = place.Get<Vector3>("ReturnValue");
        const Rotator r = turn.Get<Rotator>("ReturnValue");
        bool notFalling = false;
        unreal.GetBool(one.object, "NotFalling", &notFalling);
        log(Text("foliage:   %s at %.0f %.0f %.0f turned pitch %.0f yaw %.0f roll %.0f notFalling=%d",
                 unreal.ClassName(one.object).c_str(), at.x, at.y, at.z, r.pitch, r.yaw, r.roll, notFalling));
        if (destroy) {
            const Function end = unreal.Describe(unreal.FindFunction(one.object, "K2_DestroyActor"));
            Call call(end);
            log(Text("foliage:   destroyed: %d", unreal.Invoke(one.object, call)));
        }
    }
    if (destroy) fallen_.clear();
}

void FoliageResearch::Fall(Unreal& unreal, const PlayerObjects& objects, float reach, const Log& log) {
    Vector3 from, way;
    if (!Camera(unreal, objects, &from, &way)) return log("foliage: no camera");
    const Layer* best = nullptr;
    int32_t index = -1;
    float nearest = reach * reach, bx = 0, by = 0, bz = 0;
    std::vector<InstanceData> block;
    for (const Layer& layer : layers_) {
        if (!unreal.Alive(layer.component) || layer.className.find("Empty") != std::string::npos) continue;
        const uintptr_t component = layer.component.object;
        if (!unreal.Member(component, "StageClass")) continue;  // no stage after it: no tree that falls
        const int32_t offset = unreal.PropertyOffset(component, "PerInstanceSMData");
        uintptr_t data = 0;
        int32_t count = 0;
        if (offset < 0 || !unreal.Read(component + offset, &data, 8) || !unreal.Read(component + offset + 8, &count, 4)) continue;
        if (!data || count <= 0 || count > 2000000) continue;
        for (int32_t first = 0; first < count; first += 4096) {
            const int32_t some = std::min(4096, count - first);
            block.resize(static_cast<size_t>(some));
            if (!unreal.Read(data + sizeof(InstanceData) * static_cast<size_t>(first), block.data(), sizeof(InstanceData) * block.size()))
                break;
            for (int32_t i = 0; i < some; i++) {
                const float dx = block[i].m[12] - from.x, dy = block[i].m[13] - from.y, dz = block[i].m[14] - from.z;
                if (std::fabs(dz) > 800 || dx * dx + dy * dy >= nearest) continue;
                nearest = dx * dx + dy * dy;
                best = &layer;
                index = first + i;
                bx = block[i].m[12], by = block[i].m[13], bz = block[i].m[14];
            }
        }
    }
    if (!best) return log("foliage: no tree that falls is near");
    const uintptr_t component = best->component.object;
    uint8_t tool = 255;
    if (const int32_t at = unreal.PropertyOffset(component, "ToolType"); at >= 0) unreal.Read(component + at, &tool, 1);
    log(Text("foliage: nearest %s id %s #%d at %.0f %.0f %.0f (%.0f cm), tool %d, stage %s", best->className.c_str(),
             best->id.c_str(), index, bx, by, bz, std::sqrt(nearest), tool,
             unreal.ObjectName(unreal.Member(component, "StageClass")).c_str()));
    const Function spawn = unreal.Describe(unreal.FindFunction(component, "SpawnActorFromMasterFoliage(SERVERONLY)"));
    if (!spawn.object) return log("foliage: the function is not there");
    Call call(spawn);
    std::string names;
    for (const auto& [name, param] : spawn.params) {
        names += " " + name + ":" + std::to_string(param.size);
        if (name == "InstanceIndex") call.Set(name.c_str(), index);
        else if (param.size == 8) call.Set(name.c_str(), objects.pawn);
    }
    log("foliage: its parameters:" + names);
    const std::vector<uintptr_t> before = unreal.FindSubclassInstances("BP_MasterSpawnedFoliage_C");
    if (!call.Valid() || !unreal.Invoke(component, call)) return log("foliage: the call was refused");
    for (const uintptr_t actor : unreal.FindSubclassInstances("BP_MasterSpawnedFoliage_C"))
        if (std::find(before.begin(), before.end(), actor) == before.end()) fallen_.push_back(unreal.Reference(actor));
    InstanceData now{};
    if (const int32_t offset = unreal.PropertyOffset(component, "PerInstanceSMData"); offset >= 0) {
        uintptr_t data = 0;
        if (unreal.Read(component + offset, &data, 8))
            unreal.Read(data + sizeof(InstanceData) * static_cast<size_t>(index), &now, sizeof(now));
    }
    log(Text("foliage: %zu new actor(s); the instance is now at %.0f %.0f %.0f", fallen_.size(), now.m[12], now.m[13], now.m[14]));
    Falls(unreal, false, log);
}

void FoliageResearch::Order(Unreal& unreal, const PlayerObjects& objects, const std::string& name,
                            const std::vector<int64_t>& arguments, const Log& log) {
    const int64_t first = arguments.empty() ? 0 : arguments[0];
    if (name == "falls" || name == "fell") return Falls(unreal, name == "fell", log);
    if (name == "pick" || name == "look" || name == "fall") {
        if (world_ != objects.world || layers_.empty()) {
            world_ = objects.world;
            picked_ = {};
            if (!Prepare(unreal, log)) return log("foliage: no layers found");
        }
        if (name == "look") {
            Vector3 from, way;
            if (Camera(unreal, objects, &from, &way))
                log(Text("foliage: camera at %.0f %.0f %.0f looking %.2f %.2f %.2f", from.x, from.y, from.z, way.x, way.y, way.z));
            return;
        }
        if (name == "fall")
            return Fall(unreal, objects, static_cast<float>(std::clamp<int64_t>(first ? first : 3000, 100, 20000)), log);
        return Pick(unreal, objects, static_cast<float>(std::clamp<int64_t>(first ? first : 300, 50, 2000)), log);
    }
    if (name == "hide") return Hide(unreal, first != 0, log);
    log("order foliage." + name + " is not known");
}

}  // namespace mdmp::game
#endif
