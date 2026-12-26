// The functions scripts call. Every one uses the state `L` it was called on: that may be a coroutine.
#include <algorithm>
#include <cmath>
#include <cstdio>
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
// getPlayerVelocity(player) -> vx, vy, vz in cm/s, as the server last accepted the movement; false while it is nowhere
int getPlayerVelocity(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || !p->hasPos) return Bool(L, false);
    lua_pushnumber(L, p->state.vx);
    lua_pushnumber(L, p->state.vy);
    lua_pushnumber(L, p->state.vz);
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

// ---- the world (server/core/world.h): places, zones, dimensions and the time of day ----

float CheckCoordinate(lua_State* L, int index) {
    const double value = luaL_checknumber(L, index);
    luaL_argcheck(L, std::isfinite(value) && std::fabs(value) <= 1.0e8, index, "a coordinate");
    return static_cast<float>(value);
}

// Only these names may be in the table of settings at `index` (a typo must not pass unnoticed).
void OnlyNames(lua_State* L, int index, std::initializer_list<const char*> names) {
    if (lua_isnoneornil(L, index)) return;
    luaL_checktype(L, index, LUA_TTABLE);
    index = lua_absindex(L, index);
    for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
        const char* name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
        if (std::none_of(names.begin(), names.end(), [name](const char* one) { return std::strcmp(one, name) == 0; }))
            luaL_error(L, "there is no setting '%s' here", name);
    }
}
std::string OptionText(lua_State* L, int index, const char* name, size_t most) {
    if (lua_isnoneornil(L, index)) return {};
    const int type = lua_getfield(L, index, name);
    std::string value;
    if (type != LUA_TNIL) {
        if (type != LUA_TSTRING) luaL_error(L, "'%s' is a text", name);
        size_t length = 0;
        const char* text = lua_tolstring(L, -1, &length);
        value.assign(text, length);
        if (!core::IsMarkText(value, most))
            luaL_error(L, "'%s' is a text without control characters, at most %d bytes", name, static_cast<int>(most));
    }
    lua_pop(L, 1);
    return value;
}
uint16_t CheckDimension(lua_State* L, int index) {
    const lua_Integer value = luaL_checkinteger(L, index);
    luaL_argcheck(L, value >= 0 && value <= 0xFFFF, index, "a dimension from 0 to 65535");
    return static_cast<uint16_t>(value);
}
// the setting "dimension", or `otherwise`
int OptionDimension(lua_State* L, int index, int otherwise) {
    if (lua_isnoneornil(L, index)) return otherwise;
    if (lua_getfield(L, index, "dimension") != LUA_TNIL) otherwise = CheckDimension(L, lua_gettop(L));
    lua_pop(L, 1);
    return otherwise;
}

// ---- how the others see a player (shared/protocol.h, PlayerLook) ----

// A face and body of the game's character creator, from the table at `index`: body "male" | "female", and any of the
// numbers of kCreatorFields (shared/protocol.h); a number left out is 0, the age 18.
CreatorLook ReadCreator(lua_State* L, int index) {
    luaL_checktype(L, index, LUA_TTABLE);
    index = lua_absindex(L, index);
    CreatorLook look;
    for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
        const char* name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
        if (std::strcmp(name, "body") == 0) {
            const char* body = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
            if (std::strcmp(body, "male") != 0 && std::strcmp(body, "female") != 0)
                luaL_error(L, "'body' is \"male\" or \"female\"");
            look.female = std::strcmp(body, "female") == 0;
            continue;
        }
        size_t field = 0;
        while (field < kCreatorFieldCount && std::strcmp(name, kCreatorFields[field].name) != 0) field++;
        if (field == kCreatorFieldCount) luaL_error(L, "the creator has no '%s'", name);
        int whole = 0;
        const lua_Integer number = lua_type(L, -1) == LUA_TNUMBER ? lua_tointegerx(L, -1, &whole) : 0;
        const int lowest = field == 0 ? kMinCreatorAge : 0, highest = kCreatorFields[field].most;
        if (!whole || number < lowest || number > highest)
            luaL_error(L, "'%s' is a whole number from %d to %d", kCreatorFields[field].name, lowest, highest);
        look.values[field] = static_cast<uint8_t>(number);
    }
    return look;
}

void PushCreator(lua_State* L, const CreatorLook& look) {
    lua_createtable(L, 0, static_cast<int>(kCreatorFieldCount) + 1);
    lua_pushstring(L, look.female ? "female" : "male");
    lua_setfield(L, -2, "body");
    for (size_t i = 0; i < kCreatorFieldCount; i++) {
        lua_pushinteger(L, look.values[i]);
        lua_setfield(L, -2, kCreatorFields[i].name);
    }
}

// setPlayerCreator(player, creator | false [, camera]) -> true, or false when the player left. The game's character
// creator's preview on the player's screen with these choices (as setPlayerAppearance's creator, with "body"), looking
// at "body" (the usual), "head", "hair", "eyes", "nose", "mouth" or "ears"; false takes it away. The preview is only a
// picture: the player's windows offer the choices, and what the character looks like stays the server's.
int setPlayerCreator(lua_State* L) {
    CheckPlayer(L, 1);
    const bool off = lua_isboolean(L, 2) && !lua_toboolean(L, 2);
    CreatorLook look;
    if (!off) look = ReadCreator(L, 2);
    uint8_t camera = 0;
    if (!lua_isnoneornil(L, 3)) {
        const std::string name = Text(L, 3);
        while (camera < kCreatorCameraCount && name != kCreatorCameras[camera]) camera++;
        luaL_argcheck(L, camera < kCreatorCameraCount, 3, "a camera of the creator");
    }
    const std::string owner = Current(L)->name;
    const Player* p = CheckPlayer(L, 1);  // reading the table may have run code
    return Bool(L, p && Self(L)->server.SetCreator(p->serial, owner, off ? nullptr : &look, camera));
}

// setPlayerAppearance(player, { body = "male" | "female", head =, torso =, legs =, feet =, hat =, neck =, hair =,
// creator = }) or (player, false) -> true, or false when the player left. A part is a number of the game's villager
// modules (0 to 63); without it, or false: nothing there. creator: a face of the game's character creator (a table of
// kCreatorFields), in place of the parts head and hair. Others see the player so from now on.
int setPlayerAppearance(lua_State* L) {
    CheckPlayer(L, 1);
    PlayerLook said;
    if (!(lua_isboolean(L, 2) && !lua_toboolean(L, 2))) {
        luaL_checktype(L, 2, LUA_TTABLE);
        OnlyNames(L, 2, {"body", "head", "torso", "legs", "feet", "hat", "neck", "hair", "creator"});
        said.dressed = true;
        if (lua_getfield(L, 2, "body") != LUA_TNIL) {
            const char* body = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
            if (std::strcmp(body, "male") != 0 && std::strcmp(body, "female") != 0)
                return luaL_error(L, "'body' is \"male\" or \"female\"");
            said.female = std::strcmp(body, "female") == 0;
        }
        lua_pop(L, 1);
        for (size_t i = 0; i < kLookPartCount; i++) {
            const int type = lua_getfield(L, 2, kLookParts[i]);
            if (type != LUA_TNIL && !(type == LUA_TBOOLEAN && !lua_toboolean(L, -1))) {
                int whole = 0;
                const lua_Integer number = type == LUA_TNUMBER ? lua_tointegerx(L, -1, &whole) : 0;
                if (!whole || number < 0 || number > kMaxPart)
                    return luaL_error(L, "'%s' is a number from 0 to %d, or false", kLookParts[i], static_cast<int>(kMaxPart));
                said.parts[i] = static_cast<uint8_t>(number);
            }
            lua_pop(L, 1);
        }
        if (lua_getfield(L, 2, "creator") != LUA_TNIL) {
            said.created = true;
            said.creator = ReadCreator(L, -1);
            if (said.creator.female && !said.female) return luaL_error(L, "the creator's body is another than the look's");
            said.creator.female = said.female;
        }
        lua_pop(L, 1);
    }
    const Player* p = CheckPlayer(L, 1);  // reading the table may have run code
    if (!p) return Bool(L, false);
    PlayerLook look = p->look;
    look.dressed = said.dressed;
    look.female = said.female;
    look.parts = said.parts;
    look.created = said.created;
    look.creator = said.creator;
    return Bool(L, Self(L)->server.SetLook(p->serial, look));
}

// getPlayerAppearance(player) -> a table as setPlayerAppearance takes it (without the parts that are not there), or false
int getPlayerAppearance(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || !p->look.dressed) return Bool(L, false);
    const PlayerLook look = p->look;
    lua_createtable(L, 0, static_cast<int>(kLookPartCount) + 1);
    lua_pushstring(L, look.female ? "female" : "male");
    lua_setfield(L, -2, "body");
    for (size_t i = 0; i < kLookPartCount; i++) {
        if (look.parts[i] == kNoPart) continue;
        lua_pushinteger(L, look.parts[i]);
        lua_setfield(L, -2, kLookParts[i]);
    }
    if (look.created) {
        PushCreator(L, look.creator);
        lua_setfield(L, -2, "creator");
    }
    return 1;
}

// setPlayerNametag(player, text | false [, { color = "#rrggbb", range = }]) -> true, or false when the player left. The
// words are shown over the player's head to those who see them from no further than the range (units of the game).
int setPlayerNametag(lua_State* L) {
    CheckPlayer(L, 1);
    std::string text;
    if (!(lua_isboolean(L, 2) && !lua_toboolean(L, 2))) {
        text = Text(L, 2);
        luaL_argcheck(L, text.empty() || core::IsMarkText(text, kMaxNameTag), 2,
                      "a text without control characters, at most 64 bytes");
    }
    OnlyNames(L, 3, {"color", "range"});
    const std::string color = OptionText(L, 3, "color", 7);
    uint32_t rgb = kDefaultTagColor;
    if (!color.empty()) {
        if (color.size() != 7 || color[0] != '#' || color.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
            return luaL_error(L, "'color' is written \"#rrggbb\"");
        rgb = static_cast<uint32_t>(std::stoul(color.substr(1), nullptr, 16));
    }
    float range = kDefaultTagRange;
    if (!lua_isnoneornil(L, 3) && OptionNumber(L, 3, "range", &range) && !(range >= 0 && range <= kMaxTagRange))
        return luaL_error(L, "'range' is from 0 to %d", static_cast<int>(kMaxTagRange));
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    PlayerLook look = p->look;
    look.tag = text;
    look.tagColor = text.empty() ? kDefaultTagColor : rgb;
    look.tagRange = text.empty() ? kDefaultTagRange : range;
    return Bool(L, Self(L)->server.SetLook(p->serial, look));
}

// getPlayerNametag(player) -> text, "#rrggbb", range; false when there is none
int getPlayerNametag(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || p->look.tag.empty()) return Bool(L, false);
    const PlayerLook look = p->look;
    char color[8];
    std::snprintf(color, sizeof(color), "#%06x", look.tagColor);
    lua_pushlstring(L, look.tag.data(), look.tag.size());
    lua_pushstring(L, color);
    lua_pushnumber(L, look.tagRange);
    return 3;
}

// setPlayerHeldItem(player, gameItem | false) -> true, or false when the player left. gameItem: the name of a row of the
// game's table of items (as "StoneAxe"); others see its model in the player's hand. It is only a picture.
int setPlayerHeldItem(lua_State* L) {
    CheckPlayer(L, 1);
    std::string item;
    if (!(lua_isboolean(L, 2) && !lua_toboolean(L, 2))) {
        item = Text(L, 2);
        luaL_argcheck(L, item.empty() || IsGameName(item), 2, "a name of an item of the game: letters a-z, digits and _");
    }
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    PlayerLook look = p->look;
    look.held = item;
    return Bool(L, Self(L)->server.SetLook(p->serial, look));
}

int getPlayerHeldItem(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || p->look.held.empty()) return Bool(L, false);
    lua_pushlstring(L, p->look.held.data(), p->look.held.size());
    return 1;
}

// setPlayerCarry(player, gameItem | false [, count = 1]) -> true, or false when the player left. The character carries
// that many (only 1) of the item on its shoulder, a log as the game's model of it: it is drawn so, for the player and for
// everyone who sees them, and held so by a pose of the body. It is only a picture: what may be carried, and how much, is
// the script's to decide.
int setPlayerCarry(lua_State* L) {
    CheckPlayer(L, 1);
    std::string item;
    lua_Integer count = 0;
    if (!(lua_isboolean(L, 2) && !lua_toboolean(L, 2))) {
        item = Text(L, 2);
        luaL_argcheck(L, IsGameName(item), 2, "a name of an item of the game: letters a-z, digits and _");
        count = luaL_optinteger(L, 3, 1);
        luaL_argcheck(L, count >= 1 && count <= kMaxCarried, 3, "1: no more than one is carried on a shoulder");
    }
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    PlayerLook look = p->look;
    look.carried = item;
    look.carriedCount = static_cast<uint8_t>(count);
    return Bool(L, Self(L)->server.SetLook(p->serial, look));
}

// getPlayerCarry(player) -> item, count; false when nothing is carried
int getPlayerCarry(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || p->look.carried.empty()) return Bool(L, false);
    lua_pushlstring(L, p->look.carried.data(), p->look.carried.size());
    lua_pushinteger(L, p->look.carriedCount);
    return 2;
}

// setPlayerActivity(player, key | false) -> true, or false when the player left. Everyone who sees the character sees it
// doing that: one of the game's own animations, by a key of the platform's list (docs/lua-reference.md: "craft", "sit",
// "emote_hello", ...). A looping one goes on until it is changed or taken away; one that plays once plays when it is set
// (set it to false and back to play it again). It is only a picture: the character still stands where it is moved.
int setPlayerActivity(lua_State* L) {
    CheckPlayer(L, 1);
    std::string key;
    if (!(lua_isboolean(L, 2) && !lua_toboolean(L, 2))) {
        key = Text(L, 2);
        luaL_argcheck(L, FindActivity(key) != nullptr, 2, "an activity of the platform's list");
    }
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    PlayerLook look = p->look;
    look.activity = key;
    return Bool(L, Self(L)->server.SetLook(p->serial, look));
}

// getPlayerActivity(player) -> key; false when it does nothing (walks or stands)
int getPlayerActivity(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || p->look.activity.empty()) return Bool(L, false);
    lua_pushlstring(L, p->look.activity.data(), p->look.activity.size());
    return 1;
}

// setPlayerClothing(player, { file, ... } | false) -> true, or false when the player left. The character wears these
// models over its body, drawn in this order: .glb files among this resource's <file>s, made in Blender on the template
// of the character's skeleton (tools/skeleton_template.py), up to 4. The player and everyone who sees them see it. It is
// only a picture; when the resource stops, its models come off.
int setPlayerClothing(lua_State* L) {
    CheckPlayer(L, 1);
    std::vector<std::string> worn;
    if (!(lua_isboolean(L, 2) && !lua_toboolean(L, 2))) {
        luaL_checktype(L, 2, LUA_TTABLE);
        const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, 2));
        if (count > static_cast<lua_Integer>(kMaxWorn)) return luaL_error(L, "setPlayerClothing: at most %d models", static_cast<int>(kMaxWorn));
        const std::string owner = Current(L)->name;
        for (lua_Integer i = 1; i <= count; i++) {
            lua_rawgeti(L, 2, i);
            const char* file = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : nullptr;
            if (!file) return luaL_error(L, "setPlayerClothing: model %d is not a file name", static_cast<int>(i));
            const std::string path = owner + "/" + file;
            if (!IsWornPath(path) || !Self(L)->server.HasAsset(path))
                return luaL_error(L, "setPlayerClothing: '%s' is not a .glb <file> of this resource", file);
            worn.push_back(path);
            lua_pop(L, 1);
        }
    }
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    PlayerLook look = p->look;
    look.worn = std::move(worn);
    return Bool(L, Self(L)->server.SetLook(p->serial, look));
}

// getPlayerClothing(player) -> { "resource/file.glb", ... } (empty when it wears nothing), or false when the player left
int getPlayerClothing(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    const std::vector<std::string> worn = p->look.worn;
    lua_createtable(L, static_cast<int>(worn.size()), 0);
    for (size_t i = 0; i < worn.size(); i++) {
        lua_pushlstring(L, worn[i].data(), worn[i].size());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

// setPlayerOutfit(player, { gameItem, ... } | false) -> true, or false when the player left. The character is dressed in
// the game's own clothes, as the game dresses its own character: rows of the game's table of items (as "Shirt_A"), each
// on the place of the body the game wears it on, up to 6, and bare where none is ({}: bare all over). false: the
// clothes of setPlayerAppearance again. The player and everyone who sees them see it. It is only a picture.
int setPlayerOutfit(lua_State* L) {
    CheckPlayer(L, 1);
    bool outfitted = false;
    std::vector<std::string> outfit;
    if (!(lua_isboolean(L, 2) && !lua_toboolean(L, 2))) {
        luaL_checktype(L, 2, LUA_TTABLE);
        outfitted = true;
        const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, 2));
        if (count > static_cast<lua_Integer>(kMaxOutfit))
            return luaL_error(L, "setPlayerOutfit: at most %d pieces", static_cast<int>(kMaxOutfit));
        for (lua_Integer i = 1; i <= count; i++) {
            lua_rawgeti(L, 2, i);
            const char* row = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : nullptr;
            if (!row || !IsGameName(row))
                return luaL_error(L, "setPlayerOutfit: piece %d is not a name of an item of the game (letters a-z, digits and _)",
                                  static_cast<int>(i));
            for (const std::string& other : outfit)
                if (other == row) return luaL_error(L, "setPlayerOutfit: '%s' is there twice", row);
            outfit.push_back(row);
            lua_pop(L, 1);
        }
    }
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    PlayerLook look = p->look;
    look.outfitted = outfitted;
    look.outfit = std::move(outfit);
    return Bool(L, Self(L)->server.SetLook(p->serial, look));
}

// getPlayerOutfit(player) -> { gameItem, ... } (empty: bare), or false when the player left or is not dressed so
int getPlayerOutfit(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || !p->look.outfitted) return Bool(L, false);
    const std::vector<std::string> outfit = p->look.outfit;
    lua_createtable(L, static_cast<int>(outfit.size()), 0);
    for (size_t i = 0; i < outfit.size(); i++) {
        lua_pushlstring(L, outfit[i].data(), outfit[i].size());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

// ---- figures the server moves (NPCs) ----

// createNpc(name, x, y, z [, yaw = 0 [, dimension = 0]]) -> npc, or false and why. A figure that stands in the world and that
// the players see as a player, with that name (an account's name, or another figure's, is taken). Use it like a player in
// setPlayerAppearance, setPlayerNametag, setPlayerHeldItem, setPlayerCarry, setPlayerClothing, setPlayerOutfit,
// getPlayerPosition and getPlayerName; it is not in
// getPlayers() and hears nothing. It goes when this resource stops. At most 200.
int createNpc(lua_State* L) {
    const std::string name = Text(L, 1);
    MoveState at;
    at.x = static_cast<float>(luaL_checknumber(L, 2));
    at.y = static_cast<float>(luaL_checknumber(L, 3));
    at.z = static_cast<float>(luaL_checknumber(L, 4));
    at.yaw = static_cast<float>(luaL_optnumber(L, 5, 0));
    const uint16_t dimension = lua_isnoneornil(L, 6) ? 0 : CheckDimension(L, 6);
    Impl* self = Self(L);
    const PlayerId id = self->server.CreateNpc(Current(L)->name, name, at, dimension);
    if (!id) return Failed(L, "a name that is free (1 to 24 characters), a place that is a number, and no more than 200 figures");
    self->PushPlayer(L, id);
    return 1;
}

// destroyNpc(npc) -> true, or false when it is not a figure (any more)
int destroyNpc(lua_State* L) {
    const PlayerId id = CheckSerial(L, 1);
    return Bool(L, Self(L)->server.RemoveNpc(id));
}

// isNpc(element) -> boolean
int isNpc(lua_State* L) {
    const void* p = luaL_testudata(L, 1, scripting::kPlayerMeta);
    return Bool(L, p && Self(L)->server.IsNpc(*static_cast<const PlayerId*>(p)));
}

// getNpcs() -> { npc, ... } of every resource
int getNpcs(lua_State* L) {
    Impl* self = Self(L);
    const auto ids = self->server.Npcs();
    lua_createtable(L, static_cast<int>(ids.size()), 0);
    int i = 1;
    for (PlayerId id : ids) {
        self->PushPlayer(L, id);
        lua_rawseti(L, -2, i++);
    }
    return 1;
}

// walkNpc(npc, x, y, z [, speed = 140]) -> true, or false when it is not a figure. It walks in a straight line (units of
// the game a second: 140 walks, 400 runs; at most 1000) and stands where it ends: onNpcArrive tells the resource that made it.
// The server knows no ground: the height is the one given, so cut a long way into short ones (the points a walking player
// went through do for it).
int walkNpc(lua_State* L) {
    const PlayerId id = CheckSerial(L, 1);
    const float x = static_cast<float>(luaL_checknumber(L, 2)), y = static_cast<float>(luaL_checknumber(L, 3)),
                z = static_cast<float>(luaL_checknumber(L, 4)), speed = static_cast<float>(luaL_optnumber(L, 5, 140));
    luaL_argcheck(L, speed > 0 && speed <= 1000, 5, "a speed from 0 (not including) to 1000");
    return Bool(L, Self(L)->server.WalkNpc(id, x, y, z, speed));
}

// getGroundZ(x, y) -> the height of the ground there, or false: the server has no ground of this map (the grid file
// <data>/terrain/<map>.bin, see docs/lua.md), or the place is off the map. A character stands 110 above it.
int getGroundZ(lua_State* L) {
    float z;
    const float x = static_cast<float>(luaL_checknumber(L, 1)), y = static_cast<float>(luaL_checknumber(L, 2));
    if (!Self(L)->server.Ground().Ground(x, y, &z)) return Bool(L, false);
    lua_pushnumber(L, z);
    return 1;
}

// one stroke from the table at `index` = { op = "raise" | "flatten", x, y, radius, amount }; false: not a stroke
bool ReadStroke(lua_State* L, int index, TerrainEdit* out) {
    if (!lua_istable(L, index)) return false;
    index = lua_absindex(L, index);
    lua_getfield(L, index, "op");
    const std::string op = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    const char* const ops[] = {"raise", "flatten", "paint", "cover"};  // as kBrushRaise ... kBrushCover
    bool known = false;
    for (uint8_t i = 0; i < kBrushes; i++)
        if (op == ops[i]) out->op = i, known = true;
    const auto number = [&](const char* name, float* value) {
        lua_getfield(L, index, name);
        const bool fine = lua_type(L, -1) == LUA_TNUMBER;
        if (fine) *value = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        return fine;
    };
    if (!known) return false;
    if (out->op >= kBrushPaint) {  // painting says its ground by name; covering needs no place
        lua_getfield(L, index, "ground");
        const std::string ground = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
        lua_pop(L, 1);
        bool found = false;
        for (uint8_t i = 0; i < kGroundCount; i++)
            if (ground == kGrounds[i].name) out->amount = i, found = true;
        if (!found) return false;
        if (out->op == kBrushCover) {
            out->x = out->y = 0, out->radius = kMinBrush;
            return true;
        }
        return number("x", &out->x) && number("y", &out->y) && number("radius", &out->radius);
    }
    return number("x", &out->x) && number("y", &out->y) && number("radius", &out->radius) && number("amount", &out->amount);
}

// editTerrain(stroke) -> true, or false and why: one brush stroke on the map's own terrain (setMapTerrain), for every
// player, with the server's ground. stroke: { op = "raise" | "flatten", x, y, radius (1..50 m), amount }: raise by
// amount cm in the middle (negative lowers), or flatten towards the height amount. { op = "paint", x, y, radius,
// ground } gives the circle one of the game's grounds (kGrounds' names); { op = "cover", ground } the whole terrain.
int editTerrain(lua_State* L) {
    TerrainEdit edit;
    if (!ReadStroke(L, 1, &edit)) return Failed(L, "not a stroke");
    std::string why;
    if (!Self(L)->server.EditTerrain({edit}, false, &why)) return Failed(L, why);
    return Bool(L, true);
}

// setTerrainEdits(strokes) -> true, or false and why: these strokes (editTerrain's, in order) instead of all before;
// {} leaves the terrain as its pieces are.
int setTerrainEdits(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const lua_Integer count = luaL_len(L, 1);
    if (count < 0 || count > static_cast<lua_Integer>(kMaxTerrainEdits)) return Failed(L, "too many strokes");
    std::vector<TerrainEdit> edits(static_cast<size_t>(count));
    for (lua_Integer i = 1; i <= count; i++) {
        lua_geti(L, 1, i);
        const bool fine = ReadStroke(L, -1, &edits[static_cast<size_t>(i - 1)]);
        lua_pop(L, 1);
        if (!fine) return Failed(L, "stroke " + std::to_string(i) + " is not one");
    }
    std::string why;
    if (!Self(L)->server.EditTerrain(edits, true, &why)) return Failed(L, why);
    return Bool(L, true);
}

// setMapTerrain(resource, pieces [, hideGame]) -> true, or false and why: the map's own terrain, made by the map editor
// (docs/mapy.md). `pieces`: { { file = "terrain/c_0_0.glb", solid = true }, ... }, client files of the resource
// `resource` (.glb, at most 2048), shown in every player's world where they are, with collision when solid (water is
// not). hideGame: the game's own world goes out of sight and out of reach (a new map; without it the terrain stands with
// the valley, as land added to it). A resource of client files only (no scripts) is started when it is not running.
// The server's ground becomes data/terrain/<resource>.bin (getGroundZ, isWalkable, findPath); without that file the
// server knows no ground while the terrain is on. The players are told before their next way into the world; one who is
// in the world gets the terrain at once. setMapTerrain(false) -> true: the game's own world again, from the next time a
// player's world is loaded (its ground cannot come back in a world that hid it), and the ground of the game's map.
// The terrain goes when the resource that set it stops, or the one with its files.
int setMapTerrain(lua_State* L) {
    Impl* self = Self(L);
    if (lua_isboolean(L, 1) && !lua_toboolean(L, 1)) {
        self->server.ClearMapTerrain();
        return Bool(L, true);
    }
    const std::string name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    const bool hide = lua_toboolean(L, 3) != 0;
    if (!scripting::IsResourceName(name)) return Failed(L, "a bad resource name");
    Server::MapTerrain terrain;
    terrain.owner = scripting::CurrentResource(L)->name;
    terrain.files = name;
    terrain.hideGame = hide;
    const lua_Integer count = luaL_len(L, 2);
    if (count < 1 || count > static_cast<lua_Integer>(kMaxTerrainPieces))
        return Failed(L, "from 1 to " + std::to_string(kMaxTerrainPieces) + " pieces");
    for (lua_Integer i = 1; i <= count; i++) {
        lua_geti(L, 2, i);
        if (!lua_istable(L, -1)) return Failed(L, "piece " + std::to_string(i) + " is not a table");
        lua_getfield(L, -1, "file");
        const char* file = lua_tostring(L, -1);
        const std::string path = file ? name + "/" + file : std::string();
        lua_pop(L, 1);
        lua_getfield(L, -1, "solid");
        const bool solid = lua_toboolean(L, -1) != 0;
        lua_pop(L, 2);
        if (!IsWornPath(path)) return Failed(L, "piece " + std::to_string(i) + " has no file (.glb)");
        terrain.pieces.emplace_back(path, solid);
    }
    Resource* files = self->Find(name);
    if (!files) {  // made after the server started (the editor's export)
        self->Scan();
        files = self->Find(name);
    }
    if (!files) return Failed(L, "there is no resource '" + name + "'");
    if (!files->running) {
        std::string error;
        if (!self->ParseMeta(*files, &error)) return Failed(L, "the resource '" + name + "': " + error);
        if (!files->scripts.empty() || !files->includes.empty() || files->gamemode)
            return Failed(L, "the resource '" + name + "' is not running, and only one of client files alone is started here");
        std::set<std::string> chain;
        if (!self->Start(name, chain)) return Failed(L, "the resource '" + name + "' cannot be started");
    }
    core::Terrain ground;
    std::string why;
    const fs::path grid = fs::path(self->options.dataDirectory) / "terrain" / (name + ".bin");
    if (std::error_code ec; fs::exists(grid, ec) && !ground.Load(grid.string(), &why))
        self->Out("[lua] the ground of the terrain " + grid.string() + " cannot be read: " + why);
    if (!self->server.SetMapTerrain(std::move(terrain), std::move(ground), &why)) return Failed(L, why);
    return Bool(L, true);
}

// isWalkable(x, y) -> whether a person can stand there (ground, not steep, nothing built or grown on it); false also when
// the server has no ground of this map
int isWalkable(lua_State* L) {
    return Bool(L, Self(L)->server.Ground().Walkable(static_cast<float>(luaL_checknumber(L, 1)),
                                                     static_cast<float>(luaL_checknumber(L, 2))));
}

// findPath(x1, y1, x2, y2) -> { {x, y, z}, ... } the places to walk through (the goal last; z is the ground's height), or
// false and why: no ground of this map, a place off the map or without walkable ground near it, no way, or one too long.
// A place that is not walkable is moved to the nearest one that is (within 6 cells of 2.5 m). Roads are preferred.
int findPath(lua_State* L) {
    std::string why;
    const auto path = Self(L)->server.Ground().Path(
        static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)),
        static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)), &why);
    if (path.empty() && !why.empty()) return Failed(L, why.c_str());
    lua_createtable(L, static_cast<int>(path.size()), 0);
    int i = 1;
    for (const auto& p : path) {
        lua_createtable(L, 0, 3);
        lua_pushnumber(L, p.x);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, p.y);
        lua_setfield(L, -2, "y");
        lua_pushnumber(L, p.z);
        lua_setfield(L, -2, "z");
        lua_rawseti(L, -2, i++);
    }
    return 1;
}

// walkNpcTo(npc, x, y [, speed = 140]) -> true, or false and why. The figure finds its own way over the ground of the map
// (findPath) and walks it, standing on the ground all along; onNpcArrive comes when it is there. Needs the ground of the map.
int walkNpcTo(lua_State* L) {
    const PlayerId id = CheckSerial(L, 1);
    const float x = static_cast<float>(luaL_checknumber(L, 2)), y = static_cast<float>(luaL_checknumber(L, 3)),
                speed = static_cast<float>(luaL_optnumber(L, 4, 140));
    luaL_argcheck(L, speed > 0 && speed <= 1000, 4, "a speed from 0 (not including) to 1000");
    Impl* self = Self(L);
    const Player* p = self->server.Get(id);
    if (!p || !self->server.IsNpc(id)) return Bool(L, false);
    std::string why;
    const auto path = self->server.Ground().Path(p->state.x, p->state.y, x, y, &why);
    if (path.empty()) {
        if (why.empty()) {  // already there
            return Bool(L, self->server.WalkNpc(id, x, y, p->state.z, speed));
        }
        return Failed(L, why.c_str());
    }
    std::vector<std::array<float, 3>> points;
    for (const auto& q : path) points.push_back({q.x, q.y, q.z});
    return Bool(L, self->server.WalkNpcPath(id, points, speed));
}

// setNpcPosition(npc, x, y, z [, yaw]) -> true, or false when it is not a figure. At once, standing; keeps the way it faced
// without a yaw.
int setNpcPosition(lua_State* L) {
    const PlayerId id = CheckSerial(L, 1);
    const Player* p = Self(L)->server.Get(id);
    const float x = static_cast<float>(luaL_checknumber(L, 2)), y = static_cast<float>(luaL_checknumber(L, 3)),
                z = static_cast<float>(luaL_checknumber(L, 4));
    const float yaw = static_cast<float>(luaL_optnumber(L, 5, p ? p->state.yaw : 0));
    return Bool(L, Self(L)->server.PlaceNpc(id, x, y, z, yaw));
}

// stopNpc(npc) -> true, or false when it is not a figure. It stands where it is.
int stopNpc(lua_State* L) {
    const PlayerId id = CheckSerial(L, 1);
    return Bool(L, Self(L)->server.StopNpc(id));
}

// setNpcCreature(npc, key | false [, dead = false]) -> true, or false when it is not a figure (any more). Everyone sees
// the figure as one of the game's animals (a key of the platform's list: "doe", "buck", "boar", "hare", "wolf"), walking,
// trotting or running as fast as it moves; dead, it lies on its side. Swings of weapons (onPlayerSwing) reach it, as big
// as the animal is, while it lives. false: a figure as before. Only a picture: what it does is the script's.
int setNpcCreature(lua_State* L) {
    const PlayerId id = CheckSerial(L, 1);
    std::string key;
    if (!(lua_isboolean(L, 2) && !lua_toboolean(L, 2))) {
        key = Text(L, 2);
        luaL_argcheck(L, FindCreature(key) != nullptr, 2, "an animal of the platform's list");
    }
    const bool dead = !key.empty() && lua_toboolean(L, 3);
    Impl* self = Self(L);
    if (!self->server.IsNpc(id)) return Bool(L, false);
    const Player* p = self->server.Get(id);
    if (!p) return Bool(L, false);
    PlayerLook look = p->look;
    look.creature = key;
    look.dead = dead;
    if (!key.empty()) {  // an animal has none of a character's things
        look.held.clear();
        look.carried.clear();
        look.carriedCount = 0;
        look.activity.clear();
        look.worn.clear();
    }
    return Bool(L, self->server.SetLook(id, look));
}

// mountPlayer(player, npc) -> true, or false and why. The player sits on that figure, an animal that can be ridden (a
// creature key whose entry has rider animations: "horse"), and everyone sees it so. The animal goes where its rider goes,
// at the rider's pace; the rider moves as before, a gamemode that lets a horse go faster than a man sets the movement
// limits (setPlayerMovementLimits). A rider is taken off by dismountPlayer, by death, by entering the world again, by
// leaving, and when the animal goes. Only the platform's picture: who may ride what is the script's.
int mountPlayer(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    const PlayerId animal = CheckSerial(L, 2);
    if (!p) return Bool(L, false);
    Impl* self = Self(L);
    if (!self->server.IsNpc(animal)) return Failed(L, "a figure");
    if (self->server.MountOf(p->serial) == animal) return Bool(L, true);
    if (!self->server.MountPlayer(p->serial, animal))
        return Failed(L, "an animal of the platform's list that can be ridden, alive, with no rider, and a player who is no animal");
    return Bool(L, true);
}

// dismountPlayer(player) -> true, or false when it sat on none
int dismountPlayer(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.DismountPlayer(p->serial));
}

// getPlayerMount(player) -> npc, or false when it sits on none
int getPlayerMount(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    const PlayerId animal = p ? Self(L)->server.MountOf(p->serial) : 0;
    if (!animal) return Bool(L, false);
    Self(L)->PushPlayer(L, animal);
    return 1;
}

// getNpcRider(npc) -> player, or false when nobody sits on it (or it is no figure)
int getNpcRider(lua_State* L) {
    const PlayerId animal = CheckSerial(L, 1);
    const PlayerId rider = Self(L)->server.RiderOf(animal);
    if (!rider) return Bool(L, false);
    Self(L)->PushPlayer(L, rider);
    return 1;
}

// getNpcCreature(npc) -> key, dead; false when it is no animal (or no figure)
int getNpcCreature(lua_State* L) {
    const PlayerId id = CheckSerial(L, 1);
    Impl* self = Self(L);
    const Player* p = self->server.IsNpc(id) ? self->server.Get(id) : nullptr;
    if (!p || p->look.creature.empty()) return Bool(L, false);
    lua_pushlstring(L, p->look.creature.data(), p->look.creature.size());
    lua_pushboolean(L, p->look.dead);
    return 2;
}

// setPlayerFrozen(player, frozen [, swing = false]) -> true, or false when the player left. While any resource keeps
// it so, the character stands where it is: the player may look about, but not walk or jump. With swing, it works with
// the tool in its hand meanwhile (the game's own swing; what it hits is left alone). This resource's hold goes with it.
// What must not happen when a player moves all the same is for the script to check (getPlayerPosition).
int setPlayerFrozen(lua_State* L) {
    CheckPlayer(L, 1);
    luaL_checktype(L, 2, LUA_TBOOLEAN);
    const bool frozen = lua_toboolean(L, 2) != 0;
    const bool swing = !lua_isnoneornil(L, 3) && lua_toboolean(L, 3);
    const std::string owner = Current(L)->name;
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    return Bool(L, Self(L)->server.SetFrozen(p->serial, owner, frozen, swing));
}

// isPlayerFrozen(player) -> whether some resource keeps the character where it stands
int isPlayerFrozen(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.IsFrozen(p->serial));
}

// setPlayerWeapon(player, { reach = cm, angle = degrees, cooldown = ms [, targets = 1] [, windup = 0] [, strike = 0] }
// | { ranged = cm/s, draw = ms, cooldown = ms [, windup = 0] [, arrows = 1] } | false) -> true, or false when the player left. A bow
// (`ranged`: the speed of its arrow at a full draw): the left button held draws it, let go the arrow flies - a draw
// shorter than `windup` ms is not loosed, one of `draw` ms or more is a full one, the arrow is as fast as it is drawn -
// the server flies it (falling as arrows fall, along a rider's way too) and judges what it hits: the resource hears
// onPlayerSwing with the fourth argument true, the draw as `power` (0 to 1) and the arrow's speed; a hit's `distance` is
// how far it flew. A bow does not block. With `arrows` 0 it is not drawn: an attempt asks onPlayerShoot with power 0.
// The player fights as follows, for a weapon of the hand: The player fights with what is in its hand, as in Mount & Blade: the
// left button held winds a blow up in the direction the mouse went last (from the right, from the left, from above, a
// thrust), let go it swings - no sooner than `windup` ms after the wind-up began, no oftener than `cooldown` - and the
// blow lands `strike` ms later; the right button holds the weapon up to block on the side the mouse went. Everyone near
// sees the wind-up, the blow and the block. When the blow lands the server finds whom it reaches - within `reach` (to
// the edge of the one hit) in the arc `angle` in front, where the attacker saw them - and tells this resource
// (onPlayerSwing, the nearest `targets`); a block holds when its holder faces the attacker on the side the blow comes
// at. What a hit takes is the script's. It goes when this resource stops.
int setPlayerWeapon(lua_State* L) {
    CheckPlayer(L, 1);
    Weapon weapon;
    if (!(lua_isboolean(L, 2) && !lua_toboolean(L, 2))) {
        luaL_checktype(L, 2, LUA_TTABLE);
        OnlyNames(L, 2, {"reach", "angle", "cooldown", "targets", "windup", "strike", "ranged", "draw", "arrows"});
        float cooldown = 0, targets = 1, windup = 0, strike = 0, draw = 0;
        if (OptionNumber(L, 2, "ranged", &weapon.arrowSpeed)) {
            if (!(weapon.arrowSpeed > 0 && weapon.arrowSpeed <= kMaxArrowSpeed))
                return luaL_error(L, "setPlayerWeapon: 'ranged' is more than 0 and up to %d", static_cast<int>(kMaxArrowSpeed));
            if (!OptionNumber(L, 2, "draw", &draw) || !(draw >= 100 && draw <= 10000))
                return luaL_error(L, "setPlayerWeapon: 'draw' is from 100 to 10000");
            if (!OptionNumber(L, 2, "cooldown", &cooldown) || !(cooldown >= kMinSwingMs && cooldown <= kMaxSwingMs))
                return luaL_error(L, "setPlayerWeapon: 'cooldown' is from %d to %d", kMinSwingMs, kMaxSwingMs);
            OptionNumber(L, 2, "windup", &windup);
            if (!(windup >= 0 && windup <= draw)) return luaL_error(L, "setPlayerWeapon: 'windup' is from 0 to 'draw'");
            weapon.reach = 1, weapon.angle = 1, weapon.targets = 1;  // armed, as far as the rest of the server cares
            weapon.cooldownMs = static_cast<uint32_t>(cooldown);
            weapon.windupMs = static_cast<uint32_t>(windup);
            weapon.drawMs = static_cast<uint32_t>(draw);
            float arrows = 1;
            OptionNumber(L, 2, "arrows", &arrows);
            weapon.empty = !(arrows >= 1);
        } else {
        if (!OptionNumber(L, 2, "reach", &weapon.reach) || !(weapon.reach > 0 && weapon.reach <= kMaxWeaponReach))
            return luaL_error(L, "setPlayerWeapon: 'reach' is more than 0 and up to %d", static_cast<int>(kMaxWeaponReach));
        if (!OptionNumber(L, 2, "angle", &weapon.angle) || !(weapon.angle >= 1 && weapon.angle <= 360))
            return luaL_error(L, "setPlayerWeapon: 'angle' is from 1 to 360");
        if (!OptionNumber(L, 2, "cooldown", &cooldown) || !(cooldown >= kMinSwingMs && cooldown <= kMaxSwingMs))
            return luaL_error(L, "setPlayerWeapon: 'cooldown' is from %d to %d", kMinSwingMs, kMaxSwingMs);
        OptionNumber(L, 2, "targets", &targets);
        if (!(targets >= 1 && targets <= kMaxSwingTargets))
            return luaL_error(L, "setPlayerWeapon: 'targets' is from 1 to %d", kMaxSwingTargets);
        OptionNumber(L, 2, "windup", &windup);
        if (!(windup >= 0 && windup <= kMaxWindupMs))
            return luaL_error(L, "setPlayerWeapon: 'windup' is from 0 to %d", kMaxWindupMs);
        OptionNumber(L, 2, "strike", &strike);
        if (!(strike >= 0 && strike <= kMaxStrikeMs))
            return luaL_error(L, "setPlayerWeapon: 'strike' is from 0 to %d", kMaxStrikeMs);
        weapon.cooldownMs = static_cast<uint32_t>(cooldown);
        weapon.targets = static_cast<uint8_t>(targets);
        weapon.windupMs = static_cast<uint32_t>(windup);
        weapon.strikeMs = static_cast<uint32_t>(strike);
        }
    }
    const std::string owner = Current(L)->name;
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    return Bool(L, Self(L)->server.SetWeapon(p->serial, owner, weapon));
}

// getPlayerWeapon(player) -> { reach, angle, cooldown, targets, windup, strike [, ranged, draw] }, or false: unarmed (or the player left)
int getPlayerWeapon(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || p->weapon.reach <= 0) return Bool(L, false);
    lua_createtable(L, 0, 6);
    lua_pushinteger(L, p->weapon.windupMs);
    lua_setfield(L, -2, "windup");
    lua_pushinteger(L, p->weapon.strikeMs);
    lua_setfield(L, -2, "strike");
    lua_pushnumber(L, p->weapon.reach);
    lua_setfield(L, -2, "reach");
    lua_pushnumber(L, p->weapon.angle);
    lua_setfield(L, -2, "angle");
    lua_pushinteger(L, p->weapon.cooldownMs);
    lua_setfield(L, -2, "cooldown");
    lua_pushinteger(L, p->weapon.targets);
    lua_setfield(L, -2, "targets");
    if (p->weapon.Ranged()) {
        lua_pushnumber(L, p->weapon.arrowSpeed);
        lua_setfield(L, -2, "ranged");
        lua_pushinteger(L, p->weapon.drawMs);
        lua_setfield(L, -2, "draw");
    }
    return 1;
}

// isPlayerGuarding(player) -> whether the player holds its weapon up to block now, and the side it holds as it sees it:
// "right", "left", "overhead" (above) or "thrust" (below)
int isPlayerGuarding(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || !p->guard) return Bool(L, false);
    lua_pushboolean(L, 1);
    lua_pushstring(L, kBlowNames[static_cast<uint8_t>(p->guardSide)]);
    return 2;
}

// stopPlayerSwing(player) -> true, or false when the player was not winding a blow up nor swinging one (or left). The
// wind-up, or a blow let go that has not landed yet, ends without a hit - a blow taken broke it, say - and everyone near
// sees it stop.
int stopPlayerSwing(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.StopSwing(p->serial));
}

// showPlayerHurt(player [, blocked = false [, amount = 0]]) -> true, or false when the player left. The player's own
// character shows it was hit: the game's flinch, or (blocked) the blow taken on its weapon. Only a picture.
int showPlayerHurt(lua_State* L) {
    CheckPlayer(L, 1);
    const bool blocked = !lua_isnoneornil(L, 2) && lua_toboolean(L, 2);
    const lua_Number amount = luaL_optnumber(L, 3, 0);
    luaL_argcheck(L, amount >= 0 && amount <= 1.0e6, 3, "from 0 to 1000000");
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    return Bool(L, Self(L)->server.ShowHurt(p->serial, blocked, static_cast<float>(amount)));
}

// createWorldObject(x, y, z [, { label =, prompt =, useRange =, showRange =, dimension =, fallback = }]) -> id, or
// false when there are too many. Players near it see it marked; with a prompt they can use it (onPlayerInteract, here).
// fallback: only when no other place is in reach. It goes when this resource stops.
int createWorldObject(lua_State* L) {
    core::WorldObject object;
    object.x = CheckCoordinate(L, 1);
    object.y = CheckCoordinate(L, 2);
    object.z = CheckCoordinate(L, 3);
    OnlyNames(L, 4, {"label", "prompt", "useRange", "showRange", "dimension", "fallback"});
    object.label = OptionText(L, 4, "label", kMaxMarkLabel);
    object.prompt = OptionText(L, 4, "prompt", kMaxMarkPrompt);
    if (!lua_isnoneornil(L, 4)) {
        if (OptionNumber(L, 4, "useRange", &object.useRange) && !(object.useRange >= 0 && object.useRange <= kMaxUseRange))
            return luaL_error(L, "'useRange' is from 0 to %d", static_cast<int>(kMaxUseRange));
        if (OptionNumber(L, 4, "showRange", &object.showRange) &&
            !(object.showRange >= 0 && object.showRange <= core::kMaxShowRange))
            return luaL_error(L, "'showRange' is from 0 to %d", static_cast<int>(core::kMaxShowRange));
        const int type = lua_getfield(L, 4, "fallback");
        if (type != LUA_TNIL && type != LUA_TBOOLEAN) return luaL_error(L, "'fallback' is true or false");
        object.fallback = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    }
    object.dimension = static_cast<uint16_t>(OptionDimension(L, 4, 0));
    object.owner = Current(L)->name;
    const uint32_t id = Self(L)->server.CreateObject(object);
    if (!id) return Bool(L, false);
    lua_pushinteger(L, id);
    return 1;
}
uint32_t CheckWorldId(lua_State* L, int index) {
    const lua_Integer value = luaL_checkinteger(L, index);
    return value > 0 && value <= 0xFFFFFFFFll ? static_cast<uint32_t>(value) : 0;
}
// only this resource's: false for any other, and for one that is gone
int destroyWorldObject(lua_State* L) {
    const uint32_t id = CheckWorldId(L, 1);
    return Bool(L, Self(L)->server.DestroyObject(Current(L)->name, id));
}

// setResourceKinds({ [layer] = { prompt = , reach = } }): the layers of the game's trees, plants and stones the players
// may use (prompt: what theirs says; reach: from how far, cm, 300 by default), in place of this resource's before. They
// are asked for with onPlayerUseResource, here. False: too many all together. They go when this resource stops.
int setResourceKinds(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    std::vector<ResourceKind> kinds;
    lua_pushnil(L);
    while (lua_next(L, 1)) {
        if (lua_type(L, -2) != LUA_TSTRING || !lua_istable(L, -1))
            return luaL_argerror(L, 1, "layers (texts) with a table for each");
        ResourceKind kind;
        size_t length = 0;
        const char* name = lua_tolstring(L, -2, &length);
        kind.layer.assign(name, length);
        if (!IsResourceLayer(kind.layer)) return luaL_argerror(L, 1, "a layer is 1 to 64 of a-z A-Z 0-9 _");
        const int entry = lua_gettop(L);
        OnlyNames(L, entry, {"prompt", "reach"});
        kind.prompt = OptionText(L, entry, "prompt", kMaxResourcePrompt);
        if (kind.prompt.empty()) return luaL_argerror(L, 1, "every kind has a prompt");
        float reach = kind.reach;
        if (OptionNumber(L, entry, "reach", &reach) && !(reach >= 1 && reach <= kMaxResourceReach))
            return luaL_error(L, "'reach' is from 1 to %d", static_cast<int>(kMaxResourceReach));
        kind.reach = static_cast<uint16_t>(reach);
        kinds.push_back(std::move(kind));
        if (kinds.size() > kMaxResourceKinds) return luaL_argerror(L, 1, "too many layers");
        lua_pop(L, 1);
    }
    return Bool(L, Self(L)->server.SetResourceKinds(Current(L)->name, std::move(kinds)));
}
// setResourceTaken(layer, x, y [, taken = true [, fell = false]]): takes that tree, plant or stone out of every
// player's world, or puts it back (only what this resource took). With fell, a tree taken now falls before the players
// who are there, as in the game. False: not one that can be, too many out, or another resource's.
int setResourceTaken(lua_State* L) {
    ResourceRef thing;
    thing.layer = Text(L, 1);
    if (!IsResourceLayer(thing.layer)) return luaL_argerror(L, 1, "a layer is 1 to 64 of a-z A-Z 0-9 _");
    const float x = CheckCoordinate(L, 2), y = CheckCoordinate(L, 3);
    if (std::abs(x) > kMaxResourceCoordinate || std::abs(y) > kMaxResourceCoordinate) return Bool(L, false);
    thing.x = static_cast<int32_t>(std::lround(x));
    thing.y = static_cast<int32_t>(std::lround(y));
    const bool taken = lua_isnoneornil(L, 4) || lua_toboolean(L, 4);
    const bool fell = !lua_isnoneornil(L, 5) && lua_toboolean(L, 5);
    return Bool(L, Self(L)->server.SetResourceTaken(Current(L)->name, thing, taken, fell));
}

// ---- buildings ----
uint64_t CheckBuilt(lua_State* L, int index) {
    const lua_Integer built = luaL_optinteger(L, index, 0);
    luaL_argcheck(L, built >= 0, index, "what is built: bit 0 the skeleton, bit 1 + s the module in socket s (0 to 61)");
    return static_cast<uint64_t>(built);
}
// createBuilding(row, x, y, z, yaw [, built]) -> id | false: one of the game's buildings (a row of its table of
// buildings) in every player's world, with what is built of it (nothing but its foundation without `built`). It goes
// with this resource. False: too many on the server.
int createBuilding(lua_State* L) {
    Building building;
    building.row = Text(L, 1);
    luaL_argcheck(L, IsGameName(building.row), 1, "a row of the game's table of buildings");
    building.x = CheckCoordinate(L, 2);
    building.y = CheckCoordinate(L, 3);
    building.z = CheckCoordinate(L, 4);
    const double yaw = luaL_checknumber(L, 5);
    luaL_argcheck(L, std::isfinite(yaw) && std::fabs(yaw) <= 3600, 5, "a turn in degrees");
    building.yaw = static_cast<float>(yaw);
    building.built = CheckBuilt(L, 6);
    luaL_argcheck(L, IsBuildingPlace(building.x, building.y, building.z, building.yaw), 2, "a place on the map");
    const uint32_t id = Self(L)->server.CreateBuilding(Current(L)->name, building);
    if (!id) return Bool(L, false);
    lua_pushinteger(L, id);
    return 1;
}
// setBuildingBuilt(id, built): what is built of this resource's building now; false: not this resource's
int setBuildingBuilt(lua_State* L) {
    const uint32_t id = CheckWorldId(L, 1);
    luaL_checkinteger(L, 2);
    return Bool(L, Self(L)->server.SetBuildingBuilt(Current(L)->name, id, CheckBuilt(L, 2)));
}
// only this resource's
int destroyBuilding(lua_State* L) {
    const uint32_t id = CheckWorldId(L, 1);
    return Bool(L, Self(L)->server.DestroyBuilding(Current(L)->name, id));
}
// createFurniture(row, x, y, z, yaw) -> id | false: one of the game's pieces of furniture (a row of its table of
// furniture) in every player's world, as it is when built. It goes with this resource. False: too many on the server.
int createFurniture(lua_State* L) {
    Building piece;
    piece.furniture = true;
    piece.row = Text(L, 1);
    luaL_argcheck(L, IsGameName(piece.row), 1, "a row of the game's table of furniture");
    piece.x = CheckCoordinate(L, 2);
    piece.y = CheckCoordinate(L, 3);
    piece.z = CheckCoordinate(L, 4);
    const double yaw = luaL_checknumber(L, 5);
    luaL_argcheck(L, std::isfinite(yaw) && std::fabs(yaw) <= 3600, 5, "a turn in degrees");
    piece.yaw = static_cast<float>(yaw);
    luaL_argcheck(L, IsBuildingPlace(piece.x, piece.y, piece.z, piece.yaw), 2, "a place on the map");
    const uint32_t id = Self(L)->server.CreateBuilding(Current(L)->name, piece);
    if (!id) return Bool(L, false);
    lua_pushinteger(L, id);
    return 1;
}
// only this resource's
int destroyFurniture(lua_State* L) {
    const uint32_t id = CheckWorldId(L, 1);
    return Bool(L, Self(L)->server.DestroyBuilding(Current(L)->name, id, true));
}
// setPlayerPlacing(player, row | false [, { furniture = , terrainOnly = , field = }]): the player places a building of
// that row (or with `furniture` a piece of furniture of that row) with the game's own ghost, which leads it over the
// ground and says whether it may stand there. terrainOnly: furniture only on the terrain. field (the row "Field"): the
// player marks out a field with the game's ghost of one, a corner and then the opposite one.
// The answer comes once, to this resource: onPlayerPlace(row, x, y, z, yaw), for a field onPlayerPlace(row, x, y, z, 0,
// across, along) with its corner of the least x and y and its size in squares, or onPlayerPlaceCancel(row) when it is
// given up (also by dying). false: no longer.
int setPlayerPlacing(lua_State* L) {
    CheckPlayer(L, 1);
    std::string row;
    if (!lua_isboolean(L, 2) || lua_toboolean(L, 2)) {
        row = Text(L, 2);
        luaL_argcheck(L, IsGameName(row), 2, "a row of the game's table of buildings or furniture, or false");
    }
    OnlyNames(L, 3, {"furniture", "terrainOnly", "field"});
    const auto on = [L](const char* name) {
        if (lua_isnoneornil(L, 3)) return false;
        const int type = lua_getfield(L, 3, name);
        if (type != LUA_TNIL && type != LUA_TBOOLEAN) luaL_error(L, "'%s' is true or false", name);
        const bool value = lua_toboolean(L, -1);
        lua_pop(L, 1);
        return value;
    };
    uint8_t flags = 0;
    if (on("furniture")) flags |= kPlaceFurniture;
    if (on("terrainOnly")) flags |= kPlaceTerrainOnly;
    if (flags && !(flags & kPlaceFurniture)) return luaL_error(L, "terrainOnly is of furniture");
    if (on("field")) {
        if (flags) return luaL_error(L, "a field is no furniture");
        if (!row.empty() && row != kFieldRow) return luaL_error(L, "a field's row is '%s'", kFieldRow);
        flags = kPlaceField;
    }
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.SetPlacing(p->serial, Current(L)->name, row, flags));
}

// ---- fields ----
constexpr const char* kStateNames[kFieldStates] = {"uncleared", "unploughed", "fertilized",
                                                   "ploughed",  "growing",    "ready"};
int CheckState(lua_State* L, int index) {
    const std::string name = Text(L, index);
    for (int state = 0; state < kFieldStates; state++)
        if (name == kStateNames[state]) return state;
    return luaL_argerror(L, index, "uncleared, unploughed, fertilized, ploughed, growing or ready");
}
// createField(x, y, z, across, along) -> id | false: one of the game's fields in every player's world, along the
// world's axes: x, y its corner with the least x and y (taken to the nearest 50 cm), z the ground there, `across`
// squares of 2 m along x and `along` along y (2 to 16 each), all unploughed. It goes with this resource. False: too
// many on the server.
int createField(lua_State* L) {
    Field field;
    field.x = OnFieldGrid(CheckCoordinate(L, 1));
    field.y = OnFieldGrid(CheckCoordinate(L, 2));
    field.z = CheckCoordinate(L, 3);
    luaL_argcheck(L, IsBuildingPlace(field.x, field.y, field.z, 0), 1, "a place on the map");
    const lua_Integer across = luaL_checkinteger(L, 4), along = luaL_checkinteger(L, 5);
    luaL_argcheck(L, across >= kMinFieldSide && across <= kMaxFieldSide, 4, "2 to 16 squares");
    luaL_argcheck(L, along >= kMinFieldSide && along <= kMaxFieldSide, 5, "2 to 16 squares");
    field.across = static_cast<uint8_t>(across);
    field.along = static_cast<uint8_t>(along);
    field.squares.resize(static_cast<size_t>(across * along));
    const uint32_t id = Self(L)->server.CreateField(Current(L)->name, field);
    if (!id) return Bool(L, false);
    lua_pushinteger(L, id);
    return 1;
}
// setFieldSquare(id, square, state [, seed, stage]): what is in that square (from 1: i * along + j + 1, i along x and j
// along y) of this resource's field now: its state ("uncleared", "unploughed", "fertilized", "ploughed", "growing" or
// "ready"), the seed (the game's ESeeds, 0 none) and the plants' stage (EPlantStage, 0 none). False: not this
// resource's field, or it has no such square.
int setFieldSquare(lua_State* L) {
    const uint32_t id = CheckWorldId(L, 1);
    const lua_Integer square = luaL_checkinteger(L, 2);
    FieldSquare to;
    to.state = static_cast<uint8_t>(CheckState(L, 3));
    const lua_Integer seed = luaL_optinteger(L, 4, 0), stage = luaL_optinteger(L, 5, 0);
    luaL_argcheck(L, seed >= 0 && seed <= kMaxSeed, 4, "a seed of the game's: 0 to 14");
    luaL_argcheck(L, stage >= 0 && stage <= kMaxPlantStage, 5, "a plant stage of the game's: 0 to 127");
    to.seed = static_cast<uint8_t>(seed);
    to.stage = static_cast<uint8_t>(stage);
    if (square < 1 || square > kMaxFieldSide * kMaxFieldSide) return Bool(L, false);
    return Bool(L, Self(L)->server.SetFieldSquare(Current(L)->name, id, static_cast<size_t>(square - 1), to));
}
// only this resource's
int destroyField(lua_State* L) {
    const uint32_t id = CheckWorldId(L, 1);
    return Bool(L, Self(L)->server.DestroyField(Current(L)->name, id));
}
// setFieldPrompts({ [state] = prompt } | false): what the players' interaction key says on a square in each state; a
// state without a prompt cannot be asked for. Asked for on a square, this resource hears onPlayerUseField(id, square).
// One set serves all fields (the latest resource's); it goes when the resource stops.
int setFieldPrompts(lua_State* L) {
    std::array<std::string, kFieldStates> prompts;
    if (!lua_isboolean(L, 1) || lua_toboolean(L, 1)) {
        luaL_checktype(L, 1, LUA_TTABLE);
        OnlyNames(L, 1, {"uncleared", "unploughed", "fertilized", "ploughed", "growing", "ready"});
        for (int state = 0; state < kFieldStates; state++)
            prompts[state] = OptionText(L, 1, kStateNames[state], kMaxFieldPrompt);
    }
    return Bool(L, Self(L)->server.SetFieldPrompts(Current(L)->name, prompts));
}

// createZone(x, y, z, radius [, { dimension = }]) -> id; without a dimension it is in every one. Its comings and goings
// (onPlayerEnterZone, onPlayerLeaveZone) are told to this resource.
int createZone(lua_State* L) {
    core::Zone zone;
    zone.x = CheckCoordinate(L, 1);
    zone.y = CheckCoordinate(L, 2);
    zone.z = CheckCoordinate(L, 3);
    const double radius = luaL_checknumber(L, 4);
    luaL_argcheck(L, radius > 0 && radius <= core::kMaxZoneRadius, 4, "a radius above 0");
    zone.radius = static_cast<float>(radius);
    OnlyNames(L, 5, {"dimension"});
    zone.dimension = OptionDimension(L, 5, -1);
    zone.owner = Current(L)->name;
    const uint32_t id = Self(L)->server.CreateZone(zone);
    if (!id) return Bool(L, false);
    lua_pushinteger(L, id);
    return 1;
}
int destroyZone(lua_State* L) {
    const uint32_t id = CheckWorldId(L, 1);
    return Bool(L, Self(L)->server.DestroyZone(Current(L)->name, id));
}
int isPlayerInZone(lua_State* L) {
    CheckPlayer(L, 1);
    const uint32_t id = CheckWorldId(L, 2);
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.InZone(p->serial, id));
}

int setPlayerDimension(lua_State* L) {
    CheckPlayer(L, 1);
    const uint16_t dimension = CheckDimension(L, 2);
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.SetDimension(p->serial, dimension));
}
int getPlayerDimension(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    lua_pushinteger(L, p->dimension);
    return 1;
}

// setWorldTime(hour, minute [, minutesPerDay]): the time everybody's world has from now on. minutesPerDay: real minutes
// a whole day takes, 0 = time stands; left out: as it was (standing at first). The clock goes when this resource stops,
// and each game keeps its own again.
int setWorldTime(lua_State* L) {
    const lua_Integer hour = luaL_checkinteger(L, 1), minute = luaL_checkinteger(L, 2);
    luaL_argcheck(L, hour >= 0 && hour < 24, 1, "an hour from 0 to 23");
    luaL_argcheck(L, minute >= 0 && minute < 60, 2, "a minute from 0 to 59");
    Impl* self = Self(L);
    double rate = self->server.ClockOn() ? self->server.ClockRate() : 0;
    if (!lua_isnoneornil(L, 3)) {
        const double minutes = luaL_checknumber(L, 3);
        luaL_argcheck(L, minutes == 0 || (minutes >= core::Clock::kDay / (core::kDayRateLimit * 60) && minutes <= 1.0e6), 3,
                      "real minutes for a whole day: 0, or from 0.4 to 1000000");
        rate = minutes > 0 ? core::Clock::kDay / (minutes * 60) : 0;
    }
    return Bool(L, self->server.SetClock(Current(L)->name, static_cast<double>(hour * 3600 + minute * 60), rate));
}
// -> hour, minute, minutesPerDay (0 = standing); false while no script has set the time
int getWorldTime(lua_State* L) {
    const Impl* self = Self(L);
    if (!self->server.ClockOn()) return Bool(L, false);
    const auto seconds = static_cast<lua_Integer>(self->server.ClockSeconds());
    lua_pushinteger(L, seconds / 3600 % 24);
    lua_pushinteger(L, seconds / 60 % 60);
    const double rate = self->server.ClockRate();
    lua_pushnumber(L, rate > 0 ? core::Clock::kDay / rate / 60 : 0.0);
    return 3;
}

// setWorldSeason(season [, weather [, day [, year]]]): the calendar of everybody's world: "spring", "summer", "autumn"
// or "winter", the weather as one of the season's day presets in the game (0 = a clear sky), the day of the season and
// the year (from 1). setWorldSeason(false) gives the players' games theirs back. It goes with this resource.
int setWorldSeason(lua_State* L) {
    Calendar date;
    if (!lua_isboolean(L, 1) || lua_toboolean(L, 1)) {
        const std::string name = Text(L, 1);
        for (uint8_t i = 0; i < 4; i++)
            if (name == kSeasons[i]) date.season = i;
        luaL_argcheck(L, date.season != kNoSeason, 1, "spring, summer, autumn, winter or false");
        const lua_Integer weather = luaL_optinteger(L, 2, 0), day = luaL_optinteger(L, 3, 1), year = luaL_optinteger(L, 4, 1);
        luaL_argcheck(L, weather >= 0 && weather <= kMaxWeather, 2, "a weather from 0 to 15");
        luaL_argcheck(L, day >= 1 && day <= kMaxCalendarDay, 3, "a day from 1 to 1000");
        luaL_argcheck(L, year >= 1 && year <= kMaxYear, 4, "a year from 1 to 10000");
        date.weather = static_cast<uint8_t>(weather);
        date.day = static_cast<uint16_t>(day);
        date.year = static_cast<uint16_t>(year);
    }
    return Bool(L, Self(L)->server.SetCalendar(Current(L)->name, date));
}
// -> season, weather, day, year; false while no script has set the season
int getWorldSeason(lua_State* L) {
    const Calendar& date = Self(L)->server.Date();
    if (date.season == kNoSeason) return Bool(L, false);
    lua_pushstring(L, kSeasons[date.season]);
    lua_pushinteger(L, date.weather);
    lua_pushinteger(L, date.day);
    lua_pushinteger(L, date.year);
    return 4;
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
        MDMP_API(getPlayerPosition), MDMP_API(getPlayerVelocity), MDMP_API(getPlayerRotation), MDMP_API(isPlayerReady), MDMP_API(kickPlayer), MDMP_API(showUI), MDMP_API(hideUI),
        MDMP_API(setUIData), MDMP_API(bindKey), MDMP_API(unbindKey), MDMP_API(setPlayerMovementLimits),
        MDMP_API(getPlayerMovementLimits), MDMP_API(setPlayerStat), MDMP_API(getPlayerStat), MDMP_API(killPlayer),
        MDMP_API(isPlayerDead), MDMP_API(setPlayerFrozen), MDMP_API(isPlayerFrozen),
        MDMP_API(setPlayerWeapon), MDMP_API(getPlayerWeapon), MDMP_API(isPlayerGuarding), MDMP_API(stopPlayerSwing), MDMP_API(showPlayerHurt),
        // how the others see a player
        MDMP_API(setPlayerAppearance), MDMP_API(getPlayerAppearance), MDMP_API(setPlayerCreator),MDMP_API(setPlayerNametag),
        MDMP_API(getPlayerNametag), MDMP_API(setPlayerHeldItem), MDMP_API(getPlayerHeldItem),
        MDMP_API(setPlayerCarry), MDMP_API(getPlayerCarry), MDMP_API(setPlayerActivity), MDMP_API(getPlayerActivity),
        MDMP_API(setPlayerClothing), MDMP_API(getPlayerClothing),
        MDMP_API(setPlayerOutfit), MDMP_API(getPlayerOutfit),
        // figures the server moves
        MDMP_API(createNpc), MDMP_API(destroyNpc), MDMP_API(isNpc), MDMP_API(getNpcs), MDMP_API(walkNpc), MDMP_API(walkNpcTo), MDMP_API(getGroundZ), MDMP_API(setMapTerrain), MDMP_API(editTerrain), MDMP_API(setTerrainEdits), MDMP_API(isWalkable), MDMP_API(findPath),
        MDMP_API(setNpcPosition), MDMP_API(stopNpc), MDMP_API(setNpcCreature), MDMP_API(getNpcCreature),
        MDMP_API(mountPlayer), MDMP_API(dismountPlayer), MDMP_API(getPlayerMount), MDMP_API(getNpcRider),
        // the world
        MDMP_API(createWorldObject), MDMP_API(destroyWorldObject), MDMP_API(createZone), MDMP_API(destroyZone),
        MDMP_API(setResourceKinds), MDMP_API(setResourceTaken),
        MDMP_API(createBuilding), MDMP_API(setBuildingBuilt), MDMP_API(destroyBuilding), MDMP_API(setPlayerPlacing),
        MDMP_API(createFurniture), MDMP_API(destroyFurniture), MDMP_API(createField), MDMP_API(setFieldSquare),
        MDMP_API(destroyField), MDMP_API(setFieldPrompts),
        MDMP_API(isPlayerInZone), MDMP_API(setPlayerDimension), MDMP_API(getPlayerDimension), MDMP_API(setWorldTime),
        MDMP_API(getWorldTime), MDMP_API(setWorldSeason), MDMP_API(getWorldSeason),
        // resources
        MDMP_API(getResourceName), MDMP_API(call), MDMP_API(get), MDMP_API(set),
        // data
        MDMP_API(toJSON), MDMP_API(fromJSON), MDMP_API(fileExists), MDMP_API(fileRead), MDMP_API(fileWrite), MDMP_API(fileDelete),
        {nullptr, nullptr}};
#undef MDMP_API
    return functions;
}

}  // namespace mdmp
