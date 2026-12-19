// What a stranger can send: the datagrams under the encryption (shared/secure_transport.cpp and Mbed TLS), then ENet on
// top. A server and a client talk in memory, and the case does with each datagram on its way what somebody in between
// could: changes it, cuts it, drops it, sends it twice, sends it from elsewhere, or puts its own in between.
//
// secure_transport.cpp is compiled into this program with its socket calls led here; nothing of it is changed.
#define enet_socket_send mdmp_fuzz_socket_send
#define enet_socket_receive mdmp_fuzz_socket_receive
#include "../../shared/secure_transport.cpp"
#undef enet_socket_send
#undef enet_socket_receive

#include <deque>

#include "../../shared/protocol.h"
#include "fuzz_common.h"

namespace {

struct Datagram {
    ENetAddress from;
    std::vector<uint8_t> bytes;
};

struct End {
    ENetSocket socket{};
    ENetAddress self{};
    std::deque<Datagram> inbox;
};

End g_server, g_client;
std::deque<Datagram> g_toServer, g_toClient;  // on their way: the case has its say before they arrive

}  // namespace

extern "C" int mdmp_fuzz_socket_send(ENetSocket socket, const ENetAddress*, const ENetBuffer* buffers, size_t count) {
    const bool fromClient = socket == g_client.socket;
    Datagram d{fromClient ? g_client.self : g_server.self, {}};
    for (size_t i = 0; i < count; i++) {
        const auto* bytes = static_cast<const uint8_t*>(buffers[i].data);
        d.bytes.insert(d.bytes.end(), bytes, bytes + buffers[i].dataLength);
    }
    const int size = static_cast<int>(d.bytes.size());
    auto& way = fromClient ? g_toServer : g_toClient;
    if (way.size() < 256) way.push_back(std::move(d));
    return size;
}

extern "C" int mdmp_fuzz_socket_receive(ENetSocket socket, ENetAddress* address, ENetBuffer* buffers, size_t) {
    End& end = socket == g_client.socket ? g_client : g_server;
    if (end.inbox.empty()) return 0;
    const Datagram d = std::move(end.inbox.front());
    end.inbox.pop_front();
    if (d.bytes.empty() || d.bytes.size() > buffers[0].dataLength) return -2;
    std::memcpy(buffers[0].data, d.bytes.data(), d.bytes.size());
    *address = d.from;
    return static_cast<int>(d.bytes.size());
}

namespace {

mdmp::secure::Identity g_identity;

void Serve(ENetHost* host) {
    ENetEvent event{};
    for (int i = 0; i < 32 && enet_host_service(host, &event, 0) > 0; i++)
        if (event.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(event.packet);
    enet_host_flush(host);
}

// One datagram on its way, as the case lets it arrive.
void Deliver(fuzz::Input& in, Datagram d, End& to) {
    const uint8_t how = in.Empty() ? 0 : in.U8();
    switch (how % 10) {
    case 1: {  // some bytes changed
        for (int n = 1 + (how >> 4) % 4; n > 0 && !d.bytes.empty(); n--) d.bytes[in.U16() % d.bytes.size()] ^= in.U8();
        break;
    }
    case 2: d.bytes.resize(d.bytes.empty() ? 0 : in.U16() % d.bytes.size()); break;  // cut short
    case 3: return;                                                                 // lost
    case 4: to.inbox.push_back(d); break;                                           // twice
    case 5: d.from.port = static_cast<uint16_t>(in.U16() | 1); break;               // from elsewhere
    case 6: {  // something else with it
        const std::string more = in.Chunk(2048);
        d.bytes.insert(d.bytes.end(), more.begin(), more.end());
        break;
    }
    case 7: {  // something of the case's own, before it
        Datagram own{d.from, {}};
        const std::string bytes = in.Chunk(4096);
        own.bytes.assign(bytes.begin(), bytes.end());
        to.inbox.push_back(std::move(own));
        break;
    }
    case 8: {  // a piece of the case's own put into it
        const std::string piece = in.Chunk(512);
        const size_t at = d.bytes.empty() ? 0 : in.U16() % d.bytes.size();
        for (size_t i = 0; i < piece.size() && at + i < d.bytes.size(); i++) d.bytes[at + i] = static_cast<uint8_t>(piece[i]);
        break;
    }
    default: break;  // as it was
    }
    to.inbox.push_back(std::move(d));
}

}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    std::string error;
    FUZZ_EXPECT(enet_initialize() == 0, "ENet did not start");
    FUZZ_EXPECT(mdmp::secure::CreateIdentity(&g_identity, &error), "no identity: " + error);
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    fuzz::Input in(data, size);
    g_toServer.clear();
    g_toClient.clear();
    g_server.inbox.clear();
    g_client.inbox.clear();

    ENetAddress any{};
    mdmp::net::SetIp(&any, "127.0.0.1");
    ENetHost* server = enet_host_create(&any, 4, mdmp::net::kChannelCount, 0, 0);
    ENetHost* client = enet_host_create(nullptr, 1, mdmp::net::kChannelCount, 0, 0);
    FUZZ_EXPECT(server && client, "no hosts");
    server->maximumPacketSize = mdmp::kMaxServerPacket;
    server->maximumWaitingData = 4 * 1024 * 1024;
    client->maximumPacketSize = 2 * 1024 * 1024;
    g_server.socket = server->socket;
    g_client.socket = client->socket;
    mdmp::net::SetIp(&g_server.self, "127.0.0.1");
    g_server.self.port = 7777;
    mdmp::net::SetIp(&g_client.self, "127.0.0.2");
    g_client.self.port = 40000;

    std::string error;
    FUZZ_EXPECT(mdmp::secure::AttachServer(server, g_identity, {}, &error), "server: " + error);
    const std::string expected = g_identity.fingerprint;
    FUZZ_EXPECT(mdmp::secure::AttachClient(client, [expected](const std::string& key) { return key == expected; }, &error),
                "client: " + error);
    ENetPeer* peer = enet_host_connect(client, &g_server.self, mdmp::net::kChannelCount, 0);

    bool talked = false;
    for (int round = 0; round < 40; round++) {
        Serve(client);
        while (!g_toServer.empty()) {
            Datagram d = std::move(g_toServer.front());
            g_toServer.pop_front();
            Deliver(in, std::move(d), g_server);
        }
        Serve(server);
        while (!g_toClient.empty()) {
            Datagram d = std::move(g_toClient.front());
            g_toClient.pop_front();
            Deliver(in, std::move(d), g_client);
        }
        Serve(client);
        // once through: something is said both ways, so that encrypted records come under the case's hands too
        if (!talked && peer && peer->state == ENET_PEER_STATE_CONNECTED) {
            talked = true;
            mdmp::net::Send(peer, mdmp::net::kChanEvents, std::vector<uint8_t>(3000, 1));
            for (size_t i = 0; i < server->peerCount; i++)
                if (server->peers[i].state == ENET_PEER_STATE_CONNECTED)
                    mdmp::net::Send(&server->peers[i], mdmp::net::kChanEvents, std::vector<uint8_t>(3000, 2));
        }
        if (in.Empty() && talked && g_toServer.empty() && g_toClient.empty() && round > 8) break;
    }
    // what the case still has, as datagrams of its own to the server, from the player's address and from another
    while (!in.Empty()) {
        const uint8_t how = in.U8();
        Datagram own{g_client.self, {}};
        if (how & 1) own.from.port++;
        const std::string bytes = in.Chunk(4096);
        own.bytes.assign(bytes.begin(), bytes.end());
        g_server.inbox.push_back(std::move(own));
        Serve(server);
    }
    // a connection that nothing touched came through: the harness itself works
    if (size == 0) FUZZ_EXPECT(talked, "the untouched connection did not come through");
    enet_host_destroy(client);
    enet_host_destroy(server);
    return 0;
}
