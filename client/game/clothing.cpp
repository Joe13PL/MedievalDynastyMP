// Clothes and armour of the server's own on the characters (client/game/avatars.h): models a server sent among its
// client files (.glb, made in Blender on the template of the character's skeleton), read with every part checked
// (client/game/glb.h) and made into skeletal meshes of the engine (client/game/skin_mesh.h). Each worn model is an actor of
// its own that hangs on a body and takes its pose, as the parts of the others' bodies do. Everything here runs on the game
// thread.
#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>

#include "avatars.h"
#include "glb.h"
#include "skin_mesh.h"

namespace mdmp::game {
namespace {

struct ByteArray {  // TArray<uint8> as the engine lays it out
    const void* data;
    int32_t num, max;
};
constexpr int32_t kParameterSize = 40;  // FTextureParameterValue: FMaterialParameterInfo (16), UTexture* (8), FGuid (16)
constexpr ULONGLONG kRetryMs = 5000;
constexpr ULONGLONG kViewCheckMs = 150;
constexpr ULONGLONG kOutfitCheckMs = 1000;
constexpr uint8_t kOutfitPlaces = 6;  // E_EquipmentCategories 1 to 6: feet, legs, chest, hands, hood, head
struct ItemInventorys {               // FST_ItemInventorys, as the game's equipment keeps a piece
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
bool SameText(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

}  // namespace

void Avatars::PrepareClothes(Unreal& unreal) {
    const auto found = unreal.FindObjects({{"SpawnObject", "GameplayStatics"},
                                           {"SkeletalMesh", "/Script/Engine"},
                                           {"Default__KismetRenderingLibrary", "/Script/Engine"},
                                           {"ImportBufferAsTexture2D", "KismetRenderingLibrary"},
                                           {"CreateDynamicMaterialInstance", "PrimitiveComponent"},
                                           {"SetTextureParameterValue", "MaterialInstanceDynamic"}});
    spawnObject_ = unreal.Describe(found[0]);
    skeletalMeshClass_ = found[1];
    renderingLibrary_ = found[2];
    importTexture_ = unreal.Describe(found[3]);
    dynamicMaterial_ = unreal.Describe(found[4]);
    setTexture_ = unreal.Describe(found[5]);
    // without the pictures' functions the clothes are still made, on the material of the body they hang on
    clothesReady_ = spawnObject_.object && skeletalMeshClass_;
}

void Avatars::WearOwn(const std::vector<std::string>& worn, bool outfitted, const std::vector<std::string>& outfit) {
    own_.worn = worn;
    if (outfitted == own_.outfitted && outfit == own_.outfit) return;
    own_.outfitted = outfitted;
    own_.outfit = outfit;
    own_.outfitSaid++;
}

void Avatars::SetFiles(const std::map<std::string, std::filesystem::path>& files) {
    if (files == files_) return;
    files_ = files;
    filesRevision_++;  // everything worn is made again, from the files there are now
}

std::vector<uintptr_t> Avatars::ClothesComponents(Unreal& unreal, const Clothes& clothes) {
    std::vector<uintptr_t> out;
    for (const ObjectRef& actor : clothes.actors)
        if (unreal.Alive(actor))
            if (const uintptr_t component = unreal.Member(actor.object, "SkeletalMeshComponent")) out.push_back(component);
    return out;
}

void Avatars::Undress(Unreal& unreal, Clothes& clothes) {
    for (ObjectRef& actor : clothes.actors) Remove(unreal, actor);
    clothes.actors.clear();
}

bool Avatars::Dress(Unreal& unreal, const PlayerObjects& objects, Clothes& clothes, const std::vector<std::string>& worn,
                    uintptr_t body, uintptr_t leader, const Log& log) {
    const ULONGLONG now = GetTickCount64();
    bool whole = true;
    for (const ObjectRef& actor : clothes.actors) whole = whole && unreal.Alive(actor);
    if (clothes.worn == worn && clothes.files == filesRevision_ && clothes.body.object == body && (whole || now < clothes.retry))
        return false;
    Undress(unreal, clothes);
    clothes.worn = worn;
    clothes.files = filesRevision_;
    clothes.body = body ? unreal.Reference(body) : ObjectRef{};
    clothes.retry = now + kRetryMs;
    if (worn.empty() || !body || !clothesReady_ || clothesBroken_ || !unreal.CallsEnabled()) return true;
    const uintptr_t source = unreal.Member(body, "SkeletalMesh");
    if (!source) return true;
    for (const std::string& path : worn) {
        const uintptr_t mesh = ClothingMesh(unreal, objects, path, source, log);
        if (!mesh) continue;
        uintptr_t component = 0;
        const uintptr_t actor = SpawnMesh(unreal, objects.world, mesh, MoveState{}, &component, log);
        if (!actor) continue;
        clothes.actors.push_back(unreal.Reference(actor));
        if (!component) continue;
        Follow(unreal, actor, component, body, "clothes", log);
        if (leader && leader != body) {
            Call pose(setMasterPose_);
            pose.Set("NewMasterBoneComponent", leader).Set("bForceUpdate", true);
            unreal.Invoke(component, pose);
        }
        PaintClothing(unreal, objects, component, models_[path], log);
    }
    return true;
}

// The skeletal mesh of a model, on the skeleton of `source` (a body mesh): made once for each body mesh and kept while
// something shows it.
uintptr_t Avatars::ClothingMesh(Unreal& unreal, const PlayerObjects& objects, const std::string& path, uintptr_t source,
                                const Log& log) {
    const auto file = files_.find(path);
    if (file == files_.end()) {
        const auto known = models_.find(path);
        if (known == models_.end() || !known->second.file.empty())
            log("clothes: " + path + " is not among the server's files (yet)");
        models_[path] = ClothingModel{};
        return 0;
    }
    ClothingModel& entry = models_[path];
    if (entry.file != file->second) {  // read once for each content
        entry = ClothingModel{};
        entry.file = file->second;
        std::ifstream in(entry.file, std::ios::binary);
        std::string bytes;
        if (in) {
            in.seekg(0, std::ios::end);
            const std::streamoff size = in.tellg();
            if (size > 0 && static_cast<size_t>(size) <= kMaxGlbBytes) {
                bytes.resize(static_cast<size_t>(size));
                in.seekg(0);
                in.read(bytes.data(), size);
                if (!in) bytes.clear();
            }
        }
        auto model = std::make_shared<SkinnedModel>();
        std::string why = bytes.empty() ? "it cannot be read from the cache" : std::string();
        if (!bytes.empty() && ReadGlb(bytes, model.get(), &why)) {
            entry.model = std::move(model);
            log("clothes: " + path + ": " + std::to_string(entry.model->positions.size() / 3) + " vertices, " +
                std::to_string(entry.model->indices.size() / 3) + " triangles" + (entry.model->picture.empty() ? "" : ", a picture"));
        } else {
            log("clothes: " + path + " is not shown: " + why);
        }
    }
    if (!entry.model) return 0;
    std::erase_if(meshes_, [&](const BuiltMesh& m) { return !unreal.Alive(m.mesh) || !unreal.Alive(m.source); });
    for (const BuiltMesh& m : meshes_)
        if (m.file == entry.file && m.source.object == source) return m.mesh.object;

    std::string why;
    if (!skin::Supported(&why)) {
        log("clothes: not shown in this build of the game: " + why);
        clothesBroken_ = true;
        return 0;
    }
    skin::Prepared prepared;
    if (!skin::Prepare(unreal, source, *entry.model, &prepared, &why)) {
        log("clothes: " + path + " is not shown: " + why);
        return 0;
    }
    if (!prepared.unknown.empty()) log("clothes: " + path + " has bones the character lacks (on a parent or the root):" + prepared.unknown);
    Call spawn(spawnObject_);
    spawn.Set("ObjectClass", skeletalMeshClass_).Set("Outer", objects.world);
    const uintptr_t mesh = unreal.Invoke(gameplayStatics_, spawn) ? spawn.Get<uintptr_t>("ReturnValue") : 0;
    if (!mesh) {
        log("clothes: the game made no mesh for " + path);
        return 0;
    }
    if (!skin::Fill(mesh, source, prepared, &why)) {
        log("clothes: " + path + ": " + why + "; no more clothes are made until the game is restarted");
        clothesBroken_ = true;
        return 0;
    }
    meshes_.push_back({entry.file, unreal.Reference(source), unreal.Reference(mesh)});
    return mesh;
}

// The model's picture on a material of the game's clothes (a dynamic instance of the first material instance with a
// texture parameter "Diffuse" among the own character's torso's materials and their parents). Without a picture, or
// without such a material, the mesh keeps the material of the body it was made on.
void Avatars::PaintClothing(Unreal& unreal, const PlayerObjects& objects, uintptr_t component, ClothingModel& model,
                            const Log& log) {
    if (!model.model || model.model->picture.empty() || !importTexture_.object || !dynamicMaterial_.object ||
        !setTexture_.object || !renderingLibrary_)
        return;
    uintptr_t material = 0;
    if (!Fabric(unreal, objects, &material, nullptr, log)) return;
    if (!unreal.Alive(model.texture)) {
        const std::vector<uint8_t>& picture = model.model->picture;
        Call import(importTexture_);
        import.Set("WorldContextObject", objects.world)
            .Set("Buffer", ByteArray{picture.data(), static_cast<int32_t>(picture.size()), static_cast<int32_t>(picture.size())});
        const uintptr_t texture = unreal.Invoke(renderingLibrary_, import) ? import.Get<uintptr_t>("ReturnValue") : 0;
        if (!texture) return log("clothes: a model's picture did not become a texture");
        model.texture = unreal.Reference(texture);
    }
    Call dynamic(dynamicMaterial_);
    dynamic.Set("ElementIndex", int32_t{0}).Set("SourceMaterial", material).Set("OptionalName", uint64_t{0});
    const uintptr_t instance = unreal.Invoke(component, dynamic) ? dynamic.Get<uintptr_t>("ReturnValue") : 0;
    if (!instance) return;
    Call set(setTexture_);
    set.Set("ParameterName", fabricParameter_).Set("Value", model.texture.object);
    unreal.Invoke(instance, set);
}

bool Avatars::Fabric(Unreal& unreal, const PlayerObjects& objects, uintptr_t* found, uint64_t* parameter, const Log& log) {
    const uintptr_t torso = objects.pawn ? unreal.Member(objects.pawn, "Torso") : 0;
    if (!unreal.Alive(fabric_) && !fabricLooked_ && torso) {
        fabricLooked_ = true;
        Call count(numMaterials_);
        const int32_t materials = torso && unreal.Invoke(torso, count) ? std::min(count.Get<int32_t>("ReturnValue"), 8) : 0;
        for (int32_t i = 0; i < materials && !fabric_.object; i++) {
            Call get(getMaterial_);
            get.Set("ElementIndex", i);
            uintptr_t material = unreal.Invoke(torso, get) ? get.Get<uintptr_t>("ReturnValue") : 0;
            for (int depth = 0; material && depth < 6 && !fabric_.object; depth++, material = unreal.Member(material, "Parent")) {
                const int32_t at = unreal.PropertyOffset(material, "TextureParameterValues");
                if (at < 0) break;  // a material, not an instance: the top
                ByteArray values{};
                if (!unreal.Read(material + at, &values, sizeof(values)) || values.num <= 0 || values.num > 64) continue;
                for (int32_t k = 0; k < values.num; k++) {
                    const uintptr_t entry = reinterpret_cast<uintptr_t>(values.data) + static_cast<uintptr_t>(k) * kParameterSize;
                    if (unreal.NameAt(entry) != "Diffuse") continue;
                    if (!unreal.Read(entry, &fabricParameter_, sizeof(fabricParameter_))) break;
                    fabric_ = unreal.Reference(material);
                    break;
                }
            }
        }
        if (!fabric_.object) log("clothes: no material of the game's clothes takes a picture; models keep the body's material");
    }
    if (!unreal.Alive(fabric_)) return false;
    *found = fabric_.object;
    if (parameter) *parameter = fabricParameter_;
    return true;
}

uint64_t Avatars::FabricName(Unreal& unreal, const char* list, int32_t size, const char* name) const {
    if (!unreal.Alive(fabric_)) return 0;
    const int32_t at = unreal.PropertyOffset(fabric_.object, list);
    ByteArray values{};
    if (at < 0 || !unreal.Read(fabric_.object + at, &values, sizeof(values)) || values.num <= 0 || values.num > 64) return 0;
    for (int32_t i = 0; i < values.num; i++) {
        const uintptr_t entry = reinterpret_cast<uintptr_t>(values.data) + static_cast<uintptr_t>(i) * size;
        uint64_t found = 0;
        if (unreal.NameAt(entry) == name) return unreal.Read(entry, &found, sizeof(found)) ? found : 0;
    }
    return 0;
}

// The own character's: on its body, posed as the body that is drawn; drawn only while the game shows the body to its
// owner (third person), as the body's own hair and hat are.
void Avatars::KeepOwnClothes(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const uintptr_t mesh = objects.pawn ? unreal.Member(objects.pawn, "Mesh") : 0;
    if (!mesh) {
        Undress(unreal, own_.clothes);
        own_.clothes = Clothes{};
        return;
    }
    const bool posed = own_.view != 0 && unreal.Alive(own_.pose.poseable) && own_.pose.body.object == mesh;
    const bool made = Dress(unreal, objects, own_.clothes, own_.worn, mesh, posed ? own_.pose.poseable.object : mesh, log);
    if (own_.clothes.actors.empty() || !isVisible_.object || !setVisible_.object) return;
    const ULONGLONG now = GetTickCount64();
    if (!made && now < own_.viewChecked) return;
    own_.viewChecked = now + kViewCheckMs;
    const bool shown = OwnBodyShown(unreal, objects.pawn);
    if (!made && shown == own_.clothesShown) return;
    own_.clothesShown = shown;
    for (const uintptr_t component : ClothesComponents(unreal, own_.clothes)) {
        Call show(setVisible_);
        show.Set("bNewVisibility", shown).Set("bPropagateToChildren", false);
        unreal.Invoke(component, show);
    }
}

// The game puts a piece on a place of the body with its equipment (InventoryComponent.AddArmor) and takes it off
// (ClearArmorSlot), then makes the body of what is on (UpdateMeshes): its own character looks, in first person and in
// third, as in the game for one player. Tried in the game on 2026-12-07: the bare torso where the shirt was, the game's
// iron armour in its place. The game's own inventory stays empty: only its places on the body are used.
void Avatars::KeepOwnOutfit(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    if (!own_.outfitted || !objects.pawn || !unreal.CallsEnabled()) return;
    const ULONGLONG now = GetTickCount64();
    if (own_.outfitDone == own_.outfitSaid && now < own_.outfitChecked) return;
    own_.outfitChecked = now + kOutfitCheckMs;
    const auto problem = [&](const std::string& text) {
        if (text != own_.outfitProblem) log("own outfit: " + (own_.outfitProblem = text));
    };
    const uintptr_t inventory = unreal.Member(objects.pawn, "InventoryComponent");
    if (!inventory) return problem("the character has no equipment");
    for (auto& [function, name] : {std::pair<Function*, const char*>{&equipped_, "GetCurrentlyEquippedItem"},
                                   {&clearArmor_, "ClearArmorSlot"}, {&addArmor_, "AddArmor"}, {&updateMeshes_, "UpdateMeshes"}})
        if (!function->object || !unreal.HasFunction(inventory, function->object))
            *function = unreal.Describe(unreal.FindFunction(inventory, name));
    if (!equipped_.object || !clearArmor_.object || !addArmor_.object || !updateMeshes_.object)
        return problem("the game's equipment lacks its functions");
    std::array<std::string, kOutfitPlaces + 1> wanted;
    for (const std::string& item : own_.outfit) {
        const uint8_t slot = data_.OutfitSlot(unreal, item);
        if (!slot) problem("'" + item + "' is no clothing of the game");
        else if (wanted[slot].empty()) wanted[slot] = item;
    }
    std::string changed;
    for (uint8_t slot = 1; slot <= kOutfitPlaces && unreal.CallsEnabled(); slot++) {
        Call ask(equipped_);
        ask.Set("EquipmentSlot", slot);
        if (!ask.Valid() || !unreal.Invoke(inventory, ask)) return problem("the game did not say what is worn");
        const ItemInventorys on = ask.Get<ItemInventorys>("Item");
        const std::string now_on = ask.Get<bool>("found") && on.id ? unreal.NameAt(reinterpret_cast<uintptr_t>(&on.id)) : "";
        if (SameText(now_on, wanted[slot])) continue;
        if (!now_on.empty()) {
            Call clear(clearArmor_);
            clear.Set("ArmorSlot", slot);
            if (!clear.Valid() || !unreal.Invoke(inventory, clear)) return problem("the game did not take a piece off");
        }
        if (!wanted[slot].empty()) {
            ItemInventorys piece{};
            piece.id = data_.MakeName(unreal, wanted[slot]);
            piece.count = 1;
            piece.index = -1;
            piece.equipped = true;
            piece.condition = piece.freshness = 1;
            piece.hp = piece.maxHp = 100;
            Call add(addArmor_);
            add.Set("ItemCategory", slot).Set("ItemToAdd", piece).Set("HorseArmor", false);
            if (!piece.id || !add.Valid() || !unreal.Invoke(inventory, add)) return problem("the game did not put a piece on");
        }
        changed += " " + std::to_string(slot) + ":" + (wanted[slot].empty() ? "-" : wanted[slot]);
    }
    if (!changed.empty()) {
        Call update(updateMeshes_);
        if (!unreal.Invoke(inventory, update)) return problem("the game did not dress the body again");
        log("own outfit:" + changed);
    }
    own_.outfitDone = own_.outfitSaid;
}

}  // namespace mdmp::game
