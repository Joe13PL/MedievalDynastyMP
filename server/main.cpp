// mdmp_server: the dedicated server. It needs no game and no graphics.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <deque>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

#include "lua_host.h"
#include "server.h"

namespace {

std::atomic<bool> g_quit{false};
void OnSignal(int) { g_quit = true; }

struct Settings {
    mdmp::ServerConfig server;
    std::string resources = "resources";
};

bool LoadSettings(const std::string& path, Settings* s) {
    std::ifstream file(path);
    if (!file) return false;
    std::string line;
    int number = 0;
    while (std::getline(file, line)) {
        number++;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream in(line);
        std::string key, value;
        if (!(in >> key) || key[0] == '#') continue;
        std::getline(in >> std::ws, value);
        const long n = std::strtol(value.c_str(), nullptr, 10);
        if (key == "name") s->server.name = value;
        else if (key == "bind") s->server.bind = value;
        else if (key == "map") {
            while (!value.empty() && value.back() == ' ') value.pop_back();
            if (mdmp::FindMap(value)) s->server.map = value;
            else {
                std::string known;
                for (const auto& map : mdmp::kMaps) known += std::string(known.empty() ? "" : ", ") + map.name;
                std::printf("%s:%d: unknown map '%s' (choose one of: %s); using '%s'\n", path.c_str(), number, value.c_str(),
                            known.c_str(), s->server.map.c_str());
            }
        }
        else if (key == "port" && n >= 1 && n <= 65535) s->server.port = static_cast<uint16_t>(n);
        else if (key == "max_players") s->server.maxPlayers = static_cast<int>(n);
        else if (key == "tick_rate") s->server.tickRate = static_cast<int>(n);
        else if (key == "view_distance") s->server.viewDistance = std::strtof(value.c_str(), nullptr);
        else if (key == "view_players") s->server.viewPlayers = static_cast<int>(n);
        else if (key == "download_kbps") s->server.downloadKBps = static_cast<int>(n);
        else if (key == "resources") s->resources = value;
        else std::printf("%s:%d: unknown or bad setting '%s'\n", path.c_str(), number, key.c_str());
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);

    std::string configPath = "server.cfg";
    bool console = true;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--config" && i + 1 < argc) configPath = argv[++i];
        else if (a == "--no-console") console = false;
        else {
            std::puts("mdmp_server [--config server.cfg] [--no-console]");
            return 2;
        }
    }
    Settings settings;
    if (!LoadSettings(configPath, &settings)) std::printf("No %s: using the default settings.\n", configPath.c_str());

    const auto log = [](const std::string& text) {
        const std::time_t t = std::time(nullptr);
        char stamp[16];
        std::strftime(stamp, sizeof(stamp), "%H:%M:%S", std::localtime(&t));
        std::printf("%s %s\n", stamp, text.c_str());
    };
    mdmp::Server server(log);
    std::string error;
    if (!server.Start(settings.server, &error)) {
        log("cannot start: " + error);
        return 1;
    }
    mdmp::LuaHost lua(server, log);
    const int started = lua.StartAll(settings.resources);
    log("'" + server.Config().name + "' on UDP " + std::to_string(server.Port()) + ", map " + server.Config().map + ", " +
        std::to_string(started) + " resource(s). Type 'help'.");

    std::mutex inputMutex;
    std::deque<std::string> input;
    if (console) {
        // blocks in getline; it is not joined, the process ends with it
        std::thread([&inputMutex, &input] {
            std::string line;
            while (std::getline(std::cin, line)) {
                std::lock_guard<std::mutex> lock(inputMutex);
                input.push_back(line);
            }
        }).detach();
    }

    while (!g_quit) {
        server.Poll(1);  // ENet sets the 1 ms timer: the snapshot rhythm stays even
        lua.Tick(enet_time_get());
        std::string line;
        {
            std::lock_guard<std::mutex> lock(inputMutex);
            if (!input.empty()) {
                line = std::move(input.front());
                input.pop_front();
            }
        }
        if (line.empty()) continue;
        if (line.back() == '\r') line.pop_back();
        std::istringstream in(line);
        std::string command, argument;
        in >> command;
        std::getline(in >> std::ws, argument);
        if (command == "quit") g_quit = true;
        else if (command == "help") log("help, quit, players, resources, start <name>, stop <name>, restart <name>, say <text>, kick <id> [reason]");
        else if (command == "players") {
            for (auto id : server.Players()) {
                const mdmp::Player* p = server.Get(id);
                log("  " + std::to_string(p->wireId) + "  " + p->name + (p->ready ? "" : "  (downloading)"));
            }
            log(std::to_string(server.Players().size()) + " player(s)");
        } else if (command == "resources") log("\n" + lua.Describe());
        else if (command == "start") log(lua.StartResource(argument) ? "ok" : "not started");
        else if (command == "stop") log(lua.StopResource(argument) ? "ok" : "not running");
        else if (command == "restart") log(lua.RestartResource(argument) ? "ok" : "not started");
        else if (command == "say") server.Chat(0, "[Server] " + argument);
        else if (command == "kick") {
            std::istringstream args(argument);
            int wire = 0;
            args >> wire;
            std::string reason;
            std::getline(args >> std::ws, reason);
            bool found = false;
            for (auto id : server.Players())
                if (server.Get(id)->wireId == wire) {
                    server.Kick(id, reason.empty() ? "kicked by the server" : reason);
                    found = true;
                }
            log(found ? "ok" : "no player with that id");
        } else log("unknown command, type 'help'");
    }
    log("stopping");
    lua.StopAll();
    server.Poll(0);
    server.Stop();
    return 0;
}
