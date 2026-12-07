// Research (CMake -DMDMP_RESEARCH=ON only): how the game dresses its own character (the equipment's slots and the meshes they put on the body).
//   do model.outfit           what is worn in each slot and which meshes the character's components show
//   do model.unwear <slot>    InventoryComponent.ClearArmorSlot(slot), then UpdateMeshes
//   do model.wear <slot> <k>  InventoryComponent.AddArmor(slot, item k of kItems), then UpdateMeshes
//   do model.meshes           InventoryComponent.UpdateMeshes alone
// Slots (E_EquipmentCategories): 1 feet, 2 legs, 3 chest, 6 head (read in the game's headers).
#include "avatars.h"

#ifdef MDMP_RESEARCH
#include <cstring>

namespace mdmp::game {
namespace {
struct ItemInventorys {  // FST_ItemInventorys (0x38)
    uint64_t id;
    int32_t count, index;
    bool quickSlot, equipped;
    uint8_t pad0[2];
    int32_t quickSlotIndex;
    float condition, freshness;
    int32_t capacity;
    float hp, maxHp;
    uint8_t ownership;
    uint8_t pad1[3];
    uint64_t note;
};
static_assert(sizeof(ItemInventorys) == 0x38);
constexpr const char* kItems[] = {"Shirt_A", "Pants", "SimpleShoes", "IronArmour", "IronHelmet", "Shirt_B", "ThinGambeson"};
}  // namespace

void Avatars::ResearchOutfit(Unreal& unreal, const PlayerObjects& objects, const std::string& name,
                             const std::vector<int64_t>& a, const Log& log) {
    const uintptr_t inventory = objects.pawn ? unreal.Member(objects.pawn, "InventoryComponent") : 0;
    if (!inventory) return log("outfit: no inventory");
    const auto call = [&](const char* function, const std::function<void(Call&)>& set) -> bool {
        const Function description = unreal.Describe(unreal.FindFunction(inventory, function));
        if (!description.object) {
            log(std::string("outfit: no function ") + function);
            return false;
        }
        std::string params;
        for (const auto& [n, p] : description.params) params += " " + n + ":" + p.type + "/" + std::to_string(p.size);
        log(std::string("outfit: ") + function + " takes" + params);
        Call c(description);
        if (set) set(c);
        const bool ok = c.Valid() && unreal.Invoke(inventory, c);
        log(std::string("outfit: ") + function + (ok ? " called" : " refused"));
        return ok;
    };
    if (name == "outfit") {
        const Function equipped = unreal.Describe(unreal.FindFunction(inventory, "GetCurrentlyEquippedItem"));
        for (uint8_t slot = 0; slot < 16 && equipped.object; slot++) {
            Call c(equipped);
            c.Set("EquipmentSlot", slot);
            if (!c.Valid() || !unreal.Invoke(inventory, c)) {
                log("outfit: GetCurrentlyEquippedItem refused");
                break;
            }
            const ItemInventorys item = c.Get<ItemInventorys>("Item");
            if (!c.Get<bool>("found")) continue;
            log("outfit: slot " + std::to_string(slot) + " = " + unreal.NameAt(reinterpret_cast<uintptr_t>(&item.id)) +
                " count " + std::to_string(item.count) + " index " + std::to_string(item.index) +
                (item.equipped ? " equipped" : ""));
        }
        const std::string pawn = unreal.ObjectName(objects.pawn);
        for (const uintptr_t component : unreal.FindInstances("SkeletalMeshComponent")) {
            if (unreal.OuterName(component) != pawn) continue;
            const uintptr_t mesh = unreal.Member(component, "SkeletalMesh");
            bool visible = false;
            unreal.GetBool(component, "bVisible", &visible);
            log("outfit: component " + unreal.ObjectName(component) + " (" + unreal.ClassName(component) + ") shows " +
                (mesh ? unreal.ObjectName(mesh) : std::string("nothing")) + (visible ? "" : " (hidden)"));
        }
        for (const char* part : {"Mesh", "Torso", "Hair", "Hat", "Beard"}) {
            const uintptr_t component = unreal.Member(objects.pawn, part);
            const uintptr_t mesh = component ? unreal.Member(component, "SkeletalMesh") : 0;
            log(std::string("outfit: ") + part + " shows " + (mesh ? unreal.ObjectName(mesh) : std::string("nothing")));
        }
        const uintptr_t modular = unreal.Member(objects.pawn, "SKModular");
        const int32_t at = modular ? unreal.PropertyOffset(modular, "ComponentsInfos") : -1;
        struct Array {
            uintptr_t data;
            int32_t num, max;
        } infos{};
        if (at >= 0 && unreal.Read(modular + at, &infos, sizeof(infos)) && infos.num > 0 && infos.num < 16) {
            for (int32_t i = 0; i < infos.num; i++) {
                const uintptr_t info = infos.data + static_cast<uintptr_t>(i) * 0x60;
                Array meshes{};
                std::string line = "outfit: merged " + unreal.NameAt(info) + ":";
                if (unreal.Read(info + 0x18, &meshes, sizeof(meshes)) && meshes.num > 0 && meshes.num < 32)
                    for (int32_t k = 0; k < meshes.num; k++) {
                        const uintptr_t mesh = unreal.Pointer(meshes.data + static_cast<uintptr_t>(k) * 8);
                        line += " " + (mesh ? unreal.ObjectName(mesh) : std::string("-"));
                    }
                log(line);
            }
        }
    } else if (name == "unwear" && !a.empty()) {
        if (call("ClearArmorSlot", [&](Call& c) { c.Set("ArmorSlot", static_cast<uint8_t>(a[0])); })) call("UpdateMeshes", {});
    } else if (name == "remove" && !a.empty()) {
        if (call("RemoveArmor", [&](Call& c) {
                c.Set("ItemCategory", static_cast<uint8_t>(a[0])).Set("HorseArmor", false);
            }))
            call("UpdateMeshes", {});
    } else if (name == "wear" && a.size() >= 2 && a[1] >= 0 && a[1] < static_cast<int64_t>(std::size(kItems))) {
        ItemInventorys item{};
        item.id = data_.MakeName(unreal, kItems[a[1]]);
        item.count = 1;
        item.index = -1;
        item.equipped = true;
        item.condition = item.freshness = 1;
        item.hp = item.maxHp = 100;
        if (!item.id) return log("outfit: no name for the item (GameData not prepared?)");
        if (call("AddArmor", [&](Call& c) {
                c.Set("ItemCategory", static_cast<uint8_t>(a[0])).Set("ItemToAdd", item).Set("HorseArmor", false);
            }))
            call("UpdateMeshes", {});
    } else if (name == "meshes") {
        call("UpdateMeshes", {});
    } else {
        log("order model." + name + " is not known or lacks arguments");
    }
}

}  // namespace mdmp::game
#endif
