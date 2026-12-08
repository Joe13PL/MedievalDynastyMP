// Server-side Lua (5.5), modelled on MTA:SA resources: resources/<name>/meta.xml lists the server scripts, the interface
// files players download, what the resource exports, needs and can be set to. One resource at a time can be the gamemode.
// There is no client-side Lua. Everything runs on the server thread.
//
// Scripts run in a sandbox: no files outside their own data folder, no processes, no loading of code, their own copies of
// the standard libraries, a limit on memory and on the time they may run in one go. See docs/lua.md.
#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "../server.h"

namespace mdmp {

struct LuaOptions {
    std::string gamemode;               // empty = the only gamemode that starts by itself
    std::string dataDirectory = "data"; // each resource keeps its files in <this>/<resource>/
    int watchdogMs = 3000;              // a script that runs longer in one go is stopped with an error
    int memoryMB = 256;                 // for all scripts together
    std::map<std::string, std::string> settings;  // "resource.name" -> value, over the defaults in meta.xml
    std::string database;               // the SQLite file scripts write SQL for; empty = <dataDirectory>/game.db
    std::optional<db::ServerSettings> databaseServer;  // on a MariaDB or MySQL server in place of that file
};

class LuaHost {
public:
    LuaHost(Server& server, Server::Log log, LuaOptions options = {});  // installs the server hooks
    ~LuaHost();
    LuaHost(const LuaHost&) = delete;
    LuaHost& operator=(const LuaHost&) = delete;

    // Every resource without autostart="false", and the gamemode last. Returns how many are running.
    int StartAll(const std::string& resourcesDirectory);
    bool StartResource(const std::string& name);  // starts what it needs first
    bool StopResource(const std::string& name);   // stops what needs it first
    bool RestartResource(const std::string& name);  // ... and starts those again
    bool ChangeGamemode(const std::string& name);
    std::string Gamemode() const;  // the running one, or empty
    std::string Refresh();         // looks at the resources folder again; says what is new, gone or changed
    bool SetSetting(const std::string& name, const std::string& value, std::string* error);  // "resource.name"
    void StopAll();
    void Tick(uint32_t nowMs);  // timers
    std::string Describe() const;
    int Errors() const;  // script errors so far
    size_t MemoryUsed() const;
    // How long script code ran since the last call: timers, and the events the server's own work fired ("status").
    double TakeSpentMs();

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace mdmp
