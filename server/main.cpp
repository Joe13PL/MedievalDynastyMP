// mdmp_server: the dedicated server. It needs no game and no graphics.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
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

#include "scripting/lua_host.h"
#include "server.h"

namespace {

std::atomic<bool> g_quit{false};
void OnSignal(int) { g_quit = true; }

struct Settings {
    Settings() { server.accounts = "data/core.db"; }
    mdmp::ServerConfig server;
    std::string resources = "resources";
    mdmp::LuaOptions lua;
    std::string databaseServer;  // the settings file of a MariaDB or MySQL server; empty = SQLite files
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
        else if (key == "movement_check" && (value == "enforce" || value == "log" || value == "off"))
            s->server.movement = value == "enforce" ? mdmp::core::MoveMode::Enforce
                                 : value == "log"   ? mdmp::core::MoveMode::Log
                                                    : mdmp::core::MoveMode::Off;
        else if (key == "max_players") s->server.maxPlayers = static_cast<int>(n);
        else if (key == "tick_rate") s->server.tickRate = static_cast<int>(n);
        else if (key == "view_distance") s->server.viewDistance = std::strtof(value.c_str(), nullptr);
        else if (key == "view_players") s->server.viewPlayers = static_cast<int>(n);
        else if (key == "download_kbps") s->server.downloadKBps = static_cast<int>(n);
        else if (key == "resources") s->resources = value;
        else if (key == "accounts" && !value.empty()) s->server.accounts = value == "off" ? std::string() : value;
        else if (key == "password_min_length" && n >= 4 && n <= 64) s->server.passwordMin = static_cast<int>(n);
        else if (key == "database" && !value.empty()) s->lua.database = value;
        else if (key == "database_server" && !value.empty()) s->databaseServer = value;
        else if (key == "identity" && !value.empty()) s->server.identity = value;
        else if (key == "connections_per_address" && n >= 1 && n <= 4096) s->server.perAddress = static_cast<int>(n);
        else if (key == "gamemode") s->lua.gamemode = value.substr(0, value.find_first_of(" \t"));
        else if (key == "data") s->lua.dataDirectory = value;
        else if (key == "lua_memory_mb" && n >= 8 && n <= 4096) s->lua.memoryMB = static_cast<int>(n);
        else if (key == "lua_watchdog_ms" && n >= 100 && n <= 60000) s->lua.watchdogMs = static_cast<int>(n);
        else if (key == "setting") {  // setting resource.name value
            const size_t space = value.find_first_of(" \t");
            const size_t at = space == std::string::npos ? space : value.find_first_not_of(" \t", space);
            if (value.substr(0, space).find('.') == std::string::npos)
                std::printf("%s:%d: write it as: setting resource.name value\n", path.c_str(), number);
            else s->lua.settings[value.substr(0, space)] = at == std::string::npos ? std::string() : value.substr(at);
        }
        else std::printf("%s:%d: unknown or bad setting '%s'\n", path.c_str(), number, key.c_str());
    }
    return true;
}

// The console thread waits for a line for as long as the process lives: what it touches has to live as long.
std::mutex g_inputMutex;
std::deque<std::string> g_input;

int Serve(int argc, char** argv) {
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
    std::string error;
    if (!settings.databaseServer.empty()) {
        // never SQLite instead: the data would be split between the two without anybody noticing
        mdmp::db::ServerSettings game, accounts;
        if (!mdmp::db::ReadServerSettings(settings.databaseServer, &game, &accounts, &error)) {
            log("cannot start: " + error);
            return 1;
        }
        if (!mdmp::db::ServerSupported()) {
            log("cannot start: this server was built without MariaDB (docs/database.md)");
            return 1;
        }
        mdmp::db::Database check;
        mdmp::db::Options sandbox;
        sandbox.sandbox = true;
        if (!check.OpenServer(game, sandbox, &error)) {
            log("cannot start: " + error);
            return 1;
        }
        settings.lua.databaseServer = game;
        if (!settings.server.accounts.empty()) settings.server.accountsServer = accounts;
    }
    mdmp::Server server(log);
    if (!server.Start(settings.server, &error)) {
        log("cannot start: " + error);
        return 1;
    }
    mdmp::LuaHost lua(server, log, settings.lua);
    const int started = lua.StartAll(settings.resources);
    log("'" + server.Config().name + "' on UDP " + std::to_string(server.Port()) + ", map " + server.Config().map + ", " +
        std::to_string(started) + " resource(s), gamemode: " + (lua.Gamemode().empty() ? "none" : lua.Gamemode()) + ". Type 'help'.");

    if (console) {
        // blocks in getline; it is not joined, the process ends with it
        std::thread([] {
            std::string line;
            while (std::getline(std::cin, line)) {
                std::lock_guard<std::mutex> lock(g_inputMutex);
                g_input.push_back(line);
            }
        }).detach();
    }

    while (!g_quit) {
        server.Poll(1);  // ENet sets the 1 ms timer: the snapshot rhythm stays even
        lua.Tick(enet_time_get());
        std::string line;
        {
            std::lock_guard<std::mutex> lock(g_inputMutex);
            if (!g_input.empty()) {
                line = std::move(g_input.front());
                g_input.pop_front();
            }
        }
        if (line.empty()) continue;
        if (line.back() == '\r') line.pop_back();
        std::istringstream in(line);
        std::string command, argument;
        in >> command;
        std::getline(in >> std::ws, argument);
        if (command == "quit") g_quit = true;
        else if (command == "help")
            log("help, quit, players, resources, start <name>, stop <name>, restart <name>, refresh, gamemode <name>, "
                "set <resource.name> <value>, kick <id> [reason], bans, ban <account|address> <minutes, 0 = ever> "
                "<reason>, unban <account|address>, group <account> add|remove <group>, grant|revoke <group> <permission>");
        else if (command == "players") {
            for (auto id : server.Players()) {
                const mdmp::Player* p = server.Get(id);
                log("  " + std::to_string(p->wireId) + "  " + p->name + "  " + p->address +
                    (p->account ? "  account " + p->accountName : "") + (p->ready ? "" : "  (downloading)") +
                    (p->spawned ? "  in the world" : p->spawning ? "  entering" : ""));
            }
            log(std::to_string(server.Players().size()) + " player(s)");
        } else if (command == "resources") {
            log("\n" + lua.Describe() + "Lua memory: " + std::to_string(lua.MemoryUsed() / 1024) + " KB");
        } else if (command == "refresh") log("\n" + lua.Refresh());
        else if (command == "gamemode") log(lua.ChangeGamemode(argument) ? "ok" : "not changed");
        else if (command == "bans" || command == "ban" || command == "unban" || command == "group" || command == "grant" ||
                 command == "revoke") {
            mdmp::core::Accounts* accounts = server.Accounts();
            std::istringstream args(argument);
            if (!accounts) {
                log("this server has no accounts (accounts off in server.cfg)");
            } else if (command == "bans") {
                for (const auto& ban : accounts->Bans(std::time(nullptr)))
                    log("  " + (ban.account.empty() ? ban.address : "account " + ban.account) +
                        (ban.until ? " for another " + std::to_string((ban.until - std::time(nullptr) + 59) / 60) + " min" : " for ever") +
                        " by " + ban.author + ": " + ban.reason);
                log(std::to_string(accounts->Bans(std::time(nullptr)).size()) + " ban(s)");
            } else if (command == "ban") {
                std::string target, reason;
                long long minutes = -1;
                args >> target >> minutes;
                std::getline(args >> std::ws, reason);
                ENetAddress parsed{};
                const bool address = mdmp::net::SetIp(&parsed, target.c_str());
                const bool done = !target.empty() && !reason.empty() && (address || mdmp::core::IsAccountName(target)) &&
                                  server.Ban(address ? "" : target, address ? target : "", minutes, reason, "console");
                log(done ? "ok" : "ban <account|address> <minutes, 0 = for ever> <reason>");
            } else if (command == "unban") {
                log("removed " + std::to_string(server.Unban(argument)) + " ban(s)");
            } else if (command == "group") {
                std::string account, how, group;
                args >> account >> how >> group;
                if ((how != "add" && how != "remove") || group.empty()) {
                    log("group <account> add|remove <group>");
                } else {
                    server.ChangeGroup(account, group, how == "add",
                                       [log](bool ok, const std::string& name, const std::vector<std::string>& groups,
                                             const std::string& why) {
                                           std::string list;
                                           for (const auto& g : groups) list += (list.empty() ? "" : ", ") + g;
                                           log(ok ? name + " is in: " + (list.empty() ? "no group" : list) : "not changed: " + why);
                                       });
                }
            } else {
                std::string group, permission;
                args >> group >> permission;
                if (!mdmp::core::IsGroupName(group) || !mdmp::core::IsPermission(permission)) {
                    log(command + " <group> <permission>   (a permission: admin.kick, admin.*, *)");
                } else {
                    accounts->SetPermission(group, permission, command == "grant");
                    std::string list;
                    for (const auto& p : accounts->Permissions(group)) list += (list.empty() ? "" : ", ") + p;
                    log(group + " may: " + (list.empty() ? "nothing" : list));
                }
            }
        } else if (command == "set") {
            const size_t space = argument.find(' ');
            std::string why = "set <resource.name> <value>";
            const bool done = space != std::string::npos && lua.SetSetting(argument.substr(0, space), argument.substr(space + 1), &why);
            log(done ? "ok" : why);
        }
        else if (command == "start") log(lua.StartResource(argument) ? "ok" : "not started");
        else if (command == "stop") log(lua.StopResource(argument) ? "ok" : "not running");
        else if (command == "restart") log(lua.RestartResource(argument) ? "ok" : "not started");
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

}  // namespace

int main(int argc, char** argv) {
    const int code = Serve(argc, argv);  // everything is stopped and destroyed when it returns
    // An ordinary exit would wait for the console thread's hold on the input, which ends only with the next line typed.
    std::fflush(stdout);
    std::_Exit(code);
}
