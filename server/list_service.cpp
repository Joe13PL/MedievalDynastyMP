#include "list_service.h"

#include <algorithm>
#include <cstdio>

#include "../shared/protocol.h"
#include "../shared/secure_transport.h"

namespace mdmp::list {
namespace {

constexpr uint32_t kCallerMs = 15 * 1000;   // a connection to the list is closed after this, whatever it does
constexpr uint32_t kProbeMs = 3000;         // how long a server has to answer the list's question
constexpr size_t kMaxPacket = 1024;         // what the list is sent is small

std::string IpOf(const ENetAddress& address) {
    char ip[64] = {};
    enet_address_get_host_ip(&address, ip, sizeof(ip));
    return ip;
}

// A name cut to kMaxName bytes without cutting a UTF-8 character.
std::string Shortened(std::string name) {
    if (name.size() <= kMaxName) return name;
    size_t end = kMaxName;
    while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xC0) == 0x80) end--;
    name.resize(end);
    return name;
}

}  // namespace

bool IsPublicAddress(const std::string& ip) {
    unsigned a = 0, b = 0, c = 0, d = 0;
    char extra = 0;
    if (std::sscanf(ip.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) != 4 || a > 255 || b > 255 || c > 255 || d > 255)
        return false;
    if (a == 0 || a == 10 || a == 127 || a >= 224) return false;
    if (a == 169 && b == 254) return false;
    if (a == 172 && b >= 16 && b <= 31) return false;
    if (a == 192 && b == 168) return false;
    if (a == 100 && b >= 64 && b <= 127) return false;  // the providers' shared addresses (CGNAT)
    return true;
}

Service::Service(std::function<void(const std::string&)> log) : log_(std::move(log)) {}
Service::~Service() { Stop(); }

bool Service::Start(const ServiceOptions& options, std::string* error) {
    Stop();
    options_ = options;
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    secure::Identity identity;
    std::string why;
    if (options_.identity.empty()) {
        if (!secure::CreateIdentity(&identity, &why)) return fail(why);
    } else {
        bool created = false;
        if (!secure::LoadOrCreateIdentity(options_.identity, &identity, &created, &why)) return fail(why);
        if (created) log_("made the list's identity in " + options_.identity);
    }
    if (enet_initialize() != 0) return fail("ENet could not start");
    ENetAddress address{};
    address.host = ENET_HOST_ANY;
    if (!options_.bind.empty() && !net::SetHost(&address, options_.bind.c_str())) {
        enet_deinitialize();
        return fail("bad bind address '" + options_.bind + "'");
    }
    address.port = options_.port;
    host_ = enet_host_create(&address, 512, net::kChannelCount, 0, 0);
    if (!host_) {
        enet_deinitialize();
        return fail("cannot open UDP port " + std::to_string(options_.port));
    }
    host_->maximumPacketSize = kMaxPacket;
    secure::Limits limits;
    limits.sessions = 480;
    limits.perAddress = options_.perAddress + 4;
    if (!secure::AttachServer(host_, identity, limits, &why)) {
        enet_host_destroy(host_);
        host_ = nullptr;
        enet_deinitialize();
        return fail("encryption cannot start: " + why);
    }
    port_ = options_.port;
    if (!port_) {
        ENetAddress bound{};
        enet_socket_get_address(host_->socket, &bound);
        port_ = bound.port;
    }
    log_("the server list on UDP " + std::to_string(port_) + ", its key: " + identity.fingerprint);
    return true;
}

void Service::Stop() {
    probes_.clear();
    callers_.clear();
    listed_.clear();
    if (host_) {
        enet_host_destroy(host_);
        host_ = nullptr;
        enet_deinitialize();
    }
}

std::vector<Entry> Service::Servers() const {
    std::vector<Entry> out;
    for (const auto& [key, one] : listed_) out.push_back(one.entry);
    std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.players > b.players; });
    return out;
}

void Service::Close(ENetPeer* peer) { enet_peer_disconnect_later(peer, 0); }

void Service::Answer(uint32_t serial, bool listed, const std::string& note) {
    const auto found = callers_.find(serial);
    if (found == callers_.end()) return;  // it has gone
    Writer w(Msg::Announced);
    w.U8(listed ? 1 : 0);
    w.Str(note);
    net::Send(found->second.peer, net::kChanEvents, w.Data());
    Close(found->second.peer);
}

void Service::Poll(uint32_t timeoutMs) {
    if (!host_) return;
    ENetEvent event{};
    int got = enet_host_service(host_, &event, timeoutMs);
    while (got > 0) {
        const uint32_t now = enet_time_get();
        ENetPeer* peer = event.peer;
        const auto serial = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(peer->data));
        switch (event.type) {
        case ENET_EVENT_TYPE_CONNECT: {
            const uint32_t id = nextSerial_++;
            if (!nextSerial_) nextSerial_ = 1;
            peer->data = reinterpret_cast<void*>(static_cast<uintptr_t>(id));
            enet_peer_timeout(peer, 0, 5000, 10000);
            callers_[id] = {peer, now};
            break;
        }
        case ENET_EVENT_TYPE_RECEIVE:
            if (serial && callers_.count(serial))
                Receive(peer, serial, event.packet->data, event.packet->dataLength, now);
            enet_packet_destroy(event.packet);
            break;
        case ENET_EVENT_TYPE_DISCONNECT:
        case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT:
            callers_.erase(serial);
            peer->data = nullptr;
            secure::Forget(host_, peer->address);
            break;
        default:
            break;
        }
        got = enet_host_check_events(host_, &event);
    }

    const uint32_t now = enet_time_get();
    for (Probe& probe : probes_)
        if (probe.exchange->Step()) Finish(probe, now);
    probes_.erase(std::remove_if(probes_.begin(), probes_.end(), [](const Probe& p) { return !p.exchange; }),
                  probes_.end());
    for (auto it = listed_.begin(); it != listed_.end();) {
        if (now - it->second.reached > kForgetAfterMs) {
            log_("forgot " + it->first + " '" + it->second.entry.name + "': it stopped saying it is there");
            it = listed_.erase(it);
        } else ++it;
    }
    for (auto it = callers_.begin(); it != callers_.end();) {
        if (now - it->second.since <= kCallerMs) {
            ++it;
            continue;
        }
        ENetPeer* peer = it->second.peer;
        const ENetAddress address = peer->address;
        peer->data = nullptr;
        enet_peer_reset(peer);  // no event comes for this: its encryption is forgotten here
        secure::Forget(host_, address);
        it = callers_.erase(it);
    }
}

void Service::Receive(ENetPeer* peer, uint32_t serial, const uint8_t* data, size_t size, uint32_t now) {
    Reader r(data, size);
    const auto type = static_cast<Msg>(r.U8());
    if (type == Msg::Announce) {
        const uint32_t magic = r.U32();
        r.U16();  // its protocol: the list asks the server itself
        const uint16_t gamePort = r.U16();
        if (magic == kMagic && r.Done() && gamePort) return Announce(peer, serial, gamePort, now);
    } else if (type == Msg::ListQuery) {
        const uint32_t magic = r.U32();
        r.U16();  // the launcher's protocol: it shows only the servers it can join
        if (magic == kMagic && r.Done()) {
            net::Send(peer, net::kChanEvents, ServerListMessage(Servers()));
            return Close(peer);
        }
    }
    Close(peer);  // anything else: nothing to talk about
}

void Service::Announce(ENetPeer* peer, uint32_t serial, uint16_t gamePort, uint32_t now) {
    const std::string ip = IpOf(peer->address);
    const std::string key = ip + ":" + std::to_string(gamePort);
    if (!options_.allowLocal && !IsPublicAddress(ip))
        return Answer(serial, false, "the list shows only public addresses, and " + ip + " is not one");
    for (Probe& probe : probes_)
        if (probe.key == key) {
            probe.waiting.push_back(serial);
            return;
        }
    const auto known = listed_.find(key);
    if (known != listed_.end() && now - known->second.asked < options_.askAgainMs)
        return Answer(serial, true, "on the public list as '" + known->second.entry.name + "' (" + key + ")");
    if (known == listed_.end()) {
        size_t fromThere = 0;
        for (const auto& [k, one] : listed_) fromThere += one.entry.host == ip;
        for (const Probe& probe : probes_) fromThere += probe.ip == ip;
        if (fromThere >= options_.perAddress)
            return Answer(serial, false, "too many servers from " + ip + " (" + std::to_string(options_.perAddress) + ")");
        if (listed_.size() >= kMaxServers) return Answer(serial, false, "the list is full");
    }
    if (probes_.size() >= options_.probes) return Answer(serial, false, "the list is busy; the next try will do");
    Probe probe;
    probe.key = key;
    probe.ip = ip;
    probe.port = gamePort;
    probe.waiting.push_back(serial);
    probe.exchange = std::make_unique<Exchange>();
    Writer question(Msg::Query);
    question.U32(kMagic);
    std::string error;
    if (!probe.exchange->Start(ip, gamePort, question.Data(), kProbeMs, &error))
        return Answer(serial, false, "the list cannot ask it: " + error);
    if (known != listed_.end()) known->second.asked = now;
    probes_.push_back(std::move(probe));
}

void Service::Finish(Probe& probe, uint32_t now) {
    Entry entry;
    bool good = false;
    if (probe.exchange->Answered()) {
        const auto& answer = probe.exchange->Answer();
        Reader r(answer.data(), answer.size());
        if (static_cast<Msg>(r.U8()) == Msg::Info) {
            entry.protocol = r.U16();
            entry.players = r.U16();
            entry.maxPlayers = r.U16();
            entry.name = Shortened(CleanText(r.Str(200)));
            good = r.Done();
        }
    }
    const auto known = listed_.find(probe.key);
    if (good) {
        entry.host = probe.ip;
        entry.port = probe.port;
        if (entry.name.empty()) entry.name = probe.key;
        if (known == listed_.end()) log_("listed " + probe.key + " '" + entry.name + "'");
        Listed& one = listed_[probe.key];
        one.entry = entry;
        one.reached = one.asked = now;
        for (uint32_t serial : probe.waiting)
            Answer(serial, true, "on the public list as '" + entry.name + "' (" + probe.key + ")");
    } else {
        const std::string why = probe.exchange->Answered() ? "a wrong answer" : probe.exchange->Failure();
        if (known != listed_.end()) {
            log_("took off " + probe.key + " '" + known->second.entry.name + "': " + why);
            listed_.erase(known);
        }
        for (uint32_t serial : probe.waiting)
            Answer(serial, false,
                   "the list could not reach this server at " + probe.key + " (" + why +
                       "): is that UDP port open to the internet (router, firewall)?");
    }
    probe.exchange.reset();
}

}  // namespace mdmp::list
