// End-to-end tests: a real server and real clients in one process, over ENet on the loopback interface.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../client/core/client.h"
#include "../client/core/gait.h"
#include "../client/core/interpolation.h"
#include "../client/game/call_params.h"
#include "../launcher/logo_skip.h"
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

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}
std::string ReadText(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

std::vector<std::string> g_log;
bool Logged(const std::string& part) {
    for (const auto& line : g_log)
        if (line.find(part) != std::string::npos) return true;
    return false;
}

struct TestClient {
    mdmp::Client client;
    std::vector<ClientEvent> events;
    TestClient(const fs::path& cache) : client(cache) {}
    void Drain() {  // as the bot does: the rules are taken, and the world is entered at once
        client.Poll(0);
        ClientEvent e;
        while (client.NextEvent(&e)) {
            if (e.type == Type::Policy) client.AckPolicy(e.number);
            if (e.type == Type::EnterWorld) client.Spawned(e.number);
            events.push_back(std::move(e));
        }
    }
    void Command(const std::string& line) { client.UiEvent("demo:ui/say.rml", "cmd", {{"line", line}}); }
    const ClientEvent* Find(Type type, const std::string& part = "") const {
        for (const auto& e : events)
            if (e.type == type && (part.empty() || (e.text + "|" + e.doc + "|" + e.data).find(part) != std::string::npos)) return &e;
        return nullptr;
    }
};

struct World {
    mdmp::Server server{[](const std::string& s) { g_log.push_back(s); }};
    std::unique_ptr<mdmp::LuaHost> lua;
    std::vector<TestClient*> clients;
    void Step() {
        server.Poll(1);
        if (lua) lua->Tick(enet_time_get());
        for (auto* c : clients) c->Drain();
    }
    // runs the world until `done` or the time is over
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
};

const char* kScript = R"LUA(
local DOC, SAY = "ui/main.rml", "ui/say.rml"
-- what the tests read: a window that shows one line
local function say(text, player)
    for _, p in ipairs(player and { player } or getPlayers()) do showUI(p, SAY, { modal = false, data = { say = text } }) end
end
addEventHandler("onResourceStart", function(name) print("start " .. name) end)
addEventHandler("onPlayerReady", function()
    say("hello", source)
    showUI(source, DOC, { modal = false, data = { name = getPlayerName(source), list = { 1, 2, 3 }, text = "a\"b\nc" } })
    if not isPlayerSpawned(source) then spawnPlayer(source) end
end)
addEventHandler("onPlayerSpawn", function(map) print("spawned " .. getPlayerName(source) .. " " .. map) end)
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if file == SAY then
        if action == "cmd" then executeCommand(source, values.line) end
        return
    end
    say("ui " .. file .. " " .. action .. " " .. tostring(values.field), source)
    if action == "update" then setUIData(source, file, { n = 2.5, ok = true }) end
    if action == "close" then hideUI(source, file) end
    if action == "kick" then kickPlayer(source, "bye") end
end)
addEventHandler("onPlayerQuit", function(reason) print("quit " .. getPlayerName(source)) end)
addCommandHandler("sum", function(player, command, a, b)
    say("sum=" .. (tonumber(a) + tonumber(b)), player)
end)
addCommandHandler("timer", function(player)
    local runs = 0
    setTimer(function(who) runs = runs + 1; say("tick " .. runs, who) end, 20, 3, player)
end)
addCommandHandler("same", function(player)
    local found = false
    for _, p in ipairs(getPlayers()) do if p == player then found = true end end
    say("same=" .. tostring(found), player)
end)
addCommandHandler("spin", function() while true do end end)
addCommandHandler("oops", function() error("broken on purpose") end)
)LUA";

// The parameters of the game's functions. The flags are what the running game showed on 2026-11-25.
void TestCallParams() {
    using mdmp::game::Param;
    const Param visibility{"InVisibility", "EnumProperty", 0x0018001040000280, 0, 1};
    const Param result{"ReturnValue", "ObjectProperty", 0x0018001040000780, 80, 8};
    const Param hit{"SweepHitResult", "StructProperty", 0x0010009040000180, 28, 136};     // a pure output
    const Param where{"SpawnTransform", "StructProperty", 0x0010001048000182, 16, 48};   // const T&: an input
    const Param map{"MapToLoad", "ByteProperty", 0x0008001040000294, 0, 1};              // of a Blueprint function
    const Param local{"Temp_int_Variable", "IntProperty", 0x0000000000000200, 4, 4};
    CHECK(mdmp::game::IsInput(visibility) && mdmp::game::IsInput(map) && mdmp::game::IsInput(where));
    CHECK(mdmp::game::IsParam(result) && !mdmp::game::IsInput(result));
    CHECK(mdmp::game::IsParam(hit) && !mdmp::game::IsInput(hit));
    CHECK(!mdmp::game::IsParam(local) && !mdmp::game::IsInput(local));

    uint8_t block[16];
    std::string why;
    auto put = [&](const char* type, int32_t size, int64_t value, int32_t offset = 4) {
        std::memset(block, 0xAA, sizeof(block));
        return mdmp::game::PutNumber(Param{"p", type, mdmp::game::kParm, offset, size}, value, block, sizeof(block), &why);
    };
    float number = 0;
    CHECK(put("FloatProperty", 4, 3));
    std::memcpy(&number, block + 4, 4);
    CHECK(number == 3.0f);  // as a number, not as the bits of the integer 3
    double wide = 0;
    CHECK(put("DoubleProperty", 8, -2));
    std::memcpy(&wide, block + 4, 8);
    CHECK(wide == -2.0);
    CHECK(put("BoolProperty", 1, 1) && block[4] == 1 && block[3] == 0xAA && block[5] == 0xAA);
    CHECK(!put("BoolProperty", 1, 2) && block[4] == 0xAA);
    CHECK(put("ByteProperty", 1, 255) && !put("ByteProperty", 1, 256) && !put("EnumProperty", 1, -1));
    int32_t whole = 0;
    CHECK(put("IntProperty", 4, -7));
    std::memcpy(&whole, block + 4, 4);
    CHECK(whole == -7 && block[8] == 0xAA);
    CHECK(!put("IntProperty", 4, 1ll << 40));
    CHECK(!put("ObjectProperty", 8, 0) && why.find("not a plain number") != std::string::npos);
    CHECK(put("NameProperty", 8, 0) && block[4] == 0 && block[11] == 0 && !put("NameProperty", 8, 1));
    CHECK(!put("StrProperty", 16, 0) && !put("StructProperty", 4, 0));
    CHECK(!put("IntProperty", 8, 1));      // the size does not fit the type
    CHECK(!put("IntProperty", 4, 1, 14));  // outside the block
    CHECK(!put("IntProperty", 4, 1, -4));
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const fs::path root = fs::temp_directory_path() / ("mdmp_test_" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(root);
    const fs::path res = root / "resources" / "demo";
    // a file large enough for many chunks
    std::string big(1500 * 1024, '\0');
    for (size_t i = 0; i < big.size(); i++) big[i] = static_cast<char>((i * 31 + i / 977) & 0xFF);
    WriteText(res / "meta.xml",
              "<meta type=\"gamemode\">\n  <script src=\"main.lua\" />\n  <file src=\"ui/main.rml\" />\n  <file src=\"ui/big.png\" />\n"
              "  <file src=\"ui/say.rml\" />\n  <!-- <file src=\"ui/commented.rml\" /> -->\n</meta>\n");
    WriteText(res / "ui" / "say.rml", "<rml/>");
    WriteText(res / "main.lua", kScript);
    WriteText(res / "ui" / "main.rml", "<rml><body>one</body></rml>");
    WriteText(res / "ui" / "big.png", big);
    // resources that must be refused
    WriteText(root / "resources" / "badpath" / "meta.xml", "<meta autostart=\"false\">\n<script src=\"../demo/main.lua\" />\n</meta>\n");
    WriteText(root / "resources" / "badtype" / "meta.xml", "<meta autostart=\"false\">\n<script src=\"a.lua\" />\n<file src=\"x.exe\" />\n</meta>\n");
    WriteText(root / "resources" / "badtype" / "a.lua", "");
    WriteText(root / "resources" / "badcode" / "meta.xml", "<meta autostart=\"false\">\n<script src=\"a.lua\" />\n</meta>\n");
    WriteText(root / "resources" / "badcode" / "a.lua", "this is not lua");

    World w;
    mdmp::ServerConfig config;
    config.port = 0;
    config.identity = "";  // a key for this run only
    config.bind = "127.0.0.1";
    config.maxPlayers = 2;
    {
        mdmp::ServerConfig wrong = config;
        wrong.map = "atlantis";
        std::string why;
        CHECK(!w.server.Start(wrong, &why) && why.find("atlantis") != std::string::npos);
    }
    config.map = "oxbow";
    config.downloadKBps = 20000;
    config.movement = mdmp::core::MoveMode::Off;  // players are put anywhere here (test_movement checks movement)
    std::string error;
    CHECK(w.server.Start(config, &error));
    const uint16_t port = w.server.Port();
    CHECK(port != 0);
    w.lua = std::make_unique<mdmp::LuaHost>(w.server, [](const std::string& s) { g_log.push_back(s); });
    CHECK(w.lua->StartAll((root / "resources").string()) == 1);
    CHECK(Logged("start demo"));
    CHECK(!w.lua->StartResource("badpath"));
    CHECK(!w.lua->StartResource("badtype"));
    CHECK(!w.lua->StartResource("badcode"));
    CHECK(!w.lua->StartResource("../demo"));

    // ---- join and download ----
    TestClient a(root / "cacheA");
    w.clients = {&a};
    CHECK(a.client.Connect("127.0.0.1", port, "Anna", &error));
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "demo:ui/main.rml") && a.Find(Type::EnterWorld); }, 15000));
    CHECK(a.Find(Type::Welcome) != nullptr && a.Find(Type::Policy) != nullptr);
    if (const ClientEvent* enter = a.Find(Type::EnterWorld)) CHECK(enter->place.map == "oxbow" && !enter->place.hasPlace);
    CHECK(w.Until([&] { return Logged("spawned Anna oxbow"); }));
    CHECK(a.client.AssetsComplete());
    CHECK(a.client.Files().size() == 3);
    CHECK(ReadText(a.client.AssetFile("demo/ui/big.png")) == big);
    CHECK(ReadText(a.client.AssetFile("demo/ui/main.rml")) == "<rml><body>one</body></rml>");
    CHECK(a.client.DownloadedBytes() == big.size() + 27 + 6);
    CHECK(a.client.AssetFile("demo/main.lua").empty());  // server scripts are never sent
    if (const ClientEvent* show = a.Find(Type::UiShow, "demo:ui/main.rml")) {
        CHECK(show->doc == "demo:ui/main.rml");
        CHECK(show->path == "demo/ui/main.rml");
        CHECK(!show->modal);
        CHECK(show->data.find("\"name\":\"Anna\"") != std::string::npos);
        CHECK(show->data.find("\"list\":[1,2,3]") != std::string::npos);
        CHECK(show->data.find("\"text\":\"a\\\"b\\nc\"") != std::string::npos);
    }
    // the files must be there before the UI command is handed over
    size_t readyAt = 0, showAt = 0;
    for (size_t i = 0; i < a.events.size(); i++) {
        if (a.events[i].type == Type::AssetsReady && !readyAt) readyAt = i + 1;
        if (a.events[i].type == Type::UiShow && !showAt) showAt = i + 1;
    }
    CHECK(readyAt && showAt && readyAt < showAt);

    // ---- UI events ----
    a.client.UiEvent("demo:ui/main.rml", "update", {{"field", "hello"}});
    CHECK(w.Until([&] { return a.Find(Type::UiData) != nullptr; }));
    CHECK(a.Find(Type::UiShow, "ui ui/main.rml update hello"));
    if (const ClientEvent* d = a.Find(Type::UiData)) CHECK(d->data.find("\"n\":2.5") != std::string::npos);
    a.client.UiEvent("demo:ui/other.rml", "forged", {});  // a document the server never showed
    a.client.UiEvent("demo:ui/main.rml", "close", {});
    CHECK(w.Until([&] { return a.Find(Type::UiHide) != nullptr; }));
    a.client.UiEvent("demo:ui/main.rml", "late", {});  // closed: ignored
    w.For(200);
    CHECK(!a.Find(Type::UiShow, "forged"));
    CHECK(!a.Find(Type::UiShow, "late"));

    // ---- second player: nothing to download from a filled cache, movement ----
    TestClient b(root / "cacheA");
    w.clients = {&a, &b};
    CHECK(b.client.Connect("127.0.0.1", port, "Bartek", &error));
    CHECK(w.Until([&] { return b.Find(Type::UiShow, "demo:ui/main.rml") != nullptr; }));
    CHECK(b.client.DownloadedBytes() == 0);
    CHECK(w.Until([&] { return a.Find(Type::PlayerJoined, "Bartek") != nullptr; }));
    CHECK(b.Find(Type::PlayerJoined, "Anna") != nullptr);
    CHECK(w.Until([&] { return Logged("spawned Bartek oxbow"); }));

    mdmp::MoveState s;
    s.x = 100;
    s.y = 200;
    s.z = 30;
    mdmp::MoveState s2 = s;
    s2.x = 150;
    a.events.clear();
    b.events.clear();
    // both move 20 times a second, as a game client would (a faster stream is dropped by the server's flood limit)
    uint32_t lastMove = 0;
    auto walk = [&] {
        if (enet_time_get() - lastMove < 50) return;
        lastMove = enet_time_get();
        a.client.Move(s, enet_time_get());
        b.client.Move(s2, enet_time_get());
    };
    CHECK(w.Until([&] {
        walk();
        const ClientEvent* e = b.Find(Type::Snapshot);
        return e && e->players.size() == 1 && e->players[0].state.x == 100;
    }));
    // out of view distance: not sent any more
    s2.x = 1000000;
    w.Until([&] { walk(); return false; }, 600);
    b.events.clear();
    w.Until([&] { walk(); return false; }, 400);
    CHECK(b.Find(Type::Snapshot) == nullptr);

    // ---- full server, name taken, query ----
    TestClient c(root / "cacheC");
    w.clients = {&a, &b, &c};
    CHECK(c.client.Connect("127.0.0.1", port, "Celina", &error));
    CHECK(w.Until([&] { return c.Find(Type::Rejected, "full") != nullptr; }));
    CHECK(!c.client.Connect("127.0.0.1", port, " bad", &error));

    // ---- commands, timers, elements ----
    w.clients = {&a, &b};
    b.events.clear();
    a.Command("/sum 2 3");
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "sum=5") != nullptr; }));
    CHECK(!b.Find(Type::UiShow, "sum="));
    a.Command("same");  // the slash is not needed
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "same=true") != nullptr; }));
    a.Command("timer");
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "tick 3") != nullptr; }));
    w.For(200);
    CHECK(!a.Find(Type::UiShow, "tick 4"));

    // ---- script errors and an endless loop do not stop the server ----
    w.For(2000);
    const int errorsBefore = w.lua->Errors();
    a.Command("oops");
    CHECK(w.Until([&] { return Logged("broken on purpose"); }));
    a.Command("spin");
    CHECK(w.Until([&] { return Logged("ran for too long"); }, 8000));
    CHECK(w.lua->Errors() == errorsBefore + 2);
    a.events.clear();
    a.Command("sum 1 1");
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "sum=2") != nullptr; }));

    // ---- a changed resource reaches players who are online ----
    WriteText(res / "ui" / "main.rml", "<rml><body>two</body></rml>");
    a.events.clear();
    CHECK(w.lua->RestartResource("demo"));
    CHECK(w.Until([&] { return a.Find(Type::AssetsReady) != nullptr; }, 15000));
    CHECK(ReadText(a.client.AssetFile("demo/ui/main.rml")) == "<rml><body>two</body></rml>");
    // without a gamemode nobody can stay, and nobody comes in
    CHECK(w.lua->StopResource("demo"));
    CHECK(w.Until([&] { return a.Find(Type::Rejected, "gamemode has stopped") && b.Find(Type::Rejected, "gamemode has stopped"); }));
    CHECK(w.Until([&] { return w.server.Players().empty() && a.client.Closed() && b.client.Closed(); }));
    CHECK(Logged("[quit] Bartek (kicked"));
    {
        TestClient f(root / "cacheF");
        w.clients = {&f};
        CHECK(f.client.Connect("127.0.0.1", port, "Felek", &error));
        CHECK(w.Until([&] { return f.Find(Type::Rejected, "no gamemode") != nullptr; }));
        CHECK(w.server.Players().empty());
        w.clients.clear();
    }
    CHECK(w.lua->StartResource("demo"));
    a.events.clear();
    w.clients = {&a};
    CHECK(a.client.Connect("127.0.0.1", port, "Anna", &error));
    CHECK(w.Until([&] { return a.client.Files().size() == 3 && a.client.AssetsComplete(); }, 15000));

    // ---- a damaged cache file is downloaded again ----
    const fs::path cached = a.client.AssetFile("demo/ui/main.rml");
    WriteText(cached, "<rml><body>EVL</body></rml>");
    TestClient d(root / "cacheA");
    w.clients = {&a, &d};
    CHECK(d.client.Connect("127.0.0.1", port, "Dorota", &error));
    CHECK(w.Until([&] { return d.client.AssetsComplete(); }));
    CHECK(d.client.DownloadedBytes() == 27);
    CHECK(ReadText(cached) == "<rml><body>two</body></rml>");

    // ---- names are unique, kick from Lua ----
    d.client.Disconnect();
    w.clients = {&a};
    CHECK(w.Until([&] { return w.server.Players().size() == 1; }));
    TestClient e(root / "cacheE");
    w.clients = {&a, &e};
    CHECK(e.client.Connect("127.0.0.1", port, "anna", &error));
    CHECK(w.Until([&] { return e.Find(Type::Rejected, "already") != nullptr; }));
    w.clients = {&a};
    a.events.clear();
    CHECK(w.lua->RestartResource("demo"));
    // a restarted resource has onPlayerReady again for those who are here: its windows come back
    CHECK(w.Until([&] { return a.Find(Type::UiShow, "demo:ui/main.rml") != nullptr; }, 15000));
    a.client.UiEvent("demo:ui/main.rml", "kick", {});
    CHECK(w.Until([&] { return a.Find(Type::Rejected, "bye") != nullptr; }));
    CHECK(w.Until([&] { return w.server.Players().empty() && a.client.Closed(); }));

    // ---- query without joining ----
    {
        // QueryServer blocks, so it runs on a second thread while the server is polled here
        mdmp::ServerInfo info;
        bool ok = false, done = false;
        enet_initialize();
        std::thread query([&] {
            ok = mdmp::QueryServer("127.0.0.1", port, 3000, &info);
            done = true;
        });
        const uint32_t start = enet_time_get();
        while (!done && enet_time_get() - start < 4000) w.server.Poll(1);
        query.join();
        enet_deinitialize();
        CHECK(ok);
        CHECK(info.maxPlayers == 2 && info.players == 0 && info.protocol == mdmp::kProtocolVersion);
        CHECK(info.ping >= 0 && info.ping < 500);  // one way there and back, here on this computer
    }

    // ---- hostile input ----
    {
        // somebody who talks without encryption is not heard at all
        enet_initialize();
        ENetHost* plain = enet_host_create(nullptr, 1, mdmp::net::kChannelCount, 0, 0);
        ENetAddress there{};
        mdmp::net::SetIp(&there, "127.0.0.1");
        there.port = port;
        enet_host_connect(plain, &there, mdmp::net::kChannelCount, 0);
        bool answered = false;
        for (const uint32_t start = enet_time_get(); enet_time_get() - start < 1500;) {
            ENetEvent event{};
            if (enet_host_service(plain, &event, 1) > 0) answered = true;
            w.server.Poll(0);
        }
        CHECK(!answered && w.server.Players().empty());
        CHECK(w.server.Connections() && w.server.Connections()->ignored > 0);
        enet_host_destroy(plain);

        ENetHost* raw = enet_host_create(nullptr, 1, mdmp::net::kChannelCount, 0, 0);
        std::string why;
        CHECK(mdmp::secure::AttachClient(raw, [](const std::string&) { return true; }, &why));
        ENetAddress address{};
        mdmp::net::SetIp(&address, "127.0.0.1");
        address.port = port;
        ENetPeer* peer = enet_host_connect(raw, &address, mdmp::net::kChannelCount, 0);
        bool connected = false;
        auto pump = [&](uint32_t ms) {
            const uint32_t start = enet_time_get();
            while (enet_time_get() - start < ms) {
                ENetEvent event{};
                if (enet_host_service(raw, &event, 1) > 0) {
                    if (event.type == ENET_EVENT_TYPE_CONNECT) connected = true;
                    if (event.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(event.packet);
                }
                w.server.Poll(0);
            }
        };
        pump(500);
        CHECK(connected);
        mdmp::Writer hello(mdmp::Msg::Hello);
        hello.U32(mdmp::kMagic);
        hello.U16(mdmp::kProtocolVersion);
        hello.Str("Raw");
        hello.Str(mdmp::kClientVersion);
        hello.Str("");
        mdmp::net::Send(peer, mdmp::net::kChanEvents, hello.Data());
        pump(300);
        CHECK(w.server.Players().size() == 1);
        uint32_t seed = 12345;
        for (int i = 0; i < 3000; i++) {
            seed = seed * 1103515245u + 12345u;
            std::vector<uint8_t> junk(1 + (seed >> 8) % 120);
            for (auto& byte : junk) {
                seed = seed * 1103515245u + 12345u;
                byte = static_cast<uint8_t>(seed >> 16);
            }
            junk[0] = static_cast<uint8_t>(1 + i % 8);
            mdmp::net::Send(peer, mdmp::net::kChanEvents, junk);
            if (i % 100 == 0) pump(20);
        }
        pump(500);
        CHECK(w.server.Port() == port);
        CHECK(w.server.Players().empty());  // it did not stop sending: removed
        CHECK(Logged("too many messages"));
        enet_peer_disconnect_now(peer, 0);
        enet_host_flush(raw);
        enet_host_destroy(raw);
        enet_deinitialize();
    }

    // ---- animation choice ----
    {
        using mdmp::Gait;
        auto moving = [](float speed, float direction, float yaw) {
            mdmp::MoveState m;
            m.vx = speed * std::cos(direction / 57.29578f);
            m.vy = speed * std::sin(direction / 57.29578f);
            m.yaw = yaw;
            return m;
        };
        CHECK(mdmp::PickGait(moving(0, 0, 0), Gait::Idle) == Gait::Idle);
        CHECK(mdmp::PickGait(moving(150, 90, 90), Gait::Idle) == Gait::Walk);
        CHECK(mdmp::PickGait(moving(375, 0, 0), Gait::Walk) == Gait::Run);
        CHECK(mdmp::PickGait(moving(650, -90, -92), Gait::Run) == Gait::Sprint);
        CHECK(mdmp::PickGait(moving(120, 180, 0), Gait::Idle) == Gait::WalkBack);
        CHECK(mdmp::PickGait(moving(300, -175, 5), Gait::WalkBack) == Gait::RunBack);
        CHECK(mdmp::PickGait(moving(150, -179, 179), Gait::Walk) == Gait::Walk);  // across the +-180 seam
        // at a limit it stays with what it was doing
        CHECK(mdmp::PickGait(moving(250, 0, 0), Gait::Walk) == Gait::Walk);
        CHECK(mdmp::PickGait(moving(250, 0, 0), Gait::Run) == Gait::Run);
        CHECK(mdmp::PickGait(moving(25, 0, 0), Gait::Idle) == Gait::Idle);
        CHECK(mdmp::PickGait(moving(25, 0, 0), Gait::Walk) == Gait::Walk);
        CHECK(std::fabs(mdmp::PlayRate(Gait::Walk, moving(150, 0, 0)) - 1.0f) < 0.01f);
        CHECK(mdmp::PlayRate(Gait::Sprint, moving(2000, 0, 0)) == 1.4f);
        CHECK(mdmp::PlayRate(Gait::Idle, moving(0, 0, 0)) == 1.0f);
    }

    // ---- smoothing of remote players ----
    {
        mdmp::Track track;
        mdmp::MoveState out, one, two;
        CHECK(!track.Sample(1000, &out));
        one.yaw = 170;
        two.x = 100;
        two.yaw = -170;
        two.vx = 1000;
        // their clock is 5000 behind ours; packets take no time here
        track.Add(6000, 1000, one);
        track.Add(6100, 1100, two);
        const double delay = track.Delay();
        CHECK(delay >= mdmp::kMinDelayMs && delay <= mdmp::kMaxDelayMs);
        CHECK(track.Sample(5000 + 1050 + delay, &out) && std::fabs(out.x - 50) < 0.01f);
        CHECK(std::fabs(out.yaw - 180) < 0.01f);  // the short way round, not through zero
        mdmp::Track fresh = track;
        CHECK(fresh.Sample(5000 + 1100 + delay + 50, &out) && std::fabs(out.x - 100) < 60.0f);
        CHECK(fresh.Sample(5000 + 9000, &out) && std::fabs(out.x - (100 + 1000 * mdmp::kMaxExtrapolationMs / 1000.0)) < 0.01);
        // a repeated state is no new place, only a sign of life
        track.Add(6400, 1100, one);
        CHECK(track.LastArrival() == 6400 && track.Delay() == delay);
        two.x = 100000;  // a jump is not walked through
        track.Add(6200, 1200, two);
        CHECK(track.Sample(7000, &out) && out.x >= 100000);
    }
    // A walker at a steady 600 cm/s, seen through everything that made the movement stutter: a sender that does not send
    // evenly, a server with its own rhythm that repeats and skips states, network jitter, lost packets, clocks that drift
    // apart and wrap around. What is drawn must move forward in even steps.
    for (const double frame : {1000.0 / 60.0, 1000.0 / 144.0}) {
        uint32_t seed = 777;
        auto random = [&seed](double upTo) {
            seed = seed * 1103515245u + 12345u;
            return upTo * ((seed >> 16) & 0x7FFF) / 32767.0;
        };
        const double speed = 0.6;  // cm per ms
        const uint32_t clockBase = 0xFFFFF000u;  // their clock wraps after about 4 s
        struct Packet {
            double arrival;
            uint32_t sent;
            mdmp::MoveState state;
        };
        std::vector<Packet> packets;
        std::vector<Packet> upstream;  // on the way to the server; "arrival" is when they get there
        size_t reached = 0;
        double nextSend = 0, nextTick = 7;
        Packet newest{-1, 0, {}};  // what the server holds
        for (double time = 0; time < 20000; time += 1) {
            if (time >= nextSend) {
                nextSend = time + 30 + random(8);  // measured every second frame or so
                mdmp::MoveState walker;
                walker.x = static_cast<float>(time * speed);
                walker.vx = 600;
                const uint32_t theirClock = clockBase + static_cast<uint32_t>(time * 1.001);  // it runs a little fast
                upstream.push_back({time + 15 + random(6), theirClock, walker});
            }
            while (reached < upstream.size() && upstream[reached].arrival <= time) newest = upstream[reached++];
            if (time >= nextTick) {
                nextTick += 33;
                if (newest.arrival >= 0 && random(100) > 2)  // 2 % lost
                    packets.push_back({time + 15 + random(12), newest.sent, newest.state});
            }
        }
        std::sort(packets.begin(), packets.end(), [](const Packet& x, const Packet& y) { return x.arrival < y.arrival; });
        mdmp::Track track;
        size_t next = 0;
        float previous = 0;
        bool started = false;
        int frames = 0, backwards = 0, holds = 0;
        double errorSum = 0, worst = 0;
        for (double now = 0; now < 19800; now += frame) {
            while (next < packets.size() && packets[next].arrival <= now) {
                track.Add(100000 + packets[next].arrival, packets[next].sent, packets[next].state);
                next++;
            }
            mdmp::MoveState shown;
            if (!track.Sample(100000 + now, &shown)) continue;
            if (started && now > 2000) {  // after it has learnt the timing
                const double step = shown.x - previous;
                const double stepError = std::fabs(step - speed * frame);
                if (stepError > 10 * speed * frame)
                    std::printf("  big step at %.0f ms: %.1f cm, shown %.1f, delay %.0f\n", now, step, shown.x, track.Delay());
                frames++;
                if (step < -0.01) backwards++;
                if (step < 0.5 * speed * frame) holds++;
                errorSum += stepError;
                worst = std::max(worst, stepError);
            }
            previous = shown.x;
            started = true;
        }
        const double mean = errorSum / frames / (speed * frame);
        std::printf("smoothing at %.0f fps: %d frames, backwards %d, holds %d, mean error %.1f%% of a step, worst %.1f cm, delay %.0f ms\n",
                    1000.0 / frame, frames, backwards, holds, 100 * mean, worst, track.Delay());
        CHECK(frames > 1000);
        CHECK(backwards == 0);
        CHECK(holds * 200 < frames);   // under 0.5 %
        CHECK(mean < 0.06);
        CHECK(track.Delay() < 150);
    }

    // ---- the launcher's change of the user's Game.ini goes away completely ----
    {
        const fs::path ini = root / "config" / "Game.ini";
        std::string why;
        for (const std::string before : {std::string("\r\n"), std::string("[/Script/Engine.GameSession]\r\nMaxPlayers=8\r\n")}) {
            WriteText(ini, before);
            {
                mdmp::LogoSkip skip(ini);
                CHECK(skip.Apply(&why));
                CHECK(ReadText(ini) == before + mdmp::LogoSkip::Block());
            }
            CHECK(ReadText(ini) == before);
            // a launcher that died left its block behind: it is not added twice and goes away too
            WriteText(ini, before + mdmp::LogoSkip::Block());
            {
                mdmp::LogoSkip skip(ini);
                CHECK(skip.Apply(&why));
                CHECK(ReadText(ini) == before + mdmp::LogoSkip::Block());
            }
            CHECK(ReadText(ini) == before);
            // the game rewrote the file meanwhile, without comments, with something new
            {
                mdmp::LogoSkip skip(ini);
                CHECK(skip.Apply(&why));
                std::string rewritten = ReadText(ini);
                for (const std::string comment : {std::string("; mdmp-begin\r\n"), std::string("; mdmp-end\r\n")})
                    rewritten.erase(rewritten.find(comment), comment.size());
                WriteText(ini, rewritten + "[New]\r\nA=1\r\n");
            }
            CHECK(ReadText(ini) == before + "[New]\r\nA=1\r\n");
        }
        const std::string own = "[/Script/AsyncLoadingScreen.LoadingScreenSettings]\r\nbShuffle=True\r\n";
        WriteText(ini, own);
        {
            mdmp::LogoSkip skip(ini);
            CHECK(!skip.Apply(&why));  // somebody else's settings are not touched
        }
        CHECK(ReadText(ini) == own);
        fs::remove(ini);
        {
            mdmp::LogoSkip skip(ini);
            CHECK(skip.Apply(&why));
        }
        CHECK(!fs::exists(ini));
    }

    TestCallParams();

    w.clients.clear();
    w.lua.reset();
    w.server.Stop();
    std::error_code ec;
    fs::remove_all(root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    if (g_failures)
        for (const auto& line : g_log) std::printf("  log: %s\n", line.c_str());
    return g_failures ? 1 : 0;
}
