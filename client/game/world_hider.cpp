#include "world_hider.h"

#include <algorithm>

#include <climits>
#include <cstdlib>
#include <map>

namespace mdmp::game {
namespace {
constexpr uint32_t kClassDefault = 0x10;  // EObjectFlags::RF_ClassDefaultObject
constexpr uint32_t kWasLoaded = 0x80000;  // EObjectFlags::RF_WasLoaded: loaded from a package, here a level of the map
constexpr int32_t kSlice = 8192;          // objects looked at in one frame
constexpr int32_t kFirstSlice = 64;       // of the first look: as many at a time, until kFirstFrame ms of a frame are spent
constexpr ULONGLONG kFirstFrame = 20;
constexpr int32_t kChanged = 2000;        // this many objects more or fewer (a level loaded): another look
constexpr ULONGLONG kCountEvery = 1000;   // ms between looks at the number of objects
constexpr ULONGLONG kLookEvery = 60000;   // ms between looks also when the number stays
}  // namespace

bool WorldHider::Keeps(const std::string& cls) {
    auto has = [&](const char* part) { return cls.find(part) != std::string::npos; };
    // the picture: the sun and the sky's light (not the lamps and torches of the valley), sky, fog, the camera's effects
    // and the reflections; the game: its settings, mode, managers, characters and who controls them (a blocking or
    // trigger volume is not kept: it would stand in the new map)
    for (const char* keep : {"DirectionalLight", "SkyLight", "Sky", "Fog", "Atmosphere", "PostProcess", "Reflection", "Cloud",
                             "Character", "Pawn", "Controller", "Camera", "HUD", "GameMode", "GameState", "GameSession",
                             "GameNetworkManager", "PlayerState", "PlayerStart", "WorldSettings", "Manager", "Weather", "Season",
                             "Avatar", "NavData", "NavMesh", "HoldableItem", "PhysicsVolume", "PC_", "GM_", "GS_"})
        if (has(keep)) return !has("FurnitureInstanceManager");  // that one draws the villages' furniture
    return false;
}

bool WorldHider::GameMade(const std::string& cls) {
    // not SkeletalMeshActor nor StaticMeshActor: ours are of those (other players, the map's terrain)
    for (const char* kind : {"BP_Furniture", "BP_POI", "BP_Resource", "BP_MasterItem", "BP_Building", "BP_BuildModule", "BP_Field",
                             "BP_Navigation"})
        if (cls.rfind(kind, 0) == 0) return true;
    return false;
}

bool WorldHider::Prepare(Unreal& unreal, const Log& log) {
    if (ready_) return true;
    const auto found = unreal.FindObjects({{"SetActorHiddenInGame", "Actor"},
                                           {"SetActorEnableCollision", "Actor"},
                                           {"SetCollisionEnabled", "PrimitiveComponent"},
                                           {"K2_DestroyComponent", "ActorComponent"}});
    if (!found[0] || !found[1] || !found[2] || !found[3]) {
        log("world: the game lacks Actor.SetActorHiddenInGame, SetActorEnableCollision, PrimitiveComponent.SetCollisionEnabled "
            "or ActorComponent.K2_DestroyComponent");
        return false;
    }
    hide_ = unreal.Describe(found[0]);
    collide_ = unreal.Describe(found[1]);
    solid_ = unreal.Describe(found[2]);
    destroy_ = unreal.Describe(found[3]);
    ready_ = true;
    return true;
}

WorldHider::Kind WorldHider::KindOf(Unreal& unreal, uintptr_t cls) {
    const auto known = kinds_.find(cls);
    if (known != kinds_.end()) return known->second;
    Kind kind = Kind::Other;
    if (unreal.ClassComesFrom(cls, "Actor")) kind = Kind::Actor;
    else if (unreal.ClassComesFrom(cls, "LandscapeHeightfieldCollisionComponent")) kind = Kind::Ground;
    else if (unreal.ClassComesFrom(cls, "InstancedStaticMeshComponent")) kind = Kind::Plants;
    else if (unreal.ClassComesFrom(cls, "AudioComponent")) kind = Kind::Sound;
    kinds_.emplace(cls, kind);
    return kind;
}

bool WorldHider::Ours(Unreal& unreal, uintptr_t actor) {
    if (!ours_) return false;
    // also what the game hangs on ours or gives to it: a building's doors, a field's squares
    for (int depth = 0; actor && depth < 4; depth++) {
        if (ours_(actor)) return true;
        uintptr_t up = unreal.Member(actor, "Owner");
        if (!up) {
            const uintptr_t root = unreal.Member(actor, "RootComponent");
            const uintptr_t parent = root ? unreal.Member(root, "AttachParent") : 0;
            up = parent ? unreal.Outer(parent) : 0;  // a component's outer is its actor
        }
        actor = up;
    }
    return false;
}

bool WorldHider::Hide(Unreal& unreal, uintptr_t actor) {
    Call hide(hide_);
    hide.Set("bNewHidden", true);
    if (!unreal.Invoke(actor, hide)) return false;
    Call collide(collide_);
    collide.Set("bNewActorEnableCollision", false);
    unreal.Invoke(actor, collide);
    return true;
}

void WorldHider::Look(Unreal& unreal, uintptr_t object, int phases, Pass& pass) {
    uint32_t flags = 0;
    uintptr_t cls = 0;
    if (!unreal.ObjectHead(object, &flags, &cls) || (flags & kClassDefault)) return;
    const Kind kind = KindOf(unreal, cls);
    if (kind == Kind::Other) return;
    if (kind == Kind::Actor) {
        if (!(phases & kActors)) return;
        pass.actors++;
        if (hidden_.count(object)) return;
        auto keep = keeps_.find(cls);
        if (keep == keeps_.end()) keep = keeps_.emplace(cls, Keeps(unreal.ObjectName(cls))).first;
        if (!(flags & kWasLoaded)) {
            pass.made++;
            if (keep->second) return;
            if (!(phases & kMade)) {
                auto made = made_.find(cls);
                if (made == made_.end()) made = made_.emplace(cls, GameMade(unreal.ObjectName(cls))).first;
                if (!made->second) return;
            }
            if (Ours(unreal, object)) return;
            if (Hide(unreal, object)) hidden_.insert(object), pass.hidden++, pass.madeHidden++;
            return;
        }
        if (keep->second) {
            pass.kept++;
            return;
        }
        if (Hide(unreal, object)) hidden_.insert(object), pass.hidden++;
        return;
    }
    if (!(phases & kParts) || done_.count(object)) return;
    if (kind == Kind::Ground) {
        if (!(flags & kWasLoaded)) return;
        // the landscape's ground answers lines and feet whatever its actor says: it is destroyed (2026-12-08, C2 to C4)
        done_.insert(object);
        Call destroy(destroy_);
        destroy.Set("Object", object);
        if (destroy.Valid() && unreal.Invoke(object, destroy)) pass.ground++;
        return;
    }
    if (!hidden_.count(unreal.Outer(object))) return;  // a part of an actor that stays
    done_.insert(object);
    std::string why;
    if (kind == Kind::Plants) {
        // the trees, rocks and plants keep their collision when their actor is hidden (2026-12-19)
        Call off(solid_);
        off.Set("NewType", uint8_t{0});  // ECollisionEnabled::NoCollision
        const bool done = unreal.Invoke(object, off);
        if (unreal.CallByName(object, "SetCollisionResponseToAllChannels", {0}, &why) || done) pass.plants++;  // Ignore
    } else {
        // a hidden actor still plays its sounds (rivers, birds, the wind in the trees)
        if (unreal.CallByName(object, "Stop", {}, &why)) pass.sounds++;
        unreal.CallByName(object, "SetAutoActivate", {0}, &why);
    }
}

std::string WorldHider::Line(const Pass& pass) const {
    return std::to_string(pass.hidden) + " of " + std::to_string(pass.actors) + " actors hidden (" + std::to_string(pass.kept) +
           " of the levels kept, " + std::to_string(pass.made) + " made at run time, of them " + std::to_string(pass.madeHidden) +
           " hidden); the ground destroyed in " +
           std::to_string(pass.ground) + " piece(s), the plants' collision off in " + std::to_string(pass.plants) + ", " +
           std::to_string(pass.sounds) + " sound(s) stopped; " + std::to_string(pass.ms) + " ms";
}

bool WorldHider::Start(Unreal& unreal, uintptr_t world, const Log& log) {
    if (!world || !Prepare(unreal, log)) return true;  // nothing to hide, or no means to: nothing to wait for
    // another world, or a first look left half way (the player left the world and no step of it was made): from the start
    if (world_ != world || (first_ && GetTickCount64() - firstAt_ > 2000)) hidden_.clear(), done_.clear(), first_ = 0, looks_ = 0;
    else if (first_ == 0 && !hidden_.empty()) return true;
    if (first_ == 0) {
        world_ = world;
        // the actors first and then their parts: a part comes before its actor in the engine's array as often as after it
        first_ = kActors;
        at_ = 0;
        seen_ = unreal.ObjectCount();
        pass_ = Pass{};
        frames_ = 0;
        firstMs_ = GetTickCount64();
        firstLongest_ = 0;
    }
    frames_++;
    const ULONGLONG start = firstAt_ = GetTickCount64();
    do {
        at_ = unreal.VisitObjects(at_, kFirstSlice, [&](uintptr_t object) { Look(unreal, object, first_, pass_); });
        if (at_ == 0) first_ = first_ == kActors ? kParts : 0;
    } while (first_ != 0 && GetTickCount64() - start < kFirstFrame);
    firstLongest_ = std::max(firstLongest_, GetTickCount64() - start);
    if (first_ != 0) return false;
    pass_.ms = GetTickCount64() - firstMs_;
    looking_ = false;
    nextCount_ = GetTickCount64() + kCountEvery;
    nextLook_ = GetTickCount64() + kLookEvery;
    log("world: the game's world: " + Line(pass_) + " over " + std::to_string(frames_) + " frames, the longest " +
        std::to_string(firstLongest_) + " ms");
    return true;
}

void WorldHider::Stop() {
    world_ = 0;
    first_ = 0;
    looking_ = false;
    hidden_.clear();
    done_.clear();
}

void WorldHider::Tick(Unreal& unreal, uintptr_t world, const Log& log) {
    if (!world_) return;
    if (first_) {
        if (world != world_) Stop();
        return;  // Start goes on
    }
    if (world != world_) {
        log("world: another world: the game's world is no longer kept hidden");
        return Stop();
    }
    const ULONGLONG now = GetTickCount64();
    if (!looking_) {
        if (now < nextCount_) return;
        nextCount_ = now + kCountEvery;
        const int32_t count = unreal.ObjectCount();
        if (std::abs(count - seen_) < kChanged && now < nextLook_) return;
        looking_ = true;
        at_ = 0;
        seen_ = count;
        pass_ = Pass{};
        frames_ = 0;
    }
    frames_++;
    const ULONGLONG start = GetTickCount64();
    at_ = unreal.VisitObjects(at_, kSlice, [&](uintptr_t object) { Look(unreal, object, kActors | kParts, pass_); });
    pass_.ms += GetTickCount64() - start;
    if (at_) return;
    looking_ = false;
    // something was hidden: once more right away, for the parts that came before their actor
    nextLook_ = pass_.hidden ? now : now + kLookEvery;
    if (pass_.hidden || pass_.ground || pass_.plants || pass_.sounds || looks_++ < 3)
        log("world: another look over " + std::to_string(seen_) + " objects in " + std::to_string(frames_) + " frames: " + Line(pass_));
}

void WorldHider::Order(Unreal& unreal, uintptr_t world, const std::string& name, const Log& log) {
    if (name == "hide") {
        Stop();  // everything is looked over again
        while (!Start(unreal, world, log)) {}
        return;
    }
    if (name == "stop") {
        Stop();
        return log("world: no longer kept hidden (what is hidden stays hidden)");
    }
    if (name == "status") {
        std::map<std::string, int> left, runtime;
        size_t loaded = 0, made = 0;
        unreal.VisitObjects(0, INT_MAX, [&](uintptr_t actor) {
            const uint32_t flags = unreal.ObjectFlags(actor);
            if ((flags & kClassDefault) || KindOf(unreal, unreal.ClassOf(actor)) != Kind::Actor) return;
            if (!(flags & kWasLoaded)) {
                made++;
                const std::string cls = unreal.ClassName(actor);
                if (!Keeps(cls) && !hidden_.count(actor)) runtime[cls]++;
                return;
            }
            loaded++;
            const std::string cls = unreal.ClassName(actor);
            if (!hidden_.count(actor)) left[(Keeps(cls) ? "kept " : "") + cls]++;
        });
        std::string line;
        for (const auto& [cls, n] : left) line += " " + cls + "=" + std::to_string(n);
        std::string other;
        for (const auto& [cls, n] : runtime) other += " " + cls + "=" + std::to_string(n);
        return log("world: " + std::to_string(loaded) + " actors of the levels, " + std::to_string(made) + " made at run time; " +
                   std::to_string(hidden_.size()) + " hidden; not hidden:" + (line.empty() ? std::string(" none") : line) +
                   "; made at run time, not of the kept kinds:" + (other.empty() ? std::string(" none") : other));
    }
    log("order world." + name + " is not known (hide, stop, status)");
}

}  // namespace mdmp::game
