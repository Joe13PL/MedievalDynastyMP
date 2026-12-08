// What the parts of the Lua platform share. Not for the rest of the server (that is lua_host.h).
//   lua_host.cpp   running Lua, events, commands, timers, the server's hooks
//   sandbox.cpp    the Lua state, its limits and the environment every resource gets
//   resources.cpp  meta.xml, starting and stopping, the gamemode, settings
//   values.cpp     copying values between resources, JSON
//   api.cpp        the functions scripts call
//
// Rule for every function that touches a Lua stack: use the state it was given. A call can come from a coroutine, whose
// stack is not the main one.
#pragma once
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

// Lua is compiled as C++ (CMakeLists.txt): its errors are C++ exceptions, so destructors in API functions run.
#include "../../third_party/lua/lauxlib.h"
#include "../../third_party/lua/lua.h"
#include "../../third_party/lua/lualib.h"

#include "../core/items.h"
#include "../db/database.h"
#include "../db/worker.h"
#include "lua_host.h"

namespace mdmp {

namespace fs = std::filesystem;

namespace scripting {

constexpr const char* kPlayerMeta = "mdmp.player";
constexpr int kHookInstructions = 100000;
constexpr int kMaxNesting = 16;            // events and exports calling each other
constexpr size_t kMaxHandlers = 10000;     // per resource
constexpr size_t kMaxTimers = 10000;       // per resource
constexpr size_t kMaxJson = 4 * 1024 * 1024;
constexpr size_t kMaxCalls = 1000;  // questions of one resource still waiting for their answer
constexpr size_t kMaxItemTypes = 4096;

struct Resource {
    std::string name;
    fs::path directory;
    // from meta.xml
    bool gamemode = false;
    bool autostart = true;
    std::vector<std::string> scripts, files, includes;
    std::set<std::string> exports;
    std::map<std::string, std::string> settings;  // name -> default
    // while it runs
    bool running = false;
    bool complete = false;  // every script ran: onResourceStart has been (or is being) fired
    int envRef = LUA_NOREF;
    uint64_t stamp = 0;  // of its files when it was started
    std::set<PlayerId> greeted;  // the players it has had onPlayerReady for
};

// A Lua value the host holds on to. It is let go when the last holder drops it, so a list of handlers can be walked while
// handlers are removed, and a number freed in one place cannot be given to another value that is still called here.
struct Ref {
    lua_State* main;
    int id;
    Ref(lua_State* main_, int id_) : main(main_), id(id_) {}
    ~Ref() { luaL_unref(main, LUA_REGISTRYINDEX, id); }
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
};
using RefPtr = std::shared_ptr<Ref>;

struct Handler {
    Resource* resource;
    RefPtr function;
    std::shared_ptr<bool> removed = std::make_shared<bool>(false);
};

// bindKey: a function a resource wants run when a player's key goes down, up, or both.
struct KeyBind {
    Resource* resource;
    bool down, up;
    RefPtr function;
    std::vector<RefPtr> arguments;
    std::shared_ptr<bool> removed = std::make_shared<bool>(false);
};

struct Timer {
    Resource* resource;
    RefPtr function;
    std::vector<RefPtr> arguments;
    uint32_t interval = 0, next = 0;
    int left = 1;  // 0 = for ever
};

struct EventState {
    bool cancellable = false;
    bool cancelled = false;
    std::string reason;
};

bool IsResourceName(const std::string& name);
bool IsIdentifier(const std::string& name);
bool IsBuiltInEvent(const std::string& name);
bool ReadWholeFile(const fs::path& path, size_t limit, std::string* out);

// ---- values.cpp ----
// Pushes a copy of the value at `index`: nil, booleans, numbers, strings, players and plain tables of those. Raises a Lua
// error for anything else (a function would run in the wrong resource and outlive it; a metatable would be lost).
void PushCopy(lua_State* L, int index);
// Appends the value as JSON. A table with exactly the keys 1..n is an array, any other an object. Raises a Lua error for
// what JSON cannot hold.
void EncodeJson(lua_State* L, int index, std::string& out, size_t limit);
// Pushes the value the text describes. False (and nothing pushed) with `error` when it is not JSON.
bool DecodeJson(lua_State* L, const std::string& text, std::string* error);

// ---- for the functions scripts call ----
LuaHost::Impl* Self(lua_State* L);
Resource* CurrentResource(lua_State* L);  // raises without one
std::string CheckText(lua_State* L, int index);
const Player* CheckPlayer(lua_State* L, int index);  // null = that player has left; raises for anything else
// ---- data_api.cpp ----
// { { sql, parameters }, ... } with `least` to `most` statements
std::vector<db::Statement> CheckStatements(lua_State* L, int index, size_t least, size_t most, const char* what);
}  // namespace scripting

struct LuaHost::Impl {
    using Resource = scripting::Resource;
    using Handler = scripting::Handler;
    using Timer = scripting::Timer;
    using EventState = scripting::EventState;
    using RefPtr = scripting::RefPtr;
    // Something a resource asked for and is answered later (the database, the accounts).
    struct Call {
        Resource* resource;
        RefPtr callback;  // may be null
    };

    Server& server;
    Server::Log log;
    LuaOptions options;
    lua_State* main = nullptr;

    fs::path directory;  // of the resources
    std::map<std::string, std::unique_ptr<Resource>> resources;
    std::vector<Resource*> order;  // running ones, as they were started
    std::map<std::string, std::vector<Handler>> events;
    std::map<std::string, std::vector<Handler>> commands;
    std::map<std::pair<PlayerId, std::string>, std::vector<scripting::KeyBind>> keys;  // (player, key) -> bindKey
    std::map<std::string, std::set<Resource*>> customEvents;  // declared with addEvent
    std::map<lua_Integer, Timer> timers;
    std::map<lua_Integer, Call> calls;
    lua_Integer nextCall = 1;
    db::Database database;                 // the scripts' own; after opening only its worker touches it
    std::unique_ptr<db::Worker> databaseWorker;
    std::shared_ptr<int> alive = std::make_shared<int>(0);  // answers from the server must not reach a host that is gone
    lua_Integer nextTimer = 1;
    uint32_t now = 0;

    Resource* current = nullptr;  // whose code is running
    EventState* event = nullptr;  // the event being handled
    int depth = 0;                // nested runs of script code
    bool tripped = false;         // the running code took too long: everything is being unwound
    int errors = 0;
    size_t memoryUsed = 0, memoryLimit = 0;
    std::chrono::steady_clock::time_point started;
    double spentMs = 0;  // in script code since the last TakeSpentMs: timers and events alike

    Impl(Server& s, Server::Log l, LuaOptions o) : server(s), log(std::move(l)), options(std::move(o)) {}
    void Out(const std::string& text) const {
        if (log) log(text);
    }
    static Impl* Of(lua_State* L) { return *static_cast<Impl**>(lua_getextraspace(L)); }

    // ---- sandbox.cpp ----
    void Open();
    void Close();
    void PushEnvironment(lua_State* L, Resource& r);  // a new, empty world for the resource's scripts

    // ---- lua_host.cpp ----
    void PushPlayer(lua_State* L, PlayerId id);
    RefPtr Keep(lua_State* L, int index);  // holds on to the value at `index`
    void Push(lua_State* L, const RefPtr& ref) { lua_rawgeti(L, LUA_REGISTRYINDEX, ref->id); }
    // Stack of L: function, arguments. Consumes them and leaves `results` values. False = the script failed; the message
    // is in `failure` when given, and written to the log otherwise.
    bool Run(Resource* resource, lua_State* L, int arguments, int results, const std::string& what, std::string* failure = nullptr);
    void ScriptError(Resource* resource, const std::string& what, const std::string& message);
    // Calls the handlers of an event with the `arguments` values on top of L (consumed). `source` is the player or 0.
    // only != nullptr: just that resource's handlers. copy: every resource gets its own copy of the arguments.
    EventState Fire(lua_State* L, const std::string& name, PlayerId source, int arguments, Resource* only = nullptr,
                    bool cancellable = false, bool copy = false);
    // The handlers of the command that `line` begins with ("/" in front or not), run on L. False = there is none.
    bool RunCommand(lua_State* L, PlayerId player, const std::string& line);
    // onPlayerReady for this resource: once per player, as soon as it runs and the player has the current files.
    void Greet(Resource& r, PlayerId player);
    void DropBindings(Resource* r);
    // Tells the server whether the resource still wants to hear the key from this player.
    void WantKey(PlayerId player, const std::string& key, const Resource& r);
    void KeyPressed(PlayerId player, const std::string& key, bool down);
    void InstallServerHooks();

    // ---- resources.cpp ----
    bool ParseMeta(Resource& r, std::string* error) const;
    Resource* Find(const std::string& name);
    Resource* RunningGamemode() const;
    void Scan();
    bool Start(const std::string& name, std::set<std::string>& chain);
    bool Stop(const std::string& name);
    bool Restart(const std::string& name);
    static uint64_t Stamp(const Resource& r);
    bool Setting(const Resource& r, const std::string& name, std::string* out) const;
    bool ChangeSetting(lua_State* L, Resource& r, const std::string& name, const std::string& value, std::string* error);
    static void PushSetting(lua_State* L, const std::string& value);

    // ---- api.cpp ----
    static const luaL_Reg* Api();

    // ---- items_api.cpp: items (server/core/items.h) ----
    struct OwnedType {
        Resource* resource;
        core::ItemType type;
    };
    std::map<std::string, OwnedType> itemTypes;           // what resources have defined
    std::shared_ptr<const core::ItemTypes> itemSnapshot;  // what the database's thread works with; made anew after a change
    int64_t itemStamp = 0;                                // what new items of stamped types get (setItemStamp)
    std::shared_ptr<const core::ItemTypes> ItemTypesNow();
    void DropItemTypes(Resource* r);
    static const luaL_Reg* ItemsApi();

    // ---- data_api.cpp: accounts and the database ----
    static const luaL_Reg* DataApi();
    void OpenDatabase(lua_State* L);  // the scripts' database and its thread, at the first use
    // Remembers who asked; `index` is the callback or nil. Raises when the resource has too many questions waiting.
    lua_Integer Remember(lua_State* L, Resource* resource, int index);
    // The answer: pushes ok and what `push` adds (it returns how many values) to the callback, if its resource still runs.
    // A failure nobody waits for is reported as a script error.
    void Answer(lua_Integer id, bool ok, const std::string& what, const std::string& problem,
                const std::function<int(lua_State*)>& push);
};

}  // namespace mdmp
