// The public server list itself (shared/server_list.h says how it works): one UDP port, one thread, the servers in
// memory only (a restarted list is filled again within a minute, as the servers keep saying they are there).
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../shared/server_list.h"

namespace mdmp::list {

struct ServiceOptions {
    uint16_t port = kDefaultPort;
    std::string bind;                 // empty = every address
    std::string identity = "identity";  // the list's key, made the first time (empty = a new one in memory each start)
    bool allowLocal = false;          // also list servers at private addresses (for tests on one computer)
    size_t perAddress = 8;            // servers from one IP address
    size_t probes = 64;               // servers asked at once
    uint32_t askAgainMs = 20 * 1000;  // a server that says it is there more often is not asked again before this
};

class Service {
public:
    explicit Service(std::function<void(const std::string&)> log);
    ~Service();
    bool Start(const ServiceOptions& options, std::string* error);
    void Stop();
    void Poll(uint32_t timeoutMs);
    uint16_t Port() const { return port_; }
    std::vector<Entry> Servers() const;  // the most players first

private:
    struct Listed {
        Entry entry;
        uint32_t reached = 0, asked = 0;
    };
    struct Probe {
        std::string key, ip;
        uint16_t port = 0;
        std::unique_ptr<Exchange> exchange;
        std::vector<uint32_t> waiting;  // the connections that want to hear the result
    };
    struct Caller {
        ENetPeer* peer = nullptr;
        uint32_t since = 0;
    };

    void Receive(ENetPeer* peer, uint32_t serial, const uint8_t* data, size_t size, uint32_t now);
    void Announce(ENetPeer* peer, uint32_t serial, uint16_t gamePort, uint32_t now);
    void Finish(Probe& probe, uint32_t now);
    void Answer(uint32_t serial, bool listed, const std::string& note);
    void Close(ENetPeer* peer);

    std::function<void(const std::string&)> log_;
    ServiceOptions options_;
    ENetHost* host_ = nullptr;
    uint16_t port_ = 0;
    uint32_t nextSerial_ = 1;
    std::map<uint32_t, Caller> callers_;
    std::map<std::string, Listed> listed_;
    std::vector<Probe> probes_;
};

// A public IPv4 address (not loopback, private, link-local, shared or multicast).
bool IsPublicAddress(const std::string& ip);

}  // namespace mdmp::list
