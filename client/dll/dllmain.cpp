// mdmp_client.dll, loaded into the game by the launcher.
// It applies the multiplayer rules to the game (no saving or loading, client/game/game_rules.h) and the server's ones
// (which features of the game are on), takes the player into the world when the server asks, sends the local player's
// position, shows the other players as avatars, and draws the server's windows on the game's frames (client/game/game_ui.h).
//
// Once the game has been in a multiplayer world, the DLL stays until the game is closed and keeps the rules in place,
// also without a server: nothing of that world may end up in the player's own saves.
//
// Three threads: ours does the network; everything that touches the game runs on the game thread
// (client/game/game_thread); RmlUi runs on the thread that shows the frames.
#include <windows.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>

#include "../../shared/sha256.h"
#include "../core/client.h"
#include "../core/clock.h"
#include "../core/interpolation.h"
#include "../core/paths.h"
#include "../game/avatars.h"
#include "../game/game_rules.h"
#include "../game/game_thread.h"
#include "../game/game_ui.h"
#include "../game/overlay.h"
#include "../game/own_windows.h"
#include "../game/player_control.h"
#include "../game/present_hook.h"
#include "../game/unreal.h"

namespace {

HMODULE g_module = nullptr;
bool g_stayLoaded = false;

constexpr double kRemoteTimeoutMs = 3000;     // no news for this long: out of sight
constexpr ULONGLONG kWorldSettleMs = 3000;   // a new world gets this long before we create anything in it
constexpr ULONGLONG kMenuSettleMs = 3500;    // and the main menu this long before we leave it for the world
constexpr ULONGLONG kReturnAgainMs = 20000;  // how long the way back to the main menu may take before it is asked for again
constexpr ULONGLONG kEnterSettleMs = 1000;   // a character in the world gets this long before it is put somewhere

class LogFile {
public:
    explicit LogFile(const std::filesystem::path& path) { file_ = _wfsopen(path.c_str(), L"wb", _SH_DENYWR); }
    ~LogFile() {
        if (file_) std::fclose(file_);
    }
    void Line(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!file_) return;
        SYSTEMTIME t;
        GetLocalTime(&t);
        std::fprintf(file_, "%02u:%02u:%02u.%03u %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, text.c_str());
        std::fflush(file_);
    }

private:
    FILE* file_ = nullptr;
    std::mutex mutex_;
};

// What the two threads hand each other. Everything in here is guarded by `mutex`.
struct Shared {
    std::mutex mutex;
    std::map<uint16_t, mdmp::Track> remotes;  // network -> game
    mdmp::game::LocalPlayer local;            // game -> network
    double localTime = 0;                     // when the game thread read it
    bool localFresh = false;
    std::vector<mdmp::game::Rule> hooks;      // network thread -> game (hooks.cfg)
    bool hooksChanged = false;
    bool welcomed = false;                    // network -> game: a server has let this session in (stays true)
    std::set<std::string> features;           // network -> game: the features of the game the server turned on
    bool featuresChanged = false;
    bool enterPending = false;                // network -> game: the server asks for the player to be in the world
    uint32_t enterEpoch = 0;                  // ... in this entry
    mdmp::SpawnPlace enterPlace;              // ... there
    uint32_t arrivedEpoch = 0;                // game -> network: the player is there (0 = nothing to tell)
    bool serverGone = false;                  // network -> game: there is no server any more
    bool leftWorld = false;                   // game -> network: the multiplayer world was left for the main menu
};

// The work on the game thread, once per frame.
class GameSide {
public:
    GameSide(mdmp::game::Unreal& unreal, mdmp::game::Avatars& avatars, mdmp::game::GameRules& hooks,
             mdmp::game::PlayerControl& control, mdmp::game::GameUi& windows, bool canSpawn, Shared& shared, LogFile& log)
        : unreal_(unreal), avatars_(avatars), hooks_(hooks), control_(control), windows_(windows), canSpawn_(canSpawn),
          shared_(shared), log_(log) {}

    void Tick() {
        mdmp::game::LocalPlayer player;
        mdmp::game::PlayerObjects objects;
        const double frameTime = mdmp::NowMs();
        if (!unreal_.ReadLocalPlayer(&player, &objects)) return;
        const std::string where = player.world + " / " + player.pawnClass + (player.inWorld ? "" : " (not in the game world)") +
                                  (player.attached ? " (attached)" : "");
        if (where != lastWhere_) log_.Line("player: " + (lastWhere_ = where));

        std::map<uint16_t, mdmp::MoveState> wanted;
        bool welcomed = false, serverGone = false;
        {
            std::lock_guard<std::mutex> lock(shared_.mutex);
            welcomed = shared_.welcomed;
            serverGone = shared_.serverGone;
            if (shared_.featuresChanged) {
                shared_.featuresChanged = false;
                ApplyFeatures(shared_.features);
            }
            shared_.local = player;
            shared_.localTime = frameTime;
            shared_.localFresh = true;
            if (shared_.hooksChanged) {
                shared_.hooksChanged = false;
                hooks_.SetExtraRules(shared_.hooks);
            }
            for (auto& [id, track] : shared_.remotes) {
                mdmp::MoveState state;
                if (!removing_ && frameTime - track.LastArrival() < kRemoteTimeoutMs && track.Sample(frameTime, &state)) wanted[id] = state;
            }
        }
        const auto logLine = [this](const std::string& text) { log_.Line(text); };
        if (welcomed && player.inWorld) Latch("the player is in a world while this client is on a server");
        if (removing_) {
            if (removed_) return;
            if (!latched_) {
                if (canSpawn_) avatars_.RemoveAll(unreal_, logLine);
                hooksGone_ = hooks_.Remove(unreal_, logLine);
                removed_ = true;
                return;
            }
            removing_ = false;  // too late to take the rules out: they stay
            refused_ = true;
        }
        hooks_.Guard(unreal_, logLine);  // also while a map is loading
        CheckProtection();
        if (!player.inWorld) avatars_.Forget();  // leaving the world destroys its actors
        // nothing is touched while the engine starts up, or in the first moments of a map
        if (!objects.world || !objects.gameInstance || player.world == "Map_Init") {
            worldSince_ = 0;
            return;
        }
        const ULONGLONG now = GetTickCount64();
        if (objects.world != world_ || !worldSince_) {
            world_ = objects.world;
            worldSince_ = now;
        }
        if (now - worldSince_ < kWorldSettleMs) return;
        hooks_.Tick(unreal_, objects.world, logLine);
        CheckProtection();
        ControlPlayer(player, objects, logLine);
        LeaveWorld(player, objects, serverGone, now);
        if (!serverGone) {
            JoinWorld(player, objects, now);
            Enter(player, objects, now, logLine);
        }
        if (canSpawn_ && player.inWorld && !left_) avatars_.Update(unreal_, objects, wanted, logLine);
    }

    // The multiplayer world is never played without its server (docs/roadmap.md, S5): once there is no server, the game's
    // own way back to the main menu is taken. When the player goes there first (the Esc menu's "Menu główne"), the
    // network thread is told to leave the server. No other world is played afterwards either: saving stays blocked until
    // the game is closed, so whatever was played there would be lost.
    void LeaveWorld(const mdmp::game::LocalPlayer& player, const mdmp::game::PlayerObjects& objects, bool serverGone,
                    ULONGLONG now) {
        if (!latched_ || protectionFailed_) return;  // with the protection gone, nothing of the game is set in motion
        if (player.inWorld && !left_) {
            wasInWorld_ = true;
        } else if (wasInWorld_ && !left_ && player.world == "Map_MainMenu") {
            left_ = true;
            log_.Line("left the multiplayer world for the main menu");
            std::lock_guard<std::mutex> lock(shared_.mutex);
            shared_.leftWorld = true;
        }
        if (!player.inWorld || (!serverGone && !left_) || now < nextReturn_) return;
        nextReturn_ = now + kReturnAgainMs;  // if the game has not left by then, ask again
        const uintptr_t mode = unreal_.Member(objects.world, "AuthorityGameMode");
        std::string why;
        log_.Line(left_ ? "a world was entered after leaving the multiplayer one: back to the main menu"
                        : "no server: back to the main menu");
        // what the Esc menu's "Menu główne" calls; the game's intro stays skipped, as set when joining
        if (!unreal_.CallByName(mode, "ReturnToMainMenu", {0}, &why))
            log_.Line("the way back to the main menu failed: " + why);
    }

    // The character in a multiplayer world: no needs, damage or death of the game's own, an empty inventory, no pause,
    // and no HUD of the game.
    void ControlPlayer(const mdmp::game::LocalPlayer& player, const mdmp::game::PlayerObjects& objects,
                       const std::function<void(const std::string&)>& logLine) {
        for (const mdmp::game::Rule& order : hooks_.TakeOrders()) {  // research builds only: there are none otherwise
            if (order.owner != "player" || !player.inWorld) {
                logLine("order " + order.owner + "." + order.name + " refused: no character in the world");
                continue;
            }
            const auto& a = order.arguments;
            if (order.name == "teleport" && a.size() == 4)
                control_.Teleport(unreal_, objects, static_cast<float>(a[0]), static_cast<float>(a[1]), static_cast<float>(a[2]),
                                  static_cast<float>(a[3]), logLine);
            else if (order.name == "look" && a.size() == 2)
                control_.Look(unreal_, objects, static_cast<float>(a[0]), static_cast<float>(a[1]), logLine);
#ifdef MDMP_RESEARCH
            else if (order.name == "mark" && a.size() == 3) ShowMarker(a);
            else if (order.name == "npclook" && a.size() == 6) avatars_.TryVillagerLook(unreal_, a, logLine);
            else if (order.name == "sway" && a.size() == 3) {  // degrees a second at most, pitch, yaw in the middle; 0 stops
                spinSpeed_ = static_cast<float>(a[0]);
                spinPitch_ = static_cast<float>(a[1]);
                spinYaw_ = static_cast<float>(a[2]);
                spinSince_ = GetTickCount64();
            }
#endif
            else if (order.name == "freeze" && a.size() == 1) control_.Freeze(a[0] != 0);
            else if (order.name == "hud" && a.size() == 1) control_.HideHud(a[0] == 0);
            else if (order.name == "sprint" && a.size() == 1) control_.BlockSprint(a[0] == 0);
            else logLine("order " + order.owner + "." + order.name + " is not known");
        }
        if (latched_ && player.inWorld && !left_) control_.Tick(unreal_, objects, logLine);
#ifdef MDMP_RESEARCH
        if (player.inWorld) FollowMarker(objects, logLine);
#endif
    }

#ifdef MDMP_RESEARCH
    // "do player.mark x y z": a ring from our own RmlUi on that place, moved every frame by the game's projection (0 0 0
    // takes it away). With "do player.sway" a screenshot shows how far the ring lags behind the turning view.
    void ShowMarker(const std::vector<int64_t>& a) {
        mark_ = {static_cast<float>(a[0]), static_cast<float>(a[1]), static_cast<float>(a[2])};
        marking_ = a[0] != 0 || a[1] != 0 || a[2] != 0;
        markLogged_ = false;
        if (!marking_) return windows_.Hide(kMarkDoc);
        windows_.ShowOwn(kMarkDoc, "mdmp/mark.rml", R"RML(<rml><head><style>
.mark { position: absolute; width: 22px; height: 22px; margin-left: -14px; margin-top: -14px; border: 3px #ff2020;
        border-radius: 14px; }
.dot { position: absolute; width: 4px; height: 4px; margin-left: -2px; margin-top: -2px; background-color: #ff2020; }
</style></head><body data-model="server">
<div class="mark" data-if="on" data-style-left="x + 'px'" data-style-top="y + 'px'"></div>
<div class="dot" data-if="on" data-style-left="x + 'px'" data-style-top="y + 'px'"></div>
</body></rml>)RML", false, R"({"on":false,"x":0,"y":0})");
    }
    void FollowMarker(const mdmp::game::PlayerObjects& objects, const std::function<void(const std::string&)>& logLine) {
        if (spinSpeed_ != 0) {
            constexpr float kEachWay = 15.0f;  // degrees; fastest when it passes the middle
            const float seconds = static_cast<float>(GetTickCount64() - spinSince_) / 1000.0f;
            control_.Look(unreal_, objects, spinPitch_, spinYaw_ + kEachWay * std::sin(spinSpeed_ / kEachWay * seconds), logLine);
        }
        if (!marking_) return;
        float x = 0, y = 0;
        const bool on = control_.Project(unreal_, objects, mark_[0], mark_[1], mark_[2], &x, &y);
        char data[96];
        std::snprintf(data, sizeof(data), "{\"on\":%s,\"x\":%.1f,\"y\":%.1f}", on ? "true" : "false", x, y);
        windows_.SetData(kMarkDoc, data);
        if (!markLogged_ && ++markFrames_ > 30) {
            markLogged_ = true;
            markFrames_ = 0;
            logLine(std::string("mark on the screen: ") + data);
        }
    }
    static constexpr const char* kMarkDoc = "mdmp:mark";
    std::array<float, 3> mark_{};
    bool marking_ = false, markLogged_ = false;
    int markFrames_ = 0;
    float spinSpeed_ = 0, spinPitch_ = 0, spinYaw_ = 0;
    ULONGLONG spinSince_ = 0;
#endif

    // The features of the game the server turned on (shared/protocol.h, kFeatures: this client switches all of them).
    void ApplyFeatures(const std::set<std::string>& on) {
        control_.HideHud(!on.count("hud"));
        control_.BlockSprint(!on.count("sprint"));
    }

    // Once the character is in the world: put where the server asked, and the server is told it is there.
    void Enter(const mdmp::game::LocalPlayer& player, const mdmp::game::PlayerObjects& objects, ULONGLONG now,
               const std::function<void(const std::string&)>& logLine) {
        if (!player.inWorld) {
            inWorldSince_ = 0;
            return;
        }
        if (!inWorldSince_) inWorldSince_ = now;
        if (!latched_ || left_ || now - inWorldSince_ < kEnterSettleMs) return;
        mdmp::SpawnPlace place;
        uint32_t epoch = 0;
        {
            std::lock_guard<std::mutex> lock(shared_.mutex);
            if (!shared_.enterPending) return;
            place = shared_.enterPlace;
            epoch = shared_.enterEpoch;
        }
        if (place.map != joinedMap_) {
            if (mapRefused_ != epoch) {
                mapRefused_ = epoch;
                log_.Line("the server asks for another map, " + place.map + ": this client cannot change maps in the world yet");
            }
            return;
        }
        if (place.hasPlace) control_.Teleport(unreal_, objects, place.x, place.y, place.z, place.yaw, logLine);
        log_.Line("in the world, as the server asked (entry " + std::to_string(epoch) + ")");
        std::lock_guard<std::mutex> lock(shared_.mutex);
        shared_.arrivedEpoch = epoch;
        if (shared_.enterEpoch == epoch) shared_.enterPending = false;
    }

    // From the main menu straight into a new world, without a click: the calls the game's own start and load menus make.
    // When the server asks (EnterWorld); only with every block in place (a new game must not write a save over the
    // player's own), and only once.
    void JoinWorld(const mdmp::game::LocalPlayer& player, const mdmp::game::PlayerObjects& objects, ULONGLONG now) {
        if (joinDone_ || player.world != "Map_MainMenu" || now - worldSince_ < kMenuSettleMs) return;
        std::string mapName;
        {
            std::lock_guard<std::mutex> lock(shared_.mutex);
            if (!shared_.enterPending) return;
            mapName = shared_.enterPlace.map;
        }
        const mdmp::MapChoice* map = mdmp::FindMap(mapName);
        if (!map) {
            if (!joinWarned_) log_.Line("not joining the world: this client does not know the server's map '" + mapName + "'");
            joinWarned_ = true;
            return;
        }
        if (!hooks_.Complete()) {
            if (!joinWarned_) log_.Line("not joining the world: the multiplayer rules are not all in place yet");
            joinWarned_ = true;
            return;
        }
        joinDone_ = true;
        joinedMap_ = mapName;
        Latch("entering the multiplayer world");  // before the first step: from here on there is no way back
        const uintptr_t mode = unreal_.Member(objects.world, "AuthorityGameMode");
        // Not the game mode's StartGame: it sets the map itself and so overrides the choice.
        struct Step {
            uintptr_t target;
            const char* function;
            std::vector<int64_t> arguments;
        };
        const Step steps[] = {{objects.gameInstance, "SetSkipIntro", {1}},
                              {objects.gameInstance, "SetSkipMainMenu", {1}},
                              {objects.gameInstance, "SetFromSave_BPI", {0}},
                              {mode, "SetMapToLoad_BPI", {map->gameValue}},
                              {mode, "LoadMap_BPI", {0}}};  // 0 = not as a host of the game's own co-op
        log_.Line("joining the world: map " + mapName);
        for (const Step& step : steps) {
            std::string why;
            if (!unreal_.CallByName(step.target, step.function, step.arguments, &why)) {
                log_.Line(std::string("joining the world failed at ") + step.function + ": " + why);
                return;
            }
        }
    }

    std::atomic<bool> removing_{false};
    std::atomic<bool> removed_{false};
    std::atomic<bool> refused_{false};  // asked to remove, but latched
    std::atomic<bool> hooksGone_{false};
    std::atomic<bool> latched_{false};  // the game entered a multiplayer world: the rules stay until it is closed
    std::atomic<bool> protectionFailed_{false};
    std::string failure_;  // written once, before protectionFailed_ is set

private:
    void Latch(const char* why) {
        if (latched_.exchange(true)) return;
        log_.Line(std::string("saving and loading now stay blocked until the game is closed: ") + why);
    }
    void CheckProtection() {
        if (protectionFailed_ || hooks_.Failure().empty()) return;
        failure_ = hooks_.Failure();
        protectionFailed_ = true;
    }

    mdmp::game::Unreal& unreal_;
    mdmp::game::Avatars& avatars_;
    mdmp::game::GameRules& hooks_;
    mdmp::game::PlayerControl& control_;
    mdmp::game::GameUi& windows_;
    const bool canSpawn_;
    Shared& shared_;
    LogFile& log_;
    std::string lastWhere_;
    uintptr_t world_ = 0;
    ULONGLONG worldSince_ = 0;
    bool joinDone_ = false, joinWarned_ = false;
    bool wasInWorld_ = false, left_ = false;  // the multiplayer world has been entered; and left again
    std::string joinedMap_;                   // the map the game was taken to
    ULONGLONG inWorldSince_ = 0;
    uint32_t mapRefused_ = 0;
    ULONGLONG nextReturn_ = 0;
};

// Finds the game's structures, then hands all game access to the game thread. Runs on our thread.
class GameLink {
public:
    GameLink(Shared& shared, LogFile& log)
        : shared_(shared),
          log_(log),
          windows_([&log](const std::string& line) { log.Line(line); }),
          overlay_(windows_, "UnrealWindow", [&log](const std::string& line) { log.Line(line); }) {
        hooks_.AddSwitchedBlock("UI_HUD_C", "ShowHUD", control_.HudHidden());
        hooks_.AddSwitchedBlock("BP_PlayerCharacter_C", "PressedInput_Sprint", control_.SprintBlocked());
    }

    // The server's windows on the game's frames (client/game/game_ui.h).
    mdmp::game::GameUi& Windows() { return windows_; }

    void Tick() {
        if (side_) {
            thread_.Request();
            return;
        }
        const ULONGLONG now = GetTickCount64();
        if (now < nextTry_) return;
        nextTry_ = now + 3000;
        std::string why;
        if (!attached_) {
            attached_ = unreal_.Attach(&why);
            if (!attached_) return Report("game not readable yet: " + why);
            log_.Line("game structures found, " + std::to_string(unreal_.ObjectCount()) + " objects");
            // until the game thread takes over, this thread may use `unreal_`
            canSpawn_ = avatars_.Prepare(unreal_, &why);
            log_.Line(canSpawn_ ? "game functions found: other players will be shown" : "other players cannot be shown: " + why);
        }
        auto side = std::make_unique<GameSide>(unreal_, avatars_, hooks_, control_, windows_, canSpawn_, shared_, log_);
        GameSide* raw = side.get();
        side_ = std::move(side);
        // while the server has a modal window up, the mouse and keyboard are the windows'
        auto input = [this](HWND window, UINT message, WPARAM wParam, LPARAM lParam, LRESULT* result) {
            long long answer = 0;
            if (!windows_.OnWindowMessage(window, message, wParam, lParam, &answer)) return false;
            *result = static_cast<LRESULT>(answer);
            return true;
        };
        if (!thread_.Install([raw] { raw->Tick(); }, input)) {
            side_.reset();
            return Report("the game window is not there yet");
        }
        log_.Line("running on the game thread " + std::to_string(thread_.ThreadId()));
        if (std::string why2; !display_.Install(&overlay_, &why2)) log_.Line("the game's frames cannot be watched: " + why2);
    }

    // What the game shows its frames with, into the log: needed before anything can be drawn there.
    void LogDisplay() {
        if (!display_.Installed()) return;
        for (const std::string& line : display_.TakeNews()) log_.Line(line);
        const ULONGLONG now = GetTickCount64();
        if (!watchStarted_) watchStarted_ = now;
        if (now - lastSummary_ < (now - watchStarted_ < 180000 ? 10000u : 60000u)) return;
        lastSummary_ = now;
        for (const std::string& line : display_.Summary()) log_.Line(line);
        if (windows_.Painted()) log_.Line("windows: on " + std::to_string(windows_.Painted()) + " frames so far");
    }

    bool Latched() const { return side_ && side_->latched_; }
    // As the game window's close button does. From any thread.
    void CloseGame() {
        if (thread_.Installed()) PostMessageW(thread_.Window(), WM_CLOSE, 0, 0);
    }
    // Empty, or why the saves are not protected any more.
    std::string Failure() const { return side_ && side_->protectionFailed_ ? side_->failure_ : std::string(); }

    enum class Stopped {
        Unloadable,  // everything is given back
        MustStay,    // something in the game still points into the DLL
        Latched,     // not stopped: the rules have to stay until the game is closed
    };
    // Destroys the avatars, takes the rules out and gives the window back.
    Stopped Stop() {
        if (!side_) return Stopped::Unloadable;
        if (side_->latched_) return Stopped::Latched;
        side_->refused_ = false;
        side_->removing_ = true;
        for (int i = 0; i < 300 && !side_->removed_ && !side_->refused_; i++) {
            thread_.Request();
            Sleep(10);
        }
        if (side_->latched_) {  // it entered a world just now
            side_->removing_ = false;
            return Stopped::Latched;
        }
        if (!side_->removed_) log_.Line("the game thread did not answer: avatars may stay until the next map load");
        // hooks that were not taken out point into this DLL: then it has to stay
        const bool displayGone = display_.Remove();
        if (displayGone) overlay_.Release();
        const bool hooksGone = side_->removed_ && side_->hooksGone_ && displayGone;
        if (thread_.Remove() && hooksGone) return Stopped::Unloadable;
        side_.release();  // the window procedure may still call it
        return Stopped::MustStay;
    }

private:
    void Report(const std::string& text) {
        if (text != lastReport_) log_.Line(lastReport_ = text);
    }
    mdmp::game::Unreal unreal_;
    mdmp::game::Avatars avatars_;
    mdmp::game::PlayerControl control_;  // before the rules: their switched blocks read it
    mdmp::game::GameRules hooks_;
    mdmp::game::GameThread thread_;
    std::unique_ptr<GameSide> side_;
    Shared& shared_;
    LogFile& log_;
    mdmp::game::GameUi windows_;
    mdmp::game::Overlay overlay_;
    mdmp::game::PresentHook display_;  // last: it goes first, and with it the calls to the overlay
    bool attached_ = false, canSpawn_ = false;
    ULONGLONG nextTry_ = 0, watchStarted_ = 0, lastSummary_ = 0;
    std::string lastReport_;
};

#ifdef MDMP_RESEARCH
// Hands hooks.cfg (client/game/game_rules.h) to the game thread whenever the file changes.
class HookFile {
public:
    explicit HookFile(std::filesystem::path path) : path_(std::move(path)) {}
    void Tick(Shared& shared, LogFile& log) {
        const ULONGLONG now = GetTickCount64();
        if (now - checked_ < 500) return;
        checked_ = now;
        std::error_code ec;
        std::string text;
        if (std::filesystem::exists(path_, ec)) {
            std::ifstream file(path_, std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(file), {});
        }
        if (text == last_ || text.size() > 16384) return;
        last_ = text;
        auto commands = mdmp::game::ParseRules(text);
        log.Line("hooks.cfg: " + std::to_string(commands.size()) + " extra rule(s)");
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.hooks = std::move(commands);
        shared.hooksChanged = true;
    }

private:
    std::filesystem::path path_;
    std::string last_;
    ULONGLONG checked_ = 0;
};
#endif

// The saves are no longer protected and the game is in a multiplayer world. There is no interface of our own yet, so
// the player is told with a Windows message box, on a thread of its own.
DWORD WINAPI WarningThread(LPVOID) {
    MessageBoxW(nullptr,
                L"MDMP: nie udało się utrzymać blokady zapisu. Zamknij grę bez zapisywania.\n\n"
                L"The save protection failed. Close the game without saving.",
                L"Medieval Dynasty MP", MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
    return 0;
}

// Tells the server where the local player is: about 30 times a second in the game world, once a second "not in the world" elsewhere.
class PositionSender {
public:
    void Tick(mdmp::Client& client, Shared& shared, LogFile& log) {
        const ULONGLONG now = GetTickCount64();
        if (!client.Joined()) return;
        mdmp::game::LocalPlayer p;
        double measured;
        {
            std::lock_guard<std::mutex> lock(shared.mutex);
            if (!shared.localFresh) return;  // the game thread has not run since the last message (loading)
            // the pace follows the measurements, not our loop: each goes out once, stamped with its own time
            if (shared.localTime - lastMeasured_ < mdmp::kMoveIntervalMs) return;
            shared.localFresh = false;
            p = shared.local;
            measured = shared.localTime;
        }
        lastMeasured_ = measured;
        const uint32_t stamp = static_cast<uint32_t>(measured);
        mdmp::MoveState s;
        if (p.inWorld) {
            s.x = p.x;
            s.y = p.y;
            s.z = p.z;
            s.vx = p.vx;
            s.vy = p.vy;
            s.vz = p.vz;
            s.yaw = p.yaw;
            s.flags = p.attached ? mdmp::kMoveAttached : 0;
            client.Move(s, stamp);
            if (now - lastReport_ >= 5000) {
                lastReport_ = now;
                char text[160];
                std::snprintf(text, sizeof(text), "position %.0f %.0f %.0f yaw %.0f speed %.0f", p.x, p.y, p.z, p.yaw,
                              std::sqrt(p.vx * p.vx + p.vy * p.vy + p.vz * p.vz));
                log.Line(text);
            }
        } else if (now - lastAway_ >= 1000) {
            lastAway_ = now;
            s.flags = mdmp::kMoveNotInWorld;
            client.Move(s, stamp);
        }
    }

private:
    ULONGLONG lastReport_ = 0, lastAway_ = 0;
    double lastMeasured_ = 0;
};

// SHA-256 of the game's exe, which the server may check (it says which build of the game is running, nothing else).
std::string GameHash() {
    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(nullptr, path, 32768);
    if (!length || length >= 32768) return {};
    std::ifstream file(std::filesystem::path(path), std::ios::binary);
    if (!file) return {};
    mdmp::crypto::Sha256Ctx hash;
    std::vector<char> block(1 << 20);
    while (file.read(block.data(), static_cast<std::streamsize>(block.size())) || file.gcount() > 0)
        hash.Update(block.data(), static_cast<size_t>(file.gcount()));
    uint8_t out[32];
    hash.Final(out);
    return mdmp::crypto::ToHex(std::string(reinterpret_cast<const char*>(out), sizeof(out)));
}

void Session() {
    using Type = mdmp::ClientEvent::Type;
    const auto directory = mdmp::ClientDirectory();
    if (directory.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    LogFile log(directory / "client.log");
    log.Line("mdmp_client loaded into process " + std::to_string(GetCurrentProcessId()));

    // session.cfg lies next to the DLL: the launcher may run with another view of %LOCALAPPDATA% than the game (packaged apps)
    wchar_t self[32768];
    const DWORD length = GetModuleFileNameW(g_module, self, 32768);
    if (!length || length >= 32768) return;
    const std::filesystem::path home = std::filesystem::path(self).parent_path();
    auto config = mdmp::ReadKeyValues(home / "session.cfg");
    std::string host;
    uint16_t port = 7777;
    if (!mdmp::SplitAddress(config["server"], &host, &port)) {
        log.Line("session.cfg has no usable 'server=' line: start the game through the launcher");
        return;
    }
    mdmp::Client client(directory / "cache");
    client.SetGameHash(GameHash());
    std::string error;
    if (!client.Connect(host, port, config["name"], &error)) {
        log.Line("cannot connect: " + error);
        return;
    }
    log.Line("connecting to " + host + ":" + std::to_string(port));

    // setting this event ends the session and unloads the DLL (development)
    const std::wstring eventName = L"Local\\MDMP_Unload_" + std::to_wstring(GetCurrentProcessId());
    HANDLE unload = CreateEventW(nullptr, TRUE, FALSE, eventName.c_str());

    Shared shared;
    GameLink game(shared, log);
    PositionSender sender;
    const bool autoJoin = config["autojoin"] != "0";
#ifdef MDMP_RESEARCH
    HookFile hookFile(home / "hooks.cfg");
    log.Line("research build: hooks.cfg is read");
#endif
    GameLink::Stopped stopped = GameLink::Stopped::Latched;
    bool closedSeen = false, failureSeen = false;
    for (;;) {
        const bool unloadAsked = unload && WaitForSingleObject(unload, 0) == WAIT_OBJECT_0;
        if (!game.Latched() && (client.Closed() || unloadAsked)) {
            stopped = game.Stop();
            if (stopped != GameLink::Stopped::Latched) break;
        }
        // From here on, without a server, we only keep the rules in place until the game is closed.
        if (unloadAsked && game.Latched()) {
            ResetEvent(unload);
            log.Line("not unloading: the game has been in a multiplayer world, so the DLL stays until it is closed");
        }
        client.Poll(1);
        game.Tick();
        game.LogDisplay();
        sender.Tick(client, shared, log);
#ifdef MDMP_RESEARCH
        hookFile.Tick(shared, log);
#endif
        mdmp::ClientEvent e;
        while (client.NextEvent(&e)) {
            switch (e.type) {
            case Type::Welcome: {
                log.Line("joined '" + e.text + "' as player " + std::to_string(e.id));
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.welcomed = true;
                break;
            }
            case Type::Policy: {
                std::vector<std::string> missing;
                std::string on;
                for (const auto& feature : e.features) {
                    on += (on.empty() ? "" : ", ") + feature;
                    if (!mdmp::IsFeature(feature)) missing.push_back(feature);
                }
                log.Line("the server's rules: on: " + (on.empty() ? std::string("nothing of the game") : on));
                client.AckPolicy(e.number, missing);
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.features = std::set<std::string>(e.features.begin(), e.features.end());
                shared.featuresChanged = true;
                break;
            }
            case Type::EnterWorld: {
                if (!autoJoin) {
                    log.Line("the server asks to enter the world; this client was started with --no-autojoin and does not");
                    break;
                }
                log.Line("the server asks to enter the world: map " + e.place.map + ", entry " + std::to_string(e.number));
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.enterPending = true;
                shared.enterEpoch = e.number;
                shared.enterPlace = e.place;
                break;
            }
            case Type::Rejected: log.Line("rejected: " + e.text); break;
            case Type::Disconnected: log.Line("disconnected " + e.text); break;
            case Type::PlayerJoined: log.Line("player " + std::to_string(e.id) + " joined: " + e.text); break;
            case Type::PlayerLeft: {
                log.Line("player " + std::to_string(e.id) + " left");
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.remotes.erase(e.id);
                break;
            }
            case Type::AssetsReady: {
                log.Line("interface files ready: " + std::to_string(client.Files().size()) + " files, " +
                         std::to_string(client.DownloadedBytes()) + " bytes downloaded");
                std::map<std::string, std::filesystem::path> files;
                for (const auto& [path, file] : client.Files())
                    if (const auto where = client.AssetFile(path); !where.empty()) files[path] = where;
                game.Windows().SetFiles(std::move(files));
                break;
            }
            case Type::UiShow: game.Windows().Show(e.doc, e.path, e.modal, e.data); break;
            case Type::UiHide: game.Windows().Hide(e.doc); break;
            case Type::UiData: game.Windows().SetData(e.doc, e.data); break;
            case Type::Error: log.Line("error: " + e.text); break;
            case Type::Snapshot: {
                std::lock_guard<std::mutex> lock(shared.mutex);
                const double arrival = mdmp::NowMs();
                for (const auto& p : e.players) shared.remotes[p.id].Add(arrival, p.time, p.state);
                break;
            }
            }
        }
        // what was clicked in the windows (the values are not logged: they may be a password)
        for (const auto& action : game.Windows().TakeActions()) {
            log.Line("windows: " + action.doc + ": " + action.action);
            // the client's own window is there only without a server: until then even its name is the server's to use
            if (!client.Closed()) client.UiEvent(action.doc, action.action, action.values);
            else if (action.doc == mdmp::game::kDisconnectedDoc && action.action == mdmp::game::kQuitAction) game.CloseGame();
        }
        {
            bool left = false;
            uint32_t arrived = 0;
            {
                std::lock_guard<std::mutex> lock(shared.mutex);
                left = std::exchange(shared.leftWorld, false);
                arrived = std::exchange(shared.arrivedEpoch, 0);
            }
            if (arrived && !client.Closed()) client.Spawned(arrived);
            if (left && !client.Closed()) {
                log.Line("the player left the multiplayer world: leaving the server");
                client.Disconnect();
            }
        }
        if (const std::string failure = game.Failure(); !failureSeen && !failure.empty()) {
            failureSeen = true;
            log.Line("SAVE PROTECTION FAILED: " + failure + "; leaving the server");
            client.Disconnect();
            if (game.Latched())
                if (HANDLE thread = CreateThread(nullptr, 0, WarningThread, nullptr, 0, nullptr)) CloseHandle(thread);
        }
        if (client.Closed() && !closedSeen) {
            closedSeen = true;
            game.Windows().HideAll();  // without a server its windows mean nothing
            {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.enterPending = false;
                shared.serverGone = true;  // the game thread takes the game back to the main menu
                shared.remotes.clear();
            }
            if (game.Latched()) {
                log.Line("no server any more. Saving and loading stay blocked until the game is closed; "
                         "restart the game to connect again");
                // with the save protection gone, the warning about it is the message
                if (!failureSeen)
                    game.Windows().ShowOwn(mdmp::game::kDisconnectedDoc, mdmp::game::kDisconnectedPath,
                                           mdmp::game::kDisconnectedRml);
            }
        }
        Sleep(1);  // short, so that every game frame finds a request waiting (ENet has set the 1 ms timer)
    }
    if (stopped == GameLink::Stopped::MustStay) {
        g_stayLoaded = true;
        log.Line("the window procedure cannot be given back: the DLL stays loaded");
    }
    client.Disconnect();
    if (unload) CloseHandle(unload);
    log.Line("session ended");
}

DWORD WINAPI Thread(LPVOID) {
    try {
        Session();
    } catch (...) {
        // never let an exception of ours take the game down
        g_stayLoaded = true;  // the window may still point at us
    }
    if (g_stayLoaded) return 0;
    FreeLibraryAndExitThread(g_module, 0);
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        DisableThreadLibraryCalls(instance);
        if (HANDLE thread = CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr)) CloseHandle(thread);
    }
    return TRUE;
}
