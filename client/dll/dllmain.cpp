// mdmp_client.dll, loaded into the game by the launcher.
// It sends the local player's position to the server and shows the other players as avatars (client/game). The interface is
// not drawn yet: UI commands are only written into client.log.
//
// Two threads: ours does the network; everything that touches the game runs on the game thread (client/game/game_thread).
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>

#include "../core/client.h"
#include "../core/clock.h"
#include "../core/interpolation.h"
#include "../core/paths.h"
#include "../game/avatars.h"
#include "../game/game_thread.h"
#include "../game/unreal.h"

namespace {

HMODULE g_module = nullptr;
bool g_stayLoaded = false;

constexpr double kRemoteTimeoutMs = 3000;     // no news for this long: out of sight
constexpr ULONGLONG kWorldSettleMs = 3000;   // a new world gets this long before we create anything in it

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
};

// The work on the game thread, once per frame.
class GameSide {
public:
    GameSide(mdmp::game::Unreal& unreal, mdmp::game::Avatars& avatars, bool canSpawn, Shared& shared, LogFile& log)
        : unreal_(unreal), avatars_(avatars), canSpawn_(canSpawn), shared_(shared), log_(log) {}

    void Tick() {
        mdmp::game::LocalPlayer player;
        mdmp::game::PlayerObjects objects;
        const double frameTime = mdmp::NowMs();
        if (!unreal_.ReadLocalPlayer(&player, &objects)) return;
        const std::string where = player.world + " / " + player.pawnClass + (player.inWorld ? "" : " (not in the game world)") +
                                  (player.attached ? " (attached)" : "");
        if (where != lastWhere_) log_.Line("player: " + (lastWhere_ = where));

        std::map<uint16_t, mdmp::MoveState> wanted;
        {
            std::lock_guard<std::mutex> lock(shared_.mutex);
            shared_.local = player;
            shared_.localTime = frameTime;
            shared_.localFresh = true;
            for (auto& [id, track] : shared_.remotes) {
                mdmp::MoveState state;
                if (!removing_ && frameTime - track.LastArrival() < kRemoteTimeoutMs && track.Sample(frameTime, &state)) wanted[id] = state;
            }
        }
        if (!canSpawn_) return;
        const auto logLine = [this](const std::string& text) { log_.Line(text); };
        if (removing_) {
            avatars_.RemoveAll(unreal_, logLine);
            removed_ = true;
            return;
        }
        if (!player.inWorld) {
            avatars_.Forget();  // leaving the world destroys its actors
            worldSince_ = 0;
            return;
        }
        const ULONGLONG now = GetTickCount64();
        if (objects.world != world_ || !worldSince_) {
            world_ = objects.world;
            worldSince_ = now;
        }
        if (now - worldSince_ < kWorldSettleMs) return;
        avatars_.Update(unreal_, objects, wanted, logLine);
    }

    std::atomic<bool> removing_{false};
    std::atomic<bool> removed_{false};

private:
    mdmp::game::Unreal& unreal_;
    mdmp::game::Avatars& avatars_;
    const bool canSpawn_;
    Shared& shared_;
    LogFile& log_;
    std::string lastWhere_;
    uintptr_t world_ = 0;
    ULONGLONG worldSince_ = 0;
};

// Finds the game's structures, then hands all game access to the game thread. Runs on our thread.
class GameLink {
public:
    GameLink(Shared& shared, LogFile& log) : shared_(shared), log_(log) {}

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
        auto side = std::make_unique<GameSide>(unreal_, avatars_, canSpawn_, shared_, log_);
        GameSide* raw = side.get();
        side_ = std::move(side);
        if (!thread_.Install([raw] { raw->Tick(); })) {
            side_.reset();
            return Report("the game window is not there yet");
        }
        log_.Line("running on the game thread " + std::to_string(thread_.ThreadId()));
    }

    // Destroys the avatars and gives the window back. False = the DLL must not be unloaded.
    bool Stop() {
        if (!side_) return true;
        side_->removing_ = true;
        for (int i = 0; i < 200 && canSpawn_ && !side_->removed_; i++) {
            thread_.Request();
            Sleep(10);
        }
        if (canSpawn_ && !side_->removed_) log_.Line("the game thread did not answer: avatars may stay until the next map load");
        if (thread_.Remove()) return true;
        side_.release();  // the window procedure may still call it
        return false;
    }

private:
    void Report(const std::string& text) {
        if (text != lastReport_) log_.Line(lastReport_ = text);
    }
    mdmp::game::Unreal unreal_;
    mdmp::game::Avatars avatars_;
    mdmp::game::GameThread thread_;
    std::unique_ptr<GameSide> side_;
    Shared& shared_;
    LogFile& log_;
    bool attached_ = false, canSpawn_ = false;
    ULONGLONG nextTry_ = 0;
    std::string lastReport_;
};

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
    auto config = mdmp::ReadKeyValues(std::filesystem::path(self).parent_path() / "session.cfg");
    std::string host;
    uint16_t port = 7777;
    if (!mdmp::SplitAddress(config["server"], &host, &port)) {
        log.Line("session.cfg has no usable 'server=' line: start the game through the launcher");
        return;
    }
    mdmp::Client client(directory / "cache");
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
    while (!client.Closed() && !(unload && WaitForSingleObject(unload, 0) == WAIT_OBJECT_0)) {
        client.Poll(1);
        game.Tick();
        sender.Tick(client, shared, log);
        mdmp::ClientEvent e;
        while (client.NextEvent(&e)) {
            switch (e.type) {
            case Type::Welcome: log.Line("joined '" + e.text + "' as player " + std::to_string(e.id)); break;
            case Type::Rejected: log.Line("rejected: " + e.text); break;
            case Type::Disconnected: log.Line("disconnected " + e.text); break;
            case Type::Chat: log.Line("chat: " + e.text); break;
            case Type::PlayerJoined: log.Line("player " + std::to_string(e.id) + " joined: " + e.text); break;
            case Type::PlayerLeft: {
                log.Line("player " + std::to_string(e.id) + " left");
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.remotes.erase(e.id);
                break;
            }
            case Type::AssetsReady:
                log.Line("interface files ready: " + std::to_string(client.Files().size()) + " files, " +
                         std::to_string(client.DownloadedBytes()) + " bytes downloaded");
                break;
            case Type::UiShow: log.Line("UI show (not drawn yet): " + e.doc); break;
            case Type::UiHide: log.Line("UI hide: " + e.doc); break;
            case Type::UiData: log.Line("UI data: " + e.doc); break;
            case Type::Error: log.Line("error: " + e.text); break;
            case Type::Snapshot: {
                std::lock_guard<std::mutex> lock(shared.mutex);
                const double arrival = mdmp::NowMs();
                for (const auto& p : e.players) shared.remotes[p.id].Add(arrival, p.time, p.state);
                break;
            }
            }
        }
        Sleep(1);  // short, so that every game frame finds a request waiting (ENet has set the 1 ms timer)
    }
    if (!game.Stop()) {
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
