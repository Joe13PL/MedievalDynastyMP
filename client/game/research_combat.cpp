// Research (CMake -DMDMP_RESEARCH=ON only): fighting with the game's weapons, for hits that the server decides
// (docs/plan-v2.md, N10). Orders in hooks.cfg:
//   do model.weapons          what each melee weapon of the game says of its hit (FST_WeaponDamage on the class's
//                             defaults: angle, damage, reach, the next target's share, the kind) and how many swings it has
//   do model.swing <k>        the held weapon's swing k (first person), as the work's swing plays it
//   do model.lmb <0|1>        the held weapon's own left button (LeftMouseInput), as the game's attack starts
//   do model.block <0|1>      the character's own block (SetBlocking_Event)
//   do model.hurt <d> <b>     what the character shows when hit: OnHitNotBlocked (b = 0) or OnHitBlocked (b = 1), d in tenths
//   do model.aswing <k>       every avatar plays the held weapon's swing k of the third person (its animation sequence)
#include "avatars.h"

#ifdef MDMP_RESEARCH
#include <windows.h>

#include <cstring>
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

}  // namespace mdmp::game
#endif
