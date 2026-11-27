// The movement check (server/core/movement.h, M8). On a simulated clock: honest movement through a bad network is never
// refused, and no way of timing packets gets a cheat further than the limit. Then with a real server, Lua and the
// client's core, a proxy delaying and losing datagrams: an honest player is not corrected, cheats are put back and
// others never see them, a gamemode may let a movement stand, and a client that does not obey is heard of.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../server/core/movement.h"
#include "../server/scripting/lua_host.h"
#include "../server/server.h"

namespace fs = std::filesystem;
using Type = mdmp::ClientEvent::Type;
using Bytes = std::vector<uint8_t>;
using mdmp::MoveState;
using mdmp::core::MoveCheck;
using mdmp::core::MoveLimits;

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

// ================================================================ on a simulated clock

MoveState At(float x, float y, float z = 0) {
    MoveState s;
    s.x = x;
    s.y = y;
    s.z = z;
    return s;
}

// A network that keeps the order, delays every packet, loses some and now and then holds everything back for a while.
struct Network {
    uint32_t jitter = 0;       // up to this much extra delay on each packet
    double loss = 0;           // a share of packets that never arrives
    uint32_t stallEvery = 0;   // every so often ...
    uint32_t stall = 0;        // ... nothing arrives for this long, then everything held back at once
    uint32_t blackout = 0;     // once, at 10 s: nothing is delivered and all of it is lost, for this long
};

struct Walked {
    int violations = 0;
    std::string first;
};
// The character's true path, told every 33 ms (the client's pace), checked as the server would on arrival.
Walked Run(const std::function<MoveState(double)>& path, const Network& net, uint32_t seed, double seconds = 60,
           MoveLimits limits = {}) {
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> share(0, 1);
    struct Packet {
        uint32_t arrives;
        MoveState state;
    };
    std::vector<Packet> packets;
    uint32_t last = 0;
    for (uint32_t sent = 0; sent < seconds * 1000; sent += 33) {
        if (share(random) < net.loss) continue;
        if (net.blackout && sent >= 10000 && sent < 10000 + net.blackout) continue;
        uint32_t arrives = sent + 50 + (net.jitter ? static_cast<uint32_t>(share(random) * net.jitter) : 0);
        if (net.stall && net.stallEvery) {
            const uint32_t into = arrives % net.stallEvery;
            if (into < net.stall) arrives += net.stall - into;  // held until the stall is over
        }
        last = arrives = std::max(arrives, last);  // in order, as ENet's sequenced channel gives them
        packets.push_back({arrives, path(sent / 1000.0)});
    }
    MoveCheck check;
    check.Clear(0);  // the character appears at the start of the path
    Walked walked;
    for (const Packet& p : packets) {
        if (const auto violation = check.Check(p.state, p.arrives, limits)) {
            if (!walked.violations)
                walked.first = std::string(violation->kind) + " " + std::to_string(violation->moved) + " > " +
                               std::to_string(violation->allowed) + " at " + std::to_string(p.arrives);
            walked.violations++;
            check.Accept(p.state, p.arrives, limits);  // as if it were corrected and the path went on
        }
    }
    return walked;
}

std::function<MoveState(double)> Straight(float speed) {
    return [speed](double t) { return At(static_cast<float>(speed * t), 0); };
}
// round a circle of 3 m, so that it turns all the time
std::function<MoveState(double)> Circle(float speed) {
    return [speed](double t) {
        const double a = speed * t / 300.0;
        return At(static_cast<float>(300 * std::cos(a)), static_cast<float>(300 * std::sin(a)));
    };
}

void TestHonest() {
    const Network good{};
    const Network jittery{400};
    const Network stalls{50, 0, 5000, 1500};
    const Network longStalls{50, 0, 12000, 4000};
    const Network lossy{200, 0.3};
    const Network blackout{50, 0, 0, 0, 3000};
    const Network awful{350, 0.2, 7000, 2500};
    int n = 0;
    for (const Network& net : {good, jittery, stalls, longStalls, lossy, blackout, awful}) {
        n++;
        for (uint32_t seed = 1; seed <= 20; seed++) {
            for (const auto& path : {Straight(650), Circle(650), Straight(375), Straight(795)}) {
                const Walked walked = Run(path, net, seed);
                if (walked.violations) std::printf("  network %d, seed %u: %s\n", n, seed, walked.first.c_str());
                CHECK(walked.violations == 0);
            }
        }
    }
    // jumps, a step up and a long fall (the engine's fall stops at about 4000 a second)
    const auto jumping = [](double t) {
        const double in = std::fmod(t, 2.0);
        const double z = in < 0.43 ? 420 * in - 490 * in * in : 0;
        return At(static_cast<float>(650 * t), 0, static_cast<float>(z));
    };
    const auto falling = [](double t) {
        // walks, then falls from 60 m for a while at up to 4000 a second, lands and walks on
        double z = 6000;
        if (t > 5) {
            const double in = t - 5;
            const double fallen = in < 4.0 ? 490 * in * in : 490 * 16 + 3920 * (in - 4);
            z = std::max(0.0, 6000 - fallen);
        }
        return At(static_cast<float>(400 * t), 0, static_cast<float>(z));
    };
    const auto stairs = [](double t) { return At(static_cast<float>(300 * t), 0, static_cast<float>(45 * std::floor(t * 4))); };
    for (const Network& net : {good, jittery, stalls, awful})
        for (const auto& path : {std::function<MoveState(double)>(jumping), std::function<MoveState(double)>(falling),
                                 std::function<MoveState(double)>(stairs)}) {
            const Walked walked = Run(path, net, 7);
            if (walked.violations) std::printf("  vertical: %s\n", walked.first.c_str());
            CHECK(walked.violations == 0);
        }
}

void TestCheats() {
    const Network good{};
    CHECK(Run(Straight(1300), good, 1, 5).violations > 0);   // a speed hack
    CHECK(Run(Straight(2000), good, 1, 2).violations > 0);
    CHECK(Run(Straight(900), good, 1, 20).violations > 0);   // a little over: found, only later
    CHECK(Run(Circle(1300), good, 1, 10).violations > 0);    // round and round does not hide it
    const auto jumps = [](double t) { return At(t < 3 ? 0.0f : 2000.0f, 0); };  // 20 m at once
    CHECK(Run(jumps, good, 1, 5).violations == 1);
    const auto flies = [](double t) { return At(0, 0, static_cast<float>(1500 * t)); };
    const Walked up = Run(flies, good, 1, 5);
    CHECK(up.violations > 0 && up.first.rfind("rise", 0) == 0);
    const auto sinks = [](double t) { return At(0, 0, static_cast<float>(t < 2 ? 0 : -20000)); };
    CHECK(Run(sinks, good, 1, 4).first.rfind("fall", 0) == 0);
    // the slack is given once, not with every packet: 60 more a packet would be 1800 more a second
    const auto edge = [](double t) { return At(static_cast<float>(t / 0.033 * (800 * 0.033 + 55)), 0); };
    CHECK(Run(edge, good, 1, 3).violations > 0);
}

// A cheat that knows the check: with every packet it goes as far as will be accepted, and waits when it pays. However it
// times them, over any run it gets no further than the limit allows for the time, plus a second's walk kept at the start.
void TestGreedy() {
    const MoveLimits limits;
    for (uint32_t seed = 1; seed <= 200; seed++) {
        std::mt19937 random(seed);
        MoveCheck check;
        uint32_t now = 1000;
        check.Clear(now);
        check.Check(At(0, 0), now, limits);
        const uint32_t start = now;
        float x = 0;
        for (int i = 0; i < 600; i++) {
            const int kind = static_cast<int>(random() % 10);
            now += kind == 0 ? random() % 8000 : kind <= 3 ? 0 : 1 + random() % 100;  // silences, bursts, ordinary
            float low = 0, high = 100000;
            for (int k = 0; k < 40; k++) {  // the furthest this packet may go
                const float middle = (low + high) / 2;
                MoveCheck probe = check;
                if (probe.Check(At(x + middle, 0), now, limits)) high = middle;
                else low = middle;
            }
            CHECK(!check.Check(At(x + low, 0), now, limits));
            x += low;
        }
        const float allowed = limits.speed * ((now - start) / 1000.0f + 1.0f) + mdmp::core::kMoveSlack + 1;
        if (x > allowed) std::printf("  seed %u: %.0f > %.0f in %u ms\n", seed, x, allowed, now - start);
        CHECK(x <= allowed);
        if (g_failures > 20) return;
    }
}

void TestPlace() {
    const MoveLimits limits;
    MoveCheck check;
    check.Place(1000, 1000, 100, 0, 100);
    auto violation = check.Check(At(5000, 1000, 100), 150, limits);
    CHECK(violation && std::string(violation->kind) == "place");
    CHECK(!check.Check(At(1500, 1300, 100), 200, limits));
    CHECK(!check.Check(At(1520, 1300, 100), 233, limits));
    // soon after appearing there is no silence to make use of
    check.Place(0, 0, 0, 0, 1000);
    CHECK(!check.Check(At(0, 0, 0), 1100, limits));
    violation = check.Check(At(1500, 0, 0), 1133, limits);
    CHECK(violation && std::string(violation->kind) == "speed");
    // held back for 3 s right after appearing: the way of those 3 s may arrive at once, and no more
    check.Place(0, 0, 0, 0, 10000);
    CHECK(!check.Check(At(30, 0, 0), 13000, limits));
    CHECK(!check.Check(At(1950, 0, 0), 13000, limits));
    violation = check.Check(At(4500, 0, 0), 13001, limits);
    CHECK(violation && std::string(violation->kind) == "speed");
    // a refused movement gives nothing: after it the character is measured from where it was, as ever
    check.Place(0, 0, 0, 0, 15000);
    CHECK(!check.Check(At(0, 0, 0), 15100, limits));
    for (uint32_t t = 15133; t < 17000; t += 33) CHECK(check.Check(At(5000, 0, 0), t, limits).has_value());
    CHECK(check.Check(At(900, 0, 0), 17000, limits).has_value());  // a second's walk was kept, not more
    CHECK(!check.Check(At(800, 0, 0), 17000, limits));
    check.Clear(20000);
    CHECK(!check.Check(At(77777, 0, 0), 20100, limits));
}

void TestSenderClock() {
    mdmp::core::SenderClock clock;
    uint32_t out = clock.Take(5000, 100000);  // their clock is nowhere near ours
    CHECK(out == 5000);
    for (int i = 1; i <= 100; i++) out = clock.Take(5000 + i * 33, 100000 + i * 33 + (i % 7) * 100);  // late by turns
    CHECK(out == 5000 + 100 * 33);
    // a sped-up client: its time runs twice as fast
    uint32_t sent = out, now = 100000 + 100 * 33;
    uint32_t before = out;
    bool rises = true;
    for (int i = 0; i < 600; i++) {
        sent += 66;
        now += 33;
        out = clock.Take(sent, now);
        rises = rises && static_cast<int32_t>(out - before) > 0;
        before = out;
    }
    CHECK(rises);
    // no further ahead than the jitter allowance (and the little the clocks may drift)
    CHECK(static_cast<int32_t>(out - (5000 + 100 * 33 + 600 * 33)) <= mdmp::core::SenderClock::kEarlyMs + 100);
    CHECK(clock.Take(0, now + 33) == out + 1);  // never back
}

// ================================================================ with a server

struct Socket {
    ENetSocket socket;
    uint16_t port = 0;
    Socket() {
        socket = enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM);
        ENetAddress any{};
        mdmp::net::SetIp(&any, "127.0.0.1");
        enet_socket_bind(socket, &any);
        enet_socket_set_option(socket, ENET_SOCKOPT_NONBLOCK, 1);
        enet_socket_set_option(socket, ENET_SOCKOPT_RCVBUF, 1 << 20);
        ENetAddress bound{};
        enet_socket_get_address(socket, &bound);
        port = bound.port;
    }
    ~Socket() { enet_socket_destroy(socket); }
    Socket(const Socket&) = delete;
    void Send(const ENetAddress& to, const Bytes& data) {
        ENetBuffer buffer{};
        buffer.data = const_cast<uint8_t*>(data.data());
        buffer.dataLength = data.size();
        enet_socket_send(socket, &to, &buffer, 1);
    }
    bool Receive(ENetAddress* from, Bytes* data) {
        uint8_t raw[8192];
        ENetBuffer buffer{};
        buffer.data = raw;
        buffer.dataLength = sizeof(raw);
        const int n = enet_socket_receive(socket, from, &buffer, 1);
        if (n <= 0) return false;
        data->assign(raw, raw + n);
        return true;
    }
};

// The way to the server through a bad network: each datagram late by a random amount (the order kept), some lost, and
// now and then everything held for a while.
struct LaggyProxy {
    Socket front, back;
    ENetAddress server{}, client{};
    bool haveClient = false;
    Network net;
    std::mt19937 random{99};
    std::deque<std::pair<uint32_t, Bytes>> up, down;
    uint32_t lastUp = 0, lastDown = 0, started = enet_time_get();
    explicit LaggyProxy(uint16_t serverPort) {
        mdmp::net::SetIp(&server, "127.0.0.1");
        server.port = serverPort;
    }
    uint32_t Release(uint32_t& last) {
        std::uniform_real_distribution<double> share(0, 1);
        uint32_t at = enet_time_get() + (net.jitter ? static_cast<uint32_t>(share(random) * net.jitter) : 0);
        if (net.stall && net.stallEvery) {
            const uint32_t into = (at - started) % net.stallEvery;
            if (into < net.stall) at += net.stall - into;
        }
        return last = std::max(at, last);
    }
    bool Lose() {
        std::uniform_real_distribution<double> share(0, 1);
        return share(random) < net.loss;
    }
    void Pump() {
        ENetAddress from{};
        Bytes data;
        for (int i = 0; i < 256 && front.Receive(&from, &data); i++) {
            client = from;
            haveClient = true;
            if (!Lose()) up.emplace_back(Release(lastUp), data);
        }
        for (int i = 0; i < 256 && back.Receive(&from, &data); i++)
            if (!Lose()) down.emplace_back(Release(lastDown), data);
        const uint32_t now = enet_time_get();
        while (!up.empty() && static_cast<int32_t>(now - up.front().first) >= 0) {
            back.Send(server, up.front().second);
            up.pop_front();
        }
        while (haveClient && !down.empty() && static_cast<int32_t>(now - down.front().first) >= 0) {
            front.Send(client, down.front().second);
            down.pop_front();
        }
    }
};

// A client without a game that moves as the test says, about 30 times a second.
struct Mover {
    mdmp::Client client;
    std::vector<mdmp::ClientEvent> events;
    float x = 0, y = 0, z = 0;  // where its character is
    float vx = 0;               // it walks this fast along x, and says so
    float toldVelocity = -1;    // what it says instead, if set
    float clockJump = 0;        // added to the time it says it measured at
    float circle = 0;           // > 0: it walks round a circle of this radius at this speed instead
    float angle = 0;
    bool obey = true, inWorld = true, entered = false;
    int corrections = 0;
    mdmp::ClientEvent lastCorrection{Type::Correct};
    uint32_t sentAt = 0;
    // what it sees of others: the last state, and the furthest along x ever seen
    std::map<uint16_t, MoveState> seen;
    std::map<uint16_t, float> furthest;
    std::map<uint16_t, uint32_t> seenTime;
    explicit Mover(const std::string& name) : client(g_root / name / "cache", g_root / name / "known.txt") {}
    void Step() {
        client.Poll(0);
        mdmp::ClientEvent e;
        while (client.NextEvent(&e)) {
            if (e.type == Type::Policy) client.AckPolicy(e.number);
            if (e.type == Type::EnterWorld) {
                client.Spawned(e.number);
                entered = true;
                angle = 0;  // the walk starts where it is put
                if (obey && e.place.hasPlace) {
                    x = e.place.x;
                    y = e.place.y;
                    z = e.place.z;
                }
            }
            if (e.type == Type::Correct) {
                corrections++;
                lastCorrection = e;
                if (obey) {
                    x = e.place.x;
                    y = e.place.y;
                    z = e.place.z;
                    angle = 0;
                    client.Corrected(e.number);
                }
            }
            if (e.type == Type::Snapshot)
                for (const auto& p : e.players) {
                    seen[p.id] = p.state;
                    seenTime[p.id] = p.time;
                    furthest[p.id] = std::max(furthest.count(p.id) ? furthest[p.id] : -1.0e9f, p.state.x);
                }
            events.push_back(std::move(e));
        }
        const uint32_t now = enet_time_get();
        if (!client.Joined() || !entered || now - sentAt < 33) return;
        const float passed = sentAt ? std::min((now - sentAt) / 1000.0f, 0.2f) : 0;
        sentAt = now;
        MoveState s;
        if (circle > 0) {
            angle += 650.0f / circle * passed;
            s.x = x + circle * (std::cos(angle) - 1);
            s.y = y + circle * std::sin(angle);
        } else {
            x += vx * passed;
            s.x = x;
            s.y = y;
        }
        s.z = z;
        s.vx = toldVelocity >= 0 ? toldVelocity : vx;
        if (!inWorld) s.flags = mdmp::kMoveNotInWorld;
        client.Move(s, static_cast<uint32_t>(now + clockJump));
    }
    const mdmp::ClientEvent* Find(Type type) const {
        for (const auto& e : events)
            if (e.type == type) return &e;
        return nullptr;
    }
    void Say(const std::string& action, const std::string& value = "") {
        client.UiEvent("mv:ui/w.rml", action, {{"v", value}});
    }
};

const char* const kGamemode = R"LUA(
addEventHandler("onPlayerReady", function()
    showUI(source, "ui/w.rml", { modal = false })
    spawnPlayer(source, { x = 0, y = 0, z = 0, yaw = 0 })
end)
addEventHandler("onPlayerMoveViolation", function(kind, moved, allowed, corrects)
    print("violation " .. getPlayerName(source) .. " " .. kind .. " " .. tostring(corrects))
    if getPlayerName(source):find("Wolny", 1, true) then cancelEvent() end
    if kind == "ignored" then kickPlayer(source, "nie slucha") end
end)
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if action == "faster" then
        assert(setPlayerMovementLimits(source, { speed = tonumber(values.v) }))
    elseif action == "show" then
        local l = getPlayerMovementLimits(source)
        print(("limits %.0f %.0f %.0f %s"):format(l.speed, l.rise, l.fall, l.check))
    elseif action == "wrong" then
        local a = pcall(setPlayerMovementLimits, source, { speed = -1 })
        local b = pcall(setPlayerMovementLimits, source, { speed = 0 / 0 })
        local c = pcall(setPlayerMovementLimits, source, { check = "yes" })
        local d = pcall(setPlayerMovementLimits, source, { rise = "fast" })
        print("wrong " .. tostring(a or b or c or d))
    end
end)
)LUA";

struct World {
    mdmp::Server server{[](const std::string& s) { g_log.push_back(s); }};
    std::unique_ptr<mdmp::LuaHost> lua;
    std::vector<Mover*> movers;
    std::vector<LaggyProxy*> proxies;
    explicit World(mdmp::core::MoveMode mode = mdmp::core::MoveMode::Enforce) {
        const fs::path resource = g_root / "resources" / "mv";
        fs::create_directories(resource / "ui");
        std::ofstream(resource / "meta.xml", std::ios::binary)
            << "<meta type=\"gamemode\">\n<script src=\"main.lua\" />\n<file src=\"ui/w.rml\" />\n</meta>\n";
        std::ofstream(resource / "main.lua", std::ios::binary) << kGamemode;
        std::ofstream(resource / "ui" / "w.rml", std::ios::binary) << "<rml><body/></rml>";
        mdmp::ServerConfig config;
        config.port = 0;
        config.bind = "127.0.0.1";
        config.identity = "";
        config.viewDistance = 1.0e8f;
        config.movement = mode;
        std::string error;
        CHECK(server.Start(config, &error));
        mdmp::LuaOptions options;
        options.dataDirectory = (g_root / "data").string();
        lua = std::make_unique<mdmp::LuaHost>(server, [](const std::string& s) { g_log.push_back(s); }, options);
        lua->StartAll((g_root / "resources").string());
    }
    void Step() {
        server.Poll(1);
        lua->Tick(enet_time_get());
        for (auto* p : proxies) p->Pump();
        for (auto* m : movers) m->Step();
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
    // joins (through the proxy, if given) and waits to be in the world
    bool Join(Mover& m, const std::string& name, LaggyProxy* proxy = nullptr) {
        std::string error;
        movers.push_back(&m);
        if (proxy) proxies.push_back(proxy);
        if (!m.client.Connect("127.0.0.1", proxy ? proxy->front.port : server.Port(), name, &error)) return false;
        return Until([&] {
            const mdmp::Player* p = Named(name);
            return (p && p->spawned && p->hasPos) || m.client.Closed();
        }, 15000) && !m.client.Closed();
    }
    const mdmp::Player* Named(const std::string& name) {
        for (auto id : server.Players())
            if (server.Get(id)->name == name) return server.Get(id);
        return nullptr;
    }
    uint16_t Wire(const std::string& name) {
        const mdmp::Player* p = Named(name);
        return p ? p->wireId : 0;
    }
};

void TestServer() {
    World w;
    Mover watcher("watcher"), honest("honest"), speeder("speeder");
    CHECK(w.Join(watcher, "Widz"));

    // ---- an honest player through a bad network ----
    LaggyProxy lag(w.server.Port());
    CHECK(w.Join(honest, "Uczciwy", &lag));
    honest.circle = 2000;
    lag.net = {300, 0.1, 5000, 1500};
    lag.started = enet_time_get();
    w.For(15000);
    lag.net = {};
    CHECK(honest.corrections == 0);
    CHECK(Count("violation Uczciwy") == 0);
    CHECK(watcher.seen.count(w.Wire("Uczciwy")));
    const mdmp::Player* h = w.Named("Uczciwy");
    CHECK(h && h->corrections == 0);

    // ---- a speed hack: put back again and again, and nobody sees it get away ----
    CHECK(w.Join(speeder, "Szybki"));
    w.For(300);
    const uint32_t started = enet_time_get();
    speeder.vx = 2500;
    w.For(4000);
    const float seconds = (enet_time_get() - started) / 1000.0f;
    CHECK(speeder.corrections >= 2);
    const uint16_t fast = w.Wire("Szybki");
    CHECK(watcher.furthest[fast] <= 800 * (seconds + 1.5f) + 200);
    CHECK(Count("violation Szybki speed true") >= 2 && Count("[move] Szybki: speed") >= 1);
    // what others draw it with is no faster than the limit
    CHECK(watcher.seen[fast].vx <= 801);
    speeder.vx = 0;
    w.For(1000);

    // ---- a teleport: put back where it was ----
    const float before = speeder.x;
    watcher.furthest[fast] = before;
    const int corrected = speeder.corrections;
    speeder.x += 3000;
    CHECK(w.Until([&] { return speeder.corrections > corrected; }));
    w.For(500);
    CHECK(std::fabs(speeder.lastCorrection.place.x - before) < 1 && std::fabs(speeder.x - before) < 1);
    CHECK(watcher.furthest[fast] < before + 1);
    const mdmp::Player* s = w.Named("Szybki");
    CHECK(s && !s->correcting && s->state.x < before + 1);

    // ---- out of the world and back somewhere else: still checked ----
    speeder.inWorld = false;
    w.For(1500);
    speeder.inWorld = true;
    speeder.x += 20000;
    const int again = speeder.corrections;
    CHECK(w.Until([&] { return speeder.corrections > again; }));
    w.For(800);
    CHECK(std::fabs(speeder.x - before) < 1);

    // ---- the sender's clock cannot run ahead for the others ----
    speeder.clockJump = 600000;
    w.For(600);
    CHECK(static_cast<int32_t>(watcher.seenTime[fast] - enet_time_get()) < 60000);
    speeder.clockJump = 0;

    // ---- limits are the gamemode's ----
    speeder.Say("show");
    CHECK(w.Until([&] { return Count("limits 800 1000 6000 enforce") == 1; }));
    speeder.Say("wrong");
    CHECK(w.Until([&] { return Count("wrong false") == 1; }));
    speeder.Say("faster", "3000");
    w.For(300);
    const int quiet = speeder.corrections;
    speeder.vx = 2500;
    w.For(1500);
    CHECK(speeder.corrections == quiet);
    speeder.vx = 0;
    w.For(300);
    // gone with the resource that set them
    CHECK(w.lua->RestartResource("mv"));
    w.For(500);
    speeder.Say("show");
    CHECK(w.Until([&] { return Count("limits 800 1000 6000 enforce") == 2; }));

    // ---- a gamemode may let a movement stand ----
    Mover free_("free");
    CHECK(w.Join(free_, "Wolny"));
    w.For(300);
    free_.x += 5000;
    w.For(800);
    CHECK(free_.corrections == 0 && Count("violation Wolny speed true") >= 1);
    CHECK(Count("[move] Wolny: speed 5000") == 1 && Count("(let stand)") >= 1);
    CHECK(watcher.furthest[w.Wire("Wolny")] > 4900);

    // ---- a place the server asked for ----
    Mover liar("liar");
    liar.obey = false;  // says it is somewhere else than the place it was sent to
    liar.x = 40000;
    w.movers.push_back(&liar);
    std::string error;
    CHECK(liar.client.Connect("127.0.0.1", w.server.Port(), "Klamca", &error));
    CHECK(w.Until([&] { return liar.corrections >= 1; }));
    CHECK(Count("violation Klamca place true") >= 1);
    CHECK(std::fabs(liar.lastCorrection.place.x) < 1);
    const mdmp::Player* l = w.Named("Klamca");
    CHECK(l && !l->hasPos && !watcher.seen.count(l->wireId));  // nobody has seen it anywhere

    // ---- a client that does not obey: unheard, and after a while the gamemode hears of it (this one removes it) ----
    Mover stubborn("stubborn");
    CHECK(w.Join(stubborn, "Uparty"));
    w.For(300);
    stubborn.obey = false;
    stubborn.x += 3000;
    CHECK(w.Until([&] { return stubborn.corrections >= 1; }));
    const uint16_t u = w.Wire("Uparty");
    w.For(1000);
    CHECK(watcher.furthest[u] < 1);  // others still see it where it was last accepted
    CHECK(w.Until([&] { return !w.Named("Uparty"); }, 14000));
    CHECK(Count("violation Uparty ignored true") == 1 && Count("nie slucha") >= 1);
    CHECK(w.lua->Errors() == 0);
}

// With "movement_check log" nothing is corrected, only written down.
void TestLogOnly() {
    World w(mdmp::core::MoveMode::Log);
    Mover watcher("watcher2"), speeder("speeder2");
    CHECK(w.Join(watcher, "Widz"));
    CHECK(w.Join(speeder, "Szybki"));
    speeder.vx = 2500;
    w.For(2500);
    CHECK(speeder.corrections == 0);
    CHECK(Count("[move] Szybki: speed") >= 1 && Count("(logged)") >= 1 && Count("violation Szybki speed false") >= 1);
    CHECK(watcher.furthest[w.Wire("Szybki")] > 3000);
    speeder.Say("show");
    CHECK(w.Until([&] { return Count("limits 800 1000 6000 log") == 1; }));
    CHECK(w.lua->Errors() == 0);
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_movement_" + std::to_string(enet_time_get()));
    fs::remove_all(g_root);
    fs::create_directories(g_root);
    enet_initialize();
    const std::pair<const char*, void (*)()> tests[] = {{"honest movement", TestHonest},   {"cheats", TestCheats},
                                                        {"a greedy cheat", TestGreedy},    {"places", TestPlace},
                                                        {"the sender's clock", TestSenderClock},
                                                        {"with a server", TestServer},     {"only logging", TestLogOnly}};
    for (const auto& [name, test] : tests) {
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
