// The Lua state and what a script can reach from it.
//   - Only harmless parts of the standard library: no io, package, debug, load, dofile, require; of os only the clock.
//   - Every resource has its own environment with its own copies of the libraries and the API: nothing a script can write
//     to is shared with another resource. The metatables of strings and players cannot be reached.
//   - Memory has a limit, and code that runs too long is stopped. pcall and coroutines cannot be used to go on anyway.
//     The watchdog raises its error from a debug hook, and until a pcall or resume has caught it, Lua runs without hooks.
//     Two things would run script code in that state: the message handler of xpcall, and __close of a coroutine that the
//     error ended (closed by coroutine.wrap or coroutine.close). The handler is not run then, and no coroutine that
//     ended with an error can be closed.
//   - Functions of the library that can loop for ages inside C, where nothing can stop them, are narrowed.
// Not covered: a pathological pattern in string.find / match / gsub can also take very long inside C. Never use text a
// player sent as a pattern.
#include <chrono>
#include <cstdlib>

#include "internal.h"

namespace mdmp {

using scripting::kHookInstructions;

namespace {

constexpr const char* kLibraries = "mdmp.libraries";  // registry: the originals every environment is copied from
constexpr const char* kPrelude = "mdmp.prelude";
constexpr lua_Integer kMaxMoved = 10000000;

const char* const kBaseFunctions[] = {"assert", "error",  "getmetatable", "ipairs",   "next",     "pairs",  "rawequal", "rawget",
                                      "rawlen", "rawset", "select",       "tonumber", "tostring", "type",   nullptr};
const char* const kLibraryNames[] = {"table", "string", "math", "utf8", "coroutine", "os", nullptr};

// Memory is limited while scripts run. What the server itself puts into the state (arguments of an event) is always let
// through: a failure there would have no script to fail and would end the process.
void* Allocate(void* user, void* block, size_t oldSize, size_t newSize) {
    auto* self = static_cast<LuaHost::Impl*>(user);
    const size_t before = block ? oldSize : 0;  // for a new block `oldSize` is a type, not a size
    if (!newSize) {
        self->memoryUsed -= before;
        std::free(block);
        return nullptr;
    }
    if (newSize > before && self->depth && self->memoryUsed + (newSize - before) > self->memoryLimit) return nullptr;
    void* result = std::realloc(block, newSize);
    if (result) self->memoryUsed = self->memoryUsed - before + newSize;
    return result;
}

int Panic(lua_State* L) {
    const char* message = lua_tostring(L, -1);
    LuaHost::Impl::Of(L)->Out(std::string("[lua] FATAL: ") + (message ? message : "unknown error"));
    return 0;
}

// Once the time is up, every further instruction raises the error again, so no pcall and no resume can carry on.
void Watchdog(lua_State* L, lua_Debug*) {
    LuaHost::Impl* self = LuaHost::Impl::Of(L);
    if (!self->depth) return;
    if (!self->tripped && std::chrono::steady_clock::now() - self->started <= std::chrono::milliseconds(self->options.watchdogMs)) {
        if (lua_gethookcount(L) != kHookInstructions) lua_sethook(L, Watchdog, LUA_MASKCOUNT, kHookInstructions);
        return;
    }
    self->tripped = true;
    lua_sethook(L, Watchdog, LUA_MASKCOUNT, 1);
    luaL_error(L, "the script ran for more than %d ms without returning (endless loop?)", self->options.watchdogMs);
}

// check(...) -> ... ; raises when the watchdog is unwinding the script (used around pcall and coroutine.resume)
int Check(lua_State* L) {
    LuaHost::Impl* self = LuaHost::Impl::Of(L);
    if (self->tripped)
        return luaL_error(L, "the script ran for more than %d ms without returning (endless loop?)", self->options.watchdogMs);
    return lua_gettop(L);
}

int IsTripped(lua_State* L) {
    lua_pushboolean(L, LuaHost::Impl::Of(L)->tripped);
    return 1;
}

// coroutine.close, the original as upvalue 1. A coroutine that ended with an error may have been ended by the watchdog,
// and closing it would run its __close where nothing can stop it. Its state tells, whatever happened since.
int CloseCoroutine(lua_State* L) {
    if (!lua_isnone(L, 1)) {
        lua_State* task = lua_tothread(L, 1);
        luaL_argexpected(L, task, 1, "coroutine");
        const int status = lua_status(task);
        if (status != LUA_OK && status != LUA_YIELD) {
            lua_pushboolean(L, 0);
            lua_pushliteral(L, "a coroutine that ended with an error cannot be closed");
            return 2;
        }
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

int SetMetatable(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const int type = lua_type(L, 2);
    luaL_argexpected(L, type == LUA_TNIL || type == LUA_TTABLE, 2, "nil or table");
    if (luaL_getmetafield(L, 1, "__metatable") != LUA_TNIL) return luaL_error(L, "cannot change a protected metatable");
    if (type == LUA_TTABLE) {
        // a finaliser would run at any moment, inside whatever happens to be running then
        lua_pushliteral(L, "__gc");
        if (lua_rawget(L, 2) != LUA_TNIL) return luaL_error(L, "__gc is not available to scripts");
        lua_pop(L, 1);
    }
    lua_settop(L, 2);
    lua_setmetatable(L, 1);
    return 1;
}

// table.insert / table.remove: with __len of its own a table can claim any length, and they would shift that many
// entries inside C. The original is upvalue 1.
int NoOwnLength(lua_State* L) {
    if (lua_type(L, 1) == LUA_TTABLE && luaL_getmetafield(L, 1, "__len") != LUA_TNIL)
        return luaL_error(L, "table.insert and table.remove do not work here on a table with __len");
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

int NarrowMove(lua_State* L) {
    const lua_Integer from = luaL_checkinteger(L, 2), to = luaL_checkinteger(L, 3);
    luaL_argcheck(L, to < from || static_cast<lua_Unsigned>(to) - static_cast<lua_Unsigned>(from) < kMaxMoved, 3,
                  "too many elements to move");
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

int AsyncFailed(lua_State* L) {
    lua_State* task = lua_tothread(L, 1);
    const char* message = lua_tostring(L, 2);
    LuaHost::Impl* self = LuaHost::Impl::Of(L);
    luaL_traceback(L, task ? task : L, message ? message : "(error object is not a string)", 0);
    self->ScriptError(self->current, "async", lua_tostring(L, -1));
    return 0;
}

// Run once for every environment. It gets the raw functions as arguments; what it hands to the scripts keeps them out
// of reach. Written in Lua, so that a coroutine can wait across these functions.
const char* const kPreludeSource = R"LUA(
local env, check, tripped, setmetatable, rawpcall, rawxpcall, rawresume, create, running, yield, asyncFailed = ...
local pack, unpack, select, type, rawequal, error = table.pack, table.unpack, select, type, rawequal, error
local call, setTimer = env.call, env.setTimer

env.setmetatable = setmetatable
env.pcall = function(...) return check(rawpcall(...)) end
env.xpcall = function(body, handler, ...)
    if type(handler) ~= "function" then error("xpcall: a function expected as the message handler", 2) end
    return check(rawxpcall(body, function(problem)
        if tripped() then return problem end  -- this would run where nothing can stop it
        return handler(problem)
    end, ...))
end

local function resume(...) return check(rawresume(...)) end
env.coroutine.resume = resume
-- written here: the library's own wrap closes a coroutine that ended with an error by itself
env.coroutine.wrap = function(body)
    if type(body) ~= "function" then error("coroutine.wrap: a function expected", 2) end
    local task = create(body)
    local function results(ok, ...)
        if not ok then error((...), 0) end
        return ...
    end
    return function(...) return results(resume(task, ...)) end
end

-- exports.<resource>:<function>(...) and exports.<resource>.<function>(...), both through call()
env.exports = setmetatable({}, {
    __index = function(_, resource)
        local proxy
        proxy = setmetatable({}, {
            __index = function(_, name)
                return function(...)
                    if select("#", ...) > 0 and rawequal((...), proxy) then
                        return call(resource, name, select(2, ...))
                    end
                    return call(resource, name, ...)
                end
            end,
            __metatable = "protected",
        })
        return proxy
    end,
    __newindex = function() error("exports cannot be written to", 2) end,
    __metatable = "protected",
})

-- async / await: code that waits without stopping the server
local tasks = setmetatable({}, { __mode = "k" })
local promises = setmetatable({}, { __mode = "k" })

local function step(task, ...)
    local ok, problem = resume(task, ...)
    if not ok then asyncFailed(task, problem) end
end

env.async = function(body, ...)
    if type(body) ~= "function" then error("async: a function expected", 2) end
    local task = create(body)
    tasks[task] = true
    step(task, ...)
end

env.createPromise = function()
    local state = { done = false, waiting = {} }
    local promise = setmetatable({}, { __metatable = "protected", __name = "promise" })
    promises[promise] = state
    local function settle(ok, ...)
        if state.done then return false end
        state.done, state.ok, state.values = true, ok, pack(...)
        local waiting = state.waiting
        state.waiting = {}
        for i = 1, #waiting do step(waiting[i]) end
        return true
    end
    return promise, function(...) return settle(true, ...) end, function(why) return settle(false, why) end
end

env.await = function(promise)
    local state = promises[promise]
    if not state then error("await: a promise expected", 2) end
    if not state.done then
        local task = running()
        if not tasks[task] then error("await works only inside async()", 2) end
        state.waiting[#state.waiting + 1] = task
        repeat yield() until state.done
    end
    if not state.ok then error(state.values[1], 2) end
    return unpack(state.values, 1, state.values.n)
end

env.sleep = function(milliseconds)
    local promise, resolve = env.createPromise()
    setTimer(resolve, milliseconds, 1)
    return env.await(promise)
end

-- the database from inside async(): wait for the answer; a failure becomes an error
local createPromise, await = env.createPromise, env.await
local dbQuery, dbBatch, dbMigrate = env.dbQuery, env.dbBatch, env.dbMigrate
local function answered(ask, ...)
    if not tasks[running()] then error("the database can be waited for only inside async()", 3) end
    local promise, resolve, reject = createPromise()
    local arguments = pack(...)
    arguments[arguments.n + 1] = function(ok, result, info)
        if ok then resolve(result, info) else reject(result) end
    end
    ask(unpack(arguments, 1, arguments.n + 1))
    return await(promise)
end
env.dbAwait = function(sql, parameters) return answered(dbQuery, sql, parameters) end
env.dbBatchAwait = function(statements) return answered(dbBatch, statements) end
env.dbMigrateAwait = function(steps) return answered(dbMigrate, steps) end
)LUA";

// A copy of the table at `index`, one level deep: the libraries hold only functions and numbers.
void PushShallowCopy(lua_State* L, int index) {
    index = lua_absindex(L, index);
    lua_newtable(L);
    for (lua_pushnil(L); lua_next(L, index);) {
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_rawset(L, -4);
    }
}

// Replaces library.name by `wrapper` with the original as its upvalue. The library table is on top of the stack.
void Wrap(lua_State* L, const char* name, lua_CFunction wrapper) {
    lua_getfield(L, -1, name);
    lua_pushcclosure(L, wrapper, 1);
    lua_setfield(L, -2, name);
}

}  // namespace

void LuaHost::Impl::Open() {
    memoryLimit = static_cast<size_t>(options.memoryMB > 0 ? options.memoryMB : 1) * 1024 * 1024;
    const auto seed = static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count());
    main = lua_newstate(Allocate, this, seed);
    *static_cast<Impl**>(lua_getextraspace(main)) = this;  // new coroutines copy this
    lua_atpanic(main, Panic);
    const luaL_Reg libraries[] = {{LUA_GNAME, luaopen_base},       {LUA_TABLIBNAME, luaopen_table},
                                  {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math},
                                  {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
                                  {LUA_OSLIBNAME, luaopen_os}};
    for (const luaL_Reg& library : libraries) {
        luaL_requiref(main, library.name, library.func, 1);
        lua_pop(main, 1);
    }
    lua_sethook(main, Watchdog, LUA_MASKCOUNT, kHookInstructions);  // coroutines inherit it

    // narrow the originals: string methods ("x"):f() reach the original string table, not a resource's copy
    lua_getglobal(main, "string");
    lua_pushnil(main);
    lua_setfield(main, -2, "dump");
    lua_pop(main, 1);
    lua_getglobal(main, "table");
    Wrap(main, "insert", NoOwnLength);
    Wrap(main, "remove", NoOwnLength);
    Wrap(main, "move", NarrowMove);
    lua_pop(main, 1);
    lua_getglobal(main, "coroutine");  // before the environments copy it
    Wrap(main, "close", CloseCoroutine);
    lua_pop(main, 1);
    lua_pushliteral(main, "");
    lua_getmetatable(main, -1);
    lua_pushliteral(main, "protected");
    lua_setfield(main, -2, "__metatable");
    lua_pop(main, 2);

    luaL_newmetatable(main, scripting::kPlayerMeta);
    lua_pushcfunction(main, [](lua_State* L) {
        const PlayerId id = *static_cast<PlayerId*>(luaL_checkudata(L, 1, scripting::kPlayerMeta));
        const Player* p = Of(L)->server.Get(id);
        lua_pushfstring(L, "player: %s", p ? p->name.c_str() : "(left)");
        return 1;
    });
    lua_setfield(main, -2, "__tostring");
    lua_pushliteral(main, "protected");
    lua_setfield(main, -2, "__metatable");
    lua_pop(main, 1);
    lua_newtable(main);  // players: weak values, serial -> userdata, so that `==` and table keys work
    lua_newtable(main);
    lua_pushliteral(main, "v");
    lua_setfield(main, -2, "__mode");
    lua_setmetatable(main, -2);
    lua_setfield(main, LUA_REGISTRYINDEX, "mdmp.players");

    // the originals every environment is made from
    lua_newtable(main);
    for (const char* const* name = kBaseFunctions; *name; name++) {
        lua_getglobal(main, *name);
        lua_setfield(main, -2, *name);
    }
    for (const char* const* name = kLibraryNames; *name; name++) {
        lua_getglobal(main, *name);
        lua_setfield(main, -2, *name);
    }
    lua_getfield(main, -1, "os");  // only the clock
    lua_newtable(main);
    for (const char* name : {"time", "date", "clock", "difftime"}) {
        lua_getfield(main, -2, name);
        lua_setfield(main, -2, name);
    }
    lua_setfield(main, -3, "os");
    lua_pop(main, 1);
    lua_setfield(main, LUA_REGISTRYINDEX, kLibraries);

    if (luaL_loadbufferx(main, kPreludeSource, std::char_traits<char>::length(kPreludeSource), "=prelude", "t") != LUA_OK) {
        Out(std::string("[lua] FATAL: the prelude does not compile: ") + lua_tostring(main, -1));
        std::abort();
    }
    lua_setfield(main, LUA_REGISTRYINDEX, kPrelude);
}

void LuaHost::Impl::Close() {
    events.clear();
    commands.clear();
    timers.clear();
    if (main) lua_close(main);
    main = nullptr;
}

void LuaHost::Impl::PushEnvironment(lua_State* L, Resource& r) {
    luaL_checkstack(L, 24, "environment");
    lua_newtable(L);
    const int env = lua_gettop(L);
    lua_getfield(L, LUA_REGISTRYINDEX, kLibraries);
    const int originals = lua_gettop(L);
    for (const char* const* name = kBaseFunctions; *name; name++) {
        lua_getfield(L, originals, *name);
        lua_setfield(L, env, *name);
    }
    for (const char* const* name = kLibraryNames; *name; name++) {
        lua_getfield(L, originals, *name);
        PushShallowCopy(L, -1);
        lua_setfield(L, env, *name);
        lua_pop(L, 1);
    }
    lua_getfield(L, env, "table");
    lua_getfield(L, -1, "unpack");
    lua_setfield(L, env, "unpack");  // MTA scripts expect it as a global
    lua_pop(L, 2);                   // the copy of "table" and the originals

    lua_pushvalue(L, env);
    luaL_setfuncs(L, Api(), 0);
    luaL_setfuncs(L, DataApi(), 0);
    luaL_setfuncs(L, ItemsApi(), 0);
    lua_pop(L, 1);
    lua_pushvalue(L, env);
    lua_setfield(L, env, "_G");
    lua_pushliteral(L, LUA_VERSION);
    lua_setfield(L, env, "_VERSION");

    lua_getfield(L, LUA_REGISTRYINDEX, kPrelude);
    lua_pushvalue(L, env);
    lua_pushcfunction(L, Check);
    lua_pushcfunction(L, IsTripped);
    lua_pushcfunction(L, SetMetatable);
    for (const char* name : {"pcall", "xpcall"}) lua_getglobal(L, name);
    lua_getglobal(L, "coroutine");
    const int coroutine = lua_gettop(L);
    for (const char* name : {"resume", "create", "running", "yield"}) lua_getfield(L, coroutine, name);
    lua_remove(L, coroutine);
    lua_pushcfunction(L, AsyncFailed);
    std::string failure;
    if (!Run(&r, L, 11, 0, "prelude", &failure)) Out("[lua] FATAL: the prelude failed: " + failure);
}

}  // namespace mdmp
