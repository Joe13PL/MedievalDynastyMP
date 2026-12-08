// The public server list (shared/server_list.h, server/list_service.h): a real server tells a real list that it is
// there, the list asks it back and shows it, a launcher's question gets it; what cannot be reached is not shown, and the
// limits hold. Everything in one thread, as the server and the list run it.
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "../server/list_service.h"
#include "../server/server.h"
#include "../shared/protocol.h"

namespace {
int g_checks = 0, g_failures = 0;
#define CHECK(x)                                               \
    do {                                                       \
        g_checks++;                                            \
        if (!(x)) {                                            \
            g_failures++;                                      \
            std::printf("FAILED line %d: %s\n", __LINE__, #x); \
        }                                                      \
    } while (0)

using mdmp::list::Entry;
using mdmp::list::Exchange;

std::vector<std::string> g_said;
bool Said(const std::string& part) {
    for (const auto& line : g_said)
        if (line.find(part) != std::string::npos) return true;
    return false;
}

void Pieces() {
    using mdmp::list::IsPublicAddress;
    CHECK(IsPublicAddress("31.220.91.214"));
    CHECK(IsPublicAddress("8.8.8.8"));
    for (const char* ip : {"127.0.0.1", "10.1.2.3", "192.168.1.10", "172.16.0.1", "172.31.255.255", "169.254.1.1",
                           "100.64.0.1", "0.0.0.0", "224.0.0.1", "255.255.255.255", "1.2.3", "1.2.3.4x", "300.1.1.1", ""})
        CHECK(!IsPublicAddress(ip));
    CHECK(IsPublicAddress("172.32.0.1") && IsPublicAddress("100.128.0.1"));

    std::string host;
    uint16_t port = 0;
    CHECK(mdmp::list::ParseAddress("31.220.91.214:7782", &host, &port) && host == "31.220.91.214" && port == 7782);
    CHECK(mdmp::list::ParseAddress(" lista.example.com ", &host, &port) && host == "lista.example.com" &&
          port == mdmp::list::kDefaultPort);
    CHECK(!mdmp::list::ParseAddress("host:0", &host, &port));
    CHECK(!mdmp::list::ParseAddress("host:70000", &host, &port));
    CHECK(!mdmp::list::ParseAddress(":7782", &host, &port));
    CHECK(!mdmp::list::ParseAddress("a b:1", &host, &port));

    std::vector<Entry> in = {{"1.2.3.4", 7777, "Pierwszy ąę", 3, 50, mdmp::kProtocolVersion},
                             {"5.6.7.8", 7778, "Drugi", 0, 10, 1}};
    std::vector<Entry> out;
    CHECK(mdmp::list::ReadServerList(mdmp::list::ServerListMessage(in), &out));
    CHECK(out.size() == 2 && out[0].name == "Pierwszy ąę" && out[0].players == 3 && out[1].port == 7778 &&
          out[1].protocol == 1);
    in[1].host = "evil.example.com";  // the list writes addresses; anything else is left out
    CHECK(mdmp::list::ReadServerList(mdmp::list::ServerListMessage(in), &out) && out.size() == 1);
    auto spoiled = mdmp::list::ServerListMessage(in);
    spoiled.pop_back();
    CHECK(!mdmp::list::ReadServerList(spoiled, &out) && out.empty());
    CHECK(!mdmp::list::ReadServerList({}, &out));
    bool listed = true;
    std::string note;
    CHECK(!mdmp::list::ReadAnnounced(mdmp::list::ListQueryMessage(), &listed, &note));
}

struct Bench {
    mdmp::Server server{[](const std::string&) {}};
    mdmp::list::Service list{[](const std::string& line) { g_said.push_back("(list) " + line); }};
    bool up = false;

    explicit Bench(mdmp::list::ServiceOptions options) {
        mdmp::ServerConfig config;
        config.port = 0;
        config.bind = "127.0.0.1";
        config.identity = "";
        config.name = "Serwer z listy";
        std::string error;
        CHECK(server.Start(config, &error));
        options.port = 0;
        options.bind = "127.0.0.1";
        options.identity = "";
        CHECK(list.Start(options, &error));
        if (!error.empty()) std::printf("  %s\n", error.c_str());
        up = true;
    }
    std::string ListAddress() const { return "127.0.0.1:" + std::to_string(list.Port()); }
    void Step() {
        if (up) server.Poll(0);
        list.Poll(1);
    }
    bool Until(const std::function<bool()>& done, uint32_t ms = 8000, const std::function<void()>& more = {}) {
        const uint32_t start = enet_time_get();
        while (enet_time_get() - start < ms) {
            Step();
            if (more) more();
            if (done()) return true;
        }
        return false;
    }
    // one question to the list, answered
    bool Ask(const std::vector<uint8_t>& question, std::vector<uint8_t>* answer) {
        Exchange exchange;
        std::string error;
        if (!exchange.Start("127.0.0.1", list.Port(), question, 6000, &error)) return false;
        Until([&] { return exchange.Step(); });
        *answer = exchange.Answer();
        return exchange.Answered();
    }
    std::vector<Entry> Fetched() {
        std::vector<uint8_t> answer;
        std::vector<Entry> out;
        if (Ask(mdmp::list::ListQueryMessage(), &answer)) CHECK(mdmp::list::ReadServerList(answer, &out));
        return out;
    }
};

void Listed() {
    mdmp::list::ServiceOptions options;
    options.allowLocal = true;
    options.askAgainMs = 0;
    Bench bench(options);
    CHECK(bench.Fetched().empty());

    // the server says it is there; the list asks it back, then answers
    mdmp::list::Announcer announcer;
    std::string error;
    CHECK(announcer.Start(bench.ListAddress(), bench.server.Port(), &error));
    const auto say = [](const std::string& line) { g_said.push_back(line); };
    CHECK(bench.Until([] { return Said("[list] on the public list"); }, 8000,
                      [&] { announcer.Tick(enet_time_get(), say); }));
    CHECK(Said("as 'Serwer z listy'"));
    CHECK(Said("(list) listed 127.0.0.1:" + std::to_string(bench.server.Port())));
    const auto servers = bench.Fetched();
    CHECK(servers.size() == 1);
    if (!servers.empty()) {
        CHECK(servers[0].host == "127.0.0.1" && servers[0].port == bench.server.Port());
        CHECK(servers[0].name == "Serwer z listy" && servers[0].protocol == mdmp::kProtocolVersion);
        CHECK(servers[0].maxPlayers == bench.server.Config().maxPlayers);
    }
    // the next time is a minute later: nothing more is said meanwhile
    const size_t lines = g_said.size();
    bench.Until([] { return false; }, 300, [&] { announcer.Tick(enet_time_get(), say); });
    CHECK(g_said.size() == lines);

    // a server that no longer answers is taken off at its next announcement
    bench.server.Stop();
    bench.up = false;
    std::vector<uint8_t> answer;
    CHECK(bench.Ask(mdmp::list::AnnounceMessage(servers.empty() ? 1 : servers[0].port), &answer));
    bool listed = true;
    std::string note;
    CHECK(mdmp::list::ReadAnnounced(answer, &listed, &note) && !listed);
    CHECK(note.find("could not reach") != std::string::npos);
    CHECK(Said("(list) took off"));
    CHECK(bench.Fetched().empty());
}

void Refused() {
    // a list for the internet does not show private addresses
    {
        Bench bench(mdmp::list::ServiceOptions{});
        std::vector<uint8_t> answer;
        CHECK(bench.Ask(mdmp::list::AnnounceMessage(bench.server.Port()), &answer));
        bool listed = true;
        std::string note;
        CHECK(mdmp::list::ReadAnnounced(answer, &listed, &note) && !listed);
        CHECK(note.find("only public addresses") != std::string::npos);
        CHECK(bench.Fetched().empty());
    }
    // nothing at that port
    mdmp::list::ServiceOptions options;
    options.allowLocal = true;
    options.perAddress = 2;
    Bench bench(options);
    {
        std::vector<uint8_t> answer;
        CHECK(bench.Ask(mdmp::list::AnnounceMessage(9), &answer));  // the discard port: nothing answers there
        bool listed = true;
        std::string note;
        CHECK(mdmp::list::ReadAnnounced(answer, &listed, &note) && !listed);
        CHECK(note.find("could not reach this server at 127.0.0.1:9") != std::string::npos);
    }
    // more servers from one address than the list takes: the third is refused while two are being asked
    Exchange a, b, c;
    std::string error;
    CHECK(a.Start("127.0.0.1", bench.list.Port(), mdmp::list::AnnounceMessage(11), 8000, &error));
    CHECK(b.Start("127.0.0.1", bench.list.Port(), mdmp::list::AnnounceMessage(12), 8000, &error));
    bench.Until([&] { return false; }, 400, [&] { a.Step(), b.Step(); });
    CHECK(c.Start("127.0.0.1", bench.list.Port(), mdmp::list::AnnounceMessage(13), 8000, &error));
    CHECK(bench.Until([&] { return c.Step(); }, 3000, [&] { a.Step(), b.Step(); }));
    bool listed = true;
    std::string note;
    CHECK(c.Answered() && mdmp::list::ReadAnnounced(c.Answer(), &listed, &note) && !listed);
    CHECK(note.find("too many servers from 127.0.0.1") != std::string::npos);
    bench.Until([&] { return a.Over() && b.Over(); }, 8000, [&] { a.Step(), b.Step(); });

    // anything else is not answered
    std::vector<uint8_t> answer;
    mdmp::Writer junk(mdmp::Msg::Hello);
    junk.U32(mdmp::kMagic);
    CHECK(!bench.Ask(junk.Data(), &answer));
}

}  // namespace

int main() {
    Pieces();
    Listed();
    Refused();
    for (const auto& line : g_said) std::printf("  %s\n", line.c_str());
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
