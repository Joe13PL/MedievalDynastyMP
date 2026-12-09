// Running Lua: protected calls, events, commands, timers and what the server tells the scripts.
#include <algorithm>
#include <sstream>

#include "internal.h"

namespace mdmp {

namespace scripting {

bool IsBuiltInEvent(const std::string& name) {
    static const char* const kEvents[] = {"onResourceStart",     "onResourceStop",   "onSettingChange",    "onPlayerConnect",
                                          "onPlayerJoin",        "onPlayerReady",    "onPlayerSpawn",      "onPlayerQuit",
                                          "onPlayerUIEvent",     "onPlayerAuthRequest", "onPlayerRegister", "onPlayerLogin",
                                          "onPlayerAuthFailed",  "onPlayerLogout",   "onPlayerMoveViolation",
                                          "onPlayerWasted",      "onPlayerInteract", "onPlayerUseResource", "onPlayerEnterZone",
                                          "onPlayerLeaveZone",   "onPlayerPlace",    "onPlayerPlaceCancel",
                                          "onPlayerUseField",    "onNpcArrive",      "onPlayerSwing",      "onPlayerShoot"};
    return std::any_of(std::begin(kEvents), std::end(kEvents), [&](const char* e) { return name == e; });
}

}  // namespace scripting

using scripting::EventState;

namespace {

int Traceback(lua_State* L) {
    const char* message = lua_tostring(L, 1);
    luaL_traceback(L, L, message ? message : "(error object is not a string)", 1);
    return 1;
}

// Makes `state` the event cancelEvent() works on, and puts the previous one back however we leave.
struct CurrentEvent {
    EventState*& slot;
    EventState* previous;
    CurrentEvent(EventState*& slot_, EventState* state) : slot(slot_), previous(slot_) { slot = state; }
    ~CurrentEvent() { slot = previous; }
};

}  // namespace

void LuaHost::Impl::PushPlayer(lua_State* L, PlayerId id) {
    luaL_checkstack(L, 4, "player");
    lua_getfield(L, LUA_REGISTRYINDEX, "mdmp.players");
    if (lua_rawgeti(L, -1, id) == LUA_TNIL) {
        lua_pop(L, 1);
        *static_cast<PlayerId*>(lua_newuserdatauv(L, sizeof(PlayerId), 0)) = id;
        luaL_setmetatable(L, scripting::kPlayerMeta);
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, id);
    }
    lua_remove(L, -2);
}

LuaHost::Impl::RefPtr LuaHost::Impl::Keep(lua_State* L, int index) {
    lua_pushvalue(L, index);
    return std::make_shared<scripting::Ref>(main, luaL_ref(L, LUA_REGISTRYINDEX));
}

void LuaHost::Impl::ScriptError(Resource* resource, const std::string& what, const std::string& message) {
    errors++;
    Out("[lua] ERROR " + (resource ? resource->name : std::string("?")) + " (" + what + "): " + message);
}

bool LuaHost::Impl::Run(Resource* resource, lua_State* L, int arguments, int results, const std::string& what, std::string* failure) {
    const int base = lua_gettop(L) - arguments;  // where the function is
    lua_pushcfunction(L, Traceback);
    lua_insert(L, base);
    Resource* previous = current;
    current = resource;
    if (depth++ == 0) {
        started = std::chrono::steady_clock::now();
        tripped = false;
    }
    const int status = lua_pcall(L, arguments, results, base);
    if (--depth == 0)
        spentMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    current = previous;
    lua_remove(L, base);
    if (status == LUA_OK) return true;
    const char* text = lua_tostring(L, -1);
    std::string message = text ? text : "(no message)";
    lua_pop(L, 1);
    if (status == LUA_ERRMEM) {
        message = "not enough memory: all scripts together may use " + std::to_string(options.memoryMB) + " MB";
        lua_gc(L, LUA_GCCOLLECT);
    }
    if (failure) *failure = message;
    else if (!(tripped && depth > 0)) ScriptError(resource, what, message);  // a stopped script is reported once, at the top
    return false;
}

LuaHost::Impl::EventState LuaHost::Impl::Fire(lua_State* L, const std::string& name, PlayerId source, int arguments, Resource* only,
                                              bool cancellable, bool copy) {
    const int first = lua_gettop(L) - arguments + 1;
    EventState state;
    state.cancellable = cancellable;
    const auto found = events.find(name);
    if (found != events.end()) {
        CurrentEvent scope(event, &state);
        const std::vector<Handler> handlers = found->second;  // handlers may be added and removed while they run
        for (const Handler& handler : handlers) {
            if (*handler.removed || !handler.resource->running || (only && handler.resource != only)) continue;
            luaL_checkstack(L, arguments + 10, "event");
            // `source` of that resource, and what it was before: events can fire inside events
            lua_rawgeti(L, LUA_REGISTRYINDEX, handler.resource->envRef);
            const int env = lua_gettop(L);
            lua_pushliteral(L, "source");
            lua_rawget(L, env);
            lua_pushliteral(L, "source");
            if (source) PushPlayer(L, source);
            else lua_pushnil(L);
            lua_rawset(L, env);  // raw: a script may have given its globals a metatable
            Push(L, handler.function);
            for (int i = 0; i < arguments; i++) {
                if (copy) scripting::PushCopy(L, first + i);
                else lua_pushvalue(L, first + i);
            }
            Run(handler.resource, L, arguments, 0, name);
            lua_pushliteral(L, "source");
            lua_pushvalue(L, env + 1);
            lua_rawset(L, env);
            lua_settop(L, env - 1);
            if (tripped && depth > 0) break;  // the script that caused all this is being stopped
        }
    }
    lua_settop(L, first - 1);
    return state;
}

bool LuaHost::Impl::RunCommand(lua_State* L, PlayerId player, const std::string& line) {
    constexpr size_t kMaxWords = 256;  // the rest of a longer line is dropped
    std::istringstream in(!line.empty() && line.front() == '/' ? line.substr(1) : line);
    std::string name, word;
    std::vector<std::string> words;
    if (!(in >> name)) return false;
    while (in >> word && words.size() < kMaxWords) words.push_back(word);
    const auto found = commands.find(name);
    if (found == commands.end() || found->second.empty()) return false;
    const std::vector<Handler> handlers = found->second;
    for (const Handler& handler : handlers) {
        if (*handler.removed || !handler.resource->running || !server.Get(player)) continue;
        luaL_checkstack(L, static_cast<int>(words.size()) + 6, "command");
        Push(L, handler.function);
        PushPlayer(L, player);
        lua_pushlstring(L, name.data(), name.size());
        for (const auto& w : words) lua_pushlstring(L, w.data(), w.size());
        Run(handler.resource, L, 2 + static_cast<int>(words.size()), 0, "/" + name);
        if (tripped && depth > 0) break;
    }
    return true;
}

void LuaHost::Impl::Greet(Resource& r, PlayerId player) {
    const Player* p = server.Get(player);
    if (!r.running || !r.complete || !p || !p->ready || !r.greeted.insert(player).second) return;
    Fire(main, "onPlayerReady", player, 0, &r);
}

void LuaHost::Impl::DropBindings(Resource* r) {
    for (auto* table : {&events, &commands})
        for (auto& [name, list] : *table) {
            for (Handler& h : list)
                if (h.resource == r) *h.removed = true;
            list.erase(std::remove_if(list.begin(), list.end(), [r](const Handler& h) { return h.resource == r; }), list.end());
        }
    for (auto it = keys.begin(); it != keys.end();) {
        for (scripting::KeyBind& bind : it->second)
            if (bind.resource == r) *bind.removed = true;
        std::erase_if(it->second, [r](const scripting::KeyBind& bind) { return bind.resource == r; });
        it = it->second.empty() ? keys.erase(it) : std::next(it);
    }  // the server forgets the keys with the rest of the resource's (RemoveOwner)
    for (auto it = timers.begin(); it != timers.end();) it = it->second.resource == r ? timers.erase(it) : std::next(it);
    for (auto it = calls.begin(); it != calls.end();) it = it->second.resource == r ? calls.erase(it) : std::next(it);
    for (auto it = customEvents.begin(); it != customEvents.end();) {
        it->second.erase(r);
        it = it->second.empty() ? customEvents.erase(it) : std::next(it);
    }
}

void LuaHost::Impl::WantKey(PlayerId player, const std::string& key, const Resource& r) {
    const auto found = keys.find({player, key});
    const bool wanted = found != keys.end() && std::any_of(found->second.begin(), found->second.end(),
                                                           [&r](const scripting::KeyBind& bind) { return bind.resource == &r; });
    server.BindKey(player, r.name, key, wanted);
}

void LuaHost::Impl::KeyPressed(PlayerId player, const std::string& key, bool down) {
    const auto found = keys.find({player, key});
    if (found == keys.end()) return;
    const std::vector<scripting::KeyBind> binds = found->second;  // binds may be made and removed while they run
    for (const scripting::KeyBind& bind : binds) {
        if (*bind.removed || !bind.resource->running || !server.Get(player) || !(down ? bind.down : bind.up)) continue;
        const int arguments = static_cast<int>(bind.arguments.size());
        luaL_checkstack(main, arguments + 8, "key");
        Push(main, bind.function);
        PushPlayer(main, player);
        lua_pushlstring(main, key.data(), key.size());
        lua_pushstring(main, down ? "down" : "up");
        for (const auto& argument : bind.arguments) Push(main, argument);
        Run(bind.resource, main, 3 + arguments, 0, "key " + key);
    }
}

void LuaHost::Impl::InstallServerHooks() {
    auto text = [this](const std::string& s) { lua_pushlstring(main, s.data(), s.size()); };
    // without a gamemode there is nobody to say what a player may do: nobody comes in
    server.hooks.connect = [this, text](const Joining& who, std::string* reason) {
        if (!RunningGamemode()) {
            *reason = "this server has no gamemode running";
            return false;
        }
        text(who.name);
        text(who.address);
        text(who.version);
        text(who.gameHash);
        const EventState state = Fire(main, "onPlayerConnect", 0, 4, nullptr, true);
        if (state.cancelled) *reason = state.reason;
        return !state.cancelled;
    };
    server.hooks.join = [this](PlayerId id) { Fire(main, "onPlayerJoin", id, 0); };
    server.hooks.spawn = [this, text](PlayerId id) {
        const Player* p = server.Get(id);
        if (!p) return;
        text(p->place.map);
        Fire(main, "onPlayerSpawn", id, 1);
    };
    server.hooks.authRequest = [this, text](PlayerId id, const std::string& action, const std::string& account, std::string* reason) {
        text(action);
        text(account);
        const EventState state = Fire(main, "onPlayerAuthRequest", id, 2, nullptr, true);
        if (state.cancelled) *reason = state.reason;
        return !state.cancelled;
    };
    server.hooks.authResult = [this, text](PlayerId id, const std::string& action, const std::string& code, const std::string& account,
                                           const std::string& reason) {
        if (code == "ok") {
            if (action == "register") {
                text(account);
                Fire(main, "onPlayerRegister", id, 1);
            }
            if (!server.Get(id)) return;  // a script may have removed the player
            text(account);
            Fire(main, "onPlayerLogin", id, 1);
        } else {
            text(action);
            text(code);
            text(account);
            text(reason);
            Fire(main, "onPlayerAuthFailed", id, 4);
        }
    };
    server.hooks.logout = [this, text](PlayerId id, const std::string& account) {
        text(account);
        Fire(main, "onPlayerLogout", id, 1);
    };
    server.hooks.ready = [this](PlayerId id) {
        std::vector<std::string> names;  // a handler may start or stop resources: look each one up again
        for (const Resource* r : order) names.push_back(r->name);
        for (const auto& name : names)
            if (Resource* r = Find(name)) Greet(*r, id);
    };
    server.hooks.quit = [this](PlayerId id, const std::string& reason) {
        lua_pushlstring(main, reason.data(), reason.size());
        Fire(main, "onPlayerQuit", id, 1);
        for (auto& [name, r] : resources) r->greeted.erase(id);
        for (auto it = keys.lower_bound({id, std::string()}); it != keys.end() && it->first.first == id;) it = keys.erase(it);
    };
    server.hooks.key = [this](PlayerId id, const std::string& key, bool down) { KeyPressed(id, key, down); };
    // a figure has walked to the place; only the resource that made it hears of it
    server.hooks.npcArrived = [this](PlayerId id, const std::string& owner) {
        Resource* resource = Find(owner);
        if (resource && resource->running) Fire(main, "onNpcArrive", id, 0, resource);
    };
    server.hooks.wasted = [this, text](PlayerId id, const std::string& reason) {
        text(reason);
        Fire(main, "onPlayerWasted", id, 1);
    };
    // a place or a zone belongs to the resource that made it: only it hears of them
    const auto owned = [this](PlayerId id, const std::string& owner, uint32_t what, const char* event) {
        Resource* resource = Find(owner);
        if (!resource || !resource->running) return;
        lua_pushinteger(main, what);
        Fire(main, event, id, 1, resource);
    };
    server.hooks.interact = [owned](PlayerId id, uint32_t object, const std::string& owner) {
        owned(id, owner, object, "onPlayerInteract");
    };
    server.hooks.resource = [this](PlayerId id, const std::string& layer, float x, float y, float z, const std::string& owner) {
        Resource* resource = Find(owner);
        if (!resource || !resource->running) return;
        lua_pushlstring(main, layer.data(), layer.size());
        for (const float v : {x, y, z}) lua_pushnumber(main, v);
        Fire(main, "onPlayerUseResource", id, 4, resource);
    };
    server.hooks.placed = [this](PlayerId id, bool confirmed, const std::string& row, float x, float y, float z, float yaw,
                                 int across, int along, const std::string& owner) {
        Resource* resource = Find(owner);
        if (!resource || !resource->running) return;
        lua_pushlstring(main, row.data(), row.size());
        int count = 1;
        if (confirmed) {
            for (const float v : {x, y, z, yaw}) lua_pushnumber(main, v);
            count = 5;
            if (across) {
                lua_pushinteger(main, across);
                lua_pushinteger(main, along);
                count = 7;
            }
        }
        Fire(main, confirmed ? "onPlayerPlace" : "onPlayerPlaceCancel", id, count, resource);
    };
    server.hooks.fieldUsed = [this](PlayerId id, uint32_t field, int square, const std::string& owner) {
        Resource* resource = Find(owner);
        if (!resource || !resource->running) return;
        lua_pushinteger(main, field);
        lua_pushinteger(main, square + 1);
        Fire(main, "onPlayerUseField", id, 2, resource);
    };
    // the resource that armed the player hears of its blow when it lands: { { player = ..., distance = cm, blocked = bool },
    // ... }, the blow's direction ("right", "left", "overhead", "thrust") and how long it was wound up (ms); for an arrow's
    // hit also true, how far the bow was drawn (0 to 1) and the arrow's speed (cm/s)
    server.hooks.swing = [this](PlayerId id, const std::vector<SwingHit>& hits, const SwingBlow& blow, const std::string& owner) {
        Resource* resource = Find(owner);
        if (!resource || !resource->running) return;
        lua_createtable(main, static_cast<int>(hits.size()), 0);
        for (size_t i = 0; i < hits.size(); i++) {
            lua_createtable(main, 0, 3);
            PushPlayer(main, hits[i].victim);
            lua_setfield(main, -2, "player");
            lua_pushnumber(main, hits[i].distance);
            lua_setfield(main, -2, "distance");
            lua_pushboolean(main, hits[i].blocked);
            lua_setfield(main, -2, "blocked");
            lua_rawseti(main, -2, static_cast<lua_Integer>(i + 1));
        }
        lua_pushstring(main, kBlowNames[static_cast<uint8_t>(blow.blow)]);
        lua_pushinteger(main, blow.heldMs);
        lua_pushboolean(main, blow.ranged);
        lua_pushnumber(main, blow.power);
        lua_pushnumber(main, blow.speed);
        Fire(main, "onPlayerSwing", id, 6, resource);
    };
    // a bow is let go: the resource that armed the player may take the arrow away (cancelEvent), when there is none to shoot
    server.hooks.shoot = [this](PlayerId id, float power, const std::string& owner) {
        Resource* resource = Find(owner);
        if (!resource || !resource->running) return true;
        lua_pushnumber(main, power);
        const EventState state = Fire(main, "onPlayerShoot", id, 1, resource, true);
        return !state.cancelled;
    };
    server.hooks.zone = [owned](PlayerId id, uint32_t zone, const std::string& owner, bool entered) {
        owned(id, owner, zone, entered ? "onPlayerEnterZone" : "onPlayerLeaveZone");
    };
    server.hooks.movementViolation = [this, text](PlayerId id, const std::string& kind, float moved, float allowed, bool corrects) {
        text(kind);
        lua_pushnumber(main, moved);
        lua_pushnumber(main, allowed);
        lua_pushboolean(main, corrects);
        const EventState state = Fire(main, "onPlayerMoveViolation", id, 4, nullptr, true);
        return !state.cancelled;
    };
    server.hooks.uiEvent = [this](PlayerId id, const std::string& doc, const std::string& action, const UiValues& values) {
        // only the resource that owns the document hears it (a login form is nobody else's business)
        const size_t colon = doc.find(':');
        if (colon == std::string::npos) return;
        Resource* owner = Find(doc.substr(0, colon));
        if (!owner || !owner->running) return;
        const std::string file = doc.substr(colon + 1);
        luaL_checkstack(main, 8, "interface event");
        lua_pushlstring(main, file.data(), file.size());
        lua_pushlstring(main, action.data(), action.size());
        lua_createtable(main, 0, static_cast<int>(values.size()));
        for (const auto& [key, value] : values) {
            lua_pushlstring(main, key.data(), key.size());
            lua_pushlstring(main, value.data(), value.size());
            lua_rawset(main, -3);
        }
        Fire(main, "onPlayerUIEvent", id, 3, owner);
    };
}

// ---------------------------------------------------------------- the public side

LuaHost::LuaHost(Server& server, Server::Log log, LuaOptions options)
    : impl_(std::make_unique<Impl>(server, std::move(log), std::move(options))) {
    impl_->Open();
    impl_->InstallServerHooks();
}

LuaHost::~LuaHost() {
    StopAll();  // onResourceStop may still save things
    impl_->server.hooks = ServerHooks{};
    impl_->alive.reset();
    impl_->databaseWorker.reset();  // writes everything that was asked for before the database closes
    impl_->database.Close();
    impl_->Close();
}

int LuaHost::StartAll(const std::string& resourcesDirectory) {
    Impl& s = *impl_;
    s.directory = fs::path(resourcesDirectory);
    {  // the ground of the map, when the owner made it (docs/lua.md): figures walk over it
        const fs::path grid = fs::path(s.options.dataDirectory) / "terrain" / (s.server.Config().map + ".bin");
        std::string why;
        if (fs::exists(grid)) {
            if (s.server.LoadTerrain(grid.string(), &why))
                s.Out("[lua] the ground of map " + s.server.Config().map + ": " + std::to_string(s.server.Ground().Width()) + " x " +
                      std::to_string(s.server.Ground().Height()) + " cells");
            else
                s.Out("[lua] the ground of the map " + grid.string() + " cannot be read: " + why);
        }
    }
    s.Scan();
    if (s.resources.empty()) s.Out("[lua] no resources in " + resourcesDirectory);
    std::vector<std::string> plain, gamemodes;
    for (const auto& [name, r] : s.resources)
        if (r->autostart) (r->gamemode ? gamemodes : plain).push_back(name);
    for (const auto& name : plain) {
        std::set<std::string> chain;
        s.Start(name, chain);
    }
    // the gamemode last: what it builds on is there by then
    std::string chosen = s.options.gamemode;
    if (chosen.empty() && gamemodes.size() == 1) chosen = gamemodes.front();
    if (chosen.empty() && gamemodes.size() > 1)
        s.Out("[lua] there are several gamemodes and none was chosen: set 'gamemode <name>' in server.cfg");
    if (!chosen.empty()) {
        const auto found = s.resources.find(chosen);
        if (found == s.resources.end()) s.Out("[lua] the gamemode '" + chosen + "' does not exist");
        else if (!found->second->gamemode) s.Out("[lua] '" + chosen + "' is not a gamemode (its meta.xml needs <meta type=\"gamemode\">)");
        else {
            std::set<std::string> chain;
            s.Start(chosen, chain);
        }
    }
    return static_cast<int>(s.order.size());
}

bool LuaHost::StartResource(const std::string& name) {
    const Impl::Resource* r = impl_->Find(name);
    if (r && r->running) return false;
    std::set<std::string> chain;
    return impl_->Start(name, chain);
}
bool LuaHost::StopResource(const std::string& name) { return impl_->Stop(name); }
bool LuaHost::RestartResource(const std::string& name) { return impl_->Restart(name); }

bool LuaHost::ChangeGamemode(const std::string& name) {
    Impl& s = *impl_;
    if (!scripting::IsResourceName(name)) return false;
    s.Scan();
    Impl::Resource* next = s.Find(name);
    std::string error;
    if (!next || next->running) return false;
    if (!s.ParseMeta(*next, &error) || !next->gamemode) {
        s.Out("[lua] '" + name + "' cannot be the gamemode: " + (error.empty() ? "it is not one" : error));
        return false;
    }
    if (const Impl::Resource* running = s.RunningGamemode()) {
        // what the old gamemode included and the new one does not need goes with it: those with autostart="false" run
        // only because it did (its windows, keys and handlers must not stay beside the new one)
        std::function<void(const Impl::Resource&, std::set<std::string>&)> needs = [&](const Impl::Resource& r,
                                                                                      std::set<std::string>& out) {
            for (const std::string& other : r.includes)
                if (const Impl::Resource* found = s.Find(other); found && out.insert(other).second) needs(*found, out);
        };
        std::set<std::string> old, kept;
        needs(*running, old);
        needs(*next, kept);
        s.Stop(running->name);
        for (size_t i = s.order.size(); i-- > 0;) {
            if (i >= s.order.size()) continue;
            const Impl::Resource* r = s.order[i];
            const bool used = std::any_of(s.order.begin(), s.order.end(), [r](const Impl::Resource* by) {
                return std::find(by->includes.begin(), by->includes.end(), r->name) != by->includes.end();
            });
            if (old.count(r->name) && !kept.count(r->name) && !r->autostart && !used) s.Stop(r->name);
        }
    }
    std::set<std::string> chain;
    return s.Start(name, chain);
}

std::string LuaHost::Gamemode() const {
    const Impl::Resource* r = impl_->RunningGamemode();
    return r ? r->name : std::string();
}

std::string LuaHost::Refresh() {
    Impl& s = *impl_;
    std::string report;
    std::set<std::string> before;
    for (const auto& kv : s.resources) before.insert(kv.first);
    std::error_code ec;
    for (auto it = s.resources.begin(); it != s.resources.end();) {
        if (!it->second->running && !fs::exists(it->second->directory / "meta.xml", ec)) {
            report += "gone: " + it->first + "\n";
            it = s.resources.erase(it);
        } else {
            ++it;
        }
    }
    s.Scan();
    for (const auto& [name, r] : s.resources) {
        if (!before.count(name)) report += "new: " + name + "\n";
        else if (r->running && Impl::Stamp(*r) != r->stamp) report += "changed: " + name + " (restart " + name + " to use it)\n";
        else if (!r->running) {
            std::string error;
            if (!s.ParseMeta(*r, &error)) report += "broken: " + name + ": " + error + "\n";
        }
    }
    return report.empty() ? "nothing new\n" : report;
}

bool LuaHost::SetSetting(const std::string& name, const std::string& value, std::string* error) {
    const size_t dot = name.find('.');
    Impl::Resource* r = dot == std::string::npos ? nullptr : impl_->Find(name.substr(0, dot));
    if (!r) {
        if (error) *error = "write it as resource.name";
        return false;
    }
    return impl_->ChangeSetting(impl_->main, *r, name.substr(dot + 1), value, error);
}

void LuaHost::StopAll() {
    while (!impl_->order.empty()) impl_->Stop(impl_->order.back()->name);
}

void LuaHost::Tick(uint32_t nowMs) {
    Impl& s = *impl_;
    s.now = nowMs;
    // a restart keeps the players (it happens between two ticks); without any gamemode they cannot stay
    if (!s.RunningGamemode())
        for (PlayerId id : s.server.Players()) s.server.Kick(id, "the gamemode has stopped");
    if (s.databaseWorker) s.databaseWorker->Poll();
    std::vector<lua_Integer> due;
    for (const auto& kv : s.timers)
        if (static_cast<int32_t>(nowMs - kv.second.next) >= 0) due.push_back(kv.first);
    for (lua_Integer id : due) {
        const auto found = s.timers.find(id);
        if (found == s.timers.end()) continue;  // killed by an earlier one
        Impl::Timer timer = found->second;      // holds the function and the arguments while it runs
        if (timer.left == 1) {
            s.timers.erase(found);
        } else {
            if (found->second.left > 1) found->second.left--;
            found->second.next = nowMs + timer.interval;
        }
        const int arguments = static_cast<int>(timer.arguments.size());
        luaL_checkstack(s.main, arguments + 6, "timer");
        s.Push(s.main, timer.function);
        for (const auto& argument : timer.arguments) s.Push(s.main, argument);
        s.Run(timer.resource, s.main, arguments, 0, "timer");
    }
}

std::string LuaHost::Describe() const {
    std::string out;
    for (const auto& [name, r] : impl_->resources)
        out += name + (r->gamemode ? " [gamemode]" : "") + (r->running ? " (running)\n" : " (stopped)\n");
    return out.empty() ? "no resources\n" : out;
}

int LuaHost::Errors() const { return impl_->errors; }
size_t LuaHost::MemoryUsed() const { return impl_->memoryUsed; }

double LuaHost::TakeSpentMs() {
    const double spent = impl_->spentMs;
    impl_->spentMs = 0;
    return spent;
}

}  // namespace mdmp
