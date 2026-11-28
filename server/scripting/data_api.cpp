// What scripts get of the accounts (never a password or its hash), and the database they write SQL for: a sandboxed
// SQLite file of their own (server/db/database.h), asked on a thread of its own.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "internal.h"

namespace mdmp {

namespace scripting {

LuaHost::Impl* Self(lua_State* L) { return LuaHost::Impl::Of(L); }
Resource* CurrentResource(lua_State* L) {
    Resource* r = Self(L)->current;
    if (!r || !r->running) luaL_error(L, "no running resource");
    return r;
}
std::string CheckText(lua_State* L, int index) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, index, &n);
    return std::string(s, n);
}
const Player* CheckPlayer(lua_State* L, int index) {
    return Self(L)->server.Get(*static_cast<const PlayerId*>(luaL_checkudata(L, index, kPlayerMeta)));
}

}  // namespace scripting

void LuaHost::Impl::OpenDatabase(lua_State* L) {
    if (databaseWorker) return;
    const std::string path = options.databaseServer ? "'" + options.databaseServer->database + "' on " +
                                                          options.databaseServer->host
                             : !options.database.empty() ? options.database
                                                         : options.dataDirectory + "/game.db";
    db::Options sandbox;
    sandbox.sandbox = true;
    std::string error;
    const bool open = options.databaseServer ? database.OpenServer(*options.databaseServer, sandbox, &error)
                                             : database.Open(path, sandbox, &error);
    if (!open || !core::SetupItems(database, &error)) {
        database.Close();
        luaL_error(L, "cannot open the database %s: %s", path.c_str(), error.c_str());
    }
    databaseWorker = std::make_unique<db::Worker>();
}

lua_Integer LuaHost::Impl::Remember(lua_State* L, Resource* resource, int index) {
    const bool callback = !lua_isnoneornil(L, index);
    if (callback) luaL_checktype(L, index, LUA_TFUNCTION);
    const auto waiting = std::count_if(calls.begin(), calls.end(), [resource](const auto& kv) { return kv.second.resource == resource; });
    if (static_cast<size_t>(waiting) >= scripting::kMaxCalls)
        luaL_error(L, "too many questions are waiting for an answer: is one asked again and again?");
    const lua_Integer id = nextCall++;
    calls.emplace(id, Call{resource, callback ? Keep(L, index) : nullptr});
    return id;
}

void LuaHost::Impl::Answer(lua_Integer id, bool ok, const std::string& what, const std::string& problem,
                           const std::function<int(lua_State*)>& push) {
    const auto found = calls.find(id);
    if (found == calls.end()) return;  // its resource has stopped
    const Call call = found->second;
    calls.erase(found);
    if (!call.callback) {
        if (!ok) ScriptError(call.resource, what, problem);
        return;
    }
    luaL_checkstack(main, 16, "answer");
    Push(main, call.callback);
    lua_pushboolean(main, ok);
    int values = 1;
    if (ok) {
        values += push(main);
    } else {
        lua_pushlstring(main, problem.data(), problem.size());
        values++;
    }
    Run(call.resource, main, values, 0, what);
}

namespace {

using scripting::CheckPlayer;
using scripting::CheckText;
using scripting::CurrentResource;
using scripting::Self;
using Resource = scripting::Resource;
using Impl = LuaHost::Impl;

int Bool(lua_State* L, bool value) {
    lua_pushboolean(L, value);
    return 1;
}
void Text(lua_State* L, const std::string& s) { lua_pushlstring(L, s.data(), s.size()); }
void List(lua_State* L, const std::vector<std::string>& items) {
    lua_createtable(L, static_cast<int>(items.size()), 0);
    for (size_t i = 0; i < items.size(); i++) {
        Text(L, items[i]);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
}
core::Accounts& Accounts(lua_State* L) {
    core::Accounts* accounts = Self(L)->server.Accounts();
    if (!accounts) luaL_error(L, "this server has no accounts (accounts off in server.cfg)");
    return *accounts;
}
std::string CheckAccountName(lua_State* L, int index) {
    const std::string name = CheckText(L, index);
    luaL_argcheck(L, core::IsAccountName(name), index, "an account name");
    return name;
}
std::string CheckGroup(lua_State* L, int index) {
    const std::string name = CheckText(L, index);
    luaL_argcheck(L, core::IsGroupName(name), index, "a group name (a-z 0-9 _ . -)");
    return name;
}

// ---- accounts ----

int getPlayerAccount(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    if (!p || !p->account) return Bool(L, false);
    Text(L, p->accountName);
    return 1;
}
int getAccountPlayer(lua_State* L) {
    const PlayerId id = Self(L)->server.PlayerOfAccount(CheckText(L, 1));
    if (!id) return Bool(L, false);
    Self(L)->PushPlayer(L, id);
    return 1;
}
int logoutPlayer(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    return Bool(L, p && Self(L)->server.Logout(p->serial));
}
int hasPermission(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    const std::string permission = CheckText(L, 2);
    return Bool(L, p && Self(L)->server.Allowed(p->serial, permission));
}
int getPlayerGroups(lua_State* L) {
    const Player* p = CheckPlayer(L, 1);
    List(L, p ? p->groups : std::vector<std::string>());
    return 1;
}

int ChangeGroup(lua_State* L, bool add) {
    Accounts(L);
    const std::string account = CheckAccountName(L, 1), group = CheckGroup(L, 2);
    Impl* self = Self(L);
    const lua_Integer id = self->Remember(L, CurrentResource(L), 3);
    const std::weak_ptr<int> alive = self->alive;
    self->server.ChangeGroup(account, group, add,
                             [self, alive, id](bool ok, const std::string&, const std::vector<std::string>& groups,
                                               const std::string& why) {
                                 if (alive.expired()) return;
                                 self->Answer(id, ok, "account group", why, [&groups](lua_State* main) {
                                     List(main, groups);
                                     return 1;
                                 });
                             });
    return Bool(L, true);
}
int addAccountGroup(lua_State* L) { return ChangeGroup(L, true); }
int removeAccountGroup(lua_State* L) { return ChangeGroup(L, false); }

int setGroupPermission(lua_State* L) {
    const std::string group = CheckGroup(L, 1), permission = CheckText(L, 2);
    luaL_argcheck(L, core::IsPermission(permission), 2, "a permission like admin.kick, admin.* or *");
    luaL_checktype(L, 3, LUA_TBOOLEAN);
    Accounts(L).SetPermission(group, permission, lua_toboolean(L, 3) != 0);
    return Bool(L, true);
}
int getGroupPermissions(lua_State* L) {
    const std::string group = CheckGroup(L, 1);
    List(L, Accounts(L).Permissions(group));
    return 1;
}

// ---- bans ----

lua_Integer CheckMinutes(lua_State* L, int index) {
    const lua_Integer minutes = luaL_checkinteger(L, index);
    luaL_argcheck(L, minutes >= 0 && minutes <= 100LL * 366 * 24 * 60, index, "minutes, 0 = for ever");
    return minutes;
}
// banPlayer(player, minutes, reason [, { address = true }]): the account, and with address also the IP address
int banPlayer(lua_State* L) {
    Accounts(L);
    CheckPlayer(L, 1);
    const lua_Integer minutes = CheckMinutes(L, 2);
    const std::string reason = CheckText(L, 3);
    bool address = false;
    if (!lua_isnoneornil(L, 4)) {
        luaL_checktype(L, 4, LUA_TTABLE);
        lua_getfield(L, 4, "address");
        address = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    }
    const Player* p = CheckPlayer(L, 1);
    if (!p) return Bool(L, false);
    return Bool(L, Self(L)->server.Ban(p->account ? p->accountName : std::string(), address ? p->address : std::string(), minutes, reason,
                                       CurrentResource(L)->name));
}
int banAccount(lua_State* L) {
    Accounts(L);
    const std::string name = CheckAccountName(L, 1);
    const lua_Integer minutes = CheckMinutes(L, 2);
    return Bool(L, Self(L)->server.Ban(name, {}, minutes, CheckText(L, 3), CurrentResource(L)->name));
}
int unban(lua_State* L) {
    Accounts(L);
    return Bool(L, Self(L)->server.Unban(CheckText(L, 1)) > 0);
}
int getBans(lua_State* L) {
    const auto bans = Accounts(L).Bans(std::time(nullptr));
    lua_createtable(L, static_cast<int>(bans.size()), 0);
    for (size_t i = 0; i < bans.size(); i++) {
        lua_createtable(L, 0, 5);
        auto field = [L](const char* name, const std::string& value) {
            if (value.empty()) return;
            Text(L, value);
            lua_setfield(L, -2, name);
        };
        field("account", bans[i].account);
        field("address", bans[i].address);
        field("reason", bans[i].reason);
        field("author", bans[i].author);
        lua_pushinteger(L, bans[i].until);
        lua_setfield(L, -2, "until_");  // "until" is a word of Lua
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

// ---- the database ----

db::Value CheckValue(lua_State* L, int index, lua_Integer number) {
    switch (lua_type(L, index)) {
    case LUA_TNIL: return {};
    case LUA_TBOOLEAN: return db::Value::Of(static_cast<int64_t>(lua_toboolean(L, index)));
    case LUA_TSTRING: {
        size_t n = 0;
        const char* s = lua_tolstring(L, index, &n);
        return db::Value::Of(std::string(s, n));
    }
    case LUA_TNUMBER:
        if (lua_isinteger(L, index)) return db::Value::Of(static_cast<int64_t>(lua_tointeger(L, index)));
        if (std::isfinite(lua_tonumber(L, index))) return db::Value::Of(static_cast<double>(lua_tonumber(L, index)));
        break;
    default: break;
    }
    luaL_error(L, "database parameter %d cannot be a %s", static_cast<int>(number), luaL_typename(L, index));
    return {};
}

// A list of parameters. Where the last ones are nil, it says how many there are with n, as table.pack does.
std::vector<db::Value> CheckParameters(lua_State* L, int index) {
    std::vector<db::Value> parameters;
    if (lua_isnoneornil(L, index)) return parameters;
    luaL_checktype(L, index, LUA_TTABLE);
    index = lua_absindex(L, index);
    lua_Integer count = 0, stated = -1;
    for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
        if (lua_isinteger(L, -2) && lua_tointeger(L, -2) >= 1) count = std::max(count, lua_tointeger(L, -2));
        else if (lua_type(L, -2) == LUA_TSTRING && CheckText(L, -2) == "n" && lua_isinteger(L, -1)) stated = lua_tointeger(L, -1);
        else luaL_error(L, "database parameters are a list: { first, second, ... }");
    }
    if (stated >= 0) {
        if (count > stated) luaL_error(L, "database parameters: more of them than n says");
        count = stated;
    }
    if (count > 999) luaL_error(L, "too many database parameters");
    for (lua_Integer i = 1; i <= count; i++) {
        lua_rawgeti(L, index, i);
        parameters.push_back(CheckValue(L, -1, i));
        lua_pop(L, 1);
    }
    return parameters;
}

void PushValue(lua_State* L, const db::Value& v) {
    if (v.type == db::Value::Type::Integer) lua_pushinteger(L, v.integer);
    else if (v.type == db::Value::Type::Real) lua_pushnumber(L, v.real);
    else if (v.type == db::Value::Type::Text) Text(L, v.text);
    else lua_pushnil(L);
}

// rows: { { column = value, ... }, ... }; an empty value is simply not there. Then { changes = n, lastId = id }.
int PushResult(lua_State* L, const db::Result& result) {
    lua_createtable(L, static_cast<int>(result.rows.size()), 0);
    for (size_t r = 0; r < result.rows.size(); r++) {
        lua_createtable(L, 0, static_cast<int>(result.columns.size()));
        for (size_t c = 0; c < result.columns.size(); c++) {
            Text(L, result.columns[c]);
            PushValue(L, result.rows[r][c]);
            lua_rawset(L, -3);
        }
        lua_rawseti(L, -2, static_cast<lua_Integer>(r + 1));
    }
    lua_createtable(L, 0, 2);
    lua_pushinteger(L, result.changes);
    lua_setfield(L, -2, "changes");
    lua_pushinteger(L, result.lastId);
    lua_setfield(L, -2, "lastId");
    return 2;
}

// Queries run one after another in the order they were asked.
void Ask(Impl* self, lua_Integer id, const char* what, std::function<db::Result(db::Database&)> work) {
    self->databaseWorker->Post([self, id, what, work = std::move(work)]() -> db::Worker::Done {
        auto result = std::make_shared<db::Result>(work(self->database));
        return [self, id, what, result] {
            self->Answer(id, result->ok, what, result->error, [&result](lua_State* L) { return PushResult(L, *result); });
        };
    });
}

// dbQuery(sql [, parameters] [, callback(ok, rows | error, info)])
int dbQuery(lua_State* L) {
    Resource* r = CurrentResource(L);
    Self(L)->OpenDatabase(L);
    db::Statement statement;
    statement.sql = CheckText(L, 1);
    const bool noParameters = lua_isfunction(L, 2);
    if (!noParameters) statement.parameters = CheckParameters(L, 2);
    const lua_Integer id = Self(L)->Remember(L, r, noParameters ? 2 : 3);
    Ask(Self(L), id, "dbQuery", [statement](db::Database& database) { return database.Run(statement); });
    return Bool(L, true);
}

// dbBatch({ { sql, parameters }, ... } [, callback]): all of them, or none
int dbBatch(lua_State* L) {
    Resource* r = CurrentResource(L);
    Self(L)->OpenDatabase(L);
    std::vector<db::Statement> statements = scripting::CheckStatements(L, 1, 1, 1000, "dbBatch");
    const lua_Integer id = Self(L)->Remember(L, r, 2);
    Ask(Self(L), id, "dbBatch", [statements](db::Database& database) { return database.Batch(statements); });
    return Bool(L, true);
}

// dbMigrate({ sql of version 1, sql of version 2, ... } [, callback]): the resource's own tables, each step once
int dbMigrate(lua_State* L) {
    Resource* r = CurrentResource(L);
    Self(L)->OpenDatabase(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    const auto count = static_cast<lua_Integer>(lua_rawlen(L, 1));
    luaL_argcheck(L, count >= 1 && count <= 1000, 1, "1 to 1000 steps");
    std::vector<std::string> steps;
    for (lua_Integer i = 1; i <= count; i++) {
        lua_rawgeti(L, 1, i);
        steps.push_back(CheckText(L, -1));
        lua_pop(L, 1);
    }
    const lua_Integer id = Self(L)->Remember(L, r, 2);
    Ask(Self(L), id, "dbMigrate", [owner = r->name, steps](db::Database& database) { return database.Migrate(owner, steps); });
    return Bool(L, true);
}

}  // namespace

const luaL_Reg* LuaHost::Impl::DataApi() {
#define MDMP_API(name) {#name, name}
    static const luaL_Reg functions[] = {
        MDMP_API(getPlayerAccount), MDMP_API(getAccountPlayer), MDMP_API(logoutPlayer), MDMP_API(hasPermission),
        MDMP_API(getPlayerGroups), MDMP_API(addAccountGroup), MDMP_API(removeAccountGroup), MDMP_API(setGroupPermission),
        MDMP_API(getGroupPermissions), MDMP_API(banPlayer), MDMP_API(banAccount), MDMP_API(unban), MDMP_API(getBans),
        MDMP_API(dbQuery), MDMP_API(dbBatch), MDMP_API(dbMigrate), {nullptr, nullptr}};
#undef MDMP_API
    return functions;
}

namespace scripting {

std::vector<db::Statement> CheckStatements(lua_State* L, int index, size_t least, size_t most, const char* what) {
    luaL_checktype(L, index, LUA_TTABLE);
    index = lua_absindex(L, index);
    const auto count = static_cast<size_t>(lua_rawlen(L, index));
    if (count < least || count > most)
        luaL_error(L, "%s: %d to %d statements", what, static_cast<int>(least), static_cast<int>(most));
    std::vector<db::Statement> statements;
    for (size_t i = 1; i <= count; i++) {
        lua_rawgeti(L, index, static_cast<lua_Integer>(i));
        if (!lua_istable(L, -1)) luaL_error(L, "%s: statement %d is not { sql, parameters }", what, static_cast<int>(i));
        const int item = lua_gettop(L);
        lua_rawgeti(L, item, 1);
        db::Statement statement;
        statement.sql = CheckText(L, -1);
        lua_rawgeti(L, item, 2);
        statement.parameters = CheckParameters(L, lua_gettop(L));
        statements.push_back(std::move(statement));
        lua_settop(L, item - 1);
    }
    return statements;
}

}  // namespace scripting

}  // namespace mdmp
