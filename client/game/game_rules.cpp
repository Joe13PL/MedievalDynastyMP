#include "game_rules.h"
#ifdef MDMP_RESEARCH
#include "game_data.h"
#endif

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <set>
#include <sstream>

namespace mdmp::game {

namespace {
constexpr uint8_t kCollapsed = 1;  // ESlateVisibility::Collapsed: not drawn, takes no room

// The menu moves through its own array "Buttons" with the keyboard (GameMenuIndex is the position), and every button
// remembers its position in "Index"; a click looks the button up by that number and acts by the button's NAME. So a
// hidden button also has to leave the array, and the others have to be renumbered.
struct ArrayHeader {
    uintptr_t data;
    int32_t num, max;
};
constexpr int32_t kMaxListed = 64;

// docs/roadmap.md, stage 1. The core: saving, loading and hosting from a save, blocked twice (at the menu's actions and
// where every path ends). It protects the player's own saves, and no server will be able to switch it off.
constexpr const char* kCoreRules = R"(
block GM_MedievalDynasty_C.BPI_QuickSave
block GM_MedievalDynasty_C.BPI_AutoSave
block GM_MedievalDynasty_C.BPI_SaveGameToSelectedSlot
block GM_MedievalDynasty_C.BPI_QuickLoad
block GM_MedievalDynasty_C.BPI_LoadGameFromSelectedSlot
block UI_GameMenu_C.Quicksave
block UI_GameMenu_C.Save
block UI_GameMenu_C.load
block UI_GameMenu_C.HostGameFromSave
block UI_LoadMenu_C.ConfirmSelection
)";
// The rest of what multiplayer changes (docs/roadmap.md, stages 1, S2 and M5), whatever a server says: no intros, no
// quests or tutorials of the game's own, no cheats, no photo mode, world settings or "Unstuck" (it would move the
// character past the server), no buttons for them. What a server can turn on (the inventory, NPCs, ...) is in
// client/game/features.h. Every function here and there is loaded in the main menu, so the client joins only with all
// of them in place (Complete()).
constexpr const char* kSessionRules = R"(
skip GM_MedievalDynasty_C.CreateValleyIntro SkipIntroToChange
skip GI_MedievalDynasty_C.CreateOxbowIntro SkipOxbowIntro
block GI_MedievalDynasty_C.CreateCutscene
block GI_MedievalDynasty_C.StartTutorialVideo
block UI_GameMenu_C.CheatMenuByGameMenu
block UI_GameMenu_C.PhotoMode
block UI_GameMenu_C.CustomizeGameSettings
# only the button: the game itself uses Unstuck_Server to bring back a character that falls out of the map
block UI_GameMenu_C.Unstuck
# no quests, their notes or tutorials
block BP_QuestManager_C.StartQuest
block PC_Player_C.CreateQuestNotification_BPI
block BP_PlayerCharacter_C.CreateQuestNotification_BPI
block PC_Player_C.TryToCreateHUDTutorial_BPI
block BP_PlayerCharacter_C.TryToCreateHUDTutorial_BPI
# cheats: the game allows them only in its debug mode; these are its gates and its cheat menu
block GI_MedievalDynasty_C.IsCheatVersion
block PC_Player_C.ExecuteCheat
block PC_Player_C.ToggleCM
block PC_Player_C.CheatMenu
# the server's buildings are placed with the game's ghost (client/game/buildings.h), but the ghost never becomes a
# building of the game's own
block BP_PlayerCharacter_C.CreateBuildingGhostServer
# the server's furniture is placed with the game's furniture ghost, which never becomes a piece of the game's own
block BP_PlayerCharacter_C.FinishFurnitureServer
# the server's fields are marked out with the game's field ghost, which never becomes a field of the game's own
block BP_PlayerCharacter_C.CreateFieldServer
block BP_PlayerCharacter_C.InitFieldServer
# the game's wheel of gestures (its own co-op's) opens with B, the key of the gamemode's building window
block BP_PlayerCharacter_C.PressedInput_EmoteMenu
# the game's character creator is only the preview of the server's own window (client/game/creator.h): what is picked
# is the server's to keep, so the creator's "accept" must not run
block UI_CharacterCreator_C.Accept
block UI_CharacterCreator_C.ConfirmHeld
hide UI_GameMenu_C.btn_QuickSave
hide UI_GameMenu_C.btn_Save
hide UI_GameMenu_C.btn_Load
hide UI_GameMenu_C.btn_PhotoMode
hide UI_GameMenu_C.btn_Customize
hide UI_GameMenu_C.btn_DebugMenu
hide UI_GameMenu_C.btn_Unstuck
)";
bool IsHook(Rule::Kind kind) { return kind == Rule::Kind::Watch || kind == Rule::Kind::Block || kind == Rule::Kind::Skip; }
std::string Label(const Rule& rule) { return rule.owner + "." + rule.name; }
constexpr uint64_t kPatchGraceMs = 2000;  // a function that has just appeared gets this long until its script is there
}  // namespace

#ifdef MDMP_RESEARCH
namespace {
// What a "call" or "set" of hooks.cfg works on.
uintptr_t ResearchTarget(Unreal& unreal, uintptr_t world, const std::string& name) {
    if (name == "gi") return unreal.Member(world, "OwningGameInstance");
    if (name == "gm") return unreal.Member(world, "AuthorityGameMode");
    LocalPlayer player;
    PlayerObjects objects;
    if (!unreal.ReadLocalPlayer(&player, &objects) || !player.inWorld) return 0;
    if (name == "pawn") return objects.pawn;
    if (name == "stats") return unreal.Member(objects.pawn, "BP_CharacterStatsComponent");
    if (name == "inventory") return unreal.Member(objects.pawn, "InventoryComponent");
    if (name == "anim") return unreal.Member(unreal.Member(objects.pawn, "Mesh"), "AnimScriptInstance");
    if (name == "tpcam") return unreal.Member(objects.pawn, "TP_Camera");
    if (name == "fpcam") return unreal.Member(objects.pawn, "FP_Camera");
    if (name == "tparm") return unreal.Member(objects.pawn, "TP_SpringArm");
    if (name == "fparm") return unreal.Member(objects.pawn, "FP_SpringArm");
    if (name == "movement") return unreal.Member(objects.pawn, "CharacterMovement");
    if (name == "capsule") return unreal.Member(objects.pawn, "CapsuleComponent");
    if (name == "mesh") return unreal.Member(objects.pawn, "Mesh");
    const uintptr_t controller = unreal.Member(objects.pawn, "Controller");
    if (name == "controller") return controller;
    if (name == "state") return unreal.Member(controller, "PlayerState");
    if (name == "hud") return unreal.Member(controller, "UI_PlayerHUDReference");
    return 0;
}
}  // namespace
#endif

std::vector<Rule> ParseRules(const std::string& text) {
    std::vector<Rule> rules;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line) && rules.size() < 100) {
        std::istringstream in(line);
        std::string verb, target;
        if (!(in >> verb >> target) || verb[0] == '#') continue;
        if (verb == "load") {
            rules.push_back({Rule::Kind::Load, target, "class"});
            continue;
        }
        const size_t dot = target.find('.');
        if (dot == std::string::npos || !dot || dot + 1 == target.size()) continue;
        Rule rule{Rule::Kind::Watch, target.substr(0, dot), target.substr(dot + 1)};
        if (verb == "block") rule.kind = Rule::Kind::Block;
        else if (verb == "hide") rule.kind = Rule::Kind::Hide;
        else if (verb == "invoke") rule.kind = Rule::Kind::Invoke;
        else if (verb == "skip") {
            rule.kind = Rule::Kind::Skip;
            if (!(in >> rule.then)) continue;
        }
        else if (verb == "call") {
            rule.kind = Rule::Kind::Call;
            long long value;
            while (in >> value && rule.arguments.size() < 8) rule.arguments.push_back(value);
        } else if (verb == "set") {
            rule.kind = Rule::Kind::Set;
            long long value;
            if (!(in >> value)) continue;
            rule.arguments.push_back(value);
        } else if (verb == "do") {
            rule.kind = Rule::Kind::Order;
            long long value;
            while (in >> value && rule.arguments.size() < 8) rule.arguments.push_back(value);
        } else if (verb != "watch") continue;
        rules.push_back(std::move(rule));
    }
    return rules;
}

GameRules::GameRules() : builtIn_(ParseRules(kCoreRules)) {
    for (Rule& rule : builtIn_) rule.core = true;
    for (Rule& rule : ParseRules(kSessionRules)) builtIn_.push_back(std::move(rule));
}

bool GameRules::Complete() const {
    // the active rules begin with the built-in ones, in their order
    if (!appliedWorld_ || !failure_.empty() || done_.size() < builtIn_.size()) return false;
    for (size_t i = 0; i < builtIn_.size(); i++)
        if (IsHook(builtIn_[i].kind) && !done_[i]) return false;
    return true;
}

void GameRules::AddSwitchedBlock(const std::string& owner, const std::string& name, const std::atomic<bool>* when) {
    Rule rule{Rule::Kind::Block, owner, name};
    rule.when = when;
    builtIn_.push_back(std::move(rule));
    changed_ = true;
}

int GameRules::Missing() const {
    int missing = 0;
    for (size_t i = 0; i < active_.size() && i < done_.size(); i++)
        if (IsHook(active_[i].kind) && !done_[i]) missing++;
    return missing;
}

bool GameRules::TryPatch(Unreal& unreal, size_t rule, uintptr_t function, std::string* why) {
    const auto mode = active_[rule].kind == Rule::Kind::Block  ? BlueprintHooks::Mode::Block
                      : active_[rule].kind == Rule::Kind::Skip ? BlueprintHooks::Mode::BlockAndCollect
                                                               : BlueprintHooks::Mode::Watch;
    if (!hooks_.Patch(unreal, function, mode, Label(active_[rule]), why, active_[rule].when)) return false;
    done_[rule] = true;
    return true;
}

void GameRules::AddPending(Unreal& unreal, size_t rule, uintptr_t function, const std::string& why) {
    for (const Pending& p : pending_)
        if (p.rule == rule && p.function.object == function) return;
    const ObjectRef ref = unreal.Reference(function);
    if (unreal.Alive(ref)) pending_.push_back({ref, rule, GetTickCount64(), why});
}

void GameRules::RetryPending(Unreal& unreal, const Log& log) {
    const uint64_t now = GetTickCount64();
    for (size_t i = 0; i < pending_.size();) {
        Pending& p = pending_[i];
        if (!done_[p.rule] && unreal.Alive(p.function)) {
            const Rule& rule = active_[p.rule];
            if (TryPatch(unreal, p.rule, p.function.object, &p.why)) {
                log("hooks: " + Label(rule) + " patched as soon as it was ready");
            } else if (now - p.since < kPatchGraceMs) {
                i++;
                continue;
            } else {
                const std::string text = "cannot patch " + Label(rule) + " although it is loaded (" + p.why + ")";
                log("hooks: " + text);
                if (rule.core && failure_.empty()) failure_ = text;
            }
        }
        pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void GameRules::Verify(Unreal& unreal, const Log& log) {
    for (const std::string& label : hooks_.DropStale(unreal)) {
        log("hooks: " + label + " is no longer in place (unloaded, or loaded anew)");
        for (size_t i = 0; i < active_.size(); i++)
            if (done_[i] && IsHook(active_[i].kind) && Label(active_[i]) == label) {
                done_[i] = false;
                awaited_.insert(active_[i].owner);
                retryAt_ = GetTickCount64() + 1;  // it may be there again already
            }
        if (menusDone_.erase(label)) {  // a menu's Construct is labelled with the menu's class
            awaited_.insert(label);
            retryAt_ = GetTickCount64() + 1;
        }
    }
}

void GameRules::Guard(Unreal& unreal, const Log& log) {
    if (!watching_ || failed_ || !hooks_.Ready()) return;
    const uint64_t now = GetTickCount64();
    if (now - lastVerify_ >= 250) {
        lastVerify_ = now;
        Verify(unreal, log);
    }
    // The game loads some classes only when they are first needed, and may load one anew with a map. Follow what appears:
    // a blocked function is patched at once, a menu class is looked at again by Tick.
    if (now - lastWatch_ >= (Missing() ? 50u : 100u)) {
        lastWatch_ = now;
        for (uintptr_t object : unreal.NewObjects()) {
            const std::string name = unreal.ObjectName(object);
            if (awaited_.count(name)) {
                retryAt_ = now + 1;
                retries_ = 2;
            }
            for (size_t i = 0; i < active_.size(); i++)
                if (!done_[i] && IsHook(active_[i].kind) && unreal.Matches(object, name, active_[i].name) &&
                    unreal.ClassName(object) == "Function" && unreal.OuterName(object) == active_[i].owner)
                    AddPending(unreal, i, object, "it has just appeared");
        }
    }
    RetryPending(unreal, log);
}

void GameRules::SetExtraRules(std::vector<Rule> rules) {
    extra_ = std::move(rules);
    changed_ = true;
    invoke_ = true;  // an invoke runs once for each version of the file
}

void GameRules::AddMenu(Unreal& unreal, uintptr_t instance, const std::string& owner) {
    if (!instance || unreal.ObjectName(instance).rfind("Default__", 0) == 0) return;
    for (const Menu& menu : menus_)
        if (menu.instance.object == instance && unreal.Alive(menu.instance)) return;
    const ObjectRef ref = unreal.Reference(instance);
    if (unreal.Alive(ref)) menus_.push_back({ref, owner});
}

void GameRules::Apply(Unreal& unreal, uintptr_t world, const Log& log, bool again) {
    lastApply_ = GetTickCount64();
    if (!again) {
        hooks_.RestorePatches(unreal, log);
        ShowWidgetsAgain(unreal);
        menus_.clear();
        menusDone_.clear();
        appliedWorld_ = world;
        changed_ = false;
        retryAt_ = 0;

        // the built-in rules first; the file cannot name a function twice
        active_.clear();
        pending_.clear();
        std::set<std::string> named;
        for (const auto* list : {&builtIn_, &extra_})
            for (const Rule& rule : *list)
                if (rule.kind == Rule::Kind::Invoke || rule.kind == Rule::Kind::Call || rule.kind == Rule::Kind::Set ||
                    rule.kind == Rule::Kind::Order || rule.kind == Rule::Kind::Load ||
                    named.insert(rule.owner + "." + rule.name).second)
                    active_.push_back(rule);
        done_.assign(active_.size(), false);
        missingLogged_ = -1;
    }
    if (failed_ || active_.empty()) return;
    if (!watching_) {
        unreal.NewObjects();  // before the search below: Guard is told about whatever appears after this
        watching_ = true;
    }

    const ULONGLONG started = GetTickCount64();

    std::set<std::string> menuClasses;
    for (const Rule& rule : active_)
        if (rule.kind == Rule::Kind::Hide && !menusDone_.count(rule.owner)) menuClasses.insert(rule.owner);

    // one pass over the objects for everything still to do: functions to patch, each menu's Construct
    std::vector<std::pair<std::string, std::string>> wanted = {{"SetVisibility", "Widget"}};
    const size_t fixed = wanted.size();
    for (size_t i = 0; i < active_.size(); i++)  // a "hide" or a "call" finds nothing, that is fine
        wanted.emplace_back(done_[i] ? std::string() : active_[i].name, active_[i].owner);
    for (const std::string& owner : menuClasses) wanted.emplace_back("Construct", owner);
    const auto found = unreal.FindObjects(wanted);

    if (!hooks_.Ready()) {
        std::string why;
        const uintptr_t instance = unreal.Member(world, "OwningGameInstance");
        if (!instance || !hooks_.Prepare(unreal, instance, &why)) {
            failed_ = true;
            if (why.empty()) why = "no game instance";
            failure_ = "the blocks cannot be set up: " + why;
            log("RULES NOT ACTIVE: " + why);
            return;
        }
        log("hooks: self-test passed (the handler is reached, the VM frame fits, an instruction is handed on)");
    }
    setVisibility_ = unreal.Describe(found[0]);

    int added = 0;
    awaited_.clear();
    std::string absent;
    for (size_t i = 0; i < active_.size(); i++) {
        const Rule& rule = active_[i];
        if (!IsHook(rule.kind) || done_[i]) continue;
        std::string why = "no such function is loaded";
        if (found[fixed + i]) {
            if (TryPatch(unreal, i, found[fixed + i], &why)) {
                added++;
                continue;
            }
            AddPending(unreal, i, found[fixed + i], why);
        }
        awaited_.insert(rule.owner);
        absent += (absent.empty() ? "" : ", ") + Label(rule) + " (" + why + ")";
    }
    // menus made later tell us themselves, when they are put on the screen; those that exist already are looked up now
    size_t next = fixed + active_.size();
    for (const std::string& owner : menuClasses) {
        std::string why;
        if (found[next] && hooks_.Patch(unreal, found[next], BlueprintHooks::Mode::Collect, owner, &why)) {
            menusDone_.insert(owner);
            for (uintptr_t instance : unreal.FindInstances(owner)) AddMenu(unreal, instance, owner);
        }
        if (!menusDone_.count(owner)) awaited_.insert(owner);
        next++;
    }
    const int missing = Missing();
    if (!again || added || missing != missingLogged_) {
        missingLogged_ = missing;
        int blocks = 0, patched = 0;
        for (size_t i = 0; i < active_.size(); i++)
            if (IsHook(active_[i].kind)) blocks++, patched += done_[i];
        log("hooks: " + std::to_string(patched) + " of " + std::to_string(blocks) + " function(s) patched, " +
            std::to_string(menus_.size()) + " menu(s) known, in " + std::to_string(GetTickCount64() - started) + " ms" +
            (absent.empty() ? std::string() : "; not yet: " + absent));
    }
    lastHide_ = 0;
    HideWidgets(unreal, log);

#ifdef MDMP_RESEARCH
    if (!invoke_) return;
    const uintptr_t mode = unreal.Member(world, "AuthorityGameMode");
    invoke_ = false;
    for (const Rule& rule : active_) {
        if (rule.kind == Rule::Kind::Order) {
            orders_.push_back(rule);
            continue;
        }
        if (rule.kind == Rule::Kind::Load) {
            GameData data;
            std::string problem;
            const bool loaded = data.Prepare(unreal, &problem) && data.LoadClass(unreal, rule.owner) != 0;
            log("load " + rule.owner + (loaded ? ": loaded" : " FAILED " + problem));
            continue;
        }
        if (rule.kind != Rule::Kind::Call && rule.kind != Rule::Kind::Set) continue;
        const uintptr_t target = ResearchTarget(unreal, world, rule.owner);
        std::string why = "no such target";
        if (rule.kind == Rule::Kind::Set) {
            const std::string what = "set " + rule.owner + "." + rule.name + " " + std::to_string(rule.arguments[0]);
            const std::string type = target ? unreal.PropertyType(target, rule.name.c_str()) : std::string();
            const bool done = type == "BoolProperty" ? unreal.SetBool(target, rule.name.c_str(), rule.arguments[0] != 0)
                              : type == "FloatProperty" ? unreal.SetFloat(target, rule.name.c_str(), static_cast<float>(rule.arguments[0]))
                                                        : false;
            log(what + (done ? std::string() : " FAILED: " + (type.empty() ? "no such property" : "a " + type)));
            continue;
        }
        std::string text = rule.owner + "." + rule.name;
        for (int64_t value : rule.arguments) text += " " + std::to_string(value);
        log("call " + text);  // before it runs: if the game dies in it, the log says where
        if (!target || !unreal.CallByName(target, rule.name, rule.arguments, &why)) {
            log("call " + text + " FAILED: " + why);
            break;  // later calls build on earlier ones
        }
    }
    for (size_t i = 0; i < active_.size(); i++) {
        const Rule& rule = active_[i];
        if (rule.kind != Rule::Kind::Invoke) continue;
        const std::string name = rule.owner + "." + rule.name;
        // never run the real thing: this command exists to try a block
        if (!found[fixed + i] || !mode || !hooks_.Blocks(unreal, found[fixed + i])) {
            log("hooks: invoke " + name + " refused: it is not blocked");
            continue;
        }
        const Function description = unreal.Describe(found[fixed + i]);
        Call call(description);
        log("hooks: invoking " + name + (unreal.Invoke(mode, call) ? "" : " FAILED"));
        hooks_.Report(log);
    }
#endif
}

void GameRules::ShortenList(Unreal& unreal, Menu& menu, const Log& log) {
    const uintptr_t instance = menu.instance.object;
    const int32_t listAt = unreal.PropertyOffset(instance, "Buttons");
    ArrayHeader list{};
    if (listAt < 0 || !unreal.Read(instance + listAt, &list, sizeof(list)) || list.num <= 0 || list.num > list.max || list.num > kMaxListed)
        return;
    std::vector<uintptr_t> now(static_cast<size_t>(list.num)), kept;
    if (!unreal.Read(list.data, now.data(), now.size() * 8)) return;
    std::set<uintptr_t> gone;
    for (const Rule& rule : active_)
        if (rule.kind == Rule::Kind::Hide && rule.owner == menu.owner)
            if (const uintptr_t widget = unreal.Member(instance, rule.name.c_str())) gone.insert(widget);
    for (uintptr_t widget : now)
        if (!gone.count(widget)) kept.push_back(widget);
    if (kept.size() == now.size() || kept.empty()) return;

    // every button must know its position, or we leave the list as it is
    for (uintptr_t widget : now)
        if (unreal.PropertyOffset(widget, "Index") < 0) return;

    const int32_t selectedAt = unreal.PropertyOffset(instance, "GameMenuIndex");
    int32_t selected = 0;
    uintptr_t selectedButton = 0;
    if (selectedAt > 0 && unreal.Read(instance + selectedAt, &selected, 4) && selected >= 0 && selected < list.num)
        selectedButton = now[static_cast<size_t>(selected)];

    menu.listData = list.data;
    menu.before = now;
    const int32_t count = static_cast<int32_t>(kept.size());
    // elements first, the count last: whatever reads in between sees valid buttons
    if (!unreal.Write(list.data, kept.data(), kept.size() * 8)) return;
    unreal.Write(instance + listAt + offsetof(ArrayHeader, num), &count, 4);
    selected = 0;
    for (int32_t i = 0; i < count; i++) {
        const uintptr_t widget = kept[static_cast<size_t>(i)];
        unreal.Write(widget + unreal.PropertyOffset(widget, "Index"), &i, 4);
        if (widget == selectedButton) selected = i;
    }
    if (selectedAt > 0) unreal.Write(instance + selectedAt, &selected, 4);
    log("menu " + menu.owner + ": the keyboard list has " + std::to_string(count) + " of " + std::to_string(list.num) + " buttons");
}

void GameRules::RestoreList(Unreal& unreal, Menu& menu) {
    if (menu.before.empty() || !unreal.Alive(menu.instance)) return;
    const uintptr_t instance = menu.instance.object;
    const int32_t listAt = unreal.PropertyOffset(instance, "Buttons");
    ArrayHeader list{};
    // only into the very same array, which still has room for what it held
    if (listAt < 0 || !unreal.Read(instance + listAt, &list, sizeof(list)) || list.data != menu.listData ||
        list.max < static_cast<int32_t>(menu.before.size()))
        return;
    const int32_t count = static_cast<int32_t>(menu.before.size());
    if (!unreal.Write(list.data, menu.before.data(), menu.before.size() * 8)) return;
    unreal.Write(instance + listAt + offsetof(ArrayHeader, num), &count, 4);
    for (int32_t i = 0; i < count; i++) {
        const uintptr_t widget = menu.before[static_cast<size_t>(i)];
        const int32_t at = unreal.PropertyOffset(widget, "Index");
        if (at > 0) unreal.Write(widget + at, &i, 4);
    }
    menu.before.clear();
}

void GameRules::HideWidgets(Unreal& unreal, const Log& log) {
    if (!setVisibility_.object) return;
    for (auto menu = menus_.begin(); menu != menus_.end();) {
        if (!unreal.Alive(menu->instance)) {
            menu = menus_.erase(menu);
            continue;
        }
        int count = 0;
        for (const Rule& rule : active_) {
            if (rule.kind != Rule::Kind::Hide || rule.owner != menu->owner) continue;
            const uintptr_t widget = unreal.Member(menu->instance.object, rule.name.c_str());
            const int32_t offset = widget ? unreal.PropertyOffset(widget, "Visibility") : -1;
            uint8_t now = kCollapsed;
            if (offset < 0 || !unreal.Read(widget + offset, &now, 1) || now == kCollapsed) continue;
            Call call(setVisibility_);
            call.Set("InVisibility", kCollapsed);
            if (!unreal.Invoke(widget, call)) continue;
            // what it was before the first time, to give it back
            const bool known = std::any_of(hidden_.begin(), hidden_.end(), [&](const HiddenWidget& h) { return h.widget.object == widget; });
            if (!known) hidden_.push_back({unreal.Reference(widget), now});
            count++;
        }
        if (count && !menu->reported) {
            menu->reported = true;
            log("menu " + menu->owner + ": " + std::to_string(count) + " button(s) taken out");
        }
        ShortenList(unreal, *menu, log);
        ++menu;
    }
}

void GameRules::ShowWidgetsAgain(Unreal& unreal) {
    for (Menu& menu : menus_) RestoreList(unreal, menu);
    for (const HiddenWidget& h : hidden_) {
        if (!unreal.Alive(h.widget)) continue;
        Call call(setVisibility_);
        call.Set("InVisibility", h.before);
        unreal.Invoke(h.widget.object, call);
    }
    hidden_.clear();
}

void GameRules::Tick(Unreal& unreal, uintptr_t world, const Log& log) {
    const uint64_t now = GetTickCount64();
    if (changed_ || world != appliedWorld_) {
        Apply(unreal, world, log, false);
    } else if (!failed_ && ((retryAt_ && now >= retryAt_) || (Missing() && now - lastApply_ >= 60000))) {
        // a class a rule waits for has appeared; once in a while look through everything anyway
        const bool fromWatch = retryAt_ != 0;
        const int before = Missing();
        const size_t menusBefore = menusDone_.size();
        retryAt_ = 0;
        Apply(unreal, world, log, true);
        // the class can appear a moment before its functions are ready: another look shortly
        if (fromWatch && retries_ > 0 && Missing() == before && menusDone_.size() == menusBefore) {
            retries_--;
            retryAt_ = now + 100;
        }
    }
    bool fresh = false;
    for (const auto& [instance, label] : hooks_.TakeCollected()) {
        bool skipped = false;
        for (const Rule& rule : active_)
            if (rule.kind == Rule::Kind::Skip && label == rule.owner + "." + rule.name) {
                follows_.push_back({unreal.Reference(instance), rule.then, now + 300});
                skipped = true;
            }
        if (!skipped) {
            AddMenu(unreal, instance, label);  // a menu's Construct is labelled with the menu's class
            fresh = true;
        }
    }
    for (size_t i = 0; i < follows_.size();) {
        if (now < follows_[i].due) {
            i++;
            continue;
        }
        const Follow follow = follows_[i];
        follows_.erase(follows_.begin() + static_cast<std::ptrdiff_t>(i));
        std::string why = "the object is gone";
        const bool done = unreal.Alive(follow.object) && unreal.CallByName(follow.object.object, follow.function, {}, &why);
        log("skipped: " + follow.function + (done ? std::string() : " FAILED: " + why));
    }
    // at once for a menu that has just appeared, otherwise now and then in case the game shows a button again
    if (fresh || now - lastHide_ >= 100) {
        lastHide_ = now;
        HideWidgets(unreal, log);
    }
    if (now - lastReport_ >= 500) {
        lastReport_ = now;
        hooks_.Report(log);
    }
}

bool GameRules::Remove(Unreal& unreal, const Log& log) {
    ShowWidgetsAgain(unreal);
    menus_.clear();
    pending_.clear();
    watching_ = false;
    return hooks_.Remove(unreal, log);
}

}  // namespace mdmp::game
