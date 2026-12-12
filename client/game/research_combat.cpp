// Research (CMake -DMDMP_RESEARCH=ON only): fighting with the game's weapons, for hits that the server decides
// (docs/plan-v2.md, N10). Orders in hooks.cfg:
//   do model.weapons          what each melee weapon of the game says of its hit (FST_WeaponDamage on the class's
//                             defaults: angle, damage, reach, the next target's share, the kind) and how many swings it has
//   do model.swing <k>        the held weapon's swing k (first person), as the work's swing plays it
//   do model.lmb <0|1>        the held weapon's own left button (LeftMouseInput), as the game's attack starts
//   do model.block <0|1>      the character's own block (SetBlocking_Event)
//   do model.hurt <d> <b>     what the character shows when hit: OnHitNotBlocked (b = 0) or OnHitBlocked (b = 1), d in tenths
//   do model.aswing <k>       every avatar plays the held weapon's swing k of the third person (its animation sequence)
//   do model.combos           every animation each weapon class, the character and its animation blueprint name (fields,
//                             arrays, structs and their arrays), then every loaded montage of fighting, numbered
//   do model.cload            loads each path of %LOCALAPPDATA%\MDMP\candidates.txt (under .../Animations/), says which
//                             exist and what they play, and adds the montages to the list
//   do model.aplay <n> [id]   every avatar (or only player id's) plays montage n's first part (its animation sequence);
//                             with an id the right hand's place in the body's own space is written every 50 ms
//   do model.cplay <n>        the character plays montage n of that list (PlayAnimMontage), to see what it is
#include "avatars.h"

#ifdef MDMP_RESEARCH
#include <windows.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <set>
#include <functional>

#include "swing_anim.h"

namespace mdmp::game {
namespace {
constexpr const char* kWeapons[] = {
    "Melee/BP_HoldableItem_Cudgel",        "Melee/BP_HoldableItem_CudgelSpiked",  "Melee/BP_HoldableItem_WoodenPike",
    "Melee/BP_HoldableItem_IronPike",      "Melee/BP_HoldableItem_IronKnife",     "Melee/BP_HoldableItem_IronBattleAxe",
    "Melee/BP_HoldableItem_IronDagger",    "Melee/BP_HoldableItem_BronzeSword",   "Melee/BP_HoldableItem_IronSword",
    "Melee/BP_HoldableItem_EliteSword",    "Melee/BP_HoldableItem_IronMace",      "Melee/BP_HoldableItem_IronPick",
    "Melee/BP_HoldableItem_IronAxe",       "Melee/BP_HoldableItem_StoneAxe",      "Range/BP_HoldableItem_Bow",
};
struct WeaponDamage {  // FST_WeaponDamage (0x18)
    float angle, damage, range, nextShare;
    uintptr_t kind;
};
static_assert(sizeof(WeaponDamage) == 0x18);

struct Array {
    uintptr_t data;
    int32_t num, max;
};
std::vector<ObjectRef> g_montages;  // model.combos's list, for model.cplay
struct Track {
    ObjectRef body;
    uint64_t until = 0, next = 0, started = 0;
} g_track;

bool IsAnimation(const std::string& kind) {
    return kind == "AnimMontage" || kind == "AnimSequence" || kind == "BlendSpace" || kind == "BlendSpace1D" ||
           kind == "AimOffsetBlendSpace" || kind == "AimOffsetBlendSpace1D";
}

float Length(Unreal& unreal, uintptr_t animation) {
    float length = 0;
    unreal.GetFloat(animation, "SequenceLength", &length);
    return length;
}

// Every animation the value at `base` of `structure` names: its object fields, its arrays of objects or structs, its
// structs, down to `depth`. `path` is where it is ("Field[2].Montage").
void Animations(Unreal& unreal, uintptr_t structure, uintptr_t base, const std::string& path, int depth,
                const std::function<void(uintptr_t, const std::string&)>& found) {
    if (!structure || !base || depth > 4) return;
    unreal.ForEachField(structure, true, [&](uintptr_t field) {
        const std::string type = unreal.FieldType(field);
        const int32_t at = unreal.FieldOffset(field);
        if (at < 0) return true;
        const std::string here = path + (path.empty() ? "" : ".") + unreal.FieldName(field);
        if (type == "ObjectProperty") {
            const uintptr_t object = unreal.Pointer(base + at);
            if (object && IsAnimation(unreal.ClassName(object))) found(object, here);
        } else if (type == "SoftObjectProperty") {
            const std::string name = unreal.NameAt(base + at + 0x10);
            if (name.find("AM_") != std::string::npos || name.find("Anim") != std::string::npos ||
                name.find("Combo") != std::string::npos)
                found(0, here + " -> " + name);
        } else if (type == "StructProperty") {
            Animations(unreal, unreal.FieldStruct(field), base + at, here, depth + 1, found);
        } else if (type == "ArrayProperty") {
            const uintptr_t item = unreal.FieldItem(field);
            const std::string itemType = item ? unreal.FieldType(item) : std::string();
            Array array{};
            if (!unreal.Read(base + at, &array, sizeof(array)) || !array.data || array.num <= 0 || array.num > 64) return true;
            const int32_t size = unreal.FieldSize(item);
            for (int32_t i = 0; i < array.num; i++) {
                const uintptr_t element = array.data + static_cast<uintptr_t>(i) * (size > 0 ? size : 8);
                const std::string one = here + "[" + std::to_string(i) + "]";
                if (itemType == "ObjectProperty") {
                    const uintptr_t object = unreal.Pointer(element);
                    if (object && IsAnimation(unreal.ClassName(object))) found(object, one);
                } else if (itemType == "StructProperty" && size > 0) {
                    Animations(unreal, unreal.FieldStruct(item), element, one, depth + 1, found);
                }
            }
        }
        return true;
    });
}

}  // namespace

void Avatars::ResearchCombat(Unreal& unreal, const PlayerObjects& objects, const std::string& name,
                             const std::vector<int64_t>& a, const Log& log) {
    const uintptr_t pawn = objects.pawn;
    if (!pawn) return log("combat: no character");
    const auto call = [&](uintptr_t on, const char* function, const std::function<void(Call&)>& set) -> Call {
        const Function description = unreal.Describe(unreal.FindFunction(on, function));
        Call c(description);
        if (!description.object) {
            log(std::string("combat: no function ") + function);
            return c;
        }
        std::string params;
        for (const auto& [n, p] : description.params) params += " " + n + ":" + p.type + "/" + std::to_string(p.size);
        if (set) set(c);
        const bool ok = c.Valid() && unreal.Invoke(on, c);
        log(std::string("combat: ") + function + " (" + params + " ) " + (ok ? "called" : "refused"));
        return c;
    };
    if (name == "weapons") {
        for (const char* path : kWeapons) {
            const std::string package = std::string("/Game/Blueprints/HoldableItems/") + path;
            const uintptr_t holdable = data_.LoadClass(unreal, package);
            const uintptr_t defaults = holdable ? unreal.Pointer(holdable + kClassDefaultObject) : 0;
            if (!defaults) {
                log(std::string("combat: ") + path + ": cannot be had");
                continue;
            }
            const int32_t at = unreal.PropertyOffset(defaults, "WeaponDamageData");
            WeaponDamage d{};
            std::string line = std::string("combat: ") + path + ":";
            if (at >= 0 && unreal.Read(defaults + at, &d, sizeof(d)))
                line += " angle " + std::to_string(d.angle) + " damage " + std::to_string(d.damage) + " reach " +
                        std::to_string(d.range) + " next " + std::to_string(d.nextShare) + " kind " +
                        (d.kind ? unreal.ObjectName(d.kind) : std::string("-"));
            else
                line += " no WeaponDamageData";
            for (const char* list : {"InitialComboMontages_Male_FP", "InitialComboMontages_Male_TP",
                                     "InitialComboMontages_Female_TP"}) {
                int32_t count = 0;
                const uintptr_t first = SwingMontage(unreal, defaults, list, 0, &count);
                float length = 0;
                const uintptr_t sequence = SwingSequence(unreal, first, &length);
                line += std::string(" | ") + list + " " + std::to_string(count) +
                        (first ? " " + unreal.ObjectName(first) : std::string()) +
                        (sequence ? " (" + unreal.ObjectName(sequence) + " " + std::to_string(length) + " s)" : std::string());
            }
            for (const char* field : {"BlockDisabled", "CanUseComboSystem"}) {
                bool value = false;
                if (unreal.GetBool(defaults, field, &value)) line += std::string(" ") + field + "=" + (value ? "1" : "0");
            }
            log(line);
        }
    } else if (name == "combos") {
        g_montages.clear();
        std::set<uintptr_t> listed;
        const auto report = [&](const std::string& owner) {
            return [&, owner](uintptr_t animation, const std::string& where) {
                if (!animation) return log("combat: " + owner + " " + where);
                char length[32];
                std::snprintf(length, sizeof(length), " %.2f s", Length(unreal, animation));
                std::string number;
                if (unreal.ClassName(animation) == "AnimMontage" && listed.insert(animation).second) {
                    number = " #" + std::to_string(g_montages.size());
                    g_montages.push_back(unreal.Reference(animation));
                }
                log("combat: " + owner + " " + where + " = " + unreal.ObjectName(animation) + " (" +
                    unreal.ClassName(animation) + length + ")" + number + " in " + unreal.OuterName(animation));
            };
        };
        for (const char* path : kWeapons) {
            const std::string package = std::string("/Game/Blueprints/HoldableItems/") + path;
            const uintptr_t holdable = data_.LoadClass(unreal, package);
            const uintptr_t defaults = holdable ? unreal.Pointer(holdable + kClassDefaultObject) : 0;
            if (!defaults) continue;
            Animations(unreal, holdable, defaults, "", 0, report(path));
        }
        const uintptr_t pawnClass = unreal.Pointer(pawn + 0x10);  // UObject::ClassPrivate
        Animations(unreal, pawnClass, pawn, "", 0, report("character"));
        if (const uintptr_t held = unreal.Member(pawn, "HeldItem"))
            Animations(unreal, unreal.Pointer(held + 0x10), held, "", 0, report("held " + unreal.ClassName(held)));
        if (const uintptr_t mesh = unreal.Member(pawn, "Mesh"))
            if (const uintptr_t instance = unreal.Member(mesh, "AnimScriptInstance"))
                Animations(unreal, unreal.Pointer(instance + 0x10), instance, "", 0, report("anim " + unreal.ClassName(instance)));
        int loaded = 0;
        for (const uintptr_t montage : unreal.FindInstances("AnimMontage")) {
            const std::string n = unreal.ObjectName(montage);
            bool fight = false;
            for (const char* word : {"Combo", "Attack", "Hold", "Block", "Stab", "Thrust", "Overhead", "Left", "Right", "Up",
                                     "Down", "Swing", "Hit", "Parry", "Shoot", "Draw", "Aim", "Bow", "AOH", "SH_", "UC_",
                                     "T_", "Spear", "Pike", "Horse", "Mount", "Riding"})
                if (n.find(word) != std::string::npos) fight = true;
            if (!fight || !listed.insert(montage).second || loaded++ > 400) continue;
            char length[32];
            std::snprintf(length, sizeof(length), " %.2f s", Length(unreal, montage));
            log("combat: loaded " + n + length + " #" + std::to_string(g_montages.size()) + " in " + unreal.OuterName(montage));
            g_montages.push_back(unreal.Reference(montage));
        }
        log("combat: " + std::to_string(g_montages.size()) + " montages listed");
    } else if (name == "cload") {
        char folder[MAX_PATH] = {};
        GetEnvironmentVariableA("LOCALAPPDATA", folder, MAX_PATH);
        FILE* file = std::fopen((std::string(folder) + "/MDMP/candidates.txt").c_str(), "r");
        if (!file) return log("combat: no candidates.txt");
        char line[512];
        int tried = 0, found = 0;
        while (std::fgets(line, sizeof(line), file)) {
            std::string path(line);
            while (!path.empty() && static_cast<unsigned char>(path.back()) <= ' ') path.pop_back();
            if (path.empty()) continue;
            tried++;
            const std::string full = path[0] == '/' ? path : "/Game/GFX/Characters/Male/Mature/Animations/" + path;
            const uintptr_t object = data_.Load(unreal, full);
            if (!object) continue;
            found++;
            std::string what = unreal.ClassName(object);
            char length[32];
            std::snprintf(length, sizeof(length), " %.2f s", Length(unreal, object));
            what += length;
            if (what.rfind("AnimMontage", 0) == 0) {
                for (const auto& [one, time] : MontageSegments(unreal, object)) {
                    char took[24];
                    std::snprintf(took, sizeof(took), " %.2f s", time);
                    what += std::string(" | ") + (one ? unreal.ObjectName(one) : std::string("?")) + took;
                }
                what += " #" + std::to_string(g_montages.size());
                g_montages.push_back(unreal.Reference(object));
            }
            log("combat: found " + full + " (" + what + ")");
        }
        std::fclose(file);
        log("combat: " + std::to_string(found) + " of " + std::to_string(tried) + " candidates exist");
    } else if (name == "find") {  // every object (in memory) whose name has one of the lines of find.txt in it
        char folder[MAX_PATH] = {};
        GetEnvironmentVariableA("LOCALAPPDATA", folder, MAX_PATH);
        FILE* file = std::fopen((std::string(folder) + "/MDMP/find.txt").c_str(), "r");
        if (!file) return log("find: no find.txt");
        char line[256];
        while (std::fgets(line, sizeof(line), file)) {
            std::string text(line);
            while (!text.empty() && static_cast<unsigned char>(text.back()) <= ' ') text.pop_back();
            if (text.empty()) continue;
            const size_t limit = a.empty() || a[0] <= 0 ? 150 : static_cast<size_t>(a[0]);
            const auto found = unreal.FindByName(text, limit);
            log("find: '" + text + "': " + std::to_string(found.size()) + (found.size() >= limit ? "+" : "") + " object(s)");
            for (const uintptr_t object : found)
                log("find:   " + unreal.ClassName(object) + " " + unreal.OuterName(object) + "." + unreal.ObjectName(object));
        }
        std::fclose(file);
    } else if (name == "aplay" && !a.empty()) {
        if (a[0] < 0 || a[0] >= static_cast<int64_t>(g_montages.size()) || !unreal.Alive(g_montages[a[0]]))
            return log("combat: no such montage (do model.combos first)");
        float length = 0;
        const uintptr_t sequence = SwingSequence(unreal, g_montages[a[0]].object, &length);
        if (!sequence) return log("combat: the montage has no sequence");
        for (auto& [id, avatar] : avatars_) {
            if (!unreal.Alive(avatar.body) || (a.size() > 1 && id != a[1])) continue;
            Call play(playAnimation_);
            play.Set("NewAnimToPlay", sequence).Set("bLooping", false);
            const bool ok = unreal.Invoke(avatar.body.object, play);
            avatar.gait = Gait::Count;
            avatar.actingUntil = GetTickCount64() + static_cast<uint64_t>(length * 1000) + 500;
            if (a.size() > 1) {
                g_track.body = avatar.body;
                g_track.started = g_track.next = GetTickCount64();
                g_track.until = g_track.started + static_cast<uint64_t>(length * 1000) + 100;
            }
            log("combat: avatar " + std::to_string(id) + " plays " + unreal.ObjectName(sequence) + ": " + (ok ? "yes" : "refused"));
        }
    } else if (name == "cplay" && !a.empty()) {
        if (a[0] < 0 || a[0] >= static_cast<int64_t>(g_montages.size()) || !unreal.Alive(g_montages[a[0]]))
            return log("combat: no such montage (do model.combos first)");
        const uintptr_t montage = g_montages[a[0]].object;
        Call c = call(pawn, "PlayAnimMontage", [&](Call& c) {
            c.Set("AnimMontage", montage).Set("InPlayRate", 1.0f).Set("StartSectionName", uint64_t{0});
        });
        log("combat: plays " + unreal.ObjectName(montage) + " for " + std::to_string(c.Valid() ? c.Get<float>("ReturnValue") : -1.0f) + " s");
    } else if (name == "swing" && !a.empty()) {
        const uintptr_t held = unreal.Member(pawn, "HeldItem");
        int32_t count = 0;
        const uintptr_t montage = SwingMontage(unreal, held, "InitialComboMontages_Male_FP", a[0], &count);
        if (!montage) return log("combat: the held item has no swing (" + std::string(held ? unreal.ObjectName(held) : "nothing") + ")");
        Call c = call(pawn, "PlayAnimMontage", [&](Call& c) {
            c.Set("AnimMontage", montage).Set("InPlayRate", 1.0f).Set("StartSectionName", uint64_t{0});
        });
        log("combat: swing " + unreal.ObjectName(montage) + " of " + std::to_string(count) + " lasts " +
            std::to_string(c.Valid() ? c.Get<float>("ReturnValue") : -1.0f) + " s");
    } else if (name == "lmb" && !a.empty()) {
        const uintptr_t held = unreal.Member(pawn, "HeldItem");
        if (!held) return log("combat: nothing held");
        call(held, "LeftMouseInput", [&](Call& c) { c.Set("KeyDown", a[0] != 0); });
    } else if (name == "fn" && !a.empty()) {  // a no-argument function of the held item: OnLeftClickLogic (0), CheckForInteraction (1)
        const uintptr_t held = unreal.Member(pawn, "HeldItem");
        if (!held) return log("combat: nothing held");
        call(held, a[0] == 0 ? "OnLeftClickLogic" : "CheckForInteraction", {});
    } else if (name == "bowdraw" && a.size() >= 2) {  // the held bow up and drawn: the character's strength, the bow's
        const uintptr_t held = unreal.Member(pawn, "HeldItem");
        if (!held) return log("combat: nothing held");
        call(held, "StartAiming", {});
        call(pawn, "StartAiming", {});
        call(pawn, "Update Range Strength", [&](Call& c) { c.Set("Strength", static_cast<float>(a[0])); });
        if (const uintptr_t mesh = unreal.Member(held, "SkeletalMesh"))
            if (const uintptr_t anim = unreal.Member(mesh, "AnimScriptInstance"))
                call(anim, "SetAnimBowStretch", [&](Call& c) { c.Set("Stretch", static_cast<float>(a[1])); });
    } else if (name == "block" && !a.empty()) {
        call(pawn, "SetBlocking_Event", [&](Call& c) { c.Set("Blocking", a[0] != 0); });
    } else if (name == "hurt" && a.size() >= 2) {
        call(pawn, a[1] ? "OnHitBlocked" : "OnHitNotBlocked",
             [&](Call& c) { c.Set("ReceivedDamage", static_cast<float>(a[0]) / 10.0f); });
    } else if (name == "aswing" && !a.empty()) {
        const uintptr_t held = unreal.Member(pawn, "HeldItem");
        float length = 0;
        const uintptr_t sequence = SwingSequence(unreal, SwingMontage(unreal, held, "InitialComboMontages_Male_TP", a[0], nullptr), &length);
        if (!sequence) return log("combat: the held item has no third person swing");
        for (auto& [id, avatar] : avatars_) {
            if (!unreal.Alive(avatar.body)) continue;
            Call play(playAnimation_);
            play.Set("NewAnimToPlay", sequence).Set("bLooping", false);
            const bool ok = unreal.Invoke(avatar.body.object, play);
            avatar.gait = Gait::Count;  // its walk or stand again once the swing is over
            avatar.actingUntil = GetTickCount64() + static_cast<uint64_t>(length * 1000);
            log("combat: avatar " + std::to_string(id) + " plays " + unreal.ObjectName(sequence) + " (" +
                std::to_string(length) + " s): " + (ok ? "yes" : "refused"));
        }
    } else {
        log("order model." + name + " is not known or lacks arguments");
    }
}

// model.aplay's tracking: where the right hand is (the body's own space: z up), every 50 ms while the swing plays
void Avatars::ResearchCombatTick(Unreal& unreal, const Log& log) {
    const uint64_t now = GetTickCount64();
    if (!g_track.until || now < g_track.next) return;
    if (now > g_track.until || !unreal.Alive(g_track.body)) {
        g_track.until = 0;
        return log("combat: track ends");
    }
    g_track.next = now + 50;
    const uintptr_t body = g_track.body.object;
    static Function get;
    if (!get.object) get = unreal.Describe(unreal.FindFunction(body, "GetSocketTransform"));
    static uint64_t hand = 0;
    if (!hand) hand = data_.MakeName(unreal, "hand_r");
    Call c(get);
    c.Set("InSocketName", hand).Set("TransformSpace", uint8_t{2});  // RTS_Component
    if (!c.Valid() || !unreal.Invoke(body, c)) return log("combat: track: GetSocketTransform refused");
    float t[12] = {};
    std::memcpy(t, c.Get<std::array<uint8_t, 48>>("ReturnValue").data(), sizeof(t));
    char line[128];
    std::snprintf(line, sizeof(line), "combat: track %4llu ms hand_r %6.1f %6.1f %6.1f", static_cast<unsigned long long>(now - g_track.started),
                  t[4], t[5], t[6]);
    log(line);
}

}  // namespace mdmp::game
#endif
