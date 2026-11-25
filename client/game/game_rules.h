// What multiplayer changes in the game: Blueprint functions that must not run (client/game/bp_hooks.h) and menu buttons
// that must not be there. The built-in rules apply as long as the client is loaded, and are undone when it leaves.
//
// For research, hooks.cfg next to the DLL adds rules of its own; it is read again whenever it changes ('#' comments):
//     watch  Class.Function      log every call
//     block  Class.Function      the function's body does not run
//     hide   Class.Widget        keep that widget (a property of every instance of Class) out of sight
//     skip   Class.Function Then block it, and shortly afterwards call Then (no parameters) on the same object: for an
//                                intro, never start it and take the game's own "skip" way on
//     invoke Class.Function      call it once on the game mode, with empty parameters, ONLY while it is blocked
//     call gi.Function 1 2 ...   call it once on the game instance (gm. = the game mode) with whole numbers
// Everything runs on the game thread.
#pragma once
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "bp_hooks.h"
#include "unreal.h"

namespace mdmp::game {

struct Rule {
    enum class Kind { Watch, Block, Hide, Invoke, Call, Skip };
    Kind kind;
    std::string owner, name;  // Class, function or widget; for a call: "gi" or "gm" and the function
    std::vector<int64_t> arguments{};
    std::string then{};       // Skip: what to call instead
};

std::vector<Rule> ParseRules(const std::string& text);

class GameRules {
public:
    using Log = std::function<void(const std::string&)>;
    GameRules();
    void SetExtraRules(std::vector<Rule> rules);  // hooks.cfg
    // Call every frame while a map (the menu or a game world, not the start-up map) has been there for a moment.
    // The rules are put on again for every new map, because maps load and unload classes.
    void Tick(Unreal& unreal, uintptr_t world, const Log& log);
    // Every built-in block is in place on the current map.
    bool Complete() const { return appliedWorld_ && !failed_ && missingBuiltIn_ == 0; }
    // Gives the game its buttons and functions back. False = the DLL must stay loaded.
    bool Remove(Unreal& unreal, const Log& log);

private:
    struct HiddenWidget {
        ObjectRef widget;
        uint8_t before;
    };
    struct Menu {
        ObjectRef instance;
        std::string owner;
        bool reported = false;
        uintptr_t listData = 0;          // the game's list of buttons we shortened ...
        std::vector<uintptr_t> before;   // ... and what it held
    };
    void ShortenList(Unreal& unreal, Menu& menu, const Log& log);
    void RestoreList(Unreal& unreal, Menu& menu);
    // `again`: same map, only what could not be done before (classes a map loads a little later)
    void Apply(Unreal& unreal, uintptr_t world, const Log& log, bool again);
    void AddMenu(Unreal& unreal, uintptr_t instance, const std::string& owner);
    void HideWidgets(Unreal& unreal, const Log& log);
    void ShowWidgetsAgain(Unreal& unreal);

    BlueprintHooks hooks_;
    std::vector<Rule> builtIn_, extra_, active_;
    std::vector<Menu> menus_;
    std::vector<HiddenWidget> hidden_;
    Function setVisibility_;
    std::vector<bool> done_;      // per active rule: patched (block / watch)
    std::set<std::string> menusDone_;
    int missing_ = 0, missingBuiltIn_ = 0;
    std::set<std::string> awaited_;  // classes some rule still waits for
    struct Follow {
        ObjectRef object;
        std::string function;
        uint64_t due;
    };
    std::vector<Follow> follows_;
    uint64_t lastApply_ = 0, lastWatch_ = 0, retryAt_ = 0;
    bool changed_ = true, invoke_ = false, failed_ = false;
    uintptr_t appliedWorld_ = 0;
    uint64_t lastReport_ = 0, lastHide_ = 0;
};

}  // namespace mdmp::game
