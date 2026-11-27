// The functions scripts call. Every one uses the state `L` it was called on: that may be a coroutine.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include "internal.h"

namespace mdmp {

namespace {

using scripting::kMaxHandlers;
using scripting::kMaxNesting;
using scripting::kMaxTimers;
using Impl = LuaHost::Impl;
using Resource = scripting::Resource;
using Handler = scripting::Handler;
using Handlers = std::map<std::string, std::vector<Handler>>;

constexpr size_t kMaxDataFile = 4 * 1024 * 1024;
constexpr uintmax_t kMaxDataTotal = 64 * 1024 * 1024;  // of one resource
constexpr size_t kMaxDataFiles = 1000;

using scripting::CheckPlayer;
using scripting::Self;
Resource* Current(lua_State* L) { return scripting::CurrentResource(L); }
std::string Text(lua_State* L, int index) { return scripting::CheckText(L, index); }
int Bool(lua_State* L, bool value) {
    lua_pushboolean(L, value);
    return 1;
}
int Failed(lua_State* L, const std::string& why) {  // false, why
    lua_pushboolean(L, 0);
    lua_pushlstring(L, why.data(), why.size());
    return 2;
}
PlayerId CheckSerial(lua_State* L, int index) {
    return *static_cast<PlayerId*>(luaL_checkudata(L, index, scripting::kPlayerMeta));
}

// ---- events and commands ----

int Add(lua_State* L, Handlers& table) {
    const std::string name = Text(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    Resource* r = Current(L);
    size_t held = 0;
    for (const auto& kv : table)
        held += static_cast<size_t>(std::count_if(kv.second.begin(), kv.second.end(), [r](const Handler& h) { return h.resource == r; }));
    if (held >= kMaxHandlers) return luaL_error(L, "too many handlers: is one added again and again?");
    table[name].push_back(Handler{r, Self(L)->Keep(L, 2)});
    return Bool(L, true);
}

// Removes this resource's handlers of that name; with a function only those of that function.
int Remove(lua_State* L, Handlers& table) {
    const std::string name = Text(L, 1);
    const bool one = !lua_isnoneornil(L, 2);
    if (one) luaL_checktype(L, 2, LUA_TFUNCTION);
    Resource* r = Current(L);
    const auto found = table.find(name);
    if (found == table.end()) return Bool(L, false);
    bool removed = false;
    auto& list = found->second;
    for (size_t i = 0; i < list.size();) {
        bool matches = list[i].resource == r;
        if (matches && one) {
            Self(L)->Push(L, list[i].function);
            matches = lua_rawequal(L, -1, 2) != 0;
            lua_pop(L, 1);
        }
        if (!matches) {
            i++;
            continue;
        }
        *list[i].removed = true;
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
        removed = true;
    }
    return Bool(L, removed);
}

int addEventHandler(lua_State* L) { return Add(L, Self(L)->events); }
int removeEventHandler(lua_State* L) { return Remove(L, Self(L)->events); }
int addCommandHandler(lua_State* L) { return Add(L, Self(L)->commands); }
int removeCommandHandler(lua_State* L) { return Remove(L, Self(L)->commands); }

int addEvent(lua_State* L) {
    const std::string name = Text(L, 1);
    luaL_argcheck(L,
                  !name.empty() && name.size() <= 64 &&
                      name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_:.-") == std::string::npos,
                  1, "an event name of letters, digits and _ : . -");
    luaL_argcheck(L, !scripting::IsBuiltInEvent(name), 1, "that is an event of the server");
    Self(L)->customEvents[name].insert(Current(L));
    return Bool(L, true);
}

// triggerEvent(name, player | nil, ...) -> true, or false and the reason when a handler cancelled it
int triggerEvent(lua_State* L) {
    Impl* self = Self(L);
    const std::string name = Text(L, 1);
    if (!self->customEvents.count(name)) return luaL_error(L, "triggerEvent: no resource has declared '%s' with addEvent", name.c_str());
    PlayerId source = 0;
    if (!lua_isnoneornil(L, 2)) source = CheckSerial(L, 2);
    if (self->depth >= kMaxNesting) return luaL_error(L, "events and exports call each other too deep");
    const int arguments = std::max(0, lua_gettop(L) - 2);
    lua_settop(L, 2 + arguments);
    luaL_checkstack(L, arguments + 4, "event");
    for (int i = 0; i < arguments; i++) {  // refuse what cannot be passed on before anything has happened
        scripting::PushCopy(L, 3 + i);
        lua_pop(L, 1);
    }
    const auto state = self->Fire(L, name, source, arguments, nullptr, true, true);
    if (self->tripped) return luaL_error(L, "the script ran for too long");
    lua_pushboolean(L, !state.cancelled);
    if (!state.cancelled) return 1;
    lua_pushlstring(L, state.reason.data(), state.reason.size());
    return 2;
}

int cancelEvent(lua_State* L) {
    const std::string reason = luaL_optstring(L, 1, "");
    auto* event = Self(L)->event;
    if (!event || !event->cancellable) return Bool(L, false);
    event->cancelled = true;
    if (!reason.empty()) event->reason = reason;
    return Bool(L, true);
}
int wasEventCancelled(lua_State* L) { return Bool(L, Self(L)->event && Self(L)->event->cancelled); }
int getCancelReason(lua_State* L) {
    const auto* event = Self(L)->event;
    lua_pushstring(L, event ? event->reason.c_str() : "");
    return 1;
}

// ---- timers ----

int setTimer(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    const lua_Integer interval = luaL_checkinteger(L, 2);
    const lua_Integer times = luaL_optinteger(L, 3, 1);
    luaL_argcheck(L, interval >= 10 && interval <= 86400000, 2, "10 ms to 24 h");
    luaL_argcheck(L, times >= 0 && times <= 1000000000, 3, "0 (for ever) or more");
    Impl* self = Self(L);
    Resource* r = Current(L);
    const auto held = std::count_if(self->timers.begin(), self->timers.end(), [r](const auto& kv) { return kv.second.resource == r; });
    if (static_cast<size_t>(held) >= kMaxTimers) return luaL_error(L, "too many timers: is one set again and again?");
    scripting::Timer timer;
    timer.resource = r;
    timer.function = self->Keep(L, 1);
    timer.interval = static_cast<uint32_t>(interval);
    timer.next = self->now + timer.interval;
    timer.left = static_cast<int>(times);
    for (int i = 4; i <= lua_gettop(L); i++) timer.arguments.push_back(self->Keep(L, i));
    const lua_Integer id = self->nextTimer++;
    self->timers.emplace(id, std::move(timer));
    lua_pushinteger(L, id);
    return 1;
}
int killTimer(lua_State* L) {
    Impl* self = Self(L);
    const auto found = self->timers.find(luaL_checkinteger(L, 1));
    if (found == self->timers.end() || found->second.resource != Current(L)) return Bool(L, false);
    self->timers.erase(found);
    return Bool(L, true);
}

// ---- output ----

int outputServerLog(lua_State* L) {
    const std::string name = Current(L)->name;
    Self(L)->Out("[" + name + "] " + luaL_tolstring(L, 1, nullptr));
    return 0;
}
int print(lua_State* L) {
    std::string line;
    const int top = lua_gettop(L);
    for (int i = 1; i <= top; i++) {
        if (i > 1) line += '\t';
        line += luaL_tolstring(L, i, nullptr);
        lua_pop(L, 1);
        if (line.size() > 8192) {
            line.resize(8192);
            break;
        }
    }
    Self(L)->Out("[print] " + line);
    return 0;
}

// ---- players ----

int getPlayers(lua_State* L) {
    Impl* self = Self(L);
    const auto ids = self->server.Players();
    lua_createtable(L, static_cast<int>(ids.size()), 0);
    int i = 1;
    for (PlayerId id : ids) {
        self->PushPlayer(L, id);
        lua_rawseti(L, -2, i++);
    }
    return 1;
}
int isElement(lua_State* L) {
    const void* p = luaL_testudata(L, 1, scripting::kPlayerMeta);
    return Bool(L, p && Self(L)->server.Get(*static_cast<const PlayerId*>(p)));
}
int getPlayerName(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    lua_pushlstring(L, p->name.data(), p->name.size());
    return 1;
}
int getPlayerID(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    lua_pushinteger(L, p->wireId);
    return 1;
}
int getPlayerPosition(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || !p->hasPos) return Bool(L, false);
    lua_pushnumber(L, p->state.x);
    lua_pushnumber(L, p->state.y);
    lua_pushnumber(L, p->state.z);
    return 3;
}
// The way the character faces, in the game's degrees: spawnPlayer's yaw.
int getPlayerRotation(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || !p->hasPos) return Bool(L, false);
    lua_pushnumber(L, p->state.yaw);
    return 1;
}
int isPlayerReady(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && p->ready);
}
// ---- the way into the world and the client's rules ----

// An optional number in the options table at `index`: false when it is not there, an error when it is not a number.
bool OptionNumber(lua_State* L, int index, const char* name, float* out) {
    const int type = lua_getfield(L, index, name);
    if (type == LUA_TNIL) {
        lua_pop(L, 1);
        return false;
    }
    if (type != LUA_TNUMBER) luaL_error(L, "spawnPlayer: '%s' has to be a number", name);
    *out = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);
    return true;
}

// spawnPlayer(player [, { x =, y =, z =, yaw =, map = }]): without x, y and z where the game starts a character; without
// a map the server's. onPlayerSpawn comes when the client says it is there.
int spawnPlayer(lua_State* L) {
    CheckPlayer(L, 1);
    SpawnPlace place;
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        const int given = static_cast<int>(OptionNumber(L, 2, "x", &place.x)) + static_cast<int>(OptionNumber(L, 2, "y", &place.y)) +
                          static_cast<int>(OptionNumber(L, 2, "z", &place.z));
        if (given != 0 && given != 3) return luaL_error(L, "spawnPlayer: give x, y and z together, or none of them");
        place.hasPlace = given == 3;
        if (OptionNumber(L, 2, "yaw", &place.yaw) && !place.hasPlace)
            return luaL_error(L, "spawnPlayer: a yaw needs a place (x, y, z)");
        const int map = lua_getfield(L, 2, "map");
        if (map == LUA_TSTRING) place.map = lua_tostring(L, -1);
        else if (map != LUA_TNIL) return luaL_error(L, "spawnPlayer: 'map' has to be a name");
        lua_pop(L, 1);
    }
    if (!place.map.empty() && !FindMap(place.map)) return luaL_error(L, "spawnPlayer: unknown map '%s'", place.map.c_str());
    if (!IsFinitePlace(place)) return luaL_error(L, "spawnPlayer: the place is not made of ordinary numbers");
    // reading the options may have run metamethods: the player is looked up again
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.Spawn(p->serial, place));
}
int isPlayerSpawned(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && p->spawned);
}
int getServerMap(lua_State* L) {
    lua_pushstring(L, Self(L)->server.Config().map.c_str());
    return 1;
}

// setPlayerFeature(player, name, on): this resource turns a feature of the game on, or takes that back. A feature is on
// while any resource keeps it on; what a stopped resource turned on goes with it.
int setPlayerFeature(lua_State* L) {
    CheckPlayer(L, 1);
    const std::string name = Text(L, 2);
    luaL_checktype(L, 3, LUA_TBOOLEAN);
    if (!IsFeature(name)) {
        std::string known;
        for (const Feature& feature : kFeatures) known += std::string(known.empty() ? "" : ", ") + feature.name;
        return luaL_error(L, "setPlayerFeature: no feature '%s' (there are: %s)", name.c_str(), known.c_str());
    }
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.SetFeature(p->serial, Current(L)->name, name, lua_toboolean(L, 3) != 0));
}
int getPlayerFeatures(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    const auto on = Self(L)->server.Features(p->serial);
    lua_createtable(L, static_cast<int>(on.size()), 0);
    int i = 1;
    for (const auto& feature : on) {
        lua_pushlstring(L, feature.data(), feature.size());
        lua_rawseti(L, -2, i++);
    }
    return 1;
}

// executeCommand(player, line): runs the command's handlers, as for a line the player typed (a chat of the gamemode's
// calls it). -> false when there is no such command.
int executeCommand(lua_State* L) {
    Impl* self = Self(L);
    const Player* p = CheckPlayer(L, 1);
    const std::string line = Text(L, 2);
    if (!p) return Bool(L, false);
    if (self->depth >= kMaxNesting) return luaL_error(L, "events and exports call each other too deep");
    const bool ran = self->RunCommand(L, p->serial, line);
    if (self->tripped) return luaL_error(L, "the script ran for too long");
    return Bool(L, ran);
}

int kickPlayer(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    const char* reason = luaL_optstring(L, 2, "kicked");
    if (!p) return Bool(L, false);
    Self(L)->server.Kick(p->serial, reason);
    return Bool(L, true);
}

// ---- stats and life. The server keeps them until the player leaves; what they mean is the scripts' business. ----

std::string CheckStatName(lua_State* L, int index) {
    const std::string name = Text(L, index);
    luaL_argcheck(L, IsStatName(name), index, "a name of 1 to 32 letters a-z, digits and _");
    return name;
}

double CheckNumber(lua_State* L, int index) {
    const double value = luaL_checknumber(L, index);
    luaL_argcheck(L, std::isfinite(value), index, "an ordinary number");
    return value;
}

// setPlayerStat(player, name, value [, max]) -> true, or false when the player left or has too many stats. The value is
// kept from 0 to max (the one given, the one before, or 100).
int setPlayerStat(lua_State* L) {
    CheckPlayer(L, 1);
    const std::string name = CheckStatName(L, 2);
    const double value = CheckNumber(L, 3);
    double max = 0;
    const bool withMax = !lua_isnoneornil(L, 4);
    if (withMax) {
        max = CheckNumber(L, 4);
        luaL_argcheck(L, max >= 0 && max <= kMaxStatValue, 4, "from 0 to 1e12");
    }
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.SetStat(p->serial, name, value, withMax ? &max : nullptr));
}

// getPlayerStat(player, name) -> value, max; false when there is none
int getPlayerStat(lua_State* L) {
    CheckPlayer(L, 1);
    const std::string name = CheckStatName(L, 2);
    const Player* p = CheckPlayer(L, 1);
    const Stat* stat = p ? Self(L)->server.GetStat(p->serial, name) : nullptr;
    if (!stat) return Bool(L, false);
    lua_pushnumber(L, stat->value);
    lua_pushnumber(L, stat->max);
    return 2;
}

// killPlayer(player [, reason]): the character in the world dies (onPlayerWasted); spawnPlayer brings it back
int killPlayer(lua_State* L) {
    CheckPlayer(L, 1);
    const std::string reason = lua_isnoneornil(L, 2) ? std::string() : Text(L, 2);
    Impl* self = Self(L);
    if (self->depth >= kMaxNesting) return luaL_error(L, "events and exports call each other too deep");
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && self->server.Kill(p->serial, reason));
}

int isPlayerDead(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && p->dead);
}

// ---- the movement check (server/core/movement.h) ----

const char* const kModes[] = {"off", "log", "enforce"};  // as core::MoveMode

// setPlayerMovementLimits(player, { speed =, rise =, fall =, check = "enforce" | "log" | "off" }): what the table does
// not name stays as it is. The limits are this resource's: gone with it, the usual ones come back.
int setPlayerMovementLimits(lua_State* L) {
    CheckPlayer(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    const Player* before = CheckPlayer(L, 1);
    core::MoveLimits limits = before ? before->limits : core::MoveLimits{};
    for (const auto& [name, to] : {std::pair<const char*, float*>{"speed", &limits.speed}, {"rise", &limits.rise},
                                   {"fall", &limits.fall}})
        if (OptionNumber(L, 2, name, to) && !(std::isfinite(*to) && *to >= 0 && *to <= 1.0e6f))
            return luaL_error(L, "setPlayerMovementLimits: '%s' has to be from 0 to 1000000", name);
    const int type = lua_getfield(L, 2, "check");
    if (type != LUA_TNIL) {
        const char* wanted = type == LUA_TSTRING ? lua_tostring(L, -1) : "";
        int mode = 0;
        while (mode < 3 && std::strcmp(wanted, kModes[mode]) != 0) mode++;
        if (mode == 3) return luaL_error(L, "setPlayerMovementLimits: 'check' is \"enforce\", \"log\" or \"off\"");
        limits.mode = static_cast<core::MoveMode>(mode);
    }
    lua_pop(L, 1);
    // reading the table may have run metamethods: the player is looked up again
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.SetMoveLimits(p->serial, Current(L)->name, limits));
}

// -> { speed, rise, fall, check }: check is how the player is checked now (the server's movement_check may be milder)
int getPlayerMovementLimits(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    const core::MoveLimits limits = p->limits;
    const auto mode = Self(L)->server.MoveModeOf(p->serial);
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, limits.speed);
    lua_setfield(L, -2, "speed");
    lua_pushnumber(L, limits.rise);
    lua_setfield(L, -2, "rise");
    lua_pushnumber(L, limits.fall);
    lua_setfield(L, -2, "fall");
    lua_pushstring(L, kModes[static_cast<int>(mode)]);
    lua_setfield(L, -2, "check");
    return 1;
}

// ---- keys ----

// bindKey(player, key, "down" | "up" | "both", function, ...) -> true. The function gets the player, the key, "down" or
// "up", and the further arguments. The client tells only about keys some resource has bound; the game gets them too.
// While a window of the server takes the keyboard, only F1 to F12 are heard: the others are being typed.
int bindKey(lua_State* L) {
    CheckPlayer(L, 1);
    const std::string key = Text(L, 2), state = Text(L, 3);
    luaL_checktype(L, 4, LUA_TFUNCTION);
    if (!IsKey(key)) return luaL_error(L, "bindKey: no key '%s' a server can hear (docs/lua.md lists them)", key.c_str());
    const bool down = state == "down" || state == "both", up = state == "up" || state == "both";
    luaL_argcheck(L, down || up, 3, "\"down\", \"up\" or \"both\"");
    Impl* self = Self(L);
    Resource* r = Current(L);
    size_t held = 0;
    for (const auto& [where, binds] : self->keys)
        held += static_cast<size_t>(std::count_if(binds.begin(), binds.end(), [r](const auto& b) { return b.resource == r; }));
    if (held >= kMaxHandlers) return luaL_error(L, "too many keys bound: is one bound again and again?");
    scripting::KeyBind bind{r, down, up, self->Keep(L, 4), {}};
    for (int i = 5; i <= lua_gettop(L); i++) bind.arguments.push_back(self->Keep(L, i));
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    self->keys[{p->serial, key}].push_back(std::move(bind));
    self->WantKey(p->serial, key, *r);
    return Bool(L, true);
}

// unbindKey(player, key [, "down" | "up" | "both" [, function]]) -> whether this resource had such a bind. With a state,
// only binds made with that state; with a function, only that function's.
int unbindKey(lua_State* L) {
    CheckPlayer(L, 1);
    const std::string key = Text(L, 2);
    const std::string state = lua_isnoneornil(L, 3) ? std::string() : Text(L, 3);
    luaL_argcheck(L, state.empty() || state == "down" || state == "up" || state == "both", 3, "\"down\", \"up\" or \"both\"");
    const bool one = !lua_isnoneornil(L, 4);
    if (one) luaL_checktype(L, 4, LUA_TFUNCTION);
    Impl* self = Self(L);
    Resource* r = Current(L);
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    const PlayerId id = p->serial;
    const auto found = self->keys.find({id, key});
    if (found == self->keys.end()) return Bool(L, false);
    bool removed = false;
    auto& binds = found->second;
    for (size_t i = 0; i < binds.size();) {
        const auto& bind = binds[i];
        bool matches = bind.resource == r;
        if (matches && !state.empty()) matches = bind.down == (state != "up") && bind.up == (state != "down");
        if (matches && one) {
            self->Push(L, bind.function);
            matches = lua_rawequal(L, -1, 4) != 0;
            lua_pop(L, 1);
        }
        if (!matches) {
            i++;
            continue;
        }
        *bind.removed = true;
        binds.erase(binds.begin() + static_cast<std::ptrdiff_t>(i));
        removed = true;
    }
    if (binds.empty()) self->keys.erase(found);
    if (removed) self->WantKey(id, key, *r);
    return Bool(L, removed);
}

// ---- the interface. A resource shows only its own files; the document id is "<resource>:<file>". ----

int showUI(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    const std::string file = Text(L, 2);
    Resource* r = Current(L);
    bool modal = true, auth = false;
    std::string data = "{}";
    if (!lua_isnoneornil(L, 3)) {
        luaL_checktype(L, 3, LUA_TTABLE);
        if (lua_getfield(L, 3, "modal") != LUA_TNIL) modal = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        lua_getfield(L, 3, "auth");  // a login window: its passwords go to the accounts, never to scripts
        auth = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        if (lua_getfield(L, 3, "data") != LUA_TNIL) {
            data.clear();
            scripting::EncodeJson(L, -1, data, kMaxUiData);
        }
        lua_pop(L, 1);
    }
    const std::string path = r->name + "/" + file;
    if (!Self(L)->server.HasAsset(path)) return luaL_error(L, "showUI: '%s' is not a <file> of this resource", file.c_str());
    // reading the options may have run metamethods: the player is looked up again
    p = CheckPlayer(L, 1);
    if (auth && !Self(L)->server.Accounts()) return luaL_error(L, "showUI: auth = true, but this server has no accounts");
    return Bool(L, p && Self(L)->server.ShowUi(p->serial, r->name + ":" + file, path, modal, data, auth));
}
int hideUI(lua_State* L) {
    const std::string doc = Current(L)->name + ":" + Text(L, 2);
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.HideUi(p->serial, doc));
}
int setUIData(lua_State* L) {
    const std::string doc = Current(L)->name + ":" + Text(L, 2);
    luaL_checktype(L, 3, LUA_TTABLE);
    std::string data;
    scripting::EncodeJson(L, 3, data, kMaxUiData);
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.SetUiData(p->serial, doc, data));
}

// ---- resources: what they export and how they are set ----

int getResourceName(lua_State* L) {
    lua_pushstring(L, Current(L)->name.c_str());
    return 1;
}

// call(resource, name, ...) -> what the export returns. Arguments and results are copies: no resource holds another's
// tables or functions. An error inside becomes an error here.
int call(lua_State* L) {
    Impl* self = Self(L);
    const std::string resource = Text(L, 1), name = Text(L, 2);
    Resource* target = self->Find(resource);
    if (!target || !target->running) return luaL_error(L, "call: the resource '%s' is not running", resource.c_str());
    if (!target->exports.count(name))
        return luaL_error(L, "call: '%s' does not export '%s' (<export function=\"%s\" /> in its meta.xml)", resource.c_str(),
                          name.c_str(), name.c_str());
    if (self->depth >= kMaxNesting) return luaL_error(L, "events and exports call each other too deep");
    const int arguments = lua_gettop(L) - 2;
    luaL_checkstack(L, arguments + 8, "call");
    const int base = lua_gettop(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, target->envRef);
    lua_pushlstring(L, name.data(), name.size());
    lua_rawget(L, -2);
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1))
        return luaL_error(L, "call: '%s' exports '%s' but has no such function", resource.c_str(), name.c_str());
    for (int i = 0; i < arguments; i++) scripting::PushCopy(L, 3 + i);
    std::string failure;
    if (!self->Run(target, L, arguments, LUA_MULTRET, "export " + name, &failure))
        return luaL_error(L, "call %s.%s: %s", resource.c_str(), name.c_str(), failure.c_str());
    const int results = lua_gettop(L) - base;
    luaL_checkstack(L, results + 4, "results");
    for (int i = 0; i < results; i++) scripting::PushCopy(L, base + 1 + i);
    return results;
}

// get("name") -> this resource's setting; get("other.name") -> another's. nil = there is no such setting.
int get(lua_State* L) {
    Impl* self = Self(L);
    std::string name = Text(L, 1);
    const Resource* r = Current(L);
    const size_t dot = name.find('.');
    if (dot != std::string::npos) {
        r = self->Find(name.substr(0, dot));
        name = name.substr(dot + 1);
    }
    std::string value;
    if (!r || !self->Setting(*r, name, &value)) {
        lua_pushnil(L);
        return 1;
    }
    Impl::PushSetting(L, value);
    return 1;
}

// set("name", value): a new value of this resource's own setting, until the server stops -> true, or false and why
int set(lua_State* L) {
    const std::string name = Text(L, 1);
    const int type = lua_type(L, 2);
    luaL_argexpected(L, type == LUA_TSTRING || type == LUA_TNUMBER || type == LUA_TBOOLEAN, 2, "string, number or boolean");
    const std::string value = luaL_tolstring(L, 2, nullptr);
    lua_pop(L, 1);
    std::string error;
    if (!Self(L)->ChangeSetting(L, *Current(L), name, value, &error)) return Failed(L, error);
    return Bool(L, true);
}

// ---- JSON ----

int toJSON(lua_State* L) {
    luaL_checkany(L, 1);
    std::string out;
    scripting::EncodeJson(L, 1, out, scripting::kMaxJson);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}
int fromJSON(lua_State* L) {
    const std::string text = Text(L, 1);
    if (text.size() > scripting::kMaxJson) return luaL_error(L, "fromJSON: the text is too large");
    std::string error;
    if (scripting::DecodeJson(L, text, &error)) return 1;
    lua_pushnil(L);
    lua_pushlstring(L, error.data(), error.size());
    return 2;
}

// ---- files: every resource has its own data folder (data/<resource>/), which a new version of the resource leaves alone ----

// A path that stays inside the folder on every system: lower case, no "..", nothing Windows treats specially.
bool IsDataPath(const std::string& path) {
    if (path.empty() || path.size() > 200 || path.front() == '/' || path.back() == '/') return false;
    if (path.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-./") != std::string::npos) return false;
    for (size_t start = 0; start <= path.size();) {
        size_t end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        const std::string part = path.substr(start, end - start);
        if (part.empty() || part.front() == '.' || part.back() == '.') return false;
        const std::string stem = part.substr(0, part.find('.'));
        if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") return false;
        if (stem.size() == 4 && (stem.rfind("com", 0) == 0 || stem.rfind("lpt", 0) == 0) && stem[3] >= '0' && stem[3] <= '9') return false;
        start = end + 1;
    }
    return true;
}
fs::path DataFile(lua_State* L, const std::string& path) {
    const Resource* r = Current(L);
    if (!IsDataPath(path)) luaL_error(L, "'%s' is not a file of the data folder (lower case, relative, no \"..\")", path.c_str());
    return fs::path(Self(L)->options.dataDirectory) / r->name / path;
}

int fileExists(lua_State* L) {
    const fs::path file = DataFile(L, Text(L, 1));
    std::error_code ec;
    return Bool(L, fs::is_regular_file(file, ec));
}
int fileRead(lua_State* L) {
    const fs::path file = DataFile(L, Text(L, 1));
    std::string content;
    if (!scripting::ReadWholeFile(file, kMaxDataFile, &content)) return Failed(L, "there is no such file, or it is too large");
    lua_pushlstring(L, content.data(), content.size());
    return 1;
}
// The new content replaces the old in one step: a stop in the middle leaves one of the two.
int fileWrite(lua_State* L) {
    const std::string name = Text(L, 1), content = Text(L, 2);
    const fs::path file = DataFile(L, name);
    if (content.size() > kMaxDataFile) return Failed(L, "a file may have at most 4 MB");
    const fs::path folder = fs::path(Self(L)->options.dataDirectory) / Current(L)->name;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (ec) return Failed(L, "cannot create the folder");
    uintmax_t total = content.size();
    size_t count = 1;
    for (const auto& entry : fs::recursive_directory_iterator(folder, ec)) {
        if (!entry.is_regular_file(ec) || fs::equivalent(entry.path(), file, ec)) continue;
        total += entry.file_size(ec);
        count++;
    }
    if (total > kMaxDataTotal || count > kMaxDataFiles) return Failed(L, "the data folder of this resource is full");
    fs::path partial = file;
    partial += ".~new";  // not a name a script can use
    {
        std::ofstream out(partial, std::ios::binary | std::ios::trunc);
        if (!out || !out.write(content.data(), static_cast<std::streamsize>(content.size())) || !out.flush()) {
            return Failed(L, "cannot write the file");
        }
    }
    fs::rename(partial, file, ec);
    if (ec) {
        fs::remove(partial, ec);
        return Failed(L, "cannot replace the file");
    }
    return Bool(L, true);
}
int fileDelete(lua_State* L) {
    const fs::path file = DataFile(L, Text(L, 1));
    std::error_code ec;
    return Bool(L, fs::is_regular_file(file, ec) && fs::remove(file, ec));
}

}  // namespace

const luaL_Reg* LuaHost::Impl::Api() {
#define MDMP_API(name) {#name, name}
    static const luaL_Reg functions[] = {
        // events and commands
        MDMP_API(addEventHandler), MDMP_API(removeEventHandler), MDMP_API(addEvent), MDMP_API(triggerEvent),
        MDMP_API(cancelEvent), MDMP_API(wasEventCancelled), MDMP_API(getCancelReason), MDMP_API(addCommandHandler),
        MDMP_API(removeCommandHandler),
        // timers and output
        MDMP_API(setTimer), MDMP_API(killTimer), MDMP_API(outputServerLog), MDMP_API(print),
        // the way in, the client's rules and commands
        MDMP_API(spawnPlayer), MDMP_API(isPlayerSpawned), MDMP_API(getServerMap), MDMP_API(setPlayerFeature),
        MDMP_API(getPlayerFeatures), MDMP_API(executeCommand),
        // players and the interface
        MDMP_API(getPlayers), MDMP_API(isElement), MDMP_API(getPlayerName), MDMP_API(getPlayerID),
        MDMP_API(getPlayerPosition), MDMP_API(getPlayerRotation), MDMP_API(isPlayerReady), MDMP_API(kickPlayer), MDMP_API(showUI), MDMP_API(hideUI),
        MDMP_API(setUIData), MDMP_API(bindKey), MDMP_API(unbindKey), MDMP_API(setPlayerMovementLimits),
        MDMP_API(getPlayerMovementLimits), MDMP_API(setPlayerStat), MDMP_API(getPlayerStat), MDMP_API(killPlayer),
        MDMP_API(isPlayerDead),
        // resources
        MDMP_API(getResourceName), MDMP_API(call), MDMP_API(get), MDMP_API(set),
        // data
        MDMP_API(toJSON), MDMP_API(fromJSON), MDMP_API(fileExists), MDMP_API(fileRead), MDMP_API(fileWrite), MDMP_API(fileDelete),
        {nullptr, nullptr}};
#undef MDMP_API
    return functions;
}

}  // namespace mdmp
