#include "game_data.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace mdmp::game {

namespace {
// UDataTable::RowMap, a TMap<FName, uint8*>: not a reflected property
constexpr uintptr_t kRowMap = 0x30;
constexpr uintptr_t kRowEntry = 24;                // the name, the row's data, two numbers of the hash
constexpr int32_t kMaxRows = 10000;
constexpr uintptr_t kClassDefaultObject = 0x118;   // UClass::ClassDefaultObject
constexpr size_t kSoftPointer = 0x28;              // TSoftObjectPtr: the object last found, then its path
constexpr size_t kSoftName = 0x10, kSoftSubPath = 0x18;

struct FString {
    const wchar_t* data;
    int32_t length, capacity;  // with the zero at the end
};
static_assert(sizeof(FString) == 16);

bool SameName(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

// a place in a hand: a rotation that is one, close by, at a size that can be seen
bool IsGripTransform(const std::array<float, 12>& t) {
    for (const float v : t)
        if (!std::isfinite(v)) return false;
    const float turn = t[0] * t[0] + t[1] * t[1] + t[2] * t[2] + t[3] * t[3];
    if (turn < 0.9f || turn > 1.1f) return false;
    for (int i = 4; i < 7; i++)
        if (std::fabs(t[i]) > 300) return false;
    for (int i = 8; i < 11; i++)
        if (t[i] < 0.05f || t[i] > 20) return false;
    return true;
}
}  // namespace

bool GameData::Prepare(Unreal& unreal, std::string* why) {
    const auto found = unreal.FindObjects({{"Default__KismetSystemLibrary", "/Script/Engine"},
                                           {"LoadAsset_Blocking", "KismetSystemLibrary"},
                                           {"LoadClassAsset_Blocking", "KismetSystemLibrary"},
                                           {"Default__KismetStringLibrary", "/Script/Engine"},
                                           {"Conv_StringToName", "KismetStringLibrary"}});
    system_ = found[0];
    strings_ = found[3];
    loadAsset_ = unreal.Describe(found[1]);
    loadClass_ = unreal.Describe(found[2]);
    toName_ = unreal.Describe(found[4]);
    if (system_ && strings_ && loadAsset_.object && loadClass_.object && toName_.object) return true;
    *why = "the game has no functions that load its assets by name";
    return false;
}

uintptr_t GameData::DataTable(Unreal& unreal, const char* package, const char* name, ObjectRef& ref) {
    if (unreal.Alive(ref)) return ref.object;
    uintptr_t table = Load(unreal, package);
    if (!table || unreal.ClassName(table) != "DataTable")
        for (const uintptr_t one : unreal.FindSubclassInstances("DataTable"))  // it lies elsewhere: found by its name
            if (unreal.ObjectName(one) == name) table = one;
    if (!table || unreal.ClassName(table) != "DataTable") return 0;
    ref = unreal.Reference(table);
    return table;
}

uintptr_t GameData::BuildingTable(Unreal& unreal) {
    return DataTable(unreal, "/Game/Blueprints/DataTables/DT_ListOfBuildings", "DT_ListOfBuildings", buildings_);
}

uintptr_t GameData::FurnitureTable(Unreal& unreal) {
    return DataTable(unreal, "/Game/Blueprints/DataTables/DT_ListOfFurniture", "DT_ListOfFurniture", furniture_);
}

uintptr_t GameData::FurnitureClass(Unreal& unreal, const std::string& name) {
    if (!FurnitureTable(unreal)) return 0;
    return RowClass(unreal, "DT_ListOfFurniture", furniture_, name);
}

std::vector<std::string> GameData::FurnitureRows(Unreal& unreal) {
    Table table;
    std::vector<std::string> rows;
    if (!FurnitureTable(unreal) || !OpenTable(unreal, "DT_ListOfFurniture", furniture_, &table)) return rows;
    for (int32_t i = 0; i < table.count; i++)
        rows.push_back(unreal.NameAt(table.rows + kRowEntry * static_cast<uintptr_t>(i)));
    return rows;
}

uintptr_t GameData::FurnitureValue(Unreal& unreal, const std::string& name, const char* value, int32_t* size) {
    Table table;
    if (!FurnitureTable(unreal) || !OpenTable(unreal, "DT_ListOfFurniture", furniture_, &table)) return 0;
    const uintptr_t row = Row(unreal, table, name);
    const uintptr_t field = row ? unreal.FieldOf(table.rowStruct, value) : 0;
    const int32_t at = field ? unreal.FieldOffset(field) : -1;
    if (at < 0) return 0;
    *size = unreal.FieldSize(field);
    return row + at;
}

uintptr_t GameData::BuildingClass(Unreal& unreal, const std::string& name) {
    if (!BuildingTable(unreal)) return 0;
    return RowClass(unreal, "DT_ListOfBuildings", buildings_, name);
}

uintptr_t GameData::RowClass(Unreal& unreal, const char* tableName, ObjectRef& ref, const std::string& name) {
    Table table;
    if (!OpenTable(unreal, tableName, ref, &table)) return 0;
    const uintptr_t row = Row(unreal, table, name);
    const uintptr_t field = row ? unreal.FieldOf(table.rowStruct, "BuildingClass_") : 0;
    const int32_t at = field ? unreal.FieldOffset(field) : -1;
    if (at < 0 || unreal.FieldType(field) != "SoftClassProperty") return 0;
    return LoadSoft(unreal, row + at, true);
}

void GameData::Forget() {
    modules_ = ObjectRef{};
    items_ = ObjectRef{};
    buildings_ = ObjectRef{};
    furniture_ = ObjectRef{};
    grips_.clear();
}

uint64_t GameData::MakeName(Unreal& unreal, const std::string& text) {
    if (!toName_.object) return 0;
    const std::wstring wide(text.begin(), text.end());  // only ASCII is given
    // the game copies the text; what it is given stays ours
    const FString given{wide.c_str(), static_cast<int32_t>(wide.size()) + 1, static_cast<int32_t>(wide.size()) + 1};
    Call call(toName_);
    call.Set("inString", given);
    return unreal.Invoke(strings_, call) ? call.Get<uint64_t>("ReturnValue") : 0;
}

uintptr_t GameData::Load(Unreal& unreal, const std::string& package) {
    const size_t slash = package.rfind('/');
    if (!loadAsset_.object || slash == std::string::npos) return 0;
    const uint64_t name = MakeName(unreal, package + "." + package.substr(slash + 1));
    if (!name) return 0;
    std::array<uint8_t, kSoftPointer> soft{};
    std::memcpy(soft.data() + kSoftName, &name, sizeof(name));
    Call call(loadAsset_);
    call.Set("Asset", soft);
    return unreal.Invoke(system_, call) ? call.Get<uintptr_t>("ReturnValue") : 0;
}

uintptr_t GameData::LoadClass(Unreal& unreal, const std::string& package) {
    const size_t slash = package.rfind('/');
    if (!loadClass_.object || slash == std::string::npos) return 0;
    const uint64_t name = MakeName(unreal, package + "." + package.substr(slash + 1) + "_C");
    if (!name) return 0;
    std::array<uint8_t, kSoftPointer> soft{};
    std::memcpy(soft.data() + kSoftName, &name, sizeof(name));
    Call call(loadClass_);
    call.Set("AssetClass", soft);
    return unreal.Invoke(system_, call) ? call.Get<uintptr_t>("ReturnValue") : 0;
}

uintptr_t GameData::LoadSoft(Unreal& unreal, uintptr_t address, bool asClass) {
    std::array<uint8_t, kSoftPointer> soft{};
    if (!address || !unreal.Read(address, soft.data(), soft.size())) return 0;
    uint64_t name = 0;
    int32_t subPath = 0;
    std::memcpy(&name, soft.data() + kSoftName, sizeof(name));
    std::memcpy(&subPath, soft.data() + kSoftSubPath + 8, sizeof(subPath));
    if (!name || subPath < 0 || subPath > 512) return 0;  // names nothing, or this is no soft pointer
    const Function& load = asClass ? loadClass_ : loadAsset_;
    if (!load.object) return 0;
    Call call(load);
    call.Set(asClass ? "AssetClass" : "Asset", soft);
    return unreal.Invoke(system_, call) ? call.Get<uintptr_t>("ReturnValue") : 0;
}

bool GameData::OpenTable(Unreal& unreal, const char* name, ObjectRef& ref, Table* out) {
    if (!unreal.Alive(ref)) {
        const uintptr_t table = Load(unreal, std::string("/Game/Blueprints/DataTables/") + name);
        if (!table || unreal.ClassName(table) != "DataTable") return false;
        ref = unreal.Reference(table);
    }
    out->object = ref.object;
    out->rowStruct = unreal.Member(ref.object, "RowStruct");
    out->rows = unreal.Pointer(ref.object + kRowMap);
    out->count = 0;
    unreal.Read(ref.object + kRowMap + 8, &out->count, sizeof(out->count));
    return out->rowStruct && out->rows && out->count > 0 && out->count <= kMaxRows;
}

uintptr_t GameData::Row(Unreal& unreal, const Table& table, const std::string& name) {
    for (int32_t i = 0; i < table.count; i++)
        if (SameName(unreal.NameAt(table.rows + kRowEntry * static_cast<uintptr_t>(i)), name))
            return unreal.Pointer(table.rows + kRowEntry * static_cast<uintptr_t>(i) + 8);
    return 0;
}

std::vector<std::pair<const char*, uintptr_t>> GameData::Modules(Unreal& unreal, const PlayerLook& look, const Log& log) {
    std::vector<std::pair<const char*, uintptr_t>> meshes;
    Table table;
    if (!OpenTable(unreal, "DT_NPCMeshesGen", modules_, &table)) {
        log("a look: the game's table of villager modules cannot be had");
        return meshes;
    }
    const uintptr_t row = Row(unreal, table, look.female ? "Female" : "Male");
    if (!row) {
        log("a look: the table of villager modules has no row for this body");
        return meshes;
    }
    // the torso carries the others: it has the hands, and the bones of the whole body
    constexpr size_t kOrder[] = {1, 0, 2, 3, 4, 5, 6};
    static constexpr const char* kFields[] = {"Head_", "Torso_", "Legs_", "Feet_", "Hat_", "Neck_", "Hair_"};
    static_assert(std::size(kOrder) == kLookPartCount && std::size(kFields) == kLookPartCount);
    for (const size_t part : kOrder) {
        const uint8_t number = look.parts[part];
        if (number == kNoPart) continue;
        const uintptr_t field = unreal.FieldOf(table.rowStruct, kFields[part]);
        const uintptr_t item = unreal.FieldItem(field);
        const int32_t array = unreal.FieldOffset(field), stride = unreal.FieldSize(item);
        if (array < 0 || stride <= 0 || stride > 0x1000) continue;
        int32_t count = 0;
        unreal.Read(row + array + 8, &count, sizeof(count));
        if (number >= count || count > 1000) continue;
        const uintptr_t entry = unreal.Pointer(row + array) + static_cast<uintptr_t>(stride) * number;
        // an entry is a soft pointer to the mesh, or settings with the mesh and its colours inside
        uintptr_t property = item;
        int32_t inside = 0;
        for (int depth = 0; depth < 2 && property && unreal.FieldType(property) == "StructProperty"; depth++) {
            property = unreal.FieldOf(unreal.FieldStruct(property), "Mesh_");
            const int32_t at = unreal.FieldOffset(property);
            if (at < 0) property = 0;
            inside += at;
        }
        if (!property || unreal.FieldType(property) != "SoftObjectProperty") continue;
        const uintptr_t mesh = LoadSoft(unreal, entry + inside, false);
        if (mesh && unreal.ClassName(mesh) == "SkeletalMesh") meshes.emplace_back(kLookParts[part], mesh);
    }
    return meshes;
}

uintptr_t GameData::Inside(Unreal& unreal, const Table& table, uintptr_t row, const char* outer, const char* inner,
                           const char* type) {
    const uintptr_t settings = unreal.FieldOf(table.rowStruct, outer);
    const uintptr_t field = settings ? unreal.FieldOf(unreal.FieldStruct(settings), inner) : 0;
    const int32_t a = settings ? unreal.FieldOffset(settings) : -1, b = field ? unreal.FieldOffset(field) : -1;
    if (!row || a < 0 || b < 0 || (type && unreal.FieldType(field) != type)) return 0;
    return row + a + b;
}

uint8_t GameData::OutfitSlot(Unreal& unreal, const std::string& item) {
    const auto known = outfitSlots_.find(item);
    if (known != outfitSlots_.end()) return known->second;
    Table table;
    if (!OpenTable(unreal, "DT_ListOfItems", items_, &table)) return 0;  // asked again later
    uint8_t slot = 0;
    const uintptr_t at = Inside(unreal, table, Row(unreal, table, item), "OutfitSettings_", "EquipmentSlot_");
    if (!at || !unreal.Read(at, &slot, 1) || slot > 6 || slot == 0) slot = 0;
    outfitSlots_[item] = slot;
    return slot;
}

std::vector<std::pair<const char*, uintptr_t>> GameData::Outfit(Unreal& unreal, const PlayerLook& look, const Log& log) {
    std::vector<std::pair<const char*, uintptr_t>> meshes;
    Table items, bare;
    DataTable(unreal, "/Game/Blueprints/DataTables/DT_PlayerModules", "DT_PlayerModules", playerModules_);
    if (!OpenTable(unreal, "DT_ListOfItems", items_, &items) || !OpenTable(unreal, "DT_PlayerModules", playerModules_, &bare)) {
        log("a look: the game's tables of items and of the player's body cannot be had");
        return meshes;
    }
    // the row of what is worn on each place (1 feet ... 6 head)
    std::array<uintptr_t, 7> on{};
    for (const std::string& item : look.outfit) {
        const uint8_t slot = OutfitSlot(unreal, item);
        if (!slot) {
            log("a look: '" + item + "' is no clothing of the game");
            continue;
        }
        if (!on[slot]) on[slot] = Row(unreal, items, item);
    }
    const char* sex = look.female ? "Female" : "";
    const auto worn = [&](uintptr_t row, bool alternative) -> uintptr_t {
        const std::string main = std::string("EquippedMesh") + sex + "_";
        const std::string other = std::string("AlternativeEquippedMesh") + sex + "_";
        uintptr_t mesh = 0;
        if (alternative) mesh = LoadSoft(unreal, Inside(unreal, items, row, "OutfitSettings_", other.c_str(), "SoftObjectProperty"), false);
        if (!mesh) mesh = LoadSoft(unreal, Inside(unreal, items, row, "OutfitSettings_", main.c_str(), "SoftObjectProperty"), false);
        return mesh && unreal.ClassName(mesh) == "SkeletalMesh" ? mesh : 0;
    };
    const uintptr_t body = Row(unreal, bare, look.female ? "Female" : "Male");
    const auto naked = [&](const char* outer, const char* inner) -> uintptr_t {
        const uintptr_t mesh = LoadSoft(unreal, Inside(unreal, bare, body, outer, inner, "SoftObjectProperty"), false);
        return mesh && unreal.ClassName(mesh) == "SkeletalMesh" ? mesh : 0;
    };
    constexpr uint8_t kFeet = 1, kLegs = 2, kChest = 3, kHands = 4, kHood = 5, kHead = 6;
    // as the game does: the torso with hands unless gloves are on them, the legs with feet unless shoes are
    const uintptr_t torso = on[kChest] ? worn(on[kChest], on[kHands] != 0)
                                       : naked("Torso_", on[kHands] ? "Torso_" : "TorsoWithHands_");
    const uintptr_t legs = on[kLegs] ? worn(on[kLegs], on[kFeet] != 0) : naked("Legs_", on[kFeet] ? "Legs_" : "LegsWithFeet_");
    const std::pair<const char*, uintptr_t> parts[] = {
        {"torso", torso}, {"legs", legs}, {"feet", on[kFeet] ? worn(on[kFeet], false) : 0},
        {"gloves", on[kHands] ? worn(on[kHands], false) : 0}, {"hood", on[kHood] ? worn(on[kHood], false) : 0},
        {"hat", on[kHead] ? worn(on[kHead], false) : 0}};
    for (const auto& part : parts)
        if (part.second) meshes.push_back(part);
    if (!torso) {
        log("a look: the game's clothes have no torso to carry them");
        meshes.clear();
    }
    return meshes;
}

bool GameData::ReadGrip(Unreal& unreal, uintptr_t holdable, Grip* out) {
    const uintptr_t defaults = unreal.Pointer(holdable + kClassDefaultObject);
    if (!defaults || unreal.ObjectName(defaults) != "Default__" + unreal.ObjectName(holdable)) return false;
    const int32_t socket = unreal.PropertyOffset(defaults, "SocketName");
    uint64_t name = 0;
    if (socket <= 0 || !unreal.Read(defaults + socket, &name, sizeof(name)) || !name) return false;
    out->socket = name;
    // a map from the way of looking (first or third person, the same for villagers' bodies) to transforms per body
    const uintptr_t field = unreal.FieldOf(holdable, "ViewmodeToolTransforms");
    const uintptr_t value = unreal.FieldValue(field);
    const int32_t map = unreal.FieldOffset(field), valueAt = unreal.FieldOffset(value), valueSize = unreal.FieldSize(value);
    if (map <= 0 || valueAt <= 0 || valueSize < 48 || valueSize > 0x2000) return true;  // held, but not said where
    const uintptr_t tool = unreal.FieldOf(unreal.FieldStruct(value), "ToolTransforms_");
    const uintptr_t bodies = unreal.FieldStruct(tool);
    const int32_t toolAt = unreal.FieldOffset(tool);
    const int32_t male = unreal.FieldOffset(unreal.FieldOf(bodies, "MatureM_"));
    const int32_t female = unreal.FieldOffset(unreal.FieldOf(bodies, "MatureF_"));
    if (toolAt < 0 || male < 0 || female < 0) return true;
    // an element of the map: the key and the value as a pair, two numbers of the hash, aligned to 16 bytes
    const uintptr_t stride = (static_cast<uintptr_t>(valueAt) + valueSize + 8 + 15) & ~uintptr_t{15};
    const uintptr_t data = unreal.Pointer(defaults + map);
    int32_t count = 0;
    unreal.Read(defaults + map + 8, &count, sizeof(count));
    if (!data || count < 1 || count > 8) return true;
    uintptr_t element = data;
    for (int32_t i = 0; i < count; i++) {
        uint8_t key = 0xFF;
        unreal.Read(data + stride * i, &key, 1);
        if (key == 0) element = data + stride * i;
    }
    const uintptr_t at = element + valueAt + toolAt;
    std::array<float, 12> m{}, f{};
    if (unreal.Read(at + male, m.data(), sizeof(m)) && unreal.Read(at + female, f.data(), sizeof(f)) && IsGripTransform(m) &&
        IsGripTransform(f)) {
        out->male = m;
        out->female = f;
        out->placed = true;
    }
    return true;
}

bool GameData::Held(Unreal& unreal, const std::string& item, Grip* out, const Log& log) {
    const auto known = grips_.find(item);
    if (known != grips_.end() && (!known->second.first || unreal.Alive(known->second.second.mesh))) {
        *out = known->second.second;
        return known->second.first;
    }
    auto& slot = grips_[item];
    slot = {false, Grip{}};
    Table table;
    if (!OpenTable(unreal, "DT_ListOfItems", items_, &table)) {
        log("in a hand: the game's table of items cannot be had");
        grips_.erase(item);
        return false;
    }
    const uintptr_t row = Row(unreal, table, item);
    if (!row) {
        log("in a hand: the game has no item '" + item + "'");
        return false;
    }
    // a soft pointer inside a struct of the row
    const auto softAt = [&](const char* outer, const char* inner) -> uintptr_t {
        const uintptr_t settings = unreal.FieldOf(table.rowStruct, outer);
        const uintptr_t field = unreal.FieldOf(unreal.FieldStruct(settings), inner);
        const int32_t a = unreal.FieldOffset(settings), b = unreal.FieldOffset(field);
        const std::string type = unreal.FieldType(field);
        if (a < 0 || b < 0 || (type != "SoftObjectProperty" && type != "SoftClassProperty")) return 0;
        return row + a + b;
    };
    Grip grip;
    const uintptr_t mesh = LoadSoft(unreal, softAt("Settings_", "WorldMesh_"), false);
    if (!mesh || unreal.ClassName(mesh) != "StaticMesh") {
        log("in a hand: '" + item + "' has no model to show");
        return false;
    }
    grip.mesh = unreal.Reference(mesh);
    // tools say in which hand they are held and how; what does not, lies in the right one
    const uintptr_t holdable = LoadSoft(unreal, softAt("ToolSettings_", "HoldableClass_"), true);
    if (holdable) grip.holdable = unreal.Reference(holdable);
    if (!holdable || !ReadGrip(unreal, holdable, &grip)) grip.socket = MakeName(unreal, "Socket_RightHand");
    if (!grip.socket) return false;
    slot = {true, grip};
    *out = grip;
    log("in a hand: " + item + (grip.placed ? ", as the game holds it" : ", with no place of its own in the hand"));
    return true;
}

}  // namespace mdmp::game
