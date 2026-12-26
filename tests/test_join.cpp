// The way into a server (protocol 4): the test bot, as a program, goes all of it with the shipped example gamemode; an
// empty gamemode gives nothing; the gamemode's word on who comes in; the client's rules belong to who turned them on;
// only a player who is in the world, in the entry the server asked for, is seen there; and a restarted resource gets
// everyone back.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../server/scripting/lua_host.h"
#include "../server/server.h"

namespace fs = std::filesystem;
using Type = mdmp::ClientEvent::Type;
using mdmp::ClientEvent;

namespace {

int g_checks = 0, g_failures = 0;
#define CHECK(x)                                                         \
    do {                                                                 \
        g_checks++;                                                      \
        if (!(x)) {                                                      \
            g_failures++;                                                \
            std::printf("FAILED line %d: %s\n", __LINE__, #x);           \
        }                                                                \
    } while (0)

std::vector<std::string> g_log;
int Count(const std::string& part) {
    int n = 0;
    for (const auto& line : g_log)
        if (line.find(part) != std::string::npos) n++;
    return n;
}
bool Logged(const std::string& part) { return Count(part) > 0; }

fs::path g_root;

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}
void Make(const fs::path& resources, const std::string& name, const std::string& meta, const std::string& code,
          const std::vector<std::string>& windows = {}) {
    std::string files;
    for (const auto& window : windows) {
        files += "<file src=\"" + window + "\" />\n";
        WriteText(resources / name / window, "<rml><body>" + name + "</body></rml>");
    }
    WriteText(resources / name / "meta.xml", "<meta " + meta + ">\n<script src=\"main.lua\" />\n" + files + "</meta>\n");
    WriteText(resources / name / "main.lua", code);
}

struct Player {
    mdmp::Client client;
    std::vector<ClientEvent> events;
    bool answers = true;  // takes the rules and goes into the world at once, as the bot does
    explicit Player(const std::string& name) : client(g_root / name / "cache", g_root / name / "known.txt") {}
    void Drain() {
        client.Poll(0);
        ClientEvent e;
        while (client.NextEvent(&e)) {
            if (answers && e.type == Type::Policy) client.AckPolicy(e.number);
            if (answers && e.type == Type::EnterWorld) client.Spawned(e.number);
            events.push_back(std::move(e));
        }
    }
    const ClientEvent* Find(Type type, const std::string& part = "") const {
        for (const auto& e : events)
            if (e.type == type && (part.empty() || (e.text + "|" + e.doc + "|" + e.data).find(part) != std::string::npos)) return &e;
        return nullptr;
    }
    const ClientEvent* Last(Type type) const {
        for (size_t i = events.size(); i-- > 0;)
            if (events[i].type == type) return &events[i];
        return nullptr;
    }
    // the latest rules this player was sent, as "hud sprint"
    std::string Rules() const {
        const ClientEvent* e = Last(Type::Policy);
        if (!e) return "none yet";
        std::string out;
        for (const auto& feature : e->features) out += (out.empty() ? "" : " ") + feature;
        return out;
    }
    void Move(float x, uint8_t flags = 0) {
        mdmp::MoveState s;
        s.x = x;
        s.flags = flags;
        client.Move(s, enet_time_get());
    }
    void Stand(float x, float y, float yaw) {
        mdmp::MoveState s;
        s.x = x;
        s.y = y;
        s.yaw = yaw;
        client.Move(s, enet_time_get());
    }
};

struct World {
    mdmp::Server server{[](const std::string& s) { g_log.push_back(s); }};
    std::unique_ptr<mdmp::LuaHost> lua;
    std::vector<Player*> players;
    World(const fs::path& resources, const std::string& map = "valley", const std::string& gamemode = "") {
        mdmp::ServerConfig config;
        config.port = 0;
        config.bind = "127.0.0.1";
        config.identity = "";
        config.map = map;
        std::string error;
        CHECK(server.Start(config, &error));
        mdmp::LuaOptions options;
        options.dataDirectory = (g_root / "data").string();
        options.gamemode = gamemode;
        lua = std::make_unique<mdmp::LuaHost>(server, [](const std::string& s) { g_log.push_back(s); }, options);
        lua->StartAll(resources.string());
    }
    void Step() {
        server.Poll(1);
        lua->Tick(enet_time_get());
        for (auto* p : players) p->Drain();
    }
    bool Until(const std::function<bool()>& done, uint32_t ms = 6000) {
        const uint32_t start = enet_time_get();
        while (enet_time_get() - start < ms) {
            Step();
            if (done()) return true;
        }
        return false;
    }
    void For(uint32_t ms) {
        Until([] { return false; }, ms);
    }
    bool Join(Player& p, const std::string& name) {
        std::string error;
        players.push_back(&p);
        return p.client.Connect("127.0.0.1", server.Port(), name, &error) &&
               Until([&] { return p.client.Joined() || p.client.Closed(); }) && p.client.Joined();
    }
    const mdmp::Player* Named(const std::string& name) {
        for (auto id : server.Players())
            if (server.Get(id)->name == name) return server.Get(id);
        return nullptr;
    }
};

// ---- the bot, as a program, with the shipped resources ----
void TestBotWholeWay() {
    const fs::path resources = fs::path(MDMP_SOURCE_DIR) / "server" / "resources";
    World w(resources, "oxbow", "welcome");
    CHECK(w.lua->Gamemode() == "welcome");

    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    CHECK(CreatePipe(&read, &write, &inherit, 1 << 16));
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    const std::string bot = MDMP_BOT;
    const std::string cache = (g_root / "bot" / "cache").string();
    std::string command = "\"" + bot + "\" --server 127.0.0.1:" + std::to_string(w.server.Port()) +
                          " --name Bot --seconds 6 --key f2 --cache \"" + cache + "\"";
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = write;
    startup.hStdError = write;
    PROCESS_INFORMATION process{};
    CHECK(CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process));
    CloseHandle(write);
    // another player sees the bot only once it is in the world
    Player watcher("watcher");
    CHECK(w.Join(watcher, "Watcher"));
    CHECK(w.Until([&] { return watcher.Find(Type::EnterWorld) != nullptr; }));
    uint32_t sent = 0;
    bool seen = false;
    std::string out;
    const uint32_t start = enet_time_get();
    while (enet_time_get() - start < 15000) {
        w.Step();
        if (enet_time_get() - sent >= 50) {
            sent = enet_time_get();
            watcher.Move(100);
        }
        if (const ClientEvent* snapshot = watcher.Find(Type::Snapshot)) seen = seen || !snapshot->players.empty();
        DWORD waiting = 0;
        while (PeekNamedPipe(read, nullptr, 0, nullptr, &waiting, nullptr) && waiting) {
            char buffer[4096];
            DWORD got = 0;
            if (!ReadFile(read, buffer, sizeof(buffer), &got, nullptr) || !got) break;
            out.append(buffer, got);
        }
        if (WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0) break;
    }
    DWORD code = 99;
    GetExitCodeProcess(process.hProcess, &code);
    TerminateProcess(process.hProcess, 99);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    CloseHandle(read);
    CHECK(code == 0);
    for (const char* step : {"joined 'MDMP server'", "rules 1: on: nothing", "on: sprint", "files ready: 2",
                             "UI show welcome:ui/welcome.rml", "enter world 1: map oxbow", "keys: f2", "pressed f2",
                             "UI hide welcome:ui/welcome.rml"})
        CHECK(out.find(step) != std::string::npos);
    if (g_failures) std::printf("---- the bot said:\n%s----\n", out.c_str());
    CHECK(Logged("[spawn] Bot is in the world (oxbow)"));
    CHECK(Logged("Bot is in the world (oxbow)"));
    CHECK(seen);
    CHECK(w.lua->Errors() == 0);
}

// ---- an empty gamemode ----
void TestEmptyGamemode() {
    const fs::path resources = g_root / "empty";
    Make(resources, "nothing", "type=\"gamemode\"", "");
    World w(resources);
    CHECK(w.lua->Gamemode() == "nothing");
    Player a("empty-a"), b("empty-b");
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Join(b, "Bartek"));
    CHECK(w.Until([&] { return a.client.AssetsComplete() && b.client.AssetsComplete(); }));
    // both pretend to be in the world and walk
    for (int i = 0; i < 20; i++) {
        a.Move(0);
        b.Move(10);
        w.For(40);
    }
    CHECK(a.Rules() == "" && b.Rules() == "");  // everything of the game is off
    CHECK(!a.Find(Type::EnterWorld) && !a.Find(Type::UiShow) && !a.Find(Type::Snapshot) && !b.Find(Type::Snapshot));
    CHECK(a.client.Files().empty());
    const mdmp::Player* anna = w.Named("Anna");
    CHECK(anna && !anna->spawned && !anna->hasPos && w.server.Features(anna->serial).empty());
    CHECK(w.lua->Errors() == 0);
}

// ---- who comes in ----
void TestVeto() {
    const fs::path resources = g_root / "veto";
    Make(resources, "door", "type=\"gamemode\"", R"LUA(
addEventHandler("onPlayerConnect", function(name, address, version, gameHash)
    print("connect " .. name .. " " .. address .. " " .. version .. " [" .. gameHash .. "]")
    if name == "Zly" then cancelEvent("nie dla ciebie") end
end)
)LUA");
    World w(resources);
    Player bad("veto-bad"), good("veto-good"), forged("veto-forged");
    CHECK(!w.Join(bad, "Zly"));
    CHECK(bad.Find(Type::Rejected, "nie dla ciebie") != nullptr);
    CHECK(Logged("[refused] Zly: nie dla ciebie") && !Logged("[join] Zly"));
    const std::string hash(64, 'a');
    good.client.SetGameHash(hash);
    CHECK(w.Join(good, "Dobry"));
    CHECK(Logged(std::string("connect Dobry 127.0.0.1 ") + mdmp::kClientVersion + " [" + hash + "]"));
    forged.client.SetGameHash("not a hash");
    CHECK(!w.Join(forged, "Falszywy"));
    CHECK(forged.Find(Type::Rejected, "bad player name or client details") != nullptr);
    CHECK(!Logged("connect Falszywy"));
}

// ---- the client's rules ----
const char* const kRulesScript = R"LUA(
local me = getResourceName()
addEventHandler("onPlayerReady", function()
    print("ready " .. me .. " " .. getPlayerName(source))
    showUI(source, "ui/" .. me .. ".rml", { modal = false })
end)
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if action == "on" or action == "off" then
        assert(setPlayerFeature(source, values.what, action == "on"))
    elseif action == "bad" then
        local ok, why = pcall(setPlayerFeature, source, "noclip", true)
        print("noclip " .. tostring(ok) .. " " .. tostring(why))
    elseif action == "list" then
        print(me .. " sees [" .. table.concat(getPlayerFeatures(source), " ") .. "]")
    end
end)
)LUA";

void TestRules() {
    const fs::path resources = g_root / "rules";
    Make(resources, "mode", "type=\"gamemode\"", kRulesScript, {"ui/mode.rml"});
    Make(resources, "extra", "autostart=\"false\"", kRulesScript, {"ui/extra.rml"});
    World w(resources);
    Player a("rules");
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "mode:ui/mode.rml") != nullptr; }));
    CHECK(a.Rules() == "");
    auto send = [&](const char* resource, const char* action, const char* what = "") {
        a.client.UiEvent(std::string(resource) + ":ui/" + resource + ".rml", action, {{"what", what}});
    };
    // starting a resource with files: onPlayerReady of the new one only, once the player has its files
    CHECK(w.lua->StartResource("extra"));
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "extra:ui/extra.rml") != nullptr; }));
    CHECK(Count("ready mode Anna") == 1 && Count("ready extra Anna") == 1);
    send("extra", "on", "hud");
    CHECK(w.Until([&] { return a.Rules() == "hud"; }));
    send("mode", "on", "hud");
    send("mode", "on", "sprint");
    CHECK(w.Until([&] { return a.Rules() == "hud sprint"; }));
    send("mode", "list");
    CHECK(w.Until([&] { return Logged("mode sees [hud sprint]"); }));
    send("mode", "off", "hud");  // the other one still keeps it on
    w.For(200);
    CHECK(a.Rules() == "hud sprint");
    send("extra", "off", "hud");
    CHECK(w.Until([&] { return a.Rules() == "sprint"; }));
    send("extra", "on", "hud");
    CHECK(w.Until([&] { return a.Rules() == "hud sprint"; }));
    // what a stopped resource turned on goes with it, and its window too
    a.events.clear();
    CHECK(w.lua->StopResource("extra"));
    CHECK(w.Until([&] { return a.Find(Type::UiHide, "extra:") && a.Rules() == "sprint"; }));
    send("mode", "bad");
    CHECK(w.Until([&] { return Logged("noclip false"); }));
    CHECK(Logged("no feature 'noclip' (there are: hud, sprint, inventory, interaction, building, combat, pause, npcs, animals, uierrors)"));
    // a client that says it cannot switch what the rules turn on does not play here
    const mdmp::Player* anna = w.Named("Anna");
    CHECK(anna && anna->missing.empty());
    const ClientEvent* rules = a.Last(Type::Policy);
    CHECK(rules != nullptr);
    if (rules) a.client.AckPolicy(rules->number, {"sprint"});
    CHECK(w.Until([&] { return a.Find(Type::Rejected, "your client cannot switch (sprint)") != nullptr; }));
    CHECK(Logged("the client of Anna cannot switch: sprint"));
    CHECK(w.Until([&] { return !w.Named("Anna"); }));
    CHECK(w.lua->Errors() == 0);
}

// ---- into the world ----
const char* const kEntryScript = R"LUA(
addEventHandler("onPlayerReady", function()
    showUI(source, "ui/entry.rml", { modal = false, data = { spawned = isPlayerSpawned(source) } })
    if not isPlayerSpawned(source) then spawnPlayer(source) end
end)
addEventHandler("onPlayerSpawn", function(map) print("spawned " .. getPlayerName(source) .. " " .. map) end)
addEventHandler("onPlayerUIEvent", function(file, action)
    if action == "again" then
        spawnPlayer(source, { x = 500, y = 600, z = 700, yaw = 90, map = "backwood" })
    elseif action == "wrong" then
        local ok1, e1 = pcall(spawnPlayer, source, { x = 1, y = 2 })
        local ok2, e2 = pcall(spawnPlayer, source, { map = "atlantis" })
        local ok3, e3 = pcall(spawnPlayer, source, { x = 0 / 0, y = 0, z = 0 })
        local ok4, e4 = pcall(spawnPlayer, source, { yaw = 3 })
        print("wrong " .. tostring(ok1 or ok2 or ok3 or ok4) .. " | " .. e1 .. " | " .. e2 .. " | " .. e3 .. " | " .. e4)
    elseif action == "map" then
        print("server map " .. getServerMap())
    end
end)
)LUA";

void TestEntry() {
    const fs::path resources = g_root / "entry";
    Make(resources, "entry", "type=\"gamemode\"", kEntryScript, {"ui/entry.rml"});
    World w(resources, "oxbow");
    Player a("entry-a"), b("entry-b");
    a.answers = false;  // this one goes into the world only when the test says so
    CHECK(w.Join(b, "Bartek"));
    CHECK(w.Until([&] { return Logged("spawned Bartek oxbow"); }));
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Until([&] { return a.Find(Type::EnterWorld) != nullptr; }));
    const ClientEvent entry = *a.Find(Type::EnterWorld);
    CHECK(entry.number == 1 && entry.place.map == "oxbow" && !entry.place.hasPlace);

    // before the client says it is there, nobody is told where it says it is
    auto walk = [&](float ax) {
        for (int i = 0; i < 10; i++) {
            a.Move(ax);
            b.Move(0);
            w.For(40);
        }
    };
    auto bartekSees = [&]() -> float {
        const ClientEvent* snapshot = b.Last(Type::Snapshot);
        return snapshot && snapshot->players.size() == 1 ? snapshot->players[0].state.x : -1;
    };
    walk(111);
    CHECK(bartekSees() == -1);
    a.client.Spawned(entry.number + 7);  // another entry's: not heard
    walk(112);
    CHECK(bartekSees() == -1 && !Logged("spawned Anna"));
    a.client.Spawned(entry.number);
    CHECK(w.Until([&] { return Logged("spawned Anna oxbow"); }));
    walk(222);
    CHECK(bartekSees() == 222);
    const mdmp::Player* anna = w.Named("Anna");
    CHECK(anna && anna->spawned && anna->epoch == 1);

    // a new entry: what the client says from the old one is not heard
    a.client.UiEvent("entry:ui/entry.rml", "again", {});
    CHECK(w.Until([&] { return a.Last(Type::EnterWorld)->number == 2; }));
    const ClientEvent again = *a.Last(Type::EnterWorld);
    CHECK(again.place.map == "backwood" && again.place.hasPlace && again.place.x == 500 && again.place.z == 700 &&
          again.place.yaw == 90);
    b.events.clear();
    walk(333);  // still stamped with entry 1
    CHECK(bartekSees() == -1);
    anna = w.Named("Anna");
    CHECK(anna && !anna->spawned && anna->spawning && !anna->hasPos);
    a.client.Spawned(2);
    CHECK(w.Until([&] { return Logged("spawned Anna backwood"); }));
    walk(444);
    CHECK(bartekSees() == 444);

    a.client.UiEvent("entry:ui/entry.rml", "wrong", {});
    a.client.UiEvent("entry:ui/entry.rml", "map", {});
    CHECK(w.Until([&] { return Logged("server map oxbow"); }));
    CHECK(Logged("wrong false | ") && Logged("give x, y and z together") && Logged("unknown map 'atlantis'") &&
          Logged("not made of ordinary numbers") && Logged("a yaw needs a place"));

    // ---- the server gives everything back when the gamemode is restarted ----
    const int spawns = Count("[enter] ");
    a.events.clear();
    b.events.clear();
    a.answers = true;
    CHECK(w.lua->RestartResource("entry"));
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "\"spawned\":true") && b.Find(Type::UiShow, "\"spawned\":true"); }));
    CHECK(Count("[enter] ") == spawns);  // they are in the world already
    walk(555);
    CHECK(bartekSees() == 555);

    // ---- a client that joins again gets all of it again ----
    a.client.Disconnect();
    CHECK(w.Until([&] { return !w.Named("Anna"); }));
    a.events.clear();
    w.players.erase(std::remove(w.players.begin(), w.players.end(), &a), w.players.end());
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "\"spawned\":false") && a.Find(Type::EnterWorld); }));
    CHECK(a.Find(Type::Policy) != nullptr);
    CHECK(w.lua->Errors() == 0);
}

// ---- keys ----
const char* const kKeysScript = R"LUA(
local function heard(player, key, state, extra) print("key " .. getPlayerName(player) .. " " .. key .. " " .. state .. " " .. tostring(extra)) end
local function ups(player, key, state) print("up only " .. key .. " " .. state) end
addEventHandler("onPlayerReady", function()
    showUI(source, "ui/keys.rml", { modal = false })
    assert(bindKey(source, "f2", "both", heard, "x"))
    assert(bindKey(source, "t", "up", ups))
end)
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if action == "unbind" then
        print("unbound " .. tostring(unbindKey(source, values.key)))
    elseif action == "bad" then
        local ok1, e1 = pcall(bindKey, source, "escape", "down", heard)
        local ok2, e2 = pcall(bindKey, source, "t", "held", heard)
        local ok3 = pcall(bindKey, source, "t", "down")
        print("bad " .. tostring(ok1 or ok2 or ok3) .. " | " .. e1 .. " | " .. e2)
        print("nothing " .. tostring(unbindKey(source, "z")) .. " " .. tostring(unbindKey(source, "t", "down")))
    elseif action == "second" then
        assert(bindKey(source, "f2", "down", function() print("second f2") end))
    elseif action == "one" then
        print("took one " .. tostring(unbindKey(source, "f2", "both", heard)))
    end
end)
)LUA";

void TestKeys() {
    const fs::path resources = g_root / "keys";
    Make(resources, "keys", "type=\"gamemode\"", kKeysScript, {"ui/keys.rml"});
    Make(resources, "more", "autostart=\"false\"",
         "addEventHandler(\"onPlayerReady\", function() bindKey(source, \"f2\", \"down\", function() print(\"more f2\") end) "
         "bindKey(source, \"f3\", \"down\", function() print(\"more f3\") end) end)");
    World w(resources);
    Player a("keys");
    CHECK(w.Join(a, "Anna"));
    // what the client is told to listen for, as "f2 t"
    auto wanted = [&]() -> std::string {
        const ClientEvent* e = a.Last(Type::Keys);
        if (!e) return "none yet";
        std::string out;
        for (const auto& key : e->keys) out += (out.empty() ? "" : " ") + key;
        return out;
    };
    CHECK(w.Until([&] { return wanted() == "f2 t" && a.Find(Type::UiShow, "keys:ui/keys.rml"); }));
    auto press = [&](const char* key) {
        a.client.Key(key, true);
        a.client.Key(key, false);
    };
    auto send = [&](const char* action, const char* key = "") { a.client.UiEvent("keys:ui/keys.rml", action, {{"key", key}}); };

    press("f2");
    press("t");
    CHECK(w.Until([&] { return Logged("up only t up"); }));
    CHECK(Count("key Anna f2 down x") == 1 && Count("key Anna f2 up x") == 1 && Count("up only t") == 1);

    // what nobody asked for is not heard; a key goes down once and up once, whatever a client says
    press("w");
    press("f3");
    a.client.Key("f2", false);  // up without down
    a.client.Key("f2", true);
    a.client.Key("f2", true);
    a.client.Key("f2", false);
    a.client.Key("f2", false);
    send("bad");
    CHECK(w.Until([&] { return Logged("nothing false false"); }));
    CHECK(Count("key Anna f2 down x") == 2 && Count("key Anna f2 up x") == 2 && !Logged("more f"));
    CHECK(Logged("bad false | ") && Logged("no key 'escape' a server can hear") && Logged("\"down\", \"up\" or \"both\""));

    // far more presses than a person can make: some are dropped, and every release still has its press
    for (int i = 0; i < 100; i++) press("f2");
    send("bad");
    CHECK(w.Until([&] { return Count("nothing false false") == 2; }));
    const int downs = Count("key Anna f2 down x");
    CHECK(downs < 102 && downs >= 30 && Count("key Anna f2 up x") == downs);
    w.For(2100);  // the allowance comes back

    // two binds of one key; one is taken out by its function
    send("second");
    send("one");
    CHECK(w.Until([&] { return Logged("took one true"); }));
    press("f2");
    CHECK(w.Until([&] { return Logged("second f2"); }));
    CHECK(Count("key Anna f2 down x") == downs && wanted() == "f2 t");

    // another resource's binds are its own, and go with it
    CHECK(w.lua->StartResource("more"));
    CHECK(w.Until([&] { return wanted() == "f2 f3 t"; }));
    press("f3");
    press("f2");
    CHECK(w.Until([&] { return Logged("more f2") && Logged("more f3"); }));
    send("unbind", "f2");  // only its own
    CHECK(w.Until([&] { return Logged("unbound true"); }));
    w.For(100);
    CHECK(wanted() == "f2 f3 t");
    const int mine = Count("second f2"), theirs = Count("more f2");
    press("f2");
    CHECK(w.Until([&] { return Count("more f2") == theirs + 1; }));
    CHECK(Count("second f2") == mine);
    CHECK(w.lua->StopResource("more"));
    CHECK(w.Until([&] { return wanted() == "t"; }));
    press("f2");
    press("f3");
    send("unbind", "t");
    CHECK(w.Until([&] { return wanted() == ""; }));
    CHECK(Count("more f2") == theirs + 1 && Count("more f3") == 1);

    // a restart binds again; a player who leaves takes their binds along
    CHECK(w.lua->RestartResource("keys"));
    CHECK(w.Until([&] { return wanted() == "f2 t"; }));
    a.client.Disconnect();
    CHECK(w.Until([&] { return !w.Named("Anna"); }));
    CHECK(w.lua->Errors() == 0);
}

// ---- holding a character where it stands ----
const char* const kStillScript = R"LUA(
addEventHandler("onPlayerReady", function() showUI(source, "ui/still.rml", { modal = false }) end)
addEventHandler("onPlayerUIEvent", function(file, action)
    if action == "grab" or action == "drop" then
        setPlayerHeldItem(source, action == "grab" and "StoneAxe" or false)
    elseif action == "hold" or action == "free" or action == "work" then
        print(action .. " " .. tostring(setPlayerFrozen(source, action ~= "free", action == "work")))
    elseif action == "ask" then
        print("held " .. tostring(isPlayerFrozen(source)))
    end
end)
)LUA";

void TestFrozen() {
    const fs::path resources = g_root / "still";
    Make(resources, "still", "type=\"gamemode\"", kStillScript, {"ui/still.rml"});
    Make(resources, "grip", "autostart=\"false\"",
         "addEventHandler(\"onPlayerReady\", function() setPlayerFrozen(source, true) end)");
    World w(resources);
    Player a("still");
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "still:ui/still.rml") != nullptr; }));
    auto held = [&] {
        const ClientEvent* e = a.Last(Type::Frozen);
        return e && e->frozen;
    };
    auto told = [&] {
        int n = 0;
        for (const auto& e : a.events)
            if (e.type == Type::Frozen) n++;
        return n;
    };
    auto send = [&](const char* action) { a.client.UiEvent("still:ui/still.rml", action, {}); };
    CHECK(told() == 0);  // nobody holds a newcomer, and nothing is said about it

    send("hold");
    send("hold");
    send("ask");
    CHECK(w.Until([&] { return held() && Logged("held true"); }));
    w.For(100);
    CHECK(told() == 1);  // told once

    // another resource holds too: the character stands until both have let go, or are gone
    CHECK(w.lua->StartResource("grip"));
    w.For(100);
    send("free");
    send("ask");
    CHECK(w.Until([&] { return Count("held true") == 2; }));
    CHECK(held() && told() == 1);
    CHECK(w.lua->StopResource("grip"));
    CHECK(w.Until([&] { return !held(); }));
    CHECK(told() == 2);

    // held at work, it swings what it holds, as long as any resource wants that
    auto swinging = [&] {
        const ClientEvent* e = a.Last(Type::Frozen);
        return e && e->swing;
    };
    send("work");
    CHECK(w.Until([&] { return held() && swinging(); }));
    CHECK(w.lua->StartResource("grip"));  // holds it too, with nothing about work
    w.For(100);
    CHECK(swinging() && told() == 3);
    send("hold");  // the one that wanted the work only holds now
    CHECK(w.Until([&] { return held() && !swinging(); }));
    send("free");
    CHECK(w.lua->StopResource("grip"));
    CHECK(w.Until([&] { return !held(); }));
    CHECK(told() == 5);

    // what its own hand holds: told to the player itself, once for each change
    auto hands = [&] {
        std::string out;
        for (const auto& e : a.events)
            if (e.type == Type::Hand) out += "[" + e.text + "]";
        return out;
    };
    send("grab");
    send("grab");
    CHECK(w.Until([&] { return hands() == "[StoneAxe]"; }));
    send("drop");
    CHECK(w.Until([&] { return hands() == "[StoneAxe][]"; }));

    // a resource that is restarted lets go of what it held
    send("hold");
    CHECK(w.Until(held));
    CHECK(w.lua->RestartResource("still"));
    CHECK(w.Until([&] { return !held(); }));
    send("ask");
    CHECK(w.Until([&] { return Logged("held false"); }));
    CHECK(w.lua->Errors() == 0);
}

// ---- stats and death ----
const char* const kLifeScript = R"LUA(
addEventHandler("onPlayerReady", function()
    showUI(source, "ui/life.rml", { modal = false })
    if not isPlayerSpawned(source) then spawnPlayer(source, { x = 0, y = 0, z = 0 }) end
end)
addEventHandler("onPlayerWasted", function(reason) print("wasted " .. getPlayerName(source) .. " [" .. reason .. "]") end)
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if action == "set" then
        local max = values.max ~= "" and tonumber(values.max) or nil
        print("set " .. tostring(setPlayerStat(source, values.name, tonumber(values.value), max)))
    elseif action == "get" then
        local value, max = getPlayerStat(source, values.name)
        print(("get %s %s %s"):format(values.name, tostring(value), tostring(max)))
    elseif action == "bad" then
        local tries = { { "Health", 1 }, { "", 1 }, { string.rep("a", 33), 1 }, { "x", 0 / 0 }, { "x", math.huge },
                        { "x", 1, -1 }, { "x", 1, 0 / 0 }, { "x", "a lot" } }
        local allowed = 0
        for _, t in ipairs(tries) do
            if pcall(setPlayerStat, source, t[1], t[2], t[3]) then allowed = allowed + 1 end
        end
        print("bad " .. allowed)
    elseif action == "fill" then
        local made = 0
        for i = 1, 70 do
            if setPlayerStat(source, "n" .. i, i) then made = made + 1 end
        end
        print("filled " .. made)
    elseif action == "kill" then
        local first = killPlayer(source, "test")
        local second = killPlayer(source)
        print(("kill %s %s %s"):format(tostring(first), tostring(second), tostring(isPlayerDead(source))))
    elseif action == "revive" then
        spawnPlayer(source, { x = 100, y = 0, z = 0 })
        print("alive " .. tostring(not isPlayerDead(source)))
    end
end)
)LUA";

void TestLife() {
    const fs::path resources = g_root / "life";
    Make(resources, "life", "type=\"gamemode\"", kLifeScript, {"ui/life.rml"});
    World w(resources);
    Player a("life-a"), b("life-b");
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Join(b, "Bartek"));
    CHECK(w.Until([&] { return Count("[spawn] ") >= 2 && a.Find(Type::UiShow, "life:ui/life.rml"); }));
    auto send = [&](const char* action, const std::string& name = "", const std::string& value = "", const std::string& max = "") {
        a.client.UiEvent("life:ui/life.rml", action, {{"name", name}, {"value", value}, {"max", max}});
    };
    auto got = [&](const std::string& line) { return w.Until([&] { return Logged(line); }); };

    // ---- the numbers: kept between 0 and their max ----
    send("get", "health");
    CHECK(got("get health false nil"));
    send("set", "health", "150");
    send("get", "health");
    CHECK(got("get health 100.0 100.0"));
    send("set", "health", "-5");
    send("get", "health");
    CHECK(got("get health 0.0 100.0"));
    send("set", "stamina", "150", "200");
    send("set", "stamina", "170");
    send("get", "stamina");
    CHECK(got("get stamina 170.0 200.0"));
    send("set", "stamina", "60", "50");
    send("get", "stamina");
    CHECK(got("get stamina 50.0 50.0"));
    send("bad");
    CHECK(got("bad 0"));
    send("fill");
    CHECK(got("filled 62"));  // 64 with health and stamina
    // they stay with the player when resources restart
    CHECK(w.lua->RestartResource("life"));
    a.events.clear();
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "life:ui/life.rml") != nullptr; }));
    g_log.clear();
    send("get", "stamina");
    CHECK(got("get stamina 50.0 50.0"));

    // ---- death ----
    uint32_t sent = 0;
    auto walk = [&](float ax) {
        for (int i = 0; i < 12; i++) {
            a.Move(ax);
            b.Move(0);
            w.For(40);
        }
    };
    auto sees = [&](float x) {
        const ClientEvent* snapshot = b.Last(Type::Snapshot);
        return snapshot && snapshot->players.size() == 1 && snapshot->players[0].state.x == x;
    };
    walk(10);
    CHECK(sees(10));
    a.events.clear();
    send("kill");
    CHECK(got("kill true false true"));
    CHECK(got("wasted Anna [test]") && Logged("[death] Anna (test)"));
    CHECK(w.Until([&] { return a.Last(Type::Life) && !a.Last(Type::Life)->alive; }));
    // a dead character goes nowhere, whatever its client says, and the others do not see it
    walk(20);
    b.events.clear();
    walk(30);
    CHECK(b.Find(Type::Snapshot) == nullptr);
    const mdmp::Player* anna = w.Named("Anna");
    CHECK(anna && anna->dead && !anna->hasPos);
    // spawned again, it lives, and is told so before it goes
    a.events.clear();
    send("revive");
    CHECK(got("alive true"));
    CHECK(w.Until([&] { return a.Last(Type::EnterWorld) != nullptr; }));
    size_t life = a.events.size(), enter = a.events.size();
    for (size_t i = 0; i < a.events.size(); i++) {
        if (a.events[i].type == Type::Life && a.events[i].alive) life = std::min(life, i);
        if (a.events[i].type == Type::EnterWorld) enter = std::min(enter, i);
    }
    CHECK(life < enter);
    walk(110);
    CHECK(sees(110));
    // somebody not in the world cannot die
    Player c("life-c");
    c.answers = false;
    CHECK(w.Join(c, "Celina"));
    CHECK(w.Until([&] { return c.Find(Type::UiShow, "life:ui/life.rml") != nullptr; }));
    CHECK(w.server.Kill(w.Named("Celina")->serial, "") == true);  // on its way into the world: it may
    CHECK(w.lua->Errors() == 0);
    (void)sent;
}

// ---- a fight: whom a swing reaches is the server's to find ----
const char* const kFightScript = R"LUA(
-- where each one stands, and which way it faces (the game's yaw: 0 is +x)
local PLACES = { Anna = { 0, 0, 0 }, Bartek = { 100, 0, 180 }, Celina = { -100, 0, 0 }, Dawid = { 400, 0, 180 } }
addEventHandler("onPlayerReady", function()
    showUI(source, "ui/fight.rml", { modal = false })
    setPlayerMovementLimits(source, { check = "off" })
    local p = PLACES[getPlayerName(source)]
    spawnPlayer(source, { x = p[1], y = p[2], z = 0, yaw = p[3] })
end)
addEventHandler("onPlayerSwing", function(hits, blow, held)
    local out = {}
    for _, hit in ipairs(hits) do
        out[#out + 1] = ("%s:%d:%s"):format(getPlayerName(hit.player), math.floor(hit.distance + 0.5), tostring(hit.blocked))
    end
    local weapon = getPlayerWeapon(source)
    print("swing " .. getPlayerName(source) .. " [" .. table.concat(out, " ") .. "] " .. blow ..
        (weapon and held >= weapon.windup and " held" or " short"))
end)
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if action == "arm" then
        print("arm " .. tostring(setPlayerWeapon(source, { reach = 150, angle = 120, cooldown = 500,
            targets = tonumber(values.targets) or 3 })))
    elseif action == "armslow" then
        print("armslow " .. tostring(setPlayerWeapon(source, { reach = 150, angle = 120, cooldown = 500, windup = 300,
            strike = 200 })))
    elseif action == "stop" then
        print("stop " .. tostring(stopPlayerSwing(source)))
    elseif action == "disarm" then
        print("disarm " .. tostring(setPlayerWeapon(source, false)))
    elseif action == "ask" then
        local w = getPlayerWeapon(source)
        print(("weapon %s guard %s"):format(w and ("%g/%g/%d/%d"):format(w.reach, w.angle, w.cooldown, w.targets) or "none",
            tostring(isPlayerGuarding(source))))
    elseif action == "bad" then
        local tries = { { reach = 0, angle = 90, cooldown = 500 }, { reach = 501, angle = 90, cooldown = 500 },
            { reach = 0 / 0, angle = 90, cooldown = 500 }, { reach = 100, angle = 0, cooldown = 500 },
            { reach = 100, angle = 361, cooldown = 500 }, { reach = 100, angle = 90, cooldown = 199 },
            { reach = 100, angle = 90, cooldown = 10001 }, { reach = 100, angle = 90, cooldown = 500, targets = 9 },
            { reach = 100, angle = 90, cooldown = 500, targets = 0 }, { reach = 100, angle = 90 },
            { reach = 100, angle = 90, cooldown = 500, speed = 1 }, true, "sword" }
        local allowed = 0
        for _, t in ipairs(tries) do
            if pcall(setPlayerWeapon, source, t) then allowed = allowed + 1 end
        end
        local hurt = pcall(showPlayerHurt, source, true, -1) or pcall(showPlayerHurt, source, true, 0 / 0)
        print("bad " .. allowed .. " " .. tostring(hurt))
    elseif action == "hurt" then
        print("hurt " .. tostring(showPlayerHurt(source, true, 12.5)))
    elseif action == "freeze" or action == "thaw" then
        setPlayerFrozen(source, action == "freeze")
    elseif action == "die" then
        killPlayer(source, "test")
    end
end)
)LUA";

void TestSwing() {
    const fs::path resources = g_root / "fight";
    Make(resources, "fight", "type=\"gamemode\"", kFightScript, {"ui/fight.rml"});
    Make(resources, "other", "autostart=\"false\"",
         "addEventHandler(\"onPlayerSwing\", function() print(\"other heard a swing\") end)");
    World w(resources);
    Player a("fight-a"), b("fight-b"), c("fight-c"), d("fight-d");
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Join(b, "Bartek"));
    CHECK(w.Join(c, "Celina"));
    CHECK(w.Join(d, "Dawid"));
    CHECK(w.Until([&] { return Count("[spawn] ") >= 4 && a.Find(Type::UiShow, "fight:ui/fight.rml") &&
                               b.Find(Type::UiShow, "fight:ui/fight.rml"); }));
    CHECK(w.lua->StartResource("other"));
    auto send = [&](Player& p, const char* action, const std::string& targets = "") {
        p.client.UiEvent("fight:ui/fight.rml", action, {{"targets", targets}});
    };
    auto got = [&](const std::string& line) { return w.Until([&] { return Logged(line); }); };
    // everyone where the script put them, and stays there
    auto stand = [&] {
        for (int i = 0; i < 5; i++) {
            a.Stand(0, 0, 0);
            b.Stand(100, 0, 180);
            c.Stand(-100, 0, 0);
            d.Stand(400, 0, 180);
            w.For(30);
        }
    };
    auto armed = [&](Player& p) {
        const ClientEvent* e = p.Last(Type::Armed);
        return e && e->armed ? static_cast<int>(e->number) : 0;
    };
    stand();

    // unarmed, a swing is nothing
    a.client.Swing();
    w.For(200);
    CHECK(!Logged("swing Anna"));

    // armed: told, with the least time between swings
    send(a, "arm");
    CHECK(got("arm true"));
    CHECK(w.Until([&] { return armed(a) == 500; }));
    send(a, "ask");
    CHECK(got("weapon 150/120/500/3 guard false"));
    send(a, "bad");
    CHECK(got("bad 0 false"));
    send(a, "ask");
    CHECK(w.Until([&] { return Count("weapon 150/120/500/3 guard false") == 2; }));  // the bad ones changed nothing

    // in front within reach: Bartek; behind: not Celina; too far: not Dawid. The others see the swing; only the one
    // that armed hears of it
    b.events.clear();
    a.client.Swing();
    CHECK(got("swing Anna [Bartek:100:false]"));
    CHECK(w.Until([&] { return b.Find(Type::PlayerSwing) && c.Find(Type::PlayerSwing); }));
    CHECK(b.Find(Type::PlayerSwing)->id == w.Named("Anna")->wireId && !a.Find(Type::PlayerSwing));
    CHECK(!Logged("other heard a swing"));

    // no sooner than the cooldown allows, whatever the client says
    a.client.Swing();
    a.client.Swing();
    w.For(200);
    CHECK(Count("swing Anna") == 1);
    w.For(400);

    // facing the attacker with the weapon up, it is a block; turned away, not
    send(b, "arm");
    CHECK(w.Until([&] { return armed(b) == 500; }));
    b.client.Guard(true, mdmp::Blow::Left);  // Anna's blow comes from her right: his left
    w.For(100);
    send(b, "ask");
    CHECK(got("weapon 150/120/500/3 guard true"));
    a.client.Swing();
    CHECK(got("swing Anna [Bartek:100:true]"));
    for (int i = 0; i < 5; i++) {
        b.Stand(100, 0, 0);
        w.For(30);
    }
    w.For(400);
    a.client.Swing();
    CHECK(w.Until([&] { return Count("swing Anna [Bartek:100:false]") == 2; }));
    b.client.Guard(false, mdmp::Blow::Left);
    stand();
    w.For(400);

    // Anna turns round: Celina is in front now, Bartek behind
    for (int i = 0; i < 5; i++) {
        a.Stand(0, 0, 180);
        w.For(30);
    }
    a.client.Swing();
    CHECK(got("swing Anna [Celina:100:false]"));
    w.For(400);

    // Bartek steps out of reach: where Anna saw him a moment ago still counts; a while later it does not
    stand();
    b.Stand(300, 0, 180);
    w.For(30);
    a.client.Swing();
    CHECK(w.Until([&] { return Count("swing Anna [") == 5; }));
    CHECK(Count("swing Anna [Bartek:100:false]") == 3);
    for (int i = 0; i < 30; i++) {
        b.Stand(300, 0, 180);
        w.For(30);
    }
    a.client.Swing();
    CHECK(got("swing Anna []"));
    // gone far away, the past does not reach him
    stand();
    b.Stand(1000, 0, 180);
    w.For(30);
    w.For(400);
    a.client.Swing();
    CHECK(Count("swing Anna []") == 1 && w.Until([&] { return Count("swing Anna []") == 2; }));
    stand();
    w.For(700);

    // the nearest ones only, as many as the weapon takes
    for (int i = 0; i < 5; i++) {
        stand();
        c.Stand(130, 20, 0);
    }
    send(a, "arm", "1");
    CHECK(w.Until([&] { return Count("arm true") == 3; }));
    a.client.Swing();
    CHECK(w.Until([&] { return Count("swing Anna [Bartek:100:false]") == 4; }));
    w.For(600);
    send(a, "arm", "2");
    CHECK(w.Until([&] { return Count("arm true") == 4; }));
    a.client.Swing();
    CHECK(got("swing Anna [Bartek:100:false Celina:132:false]"));
    w.For(600);

    // the dead are not hit; held still, or dead, one does not swing
    send(b, "die");
    CHECK(got("[death] Bartek"));
    a.client.Swing();
    CHECK(got("swing Anna [Celina:132:false]"));
    w.For(600);
    const int before = Count("swing Anna");
    send(a, "freeze");
    w.For(100);
    a.client.Swing();
    w.For(300);
    send(a, "thaw");
    w.For(600);
    b.client.Swing();
    w.For(300);
    CHECK(!Logged("swing Bartek") && Count("swing Anna") == before);

    // the own character shows a hit; unarmed, nothing is told or heard
    send(a, "hurt");
    CHECK(got("hurt true"));
    CHECK(w.Until([&] { return a.Last(Type::Hurt) && a.Last(Type::Hurt)->blocked && a.Last(Type::Hurt)->seconds == 12.5f; }));
    send(a, "disarm");
    CHECK(got("disarm true"));
    CHECK(w.Until([&] { return a.Last(Type::Armed) && !a.Last(Type::Armed)->armed; }));
    a.client.Swing();
    w.For(300);
    CHECK(Count("swing Anna") == before);

    // armed again, the resource stops: the weapon goes with it
    send(a, "arm");
    CHECK(w.Until([&] { return armed(a) == 500; }));
    CHECK(w.lua->RestartResource("fight"));
    CHECK(w.Until([&] { return a.Last(Type::Armed) && !a.Last(Type::Armed)->armed; }));
    CHECK(w.lua->Errors() == 0);
}

// Blows in four directions: a wind-up the others see, a blow that goes no sooner than the weapon's least wind-up and
// lands later, a block that keeps off only a blow from its side, a feint, and a blow broken by the server.
void TestBlows() {
    const fs::path resources = g_root / "blows";
    Make(resources, "fight", "type=\"gamemode\"", kFightScript, {"ui/fight.rml"});
    World w(resources);
    Player a("blows-a"), b("blows-b");
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Join(b, "Bartek"));
    CHECK(w.Until([&] { return Count("[spawn] ") >= 2 && a.Find(Type::UiShow, "fight:ui/fight.rml") &&
                               b.Find(Type::UiShow, "fight:ui/fight.rml"); }));
    auto send = [&](Player& p, const char* action) { p.client.UiEvent("fight:ui/fight.rml", action, {}); };
    auto got = [&](const std::string& line) { return w.Until([&] { return Logged(line); }); };
    for (int i = 0; i < 5; i++) {
        a.Stand(0, 0, 0);
        b.Stand(100, 0, 180);
        w.For(30);
    }
    const auto seen = [](Player& p, uint8_t phase, mdmp::Blow blow) {
        for (const ClientEvent& e : p.events)
            if (e.type == Type::PlayerSwing && e.phase == phase && e.blow == blow) return true;
        return false;
    };
    send(a, "armslow");
    CHECK(w.Until([&] { return a.Last(Type::Armed) && a.Last(Type::Armed)->armed && a.Last(Type::Armed)->windupMs == 300; }));

    // wound up from the left: Bartek sees it; let go at once, the blow goes when the wind-up is over and lands after it
    b.events.clear();
    a.client.Swing(mdmp::kSwingReady, mdmp::Blow::Left);
    CHECK(w.Until([&] { return seen(b, mdmp::kSwingReady, mdmp::Blow::Left); }));
    a.client.Swing(mdmp::kSwingRelease, mdmp::Blow::Left);
    CHECK(w.Until([&] { return seen(b, mdmp::kSwingRelease, mdmp::Blow::Left); }));
    w.For(150);
    CHECK(!Logged("swing Anna"));
    CHECK(got("swing Anna [Bartek:100:false] left held"));

    // Bartek's block on his right keeps off a blow from her left; on his left it does not
    send(b, "armslow");
    CHECK(w.Until([&] { return b.Last(Type::Armed) && b.Last(Type::Armed)->armed; }));
    a.events.clear();
    b.client.Guard(true, mdmp::Blow::Right);
    CHECK(w.Until([&] { const ClientEvent* e = a.Last(Type::PlayerGuard); return e && e->alive && e->blow == mdmp::Blow::Right; }));
    w.For(300);
    a.client.Swing(mdmp::Blow::Left);
    CHECK(got("swing Anna [Bartek:100:true] left"));
    b.client.Guard(true, mdmp::Blow::Left);
    w.For(600);
    a.client.Swing(mdmp::Blow::Left);
    CHECK(w.Until([&] { return Count("swing Anna [Bartek:100:false] left held") == 2; }));
    // an overhead blow by a block held up, a thrust by one held low
    b.client.Guard(true, mdmp::Blow::Overhead);
    w.For(600);
    a.client.Swing(mdmp::Blow::Overhead);
    CHECK(got("swing Anna [Bartek:100:true] overhead"));
    w.For(600);
    a.client.Swing(mdmp::Blow::Thrust);
    CHECK(got("swing Anna [Bartek:100:false] thrust"));
    b.client.Guard(false, mdmp::Blow::Overhead);
    CHECK(w.Until([&] { const ClientEvent* e = a.Last(Type::PlayerGuard); return e && !e->alive; }));
    w.For(600);

    // a feint: wound up, lowered, no blow; one cannot wind up while holding a block (the block gives up the wind-up)
    const int swings = Count("swing Anna");
    b.events.clear();
    a.client.Swing(mdmp::kSwingReady, mdmp::Blow::Right);
    w.For(100);
    a.client.Swing(mdmp::kSwingStop, mdmp::Blow::Right);
    CHECK(w.Until([&] { return seen(b, mdmp::kSwingStop, mdmp::Blow::Right); }));
    a.client.Swing(mdmp::kSwingRelease, mdmp::Blow::Right);
    w.For(700);
    CHECK(Count("swing Anna") == swings);
    a.client.Swing(mdmp::kSwingReady, mdmp::Blow::Thrust);
    w.For(100);
    a.client.Guard(true, mdmp::Blow::Left);
    CHECK(w.Until([&] { return seen(b, mdmp::kSwingStop, mdmp::Blow::Thrust); }));
    a.client.Swing(mdmp::kSwingRelease, mdmp::Blow::Thrust);
    w.For(700);
    CHECK(Count("swing Anna") == swings);
    a.client.Guard(false, mdmp::Blow::Left);
    w.For(200);

    // the server breaks a blow let go before it lands (a hit taken, say)
    b.events.clear();
    a.client.Swing(mdmp::Blow::Right);
    CHECK(w.Until([&] { return seen(b, mdmp::kSwingRelease, mdmp::Blow::Right); }));
    send(a, "stop");
    CHECK(got("stop true"));
    CHECK(w.Until([&] { return seen(b, mdmp::kSwingStop, mdmp::Blow::Right); }));
    w.For(700);
    CHECK(Count("swing Anna") == swings);
    send(a, "stop");
    CHECK(got("stop false"));
    CHECK(w.lua->Errors() == 0);
}

// ---- a rider and a bow: the horse goes where its rider goes, the arrow is flown and judged by the server ----
const char* const kRideScript = R"LUA(
local PLACES = { Anna = { 0, 0, 0 }, Bartek = { 1000, 0, 180 } }
local horse, noArrow = nil, false
addEventHandler("onPlayerReady", function()
    showUI(source, "ui/fight.rml", { modal = false })
    setPlayerMovementLimits(source, { check = "off" })
    local p = PLACES[getPlayerName(source)]
    spawnPlayer(source, { x = p[1], y = p[2], z = 0, yaw = p[3] })
end)
addEventHandler("onPlayerShoot", function(power)
    print(("shoot %s %.2f"):format(getPlayerName(source), power))
    if noArrow then cancelEvent() end
end)
addEventHandler("onPlayerSwing", function(hits, blow, held, ranged, power, speed)
    if not ranged then
        print(("sword %s reached %d, %s"):format(getPlayerName(source), #hits, blow))
        return
    end
    local out = {}
    for _, hit in ipairs(hits) do
        out[#out + 1] = ("%s:%d:%s"):format(getPlayerName(hit.player), math.floor(hit.distance / 100 + 0.5), tostring(hit.blocked))
    end
    print(("arrow %s [%s] %s %.1f %d"):format(getPlayerName(source), table.concat(out, " "), blow, power, math.floor(speed / 100)))
end)
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if action == "bow" then
        print("bow " .. tostring(setPlayerWeapon(source, { ranged = 4500, draw = 1000, windup = 300, cooldown = 500 })))
        local w = getPlayerWeapon(source)
        print("bow is " .. tostring(w and w.ranged) .. " " .. tostring(w and w.draw))
    elseif action == "bowbad" then
        local tries = { { ranged = 0, draw = 1000, cooldown = 500 }, { ranged = 20000, draw = 1000, cooldown = 500 },
            { ranged = 4500, cooldown = 500 }, { ranged = 4500, draw = 50, cooldown = 500 },
            { ranged = 4500, draw = 1000, cooldown = 500, windup = 2000 }, { ranged = 4500, draw = 1000 },
            { ranged = 4500, draw = 1000, cooldown = 100 } }
        local allowed = 0
        for _, t in ipairs(tries) do
            if pcall(setPlayerWeapon, source, t) then allowed = allowed + 1 end
        end
        print("bowbad " .. allowed)
    elseif action == "bowempty" then
        setPlayerWeapon(source, { ranged = 4500, draw = 1000, windup = 300, cooldown = 500, arrows = 0 })
    elseif action == "sword" then
        print("sword " .. tostring(setPlayerWeapon(source, { reach = 150, angle = 60, cooldown = 200, windup = 0, strike = 0 })))
    elseif action == "noarrow" then
        noArrow = true
    elseif action == "arrow" then
        noArrow = false
    elseif action == "horse" then
        horse = createNpc("Kon", 0, 0, 0, 0)
        print("horse " .. tostring(horse and setNpcCreature(horse, "horse")))
    elseif action == "stag" then
        local stag = createNpc("Jelen", 5, 5, 0, 0)
        setNpcCreature(stag, "buck")
        local person = createNpc("Wies", 8, 8, 0, 0)
        print("mount a buck " .. tostring((mountPlayer(source, stag))) .. " a villager " .. tostring((mountPlayer(source, person))))
    elseif action == "mount" then
        print("mount " .. tostring(mountPlayer(source, horse)) .. " " .. tostring(getPlayerMount(source) == horse) .. " " ..
            tostring(getNpcRider(horse) == source))
    elseif action == "mount2" then
        print("mount taken " .. tostring((mountPlayer(source, horse))))
    elseif action == "where" then
        local x, y = getPlayerPosition(horse)
        local vx = getPlayerVelocity(horse)
        print(("horse at %d %d going %d"):format(math.floor(x), math.floor(y), math.floor(vx or -1)))
    elseif action == "dismount" then
        print("dismount " .. tostring(dismountPlayer(source)) .. " " .. tostring(getPlayerMount(source)))
    elseif action == "die" then
        killPlayer(source, "test")
    elseif action == "unhorse" then
        destroyNpc(horse)
        horse = nil
    end
end)
)LUA";

void TestRide() {
    const fs::path resources = g_root / "ride";
    Make(resources, "fight", "type=\"gamemode\"", kRideScript, {"ui/fight.rml"});
    World w(resources);
    Player a("ride-a"), b("ride-b");
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Join(b, "Bartek"));
    CHECK(w.Until([&] { return Count("[spawn] ") >= 2 && a.Find(Type::UiShow, "fight:ui/fight.rml") &&
                               b.Find(Type::UiShow, "fight:ui/fight.rml"); }));
    auto send = [&](Player& p, const char* action) { p.client.UiEvent("fight:ui/fight.rml", action, {}); };
    auto got = [&](const std::string& line) { return w.Until([&] { return Logged(line); }); };
    const auto settle = [&] {
        for (int i = 0; i < 5; i++) {
            a.Stand(0, 0, 0);
            b.Stand(1000, 0, 180);
            w.For(30);
        }
    };
    settle();
    const uint16_t annaId = a.Find(Type::Welcome)->id;
    const auto lookOf = [&](Player& p, uint16_t id) -> const mdmp::PlayerLook* {
        for (size_t i = p.events.size(); i-- > 0;)
            if (p.events[i].type == Type::Look && p.events[i].id == id) return &p.events[i].look;
        return nullptr;
    };

    // a horse: only an animal that can be ridden, alive, with no rider
    send(a, "horse");
    CHECK(got("horse true"));
    send(a, "stag");
    CHECK(got("mount a buck false a villager false"));
    send(a, "mount");
    CHECK(got("mount true true true"));
    CHECK(w.Until([&] { const auto* look = lookOf(b, annaId); return look && look->mount == "horse"; }));
    // the rider is told (the client makes the game's horse); the other is not
    CHECK(w.Until([&] { return a.Last(Type::Ride) && a.Last(Type::Ride)->mounted; }));
    CHECK(b.Last(Type::Ride) == nullptr);
    send(b, "mount2");
    CHECK(got("mount taken false"));
    // the horse goes where its rider goes, with its speed
    a.Stand(500, 40, 0);
    w.For(150);
    send(a, "where");
    CHECK(got("horse at 500 40"));
    // From the saddle a blow from a side reaches further round to that side: one straight to the right of the rider is
    // reached by the blow from the right, not by the one from the left, and the other way round.
    send(a, "sword");
    CHECK(got("sword true"));
    float at = 500;
    const auto strike = [&](float side, mdmp::Blow blow) {
        for (int i = 0; i < 8; i++) {
            b.Stand(at, 40 + side, 180);
            w.For(30);
        }
        a.client.Swing(blow);
        w.For(600);
    };
    strike(120, mdmp::Blow::Right);
    CHECK(got("sword Anna reached 1, right"));
    strike(120, mdmp::Blow::Left);
    CHECK(got("sword Anna reached 0, left"));
    strike(-120, mdmp::Blow::Left);
    CHECK(got("sword Anna reached 1, left"));
    strike(-120, mdmp::Blow::Right);
    CHECK(got("sword Anna reached 0, right"));
    send(a, "dismount");
    CHECK(got("dismount true false"));
    CHECK(w.Until([&] { const auto* look = lookOf(b, annaId); return look && look->mount.empty(); }));
    // (the horse under the rider is never among those reached: the counts above are one and none)
    // on foot neither side is reached that far round
    at = 2000;  // away from where the horse was left, which a blow on foot may hit
    a.Stand(at, 40, 0);
    w.For(200);
    strike(120, mdmp::Blow::Right);
    CHECK(Count("sword Anna reached 0, right") == 2);
    CHECK(w.Until([&] { return a.Last(Type::Ride) && !a.Last(Type::Ride)->mounted; }));
    send(a, "mount");
    CHECK(w.Until([&] { return Count("mount true true true") == 2; }));
    // the client says it got off (the game's own key): the server takes the rider down, and says so
    a.client.GotOff();
    CHECK(w.Until([&] { const auto* look = lookOf(b, annaId); return look && look->mount.empty(); }));
    send(a, "mount");
    CHECK(w.Until([&] { return Count("mount true true true") == 3; }));
    send(a, "unhorse");  // a horse that is gone puts its rider down
    CHECK(w.Until([&] { const auto* look = lookOf(b, annaId); return look && look->mount.empty(); }));
    w.For(100);

    // a bow: let go, the arrow flies and the server says what it hit
    send(a, "bowbad");
    CHECK(got("bowbad 0"));
    send(a, "bow");
    CHECK(got("bow true"));
    w.For(300);
    CHECK(got("bow is 4500.0 1000"));
    CHECK(w.Until([&] { return a.Last(Type::Armed) && a.Last(Type::Armed)->armed && a.Last(Type::Armed)->ranged; }));
    settle();
    a.client.Guard(true, mdmp::Blow::Left);  // a bow does not block
    w.For(150);
    CHECK(a.Last(Type::PlayerGuard) == nullptr);
    a.client.Guard(false, mdmp::Blow::Left);
    // let go too soon: no arrow
    b.events.clear();
    a.events.clear();
    a.client.Swing(mdmp::kSwingReady, mdmp::Blow::Thrust, 0);
    w.For(100);
    a.client.Swing(mdmp::kSwingRelease, mdmp::Blow::Thrust, 0);
    w.For(500);
    CHECK(b.Find(Type::Arrow) == nullptr);
    CHECK(!Logged("shoot Anna"));
    // drawn: the arrow leaves, both see it, it hits Bartek, who is ten metres away
    a.client.Swing(mdmp::kSwingReady, mdmp::Blow::Thrust, 0);
    w.For(1100);
    a.client.Swing(mdmp::kSwingRelease, mdmp::Blow::Thrust, 0);
    CHECK(w.Until([&] { return b.Find(Type::Arrow) != nullptr && a.Find(Type::Arrow) != nullptr; }));
    CHECK(w.Until([&] { return b.Find(Type::ArrowEnd) != nullptr; }));
    const ClientEvent* arrow = b.Find(Type::Arrow);
    CHECK(arrow && arrow->id == annaId && arrow->arrow[3] > 4000.0f && arrow->arrow[3] < 4600.0f);
    CHECK(b.Find(Type::ArrowEnd)->arrowHow == mdmp::kArrowHit);
    CHECK(b.Find(Type::ArrowEnd)->number == arrow->number);
    CHECK(got("shoot Anna 1.00"));
    CHECK(got("arrow Anna [Bartek:9:false] thrust 1.0 45"));
    // a shorter draw is a weaker arrow; one the resource takes away (no arrows) does not fly
    w.For(600);
    a.client.Swing(mdmp::kSwingReady, mdmp::Blow::Thrust, 0);
    w.For(500);
    a.client.Swing(mdmp::kSwingRelease, mdmp::Blow::Thrust, 0);
    CHECK(got("arrow Anna [Bartek:9:false] thrust 0.5 22"));
    send(a, "noarrow");
    w.For(100);
    b.events.clear();
    a.client.Swing(mdmp::kSwingReady, mdmp::Blow::Thrust, 0);
    w.For(700);
    a.client.Swing(mdmp::kSwingRelease, mdmp::Blow::Thrust, 0);
    CHECK(w.Until([&] { return Count("shoot Anna") >= 3; }));
    w.For(400);
    CHECK(b.Find(Type::Arrow) == nullptr);
    // the arrow leaves where the client's bow holds it, when a bow can be there; else in front of the character
    send(a, "arrow");
    const auto shootFrom = [&](const mdmp::ArrowFrom& from) {
        w.For(600);
        b.events.clear();
        a.client.Swing(mdmp::kSwingReady, mdmp::Blow::Thrust, 0);
        w.For(700);
        a.client.Swing(mdmp::kSwingRelease, mdmp::Blow::Thrust, 0, mdmp::kAimAhead, from);
        CHECK(w.Until([&] { return b.Find(Type::Arrow) != nullptr; }));
    };
    shootFrom({40, 20, 90});
    const ClientEvent* close_ = b.Find(Type::Arrow);
    CHECK(close_ && close_->arrow[0] == 40.0f && close_->arrow[1] == 20.0f && close_->arrow[2] == 90.0f);
    shootFrom({5000, 0, 90});
    const ClientEvent* away = b.Find(Type::Arrow);
    CHECK(away && away->arrow[0] == 60.0f && away->arrow[2] == 60.0f);
    // an empty quiver: the player is told, nothing is drawn or shot, the gamemode is asked why with no power
    send(a, "bowempty");
    CHECK(w.Until([&] { return a.Last(Type::Armed) && a.Last(Type::Armed)->empty; }));
    w.For(600);
    b.events.clear();
    a.client.Swing(mdmp::kSwingReady, mdmp::Blow::Thrust, 0);
    CHECK(got("shoot Anna 0.00"));
    a.client.Swing(mdmp::kSwingRelease, mdmp::Blow::Thrust, 0);
    w.For(300);
    CHECK(b.Find(Type::Arrow) == nullptr && b.Find(Type::PlayerSwing) == nullptr);
    CHECK(w.lua->Errors() == 0);
}

}  // namespace

// A map's own terrain (setMapTerrain, Terrain): pieces among the client files of a resource of files alone, which is
// started for it; every player is told before the way into the world, and one who joins later too; the server's ground
// is the terrain's grid while it is on; off, and the stop of the resource with the pieces, bring the game's world back.
const char* const kTerrainScript = R"LUA(
local function on(name, pieces)
    local ok, why = setMapTerrain(name, pieces or { { file = "terrain/c_0_0.glb", solid = true }, { file = "terrain/water.glb" } }, true)
    print(("terrain %s %s %s ground %s"):format(name, tostring(ok), tostring(why), tostring(getGroundZ(150, 150))))
end
on("brak")
on("zly")
on("teren", { { file = "terrain/missing.glb", solid = true } })
on("teren")
addEventHandler("onPlayerReady", function()
    showUI(source, "ui/k.rml", { modal = false })
    spawnPlayer(source, { x = 100, y = 100, z = 610, yaw = 0 })
end)
addEventHandler("onPlayerUIEvent", function(file, action)
    if action == "off" then
        print("off " .. tostring(setMapTerrain(false)) .. " ground " .. tostring(getGroundZ(150, 150)))
    elseif action == "on" then
        on("teren")
    elseif action == "dig" then
        local up = editTerrain({ op = "raise", x = 100, y = 100, radius = 100, amount = 200 })
        local off, why = editTerrain({ op = "raise", x = 0, y = 100, radius = 100, amount = 200 })
        print(("dug %s %s %s ground %.0f"):format(tostring(up), tostring(off), tostring(why), getGroundZ(100, 100)))
    elseif action == "flat" then
        local fine = setTerrainEdits({ { op = "flatten", x = 100, y = 100, radius = 100, amount = 300 } })
        print(("flattened %s ground %.0f"):format(tostring(fine), getGroundZ(100, 100)))
    end
end)
)LUA";

void TestTerrain() {
    const fs::path resources = g_root / "terrain";
    Make(resources, "kraina", "type=\"gamemode\"", kTerrainScript, {"ui/k.rml"});
    Make(resources, "zly", "autostart=\"false\"", "print('zly runs')");
    WriteText(resources / "teren" / "meta.xml", "<meta autostart=\"false\">\n<file src=\"terrain/c_0_0.glb\" />\n"
                                                "<file src=\"terrain/water.glb\" />\n</meta>\n");
    WriteText(resources / "teren" / "terrain" / "c_0_0.glb", "a piece of the terrain");
    WriteText(resources / "teren" / "terrain" / "water.glb", "the water");
    {  // its grid: 3 x 3 points 1 m apart, all 5 m high
        std::string grid = R"({"map":"teren","x0":0,"y0":0,"step":100,"width":3,"height":3})" "\n";
        for (int i = 0; i < 9; i++) grid += std::string("\xF4\x01", 2);
        grid += std::string(9, '\x01');
        WriteText(g_root / "data" / "terrain" / "teren.bin", grid);
    }
    World w(resources);
    CHECK(Logged("terrain brak false there is no resource 'brak' ground false"));
    CHECK(Logged("terrain zly false the resource 'zly' is not running, and only one of client files alone is started here ground false"));
    CHECK(!Logged("zly runs"));
    CHECK(Logged("terrain teren false 'teren/terrain/missing.glb' is not a client file (.glb) of a running resource ground false"));
    CHECK(Logged("terrain teren true nil ground 500"));
    CHECK(Logged("[terrain] 2 piece(s) of teren, the game's world hidden (asked by kraina)"));

    Player a("terrain-a"), b("terrain-b");
    CHECK(w.Join(a, "Anna"));
    CHECK(w.Until([&] { return a.Last(Type::EnterWorld) != nullptr; }));
    const auto index = [&](const Player& p, Type type) {
        for (size_t i = 0; i < p.events.size(); i++)
            if (p.events[i].type == type) return i;
        return p.events.size();
    };
    const ClientEvent* told = a.Last(Type::Terrain);
    CHECK(told && told->hideGame && told->pieces.size() == 2);
    CHECK(told && told->pieces[0] == std::make_pair(std::string("teren/terrain/c_0_0.glb"), true) &&
          told->pieces[1] == std::make_pair(std::string("teren/terrain/water.glb"), false));
    CHECK(index(a, Type::Terrain) < index(a, Type::EnterWorld));  // before the way into the world
    CHECK(w.server.HasAsset("teren/terrain/c_0_0.glb"));

    // off: the game's world, and no ground; on again
    a.client.UiEvent("kraina:ui/k.rml", "off", {});
    CHECK(w.Until([&] { return Logged("off true ground false"); }));
    CHECK(w.Until([&] { return a.Last(Type::Terrain) && a.Last(Type::Terrain)->pieces.empty(); }));
    CHECK(Logged("[terrain] the game's own world again"));
    a.client.UiEvent("kraina:ui/k.rml", "on", {});
    CHECK(w.Until([&] { return a.Last(Type::Terrain) && a.Last(Type::Terrain)->pieces.size() == 2; }));
    CHECK(Count("terrain teren true nil ground 500") == 2);

    // ---- brush strokes: the server's ground follows and every player is told ----
    a.client.UiEvent("kraina:ui/k.rml", "dig", {});
    CHECK(w.Until([&] { return Logged("dug true false off the terrain ground 700"); }));
    CHECK(w.Until([&] { const ClientEvent* e = a.Last(Type::TerrainEdits); return e && !e->alive && e->strokes.size() == 1; }));
    a.client.UiEvent("kraina:ui/k.rml", "flat", {});
    CHECK(w.Until([&] { return Logged("flattened true ground 300"); }));
    CHECK(w.Until([&] { const ClientEvent* e = a.Last(Type::TerrainEdits);
                        return e && e->alive && e->strokes.size() == 1 && e->strokes[0].op == mdmp::kBrushFlatten; }));

    // one who comes later is told too
    CHECK(w.Join(b, "Bartek"));
    CHECK(w.Until([&] { return b.Last(Type::EnterWorld) != nullptr; }));
    CHECK(b.Last(Type::Terrain) && b.Last(Type::Terrain)->pieces.size() == 2);
    CHECK(index(b, Type::Terrain) < index(b, Type::EnterWorld));
    CHECK(b.Last(Type::TerrainEdits) && b.Last(Type::TerrainEdits)->alive && b.Last(Type::TerrainEdits)->strokes.size() == 1);
    CHECK(index(b, Type::Terrain) < index(b, Type::TerrainEdits) && index(b, Type::TerrainEdits) < index(b, Type::EnterWorld));

    // the resource with the pieces stops: the game's world again
    CHECK(w.lua->StopResource("teren"));
    CHECK(w.Until([&] { return a.Last(Type::Terrain) && a.Last(Type::Terrain)->pieces.empty() && b.Last(Type::Terrain) &&
                               b.Last(Type::Terrain)->pieces.empty(); }));
    CHECK(w.lua->Errors() == 0);
}

// /teren of rp_mapa (server/resources/rp_mapa/editor.lua, as shipped; what it asks of the gamemode stood in): the arrow
// keys shape the terrain in front of the character, the strokes are kept in a file and come back with it
void TestShaping() {
    const fs::path resources = g_root / "shaping";
    std::ifstream in(fs::path(MDMP_SOURCE_DIR) / "server" / "resources" / "rp_mapa" / "editor.lua", std::ios::binary);
    const std::string editor((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(!editor.empty());
    for (const char* name : {"rp_characters", "rp_ui", "rp_chat"}) {
        WriteText(resources / name / "meta.xml", "<meta>\n<export function=\"getCharacterId\" />\n<export function=\"setTask\" />\n"
                                                 "<export function=\"notice\" />\n<script src=\"s.lua\" />\n</meta>\n");
        WriteText(resources / name / "s.lua", "function getCharacterId() return 1 end\nfunction setTask(p, text) print('task ' .. text) end\n"
                                              "function notice(p, text) print('notice ' .. text) end\n");
    }
    WriteText(resources / "ksztalt" / "meta.xml", "<meta type=\"gamemode\">\n<include resource=\"rp_characters\" />\n"
              "<include resource=\"rp_ui\" />\n<include resource=\"rp_chat\" />\n<script src=\"stub.lua\" />\n"
              "<script src=\"editor.lua\" />\n<script src=\"main.lua\" />\n</meta>\n");
    WriteText(resources / "ksztalt" / "editor.lua", editor);
    WriteText(resources / "ksztalt" / "stub.lua", "function hasPermission() return true end\n");
    WriteText(resources / "ksztalt" / "main.lua", R"LUA(
assert(setMapTerrain("teren2", { { file = "terrain/c_0_0.glb", solid = true } }, true))
editorTerrain("teren2")
print("start ground " .. getGroundZ(1000, 1000))
addEventHandler("onPlayerReady", function()
    spawnPlayer(source, { x = 1000, y = 1000, z = 610, yaw = 0 })
    bindKey(source, "f2", "down", function(player) executeCommand(player, "teren") end)
    bindKey(source, "f3", "down", function() print(("ground there %.0f"):format(getGroundZ(2000, 1000))) end)
    bindKey(source, "f4", "down", function(player) executeCommand(player, "teren wszystko") end)
end)
assert(not editTerrain({ op = "paint", x = 1000, y = 1000, radius = 200, ground = "Lava" }))
)LUA");
    WriteText(resources / "teren2" / "meta.xml", "<meta autostart=\"false\">\n<file src=\"terrain/c_0_0.glb\" />\n</meta>\n");
    WriteText(resources / "teren2" / "terrain" / "c_0_0.glb", "a piece");
    {  // 41 x 41 points 1 m apart, all 5 m high
        std::string grid = R"({"map":"teren2","x0":0,"y0":0,"step":100,"width":41,"height":41})" "\n";
        for (int i = 0; i < 41 * 41; i++) grid += std::string("\xF4\x01", 2);
        grid += std::string(41 * 41, '\x01');
        WriteText(g_root / "data" / "terrain" / "teren2.bin", grid);
    }
    {
        World w(resources);
        CHECK(Logged("start ground 500"));
        Player a("shaping");
        CHECK(w.Join(a, "Anna"));
        CHECK(w.Until([&] { return a.Last(Type::EnterWorld) != nullptr; }));
        mdmp::MoveState stand;
        stand.x = 1000, stand.y = 1000, stand.z = 610;
        a.client.Move(stand, enet_time_get());
        w.For(300);
        auto press = [&](const char* key) {
            a.client.Key(key, true);
            a.client.Key(key, false);
        };
        press("f2");
        CHECK(w.Until([&] { return Logged("task Teren:"); }));
        w.For(300);
        press("arrow_u");  // 8 m brush, 1 m strength, 10 m ahead of the character (x + 1000)
        CHECK(w.Until([&] { return a.Last(Type::TerrainEdits) && a.Last(Type::TerrainEdits)->strokes.size() == 1; }));
        press("f3");
        CHECK(w.Until([&] { return Logged("ground there 600"); }));
        press("arrow_d");
        press("arrow_d");
        w.For(300);
        press("f3");
        CHECK(w.Until([&] { return Logged("ground there 400"); }));
        press("arrow_l");  // the last stroke undone
        w.For(300);
        const size_t before = g_log.size();
        press("f3");
        CHECK(w.Until([&] { return g_log.size() > before && g_log.back().find("ground there 500") != std::string::npos; }));
        // painting: the second of the game's grounds under the brush, then over everything; the heights stay
        const auto last = [&](uint8_t op) {
            const ClientEvent* e = a.Last(Type::TerrainEdits);
            return e && e->strokes.size() == 1 && e->strokes[0].op == op && e->strokes[0].amount == 1;
        };
        press("delete");
        press("insert");
        CHECK(w.Until([&] { return last(mdmp::kBrushPaint); }));
        press("f4");
        CHECK(w.Until([&] { return last(mdmp::kBrushCover); }));
        const size_t painted = g_log.size();
        press("f3");
        CHECK(w.Until([&] { return g_log.size() > painted && g_log.back().find("ground there 500") != std::string::npos; }));
        CHECK(w.lua->Errors() == 0);
    }
    World again(resources);  // the server started again: the strokes are on the terrain
    CHECK(Logged("4 stroke(s) on its terrain"));
    CHECK(again.lua->Errors() == 0);
}

// a big map is up to 4096 files, a thousand pieces and more: the client asks for them in several messages, or the server takes none
void TestManyFiles() {
    const fs::path resources = g_root / "wiele";
    std::string meta = "<meta type=\"gamemode\">\n<script src=\"s.lua\" type=\"server\" />\n";
    for (int i = 0; i < 4000; i++) {
        const std::string name = "f/p_" + std::to_string(i) + ".glb";
        meta += "<file src=\"" + name + "\" />\n";
        WriteText(resources / "duzo" / name, "piece " + std::to_string(i));
    }
    WriteText(resources / "duzo" / "meta.xml", meta + "</meta>\n");
    WriteText(resources / "duzo" / "s.lua", "");
    World w(resources);
    Player a("wiele-a");
    CHECK(w.Join(a, "Wiktor"));
    CHECK(w.Until([&] { return a.client.AssetsComplete() || a.client.Closed(); }, 60000));
    CHECK(a.client.AssetsComplete());
    std::printf("  downloaded %llu bytes, closed %d\n", static_cast<unsigned long long>(a.client.DownloadedBytes()), a.client.Closed());
}

int main(int argc, char** argv) {  // test_join [part of a test's name]
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_join_" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(g_root);
    enet_initialize();
    const std::pair<const char*, void (*)()> tests[] = {{"the bot goes the whole way", TestBotWholeWay},
                                                        {"empty gamemode", TestEmptyGamemode},
                                                        {"who comes in", TestVeto},
                                                        {"client rules", TestRules},
                                                        {"into the world and back", TestEntry},
                                                        {"keys", TestKeys},
                                                        {"frozen", TestFrozen},
                                                        {"stats and death", TestLife},
                                                        {"a fight", TestSwing}, {"blows", TestBlows},
                                                        {"riding and a bow", TestRide},
                                                        {"a map's own terrain", TestTerrain},
                                                        {"shaping the terrain", TestShaping},
                                                        {"thousands of files", TestManyFiles}};
    for (const auto& [name, test] : tests) {
        if (argc > 1 && !std::strstr(name, argv[1])) continue;
        std::printf("== %s\n", name);
        const size_t from = g_log.size();
        const int before = g_failures;
        test();
        if (g_failures > before)
            for (size_t i = std::max(from, g_log.size() > 40 ? g_log.size() - 40 : 0); i < g_log.size(); i++)
                std::printf("  log: %s\n", g_log[i].c_str());
        g_log.clear();
    }
    enet_deinitialize();
    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
