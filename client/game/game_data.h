// What the game's own data say about how a character can look: its tables of villager modules and of items, and the
// assets they name, loaded with the game's own loading functions. A server only ever gives numbers and the name of a row
// (shared/protocol.h, PlayerLook); what is loaded is always something the game's own tables name, or one of this
// client's own animations. The offsets inside the tables are asked of the engine's reflection. Game thread only.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../../shared/protocol.h"
#include "unreal.h"

namespace mdmp::game {

// How the game holds an item in a hand.
struct Grip {
    ObjectRef mesh;                     // the item's model (a StaticMesh)
    std::string meshPath;               // to load it again when the game has let it go
    ObjectRef holdable;                 // the class the game holds it with (its swings); none for what is not a tool
    uint64_t socket = 0;                // the FName of the hand's socket
    bool placed = false;                // `male` and `female` say where in the hand it sits
    std::array<float, 12> male{}, female{};  // FTransform: rotation (quaternion), translation, scale, 4 floats each
};

class GameData {
public:
    using Log = std::function<void(const std::string&)>;
    // The game's table of buildings (DT_ListOfBuildings) and the class of one of its rows, loaded; 0 = there is none.
    uintptr_t BuildingTable(Unreal& unreal);
    uintptr_t BuildingClass(Unreal& unreal, const std::string& row);
    // The game's table of furniture (DT_ListOfFurniture), the class of one of its rows, loaded, and the address of the
    // row itself (its struct, as the table keeps it); 0 = there is none.
    uintptr_t FurnitureTable(Unreal& unreal);
    std::vector<std::string> FurnitureRows(Unreal& unreal);
    uintptr_t FurnitureClass(Unreal& unreal, const std::string& row);
    // the address of a value in a furniture row by the start of its name in the game's struct; 0 = there is none.
    // `size` gets the value's size
    uintptr_t FurnitureValue(Unreal& unreal, const std::string& row, const char* name, int32_t* size);
    // The class a row of one of the game's tables names in its BuildingClass (buildings, furniture); `table` keeps the
    // table found. 0 = there is none.
    uintptr_t RowClass(Unreal& unreal, const char* tableName, ObjectRef& table, const std::string& row);

    // The engine's loading functions. False, with why, when this game does not have them.
    bool Prepare(Unreal& unreal, std::string* why);
    // The skeletal meshes of a villager's modules, the one that carries the others first. Parts that the table does not
    // have (a number past its end, an empty entry) are left out. Empty: nothing of it could be had.
    std::vector<std::pair<const char*, uintptr_t>> Modules(Unreal& unreal, const PlayerLook& look, const Log& log);
    // The place on the body where the game wears `item` (a row of its table of items): E_EquipmentCategories, 1 feet,
    // 2 legs, 3 chest, 4 hands, 5 hood, 6 head; 0 = it is not clothing, or the game has no such item.
    uint8_t OutfitSlot(Unreal& unreal, const std::string& item);
    // The skeletal meshes of a body dressed in the game's clothes `look.outfit`, as the game dresses its own character:
    // each piece's mesh for the body (the one without hands under gloves, without feet in shoes), and the game's bare
    // torso and legs where nothing is worn. The torso, which carries the others, first. Empty: nothing could be had.
    std::vector<std::pair<const char*, uintptr_t>> Outfit(Unreal& unreal, const PlayerLook& look, const Log& log);
    // How `item` (a row of the game's table of items) is held. False: the table has no such item, or it has no model.
    bool Held(Unreal& unreal, const std::string& item, Grip* out, const Log& log);
    // The model of a grip, loaded again when need be; 0 = it cannot be had.
    uintptr_t Mesh(Unreal& unreal, Grip& grip);
    // The asset at "/Game/.../Name" (an object with the package's own name in it); 0 = it cannot be had.
    uintptr_t Load(Unreal& unreal, const std::string& package);
    // The class of the blueprint at "/Game/.../Name" ("Name_C" in it); 0 = it cannot be had.
    uintptr_t LoadClass(Unreal& unreal, const std::string& package);
    uint64_t MakeName(Unreal& unreal, const std::string& text);  // the game's FName of the text; 0 = it cannot be made
    void Forget();  // another world: what was loaded may be gone

private:
    struct Table {
        uintptr_t object = 0, rowStruct = 0, rows = 0;
        int32_t count = 0;
    };
    bool OpenTable(Unreal& unreal, const char* name, ObjectRef& ref, Table* out);
    // the address of the row called `name` (compared without regard to capitals, as the game does); 0 = none
    uintptr_t Row(Unreal& unreal, const Table& table, const std::string& name);
    // loads what the TSoftObjectPtr or TSoftClassPtr at `address` names
    uintptr_t LoadSoft(Unreal& unreal, uintptr_t address, bool asClass);
    bool ReadGrip(Unreal& unreal, uintptr_t holdable, Grip* out);
    // the address of the value `inner` inside the struct `outer` of a row; 0 = none (or not of that type, when given)
    uintptr_t Inside(Unreal& unreal, const Table& table, uintptr_t row, const char* outer, const char* inner,
                     const char* type = nullptr);

    uintptr_t system_ = 0, strings_ = 0;  // Default__KismetSystemLibrary and Default__KismetStringLibrary
    Function loadAsset_, loadClass_, toName_;
    // the table at that package, or the loaded one of that name; `ref` keeps it. 0 = it cannot be had
    uintptr_t DataTable(Unreal& unreal, const char* package, const char* name, ObjectRef& ref);
    ObjectRef modules_, items_, buildings_, furniture_, playerModules_;  // the tables
    std::map<std::string, uint8_t> outfitSlots_;          // item -> OutfitSlot
    std::map<std::string, std::pair<bool, Grip>> grips_;  // item -> whether it can be held, and how
};

}  // namespace mdmp::game
