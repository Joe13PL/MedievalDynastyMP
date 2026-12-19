#include "buildings.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

namespace mdmp::game {
namespace {

constexpr uint8_t kAlwaysSpawn = 1;       // ESpawnActorCollisionHandlingMethod::AlwaysSpawn
constexpr uint64_t kSpawnEveryMs = 150;   // a village of them is built over a few seconds, not in one frame
constexpr uint64_t kSettleMs = 10000;     // the doors the game puts on a new building may come a little later
constexpr uint64_t kSettleEveryMs = 500;
constexpr int kLimit = 100000;
// ECollisionChannel of the game's own trace channel "Landscape" (its trace type 7), which leads the furniture ghost
constexpr uint8_t kLandscapeChannel = 20;
constexpr uint8_t kBlock = 2;
constexpr float kFloorsWithin = 3000;       // cm around the character: the parts that stop the furniture ghost
constexpr float kFloorsAgain = 1000;        // cm walked before they are looked for again
constexpr uint64_t kFloorsEveryMs = 2000;   // ... at most this often
constexpr float kPi = 3.14159265358979f;

struct Transform {  // FTransform
    float rotation[4];
    float translation[4];
    float scale[4];
};
struct RowHandle {  // FDataTableRowHandle
    uintptr_t table;
    uint64_t row;
};

// why the game's ghost says no (E_BuildingWarningType, by its values)
const char* const kWhy[] = {"szukam miejsca", "strefa zakazana", "przeszkoda", "teren",        "woda",
                            "zbyt nierówny teren", "jaskinia",   "koszt",      "za duże",      "za niskie",
                            "ulepszenie",     "poza mapą",       "limit pułapek", "limit budynków", "limit filarów",
                            "limit tablic"};

bool ReadVector(Unreal& unreal, uintptr_t object, const char* property, float* out) {
    const int32_t at = object ? unreal.PropertyOffset(object, property) : -1;
    return at >= 0 && unreal.Read(object + at, out, 3 * sizeof(float));
}

}  // namespace

const char* WhyNot(uint8_t warning) { return warning < std::size(kWhy) ? kWhy[warning] : "nie wolno"; }

bool WorldBuildings::Prepare(Unreal& unreal, const Log& log) {
    if (prepared_ || !preparable_) return prepared_;
    std::string why;
    const auto found = unreal.FindObjects({{"Default__GameplayStatics", "/Script/Engine"},
                                           {"BeginDeferredActorSpawnFromClass", "GameplayStatics"},
                                           {"FinishSpawningActor", "GameplayStatics"}});
    begin_ = unreal.Describe(found[1]);
    finish_ = unreal.Describe(found[2]);
    statics_ = found[0];
    if (!data_.Prepare(unreal, &why) || !statics_ || !begin_.object || !finish_.object) {
        preparable_ = false;
        log("buildings: the game has no way to make them" + (why.empty() ? std::string() : ": " + why));
        return false;
    }
    prepared_ = true;
    return true;
}

void WorldBuildings::Forget() {
    standing_.clear();
    failed_.clear();
    revision_ = 0;
    placing_.clear();
    flags_ = 0;
    ghost_ = ObjectRef{};
    floors_.clear();  // they went with the world
    hint_.clear();
    limits_.clear();  // they went with the world
    data_.Forget();
}

bool WorldBuildings::Call0(Unreal& unreal, uintptr_t object, const char* function) {
    const Function description = unreal.Describe(unreal.FindFunction(object, function));
    Call call(description);
    return call.Valid() && unreal.Invoke(object, call);
}

void WorldBuildings::Show(Unreal& unreal, uintptr_t actor, bool shown) {
    const Function hide = unreal.Describe(unreal.FindFunction(actor, "SetActorHiddenInGame"));
    Call unseen(hide);
    unseen.Set("bNewHidden", !shown);
    if (unseen.Valid()) unreal.Invoke(actor, unseen);
    const Function collide = unreal.Describe(unreal.FindFunction(actor, "SetActorEnableCollision"));
    Call solid(collide);
    solid.Set("bNewActorEnableCollision", shown);
    if (solid.Valid()) unreal.Invoke(actor, solid);
}

std::vector<uintptr_t> WorldBuildings::Attached(Unreal& unreal, uintptr_t module) const {
    std::vector<uintptr_t> actors;
    std::vector<uintptr_t> components{unreal.Member(module, "RootComponent")};
    for (size_t i = 0; i < components.size() && i < 256; i++) {
        const uintptr_t component = components[i];
        const int32_t at = component ? unreal.PropertyOffset(component, "AttachChildren") : -1;
        if (at < 0) continue;
        const uintptr_t data = unreal.Pointer(component + at);
        int32_t count = 0;
        unreal.Read(component + at + 8, &count, sizeof(count));
        for (int32_t k = 0; data && k < std::clamp(count, 0, 64); k++) {
            const uintptr_t child = unreal.Pointer(data + 8 * static_cast<uintptr_t>(k));
            if (!child) continue;
            const uintptr_t owner = unreal.Pointer(child + 0x20);  // UObject's outer: the component's actor
            if (owner && owner != module && std::find(actors.begin(), actors.end(), owner) == actors.end() &&
                unreal.FindFunction(owner, "SetActorHiddenInGame"))
                actors.push_back(owner);
            components.push_back(child);
        }
    }
    return actors;
}

void WorldBuildings::Apply(Unreal& unreal, const Standing& standing) {
    const uintptr_t actor = standing.actor.object;
    const uint64_t built = standing.building.built;
    const auto module = [&](uintptr_t one, bool shown) {
        if (!one) return;
        Show(unreal, one, shown);
        for (const uintptr_t hung : Attached(unreal, one)) Show(unreal, hung, shown);
    };
    module(unreal.Member(actor, "BuildingBaseModule"), true);  // the foundation marks the building site
    module(unreal.Member(actor, "BuildingFrameModule"), (built & SkeletonBit()) != 0);
    const int32_t at = unreal.PropertyOffset(actor, "BuildingModules");
    if (at < 0) return;
    const uintptr_t data = unreal.Pointer(actor + at);
    int32_t count = 0;
    unreal.Read(actor + at + 8, &count, sizeof(count));
    for (int32_t i = 0; data && i < std::clamp(count, 0, kMaxBuildingSocket + 1); i++) {
        const uintptr_t one = unreal.Pointer(data + 8 * static_cast<uintptr_t>(i));
        const int32_t socketAt = one ? unreal.PropertyOffset(one, "SocketID") : -1;
        int32_t socket = i;
        if (socketAt >= 0) unreal.Read(one + socketAt, &socket, sizeof(socket));
        module(one, (built & SocketBit(socket)) != 0);
    }
}

uintptr_t WorldBuildings::Begin(Unreal& unreal, const PlayerObjects& objects, uintptr_t actorClass, const Building& b,
                                const std::function<void(uintptr_t actor)>& settings) {
    const float turn = b.yaw * kPi / 180;
    const Transform where{{0, 0, std::sin(turn / 2), std::cos(turn / 2)}, {b.x, b.y, b.z, 0}, {1, 1, 1, 0}};
    Call begin(begin_);
    begin.Set("WorldContextObject", objects.world).Set("ActorClass", actorClass).Set("SpawnTransform", where)
        .Set("CollisionHandlingOverride", kAlwaysSpawn);
    if (!unreal.Invoke(statics_, begin)) return 0;
    const uintptr_t actor = begin.Get<uintptr_t>("ReturnValue");
    if (!actor) return 0;
    settings(actor);
    const uint8_t players = 0;  // Ownership 0 is the player's, which is in none of the game's lists when made this way
    if (const int32_t at = unreal.PropertyOffset(actor, "Ownership"); at >= 0) unreal.Write(actor + at, &players, 1);
    Call finish(finish_);
    finish.Set("Actor", actor).Set("SpawnTransform", where);
    return unreal.Invoke(statics_, finish) ? actor : 0;
}

bool WorldBuildings::Spawn(Unreal& unreal, const PlayerObjects& objects, Standing& standing, const Log& log) {
    const Building& b = standing.building;
    if (b.furniture) return SpawnPiece(unreal, objects, standing, log);
    const uintptr_t actorClass = data_.BuildingClass(unreal, b.row);
    if (!actorClass) {
        log("building " + std::to_string(b.id) + ": the game has no building '" + b.row + "'");
        return false;
    }
    // as the game's own villages' buildings: built from the start, no ghost; its trees are the server's to clear
    // (rp_gathering), nothing of the game destroys it (docs/plan-v2.md, N8)
    bool set = true;
    const uintptr_t actor = Begin(unreal, objects, actorClass, b, [&](uintptr_t one) {
        set = unreal.SetBool(one, "BuildAtTheBeginning", true) && unreal.SetBool(one, "Ghost", false) &&
              unreal.SetBool(one, "IgnoreFoliageRemoval", true) && unreal.SetBool(one, "Destroyable", false);
    });
    if (!actor) return false;
    standing.actor = unreal.Reference(actor);
    if (!set) log("building " + std::to_string(b.id) + ": not every setting of the game's could be written");
    Apply(unreal, standing);
    const uint64_t now = GetTickCount64();
    standing.settleUntil = now + kSettleMs;
    standing.settledAt = now;
    log("building " + std::to_string(b.id) + ": " + b.row + " stands");
    return true;
}

bool WorldBuildings::SpawnPiece(Unreal& unreal, const PlayerObjects& objects, Standing& standing, const Log& log) {
    const Building& b = standing.building;
    const std::string what = "furniture " + std::to_string(b.id) + ": ";
    const uintptr_t actorClass = data_.FurnitureClass(unreal, b.row);
    const uintptr_t table = data_.FurnitureTable(unreal);
    const uint64_t name = data_.MakeName(unreal, b.row);
    if (!actorClass || !table || !name) {
        log(what + "the game has no furniture '" + b.row + "'");
        return false;
    }
    bool set = true;
    const uintptr_t actor = Begin(unreal, objects, actorClass, b, [&](uintptr_t one) {
        set = unreal.SetBool(one, "BuildAtTheBeginning", true) && unreal.SetBool(one, "Ghost", false);
        // which row of the table it is, before the game reads it: some classes serve several rows
        const RowHandle handle{table, name};
        const int32_t at = unreal.PropertyOffset(one, "Furniture");
        set = at >= 0 && unreal.Write(one + at, &handle, sizeof(handle)) && set;
    });
    if (!actor) return false;
    standing.actor = unreal.Reference(actor);
    // a piece looks as a white model until the game ends its ghost
    if (!Call0(unreal, actor, "DisableGhost")) log(what + "it keeps the looks of a ghost");
    if (!set) log(what + "not every setting of the game's could be written");
    standing.settleUntil = standing.settledAt = 0;
    log(what + b.row + " stands");
    return true;
}

void WorldBuildings::Remove(Unreal& unreal, Standing& standing, const Log& log) {
    if (!unreal.Alive(standing.actor)) return;
    const uintptr_t actor = standing.actor.object;
    if (standing.building.furniture) {
        for (const uintptr_t hung : Attached(unreal, actor)) Call0(unreal, hung, "K2_DestroyActor");
        if (!Call0(unreal, actor, "K2_DestroyActor"))
            log("furniture " + std::to_string(standing.building.id) + ": it stays");
        return;
    }
    std::vector<uintptr_t> modules{unreal.Member(actor, "BuildingBaseModule"), unreal.Member(actor, "BuildingFrameModule")};
    if (const int32_t at = unreal.PropertyOffset(actor, "BuildingModules"); at >= 0) {
        const uintptr_t data = unreal.Pointer(actor + at);
        int32_t count = 0;
        unreal.Read(actor + at + 8, &count, sizeof(count));
        for (int32_t i = 0; data && i < std::clamp(count, 0, 256); i++)
            modules.push_back(unreal.Pointer(data + 8 * static_cast<uintptr_t>(i)));
    }
    // what hangs on the modules is destroyed first: destroying the building alone leaves its doors standing
    for (const uintptr_t module : modules)
        if (module)
            for (const uintptr_t hung : Attached(unreal, module)) Call0(unreal, hung, "K2_DestroyActor");
    if (!Call0(unreal, actor, "K2_DestroyActor")) log("building " + std::to_string(standing.building.id) + ": it stays");
}

void WorldBuildings::Tick(Unreal& unreal, const PlayerObjects& objects, const std::map<uint32_t, Building>& wanted,
                          uint32_t revision, const Log& log) {
    if (objects.world != world_) {
        Forget();
        world_ = objects.world;
    }
    if (wanted.empty() && standing_.empty()) return;
    if (!Prepare(unreal, log)) return;
    if (revision != revision_) {
        revision_ = revision;
        failed_.clear();
        for (auto it = standing_.begin(); it != standing_.end();) {
            const auto one = wanted.find(it->first);
            // gone, or no more the same building (another kind or place): it is built again
            if (one == wanted.end() || one->second.furniture != it->second.building.furniture ||
                one->second.row != it->second.building.row || one->second.x != it->second.building.x ||
                one->second.y != it->second.building.y || one->second.z != it->second.building.z ||
                one->second.yaw != it->second.building.yaw) {
                Remove(unreal, it->second, log);
                it = standing_.erase(it);
                continue;
            }
            if (one->second.built != it->second.building.built) {
                it->second.building.built = one->second.built;
                if (unreal.Alive(it->second.actor)) Apply(unreal, it->second);
                const uint64_t now = GetTickCount64();
                it->second.settleUntil = now + kSettleMs;
                it->second.settledAt = now;
            }
            ++it;
        }
    }
    const uint64_t now = GetTickCount64();
    for (auto& [id, standing] : standing_) {
        if (now >= standing.settleUntil || now - standing.settledAt < kSettleEveryMs) continue;
        standing.settledAt = now;
        if (unreal.Alive(standing.actor)) Apply(unreal, standing);
    }
    if (now < nextSpawn_) return;
    for (const auto& [id, building] : wanted) {
        const auto found = standing_.find(id);
        if (found != standing_.end() && unreal.Alive(found->second.actor)) continue;
        if (std::find(failed_.begin(), failed_.end(), id) != failed_.end()) continue;
        Standing standing;
        standing.building = building;
        if (Spawn(unreal, objects, standing, log))
            standing_[id] = standing;
        else
            failed_.push_back(id);
        nextSpawn_ = now + kSpawnEveryMs;
        break;  // one at a time
    }
}

// ---- placing with the game's ghost ----

uintptr_t WorldBuildings::Ghost(Unreal& unreal, const PlayerObjects& objects) const {
    const uintptr_t component = objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
    return component ? unreal.Member(component, (flags_ & kPlaceFurniture) ? "Ghost_Furniture" : "Ghost_Building") : 0;
}

bool WorldBuildings::SetPieceGhost(Unreal& unreal, uintptr_t ghost, const std::string& row, const Log& log) {
    const uintptr_t data = unreal.FieldOf(unreal.Pointer(ghost + 0x10), "FurnitureData");  // 0x10: UObject's class
    const uintptr_t kind = data ? unreal.FieldStruct(data) : 0;
    const uintptr_t resources = kind ? unreal.FieldOf(kind, "Resources") : 0;
    const uintptr_t terrain = kind ? unreal.FieldOf(kind, "PlacementOnLandscape") : 0;
    const uintptr_t angle = kind ? unreal.FieldOf(kind, "MaxPlacementAngle") : 0;
    if (!resources || !terrain || !angle) {
        log("placing " + row + ": the ghost's rules cannot be found");
        return false;
    }
    const uintptr_t at = ghost + unreal.FieldOffset(data);
    // the ghost's own copy of its row: no materials, so the game asks none of its own inventory
    const uintptr_t count = at + unreal.FieldOffset(resources) + 8;
    int32_t many = -1;
    unreal.Read(count, &many, sizeof(many));
    const int32_t none = 0;
    bool done = many >= 0 && many < 100 && unreal.Write(count, &none, sizeof(none));
    // on the terrain only, as the server says
    const uint8_t only = (flags_ & kPlaceTerrainOnly) ? 1 : 0;
    done = unreal.Write(at + unreal.FieldOffset(terrain), &only, 1) && done;
    // how steep a place the server's row takes
    int32_t size = 0;
    float most = 0;
    const uintptr_t asked = data_.FurnitureValue(unreal, row, "MaxPlacementAngle", &size);
    if (asked && size == 4 && unreal.Read(asked, &most, 4) && most > 0 && most <= 180)
        done = unreal.Write(at + unreal.FieldOffset(angle), &most, 4) && done;
    if (!done) log("placing " + row + ": the ghost's rules cannot all be written");
    return done;
}

void WorldBuildings::CloseFloors(Unreal& unreal) {
    for (const Changed& one : floors_) {
        if (!unreal.Alive(one.mesh)) continue;
        const Function put = unreal.Describe(unreal.FindFunction(one.mesh.object, "SetCollisionResponseToChannel"));
        Call call(put);
        call.Set("Channel", one.channel).Set("NewResponse", one.before);
        if (call.Valid()) unreal.Invoke(one.mesh.object, call);
    }
    floors_.clear();
    floorsAt_ = 0;
}

void WorldBuildings::Answers(Unreal& unreal, uintptr_t mesh, uint8_t channel, uint8_t response) {
    if (std::any_of(floors_.begin(), floors_.end(),
                    [&](const Changed& one) { return one.mesh.object == mesh && one.channel == channel; }))
        return;
    const Function get = unreal.Describe(unreal.FindFunction(mesh, "GetCollisionResponseToChannel"));
    const Function put = unreal.Describe(unreal.FindFunction(mesh, "SetCollisionResponseToChannel"));
    Call asked(get);
    asked.Set("Channel", channel);
    if (!asked.Valid() || !unreal.Invoke(mesh, asked)) return;
    const uint8_t before = asked.Get<uint8_t>("ReturnValue");
    if (before == response) return;
    Call call(put);
    call.Set("Channel", channel).Set("NewResponse", response);
    if (call.Valid() && unreal.Invoke(mesh, call)) floors_.push_back({unreal.Reference(mesh), channel, before});
}

void WorldBuildings::OpenFloors(Unreal& unreal, const LocalPlayer& player, const Log& log) {
    const uint64_t now = GetTickCount64();
    // looked for again when the character has walked on, or a building changed: a pass over all the game's objects
    if (floorsAt_ && (now - floorsAt_ < kFloorsEveryMs ||
                      (std::hypot(player.x - floorsX_, player.y - floorsY_) < kFloorsAgain && floorsRevision_ == revision_)))
        return;
    const size_t before = floors_.size();
    Function where;
    for (const uintptr_t module : unreal.FindSubclassInstances("BP_MasterBuildModule_C")) {
        const uintptr_t mesh = unreal.Member(module, "BuildingModuleMesh");
        if (!mesh) continue;
        const uintptr_t location = unreal.FindFunction(module, "K2_GetActorLocation");
        if (where.object != location) where = unreal.Describe(location);
        Call stand(where);
        if (!stand.Valid() || !unreal.Invoke(module, stand)) continue;
        struct Place3 {
            float x, y, z;
        };
        const Place3 at = stand.Get<Place3>("ReturnValue");
        if (std::hypot(at.x - player.x, at.y - player.y) > kFloorsWithin) continue;
        Answers(unreal, mesh, kLandscapeChannel, kBlock);
    }
    floorsAt_ = now;
    floorsX_ = player.x;
    floorsY_ = player.y;
    floorsRevision_ = revision_;
    if (floors_.size() != before)
        log("placing furniture: " + std::to_string(floors_.size()) + " parts of buildings stop its ghost's line");
}

bool WorldBuildings::StartPieceGhost(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects,
                                     const std::string& row, const Log& log) {
    const uintptr_t component = objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
    const uintptr_t table = data_.FurnitureTable(unreal);
    const uint64_t name = data_.MakeName(unreal, row);
    if (!component || !table || !name || !data_.FurnitureClass(unreal, row)) {
        log("placing: the game cannot place the furniture '" + row + "'");
        return false;
    }
    OpenFloors(unreal, player, log);
    const Function spawn = unreal.Describe(unreal.FindFunction(component, "SpawnFurnitureGhost"));
    Call call(spawn);
    call.Set("FurnitureType", RowHandle{table, name}).Set("Continue", false);
    const bool done = call.Valid() && unreal.Invoke(component, call) && Ghost(unreal, objects);
    log("placing furniture " + row + (done ? ": the game's ghost" : ": the game made no ghost"));
    return done;
}

void WorldBuildings::Limit(Unreal& unreal, bool raise, const Log& log) {
    if (!raise) {
        for (const auto& [address, before] : limits_) unreal.Write(address, &before, sizeof(before));
        limits_.clear();
        return;
    }
    const auto managers = unreal.FindInstances("BP_VillageManager_C");
    if (managers.empty()) return log("placing: the game has no village manager here");
    const uintptr_t manager = managers.front();
    for (const char* stage : {"UnlockedVillageStage", "CurrentVillageStage"}) {
        const uintptr_t field = unreal.FieldOf(unreal.Pointer(manager + 0x10), stage);  // 0x10: UObject's class
        const uintptr_t inner = field ? unreal.FieldOf(unreal.FieldStruct(field), "BuildingLimit") : 0;
        const int32_t outer = field ? unreal.FieldOffset(field) : -1, within = inner ? unreal.FieldOffset(inner) : -1;
        if (outer < 0 || within < 0 || unreal.FieldSize(inner) != 4) continue;
        const uintptr_t address = manager + outer + within;
        int32_t before = 0;
        if (!unreal.Read(address, &before, sizeof(before))) continue;
        const int32_t many = kLimit;
        if (unreal.Write(address, &many, sizeof(many))) limits_.emplace_back(address, before);
    }
}

bool WorldBuildings::StartGhost(Unreal& unreal, const PlayerObjects& objects, const std::string& row, const Log& log) {
    const uintptr_t component = objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
    const uintptr_t table = data_.BuildingTable(unreal);
    const uint64_t name = data_.MakeName(unreal, row);
    if (!component || !table || !name || !data_.BuildingClass(unreal, row)) {
        log("placing: the game cannot place '" + row + "'");
        return false;
    }
    Limit(unreal, true, log);
    const Function spawn = unreal.Describe(unreal.FindFunction(component, "SpawnBuildingGhost"));
    Call call(spawn);
    call.Set("BuildingType", RowHandle{table, name}).Set("OverrideHousePreset", -1);
    const bool done = call.Valid() && unreal.Invoke(component, call) && Ghost(unreal, objects);
    log("placing " + row + (done ? ": the game's ghost" : ": the game made no ghost"));
    if (!done) Limit(unreal, false, log);
    return done;
}

void WorldBuildings::EndGhost(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const bool furniture = (flags_ & kPlaceFurniture) != 0;
    CloseFloors(unreal);
    ghost_ = ObjectRef{};
    if (objects.pawn) {
        if (Ghost(unreal, objects))
            Call0(unreal, objects.pawn, furniture ? "DestroyFurnitureGhostServer" : "DestroyBuildingGhostServer");
        const Function mode = unreal.Describe(unreal.FindFunction(objects.pawn, "SetInBuildingMode"));
        Call off(mode);
        off.Set("Active", false);
        if (off.Valid()) unreal.Invoke(objects.pawn, off);
    }
    Limit(unreal, false, log);
}

std::optional<PlaceAnswer> WorldBuildings::Place(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects,
                                                 const std::string& row, uint8_t flags, uint32_t request,
                                                 const PlaceKeys& keys, const Log& log) {
    if (request != request_) {  // another asking (or none any more): what was being placed ends without an answer
        request_ = request;
        if (!placing_.empty()) EndGhost(unreal, objects, log);
        placing_.clear();
        hint_.clear();
        if (!row.empty() && Prepare(unreal, log)) {
            flags_ = flags;
            const bool started = (flags & kPlaceFurniture) ? StartPieceGhost(unreal, player, objects, row, log)
                                                           : StartGhost(unreal, objects, row, log);
            if (!started) {
                EndGhost(unreal, objects, log);
                PlaceAnswer none;
                none.row = row;
                return none;  // given up: the server hears it
            }
            placing_ = row;
        }
        return std::nullopt;  // the keys pressed before the ghost was there are not its
    }
    if (placing_.empty()) return std::nullopt;
    PlaceAnswer answer;
    answer.row = placing_;
    const uintptr_t ghost = Ghost(unreal, objects);
    if (!ghost || keys.cancel) {  // given up, or the game ended it itself
        EndGhost(unreal, objects, log);
        placing_.clear();
        hint_.clear();
        return answer;
    }
    const bool furniture = (flags_ & kPlaceFurniture) != 0;
    if (furniture) {
        OpenFloors(unreal, player, log);
        if (!unreal.Alive(ghost_) || ghost_.object != ghost) {
            if (!SetPieceGhost(unreal, ghost, placing_, log)) {
                EndGhost(unreal, objects, log);
                placing_.clear();
                hint_.clear();
                return answer;
            }
            ghost_ = unreal.Reference(ghost);
            return std::nullopt;  // what the game says of it before its rules were written does not count
        }
    }
    if (keys.turns) {
        const char* const turning = furniture ? "Rotation" : "BuildingRotation";
        float turned = 0;
        if (unreal.GetFloat(ghost, turning, &turned))
            unreal.SetFloat(ghost, turning, std::fmod(turned + keys.turns * kTurnStep, 360.0f));
    }
    bool allowed = false;
    unreal.GetBool(ghost, "Placeable", &allowed);
    uint8_t warning = 0;
    if (const int32_t at = unreal.PropertyOffset(ghost, "BuildingWarningType"); at >= 0) unreal.Read(ghost + at, &warning, 1);
    hint_ = allowed ? std::string("[Enter] Postaw  ·  [R] Obróć  ·  [Backspace] Anuluj")
                    : "Tu nie można: " + std::string(WhyNot(warning)) +
                          "  ·  [R] Obróć  ·  [Backspace] Anuluj";
    if (!keys.confirm || !allowed) return std::nullopt;
    // where the ghost stands: its actor, and what the game moved its parts by to fit the ground (BuildingParent)
    float place[3]{}, turn[3]{}, offset[3]{};
    const uintptr_t root = unreal.Member(ghost, "RootComponent");
    if (!ReadVector(unreal, root, "RelativeLocation", place) || !ReadVector(unreal, root, "RelativeRotation", turn))
        return std::nullopt;
    if (!furniture) ReadVector(unreal, unreal.Member(ghost, "BuildingParent"), "RelativeLocation", offset);
    const float yaw = turn[1] * kPi / 180;
    answer.confirmed = true;
    answer.x = place[0] + offset[0] * std::cos(yaw) - offset[1] * std::sin(yaw);
    answer.y = place[1] + offset[0] * std::sin(yaw) + offset[1] * std::cos(yaw);
    answer.z = place[2] + offset[2];
    answer.yaw = turn[1];
    log("placing " + placing_ + ": at " + std::to_string(std::lround(answer.x)) + " " +
        std::to_string(std::lround(answer.y)) + " " + std::to_string(std::lround(answer.z)) + ", moved " +
        std::to_string(std::lround(offset[2])) + " cm by the ground, " +
        std::to_string(std::lround(std::hypot(answer.x - player.x, answer.y - player.y))) + " cm from the character");
    EndGhost(unreal, objects, log);
    placing_.clear();
    hint_.clear();
    return answer;
}

bool WorldBuildings::Owns(uintptr_t actor) const {
    for (const auto& [id, standing] : standing_)
        if (standing.actor.object == actor) return true;
    return false;
}

}  // namespace mdmp::game
