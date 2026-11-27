// The world (server/core/world.h): who is told of which places, which uses of them the server lets through to a script
// and which it refuses, zones, dimensions, the world's time, and what is left when a resource stops. The clients are
// the client's own core, without a game; a forged request is one a modified client could send.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../server/core/world.h"
#include "../server/scripting/lua_host.h"
#include "../server/server.h"

namespace fs = std::filesystem;
using mdmp::ClientEvent;
using Type = mdmp::ClientEvent::Type;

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

fs::path g_root;

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}
void MakeResource(const std::string& name, const std::string& code, const std::string& attributes = "autostart=\"false\"") {
    WriteText(g_root / "resources" / name / "meta.xml", "<meta " + attributes + ">\n<script src=\"main.lua\" />\n</meta>\n");
    WriteText(g_root / "resources" / name / "main.lua", code);
}

// ---------------------------------------------------------------- the geometry alone

void TestGeometry() {
    using mdmp::core::World;
    using mdmp::core::WorldObject;
    World w;
    const auto make = [](float x, uint16_t dimension = 0, float show = 1000) {
        WorldObject o;
        o.owner = "a";
        o.x = x;
        o.dimension = dimension;
        o.showRange = show;
        o.label = "x";
        return o;
    };
    const uint32_t a = w.Add(make(0)), b = w.Add(make(900)), c = w.Add(make(1050)), d = w.Add(make(0, 1));
    CHECK(a && b > a && c > b && d > c);
    const auto seen = [&](float x, uint16_t dimension, std::set<uint32_t> had = {}) {
        std::vector<uint32_t> ids;
        for (const auto* o : w.Seen(x, 0, 0, dimension, [&had](uint32_t id) { return had.count(id) != 0; })) ids.push_back(o->id);
        return ids;
    };
    CHECK((seen(0, 0) == std::vector<uint32_t>{a, b}));
    CHECK((seen(0, 0, {c}) == std::vector<uint32_t>{a, b, c}));  // had already: kept a little further
    CHECK(seen(-200, 0, {b}).size() == 2 && seen(-250, 0, {b}).size() == 1);
    CHECK((seen(0, 1) == std::vector<uint32_t>{d}));
    // the nearest kMaxShownObjects of very many
    World many;
    for (int i = 0; i < 300; i++) many.Add(make(static_cast<float>(300 - i)));
    const auto nearest = many.Seen(0, 0, 0, 0, [](uint32_t) { return false; });
    CHECK(nearest.size() == mdmp::kMaxShownObjects && nearest.front()->x == 1 && nearest.back()->x == 64);
    // what cannot be
    for (int kind = 0; kind < 7; kind++) {
        WorldObject o = make(0);
        if (kind == 0) o.x = std::nanf("");
        if (kind == 1) o.z = 2.0e9f;
        if (kind == 2) o.showRange = 20001;
        if (kind == 3) o.useRange = mdmp::kMaxUseRange + 1;
        if (kind == 4) o.useRange = -1;
        if (kind == 5) o.label = std::string(65, 'a');
        if (kind == 6) o.prompt = "two\nlines";
        CHECK(!w.Add(o));
    }
    CHECK(!w.Remove("b", a) && w.Remove("a", a) && !w.Remove("a", a) && !w.Find(a) && w.Find(b));
    w.RemoveOwner("a");
    CHECK(!w.Objects());

    mdmp::core::Zone zone{0, "a", 0, 0, 0, 100, -1};
    CHECK(zone.Holds(60, 80, 0, 5) && !zone.Holds(60, 80, 1, 5));
    zone.dimension = 2;
    CHECK(zone.Holds(0, 0, 0, 2) && !zone.Holds(0, 0, 0, 0));
    CHECK(!w.AddZone({0, "a", 0, 0, 0, 0, -1}) && !w.AddZone({0, "a", 0, 0, 0, 10, 70000}));

    mdmp::core::Clock clock;
    CHECK(!clock.On() && !clock.Set("a", 86400, 0, 0) && !clock.Set("a", -1, 0, 0) && !clock.Set("a", 0, 4000, 0));
    CHECK(clock.Set("a", 86390, 10, 1000) && clock.At(1000) == 86390 && clock.At(2000) == 0 && clock.At(4000) == 20);
    const uint32_t revision = clock.Revision();
    clock.RemoveOwner("b");
    CHECK(clock.On() && clock.Revision() == revision);
    clock.RemoveOwner("a");
    CHECK(!clock.On() && clock.Revision() != revision);
}

// ---------------------------------------------------------------- a server, scripts and clients

struct Player {
    mdmp::Client client;
    std::vector<ClientEvent> events;
    mdmp::MoveState at;
    bool moving = true;
    int corrections = 0;
    std::map<uint32_t, mdmp::WorldPlace> places;  // what the client has been told of
    std::set<uint16_t> others;                   // who the latest snapshots showed
    explicit Player(const std::string& name) : client(g_root / "clients" / name / "cache", g_root / "clients" / name / "known.txt") {}
    void Drain() {
        client.Poll(0);
        ClientEvent e;
        while (client.NextEvent(&e)) {
            if (e.type == Type::Policy) client.AckPolicy(e.number);
            if (e.type == Type::EnterWorld) client.Spawned(e.number);
            if (e.type == Type::Correct) corrections++;
            if (e.type == Type::ObjectAdd) places[e.object.id] = e.object;
            if (e.type == Type::ObjectRemove) places.erase(e.object.id);
            if (e.type == Type::Snapshot)
                for (const auto& p : e.players) others.insert(p.id);
            if (e.type != Type::Snapshot) events.push_back(std::move(e));
        }
    }
    uint32_t Place(const std::string& label) const {
        for (const auto& [id, place] : places)
            if (place.label == label) return id;
        return 0;
    }
    const ClientEvent* Last(Type type) const {
        for (size_t i = events.size(); i-- > 0;)
            if (events[i].type == type) return &events[i];
        return nullptr;
    }
};

struct World {
    mdmp::Server server{[](const std::string& s) { g_log.push_back(s); }};
    std::unique_ptr<mdmp::LuaHost> lua;
    std::vector<Player*> players;
    uint32_t moved = 0;
    explicit World(mdmp::core::MoveMode movement = mdmp::core::MoveMode::Off) {
        mdmp::ServerConfig config;
        config.port = 0;
        config.bind = "127.0.0.1";
        config.identity = "";
        config.movement = movement;
        std::string error;
        CHECK(server.Start(config, &error));
        mdmp::LuaOptions options;
        options.dataDirectory = (g_root / "data").string();
        lua = std::make_unique<mdmp::LuaHost>(server, [](const std::string& s) { g_log.push_back(s); }, options);
        lua->StartAll((g_root / "resources").string());
    }
    ~World() {
        lua->StopAll();
        server.Poll(0);
        server.Stop();
        for (Player* p : players) p->client.Disconnect();
    }
    void Step() {
        server.Poll(1);
        lua->Tick(enet_time_get());
        const bool move = enet_time_get() - moved >= 40;
        if (move) moved = enet_time_get();
        for (Player* p : players) {
            p->Drain();
            if (move && p->client.Joined() && p->moving) p->client.Move(p->at, enet_time_get());
        }
    }
    bool Until(const std::function<bool()>& done, uint32_t ms = 5000) {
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
    bool Join(Player& p, const std::string& nick) {
        std::string error;
        players.push_back(&p);
        return p.client.Connect("127.0.0.1", server.Port(), nick, &error) && Until([&] { return p.client.Joined(); });
    }
    const mdmp::Player* Named(const std::string& nick) {
        for (auto id : server.Players())
            if (server.Get(id)->name == nick) return server.Get(id);
        return nullptr;
    }
};

// The gamemode lets everybody in and puts them at the origin; "places" makes places and zones and writes down what it
// hears of them; "other" is another resource that must not hear of them.
const char* const kGame = R"LUA(
addEventHandler("onPlayerReady", function() spawnPlayer(source, { x = 0, y = 0, z = 0, yaw = 0 }) end)
)LUA";

const char* const kPlaces = R"LUA(
local well = createWorldObject(500, 0, 0, { label = "well", prompt = "Drink", useRange = 200, showRange = 1000 })
local sign = createWorldObject(300, 0, 0, { label = "sign", showRange = 1000 })
local far = createWorldObject(5000, 0, 0, { label = "far", prompt = "Take", showRange = 1000 })
local other = createWorldObject(500, 0, 0, { label = "other", prompt = "Take", dimension = 7, showRange = 1000 })
local square = createZone(1000, 0, 0, 300)
local cellar = createZone(500, 0, 0, 300, { dimension = 7 })
assert(well and sign and far and other and square and cellar)
local names = { [well] = "well", [sign] = "sign", [far] = "far", [other] = "other" }
addEventHandler("onPlayerInteract", function(object)
    outputServerLog("touched " .. getPlayerName(source) .. " " .. (names[object] or "?" .. object))
end)
addEventHandler("onPlayerEnterZone", function(zone)
    outputServerLog("in " .. getPlayerName(source) .. " " .. (zone == square and "square" or "cellar"))
    assert(isPlayerInZone(source, zone))
end)
addEventHandler("onPlayerLeaveZone", function(zone)
    outputServerLog("out " .. getPlayerName(source) .. " " .. (zone == square and "square" or "cellar"))
    assert(not isPlayerInZone(source, zone))
end)
addCommandHandler("drop", function() assert(destroyWorldObject(well)) assert(not destroyWorldObject(well)) end)
addCommandHandler("dimension", function(player, _, number) assert(setPlayerDimension(player, tonumber(number))) end)
addCommandHandler("where", function(player) outputServerLog("dimension " .. getPlayerDimension(player)) end)
)LUA";

const char* const kOther = R"LUA(
addEventHandler("onPlayerInteract", function() outputServerLog("other heard a use") end)
addEventHandler("onPlayerEnterZone", function() outputServerLog("other heard a zone") end)
addCommandHandler("steal", function()
    -- another resource's places are not its to destroy
    for id = 1, 20 do assert(not destroyWorldObject(id)) assert(not destroyZone(id)) end
    outputServerLog("nothing to steal")
end)
)LUA";

const char* const kBadCalls = R"LUA(
local function refused(part, f, ...)
    local ok, problem = pcall(f, ...)
    assert(not ok, "was allowed: " .. part)
    assert(tostring(problem):find(part, 1, true), "other error: " .. tostring(problem))
end
refused("a coordinate", createWorldObject, 0 / 0, 0, 0)
refused("a coordinate", createWorldObject, 0, 1e12, 0)
refused("there is no setting 'lable'", createWorldObject, 0, 0, 0, { lable = "x" })
refused("'label' is a text", createWorldObject, 0, 0, 0, { label = 5 })
refused("'prompt' is a text without", createWorldObject, 0, 0, 0, { prompt = "a\nb" })
refused("'useRange' is from 0", createWorldObject, 0, 0, 0, { useRange = 5000 })
refused("'showRange' is from 0", createWorldObject, 0, 0, 0, { showRange = -1 })
refused("a dimension", createWorldObject, 0, 0, 0, { dimension = 70000 })
refused("a radius above 0", createZone, 0, 0, 0, 0)
refused("there is no setting 'size'", createZone, 0, 0, 0, 5, { size = 1 })
refused("an hour from 0", setWorldTime, 24, 0)
refused("a minute from 0", setWorldTime, 1, 60)
refused("real minutes", setWorldTime, 1, 1, -1)
refused("real minutes", setWorldTime, 1, 1, 0.01)
assert(destroyWorldObject(-1) == false and destroyWorldObject(1 << 40) == false)
assert(getWorldTime() == false)
outputServerLog("bad calls refused")
)LUA";

const char* const kTime = R"LUA(
assert(setWorldTime(23, 59, 1))   -- a day in a minute: 24 game minutes a second
local hour, minute, length = getWorldTime()
assert(hour == 23 and minute == 59 and math.abs(length - 1) < 1e-9, hour .. ":" .. minute .. " " .. length)
setTimer(function()
    local h = getWorldTime()
    outputServerLog("later it is " .. h)
    assert(setWorldTime(12, 30))   -- the pace stays
    local _, _, length = getWorldTime()
    outputServerLog("pace " .. length)
end, 1000, 1)
addCommandHandler("stand", function() assert(setWorldTime(6, 0, 0)) end)
)LUA";

// Uses `object` and waits a moment: how many uses the scripts heard of, in all.
int Use(World& w, Player& p, uint32_t object, uint32_t ms = 150) {
    p.client.Interact(object);
    w.For(ms);
    return Count("touched ");
}

void TestUses() {
    World w;
    CHECK(w.lua->StartResource("places") && w.lua->StartResource("other"));
    Player ala("ala"), olek("olek");
    ala.at.x = 0;
    CHECK(w.Join(ala, "Ala"));
    CHECK(w.Until([&] { return ala.places.size() == 2; }));  // the well and the sign; not the far one, not dimension 7
    const uint32_t well = ala.Place("well"), sign = ala.Place("sign");
    CHECK(well && sign && !ala.Place("far") && !ala.Place("other"));
    CHECK(ala.places[well].useRange == 200 && ala.places[well].prompt == "Drink" && ala.places[well].x == 500);
    CHECK(ala.places[sign].useRange == 0 && ala.places[sign].prompt.empty());

    // ---- too far: 500 away from a place used from 200 (and a hundred more for a game that is a little ahead) ----
    CHECK(Use(w, ala, well) == 0 && Count("refused (too far)") == 1);
    ala.at.x = 190;
    w.For(400);
    CHECK(Use(w, ala, well) == 0);  // 310 away: still too far
    ala.at.x = 210;
    w.For(400);
    CHECK(Use(w, ala, well) == 1 && Count("touched Ala well") == 1);  // 290: within
    // ---- again at once: only one counts ----
    ala.at.x = 500;
    w.For(600);
    for (int i = 0; i < 4; i++) ala.client.Interact(well);
    w.For(200);
    CHECK(Count("touched Ala well") == 2);
    w.For(600);
    CHECK(Use(w, ala, well) == 3);
    // ---- a flood: the limit on uses lets only so many through, whatever they are about ----
    w.For(2500);
    const int before = Count("touched ");
    for (int i = 0; i < 100; i++) ala.client.Interact(well);
    w.For(300);
    CHECK(Count("touched ") == before + 1);
    w.For(2500);

    // ---- forged: what the player was not told of, what is not there, what cannot be used ----
    const uint32_t distant = well + 2, elsewhere = well + 3;  // ids go up in the order the script made them
    const int used = Count("touched ");
    CHECK(Use(w, ala, 0) == used && Use(w, ala, 999999) == used && Use(w, ala, distant) == used);
    CHECK(Use(w, ala, elsewhere) == used);  // at the same spot, in another dimension
    ala.at.x = 300;
    w.For(400);
    CHECK(Use(w, ala, sign) == used);
    CHECK(w.lua->Errors() == 0);

    // ---- the dead use nothing and are told of nothing ----
    ala.at.x = 500;
    w.For(400);
    CHECK(w.server.Kill(w.Named("Ala")->serial, "test"));
    CHECK(w.Until([&] { return ala.places.empty(); }));
    CHECK(Use(w, ala, well) == used);
    CHECK(w.server.Spawn(w.Named("Ala")->serial, {{}, true, 500, 0, 0, 0}));
    CHECK(w.Until([&] { return ala.Place("well") == well; }));
    w.For(300);
    CHECK(Use(w, ala, well) == used + 1);
    w.For(600);

    // ---- dimensions: what is told, who is seen ----
    CHECK(w.Join(olek, "Olek"));
    CHECK(w.Until([&] { return !ala.others.empty() && !olek.others.empty(); }));
    CHECK(w.server.SetDimension(w.Named("Ala")->serial, 7));
    CHECK(w.Until([&] { return ala.Place("other") != 0; }));
    CHECK(!ala.Place("well") && !ala.Place("sign") && olek.Place("sign"));
    ala.others.clear();
    olek.others.clear();
    w.For(600);
    CHECK(ala.others.empty() && olek.others.empty());
    CHECK(Use(w, ala, well) == used + 1);  // the well of dimension 0, which the player had a moment ago
    CHECK(Use(w, ala, elsewhere) == used + 2 && Count("touched Ala other") == 1);
    CHECK(w.server.SetDimension(w.Named("Ala")->serial, 0));
    CHECK(w.Until([&] { return !ala.others.empty() && ala.Place("well") != 0; }));

    // ---- zones: only their own resource hears; each in and out once ----
    CHECK(Count("in Ala cellar") == 1 && Count("out Ala cellar") == 1);  // in dimension 7, at 500: in the cellar
    CHECK(Count("in Ala square") == 0);
    ala.at.x = 800;
    CHECK(w.Until([&] { return Count("in Ala square") == 1; }));
    w.For(600);
    CHECK(Count("in Ala square") == 1);
    ala.at.x = 1400;
    CHECK(w.Until([&] { return Count("out Ala square") == 1; }));
    CHECK(Count("other heard") == 0);

    // ---- what the player's game says it is nowhere: no uses, no zones ----
    ala.at.x = 500;
    w.For(500);
    ala.at.flags = mdmp::kMoveNotInWorld;
    CHECK(w.Until([&] { return ala.places.empty(); }));
    CHECK(Use(w, ala, well) == used + 2);
    ala.at.flags = 0;
    CHECK(w.Until([&] { return ala.Place("well") == well; }));

    // ---- destroyed, and gone with its resource ----
    CHECK(w.lua->StopResource("places"));
    CHECK(w.Until([&] { return ala.places.empty() && olek.places.empty(); }));
    CHECK(Use(w, ala, well) == used + 2);
    CHECK(w.lua->StartResource("places"));
    CHECK(w.Until([&] { return ala.Place("well") != 0; }));
    CHECK(ala.Place("well") != well);  // an id is never used again
    CHECK(Use(w, ala, well) == used + 2);
    CHECK(Count("refused (") >= 1 && Count("refused (") <= 3);  // written down at most once a minute for each player
    CHECK(w.lua->Errors() == 0);
}

// While the movement is being corrected, where the player is is not to be trusted.
void TestWhileCorrected() {
    World w(mdmp::core::MoveMode::Enforce);
    CHECK(w.lua->StartResource("places"));
    Player runner("runner");
    runner.at.x = 0;
    CHECK(w.Join(runner, "Runner"));
    CHECK(w.Until([&] { return runner.Place("well") != 0; }));
    const uint32_t well = runner.Place("well");
    const int used = Count("touched ");
    // a teleport next to the well: refused, put back, and a use from there is a use from where it is not
    runner.at.x = 3000;
    CHECK(w.Until([&] { return runner.corrections >= 1; }));
    runner.at.x = 500;
    CHECK(Use(w, runner, well) == used);
    w.For(200);
    CHECK(Use(w, runner, well) == used && Count("Runner well") == 0);
    CHECK(w.lua->Errors() == 0);
}

void TestStealingAndBadCalls() {
    World w;
    CHECK(w.lua->StartResource("places") && w.lua->StartResource("other"));
    Player ala("ala3");
    CHECK(w.Join(ala, "Ala"));
    CHECK(w.Until([&] { return ala.Place("well") != 0; }));
    const int errors = w.lua->Errors();
    CHECK(w.lua->StartResource("bad"));
    CHECK(Count("bad calls refused") == 1 && w.lua->Errors() == errors);
    CHECK(w.lua->RestartResource("other"));
    CHECK(w.lua->Errors() == errors);
}

void TestTimeOfDay() {
    World w;
    Player ala("ala4");
    CHECK(w.Join(ala, "Ala"));
    w.For(500);
    CHECK(!ala.Last(Type::Clock));  // nobody keeps the time: each game its own
    CHECK(w.lua->StartResource("time"));
    CHECK(w.Until([&] { return ala.Last(Type::Clock) != nullptr; }));
    const ClientEvent* told = ala.Last(Type::Clock);
    CHECK(told && told->clockOn && told->seconds >= 23 * 3600 + 59 * 60 && std::fabs(told->rate - 1440) < 0.01f);
    CHECK(w.Until([&] { return Count("pace ") == 1; }, 4000));
    CHECK(Count("later it is 0") == 1);  // a day in a minute: midnight has passed after a second
    CHECK(w.Until([&] {
        const ClientEvent* e = ala.Last(Type::Clock);
        return e && e->seconds >= 12.5f * 3600 && e->seconds < 13 * 3600;
    }));
    // somebody who comes later is told at once
    Player late("late4");
    CHECK(w.Join(late, "Late"));
    CHECK(w.Until([&] { return late.Last(Type::Clock) && late.Last(Type::Clock)->clockOn; }, 1000));
    CHECK(w.lua->StopResource("time"));
    CHECK(w.Until([&] {
        return ala.Last(Type::Clock) && !ala.Last(Type::Clock)->clockOn && late.Last(Type::Clock) &&
               !late.Last(Type::Clock)->clockOn;
    }));
    CHECK(w.lua->Errors() == 0);
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_world_" + std::to_string(enet_time_get()) + "_" +
                                          std::to_string(reinterpret_cast<uintptr_t>(&g_checks)));
    fs::remove_all(g_root);
    MakeResource("game", kGame, "type=\"gamemode\"");
    MakeResource("places", kPlaces);
    MakeResource("other", kOther);
    MakeResource("bad", kBadCalls);
    MakeResource("time", kTime);
    enet_initialize();
    const std::pair<const char*, void (*)()> tests[] = {{"geometry and the clock", TestGeometry},
                                                        {"uses, forged ones too", TestUses},
                                                        {"while corrected", TestWhileCorrected},
                                                        {"other resources and bad calls", TestStealingAndBadCalls},
                                                        {"the time of day", TestTimeOfDay}};
    for (const auto& [name, test] : tests) {
        std::printf("== %s\n", name);
        const size_t from = g_log.size();
        const int before = g_failures;
        test();
        if (g_failures > before)
            for (size_t i = std::max(from, g_log.size() > 30 ? g_log.size() - 30 : 0); i < g_log.size(); i++)
                std::printf("  log: %s\n", g_log[i].c_str());
    }
    enet_deinitialize();
    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
