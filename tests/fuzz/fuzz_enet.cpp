// ENet's own reading of datagrams (third_party/enet). Under it lies DTLS, but anybody can finish that handshake, so what
// ENet reads comes from strangers who have not said a word yet. Two hosts, set up as the server and the client set theirs
// up, are connected in memory; then the case's datagrams go to either of them.
#include <deque>

#include "../../shared/net.h"
#include "../../shared/protocol.h"
#include "fuzz_common.h"

namespace net = mdmp::net;

namespace {

struct Datagram {
    ENetAddress from;
    std::vector<uint8_t> bytes;
};

// One end of the wire: what was sent to it, and where what it sends goes.
struct End {
    std::deque<Datagram> inbox;
    End* other = nullptr;
    ENetAddress self{};
};

int Send(void* context, ENetSocket, const ENetAddress*, const ENetBuffer* buffers, size_t count) {
    End& end = *static_cast<End*>(context);
    Datagram d{end.self, {}};
    for (size_t i = 0; i < count; i++) {
        const auto* bytes = static_cast<const uint8_t*>(buffers[i].data);
        d.bytes.insert(d.bytes.end(), bytes, bytes + buffers[i].dataLength);
    }
    const int size = static_cast<int>(d.bytes.size());
    if (end.other->inbox.size() < 256) end.other->inbox.push_back(std::move(d));
    return size;
}

int Receive(void* context, ENetSocket, ENetAddress* address, ENetBuffer* buffer) {
    End& end = *static_cast<End*>(context);
    if (end.inbox.empty()) return 0;
    const Datagram d = std::move(end.inbox.front());
    end.inbox.pop_front();
    if (d.bytes.empty() || d.bytes.size() > buffer->dataLength) return -2;
    std::memcpy(buffer->data, d.bytes.data(), d.bytes.size());
    *address = d.from;
    return static_cast<int>(d.bytes.size());
}

// Takes everything that came to a host, as its owner would.
void Serve(ENetHost* host) {
    ENetEvent event{};
    for (int i = 0; i < 64 && enet_host_service(host, &event, 0) > 0; i++)
        if (event.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(event.packet);
    enet_host_flush(host);
}

ENetPeer* LivePeer(ENetHost* host) {
    for (size_t i = 0; i < host->peerCount; i++)
        if (host->peers[i].state != ENET_PEER_STATE_DISCONNECTED) return &host->peers[i];
    return nullptr;
}

struct Wire {
    ENetHost* server = nullptr;
    ENetHost* client = nullptr;
    ENetPeer* toServer = nullptr;  // the client's side of the connection
    End atServer, atClient;
    Wire() {
        ENetAddress any{};
        any.host = ENET_HOST_ANY;
        net::SetIp(&any, "127.0.0.1");
        server = enet_host_create(&any, 4, net::kChannelCount, 0, 0);
        client = enet_host_create(nullptr, 1, net::kChannelCount, 0, 0);
        FUZZ_EXPECT(server && client, "no hosts");
        server->maximumPacketSize = mdmp::kMaxServerPacket;  // as server/server.cpp
        server->maximumWaitingData = 4 * 1024 * 1024;
        client->maximumPacketSize = 2 * 1024 * 1024;         // as client/core/client.cpp
        server->mtu = client->mtu = 1200;                    // as shared/secure_transport.cpp
        net::SetIp(&atServer.self, "127.0.0.1");
        net::SetIp(&atClient.self, "127.0.0.2");
        atServer.self.port = 7777;
        atClient.self.port = 40000;
        atServer.other = &atClient;
        atClient.other = &atServer;
        server->transport.context = &atServer;
        client->transport.context = &atClient;
        for (ENetHost* host : {server, client}) {
            host->transport.send = Send;
            host->transport.receive = Receive;
        }
        toServer = enet_host_connect(client, &atServer.self, net::kChannelCount, 0);
        for (int i = 0; i < 10; i++) {
            Serve(client);
            Serve(server);
        }
        FUZZ_EXPECT(toServer && toServer->state == ENET_PEER_STATE_CONNECTED, "the two hosts did not connect");
    }
    ~Wire() {
        enet_host_destroy(client);
        enet_host_destroy(server);
    }
};

// Sends something real, so that there are packets on their way that a datagram can acknowledge or break into.
void SendReal(ENetHost* host, uint8_t channel, size_t size) {
    ENetPeer* peer = LivePeer(host);
    if (!peer) return;
    const std::vector<uint8_t> data(size, 0x5A);
    net::Send(peer, channel, data);
    enet_host_flush(host);
}

}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    FUZZ_EXPECT(enet_initialize() == 0, "ENet did not start");
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    fuzz::Input in(data, size);
    Wire wire;
    for (int op = 0; op < 48 && !in.Empty(); op++) {
        const uint8_t what = in.U8();
        const bool toServer = what & 1;
        ENetHost* host = toServer ? wire.server : wire.client;
        End& end = toServer ? wire.atServer : wire.atClient;
        if ((what >> 1) % 8 == 7) {
            // a real packet leaves the other side or this one; it waits on the wire until something takes it
            const uint8_t channel = in.U8() % net::kChannelCount;
            SendReal(host, channel, 1 + in.U16() % 5000);
            continue;
        }
        Datagram d{toServer ? wire.atClient.self : wire.atServer.self, {}};
        if (what & 2) d.from.port++;  // from somebody else
        const std::string bytes = in.Chunk(4096);
        d.bytes.assign(bytes.begin(), bytes.end());
        // the header names the peer and the session: filled in right, unless the case wants to guess for itself
        if (!(what & 4) && d.bytes.size() >= 2) {
            if (ENetPeer* peer = LivePeer(host)) {
                uint16_t header = static_cast<uint16_t>((d.bytes[0] << 8) | d.bytes[1]);
                const auto id = static_cast<uint16_t>(peer->incomingPeerID);
                header = static_cast<uint16_t>((header & ENET_PROTOCOL_HEADER_FLAG_SENT_TIME) | id |
                                               (peer->incomingSessionID << ENET_PROTOCOL_HEADER_SESSION_SHIFT));
                d.bytes[0] = static_cast<uint8_t>(header >> 8);
                d.bytes[1] = static_cast<uint8_t>(header);
            }
        }
        if (what & 8) end.inbox.clear();  // what was on its way is lost
        end.inbox.push_back(std::move(d));
        Serve(host);
        if (what & 16) Serve(toServer ? wire.client : wire.server);
    }
    Serve(wire.server);
    Serve(wire.client);
    return 0;
}
