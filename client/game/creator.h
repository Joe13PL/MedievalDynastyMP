// The game's character creator as a preview for the server's own creator window (docs/plan-v2.md, N3): the game's
// creator is opened as the game opens it, with its own renderer of the character, and everything of its interface but the
// picture of the character is taken out of sight. The server's window (RmlUi) lies over it; its choices come from the
// server (Msg::Creator) and go into the renderer as the game's own structure. The creator's own "accept" is blocked
// (client/game/game_rules.cpp): only the server says what the character looks like.
// Everything runs on the game thread.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "../../shared/protocol.h"
#include "game_data.h"
#include "unreal.h"

namespace mdmp::game {

// Puts a creator look into a renderer of the game's creator (BP_CharacterRenderer_C), as its own structure. False, with
// a line in the log, when it cannot. `data` has to be prepared.
bool ApplyCreatorLook(Unreal& unreal, GameData& data, uintptr_t renderer, const CreatorLook& look,
                      const std::function<void(const std::string&)>& log);

class CreatorPreview {
public:
    using Log = std::function<void(const std::string&)>;

    // What the server wants: the preview with these choices and this camera, or none.
    void Show(const CreatorLook& look, uint8_t camera);
    void Hide() { wanted_.reset(); }
    // Turns the shown character (degrees), as dragging the mouse over the picture does.
    void Turn(float degrees) { turn_ += degrees; }
    bool Shown() const { return stage_ == Stage::Open; }
    // Every frame while the character is in a multiplayer world.
    void Tick(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    // The world goes: so does whatever the game had open. What the server wants stays.
    void Forget();

private:
    struct Wanted {
        CreatorLook look;
        uint8_t camera = 0;
    };
    enum class Stage { Closed, Opening, Open, Closing };

    bool Toggle(Unreal& unreal, uintptr_t controller);
    bool InViewport(Unreal& unreal, uintptr_t widget);
    bool SetVisibility(Unreal& unreal, uintptr_t widget, uint8_t visibility);
    void HideInterface(Unreal& unreal, uintptr_t widget);
    bool Aim(Unreal& unreal, uintptr_t renderer, uint8_t camera, bool instant);
    void Rotate(Unreal& unreal, uintptr_t renderer, float degrees);
    void GiveUp(const std::string& why, const Log& log);

    std::optional<Wanted> wanted_;
    Stage stage_ = Stage::Closed;
    uint64_t since_ = 0;       // when the stage began
    uint64_t rendererAt_ = 0;  // when its renderer was first seen
    uint64_t nextHide_ = 0;
    uint64_t retryAt_ = 0;     // after giving up, the next try
    ObjectRef widget_;
    ObjectRef renderer_;
    std::optional<Wanted> applied_;
    float turn_ = 0;
    GameData data_;
    bool prepared_ = false;
};

}  // namespace mdmp::game
