#include "lua_host.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

// Lua is compiled as C++ (CMakeLists.txt): its errors are C++ exceptions, so destructors in API functions run.
#include "../third_party/lua/lauxlib.h"
#include "../third_party/lua/lua.h"
#include "../third_party/lua/lualib.h"

namespace mdmp {

namespace fs = std::filesystem;

namespace {
constexpr const char* kPlayerMeta = "mdmp.player";
constexpr const char* kPlayerCache = "mdmp.players";  // weak values: serial -> userdata, so `==` and table keys work
constexpr int kHookInstructions = 100000;
constexpr int kWatchdogMs = 3000;  // a script that runs longer in one go is stopped with an error

struct Resource {
    std::string name;
    fs::path directory;
    bool autostart = true;
    bool running = false;
    int envRef = LUA_NOREF;
    std::vector<std::string> scripts;
    std::vector<std::string> files;
};
struct Handler {
    Resource* resource;
    int fnRef;
};
struct Timer {
    Resource* resource;
    int fnRef;
    std::vector<int> argRefs;
    uint32_t interval, next;
    int left;  // 0 = for ever
};

bool ReadWholeFile(const fs::path& path, size_t limit, std::string* out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return false;
    const auto length = static_cast<long long>(file.tellg());
    if (length < 0 || static_cast<unsigned long long>(length) > limit) return false;
    out->resize(static_cast<size_t>(length));
    file.seekg(0);
    return length == 0 || static_cast<bool>(file.read(out->data(), length));
}

std::string Attribute(const std::string& tag, const char* name) {
    const std::string key = std::string(" ") + name + "=\"";
    size_t at = tag.find(key);
    if (at == std::string::npos) return {};
    at += key.size();
    const size_t end = tag.find('"', at);
    return end == std::string::npos ? std::string() : tag.substr(at, end - at);
}

bool IsResourceName(const std::string& name) {
    return !name.empty() && name.size() <= 40 && name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos;
}

void JsonString(const char* s, size_t n, std::string& out) {
    out += '"';
    for (size_t i = 0; i < n; i++) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
        else out += static_cast<char>(c);
    }
    out += '"';
}

// A table with exactly the keys 1..n is an array, any other table an object. Raises a Lua error on what JSON cannot hold.
void JsonValue(lua_State* L, int index, std::string& out, int depth) {
    if (depth > 24) luaL_error(L, "UI data is nested too deep (a table that contains itself?)");
    if (out.size() > kMaxUiData) luaL_error(L, "UI data is larger than %d bytes", static_cast<int>(kMaxUiData));
    index = lua_absindex(L, index);
    luaL_checkstack(L, 4, "UI data");
    switch (lua_type(L, index)) {
    case LUA_TNIL: out += "null"; break;
    case LUA_TBOOLEAN: out += lua_toboolean(L, index) ? "true" : "false"; break;
    case LUA_TNUMBER: {
        char b[40];
        if (lua_isinteger(L, index)) std::snprintf(b, sizeof(b), "%lld", static_cast<long long>(lua_tointeger(L, index)));
        else if (std::isfinite(lua_tonumber(L, index))) std::snprintf(b, sizeof(b), "%.14g", static_cast<double>(lua_tonumber(L, index)));
        else std::snprintf(b, sizeof(b), "null");
        out += b;
        break;
    }
    case LUA_TSTRING: {
        size_t n = 0;
        const char* s = lua_tolstring(L, index, &n);
        if (n > kMaxUiData) luaL_error(L, "UI data is too large");
        JsonString(s, n, out);
        break;
    }
    case LUA_TTABLE: {
        const auto length = static_cast<lua_Integer>(lua_rawlen(L, index));
        lua_Integer keys = 0;
        bool array = length > 0;
        for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1), keys++)
            if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) < 1 || lua_tointeger(L, -2) > length) array = false;
        if (array && keys == length) {
            out += '[';
            for (lua_Integer i = 1; i <= length; i++) {
                if (i > 1) out += ',';
                lua_rawgeti(L, index, i);
                JsonValue(L, -1, out, depth + 1);
                lua_pop(L, 1);
            }
            out += ']';
        } else {
            out += '{';
            bool first = true;
            for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
                if (!first) out += ',';
                first = false;
                if (lua_type(L, -2) != LUA_TSTRING && lua_type(L, -2) != LUA_TNUMBER) luaL_error(L, "UI data keys must be strings or numbers");
                lua_pushvalue(L, -2);  // a copy: lua_tolstring must not change the key lua_next uses
                size_t n = 0;
                const char* key = lua_tolstring(L, -1, &n);
                JsonString(key, n, out);
                lua_pop(L, 1);
                out += ':';
                JsonValue(L, -1, out, depth + 1);
            }
            out += '}';
        }
        break;
    }
    default: luaL_error(L, "UI data cannot hold a %s", luaL_typename(L, index));
    }
}
}  // namespace

struct LuaHost::Impl {
    Server& server;
    Server::Log log;
    lua_State* L = nullptr;
    fs::path directory;
    std::map<std::string, std::unique_ptr<Resource>> resources;
    std::map<std::string, std::vector<Handler>> events;
    std::map<std::string, std::vector<Handler>> commands;
    std::map<lua_Integer, Timer> timers;
    lua_Integer nextTimer = 1;
    uint32_t now = 0;
    Resource* current = nullptr;
    bool* cancelled = nullptr;
    int depth = 0;
    int errors = 0;
    std::chrono::steady_clock::time_point started;

    Impl(Server& s, Server::Log l) : server(s), log(std::move(l)) {}
    void Out(const std::string& s) { if (log) log(s); }

    static Impl* Of(lua_State* L) { return *static_cast<Impl**>(lua_getextraspace(L)); }

    static void Watchdog(lua_State* L, lua_Debug*) {
        const Impl* self = Of(L);
        if (self->depth && std::chrono::steady_clock::now() - self->started > std::chrono::milliseconds(kWatchdogMs))
            luaL_error(L, "the script ran for more than %d ms without returning (endless loop?)", kWatchdogMs);
    }

    // ---- players as values ----
    void PushPlayer(PlayerId id) {
        lua_getfield(L, LUA_REGISTRYINDEX, kPlayerCache);
        if (lua_rawgeti(L, -1, id) == LUA_TNIL) {
            lua_pop(L, 1);
            *static_cast<PlayerId*>(lua_newuserdatauv(L, sizeof(PlayerId), 0)) = id;
            luaL_setmetatable(L, kPlayerMeta);
            lua_pushvalue(L, -1);
            lua_rawseti(L, -3, id);
        }
        lua_remove(L, -2);
    }

    // ---- running Lua ----
    static int Traceback(lua_State* L) {
        const char* message = lua_tostring(L, 1);
        luaL_traceback(L, L, message ? message : "(error object is not a string)", 1);
        return 1;
    }
    // Stack: function, arguments. Consumes them. False = the script failed (logged).
    bool Run(Resource* resource, int arguments, const std::string& what) {
        const int base = lua_gettop(L) - arguments;
        lua_pushcfunction(L, Traceback);
        lua_insert(L, base);
        Resource* previous = current;
        current = resource;
        if (depth++ == 0) started = std::chrono::steady_clock::now();
        const int status = lua_pcall(L, arguments, 0, base);
        depth--;
        current = previous;
        lua_remove(L, base);
        if (status == LUA_OK) return true;
        errors++;
        const char* message = lua_tostring(L, -1);
        Out("[lua] ERROR " + resource->name + " (" + what + "): " + (message ? message : "?"));
        lua_pop(L, 1);
        return false;
    }
    // Calls the handlers of an event with the `arguments` values on top of the stack (consumed). `source` is set to the player.
    // only != nullptr: just that resource's handlers. False = a handler called cancelEvent().
    bool Fire(const std::string& name, PlayerId source, int arguments, Resource* only = nullptr) {
        const int first = lua_gettop(L) - arguments + 1;
        bool stop = false;
        bool* previous = cancelled;
        cancelled = &stop;
        const auto found = events.find(name);
        if (found != events.end()) {
            const std::vector<Handler> handlers = found->second;  // handlers may be added while they run
            for (const Handler& h : handlers) {
                if (!h.resource->running || (only && h.resource != only)) continue;
                lua_rawgeti(L, LUA_REGISTRYINDEX, h.resource->envRef);
                if (source) PushPlayer(source);
                else lua_pushnil(L);
                lua_setfield(L, -2, "source");
                lua_pop(L, 1);
                lua_rawgeti(L, LUA_REGISTRYINDEX, h.fnRef);
                for (int i = 0; i < arguments; i++) lua_pushvalue(L, first + i);
                Run(h.resource, arguments, name);
            }
        }
        cancelled = previous;
        lua_settop(L, first - 1);
        return !stop;
    }

    bool RunCommand(PlayerId player, const std::string& line) {
        std::istringstream in(line.substr(1));
        std::string name, word;
        std::vector<std::string> words;
        if (!(in >> name)) return false;
        while (in >> word && words.size() < 32) words.push_back(word);
        const auto found = commands.find(name);
        if (found == commands.end() || found->second.empty()) return false;
        const std::vector<Handler> handlers = found->second;
        for (const Handler& h : handlers) {
            if (!h.resource->running || !server.Get(player)) continue;
            luaL_checkstack(L, static_cast<int>(words.size()) + 4, "command");
            lua_rawgeti(L, LUA_REGISTRYINDEX, h.fnRef);
            PushPlayer(player);
            lua_pushlstring(L, name.data(), name.size());
            for (const auto& w : words) lua_pushlstring(L, w.data(), w.size());
            Run(h.resource, 2 + static_cast<int>(words.size()), "/" + name);
        }
        return true;
    }

    // ---- resources ----
    bool ParseMeta(Resource& r, std::string* error) {
        std::string xml;
        if (!ReadWholeFile(r.directory / "meta.xml", 256 * 1024, &xml)) {
            *error = "no meta.xml";
            return false;
        }
        r.autostart = true;
        r.scripts.clear();
        r.files.clear();
        for (size_t at = xml.find('<'); at != std::string::npos; at = xml.find('<', at)) {
            if (xml.compare(at, 4, "<!--") == 0) {
                const size_t end = xml.find("-->", at + 4);
                if (end == std::string::npos) break;
                at = end + 3;
                continue;
            }
            const size_t end = xml.find('>', at);
            if (end == std::string::npos) break;
            std::string tag = xml.substr(at, end - at + 1);
            at = end + 1;
            for (char& c : tag)
                if (c == '\r' || c == '\n' || c == '\t') c = ' ';
            auto is = [&](const char* element) { return tag.rfind(std::string("<") + element + " ", 0) == 0; };
            if (is("meta")) r.autostart = Attribute(tag, "autostart") != "false";
            if (is("script")) {
                const std::string src = Attribute(tag, "src");
                if (!assets::IsPath(src) || !src.ends_with(".lua")) {
                    *error = "bad script path '" + src + "' (relative, lower case, .lua)";
                    return false;
                }
                r.scripts.push_back(src);
            }
            if (is("file")) {
                const std::string src = Attribute(tag, "src");
                if (!assets::IsPath(src) || !assets::IsAllowedType(src)) {
                    *error = "bad client file '" + src + "' (relative, lower case; rml, rcss, png, jpg, webp, tga, ttf, otf)";
                    return false;
                }
                r.files.push_back(src);
            }
        }
        if (r.scripts.empty()) {
            *error = "no <script> in meta.xml";
            return false;
        }
        return true;
    }

    void Unload(Resource* r) {
        r->running = false;
        for (auto* table : {&events, &commands})
            for (auto& kv : *table) {
                auto& list = kv.second;
                for (size_t i = 0; i < list.size();)
                    if (list[i].resource == r) {
                        luaL_unref(L, LUA_REGISTRYINDEX, list[i].fnRef);
                        list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
                    } else {
                        i++;
                    }
            }
        for (auto it = timers.begin(); it != timers.end();)
            if (it->second.resource == r) {
                FreeTimer(it->second);
                it = timers.erase(it);
            } else {
                ++it;
            }
        luaL_unref(L, LUA_REGISTRYINDEX, r->envRef);
        r->envRef = LUA_NOREF;
        server.RemoveAssets(r->name);
    }

    void FreeTimer(Timer& t) {
        luaL_unref(L, LUA_REGISTRYINDEX, t.fnRef);
        for (int ref : t.argRefs) luaL_unref(L, LUA_REGISTRYINDEX, ref);
    }

    bool Start(const std::string& name) {
        if (!IsResourceName(name)) {
            Out("[lua] bad resource name '" + name + "' (a-z 0-9 _ -)");
            return false;
        }
        auto& slot = resources[name];
        if (!slot) {
            slot = std::make_unique<Resource>();
            slot->name = name;
            slot->directory = directory / name;
        }
        Resource* r = slot.get();
        if (r->running) return false;
        std::string error;
        if (!ParseMeta(*r, &error)) {
            Out("[lua] " + name + ": " + error);
            return false;
        }
        std::vector<std::pair<std::string, std::string>> clientFiles;
        for (const auto& file : r->files) {
            std::string bytes;
            if (!ReadWholeFile(r->directory / file, assets::kMaxFile, &bytes)) {
                Out("[lua] " + name + ": cannot read client file '" + file + "' (missing or larger than 16 MB)");
                return false;
            }
            clientFiles.emplace_back(file, std::move(bytes));
        }
        // compile every script before any of them runs
        const int top = lua_gettop(L);
        for (const auto& script : r->scripts) {
            std::string code;
            if (!ReadWholeFile(r->directory / script, 8 * 1024 * 1024, &code)) {
                Out("[lua] " + name + ": cannot read '" + script + "'");
                lua_settop(L, top);
                return false;
            }
            luaL_checkstack(L, 4, "scripts");
            const std::string chunk = "@" + name + "/" + script;
            if (luaL_loadbufferx(L, code.data(), code.size(), chunk.c_str(), "t") != LUA_OK) {
                errors++;
                Out(std::string("[lua] ERROR ") + lua_tostring(L, -1));
                lua_settop(L, top);
                return false;
            }
        }
        if (!server.SetAssets(name, std::move(clientFiles), &error)) {
            Out("[lua] " + name + ": " + error);
            lua_settop(L, top);
            return false;
        }
        // its own global table that reads through to the shared API
        lua_newtable(L);
        lua_newtable(L);
        lua_pushglobaltable(L);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        lua_pushvalue(L, -1);
        lua_setfield(L, -2, "_G");
        r->envRef = luaL_ref(L, LUA_REGISTRYINDEX);
        r->running = true;
        const int count = static_cast<int>(r->scripts.size());
        for (int i = 0; i < count; i++) {
            lua_pushvalue(L, top + 1 + i);
            lua_rawgeti(L, LUA_REGISTRYINDEX, r->envRef);
            lua_setupvalue(L, -2, 1);  // _ENV of a loaded chunk
            if (!Run(r, 0, r->scripts[i])) {
                lua_settop(L, top);
                Unload(r);
                return false;
            }
        }
        lua_settop(L, top);
        lua_pushlstring(L, name.data(), name.size());
        Fire("onResourceStart", 0, 1, r);
        Out("[lua] started '" + name + "'");
        return true;
    }

    bool Stop(const std::string& name) {
        const auto found = resources.find(name);
        if (found == resources.end() || !found->second->running) return false;
        Resource* r = found->second.get();
        lua_pushlstring(L, name.data(), name.size());
        Fire("onResourceStop", 0, 1, r);
        Unload(r);
        Out("[lua] stopped '" + name + "'");
        return true;
    }

    // ---- API ----
    static Resource* Current(lua_State* L) {
        Resource* r = Of(L)->current;
        if (!r) luaL_error(L, "no running resource");
        return r;
    }
    static PlayerId CheckSerial(lua_State* L, int index) { return *static_cast<PlayerId*>(luaL_checkudata(L, index, kPlayerMeta)); }
    static const Player* CheckPlayer(lua_State* L, int index) { return Of(L)->server.Get(CheckSerial(L, index)); }  // nullptr = left
    static int False(lua_State* L) {
        lua_pushboolean(L, 0);
        return 1;
    }
    static int Bool(lua_State* L, bool v) {
        lua_pushboolean(L, v);
        return 1;
    }

    static int AddHandler(lua_State* L, std::map<std::string, std::vector<Handler>>& table) {
        const char* name = luaL_checkstring(L, 1);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        Resource* r = Current(L);
        lua_pushvalue(L, 2);
        table[name].push_back(Handler{r, luaL_ref(L, LUA_REGISTRYINDEX)});
        return Bool(L, true);
    }
    static int addEventHandler(lua_State* L) { return AddHandler(L, Of(L)->events); }
    static int addCommandHandler(lua_State* L) { return AddHandler(L, Of(L)->commands); }
    static int cancelEvent(lua_State* L) {
        if (Of(L)->cancelled) *Of(L)->cancelled = true;
        return Bool(L, Of(L)->cancelled != nullptr);
    }

    static int setTimer(lua_State* L) {
        luaL_checktype(L, 1, LUA_TFUNCTION);
        const lua_Integer interval = luaL_checkinteger(L, 2);
        const lua_Integer times = luaL_optinteger(L, 3, 1);
        luaL_argcheck(L, interval >= 10 && interval <= 86400000, 2, "10 ms to 24 h");
        luaL_argcheck(L, times >= 0 && times <= 1000000000, 3, "0 (for ever) or more");
        Impl* self = Of(L);
        Timer t{Current(L), 0, {}, static_cast<uint32_t>(interval), self->now + static_cast<uint32_t>(interval), static_cast<int>(times)};
        const int top = lua_gettop(L);
        for (int i = 4; i <= top; i++) {
            lua_pushvalue(L, i);
            t.argRefs.push_back(luaL_ref(L, LUA_REGISTRYINDEX));
        }
        lua_pushvalue(L, 1);
        t.fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
        const lua_Integer id = self->nextTimer++;
        self->timers.emplace(id, std::move(t));
        lua_pushinteger(L, id);
        return 1;
    }
    static int killTimer(lua_State* L) {
        Impl* self = Of(L);
        const auto found = self->timers.find(luaL_checkinteger(L, 1));
        if (found == self->timers.end() || found->second.resource != Current(L)) return False(L);
        self->FreeTimer(found->second);
        self->timers.erase(found);
        return Bool(L, true);
    }

    static int outputServerLog(lua_State* L) {
        Of(L)->Out("[" + Current(L)->name + "] " + luaL_tolstring(L, 1, nullptr));
        return 0;
    }
    static int print(lua_State* L) {
        std::string line;
        const int top = lua_gettop(L);
        for (int i = 1; i <= top; i++) {
            if (i > 1) line += '\t';
            line += luaL_tolstring(L, i, nullptr);
            lua_pop(L, 1);
        }
        Of(L)->Out("[print] " + line);
        return 0;
    }
    static int outputChatBox(lua_State* L) {
        const char* text = luaL_checkstring(L, 1);
        if (lua_isnoneornil(L, 2)) {
            Of(L)->server.Chat(0, text);
            return Bool(L, true);
        }
        const Player* p = CheckPlayer(L, 2);
        if (!p) return False(L);
        Of(L)->server.Chat(p->serial, text);
        return Bool(L, true);
    }
    static int getPlayers(lua_State* L) {
        Impl* self = Of(L);
        const auto ids = self->server.Players();
        lua_createtable(L, static_cast<int>(ids.size()), 0);
        int i = 1;
        for (PlayerId id : ids) {
            self->PushPlayer(id);
            lua_rawseti(L, -2, i++);
        }
        return 1;
    }
    static int isElement(lua_State* L) {
        const void* p = luaL_testudata(L, 1, kPlayerMeta);
        return Bool(L, p && Of(L)->server.Get(*static_cast<const PlayerId*>(p)));
    }
    static int getPlayerName(lua_State* L) {
        const Player* p = CheckPlayer(L, 1);
        if (!p) return False(L);
        lua_pushlstring(L, p->name.data(), p->name.size());
        return 1;
    }
    static int getPlayerID(lua_State* L) {
        const Player* p = CheckPlayer(L, 1);
        if (!p) return False(L);
        lua_pushinteger(L, p->wireId);
        return 1;
    }
    static int getPlayerPosition(lua_State* L) {
        const Player* p = CheckPlayer(L, 1);
        if (!p || !p->hasPos) return False(L);
        lua_pushnumber(L, p->state.x);
        lua_pushnumber(L, p->state.y);
        lua_pushnumber(L, p->state.z);
        return 3;
    }
    static int isPlayerReady(lua_State* L) {
        const Player* p = CheckPlayer(L, 1);
        return Bool(L, p && p->ready);
    }
    static int kickPlayer(lua_State* L) {
        const Player* p = CheckPlayer(L, 1);
        const char* reason = luaL_optstring(L, 2, "kicked");
        if (!p) return False(L);
        Of(L)->server.Kick(p->serial, reason);
        return Bool(L, true);
    }

    // A resource shows only its own files; the document id is "<resource>:<file>".
    static std::string Document(lua_State* L, int index) { return Current(L)->name + ":" + luaL_checkstring(L, index); }
    static int showUI(lua_State* L) {
        const Player* p = CheckPlayer(L, 1);
        const std::string file = luaL_checkstring(L, 2);
        Resource* r = Current(L);
        bool modal = true;
        std::string data = "{}";
        if (!lua_isnoneornil(L, 3)) {
            luaL_checktype(L, 3, LUA_TTABLE);
            if (lua_getfield(L, 3, "modal") != LUA_TNIL) modal = lua_toboolean(L, -1) != 0;
            lua_pop(L, 1);
            if (lua_getfield(L, 3, "data") != LUA_TNIL) {
                data.clear();
                JsonValue(L, -1, data, 0);
            }
            lua_pop(L, 1);
        }
        const std::string path = r->name + "/" + file;
        if (!Of(L)->server.HasAsset(path)) return luaL_error(L, "showUI: '%s' is not a <file> of this resource", file.c_str());
        return Bool(L, p && Of(L)->server.ShowUi(p->serial, r->name + ":" + file, path, modal, data));
    }
    static int hideUI(lua_State* L) {
        const Player* p = CheckPlayer(L, 1);
        const std::string doc = Document(L, 2);
        return Bool(L, p && Of(L)->server.HideUi(p->serial, doc));
    }
    static int setUIData(lua_State* L) {
        const Player* p = CheckPlayer(L, 1);
        const std::string doc = Document(L, 2);
        luaL_checktype(L, 3, LUA_TTABLE);
        std::string data;
        JsonValue(L, 3, data, 0);
        return Bool(L, p && Of(L)->server.SetUiData(p->serial, doc, data));
    }
    static int getResourceName(lua_State* L) {
        lua_pushstring(L, Current(L)->name.c_str());
        return 1;
    }
    static int playerToString(lua_State* L) {
        const Player* p = CheckPlayer(L, 1);
        lua_pushfstring(L, "player: %s", p ? p->name.c_str() : "(left)");
        return 1;
    }

    void Open() {
        L = luaL_newstate();
        *static_cast<Impl**>(lua_getextraspace(L)) = this;
        luaL_openlibs(L);
        lua_sethook(L, Watchdog, LUA_MASKCOUNT, kHookInstructions);
        luaL_newmetatable(L, kPlayerMeta);
        lua_pushcfunction(L, playerToString);
        lua_setfield(L, -2, "__tostring");
        lua_pop(L, 1);
        lua_newtable(L);
        lua_newtable(L);
        lua_pushstring(L, "v");
        lua_setfield(L, -2, "__mode");
        lua_setmetatable(L, -2);
        lua_setfield(L, LUA_REGISTRYINDEX, kPlayerCache);
        const luaL_Reg api[] = {
            {"addEventHandler", addEventHandler}, {"addCommandHandler", addCommandHandler}, {"cancelEvent", cancelEvent},
            {"setTimer", setTimer}, {"killTimer", killTimer}, {"outputServerLog", outputServerLog}, {"print", print},
            {"outputChatBox", outputChatBox}, {"getPlayers", getPlayers}, {"isElement", isElement},
            {"getPlayerName", getPlayerName}, {"getPlayerID", getPlayerID}, {"getPlayerPosition", getPlayerPosition},
            {"isPlayerReady", isPlayerReady}, {"kickPlayer", kickPlayer}, {"showUI", showUI}, {"hideUI", hideUI},
            {"setUIData", setUIData}, {"getResourceName", getResourceName}, {nullptr, nullptr}};
        lua_pushglobaltable(L);
        luaL_setfuncs(L, api, 0);
        lua_pop(L, 1);
    }

    void InstallHooks() {
        server.hooks.join = [this](PlayerId id) { Fire("onPlayerJoin", id, 0); };
        server.hooks.ready = [this](PlayerId id) { Fire("onPlayerReady", id, 0); };
        server.hooks.quit = [this](PlayerId id, const std::string& reason) {
            lua_pushlstring(L, reason.data(), reason.size());
            Fire("onPlayerQuit", id, 1);
        };
        server.hooks.chat = [this](PlayerId id, const std::string& text) {
            if (text[0] == '/') {  // commands are never broadcast
                if (!RunCommand(id, text)) server.Chat(id, "Unknown command: " + text);
                return false;
            }
            lua_pushlstring(L, text.data(), text.size());
            return Fire("onPlayerChat", id, 1);
        };
        server.hooks.uiEvent = [this](PlayerId id, const std::string& doc, const std::string& action, const UiValues& values) {
            // only the resource that owns the document hears it (a login form is nobody else's business)
            const size_t colon = doc.find(':');
            if (colon == std::string::npos) return;
            const auto found = resources.find(doc.substr(0, colon));
            if (found == resources.end() || !found->second->running) return;
            const std::string file = doc.substr(colon + 1);
            lua_pushlstring(L, file.data(), file.size());
            lua_pushlstring(L, action.data(), action.size());
            lua_createtable(L, 0, static_cast<int>(values.size()));
            for (const auto& [key, value] : values) {
                lua_pushlstring(L, key.data(), key.size());
                lua_pushlstring(L, value.data(), value.size());
                lua_rawset(L, -3);
            }
            Fire("onPlayerUIEvent", id, 3, found->second.get());
        };
    }
};

LuaHost::LuaHost(Server& server, Server::Log log) : impl_(std::make_unique<Impl>(server, std::move(log))) {
    impl_->Open();
    impl_->InstallHooks();
}

LuaHost::~LuaHost() {
    StopAll();
    impl_->server.hooks = ServerHooks{};
    lua_close(impl_->L);
}

int LuaHost::StartAll(const std::string& resourcesDirectory) {
    impl_->directory = fs::path(resourcesDirectory);
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(impl_->directory, ec))
        if (entry.is_directory(ec) && fs::exists(entry.path() / "meta.xml", ec)) names.push_back(entry.path().filename().string());
    if (names.empty()) impl_->Out("[lua] no resources in " + resourcesDirectory);
    std::sort(names.begin(), names.end());
    int started = 0;
    for (const auto& name : names) {
        Resource probe;
        probe.directory = impl_->directory / name;
        std::string error;
        if (impl_->ParseMeta(probe, &error) && !probe.autostart) continue;
        if (impl_->Start(name)) started++;
    }
    return started;
}

bool LuaHost::StartResource(const std::string& name) { return impl_->Start(name); }
bool LuaHost::StopResource(const std::string& name) { return impl_->Stop(name); }
bool LuaHost::RestartResource(const std::string& name) {
    impl_->Stop(name);
    return impl_->Start(name);
}
void LuaHost::StopAll() {
    for (const auto& kv : impl_->resources)
        if (kv.second->running) impl_->Stop(kv.first);
}

void LuaHost::Tick(uint32_t nowMs) {
    Impl& s = *impl_;
    s.now = nowMs;
    std::vector<lua_Integer> due;
    for (const auto& kv : s.timers)
        if (static_cast<int32_t>(nowMs - kv.second.next) >= 0) due.push_back(kv.first);
    for (lua_Integer id : due) {
        const auto found = s.timers.find(id);
        if (found == s.timers.end()) continue;  // killed by an earlier one
        Timer& t = found->second;
        Resource* resource = t.resource;
        const int arguments = static_cast<int>(t.argRefs.size());
        luaL_checkstack(s.L, arguments + 4, "timer");
        lua_rawgeti(s.L, LUA_REGISTRYINDEX, t.fnRef);
        for (int ref : t.argRefs) lua_rawgeti(s.L, LUA_REGISTRYINDEX, ref);
        if (t.left == 1) {  // the last run: gone before it runs, the function stays on the stack
            s.FreeTimer(t);
            s.timers.erase(found);
        } else {
            if (t.left > 1) t.left--;
            t.next = nowMs + t.interval;
        }
        s.Run(resource, arguments, "timer");
    }
}

std::string LuaHost::Describe() const {
    std::string out;
    for (const auto& kv : impl_->resources) out += kv.first + (kv.second->running ? " (running)\n" : " (stopped)\n");
    return out.empty() ? "no resources\n" : out;
}

int LuaHost::Errors() const { return impl_->errors; }

}  // namespace mdmp
