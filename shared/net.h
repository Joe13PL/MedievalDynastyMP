// Transport: ENet (zpl-c/enet 2.7.0, MIT, third_party/enet) in IPv4-only mode.
// Include ENet only through this header so every translation unit uses the same build options.
#pragma once
#ifndef ENET_IPV4_ONLY
#define ENET_IPV4_ONLY 1
#endif
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "../third_party/enet/enet.h"

namespace mdmp::net {

constexpr uint8_t kChanEvents = 0;    // reliable, ordered: handshake, chat, UI commands, manifest
constexpr uint8_t kChanMovement = 1;  // unreliable, unsequenced: movement and snapshots
constexpr uint8_t kChanFiles = 2;     // reliable, ordered: asset transfer (its own channel, so a download never delays events)
constexpr size_t kChannelCount = 3;

// Dotted IPv4. Do not use enet_address_set_host_ip: in IPv4-only mode ENet 2.7.0 parses it as IPv6 on POSIX (found in G3MP).
inline bool SetIp(ENetAddress* a, const char* s) {
    unsigned v[4];
    char tail = 0;
    if (!s || std::sscanf(s, "%u.%u.%u.%u%c", &v[0], &v[1], &v[2], &v[3], &tail) != 4) return false;
    for (unsigned x : v)
        if (x > 255) return false;
    const uint8_t b[4] = {static_cast<uint8_t>(v[0]), static_cast<uint8_t>(v[1]), static_cast<uint8_t>(v[2]), static_cast<uint8_t>(v[3])};
    std::memcpy(&a->host, b, 4);
    return true;
}
// A dotted address or a host name.
inline bool SetHost(ENetAddress* a, const char* s) { return SetIp(a, s) || enet_address_set_host(a, s) == 0; }

inline bool Send(ENetPeer* peer, uint8_t channel, const std::vector<uint8_t>& data) {
    if (!peer) return false;  // nobody there: a figure the server moves has no connection
    const enet_uint32 flags = channel == kChanMovement ? ENET_PACKET_FLAG_UNSEQUENCED : ENET_PACKET_FLAG_RELIABLE;
    ENetPacket* packet = enet_packet_create(data.data(), data.size(), flags);
    if (!packet) return false;
    if (enet_peer_send(peer, channel, packet) != 0) {
        enet_packet_destroy(packet);
        return false;
    }
    return true;
}

}  // namespace mdmp::net
