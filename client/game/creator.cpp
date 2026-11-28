#include "creator.h"

#include <windows.h>

#include <cstring>

namespace mdmp::game {

namespace {
constexpr uint8_t kRendererForCreator = 1;  // E_RendererType: CharacterCreator (0 is the inventory's, found 2026-11-28)
// ESlateVisibility: Collapsed takes no room, so the creator's layout would move the picture; Hidden keeps the room
constexpr uint8_t kCollapsed = 1, kHidden = 2;
constexpr uint64_t kOpenMs = 10000, kCloseMs = 5000, kSettleMs = 300, kRetryMs = 5000;
constexpr size_t kParamsSize = 0x78;        // ST_PlayerModulesIDs
constexpr int32_t kMaxChildren = 64;
// kCreatorCameras (shared/protocol.h) in the game's E_CameraTarget: Body, Head, Hair, Eyes, Nose, Mouth, Ears. The
// numbers are not those in the values' names ("NewEnumerator0" is Head, with the value 2); the value 0 is "None", which
// puts the camera where nothing is seen (read from the game's enum, 2.7.0.5).
constexpr uint8_t kGameCamera[kCreatorCameraCount] = {1, 2, 3, 4, 5, 6, 7};

// Where each of a creator look's values goes in the game's structure, in the order of kCreatorFields.
enum class Kind { Whole, Tenths, Flag, Voice, None };
struct Field {
    const char* prefix;  // the field's name in the structure, without its number and id
    Kind kind;
};
constexpr Field kFields[] = {
    {nullptr, Kind::None},  // age: a parameter of its own
    {"SkinColorID_", Kind::Whole},         {"SkinTypeID_", Kind::Whole},     {"FaceTypeID_", Kind::Whole},
    {"EyesTypeID_", Kind::Whole},          {"NoseTypeID_", Kind::Whole},     {"MouthTypeID_", Kind::Whole},
    {"EarsTypeID_", Kind::Whole},          {"IrisTypeID_", Kind::Whole},     {"SecondaryIrisTypeID_", Kind::Whole},
    {"EyebrowsTypeID_", Kind::Whole},      {"EyebrowsColorID_", Kind::Whole}, {"HairTypeID_", Kind::Whole},
    {"HairColorID_", Kind::Whole},         {"BeardTypeID_", Kind::Whole},    {"BeardColorID_", Kind::Whole},
    {"ScarsID_", Kind::Whole},             {"ScarsIntensity_", Kind::Tenths}, {"ScarsFlipped_", Kind::Flag},
    {"MolesID_", Kind::Whole},             {"MolesIntensity_", Kind::Tenths}, {"FrecklesID_", Kind::Whole},
    {"FrecklesIntensity_", Kind::Tenths},  {"EyesMakeupTypeID_", Kind::Whole},
    {"EyesMakeupColorID_", Kind::Whole},   {"EyesMakeupIntensity_", Kind::Tenths},
    {"LipsMakeupTypeID_", Kind::Whole},    {"LipsMakeupColorID_", Kind::Whole},
    {"LipsMakeupIntensity_", Kind::Tenths}, {"VoiceTypeID_", Kind::Voice},
};
static_assert(std::size(kFields) == kCreatorFieldCount);

struct Children {
    uintptr_t data;
    int32_t num, max;
};
}  // namespace

void CreatorPreview::Show(const CreatorLook& look, uint8_t camera) {
    if (camera >= kCreatorCameraCount || !IsCreatorLook(look)) return;
    wanted_ = Wanted{look, camera};
}

void CreatorPreview::Forget() {
    stage_ = Stage::Closed;
    widget_ = renderer_ = ObjectRef{};
    applied_.reset();
    turn_ = 0;
    retryAt_ = 0;
    data_.Forget();
}

bool CreatorPreview::Toggle(Unreal& unreal, uintptr_t controller) {
    // the game's own way in and out: the same call opens its creator and closes it
    const Function toggle = unreal.Describe(unreal.FindFunction(controller, "ToggleCharacterCreator"));
    Call call(toggle);
    call.Set("RendererType", kRendererForCreator).Set("IgnoreStartingPreset", true).Set("HeirName", uint64_t{0});
    return unreal.Invoke(controller, call);
}

bool CreatorPreview::InViewport(Unreal& unreal, uintptr_t widget) {
    const Function asks = unreal.Describe(unreal.FindFunction(widget, "IsInViewport"));
    Call call(asks);
    return unreal.Invoke(widget, call) && call.Get<bool>("ReturnValue");
}

bool CreatorPreview::SetVisibility(Unreal& unreal, uintptr_t widget, uint8_t visibility) {
    const Function set = unreal.Describe(unreal.FindFunction(widget, "SetVisibility"));
    Call call(set);
    call.Set("InVisibility", visibility);
    return unreal.Invoke(widget, call);
}

// Everything beside the picture of the character, and the window that asks for a name, out of sight. The dark behind the
// picture stays.
void CreatorPreview::HideInterface(Unreal& unreal, uintptr_t widget) {
    const auto collapse = [&](uintptr_t child) {
        const int32_t at = child ? unreal.PropertyOffset(child, "Visibility") : -1;
        uint8_t now = kCollapsed;
        if (at < 0 || !unreal.Read(child + at, &now, 1) || now == kCollapsed || now == kHidden) return;
        SetVisibility(unreal, child, kHidden);
    };
    collapse(unreal.Member(widget, "NameAcceptation"));
    const uintptr_t picture = unreal.Member(widget, "CharacterImage");
    const uintptr_t slot = picture ? unreal.Member(picture, "Slot") : 0;
    const uintptr_t panel = slot ? unreal.Member(slot, "Parent") : 0;
    const int32_t listAt = panel ? unreal.PropertyOffset(panel, "Slots") : -1;
    Children list{};
    if (listAt < 0 || !unreal.Read(panel + listAt, &list, sizeof(list)) || list.num <= 0 || list.num > kMaxChildren ||
        list.num > list.max)
        return;
    for (int32_t i = 0; i < list.num && unreal.CallsEnabled(); i++) {
        const uintptr_t childSlot = unreal.Pointer(list.data + sizeof(uintptr_t) * static_cast<uintptr_t>(i));
        const uintptr_t child = childSlot ? unreal.Member(childSlot, "Content") : 0;
        if (child && child != picture) collapse(child);
    }
}

bool ApplyCreatorLook(Unreal& unreal, GameData& data, uintptr_t renderer, const CreatorLook& look,
                      const std::function<void(const std::string&)>& log) {
    const Function set = unreal.Describe(unreal.FindFunction(renderer, "InitializeRendererFromParams_BPI"));
    const auto params = set.params.find("Params");
    const uintptr_t structure = set.object ? unreal.FieldStruct(unreal.FieldOf(set.object, "Params")) : 0;
    if (params == set.params.end() || params->second.size != static_cast<int32_t>(kParamsSize) || !structure) {
        log("creator: the renderer does not take the choices as expected (another game version?)");
        return false;
    }
    std::array<uint8_t, kParamsSize> bytes{};
    for (size_t i = 0; i < kCreatorFieldCount; i++) {
        const Field& field = kFields[i];
        if (field.kind == Kind::None) continue;
        const uintptr_t property = unreal.FieldOf(structure, field.prefix);
        const int32_t at = unreal.FieldOffset(property), size = unreal.FieldSize(property);
        const int32_t wanted = field.kind == Kind::Flag ? 1 : field.kind == Kind::Voice ? 8 : 4;
        if (at < 0 || size != wanted || at + size > static_cast<int32_t>(kParamsSize)) {
            log(std::string("creator: the game's choices have no ") + field.prefix);
            return false;
        }
        const uint8_t value = look.values[i];
        if (field.kind == Kind::Whole) {
            const int32_t whole = value;
            std::memcpy(bytes.data() + at, &whole, 4);
        } else if (field.kind == Kind::Tenths) {
            const float part = static_cast<float>(value) / 10.0f;
            std::memcpy(bytes.data() + at, &part, 4);
        } else if (field.kind == Kind::Flag) {
            bytes[static_cast<size_t>(at)] = value ? 1 : 0;
        } else {
            // the game has three voices for each body, named by their number
            const std::string voice = std::string("DT_PlayerVoice_") + (look.female ? "F" : "M") + "_V" +
                                      std::to_string(value % 3 + 1);
            const uint64_t name = data.MakeName(unreal, voice);
            std::memcpy(bytes.data() + at, &name, 8);
        }
    }
    Call call(set);
    call.Set("sex", static_cast<uint8_t>(look.female ? 1 : 0))
        .Set("Age", static_cast<float>(look.values[0]))
        .Set("Params", bytes);
    if (unreal.Invoke(renderer, call)) return true;
    log(call.Valid() ? "creator: the game refused the choices"
                     : "creator: the renderer's parameters are not as expected (another game version?)");
    return false;
}

bool CreatorPreview::Aim(Unreal& unreal, uintptr_t renderer, uint8_t camera, bool instant) {
    const Function aim = unreal.Describe(unreal.FindFunction(renderer, "SetCameraTarget"));
    Call call(aim);
    call.Set("Instant", instant).Set("Target", kGameCamera[camera]);
    return unreal.Invoke(renderer, call);
}

void CreatorPreview::Rotate(Unreal& unreal, uintptr_t renderer, float degrees) {
    const Function add = unreal.Describe(unreal.FindFunction(renderer, "AddMeshRotation"));
    const std::array<float, 3> rotation{0, degrees, 0};  // FRotator: pitch, yaw, roll
    Call call(add);
    call.Set("Rotation", rotation);
    unreal.Invoke(renderer, call);
}

void CreatorPreview::GiveUp(const std::string& why, const Log& log) {
    log("creator: " + why + "; another try shortly");
    stage_ = Stage::Closed;
    retryAt_ = GetTickCount64() + kRetryMs;
}

void CreatorPreview::Tick(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    if (!wanted_ && stage_ == Stage::Closed) {
        turn_ = 0;
        return;
    }
    if (!unreal.CallsEnabled()) return;
    if (!prepared_) {
        std::string why;
        prepared_ = data_.Prepare(unreal, &why);
        if (!prepared_) log("creator: " + why);
    }
    const uintptr_t controller = objects.pawn ? unreal.Member(objects.pawn, "Controller") : 0;
    if (!controller) return;
    const uintptr_t widget = unreal.Member(controller, "UI_CharacterCreator");
    const bool open = widget && InViewport(unreal, widget);
    const uint64_t now = GetTickCount64();
    switch (stage_) {
    case Stage::Closed:
        turn_ = 0;
        if (!wanted_ || !prepared_ || now < retryAt_) return;
        if (!open && !Toggle(unreal, controller)) return GiveUp("the game's creator cannot be opened", log);
        stage_ = Stage::Opening;
        since_ = now;
        rendererAt_ = 0;
        applied_.reset();
        log("creator: opening the game's preview");
        return;
    case Stage::Opening: {
        if (open && !wanted_) {
            Toggle(unreal, controller);
            stage_ = Stage::Closing;
            since_ = now;
            return;
        }
        if (open) {
            HideInterface(unreal, widget);
            const uintptr_t renderer = unreal.Member(widget, "CharacterRenderer");
            if (!renderer) {
                rendererAt_ = 0;
            } else if (!rendererAt_) {
                rendererAt_ = now;
            } else if (now - rendererAt_ >= kSettleMs) {  // the creator has put its own first choices in by now
                if (!ApplyCreatorLook(unreal, data_, renderer, wanted_->look, log)) return GiveUp("the choices cannot be shown", log);
                Aim(unreal, renderer, wanted_->camera, true);
                applied_ = wanted_;
                widget_ = unreal.Reference(widget);
                renderer_ = unreal.Reference(renderer);
                stage_ = Stage::Open;
                nextHide_ = 0;
                log("creator: the preview is on the screen");
                return;
            }
        }
        if (now - since_ > kOpenMs) {
            if (open) Toggle(unreal, controller);
            if (!wanted_) stage_ = Stage::Closed;
            else GiveUp("the game's creator did not come up", log);
        }
        return;
    }
    case Stage::Open: {
        if (!open) {
            stage_ = Stage::Closed;
            retryAt_ = now + 1000;
            applied_.reset();
            log("creator: the game closed its creator");
            return;
        }
        if (!wanted_) {
            Toggle(unreal, controller);
            stage_ = Stage::Closing;
            since_ = now;
            return;
        }
        const uintptr_t renderer = unreal.Member(widget, "CharacterRenderer");
        if (!renderer) return;
        if (!unreal.Alive(renderer_) || renderer_.object != renderer) {
            renderer_ = unreal.Reference(renderer);
            applied_.reset();
        }
        if (!applied_ || applied_->look != wanted_->look) {
            if (!ApplyCreatorLook(unreal, data_, renderer, wanted_->look, log)) return;
            Aim(unreal, renderer, wanted_->camera, !applied_);
            applied_ = wanted_;
        } else if (applied_->camera != wanted_->camera) {
            Aim(unreal, renderer, wanted_->camera, false);
            applied_->camera = wanted_->camera;
        }
        if (turn_ != 0) {
            Rotate(unreal, renderer, turn_);
            turn_ = 0;
        }
        if (now >= nextHide_) {
            nextHide_ = now + 100;
            HideInterface(unreal, widget);
        }
        return;
    }
    case Stage::Closing:
        if (!open) {
            stage_ = Stage::Closed;
            applied_.reset();
            log("creator: closed");
        } else if (now - since_ > kCloseMs) {
            log("creator: the game's creator stays open");
            stage_ = Stage::Closed;
            retryAt_ = now + kRetryMs;
        }
        return;
    }
}

}  // namespace mdmp::game
