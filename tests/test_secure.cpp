// The encrypted transport: nothing readable on the wire, the server's key, lost, replayed and mangled datagrams, floods
// and the limits. A proxy between client and server plays the network: it sees, loses, repeats and spoils datagrams.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../server/server.h"

namespace fs = std::filesystem;
using Type = mdmp::ClientEvent::Type;
using Bytes = std::vector<uint8_t>;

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

uint32_t g_seed = 2463534242u;  // another one as the first argument explores other cases

struct Random {
    uint32_t state = g_seed;
    uint32_t operator()() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
};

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

ENetAddress Local(uint16_t port) {
    ENetAddress a{};
    mdmp::net::SetIp(&a, "127.0.0.1");
    a.port = port;
    return a;
}

// One client's way to the server.
struct Proxy {
    Socket front, back;  // the client talks to front; the server sees back
    ENetAddress server, client{};
    bool haveClient = false;
    unsigned lossPercent = 0;
    Random random;
    std::vector<Bytes> toServer, toClient;  // everything that passed, as it was on the wire
    std::string story;                      // one letter a datagram: > < passed on, x X lost (client's, server's)
    explicit Proxy(uint16_t serverPort) : server(Local(serverPort)) {}
    void Pump() {
        ENetAddress from{};
        Bytes data;
        for (int i = 0; i < 256 && front.Receive(&from, &data); i++) {
            client = from;
            haveClient = true;
            toServer.push_back(data);
            const bool passes = random() % 100 >= lossPercent;
            story += passes ? '>' : 'x';
            if (passes) back.Send(server, data);
        }
        for (int i = 0; i < 256 && back.Receive(&from, &data); i++) {
            toClient.push_back(data);
            const bool passes = random() % 100 >= lossPercent;
            story += passes ? '<' : 'X';
            if (haveClient && passes) front.Send(client, data);
        }
    }
};

struct TestClient {
    mdmp::Client client;
    std::vector<mdmp::ClientEvent> events;
    TestClient(const std::string& name) : client(g_root / name / "cache", g_root / name / "known_servers.txt") {}
    void Drain() {
        client.Poll(0);
        mdmp::ClientEvent e;
        while (client.NextEvent(&e)) events.push_back(std::move(e));
    }
    const mdmp::ClientEvent* Find(Type type, const std::string& part = "") const {
        for (const auto& e : events)
            if (e.type == type && (part.empty() || (e.text + "|" + e.data).find(part) != std::string::npos)) return &e;
        return nullptr;
    }
    void Say(const std::string& text) { client.UiEvent("echo:ui/echo.rml", "say", {{"t", text}}); }
    const mdmp::ClientEvent* Heard(const std::string& part) const { return Find(Type::UiData, part); }
};

struct World {
    mdmp::Server server{[](const std::string& s) { g_log.push_back(s); }};
    std::vector<Proxy*> proxies;
    std::vector<TestClient*> clients;
    uint16_t port = 0;
    explicit World(mdmp::ServerConfig config = Config()) {
        std::string error;
        CHECK(server.Start(config, &error));
        if (!error.empty()) std::printf("  %s\n", error.c_str());
        port = server.Port();
        CHECK(server.SetAssets("echo", {{"ui/echo.rml", "<rml/>"}}, &error));
        server.hooks.join = [this](mdmp::PlayerId id) { server.ShowUi(id, "echo:ui/echo.rml", "echo/ui/echo.rml", false, "{}"); };
        server.hooks.uiEvent = [this](mdmp::PlayerId id, const std::string& doc, const std::string&, const mdmp::UiValues& values) {
            if (doc != "echo:ui/echo.rml" || values.empty()) return;
            g_log.push_back("[echo] " + server.Get(id)->name + ": " + values[0].second);
            for (auto other : server.Players()) server.SetUiData(other, doc, "{\"t\":\"" + values[0].second + "\"}");
        };
    }
    static mdmp::ServerConfig Config() {
        mdmp::ServerConfig config;
        config.port = 0;
        config.bind = "127.0.0.1";
        config.identity = "";
        config.downloadKBps = 20000;
        return config;
    }
    void Step() {
        server.Poll(1);
        for (auto* p : proxies) p->Pump();
        for (auto* c : clients) c->Drain();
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
    bool Join(TestClient& c, const std::string& name, uint16_t at, uint32_t ms = 6000) {
        std::string error;
        if (!c.client.Connect("127.0.0.1", at, name, &error)) return false;
        if (!Until([&] { return c.client.Joined() || c.client.Closed(); }, ms) || !c.client.Joined()) return false;
        // with the echo window the player can say things
        return Until([&] { return c.Find(Type::UiShow, "{}") != nullptr || c.client.Closed(); }, ms) && !c.client.Closed();
    }
};

bool Contains(const std::vector<Bytes>& datagrams, const std::string& text) {
    for (const Bytes& d : datagrams)
        if (std::search(d.begin(), d.end(), text.begin(), text.end()) != d.end()) return true;
    return false;
}

void TestIdentity() {
    const fs::path folder = g_root / "identity";
    mdmp::secure::Identity first, again, other;
    bool created = false;
    std::string error;
    CHECK(mdmp::secure::LoadOrCreateIdentity(folder, &first, &created, &error) && created);
    CHECK(first.fingerprint.size() == 64);
    CHECK(first.certificate.find("BEGIN CERTIFICATE") != std::string::npos && first.key.find("PRIVATE KEY") != std::string::npos);
    CHECK(mdmp::secure::LoadOrCreateIdentity(folder, &again, &created, &error) && !created);
    CHECK(again.fingerprint == first.fingerprint);
    CHECK(mdmp::secure::CreateIdentity(&other, &error) && other.fingerprint != first.fingerprint);
    // a key that belongs to another certificate, a spoilt file and a missing one are errors; nothing is made anew
    auto write = [&](const char* name, const std::string& text) { std::ofstream(folder / name, std::ios::binary | std::ios::trunc) << text; };
    write("server.key", other.key);
    CHECK(!mdmp::secure::LoadOrCreateIdentity(folder, &again, &created, &error) && error.find("damaged") != std::string::npos);
    write("server.key", "not a key");
    CHECK(!mdmp::secure::LoadOrCreateIdentity(folder, &again, &created, &error) && !created);
    fs::remove(folder / "server.key");
    CHECK(!mdmp::secure::LoadOrCreateIdentity(folder, &again, &created, &error) && error.find("incomplete") != std::string::npos);
    CHECK(!fs::exists(folder / "server.key"));
    write("server.key", first.key);
    CHECK(mdmp::secure::LoadOrCreateIdentity(folder, &again, &created, &error) && again.fingerprint == first.fingerprint);
    // a server with a damaged identity does not start
    write("server.crt", "spoilt");
    mdmp::Server server{[](const std::string&) {}};
    mdmp::ServerConfig config = World::Config();
    config.identity = folder.string();
    CHECK(!server.Start(config, &error));
}

// What an observer of the network sees: nothing of what was said. And what an attacker on it can do with what was seen.
void TestWire() {
    mdmp::ServerConfig config = World::Config();
    config.name = "NazwaSerweraQQQ";
    World w(config);
    const std::string secretFile = "<rml><body>SEKRETNA-TRESC-PLIKU-1234567890</body></rml>";
    std::string error;
    CHECK(w.server.SetAssets("tajny", {{"ui/sekret.rml", secretFile}}, &error));
    Proxy proxy(w.port);
    w.proxies = {&proxy};
    TestClient a("wire");
    w.clients = {&a};
    CHECK(w.Join(a, "Tajemniczy", proxy.front.port));
    CHECK(w.Until([&] { return a.client.AssetsComplete(); }));
    a.Say("haslo-do-skrzyni-XYZZY");
    CHECK(w.Until([&] { return a.Heard("XYZZY") != nullptr; }));
    CHECK(proxy.toServer.size() > 5 && proxy.toClient.size() > 5);
    for (const char* secret : {"Tajemniczy", "XYZZY", "haslo", "SEKRETNA-TRESC", "sekret.rml", "tajny", "NazwaSerwera"}) {
        const bool visible = Contains(proxy.toServer, secret) || Contains(proxy.toClient, secret);
        CHECK(!visible);
        if (visible) std::printf("  visible on the wire: %s\n", secret);
    }
    // every datagram is a DTLS 1.2 record (or the first hello, which says 1.0 on the record, as DTLS does)
    bool records = true;
    for (const auto* list : {&proxy.toServer, &proxy.toClient})
        for (const Bytes& d : *list) records = records && d.size() > 13 && d[0] >= 20 && d[0] <= 23 && d[1] == 0xFE;
    CHECK(records);
    CHECK(fs::exists(g_root / "wire" / "known_servers.txt"));

    // ---- the recorded datagrams sent again ----
    const int heard = Count("[echo] Tajemniczy");
    const int joins = Count("[join]");
    const std::vector<Bytes> recorded = proxy.toServer;
    for (int round = 0; round < 3; round++) {
        for (const Bytes& d : recorded) proxy.back.Send(proxy.server, d);
        w.For(150);
    }
    CHECK(Count("[echo] Tajemniczy") == heard && Count("[join]") == joins);
    CHECK(w.server.Players().size() == 1);
    a.Say("po powtorce");  // the connection still works, not only until ENet notices
    CHECK(w.Until([&] { return a.Heard("po powtorce") != nullptr; }, 3000));

    // ---- two forgeries that each used to end the connection ----
    {
        Bytes data;
        for (const Bytes& d : recorded)
            if (d[0] == 23) data = d;  // a datagram of the player's own
        CHECK(!data.empty());
        Bytes tail = data;
        tail.push_back(0x41);  // stray bytes behind a good record
        tail.push_back(0x42);
        proxy.back.Send(proxy.server, tail);
        proxy.back.Send(proxy.server, {21, 0xFE, 0xFD, 0, 0, 0, 0, 0, 0, 0, 9, 0, 2, 2, 40});  // "fatal alert", in the clear
        w.For(300);
        CHECK(w.server.Connections()->established == 1);
        a.Say("po falszywkach");
        CHECK(w.Until([&] { return a.Heard("po falszywkach") != nullptr; }, 3000));
    }

    // ---- the same datagrams spoilt: from the player's address and from others ----
    Random random;
    {
        Socket stranger;
        int sent = 0;
        while (sent < 20000) {
            for (const Bytes& original : recorded) {
                Bytes d = original;
                switch (random() % 7) {
                case 0:
                    for (int i = 0; i < 1 + static_cast<int>(random() % 4); i++) d[random() % d.size()] ^= static_cast<uint8_t>(1u << (random() % 8));
                    break;
                case 1: d.resize(1 + random() % d.size()); break;
                case 2: d.insert(d.end(), random() % 200, static_cast<uint8_t>(random())); break;
                case 3:
                    for (size_t i = 13; i < d.size(); i++) d[i] = static_cast<uint8_t>(random());
                    break;
                case 4:  // well formed, but of another kind or another epoch
                    d[0] = static_cast<uint8_t>(20 + random() % 4);
                    d[3] = 0;
                    d[4] = static_cast<uint8_t>(random() % 3);
                    d[10] = static_cast<uint8_t>(random());
                    break;
                case 5: {  // two records in one datagram, the second one possibly cut short
                    const Bytes& other = recorded[random() % recorded.size()];
                    d.insert(d.end(), other.begin(), other.begin() + 1 + random() % other.size());
                    break;
                }
                default: {  // a plaintext record of any kind with a body of noise, as long as it says
                    Bytes forged = {static_cast<uint8_t>(20 + random() % 4), 0xFE, 0xFD, 0, static_cast<uint8_t>(random() % 2),
                                    0, 0, 0, 0, 0, static_cast<uint8_t>(random()), 0, static_cast<uint8_t>(1 + random() % 120)};
                    for (int i = 0; i < forged[12]; i++) forged.push_back(static_cast<uint8_t>(random()));
                    d = forged;
                }
                }
                (random() % 2 ? proxy.back : stranger).Send(proxy.server, d);
                if (++sent % 32 == 0) w.Step();
            }
        }
    }
    w.For(1500);
    CHECK(w.server.Players().size() == 1 && w.server.Connections()->established == 1);
    a.Say("po burzy");
    CHECK(w.Until([&] { return a.Heard("po burzy") != nullptr; }));
}

void TestLoss() {
    World w;
    std::string big(120 * 1024, 'x');
    for (size_t i = 0; i < big.size(); i++) big[i] = static_cast<char>(i * 7 + i / 251);
    std::string error;
    CHECK(w.server.SetAssets("duzy", {{"ui/big.png", big}}, &error));
    Proxy proxy(w.port);
    proxy.lossPercent = 20;  // both ways, from the first datagram on: the handshake has to survive it
    w.proxies = {&proxy};
    TestClient a("loss");
    w.clients = {&a};
    CHECK(w.Join(a, "Anna", proxy.front.port, 20000));
    if (!a.client.Joined()) {
        for (const auto& e : a.events) std::printf("  client event %d: %s\n", static_cast<int>(e.type), e.text.c_str());
        const auto* n = w.server.Connections();
        std::printf("  server: established %zu pending %zu handshakes %llu failed %llu refused %llu ignored %llu\n",
                    n->established, n->pending, static_cast<unsigned long long>(n->handshakes),
                    static_cast<unsigned long long>(n->failed), static_cast<unsigned long long>(n->refused),
                    static_cast<unsigned long long>(n->ignored));
        std::printf("  story: %s\n", proxy.story.substr(0, 80).c_str());
        for (const auto* list : {&proxy.toServer, &proxy.toClient}) {
            std::printf("  %s:", list == &proxy.toServer ? "to server" : "to client");
            for (size_t i = 0; i < list->size() && i < 40; i++)
                std::printf(" %d/e%d/%d(%zu)", (*list)[i][0], (*list)[i][4], (*list)[i].size() > 13 ? (*list)[i][13] : -1, (*list)[i].size());
            std::printf("\n");
        }
    }
    for (int i = 0; i < 5; i++) a.Say("wiadomosc " + std::to_string(i));
    CHECK(w.Until([&] { return a.Heard("wiadomosc 4") && a.client.AssetsComplete(); }, 30000));
    for (int i = 0; i < 5; i++) CHECK(a.Heard("wiadomosc " + std::to_string(i)) != nullptr);
}

void TestServerKey() {
    mdmp::ServerConfig config = World::Config();
    config.identity = (g_root / "key-a").string();
    auto w = std::make_unique<World>(config);
    const uint16_t port = w->port;
    const std::string keyA = w->server.Fingerprint();
    TestClient a("trust");
    w->clients = {&a};
    CHECK(w->Join(a, "Anna", port));
    a.client.Disconnect();
    w->For(200);

    // ---- the same address, another key ----
    w.reset();
    config.identity = (g_root / "key-b").string();
    config.port = port;
    World second(config);
    CHECK(second.server.Fingerprint() != keyA);
    second.clients = {&a};
    a.events.clear();
    const int joins = Count("[join]");
    CHECK(!second.Join(a, "Anna", port));
    CHECK(a.Find(Type::Disconnected, "not the server this client knows") != nullptr);
    CHECK(a.Find(Type::Disconnected, second.server.Fingerprint()) != nullptr);
    second.For(500);
    CHECK(Count("[join]") == joins && second.server.Players().empty());
    // it stays refused: what is remembered is not replaced by itself
    a.events.clear();
    CHECK(!second.Join(a, "Anna", port));
    // a demanded key wins over what is remembered, both ways
    TestClient b("demand");
    second.clients = {&b};
    b.client.ExpectFingerprint(keyA);
    CHECK(!second.Join(b, "Bartek", port));
    CHECK(b.Find(Type::Disconnected, "not the server") != nullptr);
    CHECK(!fs::exists(g_root / "demand" / "known_servers.txt"));  // nothing was learnt from a refused server
    b.client.ExpectFingerprint(second.server.Fingerprint());
    CHECK(second.Join(b, "Bartek", port));
    // asking who is there needs no trust, and shows the key
    b.client.Disconnect();
    second.For(200);
}

void TestLimits() {
    mdmp::ServerConfig config = World::Config();
    config.perAddress = 4;
    config.maxPlayers = 50;
    World w(config);
    std::vector<std::unique_ptr<TestClient>> clients;
    for (int i = 0; i < 8; i++) {
        clients.push_back(std::make_unique<TestClient>("limit" + std::to_string(i)));
        std::string error;
        CHECK(clients.back()->client.Connect("127.0.0.1", w.port, "Gracz" + std::to_string(i), &error));
        w.clients.push_back(clients.back().get());
    }
    w.For(4000);
    CHECK(w.server.Players().size() == 4);
    CHECK(w.server.Connections()->established == 4 && w.server.Connections()->refused > 0);
    // one leaves: its place is free again for the same address
    TestClient* leaver = nullptr;
    for (auto& c : clients)
        if (c->client.Joined() && !leaver) leaver = c.get();
    CHECK(leaver != nullptr);
    if (!leaver) return;
    leaver->client.Disconnect();
    CHECK(w.Until([&] { return w.server.Connections()->established == 3; }, 6000));
    TestClient next("limit-next");
    w.clients = {&next};
    CHECK(w.Join(next, "Nastepny", w.port));
}

// First hellos from many ports: the server keeps nothing for them, and the player who is there does not notice.
void TestFloods() {
    World w;
    TestClient a("flood");
    Bytes hello;
    {
        Proxy proxy(w.port);
        w.proxies = {&proxy};
        w.clients = {&a};
        CHECK(w.Join(a, "Anna", proxy.front.port));
        hello = proxy.toServer.front();  // a real first hello, without a cookie
        a.client.Disconnect();
        w.For(300);  // the goodbye still has to get through
        w.proxies.clear();
    }
    TestClient b("flood-b");
    w.clients = {&b};
    CHECK(w.Join(b, "Bartek", w.port));
    const auto before = *w.server.Connections();
    std::vector<std::unique_ptr<Socket>> sockets;
    for (int i = 0; i < 60; i++) sockets.push_back(std::make_unique<Socket>());
    const ENetAddress server = Local(w.port);
    Random random;
    for (int round = 0; round < 20; round++) {
        for (auto& s : sockets) {
            s->Send(server, hello);
            Bytes noise(1 + random() % 600);
            for (auto& byte : noise) byte = static_cast<uint8_t>(random());
            s->Send(server, noise);
        }
        w.For(20);
    }
    w.For(300);
    const auto& after = *w.server.Connections();
    CHECK(after.refused > before.refused + 200);  // most hellos are not even looked at
    CHECK(after.ignored > before.ignored + 200);
    CHECK(after.pending == 0);                    // a hello without a cookie leaves nothing behind
    CHECK(after.established == 1);
    b.Say("nadal tu jestem");
    CHECK(w.Until([&] { return b.Heard("nadal tu jestem") != nullptr; }));
    w.For(1500);  // this address may say hello again
    TestClient c("flood-c");
    w.clients = {&b, &c};
    CHECK(w.Join(c, "Celina", w.port));
}

// Asking without joining shows the key too.
void TestQuery() {
    World w;
    mdmp::ServerInfo info;
    bool ok = false, done = false;
    HANDLE thread = nullptr;
    struct Ask {
        uint16_t port;
        mdmp::ServerInfo* info;
        bool *ok, *done;
    } ask{w.port, &info, &ok, &done};
    thread = CreateThread(nullptr, 0, [](void* p) -> DWORD {
        auto* a = static_cast<Ask*>(p);
        *a->ok = mdmp::QueryServer("127.0.0.1", a->port, 4000, a->info);
        *a->done = true;
        return 0;
    }, &ask, 0, nullptr);
    const uint32_t start = enet_time_get();
    while (!done && enet_time_get() - start < 5000) w.server.Poll(1);
    WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    CHECK(ok && info.fingerprint == w.server.Fingerprint() && info.name == "MDMP server");
}

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) g_seed = static_cast<uint32_t>(std::strtoul(argv[1], nullptr, 10)) | 1;
    g_root = fs::temp_directory_path() / ("mdmp_secure_" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(g_root);
    fs::create_directories(g_root);
    enet_initialize();
    const std::pair<const char*, void (*)()> tests[] = {{"identity", TestIdentity}, {"wire", TestWire},     {"loss", TestLoss},
                                                        {"server key", TestServerKey}, {"limits", TestLimits}, {"floods", TestFloods},
                                                        {"query", TestQuery}};
    for (const auto& [name, test] : tests) {
        const uint32_t start = enet_time_get();
        std::printf("== %s\n", name);
        test();
        std::printf("   %u ms\n", enet_time_get() - start);
    }
    enet_deinitialize();
    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    if (g_failures)
        for (size_t i = g_log.size() > 30 ? g_log.size() - 30 : 0; i < g_log.size(); i++) std::printf("  log: %s\n", g_log[i].c_str());
    return g_failures ? 1 : 0;
}
