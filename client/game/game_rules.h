// What multiplayer changes in the game: Blueprint functions that must not run (client/game/bp_hooks.h) and menu buttons
// that must not be there. The built-in rules apply as long as the client is loaded. They are undone only when it leaves
// a game that never entered a multiplayer world; after that the DLL stays, and they last until the game is closed
// (client/dll/dllmain.cpp). The "core" rules are those that protect the player's own saves: when one of them cannot be
// kept in place, Failure() says so and the client leaves the server.
//
// In a research build (CMake -DMDMP_RESEARCH=ON), hooks.cfg next to the DLL adds rules of its own; it is read again
// whenever it changes ('#' comments):
//     watch  Class.Function      log every call
//     block  Class.Function      the function's body does not run
//     hide   Class.Widget        keep that widget (a property of every instance of Class) out of sight
//     skip   Class.Function Then block it, and shortly afterwards call Then (no parameters) on the same object: for an
//                                intro, never start it and take the game's own "skip" way on
//     invoke Class.Function      call it once on the game mode, with empty parameters, ONLY while it is blocked
//     call gi.Function 1 2 ...   call it once with whole numbers on: gi = the game instance, gm = the game mode, pawn = the
//                                player's character, stats = its needs, inventory, controller, state = the player state,
//                                hud
//     set stats.Property 1       write a true/false or decimal-number property of one of those, once
//     load /Game/Path/Blueprint  load that blueprint's class, once (to read its defaults with the tools)
//     do foliage.pick 300    trees, rocks and plants (client/game/research_foliage.h): pick, hide, look
//     do field.spawn 600 400 500   the game's fields (client/game/research_field.h)
//     do player.order 1 2 ...    an order for the character, once (client/game/player_control.h): teleport x y z yaw,
//                                look pitch yaw, freeze 0|1,
//                                mark x y z (a ring on that place on the screen; 0 0 0 takes it away),
//                                sway degreesPerSecond pitch yaw (turns the view 15 degrees each way; 0 stops)
// Everything runs on the game thread.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "bp_hooks.h"
#include "unreal.h"

namespace mdmp::game {

struct Rule {
    enum class Kind { Watch, Block, Hide, Invoke, Call, Skip, Set, Order, Load };
    Kind kind;
    std::string owner, name;  // Class, function or widget; for a call: "gi" or "gm" and the function
    std::vector<int64_t> arguments{};
    std::string then{};       // Skip: what to call instead
    bool core = false;        // built in, and it protects the player's own saves
    const std::atomic<bool>* when = nullptr;  // a switched block: only while true (client/game/bp_hooks.h)
};

std::vector<Rule> ParseRules(const std::string& text);

class GameRules {
public:
    using Log = std::function<void(const std::string&)>;
    GameRules();
    void SetExtraRules(std::vector<Rule> rules);  // hooks.cfg
    // A built-in block that works only while `when` is true (the features, client/game/features.h). Like the others it
    // has to be in place for Complete(). Call before the first Tick.
    void AddSwitchedBlock(const std::string& owner, const std::string& name, const std::atomic<bool>* when);
    // Call every frame while a map (the menu or a game world, not the start-up map) has been there for a moment.
    // The rules are put on again for every new map, because maps load and unload classes.
    void Tick(Unreal& unreal, uintptr_t world, const Log& log);
    // Call every frame, also while a map is loading (it does nothing before the first Tick): patches a blocked function as
    // soon as the game loads it, and patches again what is no longer in place. It only reads the game and writes single bytes.
    void Guard(Unreal& unreal, const Log& log);
    // Every built-in block is in place, the switched ones too.
    bool Complete() const;
    // Empty, or why a core block cannot be kept. It stays set.
    const std::string& Failure() const { return failure_; }
    // The "do" orders of hooks.cfg that are due, in their order (research builds only).
    std::vector<Rule> TakeOrders() { return std::exchange(orders_, {}); }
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
    struct Pending {  // a function that is loaded but could not be patched yet (its script may still be arriving)
        ObjectRef function;
        size_t rule;
        uint64_t since;
        std::string why;
    };
    bool TryPatch(Unreal& unreal, size_t rule, uintptr_t function, std::string* why);
    void AddPending(Unreal& unreal, size_t rule, uintptr_t function, const std::string& why);
    void RetryPending(Unreal& unreal, const Log& log);
    void Verify(Unreal& unreal, const Log& log);
    int Missing() const;  // hooks of the active rules that are not in place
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
    std::set<std::string> awaited_;  // classes some rule still waits for
    std::vector<Pending> pending_;
    std::string failure_;
    bool watching_ = false;  // new objects are being followed
    int retries_ = 0;        // further looks after a class has appeared
    int missingLogged_ = -1;
    struct Follow {
        ObjectRef object;
        std::string function;
        uint64_t due;
    };
    std::vector<Follow> follows_;
    std::vector<Rule> orders_;
    uint64_t lastApply_ = 0, lastWatch_ = 0, lastVerify_ = 0, retryAt_ = 0;
    bool changed_ = true, invoke_ = false, failed_ = false;
    uintptr_t appliedWorld_ = 0;
    uint64_t lastReport_ = 0, lastHide_ = 0;
};

}  // namespace mdmp::game
