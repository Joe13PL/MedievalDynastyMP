// The client's catalogue of what a server can turn on (shared/protocol.h, kFeatures). Everything is blocked until a
// server turns it on: for most of the game's features the game's functions are switched blocks (client/game/bp_hooks.h),
// the client's keepers do the rest (client/game/player_control.h), and "uierrors" is the windows' own
// (client/game/game_ui.h). What is not in the catalogue stays blocked whatever a server says
// (client/game/game_rules.cpp). Nothing of the game is touched here: the tests use it too.
#pragma once
#include <array>
#include <atomic>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "../../shared/protocol.h"

namespace mdmp::game {

struct FeatureBlock {
    const char* feature;
    const char* owner;     // the game's class ...
    const char* function;  // ... and function that does not run while the feature is off
};

// Every function here is loaded in the main menu (checked in the game), so the client joins only with all of them in
// place. "pause" has none: the pause is taken back instead.
inline constexpr FeatureBlock kFeatureBlocks[] = {
    {"hud", "UI_HUD_C", "ShowHUD"},  // the pause menu shows the HUD again when it closes
    {"hud", "UI_HUD_C", "CreateNotification"},  // notes on the screen (a discovered place ...), also with the HUD hidden
    {"hud", "UI_HUD_C", "CreateMiddleNotification"},
    {"sprint", "BP_PlayerCharacter_C", "PressedInput_Sprint"},
    {"inventory", "PC_Player_C", "EventToggleInventory"},  // the whole book: inventory, map, skills, journal
    {"inventory", "BP_MasterItem_C", "PickUpItem"},        // nothing can be picked up without somewhere to put it
    // the game's own quick slots (1 to 8, their wheel) and putting away: what is in the hand is the server's
    // (player_control.h, Hold), and the number keys are the gamemode's
    {"inventory", "PC_Player_C", "InpActEvt_QuickSlot1_K2Node_InputActionEvent_46"},
    {"inventory", "PC_Player_C", "InpActEvt_QuickSlot2_K2Node_InputActionEvent_49"},
    {"inventory", "PC_Player_C", "InpActEvt_QuickSlot3_K2Node_InputActionEvent_51"},
    {"inventory", "PC_Player_C", "InpActEvt_QuickSlot4_K2Node_InputActionEvent_53"},
    {"inventory", "PC_Player_C", "InpActEvt_QuickSlot5_K2Node_InputActionEvent_47"},
    {"inventory", "PC_Player_C", "InpActEvt_QuickSlot6_K2Node_InputActionEvent_48"},
    {"inventory", "PC_Player_C", "InpActEvt_QuickSlot7_K2Node_InputActionEvent_50"},
    {"inventory", "PC_Player_C", "InpActEvt_QuickSlot8_K2Node_InputActionEvent_52"},
    {"inventory", "PC_Player_C", "InpActEvt_QuickslotMenu_K2Node_InputActionEvent_58"},
    {"inventory", "PC_Player_C", "InpActEvt_HolsterHoldableItem_K2Node_InputActionEvent_39"},
    {"interaction", "BP_PlayerCharacter_C", "PressedInput_InteractAction"},
    {"building", "BP_PlayerCharacter_C", "PressedInput_ChoiceMenu"},  // Q: building and crafting
    {"combat", "BP_PlayerCharacter_C", "PressedInput_LeftAction"},
    {"combat", "BP_PlayerCharacter_C", "PressedInput_RightAction"},
    // a tool's hit on the world's trees, rocks and plants: the swing of a work (player_control.h) leaves them alone
    {"combat", "BP_MasterFoliage_C", "ToolInteract"},
    // villagers, bandits and traders are made by these two (the second on Oxbow's kind of map, which does not go through
    // the first: found in the game on 2026-11-26); those left out stay out until the world is loaded again
    {"npcs", "BP_NPC_Manager_C", "SpawnNPC"},
    {"npcs", "BP_NPC_Manager_C", "SpawnMultiNPC"},
    {"animals", "BP_SpawnPointWildAnimal_C", "SpawnAnimals"},
    {"animals", "BP_SpawnPointWildAnimal_C", "SpawnAnimalsOnDemand"},
    {"animals", "BP_AnimalsManager_C", "SpawnHusbandryAnimal"},
};

// The features this client can switch.
inline constexpr const char* kSwitchable[] = {"hud",      "sprint", "inventory", "interaction", "building",
                                              "combat",   "pause",  "npcs",      "animals",     "uierrors"};

class FeatureSwitches {
public:
    FeatureSwitches() {
        for (auto& flag : blocked_) flag = true;
    }
    // The features the server turned on; all others are off.
    void Apply(const std::set<std::string>& on) { on_ = on; }
    // Moves the blocks to what was asked for. `screenOpen`: one of the game's screens may be open (the book, the menu):
    // the book is closed by the same function that opens it, so it is blocked only once no screen is open.
    void Settle(bool screenOpen) {
        for (size_t i = 0; i < kCount; i++) {
            const bool block = !on_.count(kSwitchable[i]) && !lent_[i];
            if (block && !blocked_[i] && screenOpen && std::string_view(kSwitchable[i]) == "inventory") continue;
            blocked_[i] = block;
        }
    }
    bool On(std::string_view feature) const { return on_.count(std::string(feature)) != 0; }
    // Lifts the block of a feature for one call of the client's own (the game's horse the rider's mounting makes is
    // the animals' SpawnHusbandryAnimal): lend it, make the call, take it back. Game thread, at once.
    void Lend(std::string_view feature, bool lent) {
        for (size_t i = 0; i < kCount; i++) {
            if (feature != kSwitchable[i]) continue;
            lent_[i] = lent;
            blocked_[i] = !on_.count(kSwitchable[i]) && !lent;
        }
    }
    // What a switched block reads (true = the game's function does not run). Null for a feature not in the catalogue.
    const std::atomic<bool>* Blocked(std::string_view feature) const {
        for (size_t i = 0; i < kCount; i++)
            if (feature == kSwitchable[i]) return &blocked_[i];
        return nullptr;
    }
    // The features among these that this client cannot switch.
    static std::vector<std::string> Missing(const std::vector<std::string>& features) {
        std::vector<std::string> missing;
        for (const auto& feature : features) {
            bool known = false;
            for (const char* mine : kSwitchable) known = known || feature == mine;
            if (!known) missing.push_back(feature);
        }
        return missing;
    }

private:
    static constexpr size_t kCount = std::size(kSwitchable);
    std::set<std::string> on_;
    std::array<bool, kCount> lent_{};
    std::array<std::atomic<bool>, kCount> blocked_{};
};

}  // namespace mdmp::game
