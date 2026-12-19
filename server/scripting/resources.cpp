// Resources: what their meta.xml says, starting and stopping them (with what they need), the gamemode and settings.
#include <algorithm>
#include <cstdlib>
#include <fstream>

#include "internal.h"

namespace mdmp {

namespace scripting {

bool ReadWholeFile(const fs::path& path, size_t limit, std::string* out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return false;
    const auto length = static_cast<long long>(file.tellg());
    if (length < 0 || static_cast<unsigned long long>(length) > limit) return false;
    out->resize(static_cast<size_t>(length));
    file.seekg(0);
    return length == 0 || static_cast<bool>(file.read(out->data(), length));
}

bool IsResourceName(const std::string& name) {
    return !name.empty() && name.size() <= 40 && name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos;
}

// A Lua name: of an export or a setting.
bool IsIdentifier(const std::string& name) {
    if (name.empty() || name.size() > 64 || (name[0] >= '0' && name[0] <= '9')) return false;
    for (char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

}  // namespace scripting

namespace {

using scripting::IsIdentifier;
using scripting::IsResourceName;
using scripting::ReadWholeFile;

std::string Attribute(const std::string& tag, const char* name) {
    const std::string key = std::string(" ") + name + "=\"";
    size_t at = tag.find(key);
    if (at == std::string::npos) return {};
    at += key.size();
    const size_t end = tag.find('"', at);
    return end == std::string::npos ? std::string() : tag.substr(at, end - at);
}

}  // namespace

bool LuaHost::Impl::ParseMeta(Resource& r, std::string* error) const {
    std::string xml;
    if (!ReadWholeFile(r.directory / "meta.xml", 256 * 1024, &xml)) {
        *error = "no meta.xml";
        return false;
    }
    r.gamemode = false;
    r.autostart = true;
    r.scripts.clear();
    r.files.clear();
    r.includes.clear();
    r.exports.clear();
    r.settings.clear();
    auto fail = [error](const std::string& why) {
        *error = why;
        return false;
    };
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
        if (is("meta")) {
            r.autostart = Attribute(tag, "autostart") != "false";
            const std::string type = Attribute(tag, "type");
            if (!type.empty() && type != "gamemode") return fail("unknown type '" + type + "' (only \"gamemode\")");
            r.gamemode = type == "gamemode";
        } else if (is("script")) {
            const std::string src = Attribute(tag, "src");
            if (!assets::IsPath(src) || !src.ends_with(".lua")) return fail("bad script path '" + src + "' (relative, lower case, .lua)");
            r.scripts.push_back(src);
        } else if (is("file")) {
            const std::string src = Attribute(tag, "src");
            if (!assets::IsPath(src) || !assets::IsAllowedType(src))
                return fail("bad client file '" + src + "' (relative, lower case; rml, rcss, png, jpg, webp, tga, ttf, otf, glb)");
            r.files.push_back(src);
        } else if (is("include")) {
            const std::string other = Attribute(tag, "resource");
            if (!IsResourceName(other) || other == r.name) return fail("bad <include resource=\"" + other + "\">");
            r.includes.push_back(other);
        } else if (is("export")) {
            const std::string name = Attribute(tag, "function");
            if (!IsIdentifier(name)) return fail("bad <export function=\"" + name + "\">");
            r.exports.insert(name);
        } else if (is("setting")) {
            const std::string name = Attribute(tag, "name");
            if (!IsIdentifier(name)) return fail("bad <setting name=\"" + name + "\">");
            r.settings[name] = Attribute(tag, "value");
        }
    }
    // a resource of client files alone (a map's terrain, made by the map editor) needs none
    if (r.scripts.empty() && (r.files.empty() || r.gamemode)) return fail("no <script> in meta.xml");
    return true;
}

LuaHost::Impl::Resource* LuaHost::Impl::Find(const std::string& name) {
    const auto found = resources.find(name);
    return found == resources.end() ? nullptr : found->second.get();
}

LuaHost::Impl::Resource* LuaHost::Impl::RunningGamemode() const {
    for (Resource* r : order)
        if (r->gamemode) return r;
    return nullptr;
}

void LuaHost::Impl::Scan() {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(directory, ec)) {
        if (!entry.is_directory(ec) || !fs::exists(entry.path() / "meta.xml", ec)) continue;
        const std::string name = entry.path().filename().string();
        if (!IsResourceName(name) || resources.count(name)) continue;
        auto r = std::make_unique<Resource>();
        r->name = name;
        r->directory = directory / name;
        std::string ignored;
        ParseMeta(*r, &ignored);  // for the lists; starting reads it again and reports what is wrong
        resources.emplace(name, std::move(r));
    }
}

// The files of a resource, by their times and sizes: has something changed since it was started?
uint64_t LuaHost::Impl::Stamp(const Resource& r) {
    uint64_t hash = 1469598103934665603ull;
    auto add = [&](const std::string& file) {
        std::error_code ec;
        const fs::path path = r.directory / file;
        const auto time = fs::last_write_time(path, ec);
        const uint64_t when = ec ? 0 : static_cast<uint64_t>(time.time_since_epoch().count());
        const uint64_t size = fs::file_size(path, ec);
        for (uint64_t v : {when, ec ? 0 : size}) hash = (hash ^ v) * 1099511628211ull;
    };
    add("meta.xml");
    for (const auto& file : r.scripts) add(file);
    for (const auto& file : r.files) add(file);
    return hash;
}

bool LuaHost::Impl::Start(const std::string& name, std::set<std::string>& chain) {
    if (!IsResourceName(name)) {
        Out("[lua] bad resource name '" + name + "' (a-z 0-9 _ -)");
        return false;
    }
    Resource* r = Find(name);
    if (r && r->running) return true;
    if (!r) {
        std::error_code ec;
        if (!fs::exists(directory / name / "meta.xml", ec)) {
            Out("[lua] there is no resource '" + name + "'");
            return false;
        }
        auto created = std::make_unique<Resource>();
        created->name = name;
        created->directory = directory / name;
        r = resources.emplace(name, std::move(created)).first->second.get();
    }
    std::string error;
    if (!ParseMeta(*r, &error)) {  // read at every start: it may have changed
        Out("[lua] " + name + ": " + error);
        return false;
    }
    if (r->gamemode) {
        if (const Resource* running = RunningGamemode()) {
            Out("[lua] " + name + ": the gamemode '" + running->name + "' is running; use 'gamemode " + name + "' to change it");
            return false;
        }
    }
    if (!chain.insert(name).second) {
        Out("[lua] " + name + ": <include> goes round in a circle");
        return false;
    }
    for (const std::string& needed : r->includes) {
        if (!Start(needed, chain)) {
            Out("[lua] " + name + " not started: it needs '" + needed + "'");
            chain.erase(name);
            return false;
        }
        if (Find(needed)->gamemode) {
            Out("[lua] " + name + " not started: a gamemode ('" + needed + "') cannot be included");
            chain.erase(name);
            return false;
        }
    }
    chain.erase(name);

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
    const int top = lua_gettop(main);
    for (const auto& script : r->scripts) {
        std::string code;
        if (!ReadWholeFile(r->directory / script, 8 * 1024 * 1024, &code)) {
            Out("[lua] " + name + ": cannot read '" + script + "'");
            lua_settop(main, top);
            return false;
        }
        luaL_checkstack(main, 4, "scripts");
        const std::string chunk = "@" + name + "/" + script;
        if (luaL_loadbufferx(main, code.data(), code.size(), chunk.c_str(), "t") != LUA_OK) {
            errors++;
            Out(std::string("[lua] ERROR ") + lua_tostring(main, -1));
            lua_settop(main, top);
            return false;
        }
    }
    if (!server.SetAssets(name, std::move(clientFiles), &error)) {
        Out("[lua] " + name + ": " + error);
        lua_settop(main, top);
        return false;
    }

    PushEnvironment(main, *r);
    r->envRef = luaL_ref(main, LUA_REGISTRYINDEX);
    r->running = true;
    order.push_back(r);
    const int count = static_cast<int>(r->scripts.size());
    for (int i = 0; i < count; i++) {
        lua_pushvalue(main, top + 1 + i);
        lua_rawgeti(main, LUA_REGISTRYINDEX, r->envRef);
        lua_setupvalue(main, -2, 1);  // _ENV of a loaded chunk
        if (!Run(r, main, 0, 0, r->scripts[i])) {
            lua_settop(main, top);
            Stop(name);
            return false;
        }
    }
    lua_settop(main, top);
    r->complete = true;
    r->stamp = Stamp(*r);
    lua_pushlstring(main, name.data(), name.size());
    Fire(main, "onResourceStart", 0, 1, r);
    Out(std::string("[lua] started ") + (r->gamemode ? "gamemode '" : "'") + name + "'");
    // players who are here already: onPlayerReady now, or once they have the new files (the server's ready hook)
    server.FlushManifest();
    for (PlayerId id : server.Players()) Greet(*r, id);
    return true;
}

bool LuaHost::Impl::Stop(const std::string& name) {
    Resource* r = Find(name);
    if (!r || !r->running) return false;
    // what needs this resource goes first, the latest first
    for (size_t i = order.size(); i-- > 0;) {
        if (i >= order.size()) continue;
        Resource* other = order[i];
        if (other != r && std::find(other->includes.begin(), other->includes.end(), name) != other->includes.end()) {
            Out("[lua] '" + other->name + "' needs '" + name + "': stopping it too");
            Stop(other->name);
        }
    }
    const bool complete = r->complete;
    if (complete) {  // one that failed while starting never ran as a whole
        lua_pushlstring(main, name.data(), name.size());
        Fire(main, "onResourceStop", 0, 1, r);
    }
    r->running = false;
    r->complete = false;
    DropBindings(r);
    DropItemTypes(r);
    r->greeted.clear();
    luaL_unref(main, LUA_REGISTRYINDEX, r->envRef);
    r->envRef = LUA_NOREF;
    order.erase(std::remove(order.begin(), order.end(), r), order.end());
    server.RemoveOwner(name);
    lua_gc(main, LUA_GCCOLLECT);
    if (complete) Out("[lua] stopped '" + name + "'");
    return true;
}

bool LuaHost::Impl::Restart(const std::string& name) {
    Resource* r = Find(name);
    std::vector<std::string> dependents;  // everything that will stop with it, in the order it was started
    if (r && r->running) {
        std::set<std::string> gone{name};
        for (const Resource* other : order)
            for (const auto& needed : other->includes)
                if (gone.count(needed) && gone.insert(other->name).second) dependents.push_back(other->name);
        Stop(name);
    }
    std::set<std::string> chain;
    if (!Start(name, chain)) return false;
    for (const auto& dependent : dependents) {
        std::set<std::string> again;
        Start(dependent, again);
    }
    return true;
}

// ---- settings ----

bool LuaHost::Impl::Setting(const Resource& r, const std::string& name, std::string* out) const {
    const auto given = options.settings.find(r.name + "." + name);
    if (given != options.settings.end() && r.settings.count(name)) {
        *out = given->second;
        return true;
    }
    const auto standard = r.settings.find(name);
    if (standard == r.settings.end()) return false;
    *out = standard->second;
    return true;
}

// "20" is a number, "true" and "false" are booleans, anything else is text.
void LuaHost::Impl::PushSetting(lua_State* L, const std::string& value) {
    if (value == "true" || value == "false") {
        lua_pushboolean(L, value == "true");
        return;
    }
    if (!value.empty() && value.find_first_not_of("+-0123456789.eE") == std::string::npos && lua_stringtonumber(L, value.c_str()))
        return;
    lua_pushlstring(L, value.data(), value.size());
}

// A new value until the server stops. A running resource hears about it: onSettingChange(name, old, new).
bool LuaHost::Impl::ChangeSetting(lua_State* L, Resource& r, const std::string& name, const std::string& value, std::string* error) {
    std::string before;
    if (!Setting(r, name, &before)) {
        if (error) *error = "'" + r.name + "' has no setting '" + name + "' in its meta.xml";
        return false;
    }
    options.settings[r.name + "." + name] = value;
    if (r.running && before != value) {
        luaL_checkstack(L, 6, "setting");
        lua_pushlstring(L, name.data(), name.size());
        PushSetting(L, before);
        PushSetting(L, value);
        Fire(L, "onSettingChange", 0, 3, &r);
    }
    return true;
}

}  // namespace mdmp
