#include "server.h"

#include <algorithm>
#include <set>

namespace mdmp {

namespace {
constexpr uint32_t kHelloTimeoutMs = 10000;
constexpr size_t kFileWindow = 256 * 1024;  // file bytes handed to ENet and not yet acknowledged, per player

// A simple token bucket: `Take` is false when the sender is faster than allowed.
struct Bucket {
    double tokens, burst, perSecond;
    uint32_t last = 0;
    Bucket(double rate, double max) : tokens(max), burst(max), perSecond(rate) {}
    void Refill(uint32_t now) {
        if (last) tokens = std::min(burst, tokens + (now - last) / 1000.0 * perSecond);
        last = now;
    }
    bool Take(uint32_t now, double n = 1) {
        Refill(now);
        if (tokens < n) return false;
        tokens -= n;
        return true;
    }
};

struct FileTicket {
    std::shared_ptr<size_t> inFlight;
    size_t bytes;
};
void ENET_CALLBACK FreeFileTicket(void* p) {
    auto* packet = static_cast<ENetPacket*>(p);
    auto* ticket = static_cast<FileTicket*>(packet->userData);
    *ticket->inFlight -= ticket->bytes;
    delete ticket;
}
}  // namespace

struct Server::Session {
    Player player;
    ENetPeer* peer = nullptr;
    Bucket messages{200, 400};
    Bucket chat{1, 5};
    Bucket uiEvents{20, 40};
    Bucket excess{20, 600};  // messages over the limit that are forgiven; a client that goes on is removed
    std::map<std::string, std::string> shown;  // document id -> asset path
    bool joinedFired = false;
    bool readyFired = false;
    uint32_t moveSeq = 0;
    // file transfer
    std::deque<std::string> fileQueue;  // hashes
    std::set<std::string> fileQueued;
    uint32_t fileOffset = 0;
    std::shared_ptr<size_t> inFlight = std::make_shared<size_t>(0);
    double fileTokens = 0;
    uint32_t fileLast = 0;
};

Server::Server(Log log) : log_(std::move(log)) {}
Server::~Server() { Stop(); }

bool Server::Start(const ServerConfig& config, std::string* error) {
    Stop();
    config_ = config;
    if (!FindMap(config_.map)) {
        if (error) *error = "unknown map '" + config_.map + "'";
        return false;
    }
    config_.maxPlayers = std::clamp(config_.maxPlayers, 1, 4000);
    config_.tickRate = std::clamp(config_.tickRate, 1, 100);
    config_.viewPlayers = std::clamp(config_.viewPlayers, 1, 1000);
    config_.downloadKBps = std::clamp(config_.downloadKBps, 64, 1024 * 1024);
    config_.perAddress = std::clamp(config_.perAddress, 1, 4096);
    secure::Identity identity;
    std::string why;
    if (config_.identity.empty()) {
        if (!secure::CreateIdentity(&identity, &why)) {
            if (error) *error = why;
            return false;
        }
    } else {
        bool created = false;
        if (!secure::LoadOrCreateIdentity(config_.identity, &identity, &created, &why)) {
            if (error) *error = why;
            return false;
        }
        if (created)
            LogLine("[net] made this server's identity in " + config_.identity +
                    ". Keep these files, and keep server.key to yourself: players know the server by them.");
    }
    if (enet_initialize() != 0) {
        if (error) *error = "ENet could not start";
        return false;
    }
    ENetAddress address{};
    address.host = ENET_HOST_ANY;
    if (!config_.bind.empty() && !net::SetHost(&address, config_.bind.c_str())) {
        if (error) *error = "bad bind address '" + config_.bind + "'";
        enet_deinitialize();
        return false;
    }
    address.port = config_.port;
    // a few spare peers, so that a full server can still answer queries and say "full"
    host_ = enet_host_create(&address, static_cast<size_t>(config_.maxPlayers) + 16, net::kChannelCount, 0, 0);
    if (!host_) {
        if (error) *error = "cannot open UDP port " + std::to_string(config_.port);
        enet_deinitialize();
        return false;
    }
    host_->maximumPacketSize = kMaxClientPacket;
    secure::Limits limits;
    limits.sessions = static_cast<size_t>(config_.maxPlayers) + 32;
    limits.perAddress = static_cast<size_t>(config_.perAddress);
    if (!secure::AttachServer(host_, identity, limits, &why)) {
        if (error) *error = "encryption cannot start: " + why;
        enet_host_destroy(host_);
        host_ = nullptr;
        enet_deinitialize();
        return false;
    }
    fingerprint_ = identity.fingerprint;
    LogLine("[net] DTLS 1.2, this server's key: " + fingerprint_);
    port_ = config_.port;
    if (!port_) {
        ENetAddress bound{};
        enet_socket_get_address(host_->socket, &bound);
        port_ = bound.port;
    }
    return true;
}

void Server::Stop() {
    if (!host_) return;
    for (auto& kv : sessions_) {
        Reject(kv.second->peer, RejectReason::Kicked, "server stopped");
        kv.second->peer->data = nullptr;
    }
    enet_host_flush(host_);
    sessions_.clear();
    pending_.clear();
    kicks_.clear();
    enet_host_destroy(host_);
    host_ = nullptr;
    enet_deinitialize();
}

void Server::Reject(ENetPeer* peer, RejectReason reason, const std::string& text) {
    Writer w(Msg::Reject);
    w.U8(static_cast<uint8_t>(reason));
    w.Str(text);
    net::Send(peer, net::kChanEvents, w.Data());
    enet_peer_disconnect_later(peer, 0);
}

Server::Session* Server::Find(PlayerId id) {
    const auto it = sessions_.find(id);
    return it == sessions_.end() ? nullptr : it->second.get();
}

const Player* Server::Get(PlayerId id) const {
    const auto it = sessions_.find(id);
    return it == sessions_.end() ? nullptr : &it->second->player;
}

std::vector<PlayerId> Server::Players() const {
    std::vector<PlayerId> ids;
    for (const auto& kv : sessions_) ids.push_back(kv.first);
    return ids;
}

void Server::Broadcast(const std::vector<uint8_t>& data, PlayerId except) {
    for (auto& kv : sessions_)
        if (kv.first != except) net::Send(kv.second->peer, net::kChanEvents, data);
}

void Server::Chat(PlayerId to, const std::string& text) {
    std::string clean = CleanText(text);
    if (clean.size() > kMaxChat * 2) clean.resize(kMaxChat * 2);
    Writer w(Msg::ChatLine);
    w.Str(clean);
    if (!to) Broadcast(w.Data());
    else if (Session* s = Find(to)) net::Send(s->peer, net::kChanEvents, w.Data());
}

void Server::Kick(PlayerId id, const std::string& reason) {
    if (Find(id)) kicks_.emplace_back(id, reason);
}

void Server::ProcessKicks() {
    // hooks fired from here may kick again: take the list first
    while (!kicks_.empty()) {
        auto list = std::move(kicks_);
        kicks_.clear();
        for (auto& [id, reason] : list) {
            Session* s = Find(id);
            if (!s) continue;
            ENetPeer* peer = s->peer;
            peer->data = nullptr;
            Reject(peer, RejectReason::Kicked, reason);
            RemovePlayer(id, "kicked: " + reason);
        }
    }
}

void Server::RemovePlayer(PlayerId id, const std::string& reason) {
    Session* s = Find(id);
    if (!s) return;
    LogLine("[quit] " + s->player.name + " (" + reason + ")");
    if (hooks.quit) hooks.quit(id, reason);  // the player is still there while the scripts run
    s = Find(id);
    if (!s) return;
    Writer w(Msg::PlayerLeft);
    w.U16(s->player.wireId);
    sessions_.erase(id);
    Broadcast(w.Data());
}

void Server::HandleHello(ENetPeer* peer, Reader& r) {
    const uint32_t magic = r.U32();
    const uint16_t version = r.U16();
    if (!r.Ok() || magic != kMagic) {
        Reject(peer, RejectReason::Protocol, "not an MDMP client");
        return;
    }
    if (version != kProtocolVersion) {
        Reject(peer, RejectReason::BadVersion, "this server uses protocol " + std::to_string(kProtocolVersion));
        return;
    }
    const std::string name = r.Str(kMaxName);
    if (!r.Done() || !IsPlayerName(name)) {
        Reject(peer, RejectReason::BadName, "bad player name");
        return;
    }
    if (sessions_.size() >= static_cast<size_t>(config_.maxPlayers)) {
        Reject(peer, RejectReason::ServerFull, "the server is full");
        return;
    }
    std::set<uint16_t> used;
    for (const auto& kv : sessions_) {
        used.insert(kv.second->player.wireId);
        std::string a = kv.second->player.name, b = name;
        auto lower = [](std::string& v) { for (char& c : v) if (c >= 'A' && c <= 'Z') c += 32; };
        lower(a);
        lower(b);
        if (a == b) {
            Reject(peer, RejectReason::NameTaken, "this name is already on the server");
            return;
        }
    }
    uint16_t wire = 1;
    while (used.count(wire)) wire++;

    const PlayerId serial = nextSerial_++;
    auto session = std::make_unique<Session>();
    session->peer = peer;
    session->player.serial = serial;
    session->player.wireId = wire;
    session->player.name = name;
    peer->data = reinterpret_cast<void*>(static_cast<uintptr_t>(serial));

    FlushManifest();  // pending changes go to the others before the newcomer gets the current list
    Writer welcome(Msg::Welcome);
    welcome.U16(wire);
    welcome.U16(static_cast<uint16_t>(config_.maxPlayers));
    welcome.Str(config_.name);
    welcome.Str(config_.map);
    net::Send(peer, net::kChanEvents, welcome.Data());
    for (const auto& kv : sessions_) {
        Writer w(Msg::PlayerJoined);
        w.U16(kv.second->player.wireId);
        w.Str(kv.second->player.name);
        net::Send(peer, net::kChanEvents, w.Data());
    }
    Writer joined(Msg::PlayerJoined);
    joined.U16(wire);
    joined.Str(name);
    Broadcast(joined.Data());
    sessions_.emplace(serial, std::move(session));
    net::Send(peer, net::kChanEvents, ManifestPacket());
    LogLine("[join] " + name + " (player " + std::to_string(wire) + ")");
    if (hooks.join) hooks.join(serial);
}

void Server::HandleMessage(Session& s, Msg type, Reader& r) {
    const uint32_t now = enet_time_get();
    const PlayerId id = s.player.serial;
    if (!s.messages.Take(now)) {  // too fast: dropped, and somebody who does not stop is removed
        if (!s.excess.Take(now)) Kick(id, "too many messages");
        return;
    }

    switch (type) {
    case Msg::Move: {
        const uint32_t seq = r.U32();
        const uint32_t sentAt = r.U32();
        const MoveState state = r.State();
        if (!r.Done() || !IsFiniteState(state)) return;
        if (s.player.hasPos && static_cast<int32_t>(seq - s.moveSeq) <= 0) return;  // older than what we have
        s.moveSeq = seq;
        s.player.state = state;
        s.player.stateTime = sentAt;
        s.player.hasPos = !(state.flags & kMoveNotInWorld);
        break;
    }
    case Msg::Chat: {
        const std::string text = CleanText(r.Str(kMaxChat));
        if (!r.Done() || text.empty()) return;
        if (!s.chat.Take(now)) {
            Chat(id, "You are writing too fast.");
            return;
        }
        const std::string name = s.player.name;
        // `s` may be gone after the hook (a script can kick)
        const bool allowed = !hooks.chat || hooks.chat(id, text);
        if (allowed) {
            LogLine("[chat] " + name + ": " + text);
            Chat(0, name + ": " + text);
        }
        break;
    }
    case Msg::FileRequest: {
        const uint16_t count = r.U16();
        if (count > assets::kMaxFiles) return;
        for (uint16_t i = 0; i < count && r.Ok(); i++) {
            const std::string hash = r.Str(64);
            if (!r.Ok() || !assets::IsHash(hash)) return;
            if (!blobs_.count(hash)) {
                Writer w(Msg::FileMissing);
                w.Str(hash);
                net::Send(s.peer, net::kChanFiles, w.Data());
            } else if (s.fileQueued.insert(hash).second) {
                s.fileQueue.push_back(hash);
            }
        }
        break;
    }
    case Msg::AssetsReady: {
        const uint32_t revision = r.U32();
        if (!r.Done() || revision != revision_ || manifestDirty_) return;
        s.player.ready = true;
        if (!s.readyFired) {
            s.readyFired = true;
            if (hooks.ready) hooks.ready(id);
        }
        break;
    }
    case Msg::UiEvent: {
        const std::string doc = r.Str(kMaxDocId);
        const std::string action = r.Str(kMaxAction);
        const uint16_t count = r.U16();
        if (!r.Ok() || count > kMaxUiValues) return;
        UiValues values;
        for (uint16_t i = 0; i < count && r.Ok(); i++) {
            std::string key = r.Str(kMaxUiKey);
            std::string value = r.Str(kMaxUiValue);
            values.emplace_back(std::move(key), std::move(value));
        }
        // only from a document this server has shown to this player
        if (!r.Done() || action.empty() || !s.shown.count(doc)) return;
        if (!s.uiEvents.Take(now)) return;
        if (hooks.uiEvent) hooks.uiEvent(id, doc, action, values);
        break;
    }
    default:
        break;
    }
}

void Server::HandleEvent(ENetEvent& event) {
    ENetPeer* peer = event.peer;
    const auto serial = static_cast<PlayerId>(reinterpret_cast<uintptr_t>(peer->data));
    switch (event.type) {
    case ENET_EVENT_TYPE_CONNECT:
        peer->data = nullptr;
        pending_[peer] = Pending{enet_time_get()};
        enet_peer_timeout(peer, 0, 5000, 15000);
        break;
    case ENET_EVENT_TYPE_RECEIVE: {
        Reader r(event.packet->data, event.packet->dataLength);
        const auto type = static_cast<Msg>(r.U8());
        if (serial) {
            if (Session* s = Find(serial)) HandleMessage(*s, type, r);
        } else if (pending_.count(peer)) {
            if (type == Msg::Hello) {
                pending_.erase(peer);
                HandleHello(peer, r);
            } else if (type == Msg::Query && r.U32() == kMagic && r.Done()) {
                pending_.erase(peer);
                Writer w(Msg::Info);
                w.U16(kProtocolVersion);
                w.U16(static_cast<uint16_t>(sessions_.size()));
                w.U16(static_cast<uint16_t>(config_.maxPlayers));
                w.Str(config_.name);
                net::Send(peer, net::kChanEvents, w.Data());
                enet_peer_disconnect_later(peer, 0);
            }
        }
        enet_packet_destroy(event.packet);
        break;
    }
    case ENET_EVENT_TYPE_DISCONNECT:
    case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT:
        pending_.erase(peer);
        peer->data = nullptr;
        secure::Forget(host_, peer->address);
        if (serial) RemovePlayer(serial, event.type == ENET_EVENT_TYPE_DISCONNECT ? "left" : "timed out");
        break;
    default:
        break;
    }
}

void Server::Poll(uint32_t timeoutMs) {
    if (!host_) return;
    ENetEvent event{};
    int result = enet_host_service(host_, &event, timeoutMs);
    // bounded, so that a flood cannot keep the server from its timers
    for (int handled = 0; result > 0 && host_; handled++) {
        HandleEvent(event);
        ProcessKicks();
        if (handled >= 2000) break;
        result = enet_host_service(host_, &event, 0);
    }
    if (!host_) return;
    const uint32_t now = enet_time_get();
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (now - it->second.since > kHelloTimeoutMs) {
            enet_peer_disconnect_later(it->first, 0);
            it = pending_.erase(it);
        } else {
            ++it;
        }
    }
    ProcessKicks();
    FlushManifest();
    SendSnapshots(now);
    SendFiles(now);
    enet_host_flush(host_);
}

void Server::SendSnapshots(uint32_t now) {
    const uint32_t interval = 1000u / static_cast<uint32_t>(config_.tickRate);
    if (now - lastSnapshot_ < interval) return;
    // keeps the rhythm: a late tick does not push all later ones back
    lastSnapshot_ += interval;
    if (now - lastSnapshot_ >= interval) lastSnapshot_ = now;
    const float limit = config_.viewDistance * config_.viewDistance;
    std::vector<std::pair<float, const Player*>> nearby;
    for (auto& viewer : sessions_) {
        const Player& me = viewer.second->player;
        if (!me.hasPos) continue;
        nearby.clear();
        for (auto& other : sessions_) {
            const Player& p = other.second->player;
            if (other.first == viewer.first || !p.hasPos) continue;
            const float dx = p.state.x - me.state.x, dy = p.state.y - me.state.y, dz = p.state.z - me.state.z;
            const float d = dx * dx + dy * dy + dz * dz;
            if (d <= limit) nearby.emplace_back(d, &p);
        }
        const size_t count = std::min(nearby.size(), static_cast<size_t>(config_.viewPlayers));
        std::partial_sort(nearby.begin(), nearby.begin() + count, nearby.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (size_t first = 0; first < count; first += kSnapshotPerPacket) {
            const size_t n = std::min(kSnapshotPerPacket, count - first);
            Writer w(Msg::Snapshot);
            w.U32(now);
            w.U8(static_cast<uint8_t>(n));
            for (size_t i = 0; i < n; i++) {
                w.U16(nearby[first + i].second->wireId);
                w.U32(nearby[first + i].second->stateTime);
                w.State(nearby[first + i].second->state);
            }
            net::Send(viewer.second->peer, net::kChanMovement, w.Data());
        }
    }
}

void Server::SendFiles(uint32_t now) {
    const double perSecond = config_.downloadKBps * 1024.0;
    for (auto& kv : sessions_) {
        Session& s = *kv.second;
        if (s.fileQueue.empty()) {
            s.fileLast = now;
            continue;
        }
        s.fileTokens = std::min(s.fileTokens + (now - s.fileLast) / 1000.0 * perSecond, std::max(perSecond / 10, 2.0 * kFileChunk));
        s.fileLast = now;
        while (!s.fileQueue.empty() && s.fileTokens >= kFileChunk && *s.inFlight < kFileWindow) {
            const std::string hash = s.fileQueue.front();
            const auto blob = blobs_.find(hash);
            auto done = [&] {
                s.fileQueue.pop_front();
                s.fileQueued.erase(hash);
                s.fileOffset = 0;
            };
            if (blob == blobs_.end()) {  // the file changed while it was waiting
                Writer w(Msg::FileMissing);
                w.Str(hash);
                net::Send(s.peer, net::kChanFiles, w.Data());
                done();
                continue;
            }
            const std::string& bytes = *blob->second;
            const size_t n = std::min(kFileChunk, bytes.size() - s.fileOffset);
            Writer w(Msg::FileData);
            w.Str(hash);
            w.U32(s.fileOffset);
            w.U32(static_cast<uint32_t>(bytes.size()));
            w.U16(static_cast<uint16_t>(n));
            w.Bytes(bytes.data() + s.fileOffset, n);
            ENetPacket* packet = enet_packet_create(w.Data().data(), w.Data().size(), ENET_PACKET_FLAG_RELIABLE);
            if (!packet) break;
            packet->userData = new FileTicket{s.inFlight, n};
            packet->freeCallback = FreeFileTicket;
            *s.inFlight += n;
            if (enet_peer_send(s.peer, net::kChanFiles, packet) != 0) {
                enet_packet_destroy(packet);
                break;
            }
            s.fileTokens -= static_cast<double>(n);
            s.fileOffset += static_cast<uint32_t>(n);
            if (s.fileOffset >= bytes.size()) done();
        }
    }
}

// ---------------------------------------------------------------- assets

bool Server::SetAssets(const std::string& owner, std::vector<std::pair<std::string, std::string>> files, std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    std::map<std::string, std::shared_ptr<const std::string>> next;
    uint64_t total = 0;
    size_t count = 0;
    for (auto& [name, bytes] : files) {
        const std::string path = owner + "/" + name;
        if (!assets::IsPath(path) || !assets::IsAllowedType(path)) return fail("not allowed as a client file: '" + name + "' (lower case; rml, rcss, png, jpg, webp, tga, ttf, otf)");
        if (bytes.empty() || bytes.size() > assets::kMaxFile) return fail("client file '" + name + "' is empty or larger than 16 MB");
        total += bytes.size();
        next[path] = std::make_shared<const std::string>(std::move(bytes));
    }
    for (const auto& [other, list] : owners_) {
        if (other == owner) continue;
        for (const auto& kv : list) total += kv.second->size();
        count += list.size();
    }
    if (total > assets::kMaxTotal || count + next.size() > assets::kMaxFiles) return fail("the client files of all resources are too large");
    if (next.empty()) owners_.erase(owner);
    else owners_[owner] = std::move(next);
    RebuildAssets();
    return true;
}

void Server::RemoveAssets(const std::string& owner) {
    const std::string prefix = owner + ":";
    for (auto& kv : sessions_) {
        auto& shown = kv.second->shown;
        for (auto it = shown.begin(); it != shown.end();) {
            if (it->first.compare(0, prefix.size(), prefix) == 0) {
                Writer w(Msg::UiHide);
                w.Str(it->first);
                net::Send(kv.second->peer, net::kChanEvents, w.Data());
                it = shown.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (owners_.erase(owner)) RebuildAssets();
}

void Server::RebuildAssets() {
    assets::Manifest manifest;
    std::map<std::string, std::shared_ptr<const std::string>> blobs;
    for (const auto& owner : owners_)
        for (const auto& [path, bytes] : owner.second) {
            const std::string hash = assets::HashOf(*bytes);
            manifest[path] = assets::File{hash, static_cast<uint32_t>(bytes->size())};
            blobs[hash] = bytes;
        }
    bool same = manifest.size() == manifest_.size();
    if (same)
        for (auto a = manifest.begin(), b = manifest_.begin(); a != manifest.end(); ++a, ++b)
            if (a->first != b->first || a->second.hash != b->second.hash) {
                same = false;
                break;
            }
    blobs_ = std::move(blobs);
    if (same) return;
    manifest_ = std::move(manifest);
    revision_++;
    manifestDirty_ = true;
}

std::vector<uint8_t> Server::ManifestPacket() const {
    Writer w(Msg::Manifest);
    w.U32(revision_);
    w.U32(static_cast<uint32_t>(manifest_.size()));
    for (const auto& [path, file] : manifest_) {
        w.Str(path);
        w.Str(file.hash);
        w.U32(file.size);
    }
    return w.Data();
}

void Server::FlushManifest() {
    if (!manifestDirty_) return;
    manifestDirty_ = false;
    for (auto& kv : sessions_) kv.second->player.ready = false;
    Broadcast(ManifestPacket());
}

bool Server::HasAsset(const std::string& path) const { return manifest_.count(path) != 0; }

// ---------------------------------------------------------------- interface

bool Server::ShowUi(PlayerId id, const std::string& doc, const std::string& assetPath, bool modal, const std::string& dataJson) {
    Session* s = Find(id);
    if (!s || doc.empty() || doc.size() > kMaxDocId || dataJson.size() > kMaxUiData || !HasAsset(assetPath)) return false;
    FlushManifest();  // the client must know the file before it is told to show it
    s->shown[doc] = assetPath;
    Writer w(Msg::UiShow);
    w.Str(doc);
    w.Str(assetPath);
    w.U8(modal ? 1 : 0);
    w.Str(dataJson);
    return net::Send(s->peer, net::kChanEvents, w.Data());
}

bool Server::HideUi(PlayerId id, const std::string& doc) {
    Session* s = Find(id);
    if (!s || !s->shown.erase(doc)) return false;
    Writer w(Msg::UiHide);
    w.Str(doc);
    return net::Send(s->peer, net::kChanEvents, w.Data());
}

bool Server::SetUiData(PlayerId id, const std::string& doc, const std::string& dataJson) {
    Session* s = Find(id);
    if (!s || !s->shown.count(doc) || dataJson.size() > kMaxUiData) return false;
    Writer w(Msg::UiData);
    w.Str(doc);
    w.Str(dataJson);
    return net::Send(s->peer, net::kChanEvents, w.Data());
}

}  // namespace mdmp
