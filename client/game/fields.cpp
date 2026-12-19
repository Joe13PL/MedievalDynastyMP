#include "fields.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace mdmp::game {
namespace {

constexpr uint8_t kAlwaysSpawn = 1;       // ESpawnActorCollisionHandlingMethod::AlwaysSpawn
// the game's native struct FST_ChunkData (Medieval Dynasty 2.7.0.5): one square of a field
constexpr size_t kChunkSize = 0x68, kChunkCenter = 0x18, kChunkState = 0x25, kChunkStage = 0x26, kChunkSeed = 0x3C;
constexpr uint8_t kNotCleared = 0, kPloughed = 3;  // EChunkState, as FieldState has them too
constexpr uint64_t kSpawnEveryMs = 250;   // a village of fields is made over a few seconds
constexpr uint64_t kLookMs = 500;         // how often a field being made is looked at for its squares
constexpr uint64_t kSquaresWaitMs = 60000;  // the squares come a while after they are asked for
constexpr uint64_t kCheckEveryMs = 2000;  // what the game itself changed in a square is put back
constexpr float kAhead = 100;             // cm: the square the key is about is looked for this far ahead
constexpr float kFeet = 90;               // the middle of the character over the ground
constexpr float kHeightWithin = 500;
constexpr float kPi = 3.14159265358979f;

struct Transform {  // FTransform
    float rotation[4];
    float translation[4];
    float scale[4];
};
struct Array {  // TArray
    uintptr_t data = 0;
    int32_t count = 0, max = 0;
};
struct Vector {
    float x, y, z;
};

Array Chunks(Unreal& unreal, uintptr_t field) {
    Array list;
    const int32_t at = unreal.PropertyOffset(field, "ListOfChunks");
    if (at < 0 || !unreal.Read(field + at, &list, sizeof(list)) || !list.data || list.count < 0 || list.count > 5000 ||
        list.max < list.count)
        return {};
    return list;
}

bool ReadVector(Unreal& unreal, uintptr_t object, const char* property, Vector* out) {
    const int32_t at = object ? unreal.PropertyOffset(object, property) : -1;
    return at >= 0 && unreal.Read(object + at, out, sizeof(Vector)) && std::isfinite(out->x) && std::isfinite(out->y) &&
           std::isfinite(out->z);
}

bool SameGround(const Field& a, const Field& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.across == b.across && a.along == b.along;
}

}  // namespace

bool WorldFields::Prepare(Unreal& unreal, const Log& log) {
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
        log("fields: the game has no way to make them" + (why.empty() ? std::string() : ": " + why));
        return false;
    }
    prepared_ = true;
    return true;
}

void WorldFields::Forget() {
    systems_ = {};
    standing_.clear();
    failed_.clear();
    revision_ = 0;
    placing_.clear();
    first_ = false;
    hint_.clear();
    data_.Forget();
}

bool WorldFields::Ask(Unreal& unreal, uintptr_t object, const char* function, const std::vector<int64_t>& arguments) {
    std::string why;
    return unreal.CallByName(object, function, arguments, &why);
}

bool WorldFields::Spawn(Unreal& unreal, const PlayerObjects& objects, Standing& standing, const Log& log) {
    const Field& f = standing.field;
    const std::string what = "field " + std::to_string(f.id) + ": ";
    const uintptr_t actorClass = data_.LoadClass(unreal, "/Game/Blueprints/Fields/BP_Field");
    if (!actorClass) {
        log(what + "the game's field cannot be loaded");
        return false;
    }
    // along the world's axes, as the villages' fields stand; x, y: its corner with the least of both
    const Transform where{{0, 0, 0, 1}, {f.x, f.y, f.z, 0}, {1, 1, 1, 0}};
    Call begin(begin_);
    begin.Set("WorldContextObject", objects.world).Set("ActorClass", actorClass).Set("SpawnTransform", where)
        .Set("CollisionHandlingOverride", kAlwaysSpawn);
    if (!unreal.Invoke(statics_, begin)) return false;
    const uintptr_t actor = begin.Get<uintptr_t>("ReturnValue");
    if (!actor) return false;
    const float size[2] = {static_cast<float>(f.across * kFieldSquare), static_cast<float>(f.along * kFieldSquare)};
    const int32_t sizeAt = unreal.PropertyOffset(actor, "InitSize");
    bool set = unreal.SetBool(actor, "BuildAtTheBeginning", true) && sizeAt >= 0 &&
               unreal.Write(actor + sizeAt, size, sizeof(size));
    const uint8_t players = 0;
    if (const int32_t at = unreal.PropertyOffset(actor, "Ownership"); at >= 0) unreal.Write(actor + at, &players, 1);
    Call finish(finish_);
    finish.Set("Actor", actor).Set("SpawnTransform", where);
    if (!unreal.Invoke(statics_, finish)) return false;
    standing.actor = unreal.Reference(actor);
    standing.chunks.clear();
    if (!set) log(what + "not every setting of the game's could be written");
    // All of it in the same frame as the actor began: asked later, even by 150 ms, the game made no squares (2.7.0.5).
    // The systems manager is what the villages' fields have and a field made while the game runs lacks.
    if (!unreal.Alive(systems_)) {
        const auto found = unreal.FindInstances("BP_SystemsManager_C");
        systems_ = found.empty() ? ObjectRef{} : unreal.Reference(found.front());
    }
    const int32_t at = unreal.PropertyOffset(actor, "SystemsManagerReference");
    const uintptr_t systems = unreal.Alive(systems_) ? systems_.object : 0;
    if (!systems || at < 0 || !unreal.Write(actor + at, &systems, sizeof(systems)))
        log(what + "it cannot be linked to the game's systems");
    if (!Ask(unreal, actor, "CreateField", {0})) log(what + "CreateField refused");
    if (!Ask(unreal, actor, "CreateChunks", {1, 0})) log(what + "CreateChunks refused");
    standing.step = 1;
    standing.since = GetTickCount64();
    standing.next = standing.since + kLookMs;
    return true;
}

// The squares come a while after they are asked for.
void WorldFields::Grow(Unreal& unreal, Standing& standing, const Log& log) {
    const uint64_t now = GetTickCount64();
    if (standing.step != 1 || now < standing.next) return;
    const uintptr_t actor = standing.actor.object;
    const std::string what = "field " + std::to_string(standing.field.id) + ": ";
    const int32_t expected = standing.field.across * standing.field.along;
    const int32_t there = Chunks(unreal, actor).count;
    if (there == expected && Map(unreal, standing, log)) {
        Ask(unreal, actor, "DisableInspector");  // the game's own prompts of a field: the key is the server's
        standing.step = 2;
        standing.stale = true;
        log(what + std::to_string(standing.field.across) + " x " + std::to_string(standing.field.along) +
            " squares stand after " + std::to_string(now - standing.since) + " ms");
    } else if (now - standing.since > kSquaresWaitMs) {
        log(what + "its squares did not come (" + std::to_string(there) + " of " + std::to_string(expected) + ")");
        standing.step = 3;  // given up: it stays as it is
    } else {
        standing.next = now + kLookMs;
    }
}

// The game numbers its squares its own way: each is found by its middle.
bool WorldFields::Map(Unreal& unreal, Standing& standing, const Log& log) {
    const Field& f = standing.field;
    const Array list = Chunks(unreal, standing.actor.object);
    std::vector<Vector> middles(static_cast<size_t>(list.count));
    float left = 0, top = 0;
    for (int32_t i = 0; i < list.count; i++) {
        if (!unreal.Read(list.data + kChunkSize * i + kChunkCenter, &middles[i], sizeof(Vector))) return false;
        if (!i || middles[i].x < left) left = middles[i].x;
        if (!i || middles[i].y < top) top = middles[i].y;
    }
    std::vector<int> found(static_cast<size_t>(f.across) * f.along, -1);
    for (int32_t i = 0; i < list.count; i++) {
        const long a = std::lround((middles[i].x - left) / kFieldSquare), b = std::lround((middles[i].y - top) / kFieldSquare);
        if (a < 0 || a >= f.across || b < 0 || b >= f.along || found[a * f.along + b] >= 0) return false;
        found[a * f.along + b] = i;
    }
    if (std::any_of(found.begin(), found.end(), [](int one) { return one < 0; })) return false;
    standing.chunks = std::move(found);
    char text[96];
    std::snprintf(text, sizeof(text), "field %u: its first square is %.0f %.0f cm from where the server has it", f.id,
                  left - (f.x + kFieldSquare / 2.0f), top - (f.y + kFieldSquare / 2.0f));
    log(text);
    return true;
}

void WorldFields::Show(Unreal& unreal, Standing& standing, const Log& log) {
    const uintptr_t actor = standing.actor.object;
    const Array list = Chunks(unreal, actor);
    if (list.count != static_cast<int32_t>(standing.chunks.size())) {
        standing.step = 1;  // the game made its squares anew: they are looked for again
        standing.since = GetTickCount64();
        return;
    }
    int changed = 0;
    for (size_t s = 0; s < standing.chunks.size() && s < standing.field.squares.size(); s++) {
        const int32_t i = standing.chunks[s];
        const uintptr_t at = list.data + kChunkSize * i;
        uint8_t state = 0, stage = 0, seed = 0;
        if (!unreal.Read(at + kChunkState, &state, 1) || !unreal.Read(at + kChunkStage, &stage, 1) ||
            !unreal.Read(at + kChunkSeed, &seed, 1))
            continue;
        const FieldSquare& want = standing.field.squares[s];
        if (state == want.state && stage == want.stage && seed == want.seed) continue;
        const auto write = [&](uint8_t a, uint8_t b, uint8_t c) {
            unreal.Write(at + kChunkState, &a, 1);
            unreal.Write(at + kChunkStage, &b, 1);
            unreal.Write(at + kChunkSeed, &c, 1);
        };
        if (stage != 0 && want.stage == 0) {  // the plants go as ploughing takes them
            write(kPloughed, 0, 0);
            Ask(unreal, actor, "UpdateChunkInstances", {i, 0});
        }
        if (state >= kPloughed && want.state < kPloughed) {  // the ploughed ground goes as clearing takes it
            write(kNotCleared, 0, 0);
            Ask(unreal, actor, "UpdateChunkGround", {i});
        }
        write(want.state, want.stage, want.seed);
        if (!Ask(unreal, actor, "UpdateChunkGround", {i}) || !Ask(unreal, actor, "UpdateChunkInstances", {i, 0}))
            log("field " + std::to_string(standing.field.id) + ": a square cannot be drawn");
        changed++;
    }
    // A field has one model for each plant, of the stage it grows in; on a field made while the game runs it stays the
    // first stage's until this is asked for.
    if (changed && !Ask(unreal, actor, "UpdateMeshes"))
        log("field " + std::to_string(standing.field.id) + ": its plants cannot be given their stage");
    if (changed && standing.stale)
        log("field " + std::to_string(standing.field.id) + ": " + std::to_string(changed) + " squares shown");
    standing.stale = false;
}

void WorldFields::Remove(Unreal& unreal, Standing& standing, const Log& log) {
    if (!unreal.Alive(standing.actor)) return;
    const uintptr_t actor = standing.actor.object;
    // destroyed alone a field leaves its ploughed ground painted: every square is drawn as not cleared first
    const Array list = Chunks(unreal, actor);
    for (int32_t i = 0; i < list.count && i < kMaxFieldSide * kMaxFieldSide; i++) {
        const uintptr_t at = list.data + kChunkSize * i;
        const uint8_t none = 0;
        unreal.Write(at + kChunkState, &none, 1);
        unreal.Write(at + kChunkStage, &none, 1);
        unreal.Write(at + kChunkSeed, &none, 1);
        Ask(unreal, actor, "UpdateChunkInstances", {i, 0});
        Ask(unreal, actor, "UpdateChunkGround", {i});
    }
    if (!Ask(unreal, actor, "K2_DestroyActor")) log("field " + std::to_string(standing.field.id) + ": it stays");
}

void WorldFields::Tick(Unreal& unreal, const PlayerObjects& objects, const std::map<uint32_t, Field>& wanted,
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
        for (auto& [id, standing] : standing_) {
            const auto one = wanted.find(id);
            if (one == wanted.end() || !SameGround(one->second, standing.field)) continue;
            if (one->second.squares == standing.field.squares) continue;
            standing.field.squares = one->second.squares;
            standing.stale = true;
        }
    }
    const uint64_t now = GetTickCount64();
    const bool check = now - checkedAt_ >= kCheckEveryMs;
    if (check) checkedAt_ = now;
    for (auto it = standing_.begin(); it != standing_.end();) {
        Standing& standing = it->second;
        if (!unreal.Alive(standing.actor)) {
            it = standing_.erase(it);  // the game took it: made again below
            continue;
        }
        const auto one = wanted.find(it->first);
        const bool gone = one == wanted.end() || !SameGround(one->second, standing.field);
        // not while the game is still making its squares: they are waited for first
        if (gone && standing.step != 1) {
            Remove(unreal, standing, log);
            it = standing_.erase(it);
            continue;
        }
        if (standing.step == 1) Grow(unreal, standing, log);
        else if (standing.step == 2 && (standing.stale || check)) Show(unreal, standing, log);
        ++it;
    }
    if (now < nextSpawn_) return;
    for (const auto& [id, field] : wanted) {
        if (standing_.count(id)) continue;
        if (std::find(failed_.begin(), failed_.end(), id) != failed_.end()) continue;
        Standing standing;
        standing.field = field;
        if (Spawn(unreal, objects, standing, log))
            standing_[id] = std::move(standing);
        else
            failed_.push_back(id);
        nextSpawn_ = now + kSpawnEveryMs;
        break;  // one at a time
    }
}

WorldFields::Target WorldFields::At(const LocalPlayer& player, const std::map<uint32_t, Field>& fields,
                                    const std::array<std::string, kFieldStates>& prompts) {
    const float turn = player.yaw * kPi / 180;
    const float places[2][2] = {{player.x + std::cos(turn) * kAhead, player.y + std::sin(turn) * kAhead},
                                {player.x, player.y}};
    for (const auto& place : places) {
        for (const auto& [id, field] : fields) {
            if (std::abs(player.z - kFeet - field.z) > kHeightWithin) continue;
            const int square = SquareAt(field, place[0], place[1]);
            if (square < 0 || square >= static_cast<int>(field.squares.size())) continue;
            const uint8_t state = field.squares[square].state;
            if (state >= prompts.size() || prompts[state].empty()) continue;
            return {true, id, square, prompts[state]};
        }
    }
    return {};
}

// ---- marking out with the game's ghost ----

uintptr_t WorldFields::Ghost(Unreal& unreal, const PlayerObjects& objects) const {
    const uintptr_t component = objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
    return component ? unreal.Member(component, "Ghost_Field") : 0;
}

bool WorldFields::StartGhost(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const uintptr_t component = objects.pawn ? unreal.Member(objects.pawn, "BP_PlayerBuildingComponent") : 0;
    if (!component) return false;
    const Function spawn = unreal.Describe(unreal.FindFunction(component, "SpawnFieldGhost"));
    Call call(spawn);
    call.Set("FieldType", static_cast<uint8_t>(0));  // a field, not an orchard
    const bool done = call.Valid() && unreal.Invoke(component, call) && Ghost(unreal, objects);
    log(done ? "marking out a field: the game's ghost" : "marking out a field: the game made no ghost");
    return done;
}

void WorldFields::EndGhost(Unreal& unreal, const PlayerObjects& objects) {
    if (!objects.pawn) return;
    if (Ghost(unreal, objects)) Ask(unreal, objects.pawn, "DestroyFieldGhost_Server");
    const Function mode = unreal.Describe(unreal.FindFunction(objects.pawn, "SetInBuildingMode"));
    Call off(mode);
    off.Set("Active", false);
    if (off.Valid()) unreal.Invoke(objects.pawn, off);
}

std::optional<PlaceAnswer> WorldFields::Place(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects,
                                              const std::string& row, uint32_t request, const PlaceKeys& keys,
                                              const Log& log) {
    if (request != request_) {  // another asking (or none any more): what was being marked out ends without an answer
        request_ = request;
        if (!placing_.empty()) EndGhost(unreal, objects);
        placing_.clear();
        hint_.clear();
        if (row.empty()) return std::nullopt;
        if (!StartGhost(unreal, objects, log)) {
            EndGhost(unreal, objects);
            PlaceAnswer none;
            none.row = row;
            return none;  // given up: the server hears it
        }
        placing_ = row;
        first_ = false;
        said_.clear();
        return std::nullopt;  // the keys pressed before the ghost was there are not its
    }
    if (placing_.empty()) return std::nullopt;
    PlaceAnswer answer;
    answer.row = placing_;
    const auto end = [&] {
        EndGhost(unreal, objects);
        placing_.clear();
        hint_.clear();
    };
    const uintptr_t ghost = Ghost(unreal, objects);
    if (!ghost || keys.cancel) {  // given up, or the game ended it itself
        end();
        return answer;
    }
    bool allowed = false, firstSet = false;
    unreal.GetBool(ghost, "Placeable", &allowed);
    unreal.GetBool(ghost, "IsFirstCorner", &firstSet);
    uint8_t warning = 0;
    if (const int32_t at = unreal.PropertyOffset(ghost, "BuildingWarningType"); at >= 0) unreal.Read(ghost + at, &warning, 1);
    Vector aimed{};  // where the player points: the first corner is taken from it
    if (!ReadVector(unreal, ghost, "Location1", &aimed)) return std::nullopt;
    // The field the ghost draws is the game's own measure of it, on its grid of 50 cm: its squares along x and y, and
    // two corners across from each other (the first and third of its list).
    int32_t xs = 0, ys = 0;
    Vector one{}, other{};
    Array list;
    if (const int32_t at = unreal.PropertyOffset(ghost, "XSize"); at >= 0) unreal.Read(ghost + at, &xs, sizeof(xs));
    if (const int32_t at = unreal.PropertyOffset(ghost, "YSize"); at >= 0) unreal.Read(ghost + at, &ys, sizeof(ys));
    if (const int32_t at = unreal.PropertyOffset(ghost, "Corners"); at >= 0) unreal.Read(ghost + at, &list, sizeof(list));
    const bool cornered = first_ && list.data && list.count >= 3 && list.count <= 16 &&
                          unreal.Read(list.data, &one, sizeof(one)) &&
                          unreal.Read(list.data + 2 * sizeof(Vector), &other, sizeof(other)) &&
                          std::abs(std::abs(other.x - one.x) - xs * kFieldSquare) < 1 &&
                          std::abs(std::abs(other.y - one.y) - ys * kFieldSquare) < 1;
    const long across = cornered ? xs : 0, along = cornered ? ys : 0;
    {
        char text[220];
        std::snprintf(text, sizeof(text),
                      "marking out: placeable %d, warning %d, first corner %d (the game's flag %d), %d x %d squares%s, "
                      "corners %.0f %.0f - %.0f %.0f",
                      allowed, warning, first_, firstSet, xs, ys, cornered || !first_ ? "" : " (corners that do not fit)",
                      one.x, one.y, other.x, other.y);
        if (said_ != text) log(said_ = text);
    }
    const std::string no = std::string("Tu nie można: ") + WhyNot(warning);
    if (!first_) {
        hint_ = (allowed ? std::string("[Enter] Pierwszy róg pola") : no) + "  ·  [Backspace] Anuluj";
        if (!keys.confirm || !allowed) return std::nullopt;
        const Function set = unreal.Describe(unreal.FindFunction(ghost, "SetFirstCorner"));
        Call call(set);
        call.Set("Location", aimed).Set("load", false);
        if (!call.Valid() || !unreal.Invoke(ghost, call) || !unreal.SetBool(ghost, "IsFirstCorner", true)) {
            log("marking out: the first corner cannot be set");
            end();
            return answer;
        }
        first_ = true;
        return std::nullopt;
    }
    const bool sized = IsFieldSize(static_cast<int>(across), static_cast<int>(along));
    const long metres = std::lround(kFieldSquare) / 100;  // a square's side
    const std::string size = "Pole " + std::to_string(across * metres) + " × " + std::to_string(along * metres) + " m";
    const std::string least = std::to_string(kMinFieldSide * metres);
    if (!allowed) hint_ = size + "  ·  " + no + "  ·  [Backspace] Anuluj";
    else if (across > kMaxFieldSide || along > kMaxFieldSide) hint_ = size + "  ·  Za duże  ·  [Backspace] Anuluj";
    else if (!sized) hint_ = size + "  ·  Wskaż drugi róg (co najmniej " + least + " × " + least + " m)  ·  [Backspace] Anuluj";
    else hint_ = size + "  ·  [Enter] Wytycz  ·  [Backspace] Anuluj";
    if (!keys.confirm || !allowed || !sized) return std::nullopt;
    answer.confirmed = true;
    answer.x = std::min(one.x, other.x);
    answer.y = std::min(one.y, other.y);
    answer.z = one.z;  // the ground at the first corner
    answer.yaw = 0;
    answer.across = static_cast<int>(across);
    answer.along = static_cast<int>(along);
    log("marking out: " + std::to_string(across) + " x " + std::to_string(along) + " at " +
        std::to_string(std::lround(answer.x)) + " " + std::to_string(std::lround(answer.y)) + " " +
        std::to_string(std::lround(answer.z)) + ", " +
        std::to_string(std::lround(std::hypot(answer.x - player.x, answer.y - player.y))) + " cm from the character");
    end();
    return answer;
}

bool WorldFields::Owns(uintptr_t actor) const {
    for (const auto& [id, standing] : standing_)
        if (standing.actor.object == actor) return true;
    return false;
}

}  // namespace mdmp::game
