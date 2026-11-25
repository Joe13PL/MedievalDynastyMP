// Server-side Lua (5.5), modelled on MTA:SA resources: resources/<name>/meta.xml lists the server scripts and the interface files
// players download. There is no client-side Lua. Everything runs on the server thread.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "server.h"

namespace mdmp {

class LuaHost {
public:
    LuaHost(Server& server, Server::Log log);  // installs the server hooks
    ~LuaHost();
    LuaHost(const LuaHost&) = delete;
    LuaHost& operator=(const LuaHost&) = delete;

    int StartAll(const std::string& resourcesDirectory);  // every resource without autostart="false"; returns how many started
    bool StartResource(const std::string& name);
    bool StopResource(const std::string& name);
    bool RestartResource(const std::string& name);
    void StopAll();
    void Tick(uint32_t nowMs);  // timers
    std::string Describe() const;
    int Errors() const;  // script errors so far

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace mdmp
