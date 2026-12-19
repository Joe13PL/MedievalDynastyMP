// mdmp_client.dll, loaded into the game by the launcher.
// It applies the multiplayer rules to the game (no saving or loading, client/game/game_rules.h) and the server's ones
// (which features of the game are on, client/game/features.h), takes the player into the world when the server asks,
// sends the local player's position, shows the other players as avatars, and draws the server's windows on the game's
// frames (client/game/game_ui.h).
//
// Once the game has been in a multiplayer world, the DLL stays until the game is closed and keeps the rules in place,
// also without a server: nothing of that world may end up in the player's own saves.
//
// Three threads: ours does the network (this file, client/dll/ui_bridge.h); everything that touches the game runs on the
// game thread (client/game/adapter.h), which the two tell each other by bounded queues (client/game/commands.h);
// RmlUi runs on the thread that shows the frames.
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>

#include "../../shared/game_builds.h"
#include "../core/client.h"
#include "../core/clock.h"
#include "../core/paths.h"
#include "../game/adapter.h"
#include "../game/game_thread.h"
#include "../game/overlay.h"
#include "../game/present_hook.h"
#include "ui_bridge.h"

namespace {

HMODULE g_module = nullptr;
bool g_stayLoaded = false;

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

// Finds the game's structures, then hands all game access to the game thread. Runs on our thread.
class GameLink {
public:
    GameLink(mdmp::game::Link& link, LogFile& log)
        : link_(link),
          log_(log),
          windows_([&log](const std::string& line) { log.Line(line); }),
          overlay_(windows_, "UnrealWindow", [&log](const std::string& line) { log.Line(line); }) {
        // every feature of the game is blocked until the server turns it on
        for (const mdmp::game::FeatureBlock& block : mdmp::game::kFeatureBlocks)
            hooks_.AddSwitchedBlock(block.owner, block.function, features_.Blocked(block.feature));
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
        auto side = std::make_unique<mdmp::game::Adapter>(unreal_, avatars_, hooks_, control_, features_, windows_,
                                                          canSpawn_, link_, [&log = log_](const std::string& line) { log.Line(line); });
        mdmp::game::Adapter* raw = side.get();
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

    bool Latched() const { return side_ && side_->latched; }
    // As the game window's close button does. From any thread.
    void CloseGame() {
        if (thread_.Installed()) PostMessageW(thread_.Window(), WM_CLOSE, 0, 0);
    }
    // Empty, or why the saves are not protected any more.
    std::string Failure() const { return side_ && side_->protectionFailed ? side_->Failure() : std::string(); }

    enum class Stopped {
        Unloadable,  // everything is given back
        MustStay,    // something in the game still points into the DLL
        Latched,     // not stopped: the rules have to stay until the game is closed
    };
    // Destroys the avatars, takes the rules out and gives the window back.
    Stopped Stop() {
        if (!side_) return Stopped::Unloadable;
        if (side_->latched) return Stopped::Latched;
        side_->refused = false;
        side_->removing = true;
        for (int i = 0; i < 300 && !side_->removed && !side_->refused; i++) {
            thread_.Request();
            Sleep(10);
        }
        if (side_->latched) {  // it entered a world just now
            side_->removing = false;
            return Stopped::Latched;
        }
        if (!side_->removed) log_.Line("the game thread did not answer: avatars may stay until the next map load");
        // hooks that were not taken out point into this DLL: then it has to stay
        const bool displayGone = display_.Remove();
        if (displayGone) overlay_.Release();
        const bool hooksGone = side_->removed && side_->hooksGone && displayGone;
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
    mdmp::game::FeatureSwitches features_;  // before the rules: their switched blocks read it
    mdmp::game::PlayerControl control_{features_};
    mdmp::game::GameRules hooks_;
    mdmp::game::GameThread thread_;
    std::unique_ptr<mdmp::game::Adapter> side_;
    mdmp::game::Link& link_;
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
    void Tick(mdmp::game::Link& link, LogFile& log) {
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
        std::lock_guard<std::mutex> lock(link.mutex);
        link.hooks = std::move(commands);
        link.hooksChanged = true;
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
    void Tick(mdmp::Client& client, mdmp::game::Link& link, LogFile& log) {
        const ULONGLONG now = GetTickCount64();
        if (!client.Joined()) return;
        mdmp::game::LocalPlayer p;
        double measured;
        {
            std::lock_guard<std::mutex> lock(link.mutex);
            if (!link.localFresh) return;  // the game thread has not run since the last message (loading)
            // the pace follows the measurements, not our loop: each goes out once, stamped with its own time
            if (link.localTime - lastMeasured_ < mdmp::kMoveIntervalMs) return;
            link.localFresh = false;
            p = link.local;
            measured = link.localTime;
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
    return length && length < 32768 ? mdmp::FileSha256(std::filesystem::path(path)) : std::string();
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
    const std::string gameHash = GameHash();
    const mdmp::GameBuild* build = mdmp::FindTestedGame(gameHash);
    log.Line("game build: " + (build ? std::string(build->version) : "not one this client was tested with, " + gameHash));
    client.SetGameHash(gameHash);
    std::string error;
    if (!client.Connect(host, port, config["name"], &error)) {
        log.Line("cannot connect: " + error);
        return;
    }
    log.Line("connecting to " + host + ":" + std::to_string(port));

    // setting this event ends the session and unloads the DLL (development)
    const std::wstring eventName = L"Local\\MDMP_Unload_" + std::to_wstring(GetCurrentProcessId());
    HANDLE unload = CreateEventW(nullptr, TRUE, FALSE, eventName.c_str());

    mdmp::game::Link link;
    GameLink game(link, log);
    mdmp::UiBridge bridge(game.Windows(), [&log](const std::string& line) { log.Line(line); }, [&game] { game.CloseGame(); });
    PositionSender sender;
    // what the game is to do goes in order, and none of it may be lost: a game that does not take it is left behind
    auto tell = [&](mdmp::game::Command command) {
        if (link.commands.Push(std::move(command))) return;
        log.Line("the game does not keep up with the server: leaving it");
        client.Disconnect();
    };
    bool cannotSwitch = false;  // the server turns on something this client cannot: it does not take the player in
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
        sender.Tick(client, link, log);
#ifdef MDMP_RESEARCH
        hookFile.Tick(link, log);
#endif
        mdmp::ClientEvent e;
        while (client.NextEvent(&e)) {
            if (e.type == Type::AssetsReady) {  // where the models of clothes lie, for the game thread
                std::map<std::string, std::filesystem::path> files;
                for (const auto& [path, file] : client.Files())
                    if (mdmp::IsWornPath(path))
                        if (std::filesystem::path at = client.AssetFile(path); !at.empty()) files.emplace(path, std::move(at));
                std::lock_guard<std::mutex> lock(link.mutex);
                link.files = std::move(files);
                link.filesRevision++;
            }
            if (bridge.Take(e, client)) continue;
            switch (e.type) {
            case Type::Welcome:
                log.Line("joined '" + e.text + "' as player " + std::to_string(e.id));
                tell({mdmp::game::Command::Kind::Welcome});
                break;
            case Type::Policy: {
                const std::vector<std::string> missing = mdmp::game::FeatureSwitches::Missing(e.features);
                std::string on, unknown;
                for (const auto& feature : e.features) on += (on.empty() ? "" : ", ") + feature;
                for (const auto& feature : missing) unknown += (unknown.empty() ? "" : ", ") + feature;
                log.Line("the server's rules: on: " + (on.empty() ? std::string("nothing of the game") : on));
                cannotSwitch = !missing.empty();
                if (cannotSwitch) log.Line("this client cannot switch: " + unknown + " (update it); it does not go into the world");
                client.AckPolicy(e.number, missing);
                mdmp::game::Command command{mdmp::game::Command::Kind::Features};
                command.features = std::set<std::string>(e.features.begin(), e.features.end());
                game.Windows().ShowProblems(command.features.count("uierrors") != 0);
                tell(std::move(command));
                break;
            }
            case Type::EnterWorld: {
                if (!autoJoin || cannotSwitch) {
                    log.Line(!autoJoin ? "the server asks to enter the world; this client was started with --no-autojoin and does not"
                                       : "the server asks to enter the world; this client does not (see the rules above)");
                    break;
                }
                log.Line("the server asks to enter the world: map " + e.place.map + ", entry " + std::to_string(e.number));
                mdmp::game::Command command{mdmp::game::Command::Kind::Enter};
                command.epoch = e.number;
                command.place = e.place;
                tell(std::move(command));
                break;
            }
            case Type::Correct: {
                char text[160];
                std::snprintf(text, sizeof(text), "the server corrects the movement: back to %.0f %.0f %.0f (correction %u)",
                              e.place.x, e.place.y, e.place.z, e.number);
                log.Line(text);
                mdmp::game::Command command{mdmp::game::Command::Kind::Correct};
                command.epoch = e.number;
                command.place = e.place;
                tell(std::move(command));
                break;
            }
            case Type::Terrain: {
                log.Line(e.pieces.empty() ? "the server: the game's own world"
                                          : "the server: a terrain of the map's own, " + std::to_string(e.pieces.size()) +
                                                " piece(s)" + (e.hideGame ? ", the game's world hidden" : ""));
                mdmp::game::Command command{mdmp::game::Command::Kind::Terrain};
                command.alive = e.hideGame;
                command.pieces = std::move(e.pieces);
                tell(std::move(command));
                break;
            }
            case Type::TerrainEdits: {
                mdmp::game::Command command{mdmp::game::Command::Kind::TerrainEdits};
                command.alive = e.alive;
                command.strokes = std::move(e.strokes);
                tell(std::move(command));
                break;
            }
            case Type::Ride: {
                log.Line(e.mounted ? "the server: the character rides" : "the server: the character gets off its horse");
                mdmp::game::Command command{mdmp::game::Command::Kind::Ride};
                command.alive = e.mounted;
                tell(std::move(command));
                break;
            }
            case Type::Life: {
                log.Line(e.alive ? "the server: the character lives again" : "the server: the character died");
                mdmp::game::Command command{mdmp::game::Command::Kind::Life};
                command.alive = e.alive;
                tell(std::move(command));
                break;
            }
            case Type::Frozen: {
                log.Line(e.swing    ? "the server: the character stands still and works"
                         : e.frozen ? "the server: the character stands still"
                                    : "the server: the character may move again");
                mdmp::game::Command command{mdmp::game::Command::Kind::Frozen};
                command.frozen = e.frozen;
                command.swing = e.swing;
                tell(std::move(command));
                break;
            }
            case Type::Hand: {
                log.Line(e.text.empty() ? "the server: nothing in the hand" : "the server: in the hand: " + e.text);
                mdmp::game::Command command{mdmp::game::Command::Kind::Hand};
                command.row = e.text;
                tell(std::move(command));
                break;
            }
            case Type::Carry: {
                log.Line(e.text.empty() ? "the server: nothing on the shoulder"
                                        : "the server: on the shoulder: " + std::to_string(e.number) + " x " + e.text);
                mdmp::game::Command command{mdmp::game::Command::Kind::Carry};
                command.row = e.text;
                command.count = static_cast<uint8_t>(e.number);
                tell(std::move(command));
                break;
            }
            case Type::Armed: {
                log.Line(e.armed ? "the server: the character fights with what is in its hand (a swing every " +
                                       std::to_string(e.number) + " ms at most, wound up " + std::to_string(e.windupMs) +
                                       " ms at least)"
                                 : "the server: the character does not fight");
                bridge.SetArmed(e.armed, e.number, e.windupMs, [&tell](mdmp::game::Command command) { tell(std::move(command)); },
                                e.ranged, e.empty);
                mdmp::game::Command command{mdmp::game::Command::Kind::Armed};
                command.alive = e.armed;
                command.ranged = e.ranged;
                command.windupMs = e.windupMs;
                tell(std::move(command));
                break;
            }
            case Type::PlayerSwing:
            case Type::PlayerGuard: {
                mdmp::game::Command command{e.type == Type::PlayerSwing ? mdmp::game::Command::Kind::PlayerSwing
                                                                        : mdmp::game::Command::Kind::PlayerGuard};
                command.player = e.id;
                command.phase = e.phase;
                command.alive = e.alive;
                command.blow = e.blow;
                tell(std::move(command));
                break;
            }
            case Type::Arrow:
            case Type::ArrowEnd: {
                log.Line((e.type == Type::Arrow ? "the server: arrow " + std::to_string(e.number) + " flies from "
                                                : "the server: arrow " + std::to_string(e.number) + " ends (" + std::to_string(e.arrowHow) + ") at ") +
                         std::to_string(static_cast<int>(e.arrow[0])) + " " + std::to_string(static_cast<int>(e.arrow[1])) + " " +
                         std::to_string(static_cast<int>(e.arrow[2])));
                mdmp::game::Command command{e.type == Type::Arrow ? mdmp::game::Command::Kind::Arrow
                                                                  : mdmp::game::Command::Kind::ArrowEnd};
                command.arrowId = e.number;
                command.player = e.id;
                command.how = e.arrowHow;
                command.arrow = e.arrow;
                tell(std::move(command));
                break;
            }
            case Type::Hurt: {
                log.Line(std::string("the server: the character was hit") + (e.blocked ? " (blocked)" : ""));
                mdmp::game::Command command{mdmp::game::Command::Kind::Hurt};
                command.frozen = e.blocked;
                command.amount = e.seconds;
                tell(std::move(command));
                break;
            }
            case Type::Wear: {
                std::string list;
                for (const std::string& path : e.look.worn) list += " " + path;
                log.Line(list.empty() ? "the server: nothing worn over the body" : "the server: worn over the body:" + list);
                std::string outfit;
                for (const std::string& row : e.look.outfit) outfit += " " + row;
                log.Line(!e.look.outfitted ? "the server: the game's clothes as the game has them"
                                           : "the server: dressed in the game's clothes:" + (outfit.empty() ? std::string(" none") : outfit));
                mdmp::game::Command command{mdmp::game::Command::Kind::Wear};
                command.worn = e.look.worn;
                command.outfitted = e.look.outfitted;
                command.outfit = e.look.outfit;
                tell(std::move(command));
                break;
            }
            case Type::Creator: {
                if (!e.creatorOn) log.Line("the server: the character creator's preview is off");
                mdmp::game::Command command{mdmp::game::Command::Kind::Creator};
                command.creatorOn = e.creatorOn;
                command.camera = e.camera;
                command.creator = e.creator;
                tell(std::move(command));
                break;
            }
            case Type::Buildings: {
                std::lock_guard<std::mutex> lock(link.mutex);
                if (e.buildingOp == mdmp::BuildingOp::Reset) link.buildings.clear();
                for (const mdmp::Building& building : e.buildings) {
                    if (e.buildingOp == mdmp::BuildingOp::Remove) link.buildings.erase(building.id);
                    else if (link.buildings.size() < mdmp::kMaxBuildings) link.buildings[building.id] = building;
                }
                link.buildingsRevision++;
                break;
            }
            case Type::Fields: {
                std::lock_guard<std::mutex> lock(link.mutex);
                if (e.buildingOp == mdmp::BuildingOp::Reset) link.fields.clear();
                for (const mdmp::Field& field : e.fields) {
                    if (e.buildingOp == mdmp::BuildingOp::Remove) link.fields.erase(field.id);
                    else if (link.fields.size() < mdmp::kMaxFields) link.fields[field.id] = field;
                }
                link.fieldsRevision++;
                break;
            }
            case Type::FieldPrompts: {
                std::lock_guard<std::mutex> lock(link.mutex);
                link.fieldPrompts = e.fieldPrompts;
                break;
            }
            case Type::Placing: {
                log.Line(e.placing.empty() ? std::string("the server: nothing to place any more")
                                           : "the server: place a " + e.placing);
                mdmp::game::Command command{mdmp::game::Command::Kind::Placing};
                command.row = e.placing;
                command.placeFlags = e.placeFlags;
                tell(std::move(command));
                break;
            }
            case Type::ResourceKinds: {
                log.Line("the server: " + std::to_string(e.kinds.size()) + " kinds of resources may be used");
                std::lock_guard<std::mutex> lock(link.mutex);
                link.resourceKinds = e.kinds;
                break;
            }
            case Type::Resources: {
                std::lock_guard<std::mutex> lock(link.mutex);
                if (e.resourceOp == mdmp::ResourceOp::Reset) link.taken.clear(), link.falling.clear();
                for (const mdmp::ResourceRef& thing : e.things) {
                    if (e.resourceOp == mdmp::ResourceOp::Restore) link.taken.erase(thing), link.falling.erase(thing);
                    else if (link.taken.size() < mdmp::kMaxTakenResources) {
                        link.taken.insert(thing);
                        if (e.resourceOp == mdmp::ResourceOp::Fell && link.falling.size() < 64) link.falling.insert(thing);
                    }
                }
                link.takenRevision++;
                break;
            }
            case Type::ObjectAdd: {
                const mdmp::WorldPlace& place = e.object;
                std::lock_guard<std::mutex> lock(link.mutex);
                link.marks[place.id] = {place.id,    place.x,     place.y,      place.z,
                                        place.useRange, place.label, place.prompt, place.fallback};
                break;
            }
            case Type::ObjectRemove: {
                std::lock_guard<std::mutex> lock(link.mutex);
                link.marks.erase(e.object.id);
                break;
            }
            case Type::Clock: {
                char text[96];
                std::snprintf(text, sizeof(text), e.clockOn ? "the server's time: %.0f s of the day, %.1f a second"
                                                            : "the server keeps no time any more",
                              e.seconds, e.rate);
                std::lock_guard<std::mutex> lock(link.mutex);
                if (e.clockOn != link.time.on || static_cast<double>(e.rate) != link.time.rate) log.Line(text);
                if (!(e.calendar == link.time.date) && e.calendar.season != mdmp::kNoSeason)
                    log.Line(std::string("the server's calendar: ") + mdmp::kSeasons[e.calendar.season] + ", day " +
                             std::to_string(e.calendar.day) + " of year " + std::to_string(e.calendar.year) + ", weather " +
                             std::to_string(e.calendar.weather));
                link.time = {e.clockOn, e.seconds, e.rate, mdmp::NowMs(), e.calendar};
                break;
            }
            case Type::Rejected: log.Line("rejected: " + e.text); break;
            case Type::Disconnected: log.Line("disconnected " + e.text); break;
            case Type::PlayerJoined: log.Line("player " + std::to_string(e.id) + " joined: " + e.text); break;
            case Type::PlayerLeft: {
                log.Line("player " + std::to_string(e.id) + " left");
                std::lock_guard<std::mutex> lock(link.mutex);
                link.remotes.erase(e.id);
                link.looks.erase(e.id);
                break;
            }
            case Type::Look: {
                log.Line("player " + std::to_string(e.id) + " looks: " +
                         (e.look.dressed ? std::string(e.look.female ? "a woman" : "a man") : std::string("as usual")) +
                         (e.look.held.empty() ? std::string() : ", holds " + e.look.held) +
                         (e.look.carried.empty() ? std::string()
                                                 : ", carries " + std::to_string(e.look.carriedCount) + " x " + e.look.carried) +
                         (e.look.worn.empty() ? std::string() : ", wears " + std::to_string(e.look.worn.size()) + " model(s)") +
                         (e.look.tag.empty() ? std::string() : ", with a name tag"));
                std::lock_guard<std::mutex> lock(link.mutex);
                link.looks[e.id] = e.look;
                break;
            }
            case Type::Error:  // a broken list or window from the server among them
                log.Line("error: " + e.text);
                game.Windows().Problem(e.text);
                break;
            case Type::Snapshot: {
                std::lock_guard<std::mutex> lock(link.mutex);
                const double arrival = mdmp::NowMs();
                for (const auto& p : e.players) link.remotes[p.id].Add(arrival, p.time, p.state);
                break;
            }
            default: break;  // the windows' own went to the bridge
            }
        }
        {
            mdmp::game::WorldFields::Target field;
            mdmp::game::WorldResources::Target resource;
            {
                std::lock_guard<std::mutex> lock(link.mutex);
                field = link.fieldTarget;
                resource = link.resourceTarget;
            }
            bridge.UseTarget(link.useTarget, field, resource);
            bridge.SetBlow(static_cast<mdmp::Blow>(link.blow.load() % mdmp::kBlows));
            const uint64_t at = link.arrowFrom.load();
            bridge.SetAim(link.pitch.load(), link.aimYaw.load(),
                          {static_cast<int16_t>(at), static_cast<int16_t>(at >> 16), static_cast<int16_t>(at >> 32)});
        }
        bridge.SetPlacing(link.placing, [&link](const std::string& key) {
            std::lock_guard<std::mutex> lock(link.mutex);
            if (key == "r") link.placeKeys.turns++;
            else if (key == "enter") link.placeKeys.confirm = true;
            else link.placeKeys.cancel = true;
        });
        bridge.Send(client);
        for (const mdmp::game::Report& report : link.reports.TakeAll()) {
            if (client.Closed()) break;
            if (report.kind == mdmp::game::Report::Kind::Arrived) {
                client.Spawned(report.epoch);
            } else if (report.kind == mdmp::game::Report::Kind::Placed) {
                client.Placed(report.confirmed, report.row, report.place.x, report.place.y, report.place.z,
                              report.place.yaw, report.across, report.along);
            } else if (report.kind == mdmp::game::Report::Kind::Corrected) {
                client.Corrected(report.epoch);
            } else if (report.kind == mdmp::game::Report::Kind::GotOff) {
                client.GotOff();
            } else {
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
            // with the save protection gone, the warning about it is the message
            bridge.ServerGone(game.Latched() && !failureSeen);
            tell({mdmp::game::Command::Kind::ServerGone});  // the game thread takes the game back to the main menu
            {
                std::lock_guard<std::mutex> lock(link.mutex);
                link.remotes.clear();
                link.looks.clear();
                link.marks.clear();
                link.resourceKinds.clear();  // what was taken out of the world stays out: the world is as it was left
                link.fieldPrompts = {};      // the fields stay as they were, and nothing is offered on them
                link.time = {};
            }
            if (game.Latched())
                log.Line("no server any more. Saving and loading stay blocked until the game is closed; "
                         "restart the game to connect again");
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
