// mdmp_load: many players against a running server with the Roleplay gamemode, each the client's own core without a
// game: each registers, makes a character, comes into the world, walks and now and then says something. It measures
// what they see (how evenly the others' positions arrive, how long a line of chat takes) and what the server costs.
// docs/capacity.md; tools/load_run.py runs a server and this against it.
//
//   mdmp_load --server 127.0.0.1:7777 --players 100 [--spread CM] [--seconds 60] [--rate 10] [--threads 4]
//             [--chat 20] [--pid SERVER_PID]
//
// To a server on this computer (127.x.x.x) each player connects from an address of its own (127.0.x.y), as players on
// the internet do: the limits for one address do not add up. To a server elsewhere they all come from this computer's
// one address, so that server needs connections_per_address at least --players.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

#include "../client/core/client.h"

namespace {

namespace fs = std::filesystem;
using Type = mdmp::ClientEvent::Type;
using Clock = std::chrono::steady_clock;

const char* const kLogin = "rp_auth:ui/login.rml";
const char* const kCharacters = "rp_characters:ui/characters.rml";
const char* const kLook = "rp_characters:ui/look.rml";
const char* const kChat = "rp_chat:ui/chat.rml";
const char* const kInput = "rp_chat:ui/input.rml";
const char* const kPassword = "load test password 1";  // of accounts that only this tool makes, on a server of its own

struct Options {
    std::string host = "127.0.0.1";
    uint16_t port = 7777;
    int players = 20, threads = 4, seconds = 60;
    double rate = 10;   // players connecting in a second
    double chat = 20;   // seconds between the lines of one player; 0 = silent
    float spread = 0;   // 0: all walk around where the game starts them; else that far apart, in game units (cm)
    unsigned long pid = 0;
};

double Seconds() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

struct Numbers {
    std::vector<float> snapshotGaps, chatDelays;  // ms
    uint64_t received = 0, sent = 0;              // bytes of ENet's datagrams
    double visible = 0;                           // others in the snapshots, summed over them
    uint64_t snapshots = 0;
    void Add(const Numbers& o) {
        snapshotGaps.insert(snapshotGaps.end(), o.snapshotGaps.begin(), o.snapshotGaps.end());
        chatDelays.insert(chatDelays.end(), o.chatDelays.begin(), o.chatDelays.end());
        received += o.received;
        sent += o.sent;
        visible += o.visible;
        snapshots += o.snapshots;
    }
};

struct Bot {
    int index = 0;
    std::unique_ptr<mdmp::Client> client;
    std::map<std::string, std::string> windows;  // the open ones, with the data last given
    bool started = false, spawned = false, failed = false, picked = false;
    std::string why;
    double startAt = 0, startedAt = 0, spawnedAt = 0, acted = 0;
    int logins = 0;
    // where it walks
    float centerX = 0, centerY = 0, z = 0, angle = 0;
    bool placed = false;
    double lastMove = 0;
    // chat
    double nextLine = 0, lineAt = 0;
    int line = 0;
    std::string waitingFor;
    bool wantsInput = false;
    // measuring
    double lastSnapshot = 0;
    int together = 0;  // players in the snapshots of the tick being taken
    uint32_t received = 0, sent = 0;

    std::string Name() const {
        const char a = static_cast<char>('a' + index / 676 % 26), b = static_cast<char>('a' + index / 26 % 26),
                   c = static_cast<char>('a' + index % 26);
        return std::string{a, b, c};
    }
};

std::atomic<bool> g_measuring{false}, g_stop{false};
std::atomic<int> g_spawned{0}, g_failed{0};

void Fail(Bot& bot, const std::string& why) {
    if (bot.failed) return;
    bot.failed = true;
    bot.why = why;
    g_failed++;
}

void Take(const Options& options, Bot& bot, Numbers& numbers, double now) {
    mdmp::Client& client = *bot.client;
    client.Poll(0);
    mdmp::ClientEvent e;
    while (client.NextEvent(&e)) {
        switch (e.type) {
        case Type::Policy: client.AckPolicy(e.number); break;
        case Type::Rejected: Fail(bot, "refused: " + e.text); break;
        case Type::Disconnected: Fail(bot, "disconnected " + e.text); break;
        case Type::Error: Fail(bot, "error: " + e.text); break;
        case Type::UiShow:
        case Type::UiData:
            bot.windows[e.doc] = e.data;
            if (e.doc == kChat && !bot.waitingFor.empty() && e.data.find(bot.waitingFor) != std::string::npos) {
                if (g_measuring) numbers.chatDelays.push_back(static_cast<float>((now - bot.lineAt) * 1000));
                bot.waitingFor.clear();
            }
            break;
        case Type::UiHide: bot.windows.erase(e.doc); break;
        case Type::EnterWorld: {
            client.Spawned(e.number);
            if (!bot.picked) break;  // rp's waiting room, before the character is chosen
            if (!bot.placed) {
                bot.placed = true;
                const float x = e.place.hasPlace ? e.place.x : 0, y = e.place.hasPlace ? e.place.y : 0;
                bot.z = e.place.hasPlace ? e.place.z : 0;
                bot.centerX = x;
                bot.centerY = y;
                if (options.spread > 0) {
                    const int side = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(options.players))));
                    bot.centerX += (bot.index % side - side / 2) * options.spread;
                    bot.centerY += (bot.index / side - side / 2) * options.spread;
                }
                bot.angle = static_cast<float>(bot.index) * 0.7f;
            }
            if (!bot.spawned) {
                bot.spawned = true;
                bot.spawnedAt = now;
                bot.nextLine = now + options.chat * ((bot.index * 7) % 100) / 100.0;
                g_spawned++;
            }
            break;
        }
        case Type::Correct:
            client.Corrected(e.number);
            bot.centerX = e.place.x;
            bot.centerY = e.place.y;
            bot.z = e.place.z;
            break;
        case Type::Snapshot:
            // one tick of the server is one packet for every 32 others it shows: the gap is measured between ticks
            if (now - bot.lastSnapshot > 0.008) {
                if (g_measuring && bot.lastSnapshot > 0) {
                    numbers.snapshotGaps.push_back(static_cast<float>((now - bot.lastSnapshot) * 1000));
                    numbers.visible += bot.together;
                    numbers.snapshots++;
                }
                bot.together = 0;
            }
            bot.together += static_cast<int>(e.players.size());
            bot.lastSnapshot = now;
            break;
        default: break;
        }
    }
}

// The way in, one window after another; a step that was not answered is taken again after a while.
void ComeIn(Bot& bot, double now) {
    mdmp::Client& client = *bot.client;
    if (now - bot.acted < 0.5) return;
    if (bot.windows.count(kLogin)) {
        if (now - bot.acted < 5) return;  // the password is being worked on, or the server is busy
        bot.acted = now;
        if (++bot.logins > 30) return Fail(bot, "could not log in");
        client.UiEvent(kLogin, bot.logins % 2 ? "register" : "login", {{"name", "load" + bot.Name()}, {"password", kPassword}});
    } else if (bot.windows.count(kLook)) {
        bot.acted = now;
        client.UiEvent(kLook, "done");
    } else if (const auto found = bot.windows.find(kCharacters); found != bot.windows.end()) {
        bot.acted = now;
        if (found->second.find("\"name1\":\"\"") != std::string::npos)
            client.UiEvent(kCharacters, "create", {{"firstname", "Bo" + bot.Name()}, {"lastname", "Te" + bot.Name()}});
        else {
            bot.picked = true;
            client.UiEvent(kCharacters, "pick1");
        }
    }
}

void Live(const Options& options, Bot& bot, double now) {
    mdmp::Client& client = *bot.client;
    if (now - bot.lastMove >= mdmp::kMoveIntervalMs / 1000.0 + 0.001) {
        const float seconds = bot.lastMove > 0 ? static_cast<float>(std::min(now - bot.lastMove, 0.2)) : 0.033f;
        bot.lastMove = now;
        const float radius = 150.0f + static_cast<float>(bot.index % 12) * 40.0f, speed = 140.0f;
        bot.angle += seconds * speed / radius;
        mdmp::MoveState state;
        state.x = bot.centerX + radius * std::cos(bot.angle);
        state.y = bot.centerY + radius * std::sin(bot.angle);
        state.z = bot.z;
        state.vx = -speed * std::sin(bot.angle);
        state.vy = speed * std::cos(bot.angle);
        state.yaw = std::fmod(bot.angle * 57.29578f + 90.0f, 360.0f);
        client.Move(state, static_cast<uint32_t>(now * 1000));
    }
    if (options.chat <= 0) return;
    if (!bot.waitingFor.empty() && now - bot.lineAt > 20) bot.waitingFor.clear();  // never came: it shows in the count
    if (bot.wantsInput && bot.windows.count(kInput)) {
        bot.wantsInput = false;
        bot.waitingFor = "linia " + bot.Name() + " " + std::to_string(++bot.line);
        bot.lineAt = now;
        client.UiEvent(kInput, "send", {{"text", bot.waitingFor}});
    } else if (now >= bot.nextLine && bot.waitingFor.empty()) {
        bot.nextLine = now + options.chat;
        bot.wantsInput = true;
        client.Key("t", true);
        client.Key("t", false);
    }
}

struct Worker {
    std::mutex lock;
    Numbers numbers;
    double longestPass = 0;  // ms: if this is long, the tool and not the server may be what is slow
};

void Work(const Options& options, std::vector<Bot*> bots, Worker& worker, const fs::path& folder) {
    while (!g_stop) {
        const double began = Seconds();
        Numbers numbers;
        for (Bot* bot : bots) {
            const double now = Seconds();
            if (!bot->started) {
                if (now < bot->startAt) continue;
                bot->started = true;
                bot->startedAt = now;
                const fs::path own = folder / std::to_string(bot->index);
                bot->client = std::make_unique<mdmp::Client>(own / "cache", own / "known.txt");
                if (options.host.rfind("127.", 0) == 0)  // a loopback address cannot send to the internet
                    bot->client->BindTo("127.0." + std::to_string(1 + bot->index / 200) + "." + std::to_string(2 + bot->index % 200));
                std::string error;
                if (!bot->client->Connect(options.host, options.port, "Load " + bot->Name(), &error)) Fail(*bot, error);
                continue;
            }
            if (bot->failed || !bot->client) continue;
            Take(options, *bot, numbers, now);
            if (!bot->spawned) ComeIn(*bot, now);
            else Live(options, *bot, now);
            uint32_t received = 0, sent = 0;
            bot->client->Traffic(&received, &sent);
            if (g_measuring) {
                numbers.received += static_cast<uint32_t>(received - bot->received);
                numbers.sent += static_cast<uint32_t>(sent - bot->sent);
            }
            bot->received = received;
            bot->sent = sent;
        }
        const double pass = (Seconds() - began) * 1000;
        {
            std::lock_guard<std::mutex> hold(worker.lock);
            worker.numbers.Add(numbers);
            if (g_measuring) worker.longestPass = std::max(worker.longestPass, pass);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (Bot* bot : bots)
        if (bot->client) bot->client->Disconnect();
}

struct Process {
    double processor = 0;  // seconds
    double memoryMB = 0, peakMB = 0;
    bool ok = false;
};
Process Look(unsigned long pid) {
    Process p;
#ifdef _WIN32
    if (!pid) return p;
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!handle) return p;
    FILETIME created, exited, kernel, user;
    PROCESS_MEMORY_COUNTERS memory{};
    if (GetProcessTimes(handle, &created, &exited, &kernel, &user) && GetProcessMemoryInfo(handle, &memory, sizeof(memory))) {
        const auto seconds = [](const FILETIME& t) {
            return ((static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1.0e7;
        };
        p.processor = seconds(kernel) + seconds(user);
        p.memoryMB = memory.WorkingSetSize / 1048576.0;
        p.peakMB = memory.PeakWorkingSetSize / 1048576.0;
        p.ok = true;
    }
    CloseHandle(handle);
#else
    (void)pid;
#endif
    return p;
}

float At(std::vector<float>& values, double share) {
    if (values.empty()) return 0;
    const size_t index = static_cast<size_t>(share * static_cast<double>(values.size() - 1));
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index), values.end());
    return values[index];
}

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Options options;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string a = argv[i], v = argv[i + 1];
        if (a == "--server") {
            const size_t colon = v.find(':');
            options.host = v.substr(0, colon);
            if (colon != std::string::npos) options.port = static_cast<uint16_t>(std::atoi(v.c_str() + colon + 1));
        } else if (a == "--players") options.players = std::clamp(std::atoi(v.c_str()), 1, 4000);
        else if (a == "--threads") options.threads = std::clamp(std::atoi(v.c_str()), 1, 32);
        else if (a == "--seconds") options.seconds = std::max(5, std::atoi(v.c_str()));
        else if (a == "--rate") options.rate = std::max(0.5, std::atof(v.c_str()));
        else if (a == "--chat") options.chat = std::atof(v.c_str());
        else if (a == "--spread") options.spread = static_cast<float>(std::atof(v.c_str()));
        else if (a == "--pid") options.pid = std::strtoul(v.c_str(), nullptr, 10);
        else {
            std::printf("unknown option %s\n", a.c_str());
            return 2;
        }
    }
    const fs::path folder = fs::temp_directory_path() / ("mdmp_load_" + std::to_string(enet_time_get()) + "_" +
                                                         std::to_string(options.pid));
    fs::create_directories(folder);

    std::vector<std::unique_ptr<Bot>> bots;
    const double begin = Seconds();
    for (int i = 0; i < options.players; i++) {
        bots.push_back(std::make_unique<Bot>());
        bots.back()->index = i;
        bots.back()->startAt = begin + i / options.rate;
    }
    const int threads = std::min(options.threads, options.players);
    std::vector<std::unique_ptr<Worker>> workers;
    std::vector<std::thread> running;
    for (int t = 0; t < threads; t++) {
        std::vector<Bot*> own;
        for (int i = t; i < options.players; i += threads) own.push_back(bots[i].get());
        workers.push_back(std::make_unique<Worker>());
        running.emplace_back(Work, std::cref(options), own, std::ref(*workers.back()), folder);
    }

    // everybody comes in
    const double deadline = begin + options.players / options.rate + 180 + options.players * 0.2;
    double said = begin;
    while (Seconds() < deadline && g_spawned + g_failed < options.players) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        if (Seconds() - said >= 10) {
            said = Seconds();
            std::printf("  %d in the world, %d failed, of %d\n", g_spawned.load(), g_failed.load(), options.players);
        }
    }
    const double allIn = Seconds() - begin;
    std::printf("%d of %d in the world after %.0f s (%d failed)\n", g_spawned.load(), options.players, allIn, g_failed.load());
    std::this_thread::sleep_for(std::chrono::seconds(10));  // the way in settles

    const Process before = Look(options.pid);
    const double from = Seconds();
    g_measuring = true;
    std::this_thread::sleep_for(std::chrono::seconds(options.seconds));
    g_measuring = false;
    const double length = Seconds() - from;
    const Process after = Look(options.pid);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    Numbers numbers;
    double longestPass = 0;
    for (auto& worker : workers) {
        std::lock_guard<std::mutex> hold(worker->lock);
        numbers.Add(worker->numbers);
        longestPass = std::max(longestPass, worker->longestPass);
    }
    const int there = g_spawned - static_cast<int>(std::count_if(bots.begin(), bots.end(), [](const auto& b) {
        return b->spawned && b->failed;
    }));
    g_stop = true;
    for (std::thread& t : running) t.join();

    std::map<std::string, int> reasons;
    for (const auto& bot : bots)
        if (bot->failed) reasons[bot->why]++;
    for (const auto& [why, times] : reasons) std::printf("  failed %d x: %s\n", times, why.c_str());
    const double n = std::max(1, there);
    std::printf(
        "RESULT players=%d in_world=%d visible=%.1f gap_ms_p50=%.0f gap_ms_p99=%.0f gap_ms_max=%.0f chat_lines=%zu "
        "chat_ms_p50=%.0f chat_ms_p99=%.0f down_kBps=%.1f up_kBps=%.1f server_total_down_MBps=%.2f cpu_percent=%.0f "
        "memory_MB=%.0f join_s=%.0f tool_pass_ms=%.0f\n",
        options.players, there, numbers.snapshots ? numbers.visible / numbers.snapshots : 0.0,
        At(numbers.snapshotGaps, 0.5), At(numbers.snapshotGaps, 0.99), At(numbers.snapshotGaps, 1.0), numbers.chatDelays.size(),
        At(numbers.chatDelays, 0.5), At(numbers.chatDelays, 0.99), numbers.received / length / n / 1000,
        numbers.sent / length / n / 1000, numbers.received / length / 1.0e6,
        before.ok && after.ok ? (after.processor - before.processor) / length * 100 : -1.0, after.ok ? after.memoryMB : -1.0,
        allIn, longestPass);
    std::error_code ec;
    fs::remove_all(folder, ec);
    return there == options.players ? 0 : 1;
}
