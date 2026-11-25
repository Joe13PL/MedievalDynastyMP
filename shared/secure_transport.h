// Every datagram between a server and its clients is DTLS 1.2 (Mbed TLS, third_party/mbedtls). It sits under ENet: ENet
// sees plain datagrams, the network only encrypted ones. There is no way to talk without it.
//
// Who a server is: a key of its own, made the first time it starts, in a self-signed certificate. A client knows a server
// by the SHA-256 fingerprint of that certificate: it remembers the one it saw first (client/core) and refuses another.
// So the first connection is taken on trust; later ones cannot be answered by anybody without the server's key.
//
// Not thread-safe, like ENet: a host and its transport belong to one thread.
#pragma once
#include <filesystem>
#include <functional>
#include <string>

#include "net.h"

namespace mdmp::secure {

constexpr uint32_t kPlainMtu = 1200;  // ENet's datagrams; with DTLS around them they still pass through VPNs and tunnels

struct Identity {
    std::string certificate, key;  // PEM
    std::string fingerprint;       // SHA-256 of the certificate, 64 lower case hex digits
};
bool CreateIdentity(Identity* out, std::string* error);  // only in memory
bool RandomBytes(void* out, size_t size);  // for keys and salts
// <folder>/server.crt and <folder>/server.key; both are made the first time. A damaged or half there identity is an
// error and is never replaced: that would silently turn the server into another one.
bool LoadOrCreateIdentity(const std::filesystem::path& folder, Identity* out, bool* created, std::string* error);

// What a server lets happen before it knows who is talking.
struct Limits {
    size_t sessions = 300;           // encrypted connections at once
    size_t handshakes = 128;         // ... of which not yet set up
    size_t perAddress = 16;          // of either, from one IP address
    double hellosPerSecond = 400;    // first messages looked at, from all addresses together
    double hellosPerAddress = 30;    // ... and from one address, a second
};

struct Statistics {
    size_t established = 0, pending = 0;  // now
    uint64_t handshakes = 0;              // completed
    uint64_t failed = 0;                  // handshakes that went wrong
    uint64_t refused = 0;                 // first messages turned away by the limits
    uint64_t ignored = 0;                 // datagrams that belong to nothing and start nothing
};

// Wraps the datagrams of an ENet host that was just created. The transport belongs to the host and ends with it.
bool AttachServer(ENetHost* host, const Identity& identity, const Limits& limits, std::string* error);
// accept: is this the server we mean? Asked once per connection, before anything of ours is sent to it.
bool AttachClient(ENetHost* host, std::function<bool(const std::string& fingerprint)> accept, std::string* error);

const Statistics* StatisticsOf(const ENetHost* host);  // null without a transport
// A client's transport: why the server cannot be talked to; empty while nothing has gone wrong.
std::string Failure(const ENetHost* host);
bool Refused(const ENetHost* host);  // the failure is that `accept` said no
// A server: the connection from this address is over. Its keys are dropped shortly after, when the last goodbyes are out.
void Forget(ENetHost* host, const ENetAddress& address);

}  // namespace mdmp::secure
