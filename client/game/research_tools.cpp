#include "research_tools.h"

#ifdef MDMP_RESEARCH
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace mdmp::game {
namespace {

// rows of the game's table of items (DT_ListOfItems), by the number an order gives
constexpr const char* kTools[] = {"StoneAxe",          "StonePickaxe", "SimpleTorch", "StoneHoe",
                                  "WoodenBuildingHammer", "StoneSickle", "RyeBread",    "Waterskin",
                                  "StoneSkinningKnife", "Bow",          "IronAxe",     "Bag"};
constexpr int kToolCount = static_cast<int>(sizeof(kTools) / sizeof(kTools[0]));

// the game's ST_ItemInventorys, as far as it is looked at here
constexpr size_t kEntry = 0x38;

std::string Text(const char* format, ...) {
    char text[400];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    return text;
}

}  // namespace

void ToolsResearch::Report(Unreal& unreal, const PlayerObjects& objects, const char* when, const Log& log) {
    const uintptr_t inventory = unreal.Member(objects.pawn, "InventoryComponent");
    if (!inventory) return log("tools: no inventory component");
    int32_t entries = -1;
    if (const int32_t at = unreal.PropertyOffset(inventory, "Inventory_New"); at >= 0)
        unreal.Read(inventory + at + sizeof(uintptr_t), &entries, sizeof(entries));
    int32_t selected = -99;
    if (const int32_t at = unreal.PropertyOffset(objects.pawn, "SelectedQuickSlotID"); at >= 0)
        unreal.Read(objects.pawn + at, &selected, sizeof(selected));
    bool drawn = false;
    unreal.GetBool(objects.pawn, "SelectedQuickSlotDrawWeapon", &drawn);
    const uintptr_t held = unreal.Member(objects.pawn, "HeldItem");
    log(Text("tools %s: inventory kinds=%d selected=%d draw=%d held=%s", when, entries, selected, drawn,
             held ? unreal.ClassName(held).c_str() : "nothing"));
    uintptr_t data = 0;
    int32_t count = 0;
    if (const int32_t at = unreal.PropertyOffset(inventory, "QuickSlots"); at >= 0) {
        unreal.Read(inventory + at, &data, sizeof(data));
        unreal.Read(inventory + at + sizeof(uintptr_t), &count, sizeof(count));
    }
    std::string slots;
    for (int32_t i = 0; i < std::clamp(count, 0, 16); i++) {
        uint8_t entry[kEntry] = {};
        if (!unreal.Read(data + i * kEntry, entry, sizeof(entry))) break;
        int32_t amount = 0, index = 0, quick = 0;
        std::memcpy(&amount, entry + 8, 4);
        std::memcpy(&index, entry + 0xC, 4);
        std::memcpy(&quick, entry + 0x14, 4);
        slots += Text(" [%d] %s x%d index=%d assigned=%d equipped=%d quick=%d;", i, unreal.NameAt(data + i * kEntry).c_str(),
                      amount, index, entry[0x10], entry[0x11], quick);
    }
    log(Text("tools %s: %d quick slots:", when, count) + slots);
}

void ToolsResearch::Order(Unreal& unreal, const PlayerObjects& objects, PlayerControl& control, const std::string& name,
                          const std::vector<int64_t>& arguments, const Log& log) {
    if (!prepared_) {
        std::string why;
        if (!data_.Prepare(unreal, &why)) return log("tools: " + why);
        prepared_ = true;
    }
    const int first = arguments.empty() ? 0 : static_cast<int>(arguments[0]);
    const int second = arguments.size() < 2 ? 0 : static_cast<int>(arguments[1]);
    const uintptr_t inventory = unreal.Member(objects.pawn, "InventoryComponent");
    if (!inventory) return log("tools: no inventory component");
    // one call of the game's on `object`, its parameters set by `set`
    auto call = [&](uintptr_t object, const char* function, const std::function<void(Call&)>& set,
                    const std::function<void(Call&)>& after = {}) {
        const Function f = unreal.Describe(unreal.FindFunction(object, function));
        Call c(f);
        if (set) set(c);
        if (!c.Valid() || !unreal.Invoke(object, c)) return log(std::string("tools: ") + function + " was refused");
        if (after) after(c);
        log(std::string("tools: ") + function + " done");
    };
    auto item = [&](int which) {
        return which >= 0 && which < kToolCount ? data_.MakeName(unreal, kTools[which]) : 0;
    };

    if (name == "log") return Report(unreal, objects, "now", log);
    if (name == "give") {
        const uint64_t row = item(first);
        if (!row) return log("tools: no such item");
        control.KeepItems(true);
        call(inventory, "AddItemToInventory_BPI",
             [&](Call& c) {
                 c.Set("Server", true).Set("ItemId", row).Set("Count", int32_t{1}).Set("PassCondition", false)
                     .Set("CurrentHP", 0.0f).Set("MaxHP", 0.0f).Set("Capacity", int32_t{0}).Set("Freshness", 1.0f)
                     .Set("Ownership", uint8_t{0}).Set("DisplayNotification", false).Set("UpdateInventory", true)
                     .Set("CountAsPickUp", false).Set("NotificationDelay", 0.0f);
             },
             [&](Call& c) { log(Text("tools: %s added at index %d", kTools[first], c.Get<int32_t>("AddedAtIndex"))); });
        return Report(unreal, objects, "after give", log);
    }
    if (name == "assign") {
        const uint64_t row = item(second);
        if (!row) return log("tools: no such item");
        call(inventory, "AssignToQuickSlot_NoSplit",
             [&](Call& c) { c.Set("QuickSlotID", int32_t{first}).Set("ItemName", row).Set("ArrayID", int32_t{0}); });
        return Report(unreal, objects, "after assign", log);
    }
    if (name == "draw") {
        call(objects.pawn, "SelectQuickSlot",
             [&](Call& c) { c.Set("SelectedQuickSlotID", int32_t{first}).Set("DrawWeapon?", true); });
        return Report(unreal, objects, "after draw", log);
    }
    if (name == "holster") {
        call(objects.pawn, "PressedInput_HolsterHoldableItem", {});
        return Report(unreal, objects, "after holster", log);
    }
    if (name == "swing") {
        // the left button's events take the key they came from
        const uint64_t key = data_.MakeName(unreal, "LeftMouseButton");
        struct Key {
            uint64_t name;
            uint8_t details[16];
        } pressed{key, {}};
        if (first != 2)
            call(objects.pawn, "PressedInput_LeftAction", [&](Call& c) {
                if (c.Target().params.count("Key")) c.Set("Key", pressed);
            });
        if (first != 1) call(objects.pawn, "ReleasedInput_LeftAction", {});
        return;
    }
    if (name == "montage") {
        // a swing of the held tool as an animation only: one of its first combo montages, played on the character
        const uintptr_t held = unreal.Member(objects.pawn, "HeldItem");
        if (!held) return log("tools: nothing in the hand");
        const char* list = first == 1 ? "InitialComboMontages_Male_TP" : "InitialComboMontages_Male_FP";
        const int32_t at = unreal.PropertyOffset(held, list);
        if (at < 0) return log(std::string("tools: the held item has no ") + list);
        uintptr_t data = 0;
        int32_t count = 0;
        unreal.Read(held + at, &data, sizeof(data));
        unreal.Read(held + at + sizeof(uintptr_t), &count, sizeof(count));
        std::string names;
        uintptr_t montage = 0;
        for (int32_t i = 0; i < std::clamp(count, 0, 16); i++) {
            uintptr_t one = 0;
            if (!unreal.Read(data + i * sizeof(uintptr_t), &one, sizeof(one))) break;
            names += " " + unreal.ObjectName(one);
            if (i == second) montage = one;
        }
        log(Text("tools: %s: %d montages:", list, count) + names);
        if (!montage) return;
        return call(objects.pawn, "PlayAnimMontage",
                    [&](Call& c) { c.Set("AnimMontage", montage).Set("InPlayRate", 1.0f).Set("StartSectionName", uint64_t{0}); },
                    [&](Call& c) { log(Text("tools: it takes %.2f s", c.Get<float>("ReturnValue"))); });
    }
    if (name == "clear") {
        call(inventory, "ClearQuickSlot", [&](Call& c) { c.Set("QuickSlotID", int32_t{first}); });
        call(objects.pawn, "DestroyHeldItem", {});
        call(inventory, "ClearInventory_BPI", [](Call& c) { c.Set("JustClearInventoryMap", true); });
        control.KeepItems(false);
        return Report(unreal, objects, "after clear", log);
    }
    log("order tools." + name + " is not known");
}

}  // namespace mdmp::game
#endif
