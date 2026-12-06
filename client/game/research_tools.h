// Research (CMake -DMDMP_RESEARCH=ON only): taking a tool into the local character's own hand as the game does it, from
// one of its quick slots, and swinging it. hooks.cfg:
//     do tools.log 0          logs what the game's inventory and quick slots hold, and what is in the hand
//     do tools.give 0         puts one of the listed items into the game's inventory (kTools in research_tools.cpp)
//     do tools.assign 0 0     quick slot, item: assigns the item to the slot (the game's AssignToQuickSlot_NoSplit)
//     do tools.draw 0         SelectQuickSlot(slot, draw)
//     do tools.holster 0      the game's own key for putting it away
//     do tools.swing 0        the left mouse button pressed and let go (1: only pressed, 2: only let go)
//     do tools.montage 0 0    the held tool's first combo montages (0: first person, 1: third): plays the numbered one
//     do tools.clear 0        takes it all out again
// While anything was given, the inventory is not emptied (PlayerControl::KeepItems).
#pragma once
#ifdef MDMP_RESEARCH
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "game_data.h"
#include "player_control.h"
#include "unreal.h"

namespace mdmp::game {

class ToolsResearch {
public:
    using Log = std::function<void(const std::string&)>;
    void Order(Unreal& unreal, const PlayerObjects& objects, PlayerControl& control, const std::string& name,
               const std::vector<int64_t>& arguments, const Log& log);

private:
    void Report(Unreal& unreal, const PlayerObjects& objects, const char* when, const Log& log);

    GameData data_;
    bool prepared_ = false;
};

}  // namespace mdmp::game
#endif
