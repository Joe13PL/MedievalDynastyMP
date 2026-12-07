// The Roleplay gamemode is the example of everything the platform offers: every function and every event of it is used
// by a resource of the gamemode (rp, rp_*), or is on the short list below with the reason why not. The functions are
// asked of the sandbox itself, so that a new one cannot be forgotten; what is on the list and used after all is
// reported too, so that the list stays short and true. The definitions for creators' editors (sdk/library/mdmp.lua)
// have to name the same functions and events.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../server/scripting/lua_host.h"
#include "../server/server.h"

namespace fs = std::filesystem;

namespace {

int g_checks = 0, g_failures = 0;
void Check(bool ok, const std::string& what) {
    g_checks++;
    if (ok) return;
    g_failures++;
    std::printf("FAILED: %s\n", what.c_str());
}

// ---- not used by rp, and why. Each of these is tried by a test of the platform (test_lua, test_join, test_accounts,
// test_world, test_movement). ----
const std::map<std::string, std::string> kNotByRp = {
    {"call", "rp writes exports.name:function(), which is the same call and reads better"},
    {"dbBatchAwait", "rp's batches are answered in callbacks"},
    {"dbMigrateAwait", "rp makes its tables as it starts; the questions after dbMigrate wait their turn by themselves"},
    {"destroyZone", "rp's zones live as long as their resource, and go when it stops"},
    {"destroyNpc", "rp_npc's villagers live as long as their resource, and go when it stops"},
    {"getNpcs", "rp_npc keeps its own villagers"},
    {"findPath", "rp_npc's villagers find their way with walkNpcTo; findPath is for scripts that want the places themselves"},
    {"isNpc", "rp_npc keeps its own villagers"},
    {"setNpcPosition", "rp_npc's villagers start at their route's first point (createNpc) and walk from there"},
    {"stopNpc", "rp_npc's villagers walk on and wait with timers"},
    {"fileDelete", "rp keeps everything in the database"},
    {"fileWrite", "rp keeps everything in the database"},
    {"getCancelReason", "for listeners that care what others refused; rp has one that refuses (the mute)"},
    {"wasEventCancelled", "for listeners that care what others refused; rp has one that refuses (the mute)"},
    {"getPlayerAppearance", "rp_characters keeps how its characters look itself"},
    {"getPlayerNametag", "rp_characters keeps the name over the head itself; rp_factions only gives its colour"},
    {"getPlayerHeldItem", "rp_inventory keeps what it put into the hand itself"},
    {"getPlayerCarry", "rp_inventory keeps what it put on the shoulder itself"},
    {"getPlayerClothing", "rp_inventory keeps what is worn itself"},
    {"getPlayerOutfit", "rp_inventory keeps what the body shows itself"},
    {"getPlayerWeapon", "rp_combat arms players itself, from what rp_inventory says is in the hand"},
    {"isPlayerGuarding", "rp_combat hears whether a hit was blocked with the hit (onPlayerSwing)"},
    {"getPlayerFeatures", "rp_policy knows what it turned on"},
    {"getPlayerMovementLimits", "rp_policy sets the limits, and nothing asks for them"},
    {"getResourceName", "each resource of rp knows its own name"},
    {"logoutPlayer", "in rp leaving the account means leaving the server (rp_characters)"},
    {"removeCommandHandler", "rp's commands live as long as their resource"},
    {"removeEventHandler", "rp's handlers live as long as their resource"},
    {"set", "rp's settings are the operator's: no script changes them"},
    {"sleep", "rp waits with timers"},
    {"onPlayerAuthRequest", "in the example anybody may make an account and log in"},
    {"onPlayerRegister", "after registering comes onPlayerLogin, and rp acts on that"},
};

std::string ReadAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// every function a script finds in its sandbox that is not Lua's own
std::vector<std::string> PlatformFunctions(const fs::path& root) {
    const fs::path probe = root / "probe";
    fs::create_directories(probe);
    std::ofstream(probe / "meta.xml") << "<meta type=\"gamemode\"><script src=\"main.lua\" /></meta>";
    std::ofstream(probe / "main.lua") << R"LUA(
local lua = {}
for _, name in ipairs({ "assert", "error", "getmetatable", "ipairs", "next", "pairs", "rawequal", "rawget", "rawlen",
    "rawset", "select", "tonumber", "tostring", "type", "pcall", "xpcall", "setmetatable", "unpack" }) do
    lua[name] = true
end
for name, value in pairs(_G) do
    if type(value) == "function" and not lua[name] then outputServerLog("function " .. name) end
end
)LUA";
    std::vector<std::string> lines, out;
    mdmp::Server server{[](const std::string&) {}};
    mdmp::ServerConfig config;
    config.port = 0;
    config.bind = "127.0.0.1";
    config.identity = "";
    std::string error;
    Check(server.Start(config, &error), "the server starts: " + error);
    {
        mdmp::LuaOptions options;
        options.dataDirectory = (root / "data").string();
        mdmp::LuaHost lua(server, [&lines](const std::string& s) { lines.push_back(s); }, options);
        lua.StartAll(root.string());
        Check(lua.Errors() == 0, "the probe runs");
    }
    server.Stop();
    for (const auto& line : lines) {
        const std::string mark = "[probe] function ";
        const size_t at = line.find(mark);
        if (at != std::string::npos) out.push_back(line.substr(at + mark.size()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

// the platform's events, from where the server names them (server/scripting/lua_host.cpp)
std::vector<std::string> PlatformEvents() {
    const std::string source = ReadAll(fs::path(MDMP_SOURCE_DIR) / "server" / "scripting" / "lua_host.cpp");
    const size_t from = source.find("kEvents[] = {");
    const size_t to = source.find("};", from);
    std::vector<std::string> out;
    for (size_t at = source.find('"', from); from != std::string::npos && at != std::string::npos && at < to;
         at = source.find('"', at + 1)) {
        const size_t end = source.find('"', at + 1);
        out.push_back(source.substr(at + 1, end - at - 1));
        at = end;
    }
    return out;
}

// Lua without its comments; texts are kept in `texts` and left as "" in the code, so that a name in a text or a
// comment does not count as a use.
std::string Code(const std::string& source, std::vector<std::string>* texts) {
    std::string code;
    for (size_t i = 0; i < source.size();) {
        if (source.compare(i, 2, "--") == 0) {
            if (source.compare(i, 4, "--[[") == 0) {
                const size_t end = source.find("]]", i + 4);
                i = end == std::string::npos ? source.size() : end + 2;
            } else {
                const size_t end = source.find('\n', i);
                i = end == std::string::npos ? source.size() : end;
            }
        } else if (source.compare(i, 2, "[[") == 0) {
            const size_t end = source.find("]]", i + 2);
            i = end == std::string::npos ? source.size() : end + 2;
            code += "\"\"";
        } else if (source[i] == '"' || source[i] == '\'') {
            size_t end = i + 1;
            while (end < source.size() && source[end] != source[i]) end += source[end] == '\\' ? 2 : 1;
            texts->push_back(source.substr(i + 1, end - i - 1));
            code += "\"\"";
            i = end + 1;
        } else {
            code += source[i++];
        }
    }
    return code;
}

bool NamePart(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// whether the code uses the global `name`: not a field or method of something (exports.x:name), not a function of its
// own of that name
bool Uses(const std::string& code, const std::string& name) {
    for (size_t at = code.find(name); at != std::string::npos; at = code.find(name, at + 1)) {
        const char before = at ? code[at - 1] : ' ';
        const size_t after = at + name.size();
        if (NamePart(before) || before == '.' || before == ':') continue;
        if (after < code.size() && NamePart(code[after])) continue;
        if (at >= 9 && code.compare(at - 9, 9, "function ") == 0) continue;
        return true;
    }
    return false;
}

// what the definitions for editors declare: "function name(" lines and the events of the alias mdmp.Event
void CheckDefinitions(const std::vector<std::string>& functions, const std::vector<std::string>& events) {
    const std::string text = ReadAll(fs::path(MDMP_SOURCE_DIR) / "sdk" / "library" / "mdmp.lua");
    Check(!text.empty(), "sdk/library/mdmp.lua is read");
    std::set<std::string> declared, said;
    bool inEvents = false;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("function ", 0) == 0) declared.insert(line.substr(9, line.find('(') - 9));
        if (line.rfind("---@alias mdmp.Event", 0) == 0) {
            inEvents = true;
        } else if (inEvents && line.rfind("---| \"", 0) == 0) {
            said.insert(line.substr(6, line.find('"', 6) - 6));
        } else {
            inEvents = false;
        }
    }
    for (const auto& name : functions) Check(declared.count(name) != 0, name + " is missing in sdk/library/mdmp.lua");
    for (const auto& name : declared)
        Check(std::find(functions.begin(), functions.end(), name) != functions.end(),
              name + " is in sdk/library/mdmp.lua, but the server has no such function");
    for (const auto& name : events) Check(said.count(name) != 0, name + " is missing in the events of sdk/library/mdmp.lua");
    for (const auto& name : said)
        Check(std::find(events.begin(), events.end(), name) != events.end(),
              name + " is among the events of sdk/library/mdmp.lua, but the server has no such event");
    Check(text.find("\nexports = nil") != std::string::npos, "sdk/library/mdmp.lua declares exports");
    std::printf("sdk/library/mdmp.lua: %zu functions and %zu events\n", declared.size(), said.size());
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    enet_initialize();
    const fs::path root = fs::temp_directory_path() / ("mdmp_coverage_" + std::to_string(enet_time_get()));
    fs::remove_all(root);
    const std::vector<std::string> functions = PlatformFunctions(root);
    const std::vector<std::string> events = PlatformEvents();
    // what the platform has is large: an empty or half list means the probe or the reading went wrong
    Check(functions.size() > 80, "the sandbox's functions are found: " + std::to_string(functions.size()));
    Check(events.size() >= 19, "the platform's events are found: " + std::to_string(events.size()));
    CheckDefinitions(functions, events);

    // ---- the gamemode ----
    std::string code;
    std::set<std::string> handled;
    int files = 0;
    for (const auto& resource : fs::directory_iterator(fs::path(MDMP_SOURCE_DIR) / "server" / "resources")) {
        const std::string name = resource.path().filename().string();
        if (name != "rp" && name.rfind("rp_", 0) != 0) continue;
        for (const auto& entry : fs::recursive_directory_iterator(resource.path())) {
            if (entry.path().extension() != ".lua") continue;
            std::vector<std::string> texts;
            const std::string source = ReadAll(entry.path());
            code += Code(source, &texts) + "\n";
            files++;
            for (const auto& event : events)
                if (source.find("addEventHandler(\"" + event + "\"") != std::string::npos) handled.insert(event);
        }
    }
    Check(files >= 15, "the gamemode's scripts are read: " + std::to_string(files));

    int used = 0;
    std::vector<std::string> unused;
    auto judge = [&](const std::string& name, bool isUsed) {
        const bool listed = kNotByRp.count(name) != 0;
        if (isUsed) used++;
        else if (!listed) unused.push_back(name);
        Check(isUsed || listed, name + " is not used by rp, and no reason is given");
        Check(!(isUsed && listed), name + " is used by rp: take it off the list");
    };
    for (const auto& name : functions) judge(name, Uses(code, name));
    for (const auto& name : events) judge(name, handled.count(name) != 0);
    // the list names only what the platform has
    for (const auto& [name, reason] : kNotByRp) {
        Check(std::find(functions.begin(), functions.end(), name) != functions.end() ||
                  std::find(events.begin(), events.end(), name) != events.end(),
              name + " is on the list, but the platform has no such thing");
        Check(!reason.empty(), name + " needs a reason");
    }
    std::printf("%zu functions and %zu events: %d used by rp, %zu on the list\n", functions.size(), events.size(), used,
                kNotByRp.size());
    for (const auto& name : unused) std::printf("  unused: %s\n", name.c_str());

    std::error_code ec;
    fs::remove_all(root, ec);
    enet_deinitialize();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
