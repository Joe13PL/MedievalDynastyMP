// The Lua platform: the sandbox and its limits, resources and the gamemode, events, exports, async, JSON and files.
// Most checks are written in Lua inside test resources (assert); here we see whether they ran through.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../server/core/terrain.h"
#include "../server/scripting/lua_host.h"
#include "../server/server.h"

namespace fs = std::filesystem;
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
bool Logged(const std::string& part) {
    for (const auto& line : g_log)
        if (line.find(part) != std::string::npos) return true;
    return false;
}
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
// A resource of one script. `meta` is what stands in <meta> besides the script, `attributes` those of <meta> itself.
void Make(const std::string& name, const std::string& code, const std::string& meta = "", const std::string& attributes = "autostart=\"false\"") {
    const fs::path folder = g_root / "resources" / name;
    WriteText(folder / "meta.xml", "<meta " + attributes + " >\n<script src=\"main.lua\" />\n" + meta + "\n</meta>\n");
    WriteText(folder / "main.lua", code);
}

struct Platform {
    mdmp::Server server{[](const std::string& s) { g_log.push_back(s); }};
    std::unique_ptr<mdmp::LuaHost> lua;
    mdmp::Client* client = nullptr;
    std::vector<mdmp::ClientEvent> events;
    uint32_t extraTime = 0;  // timers can be driven ahead without waiting

    explicit Platform(mdmp::LuaOptions options = {}) {
        mdmp::ServerConfig config;
        config.port = 0;
        config.identity = "";
        config.bind = "127.0.0.1";
        std::string error;
        CHECK(server.Start(config, &error));
        options.dataDirectory = (g_root / "data").string();
        lua = std::make_unique<mdmp::LuaHost>(server, [](const std::string& s) { g_log.push_back(s); }, options);
        CHECK(lua->StartAll((g_root / "resources").string()) >= 0);
    }
    void Step() {
        server.Poll(1);
        lua->Tick(enet_time_get() + extraTime);
        if (client) {
            client->Poll(0);
            mdmp::ClientEvent e;
            while (client->NextEvent(&e)) events.push_back(std::move(e));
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
    void Advance(uint32_t ms) {
        extraTime += ms;
        Step();
    }
    bool Got(Type type, const std::string& part) const {
        for (const auto& e : events)
            if (e.type == type && (e.text + "|" + e.doc + "|" + e.data).find(part) != std::string::npos) return true;
        return false;
    }
    // Starts the resource and says whether it ran through without any script error.
    bool Clean(const std::string& name) {
        const int before = lua->Errors();
        const bool started = lua->StartResource(name);
        const bool clean = started && lua->Errors() == before;
        if (!clean) {
            std::printf("  resource '%s' did not run cleanly:\n", name.c_str());
            const size_t from = g_log.size() > 6 ? g_log.size() - 6 : 0;
            for (size_t i = from; i < g_log.size(); i++) std::printf("    %s\n", g_log[i].c_str());
        }
        return clean;
    }
};

// Shared by the scripts below: expects an error whose message holds `part`.
const std::string kExpect = R"LUA(
local function refused(part, f, ...)
    local ok, problem = pcall(f, ...)
    assert(not ok, "was allowed: " .. part)
    assert(tostring(problem):find(part, 1, true), "other error: " .. tostring(problem))
end
)LUA";

void TestSandbox() {
    Make("box", kExpect + R"LUA(
for _, name in ipairs({ "io", "package", "require", "load", "loadstring", "dofile", "loadfile", "debug",
                        "collectgarbage" }) do
    assert(_G[name] == nil, name .. " is reachable")
end
for _, name in ipairs({ "execute", "remove", "rename", "getenv", "exit", "tmpname", "setlocale" }) do
    assert(os[name] == nil, "os." .. name .. " is reachable")
end
assert(os.time() > 0 and type(os.date("%Y")) == "string" and os.clock() >= 0)
assert(string.dump == nil)
assert(("x").dump == nil, "string.dump through a string method")
assert(getmetatable("") == "protected", "the string metatable is reachable")
assert(getmetatable(_G) == nil)
assert(getmetatable(exports) == "protected")
assert(_G == _ENV and _G.print == print)
refused("__gc", setmetatable, {}, { __gc = function() end })
refused("protected", setmetatable, exports, {})
-- what could loop for ages inside C is narrowed
local fake = setmetatable({}, { __len = function() return math.maxinteger - 1 end })
refused("__len", table.insert, fake, 1, "x")
refused("__len", table.remove, fake, 1)
refused("too many elements", table.move, {}, 1, math.maxinteger - 1, 2)
local t = { 1, 2, 3 }
table.insert(t, 4)
table.insert(t, 1, 0)
assert(table.remove(t) == 4 and table.remove(t, 1) == 0 and #t == 3)
assert(table.concat(table.move(t, 1, 3, 2), ",") == "1,1,2,3")
assert(select("#", unpack({ 1, 2, 3 })) == 3)
-- the classics still behave
assert(setmetatable({}, { __index = { a = 1 } }).a == 1)
assert(select("#", pcall(function() return 1, 2, 3 end)) == 4)
local ok, message = xpcall(function() error("boom") end, function(m) return "handled " .. m end)
assert(not ok and message:find("handled", 1, true))
local co = coroutine.wrap(function(a) local b = coroutine.yield(a + 1) coroutine.yield(b * 2) end)
assert(co(1) == 2 and co(5) == 10)
local inside = coroutine.create(function() return pcall(coroutine.yield, "through pcall") end)
local resumed, value = coroutine.resume(inside)
assert(resumed and value == "through pcall")
)LUA");
    // what one resource does to its libraries and globals, no other sees
    Make("vandal", R"LUA(
string.format = nil
string.upper = function() return "vandalised" end
table.insert = nil
math.pi = 3
coroutine.resume = nil
os.time = nil
getPlayers = nil
pcall = nil
leak = "global"
_G.other = true
setmetatable(_G, { __index = function() return "trap" end })
)LUA");
    Make("victim", R"LUA(
assert(string.format("%d", 5) == "5")
assert(("a"):upper() == "A" and string.upper("a") == "A")
assert(table.insert and coroutine.resume and os.time and getPlayers and pcall)
assert(math.pi > 3.14)
assert(leak == nil and other == nil and undefined_name == nil)
)LUA");
    Platform p;
    CHECK(p.Clean("box"));
    CHECK(p.Clean("vandal"));
    CHECK(p.Clean("victim"));
}

void TestLimits() {
    const char* const loops[] = {
        "while true do end",
        "while true do pcall(function() while true do end end) end",
        "while true do local co = coroutine.create(function() while true do end end) coroutine.resume(co) end",
        "local f = coroutine.wrap(function() while true do pcall(function() while true do end end) end end) while true do pcall(f) end",
        "while true do xpcall(function() while true do end end, function() while true do end end) end",
        "async(function() while true do pcall(function() while true do end end) end end) while true do end",
        "local function again() while true do pcall(again) end end again()",
        // the message handler of an ordinary error that loops
        "while true do xpcall(error, function() while true do end end, 'x') end",
        // what is left to close when the error unwinds
        "local x <close> = setmetatable({}, { __close = function() while true do end end }) while true do end",
        "local f = coroutine.wrap(function() local x <close> = setmetatable({}, { __close = function() while true do end end }) "
        "while true do end end) while true do pcall(f) end",
    };
    for (size_t i = 0; i < std::size(loops); i++) Make("loop" + std::to_string(i), loops[i]);
    // a coroutine the watchdog ended, closed later, in a run the watchdog is not unwinding
    Make("later", R"LUA(
local stuck = coroutine.create(function()
    local x <close> = setmetatable({}, { __close = function() while true do end end })
    while true do end
end)
setTimer(function() coroutine.resume(stuck) end, 20)
setTimer(function()
    local ok, why = coroutine.close(stuck)
    print("close " .. tostring(ok) .. " " .. tostring(why))
end, 40)
-- closing what ended by itself, waits or never ran works as always
local done = coroutine.create(function() return 1 end)
coroutine.resume(done)
assert(coroutine.close(done) == true and coroutine.close(coroutine.create(print)) == true)
local waiting = coroutine.create(function() coroutine.yield() end)
coroutine.resume(waiting)
assert(coroutine.close(waiting) == true)
local failed = coroutine.create(function() error("oops") end)
assert(coroutine.resume(failed) == false)
local ok, why = coroutine.close(failed)
assert(ok == false and why:find("ended with an error", 1, true), tostring(why))
)LUA");
    Make("fill", "local t = {} for i = 1, 1000000 do t[i] = string.rep('x', 100000) .. i end");
    Make("swallow", R"LUA(
local ok, problem = pcall(function() return string.rep("x", 1 << 30) end)
assert(not ok and tostring(problem):find("memory", 1, true), tostring(problem))
)LUA");
    Make("hoard", "local t = {} while true do local ok = pcall(function() t[#t + 1] = string.rep('y', 1000000) .. #t end) end");
    Make("fine", "assert(1 + 1 == 2) local t = {} for i = 1, 200000 do t[i] = i end assert(#t == 200000)");
    mdmp::LuaOptions options;
    options.watchdogMs = 300;
    options.memoryMB = 48;
    Platform p(options);
    for (size_t i = 0; i < std::size(loops); i++) {
        std::printf("  loop %zu: %s\n", i, loops[i]);
        const size_t lines = g_log.size();
        const auto before = std::chrono::steady_clock::now();
        CHECK(!p.lua->StartResource("loop" + std::to_string(i)));
        const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - before).count();
        CHECK(took >= 250 && took < 3000);
        bool reported = false;
        for (size_t at = lines; at < g_log.size(); at++) reported = reported || g_log[at].find("endless loop") != std::string::npos;
        CHECK(reported);
        if (took >= 3000 || !reported) std::printf("  loop %zu: %lld ms\n", i, static_cast<long long>(took));
    }
    CHECK(p.Clean("later"));
    p.Advance(30);
    p.Advance(30);
    CHECK(Logged("close false a coroutine that ended with an error cannot be closed"));
    CHECK(p.Clean("fine"));
    CHECK(p.lua->StopResource("fine"));
    CHECK(!p.lua->StartResource("fill"));
    CHECK(Logged("not enough memory"));
    CHECK(p.lua->MemoryUsed() < 8 * 1024 * 1024);  // what it filled is free again
    CHECK(p.Clean("swallow"));
    // catching memory errors for ever is still a loop, and the watchdog ends it
    CHECK(!p.lua->StartResource("hoard"));
    CHECK(p.lua->MemoryUsed() < 8 * 1024 * 1024);
    CHECK(p.Clean("fine"));
}

void TestEvents() {
    Make("listen1", R"LUA(
addEvent("shop:buy")
seen = {}
addEventHandler("shop:buy", function(what, list)
    print("l1 " .. what)
    list[1] = "changed by listen1"
    if what == "forbidden" then cancelEvent("not for sale") end
end)
local second
local function first()
    print("first")
    removeEventHandler("chain", second)
end
second = function() print("second must not run") end
addEvent("chain")
addEventHandler("chain", first)
addEventHandler("chain", second)
addEvent("deep")
addEventHandler("deep", function() triggerEvent("deep", nil) end)
)LUA");
    Make("listen2", kExpect + R"LUA(
addEventHandler("shop:buy", function(what, list)
    print("l2 " .. what .. " " .. list[1] .. " cancelled=" .. tostring(wasEventCancelled()) .. " " .. getCancelReason())
end)
local mine = { "original" }
local allowed = triggerEvent("shop:buy", nil, "apple", mine)
assert(allowed == true and mine[1] == "original", "a handler changed the caller's table")
local ok, why = triggerEvent("shop:buy", nil, "forbidden", mine)
assert(ok == false and why == "not for sale", tostring(why))
triggerEvent("chain", nil)
refused("declared", triggerEvent, "never-declared", nil)
refused("event of the server", addEvent, "onPlayerJoin")
refused("declared", triggerEvent, "onPlayerJoin", nil)
refused("cannot be passed", triggerEvent, "shop:buy", nil, "x", { function() end })
refused("contains itself", function() local t = {} t.t = t triggerEvent("shop:buy", nil, "x", t) end)
assert(cancelEvent() == false)  -- nothing to cancel here
)LUA");
    Make("deeper", "triggerEvent('deep', nil)");
    Platform p;
    CHECK(p.Clean("listen1"));
    CHECK(p.Clean("listen2"));
    CHECK(Logged("l1 apple"));
    CHECK(Logged("l2 apple original cancelled=false"));  // its own copy, not what listen1 made of it
    CHECK(Logged("l2 forbidden original cancelled=true not for sale"));
    CHECK(Logged("first"));
    CHECK(!Logged("second must not run"));
    const int errors = p.lua->Errors();
    p.lua->StartResource("deeper");
    CHECK(Logged("too deep"));
    CHECK(p.lua->Errors() > errors && p.lua->Errors() < errors + 40);  // it ends, it does not run away
    // a stopped resource hears nothing any more and its events are gone
    CHECK(p.lua->StopResource("listen1"));
    const int heard = Count("l1 ");
    Make("after", kExpect + "refused('declared', triggerEvent, 'shop:buy', nil, 'pear', {})");
    CHECK(p.Clean("after"));
    CHECK(Count("l1 ") == heard);
}

void TestExportsAndIncludes() {
    Make("lib", R"LUA(
local stock = { apples = 3 }
function add(a, b) return a + b end
function getStock() return stock end
function count() return stock.apples end
function two() return 1, nil, "three" end
function fail() error("the lib says no") end
function bounce(depth) return exports.app:bounceBack(depth + 1) end
function hidden() return "secret" end
print("lib started")
)LUA",
         "<export function=\"add\" /><export function=\"getStock\" /><export function=\"count\" /><export function=\"two\" />"
         "<export function=\"fail\" /><export function=\"bounce\" /><export function=\"missing\" />");
    Make("app", kExpect + R"LUA(
function bounceBack(depth) return exports.lib:bounce(depth) end
assert(exports.lib:add(2, 3) == 5 and exports.lib.add(2, 3) == 5 and call("lib", "add", 1, 1) == 2)
local copy = exports.lib:getStock()
copy.apples = 100
assert(exports.lib:count() == 3, "the caller got the lib's own table")
local a, b, c = exports.lib:two()
assert(a == 1 and b == nil and c == "three")
refused("the lib says no", exports.lib.fail)
refused("does not export", exports.lib.hidden)
refused("no such function", exports.lib.missing)
refused("not running", exports.nothing.add)
refused("cannot be passed", exports.lib.add, function() end, 1)
refused("metatable", exports.lib.add, setmetatable({}, {}), 1)
refused("too deep", exports.lib.bounce, 0)
refused("written", function() exports.x = 1 end)
print("app ran")
)LUA",
         "<include resource=\"lib\" /><export function=\"bounceBack\" />");
    Make("circle1", "", "<include resource=\"circle2\" />");
    Make("circle2", "", "<include resource=\"circle1\" />");
    Make("needsmissing", "", "<include resource=\"nowhere\" />");
    Platform p;
    CHECK(p.Clean("app"));  // lib comes with it
    CHECK(Logged("app ran") && Count("lib started") == 1);
    CHECK(!p.lua->StartResource("lib"));  // it runs already
    CHECK(p.lua->RestartResource("lib"));  // and takes app with it, and back
    CHECK(Count("lib started") == 2 && Count("app ran") == 2);
    CHECK(p.lua->StopResource("lib"));
    CHECK(Logged("'app' needs 'lib': stopping it too"));
    CHECK(!p.lua->StopResource("app"));
    CHECK(!p.lua->StartResource("circle1"));
    CHECK(Logged("circle"));
    CHECK(!p.lua->StartResource("needsmissing"));
}

void TestGamemodeSettingsAndRefresh() {
    fs::remove_all(g_root / "resources");
    const std::string mode = "type=\"gamemode\"";
    Make("rp", kExpect + R"LUA(
assert(get("maxMoney") == 500 and math.type(get("maxMoney")) == "integer", tostring(get("maxMoney")))
assert(get("pvp") == false and get("motd") == "Witaj" and get("rate") == 1.5)
assert(get("startMoney") == 75, "the server.cfg value must win")
assert(get("nothing") == nil)
addEventHandler("onSettingChange", function(name, old, new)
    print("setting " .. name .. " " .. tostring(old) .. " -> " .. tostring(new))
end)
assert(set("maxMoney", 900) == true and get("maxMoney") == 900 and get("rp.maxMoney") == 900)
local ok, why = set("nothing", 1)
assert(ok == false and why:find("no setting", 1, true))
)LUA",
         "<setting name=\"maxMoney\" value=\"500\" /><setting name=\"pvp\" value=\"false\" />"
         "<setting name=\"motd\" value=\"Witaj\" /><setting name=\"rate\" value=\"1.5\" /><setting name=\"startMoney\" value=\"10\" />",
         mode);
    Make("other", "assert(get('rp.maxMoney') == 900)");
    Make("race", "print('race mode')", "", mode);
    Make("grabs", "", "<include resource=\"race\" />");
    {
        Platform p;  // two gamemodes would start: none is picked for the server's owner
        CHECK(p.lua->Gamemode().empty());
        CHECK(Logged("several gamemodes"));
    }
    mdmp::LuaOptions options;
    options.gamemode = "rp";
    options.settings["rp.startMoney"] = "75";
    const int errorsBefore = Count("ERROR");
    Platform p(options);
    CHECK(Count("ERROR") == errorsBefore);
    CHECK(p.lua->Gamemode() == "rp");
    CHECK(Logged("setting maxMoney 500 -> 900"));
    CHECK(p.Clean("other"));
    std::string why;
    CHECK(p.lua->SetSetting("rp.motd", "Czesc", &why));
    CHECK(Logged("setting motd Witaj -> Czesc"));
    CHECK(!p.lua->SetSetting("rp.unknown", "1", &why) && why.find("no setting") != std::string::npos);
    CHECK(!p.lua->StartResource("race"));  // one gamemode at a time
    CHECK(!p.lua->StartResource("grabs"));
    CHECK(p.lua->ChangeGamemode("race"));
    CHECK(p.lua->Gamemode() == "race" && Logged("race mode"));
    CHECK(!p.lua->ChangeGamemode("other"));  // not a gamemode: the running one stays
    CHECK(p.lua->Gamemode() == "race");

    // refresh: what is new, changed and gone
    CHECK(p.lua->Refresh() == "nothing new\n");
    Make("fresh", "print('fresh')");
    CHECK(p.lua->Refresh().find("new: fresh") != std::string::npos);
    WriteText(g_root / "resources" / "race" / "main.lua", "print('race mode, edited and longer')");
    CHECK(p.lua->Refresh().find("changed: race") != std::string::npos);
    fs::remove_all(g_root / "resources" / "fresh");
    CHECK(p.lua->Refresh().find("gone: fresh") != std::string::npos);
    CHECK(p.lua->RestartResource("race") && Logged("edited and longer"));
}

void TestAsync() {
    Make("waits", kExpect + R"LUA(
local promise, resolve = createPromise()
async(function(tag)
    local a, b = await(promise)
    print(tag .. " got " .. a .. b)
    local a2 = await(promise)  -- a settled promise answers at once
    print("again " .. a2)
end, "task")
print("before resolve")
assert(resolve("x", "y") == true)
assert(resolve("late") == false)
local bad, _, reject = createPromise()
async(function()
    local ok, why = pcall(await, bad)
    print("rejected " .. tostring(ok) .. " " .. tostring(why))
end)
reject("no such thing")
refused("inside async", await, createPromise())
refused("a promise", await, 42)
refused("function expected", async, 5)
async(function()
    print("sleeping")
    sleep(60000)
    print("woke up")
    sleep(60000)
    print("woke up twice")
end)
)LUA");
    Make("breaks", "async(function() sleep(1000) local x = nil print(x.field) end) print('still here')");
    Platform p;
    CHECK(p.Clean("waits"));
    CHECK(Logged("task got xy") && Logged("again x"));
    CHECK(Logged("rejected false") && Logged("no such thing"));
    CHECK(Logged("sleeping") && !Logged("woke up"));
    p.Advance(61000);
    CHECK(Logged("woke up") && !Logged("woke up twice"));
    CHECK(p.Clean("breaks"));
    const int errors = p.lua->Errors();
    p.Advance(62000);
    CHECK(Logged("breaks (async)") && p.lua->Errors() == errors + 1);
    // a stopped resource never wakes up again
    CHECK(p.lua->StartResource("waits") == false);
    CHECK(p.lua->RestartResource("waits"));
    CHECK(p.lua->StopResource("waits"));
    const int woke = Count("woke up");
    p.Advance(200000);
    CHECK(Count("woke up") == woke);
}

void TestJsonAndFiles() {
    Make("data", kExpect + R"LUA(
local value = { name = "Żółć", list = { 1, 2.5, true, "a\"b\n" }, deep = { { x = 1 } } }
local back = assert(fromJSON(toJSON(value)))
assert(back.name == "Żółć" and back.list[2] == 2.5 and back.list[3] == true and back.list[4] == "a\"b\n")
assert(back.deep[1].x == 1 and math.type(back.deep[1].x) == "integer")
assert(toJSON({ 1, 2, 3 }) == "[1,2,3]" and toJSON({}) == "{}" and toJSON("x") == '"x"')
assert(fromJSON('"\\u0105 \\ud83d\\ude00"') == "ą \u{1F600}")
assert(fromJSON("true") == true and fromJSON(" [ ] ")[1] == nil)
assert(math.type(fromJSON("12")) == "integer" and math.type(fromJSON("12.0")) == "float")
assert(math.type(fromJSON("1e2")) == "float" and fromJSON("-0.5") == -0.5)
for _, text in ipairs({ "", "{", "[1,]", "{\"a\":1,}", "{'a':1}", "01", "1.", ".5", "+1", "NaN", "1 2", "[1] x",
                        '"\\ud800"', '"\\udc00"', '"\\x41"', '"a\nb"', "tru", "{1:2}",
                        string.rep("[", 200) .. string.rep("]", 200) }) do
    local result, why = fromJSON(text)
    assert(result == nil and type(why) == "string", "accepted: " .. text)
end
refused("cannot hold", toJSON, { f = print })
refused("too deep", function() local t = {} t.t = t toJSON(t) end)

assert(fileExists("accounts/anna.json") == false)
local missing, why = fileRead("accounts/anna.json")
assert(missing == false and type(why) == "string")
assert(fileWrite("accounts/anna.json", toJSON({ money = 5 })))
assert(fileExists("accounts/anna.json"))
assert(fromJSON(fileRead("accounts/anna.json")).money == 5)
assert(fileWrite("accounts/anna.json", "two\0bytes"))
assert(fileRead("accounts/anna.json") == "two\0bytes")
for _, path in ipairs({ "", "../x", "a/../../x", "a/..", "/etc/passwd", "c:/windows/x", "a\\b", "//host/share", "a//b",
                        "a/", "con", "nul.txt", "com1", "lpt9.json", "aux.d/x", ".hidden", "a/.b", "x.", "A.txt", "a b",
                        "x.~new", string.rep("a", 201) }) do
    refused("data folder", fileWrite, path, "x")
    refused("data folder", fileRead, path)
    refused("data folder", fileDelete, path)
end
local ok, tooBig = fileWrite("big.bin", string.rep("x", 5 * 1024 * 1024))
assert(ok == false and tooBig:find("4 MB", 1, true))
assert(fileWrite("keep.txt", "kept"))
assert(fileDelete("accounts/anna.json") and not fileExists("accounts/anna.json"))
assert(fileDelete("accounts/anna.json") == false)
)LUA");
    Make("snoop", "assert(fileExists('keep.txt') == false)");
    Platform p;
    CHECK(p.Clean("data"));
    CHECK(fs::exists(g_root / "data" / "data" / "keep.txt"));
    CHECK(p.Clean("snoop"));  // the same name is another file for another resource
    CHECK(!fs::exists(g_root / "x") && !fs::exists(g_root / "data" / "x"));
}

// Calls made from a coroutine use the coroutine's stack (the old host mixed it up with the main one).
void TestPlayers() {
    fs::remove_all(g_root / "resources");
    Make("who", R"LUA(
local function say(text, player) showUI(player, "ui/say.rml", { modal = false, data = { say = text } }) end
addEventHandler("onPlayerReady", function() showUI(source, "ui/say.rml", { modal = false, data = { say = "hi" } }) end)
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if action == "cmd" then assert(executeCommand(source, values.line)) return end
    if action == "unknown" then assert(not executeCommand(source, "no-such-command")) say("unknown checked", source) return end
    if action == "nest" then
        triggerEvent("nested", nil)
        say("outer source " .. getPlayerName(source), source)
    end
end)
addCommandHandler("co", function(player)
    local report = coroutine.wrap(function()
        local found = 0
        for _, other in ipairs(getPlayers()) do if other == player then found = found + 1 end end
        say("co:" .. getPlayerName(player) .. ":" .. found .. ":" .. tostring(isElement(player)), player)
        showUI(player, "ui/a.rml", { modal = false, data = { players = #getPlayers() } })
        coroutine.yield()
        return true
    end)
    report()
end)
addCommandHandler("later", function(player)
    async(function()
        sleep(50)
        say("later:" .. getPlayerName(player) .. ":" .. #getPlayers(), player)
    end)
end)
addEvent("nested")
addEventHandler("nested", function() print("nested source " .. tostring(source and getPlayerName(source))) end)
-- commands that are taken back, one function at a time or all of a name
local function never() error("a removed command ran") end
local function stays(player) say("stays ran", player) end
addCommandHandler("gone", never)
assert(removeCommandHandler("gone") == true and removeCommandHandler("gone") == false)
addCommandHandler("two", never)
addCommandHandler("two", stays)
assert(removeCommandHandler("two", never) == true and removeCommandHandler("two", never) == false)
addCommandHandler("removed", function(player)
    assert(not executeCommand(player, "gone"))
    assert(executeCommand(player, "two"))
end)
-- a repeating timer that is killed fires no more; a killed or foreign one is not killed twice
local ticks = 0
local ticking
ticking = setTimer(function()
    ticks = ticks + 1
    print("tick " .. ticks)
    if ticks == 2 then assert(killTimer(ticking) == true and killTimer(ticking) == false) end
end, 20, 0)
assert(killTimer(987654) == false)
)LUA",
         "<file src=\"ui/a.rml\" />\n<file src=\"ui/say.rml\" />", "type=\"gamemode\"");
    WriteText(g_root / "resources" / "who" / "ui" / "a.rml", "<rml/>");
    WriteText(g_root / "resources" / "who" / "ui" / "say.rml", "<rml/>");
    Platform p;
    mdmp::Client client(g_root / "cache");
    p.client = &client;
    std::string error;
    CHECK(client.Connect("127.0.0.1", p.server.Port(), "Anna", &error));
    CHECK(p.Until([&] { return client.Joined() && client.AssetsComplete() && p.Got(Type::UiShow, "who:ui/say.rml"); }));
    auto send = [&](const char* action, const std::string& line = "") {
        client.UiEvent("who:ui/say.rml", action, {{"line", line}});
    };
    send("cmd", "/co");
    CHECK(p.Until([&] { return p.Got(Type::UiShow, "co:Anna:1:true"); }));
    CHECK(p.Until([&] { return p.Got(Type::UiShow, "who:ui/a.rml"); }));
    send("cmd", "later");
    CHECK(p.Until([&] { return p.Got(Type::UiShow, "later:Anna:1"); }));
    send("unknown");
    CHECK(p.Until([&] { return p.Got(Type::UiShow, "unknown checked"); }));
    send("nest");
    CHECK(p.Until([&] { return p.Got(Type::UiShow, "outer source Anna"); }));
    send("cmd", "removed");
    CHECK(p.Until([&] { return p.Got(Type::UiShow, "stays ran"); }));
    p.Advance(500);
    CHECK(Logged("tick 2") && !Logged("tick 3"));
    CHECK(Logged("nested source nil"));
    CHECK(p.lua->Errors() == 0);
    client.Disconnect();
    p.client = nullptr;
}

// how the others see a player: the functions, and who is told what when
void TestLooks() {
    // a look that is none cannot be read
    {
        auto reads = [](const mdmp::PlayerLook& look, uint8_t flags = 0xFF) {
            mdmp::Writer w(mdmp::Msg::PlayerLook);
            w.Look(look);
            std::vector<uint8_t> bytes = w.Data();
            if (flags != 0xFF) bytes[1] = flags;
            mdmp::Reader r(bytes.data() + 1, bytes.size() - 1);
            const mdmp::PlayerLook read = r.Look();
            return r.Done() && read == look;
        };
        mdmp::PlayerLook good;
        good.dressed = good.female = true;
        good.parts = {5, 63, 0, mdmp::kNoPart, 1, 2, 3};
        good.held = "Fishing_Spear2";
        good.tag = "Żanna Łęcka";
        good.tagColor = 0xABCDEF;
        good.tagRange = 10000;
        CHECK(reads(good) && reads(mdmp::PlayerLook{}));
        CHECK(!reads(good, 4));
        auto spoiled = [&](const std::function<void(mdmp::PlayerLook&)>& spoil) {
            mdmp::PlayerLook look = good;
            spoil(look);
            return !mdmp::IsLook(look) && !reads(look);
        };
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.parts[2] = 64; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.held = "../Secret"; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.held = std::string(65, 'a'); }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.tag = std::string(65, 'a'); }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.tag = "two\nlines"; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.tagColor = 0x1000000; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.tagRange = -1; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.tagRange = 10001; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.tagRange = std::nanf(""); }));
        // models worn over the body: .glb files among the client files, up to four
        good.worn = {"rp_inventory/models/kirys.glb", "a/b.glb"};
        CHECK(reads(good));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.worn = {"a/b.png"}; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.worn = {"../b.glb"}; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.worn = {"A/b.glb"}; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.worn = {"a/b.glb", "a/c.glb", "a/d.glb", "a/e.glb", "a/f.glb"}; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.worn = {std::string(200, 'a') + ".glb"}; }));
        // the game's clothes: names of its items, none twice, up to six, only on a body dressed in them
        good.outfitted = true;
        CHECK(reads(good));
        good.outfit = {"Shirt_A", "Pants", "SimpleShoes"};
        CHECK(reads(good));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.outfit = {"Shirt A"}; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.outfit = {"Pants", "Pants"}; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.outfit = {"a", "b", "c", "d", "e", "f", "g"}; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.outfitted = false; }));
        // with a face of the game's creator
        good.created = true;
        good.creator.female = true;
        for (size_t i = 0; i < mdmp::kCreatorFieldCount; i++) good.creator.values[i] = mdmp::kCreatorFields[i].most;
        CHECK(reads(good));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.creator.values[0] = 17; }));   // younger than the creator's youngest
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.creator.values[0] = 101; }));
        CHECK(spoiled([](mdmp::PlayerLook& l) { l.creator.values[17] = 11; }));  // an intensity over ten tenths
        CHECK(std::string(mdmp::kCreatorFields[17].name) == "scarsIntensity");
    }
    fs::remove_all(g_root / "resources");
    Make("dress", kExpect + R"LUA(
addEventHandler("onPlayerReady", function()
    setPlayerMovementLimits(source, { check = "off" })
    spawnPlayer(source)
end)
local function dress(p)
    refused("table expected", setPlayerAppearance, p)
    refused("table expected", setPlayerAppearance, p, "female")
    refused("'body'", setPlayerAppearance, p, { body = "dragon" })
    refused("there is no setting 'hands'", setPlayerAppearance, p, { hands = 1 })
    refused("'torso' is a number", setPlayerAppearance, p, { torso = 64 })
    refused("'torso' is a number", setPlayerAppearance, p, { torso = 1.5 })
    refused("'torso' is a number", setPlayerAppearance, p, { torso = "1" })
    refused("'head' is a number", setPlayerAppearance, p, { head = -1 })
    assert(getPlayerAppearance(p) == false)
    assert(setPlayerAppearance(p, { body = "female", head = 3, torso = 2, hat = false }))
    local look = getPlayerAppearance(p)
    assert(look.body == "female" and look.head == 3 and look.torso == 2 and look.hat == nil and look.legs == nil)
    refused("control characters", setPlayerNametag, p, "a\nb")
    refused("control characters", setPlayerNametag, p, string.rep("x", 65))
    refused("#rrggbb", setPlayerNametag, p, "Anna", { color = "red" })
    refused("#rrggbb", setPlayerNametag, p, "Anna", { color = "#12345g" })
    refused("'range'", setPlayerNametag, p, "Anna", { range = -1 })
    refused("'range'", setPlayerNametag, p, "Anna", { range = 10001 })
    refused("there is no setting 'size'", setPlayerNametag, p, "Anna", { size = 1 })
    assert(getPlayerNametag(p) == false)
    assert(setPlayerNametag(p, "Żanna", { color = "#AbCdEf", range = 900 }))
    local text, color, range = getPlayerNametag(p)
    assert(text == "Żanna" and color == "#abcdef" and range == 900)
    refused("a name of an item", setPlayerHeldItem, p, "Stone Axe")
    refused("a name of an item", setPlayerHeldItem, p, "../x")
    refused("a name of an item", setPlayerHeldItem, p, string.rep("a", 65))
    assert(getPlayerHeldItem(p) == false)
    assert(setPlayerHeldItem(p, "StoneAxe") and getPlayerHeldItem(p) == "StoneAxe")
    refused("a name of an item", setPlayerCarry, p, "Log Pile")
    refused("no more than one", setPlayerCarry, p, "log", 0)
    refused("no more than one", setPlayerCarry, p, "log", 2)
    assert(getPlayerCarry(p) == false)
    assert(setPlayerCarry(p, "log"))
    local item, count = getPlayerCarry(p)
    assert(item == "log" and count == 1)
    assert(setPlayerCarry(p, "log", 1))
    item, count = getPlayerCarry(p)
    assert(item == "log" and count == 1)
    assert(setPlayerCarry(p, false) and getPlayerCarry(p) == false)
    refused("an activity of the platform's list", setPlayerActivity, p, "dance")
    refused("an activity of the platform's list", setPlayerActivity, p, "Craft")
    assert(getPlayerActivity(p) == false)
    assert(setPlayerActivity(p, "craft") and getPlayerActivity(p) == "craft")
    assert(setPlayerActivity(p, false) and getPlayerActivity(p) == false)
    refused("table expected", setPlayerClothing, p, "models/a.glb")
    refused("not a .glb <file>", setPlayerClothing, p, { "ui/say.rml" })
    refused("not a .glb <file>", setPlayerClothing, p, { "models/none.glb" })
    refused("not a .glb <file>", setPlayerClothing, p, { "../dress/models/a.glb" })
    refused("not a file name", setPlayerClothing, p, { 5 })
    refused("at most 4", setPlayerClothing, p, { "models/a.glb", "models/a.glb", "models/a.glb", "models/a.glb", "models/a.glb" })
    local worn = getPlayerClothing(p)
    assert(type(worn) == "table" and #worn == 0)
    assert(setPlayerClothing(p, { "models/a.glb" }))
    worn = getPlayerClothing(p)
    assert(#worn == 1 and worn[1] == "dress/models/a.glb")
    refused("table expected", setPlayerOutfit, p, "Shirt_A")
    refused("not a name of an item", setPlayerOutfit, p, { "Shirt A" })
    refused("not a name of an item", setPlayerOutfit, p, { 5 })
    refused("there twice", setPlayerOutfit, p, { "Pants", "Pants" })
    refused("at most 6", setPlayerOutfit, p, { "a", "b", "c", "d", "e", "f", "g" })
    assert(getPlayerOutfit(p) == false)
    assert(setPlayerOutfit(p, {}) and #getPlayerOutfit(p) == 0)
    assert(setPlayerOutfit(p, { "Shirt_A", "Pants" }))
    local outfit = getPlayerOutfit(p)
    assert(#outfit == 2 and outfit[1] == "Shirt_A" and outfit[2] == "Pants")
    print("dressed " .. getPlayerName(p))
end
local function creator(p)
    refused("table expected", setPlayerCreator, p)
    refused("the creator has no 'chin'", setPlayerCreator, p, { chin = 1 })
    refused("'age' is a whole number from 18", setPlayerCreator, p, { age = 17 })
    refused("'hair' is a whole number from 0 to 63", setPlayerCreator, p, { hair = 64 })
    refused("'hair' is a whole number", setPlayerCreator, p, { hair = 1.5 })
    refused("'scarsFlipped' is a whole number from 0 to 1", setPlayerCreator, p, { scarsFlipped = 2 })
    refused("'body'", setPlayerCreator, p, { body = "dragon" })
    refused("a camera of the creator", setPlayerCreator, p, {}, "feet")
    refused("another than the look's", setPlayerAppearance, p, { body = "male", creator = { body = "female" } })
    refused("the creator has no 'torso'", setPlayerAppearance, p, { creator = { torso = 1 } })
    assert(setPlayerAppearance(p, { body = "female", creator = { age = 30, hair = 4, voice = 2 } }))
    local look = getPlayerAppearance(p)
    assert(look.creator.body == "female" and look.creator.age == 30 and look.creator.hair == 4 and
        look.creator.skinColor == 0 and look.creator.voice == 2)
    assert(setPlayerAppearance(p, look))
    assert(setPlayerCreator(p, false))   -- none there is to take away
    assert(setPlayerCreator(p, { body = "female", age = 40, iris = 5, scarsIntensity = 7 }, "eyes"))
    print("creator " .. getPlayerName(p))
end
local function same(p)
    assert(setPlayerHeldItem(p, getPlayerHeldItem(p)) and setPlayerAppearance(p, getPlayerAppearance(p)))
    print("same " .. getPlayerName(p))
end
local function change(p)
    assert(setPlayerHeldItem(p, "SimpleTorch"))
    print("changed " .. getPlayerName(p))
end
local function undress(p)
    assert(setPlayerAppearance(p, false) and setPlayerNametag(p, false) and setPlayerHeldItem(p, false))
    assert(setPlayerClothing(p, false) and #getPlayerClothing(p) == 0)
    assert(setPlayerOutfit(p, false) and getPlayerOutfit(p) == false)
    assert(getPlayerAppearance(p) == false and getPlayerNametag(p) == false and getPlayerHeldItem(p) == false)
    print("undressed " .. getPlayerName(p))
end
addEventHandler("onPlayerSpawn", function() showUI(source, "ui/say.rml", { modal = false }) end)
addEventHandler("onPlayerUIEvent", function(file, action)
    local what = ({ dress = dress, same = same, change = change, undress = undress, creator = creator })[action]
    if what then what(source) end
end)
)LUA",
         "<file src=\"ui/say.rml\" />\n<file src=\"models/a.glb\" />", "type=\"gamemode\"");
    WriteText(g_root / "resources" / "dress" / "ui" / "say.rml", "<rml/>");
    WriteText(g_root / "resources" / "dress" / "models" / "a.glb", "glTF: not read by the server");
    Platform p;
    struct Seeing {
        mdmp::Client client;
        mdmp::MoveState at;
        std::vector<mdmp::ClientEvent> looks, creators, wears;
        std::vector<uint16_t> seen;  // whom snapshots showed
        bool shown = false;
        explicit Seeing(const std::string& name) : client(g_root / ("cache_" + name)) {}
    };
    Seeing anna("anna"), borys("borys");
    std::vector<Seeing*> both;
    uint32_t moved = 0;
    auto step = [&] {
        p.Step();
        const bool move = enet_time_get() - moved >= 40;
        if (move) moved = enet_time_get();
        for (Seeing* s : both) {
            s->client.Poll(0);
            mdmp::ClientEvent e;
            while (s->client.NextEvent(&e)) {
                if (e.type == Type::EnterWorld) s->client.Spawned(e.number);
                if (e.type == Type::UiShow) s->shown = true;
                if (e.type == Type::Look) s->looks.push_back(e);
                if (e.type == Type::Creator) s->creators.push_back(e);
                if (e.type == Type::Wear) s->wears.push_back(e);
                if (e.type == Type::Snapshot)
                    for (const auto& other : e.players) s->seen.push_back(other.id);
            }
            if (move && s->client.Joined()) s->client.Move(s->at, enet_time_get());
        }
    };
    auto until = [&](const std::function<bool()>& done) {
        const uint32_t start = enet_time_get();
        while (enet_time_get() - start < 5000) {
            step();
            if (done()) return true;
        }
        return false;
    };
    auto wait = [&](uint32_t ms) {
        const uint32_t start = enet_time_get();
        while (enet_time_get() - start < ms) step();
    };
    auto join = [&](Seeing& s, const char* nick) {
        std::string error;
        s.shown = false;
        s.looks.clear();
        both.push_back(&s);
        return s.client.Connect("127.0.0.1", p.server.Port(), nick, &error) && until([&] { return s.shown; });
    };
    borys.at.x = 50000;  // further than anybody is shown
    CHECK(join(anna, "Anna"));
    CHECK(join(borys, "Borys"));
    wait(300);
    anna.client.UiEvent("dress:ui/say.rml", "dress", {});
    CHECK(until([&] { return Logged("dressed Anna"); }));
    wait(300);
    // far away: nothing is told of how Anna looks
    CHECK(borys.looks.empty() && anna.looks.empty());
    borys.at.x = 100;
    CHECK(until([&] { return !borys.looks.empty(); }));
    wait(300);
    CHECK(borys.looks.size() == 1 && anna.looks.empty());  // once, and never one's own
    const uint16_t who = p.server.Get(p.server.Players().front())->wireId;
    if (!borys.looks.empty()) {
        const mdmp::PlayerLook& look = borys.looks[0].look;
        CHECK(borys.looks[0].id == who && look.dressed && look.female && look.parts[0] == 3 && look.parts[1] == 2 &&
              look.parts[4] == mdmp::kNoPart && look.parts[2] == mdmp::kNoPart);
        CHECK(look.tag == "Żanna" && look.tagColor == 0xABCDEF && look.tagRange == 900 && look.held == "StoneAxe");
        CHECK(look.worn == std::vector<std::string>{"dress/models/a.glb"});
        CHECK(look.outfitted && look.outfit == (std::vector<std::string>{"Shirt_A", "Pants"}));
    }
    // the own character is told what it wears, once; the other nothing of that
    CHECK(anna.wears.size() == 1 && borys.wears.empty());
    if (!anna.wears.empty()) {
        CHECK(anna.wears[0].look.worn == std::vector<std::string>{"dress/models/a.glb"});
        CHECK(anna.wears[0].look.outfitted && anna.wears[0].look.outfit == (std::vector<std::string>{"Shirt_A", "Pants"}));
    }
    // saying what is already so is no news
    anna.client.UiEvent("dress:ui/say.rml", "same", {});
    CHECK(until([&] { return Logged("same Anna"); }));
    wait(300);
    CHECK(borys.looks.size() == 1);
    // a change is told while seen
    anna.client.UiEvent("dress:ui/say.rml", "change", {});
    CHECK(until([&] { return borys.looks.size() == 2; }));
    CHECK(borys.looks.back().look.held == "SimpleTorch" && borys.looks.back().look.female);
    // a change out of sight is told when seen again
    borys.at.x = 50000;
    wait(400);
    anna.client.UiEvent("dress:ui/say.rml", "undress", {});
    CHECK(until([&] { return Logged("undressed Anna"); }));
    wait(300);
    CHECK(borys.looks.size() == 2);
    borys.at.x = 100;
    CHECK(until([&] { return borys.looks.size() == 3; }));
    CHECK(borys.looks.back().look == mdmp::PlayerLook{});
    CHECK(anna.wears.size() == 2 && anna.wears.back().look.worn.empty() && !anna.wears.back().look.outfitted);
    // who comes anew is told; another dimension sees nothing
    anna.client.UiEvent("dress:ui/say.rml", "dress", {});
    CHECK(until([&] { return borys.looks.size() == 4; }));
    borys.client.Disconnect();
    both.pop_back();
    CHECK(until([&] { return p.server.Players().size() == 1; }));
    CHECK(join(borys, "Borys"));
    CHECK(until([&] { return !borys.looks.empty() && borys.looks.back().look.held == "StoneAxe"; }));
    // the creator: its preview only on the player's own screen; others see the face in the look; it goes with its owner
    anna.client.UiEvent("dress:ui/say.rml", "creator", {});
    CHECK(until([&] { return Logged("creator Anna") && !anna.creators.empty(); }));
    wait(300);
    CHECK(anna.creators.size() == 1 && borys.creators.empty());  // taking away what was not there tells nothing
    if (!anna.creators.empty()) {
        const mdmp::ClientEvent& shown = anna.creators.back();
        CHECK(shown.creatorOn && shown.camera == 3 && shown.creator.female && shown.creator.values[0] == 40 &&
              shown.creator.values[8] == 5 && shown.creator.values[17] == 7 && shown.creator.values[12] == 0);
    }
    CHECK(until([&] { return !borys.looks.empty() && borys.looks.back().look.created; }));
    CHECK(borys.looks.back().look.creator.female && borys.looks.back().look.creator.values[0] == 30 &&
          borys.looks.back().look.creator.values[12] == 4);
    CHECK(p.lua->Errors() == 0);
    CHECK(p.lua->StopResource("dress"));
    CHECK(until([&] { return anna.creators.size() == 2; }));
    CHECK(!anna.creators.empty() && !anna.creators.back().creatorOn);
    anna.client.Disconnect();
    borys.client.Disconnect();
}

// Figures the server moves: seen as players (joined, look, snapshots, left); not among the players; walk and arrival;
// gone with their resource.
void TestNpcs() {
    fs::remove_all(g_root / "resources");
    Make("figures", kExpect + R"LUA(
addEventHandler("onPlayerReady", function()
    setPlayerMovementLimits(source, { check = "off" })
    spawnPlayer(source)
end)
local npc
addEvent("figures:go")
addEventHandler("onPlayerSpawn", function() showUI(source, "ui/say.rml", { modal = false }) end)
addEventHandler("onNpcArrive", function()
    local x, y = getPlayerPosition(source)
    print("npc arrived " .. math.floor(x) .. " " .. math.floor(y))
end)
local function make(p)
    local ok, why = createNpc("", 0, 0, 0)
    assert(ok == false and why:find("name", 1, true))
    assert(createNpc("anna", 0, 0, 0) == false)  -- a player's name, in any case
    assert(createNpc(string.rep("x", 25), 0, 0, 0) == false)
    refused("number expected", createNpc, "Kowal", "x", 0, 0)
    refused("a dimension", createNpc, "Kowal", 0, 0, 0, 0, 70000)
    npc = assert(createNpc("Kowal", 100, 0, 0, 90))
    assert(createNpc("KOWAL", 0, 0, 0) == false)  -- taken by a figure
    assert(isNpc(npc) and not isNpc(p) and isElement(npc))
    assert(getPlayerName(npc) == "Kowal")
    local x, y, z = getPlayerPosition(npc)
    assert(x == 100 and y == 0 and z == 0 and getPlayerRotation(npc) == 90)
    assert(#getNpcs() == 1 and getNpcs()[1] == npc)
    for _, q in ipairs(getPlayers()) do assert(q ~= npc) end
    assert(setPlayerAppearance(npc, { body = "male", torso = 2 }))
    assert(setPlayerNametag(npc, "Kowal Jan", { color = "#c9b27c", range = 900 }))
    assert(setPlayerCarry(npc, "log"))
    assert(setPlayerActivity(npc, "craft"))
    refused("speed", walkNpc, npc, 1, 1, 1, 0)
    refused("speed", walkNpc, npc, 1, 1, 1, 1001)
    assert(walkNpc(npc, 100, 300, 0, 400))
    assert(walkNpc(p, 1, 1, 1) == false and destroyNpc(p) == false and stopNpc(p) == false)
    -- an animal: a picture of the platform's list, alive or dead, and back to a figure
    local doe = assert(createNpc("Sarna", 200, 0, 0))
    refused("an animal", setNpcCreature, doe, "dragon")
    assert(setNpcCreature(p, "doe") == false and getNpcCreature(p) == false and getNpcCreature(doe) == false)
    assert(setPlayerActivity(doe, "craft") and setNpcCreature(doe, "doe") and getPlayerActivity(doe) == false)
    local key, dead = getNpcCreature(doe)
    assert(key == "doe" and dead == false)
    assert(setNpcCreature(doe, "doe", true) and select(2, getNpcCreature(doe)) == true)
    assert(setNpcCreature(doe, false) and getNpcCreature(doe) == false)
    assert(destroyNpc(doe) and setNpcCreature(doe, "boar") == false)
    print("npc made")
end
local function stop()
    assert(stopNpc(npc))
    assert(setNpcPosition(npc, 500, 0, 0))
    local x, _, _ = getPlayerPosition(npc)
    assert(x == 500 and getPlayerRotation(npc) == 90)
    assert(setNpcPosition(npc, 100, 0, 0, 0) and getPlayerRotation(npc) == 0)
    assert(destroyNpc(npc) and not destroyNpc(npc) and not isElement(npc) and #getNpcs() == 0)
    assert(getPlayerName(npc) == false)
    print("npc gone")
end
addEventHandler("onPlayerUIEvent", function(file, action)
    if action == "make" then make(source) elseif action == "stop" then stop() end
end)
)LUA",
         "<file src=\"ui/say.rml\" />", "type=\"gamemode\"");
    WriteText(g_root / "resources" / "figures" / "ui" / "say.rml", "<rml/>");
    Platform p;
    mdmp::Client anna(g_root / "cache_figures"), borys(g_root / "cache_figures_b");
    mdmp::MoveState at;
    at.x = 100;
    std::map<uint16_t, mdmp::PlayerLook> looks;
    std::map<uint16_t, std::string> names;
    std::set<uint16_t> seen, left;
    bool shown = false;
    mdmp::Client* both[] = {&anna, &borys};
    uint32_t moved = 0;
    auto step = [&] {
        p.Step();
        const bool move = enet_time_get() - moved >= 40;
        if (move) moved = enet_time_get();
        for (mdmp::Client* c : both) {
            c->Poll(0);
            mdmp::ClientEvent e;
            while (c->NextEvent(&e)) {
                if (e.type == Type::EnterWorld) c->Spawned(e.number);
                if (e.type == Type::UiShow) shown = true;
                if (c != &borys) continue;
                if (e.type == Type::Look) looks[e.id] = e.look;
                if (e.type == Type::PlayerJoined) names[e.id] = e.text;
                if (e.type == Type::PlayerLeft) left.insert(e.id);
                if (e.type == Type::Snapshot)
                    for (const auto& other : e.players) seen.insert(other.id);
            }
            if (move && c->Joined()) c->Move(at, enet_time_get());
        }
    };
    auto until = [&](const std::function<bool()>& done) {
        const uint32_t start = enet_time_get();
        while (enet_time_get() - start < 5000) {
            step();
            if (done()) return true;
        }
        return false;
    };
    std::string error;
    CHECK(anna.Connect("127.0.0.1", p.server.Port(), "Anna", &error) && until([&] { return shown; }));
    CHECK(borys.Connect("127.0.0.1", p.server.Port(), "Borys", &error));
    CHECK(until([&] { return borys.Joined(); }));
    anna.UiEvent("figures:ui/say.rml", "make", {});
    CHECK(until([&] { return Logged("npc made"); }));
    CHECK(p.server.Npcs().size() == 1 && p.server.Players().size() == 2);
    const mdmp::PlayerId id = p.server.Npcs().front();
    const uint16_t wire = p.server.Get(id)->wireId;
    for (const mdmp::PlayerId player : p.server.Players()) CHECK(p.server.Get(player)->wireId != wire);
    // others hear its name, its look and where it is, as a player's
    CHECK(until([&] { return names.count(wire) && seen.count(wire) && looks.count(wire); }));
    CHECK(names[wire] == "Kowal");
    if (looks.count(wire)) {
        const mdmp::PlayerLook& look = looks[wire];
        CHECK(look.dressed && look.parts[1] == 2 && look.tag == "Kowal Jan" && look.tagRange == 900 && look.carried == "log" &&
              look.activity == "craft");
    }
    // it walks to the end of its way, and the resource that made it hears that
    CHECK(until([&] { return Logged("npc arrived 100 300"); }));
    CHECK(p.server.Get(id)->state.y == 300 && p.server.Get(id)->state.vy == 0);
    // a player who comes later hears of it too
    borys.Disconnect();
    CHECK(until([&] { return p.server.Players().size() == 1; }));
    names.clear();
    looks.clear();
    CHECK(borys.Connect("127.0.0.1", p.server.Port(), "Borys", &error));
    CHECK(until([&] { return names.count(wire) && looks.count(wire); }));
    anna.UiEvent("figures:ui/say.rml", "stop", {});
    CHECK(until([&] { return Logged("npc gone"); }));
    CHECK(until([&] { return left.count(wire) != 0; }));
    CHECK(p.server.Npcs().empty() && p.server.Get(id) == nullptr);
    CHECK(p.lua->Errors() == 0);
    // one that is left standing goes with its resource
    anna.UiEvent("figures:ui/say.rml", "make", {});
    CHECK(until([&] { return Logged("npc made") && p.server.Npcs().size() == 1; }));
    CHECK(p.lua->StopResource("figures"));
    CHECK(p.server.Npcs().empty());
    anna.Disconnect();
    borys.Disconnect();
}

// The ground of the map (server/core/terrain.h): a small grid with a wall that has a gap, made into the file a server reads.
void TestTerrain() {
    fs::remove_all(g_root / "resources");
    constexpr int kW = 40, kH = 30;
    std::vector<int16_t> heights(kW * kH);
    std::vector<uint8_t> flags(kW * kH, mdmp::core::Terrain::kGround);
    for (int y = 0; y < kH; y++)
        for (int x = 0; x < kW; x++) {
            heights[y * kW + x] = static_cast<int16_t>(1000 + x * 10);
            if (x == 0 || y == 0 || x == kW - 1 || y == kH - 1) flags[y * kW + x] |= mdmp::core::Terrain::kEdge;
            if (x == 20 && y <= 24) flags[y * kW + x] |= mdmp::core::Terrain::kBlocked;  // a wall with a gap at y 25 to 28
        }
    {
        const fs::path file = g_root / "data" / "terrain" / "valley.bin";
        fs::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary);
        out << "{\"map\": \"valley\", \"x0\": 0, \"y0\": 0, \"step\": 250, \"width\": 40, \"height\": 30}\n";
        out.write(reinterpret_cast<const char*>(heights.data()), static_cast<std::streamsize>(heights.size() * 2));
        out.write(reinterpret_cast<const char*>(flags.data()), static_cast<std::streamsize>(flags.size()));
    }
    // the same without a server
    mdmp::core::Terrain ground;
    std::string why;
    CHECK(!ground.Ready() && !ground.Load((g_root / "data" / "terrain" / "nothing.bin").string(), &why) && !why.empty());
    CHECK(ground.Load((g_root / "data" / "terrain" / "valley.bin").string(), &why) && ground.Ready());
    float z = 0;
    CHECK(ground.Ground(1000, 1000, &z) && std::fabs(z - 1040) < 0.5f);
    CHECK(ground.Ground(1125, 1000, &z) && std::fabs(z - 1045) < 0.5f);  // between two cells
    CHECK(!ground.Ground(-500, 0, &z) && !ground.Ground(0, 99999, &z));
    CHECK(ground.Walkable(2000, 2500) && !ground.Walkable(5000, 2500) && !ground.Walkable(0, 0) && !ground.Walkable(-5, 2500));
    const auto way = ground.Path(2000, 2500, 8000, 2500, &why);
    CHECK(!way.empty() && way.back().x == 8000 && way.back().y == 2500);
    bool gap = false;
    for (const auto& p : way) gap = gap || p.y >= 6000;
    CHECK(gap);
    why.clear();
    CHECK(ground.Path(2000, 2500, 9999999, 0, &why).empty() && !why.empty());
    // and for scripts
    Make("lay", kExpect + R"LUA(
assert(math.abs(getGroundZ(1000, 1000) - 1040) < 1 and getGroundZ(-500, 0) == false)
assert(isWalkable(2000, 2500) and not isWalkable(5000, 2500))
local path = assert(findPath(2000, 2500, 8000, 2500))
local through = false
for _, p in ipairs(path) do through = through or p.y >= 6000 end
assert(through and path[#path].x == 8000 and path[#path].y == 2500)
local nothing, why = findPath(2000, 2500, 99999999, 0)
assert(nothing == false and type(why) == "string")
refused("number expected", findPath, "x", 0, 0, 0)
addEventHandler("onNpcArrive", function()
    local x, y, z = getPlayerPosition(source)
    print("lay arrived " .. math.floor(x) .. " " .. math.floor(y) .. " " .. math.floor(z))
end)
local npc = assert(createNpc("Kowal", 4000, 5000, 0))
assert(walkNpcTo(npc, 6000, 5000, 1000))
print("lay walking")
)LUA", "", "type=\"gamemode\"");
    Platform p;
    CHECK(Logged("the ground of map valley: 40 x 30 cells"));
    CHECK(p.Until([&] { return Logged("lay walking"); }));
    CHECK(p.lua->Errors() == 0);
    CHECK(p.Until([&] { return Logged("lay arrived 6000 5000 1350"); }, 12000));
    CHECK(p.lua->Errors() == 0);
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_lua_" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(g_root);
    fs::create_directories(g_root / "resources");
    std::printf("== %s\n", "TestSandbox");
    TestSandbox();
    std::printf("== %s\n", "TestLimits");
    TestLimits();
    std::printf("== %s\n", "TestEvents");
    TestEvents();
    std::printf("== %s\n", "TestExportsAndIncludes");
    TestExportsAndIncludes();
    std::printf("== %s\n", "TestGamemodeSettingsAndRefresh");
    TestGamemodeSettingsAndRefresh();
    std::printf("== %s\n", "TestAsync");
    TestAsync();
    std::printf("== %s\n", "TestJsonAndFiles");
    TestJsonAndFiles();
    std::printf("== %s\n", "TestPlayers");
    TestPlayers();
    std::printf("== %s\n", "TestLooks");
    TestLooks();
    std::printf("== %s\n", "TestNpcs");
    TestNpcs();
    std::printf("== %s\n", "TestTerrain");
    TestTerrain();
    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
