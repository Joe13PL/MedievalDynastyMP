#include "server.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <set>

#include "core/passwords.h"

namespace mdmp {

namespace {
constexpr uint32_t kHelloTimeoutMs = 10000;
constexpr size_t kFileWindow = 256 * 1024;  // file bytes handed to ENet and not yet acknowledged, per player
constexpr size_t kMaxPendingAuth = 32;      // logins waiting to be hashed, all players together
constexpr size_t kMaxLimited = 4096;        // addresses and names whose attempts are counted
constexpr uint32_t kRecorrectMs = 500;       // a correction gets this long before another one
constexpr uint32_t kIgnoredMs = 10000;       // one not obeyed for this long is reported, and sent again
constexpr uint32_t kReportMs = 1000;         // violations of one player are logged at most this often
constexpr uint32_t kWorldMs = 200;           // how often the places and zones of the world are looked at
constexpr uint32_t kClockMs = 30000;         // how often a player is told the time again
constexpr uint32_t kUseAgainMs = 500;        // the same place used again sooner does not count
constexpr float kResourceHeight = 700;       // the most a thing of the game's world may be above or below a user
constexpr uint32_t kRefusedLogMs = 60000;    // refused uses of one player are logged at most this often
// fighting
constexpr uint32_t kTrailMs = 1000;          // how far back where a player was is kept
constexpr uint32_t kSeenLateMs = 300;        // the most a client draws the others behind (client/core/interpolation.h)
constexpr uint32_t kMostRewindMs = 600;      // a swing is never judged further back than this
constexpr float kBodyRadius = 35;            // cm: a character is this wide around its middle
constexpr float kReachSlack = 15;            // cm
constexpr float kArcSlack = 10;              // degrees on either side
constexpr float kHitHeight = 160;            // cm: the most the one hit may be above or below the attacker
constexpr float kRiderSweep = 45;            // degrees: a rider's blow from a side reaches that much further to that side
constexpr float kRiderReach = 40;            // cm: and a rider leaning out reaches that much further
constexpr float kFacingBlock = 70;           // degrees: a block holds against a blow from this far either side of ahead
constexpr float kCooldownSlack = 0.85f;      // a swing may come this much of the weapon's cooldown after the last one
                                             // (the network does not keep the client's rhythm)

// the difference of two directions, in degrees, 0..180
float AngleBetween(float a, float b) {
    float d = std::fmod(std::fabs(a - b), 360.0f);
    return d > 180 ? 360 - d : d;
}
float Heading(float dx, float dy) { return std::atan2(dy, dx) * 57.29578f; }  // as the game's yaw: x ahead, y right

std::string AddressText(const ENetAddress& address) {
    const auto* b = reinterpret_cast<const uint8_t*>(&address.host);  // IPv4 (shared/net.h)
    return std::to_string(b[0]) + "." + std::to_string(b[1]) + "." + std::to_string(b[2]) + "." + std::to_string(b[3]);
}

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
    bool Has(uint32_t now) {
        Refill(now);
        return tokens >= 1;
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

// Guessing passwords has to be slow: so many tries from an address; so many failures for an account from one address,
// and a looser limit from all together, so that a stranger's wrong guesses do not shut the owner out at once.
struct Server::Attempts {
    std::map<std::string, Bucket> addresses, failures, everywhere;
    static Bucket& Of(std::map<std::string, Bucket>& map, const std::string& key, double perSecond, double burst) {
        if (map.size() >= kMaxLimited && !map.count(key)) map.clear();
        return map.try_emplace(key, perSecond, burst).first->second;
    }
    Bucket& Address(const std::string& address) { return Of(addresses, address, 6.0 / 60, 20); }  // 20 at once, then 6 a minute
    // 5 failures from one address, then 1 a minute; 50 from all addresses together, then 10 a minute
    Bucket& AccountFrom(const std::string& name, const std::string& address) { return Of(failures, name + " " + address, 1.0 / 60, 5); }
    Bucket& Account(const std::string& name) { return Of(everywhere, name, 10.0 / 60, 50); }
};

struct Server::Session {
    Player player;
    ENetPeer* peer = nullptr;
    Bucket messages{200, 400};
    Bucket uiEvents{20, 40};
    Bucket keyPresses{30, 60};
    Bucket uses{5, 10};
    std::set<uint32_t> shownObjects;  // the places the client has been told of
    std::set<uint32_t> inZones;
    std::map<uint16_t, std::pair<PlayerId, uint32_t>> looksHeard;  // wire id -> whose look, which revision
    std::map<uint32_t, uint32_t> usedAt;  // object id -> when it was last used
    std::map<ResourceRef, uint32_t> resourceUsedAt;  // the game's things asked for lately, and when
    uint32_t kindsSent = 0;   // the revision of the kinds the client has; 0 = none yet
    bool takenSent = false;   // it has all that is out of the world, and hears of every change
    bool buildingsSent = false;               // ... all the buildings
    bool fieldsSent = false;                  // ... all the fields
    uint32_t promptsSent = 0;                 // the revision of the fields' prompts it has; 0 = none yet
    uint8_t placingFlags = 0;                 // PlaceFlag of what is placed
    std::map<std::pair<uint32_t, int>, uint32_t> fieldUsedAt;  // the squares asked for lately, and when
    std::string placing, placingOwner;        // the row it places with the game's ghost, and who asked for it
    uint32_t clockRevision = 0, clockSent = 0;
    uint32_t refusedUses = 0, refusedLoggedAt = 0;
    std::map<std::string, std::set<std::string>> keys;  // key -> the owners that want to hear it
    std::set<std::string> keysDown;                     // the ones the scripts were told are held
    bool keysDirty = false;                             // the client is to be told which keys are wanted
    std::map<std::string, bool> freezers;               // the owners that keep the character where it stands -> swing
    uint8_t frozenSent = 0;                             // what the client was told last: 0 free, 1 held, 2 swinging
    std::string handSent;                               // what its own hand was said to hold
    std::string carrySent;  // what its own shoulder was said to carry ...
    uint8_t carryCountSent = 0;  // ... and how many
    std::vector<std::string> wornSent;  // what its own character was said to wear: models over the body,
    bool outfittedSent = false;         // ... and the game's clothes
    std::vector<std::string> outfitSent;
    // fighting
    struct TrailPoint {
        uint32_t at, epoch;  // when the server took it, and the entry it belongs to
        float x, y, z;
    };
    std::deque<TrailPoint> trail;  // where the character was lately (kTrailMs): a swing is judged where its attacker saw it
    bool armedSent = false, rangedSent = false, emptySent = false;
    uint16_t cooldownSent = 0, windupSent = 0;
    uint32_t swungAt = 0;      // when its last blow went
    uint32_t windupSince = 0;  // when the wind-up (Player::windup) began
    bool striking = false;     // a blow goes and lands at strikeAt
    uint32_t strikeAt = 0;
    SwingBlow strike;
    Weapon strikeWeapon;       // the weapon it went with
    Bucket swings{10, 20};
    Bucket guards{10, 20};
    Bucket excess{20, 600};  // messages over the limit that are forgiven; a client that goes on is removed
    std::map<std::string, std::string> shown;  // document id -> asset path
    std::set<std::string> authDocuments;       // the shown ones that are login windows
    bool authPending = false;
    std::map<std::string, std::set<std::string>> features;  // feature -> the owners that keep it on
    bool policyDirty = true;      // the client is to be told the rules, also when there is nothing to turn on
    uint32_t policyRevision = 0;
    uint32_t moveSeq = 0;
    core::MoveCheck check;
    core::SenderClock clock;
    std::string limitsOwner;  // who set the player's limits; empty: the usual ones
    std::string creatorOwner;  // who shows the creator's preview; empty: nobody
    uint32_t correctedAt = 0, reportedAt = 0;
    uint32_t unreported = 0;  // violations since the last one reported
    bool reported = false;    // any since the player joined
    // file transfer
    std::deque<std::string> fileQueue;  // hashes
    std::set<std::string> fileQueued;
    uint32_t fileOffset = 0;
    std::shared_ptr<size_t> inFlight = std::make_shared<size_t>(0);
    double fileTokens = 0;
    uint32_t fileLast = 0;
};

Server::Server(Log log) : log_(std::move(log)), attempts_(std::make_unique<Attempts>()) {}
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
    config_.passwordMin = std::clamp(config_.passwordMin, 4, 64);
    accounts_.reset();
    attempts_ = std::make_unique<Attempts>();
    if (config_.accountsServer || !config_.accounts.empty()) {
        auto accounts = std::make_unique<core::Accounts>();
        if (!(config_.accountsServer ? accounts->Open(*config_.accountsServer, &why) : accounts->Open(config_.accounts, &why))) {
            // without its accounts the server must not run: bans would be forgotten
            const std::string where = config_.accountsServer ? "'" + config_.accountsServer->database + "' on " +
                                                                   config_.accountsServer->host
                                                             : config_.accounts;
            if (error) *error = "cannot open the accounts database " + where + ": " + why;
            return false;
        }
        accounts_ = std::move(accounts);
    }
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
    host_->maximumPacketSize = kMaxServerPacket;  // bounds what is sent too; what a client may send is checked on receipt
    host_->maximumWaitingData = 4 * 1024 * 1024;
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
    npcs_.clear();
    pending_.clear();
    kicks_.clear();
    enet_host_destroy(host_);
    host_ = nullptr;
    enet_deinitialize();
    accounts_.reset();  // finishes writing what is still waiting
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
    if (it != sessions_.end()) return &it->second->player;
    const auto npc = npcs_.find(id);
    return npc == npcs_.end() ? nullptr : &npc->second.player;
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

// ---------------------------------------------------------------- the client's rules and the way into the world

void Server::FlushPolicy(Session& s) {
    if (!s.policyDirty) return;
    s.policyDirty = false;
    Writer w(Msg::Policy);
    w.U32(++s.policyRevision);
    w.U16(static_cast<uint16_t>(s.features.size()));
    for (const auto& [feature, owners] : s.features) w.Str(feature);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

bool Server::SetFeature(PlayerId id, const std::string& owner, const std::string& feature, bool on) {
    Session* s = Find(id);
    if (!s || !IsFeature(feature)) return false;
    if (on) {
        auto& owners = s->features[feature];
        if (owners.empty()) s->policyDirty = true;
        owners.insert(owner);
    } else if (const auto found = s->features.find(feature); found != s->features.end()) {
        found->second.erase(owner);
        if (found->second.empty()) {
            s->features.erase(found);
            s->policyDirty = true;
        }
    }
    return true;
}

void Server::FlushKeys(Session& s) {
    if (!s.keysDirty) return;
    s.keysDirty = false;
    Writer w(Msg::Keys);
    w.U16(static_cast<uint16_t>(s.keys.size()));
    for (const auto& [key, owners] : s.keys) w.Str(key);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

bool Server::BindKey(PlayerId id, const std::string& owner, const std::string& key, bool wanted) {
    Session* s = Find(id);
    if (!s || !IsKey(key)) return false;
    if (wanted) {
        auto& owners = s->keys[key];
        if (owners.empty()) s->keysDirty = true;
        owners.insert(owner);
    } else if (const auto found = s->keys.find(key); found != s->keys.end()) {
        found->second.erase(owner);
        if (found->second.empty()) {
            s->keys.erase(found);
            s->keysDown.erase(key);
            s->keysDirty = true;
        }
    }
    return true;
}

std::vector<std::string> Server::Features(PlayerId id) const {
    std::vector<std::string> on;
    const auto it = sessions_.find(id);
    if (it != sessions_.end())
        for (const auto& [feature, owners] : it->second->features) on.push_back(feature);
    return on;
}

bool Server::SetFrozen(PlayerId id, const std::string& owner, bool frozen, bool swing) {
    Session* s = Find(id);
    if (!s) return false;
    if (frozen) s->freezers[owner] = swing;
    else s->freezers.erase(owner);
    return true;
}

bool Server::IsFrozen(PlayerId id) const {
    const auto it = sessions_.find(id);
    return it != sessions_.end() && !it->second->freezers.empty();
}

void Server::FlushFrozen(Session& s) {
    uint8_t frozen = s.freezers.empty() ? 0 : 1;
    for (const auto& [owner, swing] : s.freezers)
        if (swing) frozen = 2;
    if (frozen == s.frozenSent) return;
    s.frozenSent = frozen;
    Writer w(Msg::Frozen);
    w.U8(frozen ? 1 : 0);
    w.U8(frozen == 2 ? 1 : 0);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

// what the player's own character holds: those who see it hear that with its look (SendSnapshots)
void Server::FlushHand(Session& s) {
    if (s.player.look.held == s.handSent) return;
    s.handSent = s.player.look.held;
    Writer w(Msg::Hand);
    w.Str(s.handSent);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

// what the player's own character carries on its shoulder: those who see it hear that with its look
void Server::FlushCarry(Session& s) {
    const PlayerLook& look = s.player.look;
    if (look.carried == s.carrySent && look.carriedCount == s.carryCountSent) return;
    s.carrySent = look.carried;
    s.carryCountSent = look.carriedCount;
    Writer w(Msg::Carry);
    w.Str(s.carrySent);
    w.U8(s.carryCountSent);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

// what the player's own character wears over its body: those who see it hear that with its look
void Server::FlushWear(Session& s) {
    const PlayerLook& look = s.player.look;
    if (look.worn == s.wornSent && look.outfitted == s.outfittedSent && look.outfit == s.outfitSent) return;
    s.wornSent = look.worn;
    s.outfittedSent = look.outfitted;
    s.outfitSent = look.outfit;
    Writer w(Msg::Wear);
    w.Worn(s.wornSent);
    w.Outfit(s.outfittedSent, s.outfitSent);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

void Server::SendRide(Session& s, bool on) {
    Writer w(Msg::Ride);
    w.U8(on ? 1 : 0);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

// ---------------------------------------------------------------- the map's own terrain

bool Server::LoadTerrain(const std::string& path, std::string* why) {
    core::Terrain ground;
    if (!ground.Load(path, why)) return false;
    if (mapTerrain_.pieces.empty()) terrain_ = ground;
    gameGround_ = std::move(ground);
    return true;
}

std::vector<uint8_t> Server::TerrainPacket() const {
    Writer w(Msg::Terrain);
    w.U8(mapTerrain_.hideGame ? kTerrainHideGame : 0);
    w.U16(static_cast<uint16_t>(mapTerrain_.pieces.size()));
    for (const auto& [path, solid] : mapTerrain_.pieces) {
        w.Str(path);
        w.U8(solid ? kPieceSolid : 0);
    }
    return w.Data();
}

bool Server::SetMapTerrain(MapTerrain terrain, core::Terrain ground, std::string* why) {
    auto fail = [&](const std::string& text) {
        if (why) *why = text;
        return false;
    };
    if (terrain.pieces.empty()) return fail("a terrain of no pieces");
    if (terrain.pieces.size() > kMaxTerrainPieces) return fail("more than " + std::to_string(kMaxTerrainPieces) + " pieces");
    for (const auto& [path, solid] : terrain.pieces)
        if (!IsWornPath(path) || !HasAsset(path)) return fail("'" + path + "' is not a client file (.glb) of a running resource");
    // the same pieces again (the map file read once more): the players' worlds keep them with their strokes
    const bool same = terrain.files == mapTerrain_.files && terrain.pieces == mapTerrain_.pieces;
    mapTerrain_ = std::move(terrain);
    terrainBase_ = ground;
    terrain_ = std::move(ground);
    if (!same) terrainEdits_.clear();
    for (const TerrainEdit& edit : terrainEdits_) terrain_.Apply(edit);
    FlushManifest();  // the players have the pieces in their list before they hear of them
    Broadcast(TerrainPacket());
    LogLine("[terrain] " + std::to_string(mapTerrain_.pieces.size()) + " piece(s) of " + mapTerrain_.files +
            (mapTerrain_.hideGame ? ", the game's world hidden" : "") + " (asked by " + mapTerrain_.owner + ")");
    return true;
}

void Server::ClearMapTerrain() {
    if (mapTerrain_.pieces.empty()) return;
    mapTerrain_ = MapTerrain{};
    terrainBase_ = core::Terrain{};
    terrainEdits_.clear();
    terrain_ = gameGround_;
    Broadcast(TerrainPacket());
    LogLine("[terrain] the game's own world again");
}

std::vector<std::vector<uint8_t>> Server::EditPackets(const std::vector<TerrainEdit>& edits, bool reset) {
    std::vector<std::vector<uint8_t>> packets;
    size_t at = 0;
    do {
        const size_t n = std::min(edits.size() - at, kTerrainEditsPerPacket);
        Writer w(Msg::TerrainEdit);
        w.U8(reset && at == 0 ? 1 : 0);
        w.U16(static_cast<uint16_t>(n));
        for (size_t i = at; i < at + n; i++) {
            w.U8(edits[i].op);
            w.F32(edits[i].x), w.F32(edits[i].y), w.F32(edits[i].radius), w.F32(edits[i].amount);
        }
        packets.push_back(w.Data());
        at += n;
    } while (at < edits.size());
    return packets;
}

bool Server::EditTerrain(const std::vector<TerrainEdit>& edits, bool all, std::string* why) {
    auto fail = [&](const char* text) {
        if (why) *why = text;
        return false;
    };
    if (mapTerrain_.pieces.empty()) return fail("the map has no terrain of its own");
    if ((all ? 0 : terrainEdits_.size()) + edits.size() > kMaxTerrainEdits) return fail("too many strokes");
    for (const TerrainEdit& edit : edits) {
        if (!Valid(edit)) return fail("not a stroke");
        if (edit.op != kBrushCover && terrainBase_.Ready() && !terrainBase_.Holds(edit.x, edit.y, edit.radius))
            return fail("off the terrain");
    }
    if (all) {
        terrainEdits_.clear();
        terrain_ = terrainBase_;
    }
    for (const TerrainEdit& edit : edits) {
        terrainEdits_.push_back(edit);
        terrain_.Apply(edit);
    }
    for (const auto& packet : EditPackets(edits, all)) Broadcast(packet);
    return true;
}

void Server::SendLife(Session& s) {
    Writer w(Msg::Life);
    w.U8(s.player.dead ? 0 : 1);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

bool IsStatName(const std::string& name) {
    return !name.empty() && name.size() <= kMaxStatName &&
           name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos;
}

bool Server::SetStat(PlayerId id, const std::string& name, double value, const double* max) {
    Session* s = Find(id);
    if (!s || !IsStatName(name) || !std::isfinite(value)) return false;
    if (max && !(std::isfinite(*max) && *max >= 0 && *max <= kMaxStatValue)) return false;
    auto& stats = s->player.stats;
    const auto found = stats.find(name);
    if (found == stats.end() && stats.size() >= kMaxStats) return false;
    Stat& stat = stats[name];
    if (max) stat.max = *max;
    stat.value = std::clamp(value, 0.0, stat.max);
    return true;
}

const Stat* Server::GetStat(PlayerId id, const std::string& name) const {
    const Player* p = Get(id);
    if (!p) return nullptr;
    const auto found = p->stats.find(name);
    return found == p->stats.end() ? nullptr : &found->second;
}

bool Server::SetWeapon(PlayerId id, const std::string& owner, const Weapon& weapon) {
    Session* s = Find(id);
    if (!s) return false;
    const bool none = weapon.reach <= 0;
    if (!none && weapon.Ranged() &&
        (!std::isfinite(weapon.arrowSpeed) || weapon.arrowSpeed > kMaxArrowSpeed || weapon.drawMs < 100 || weapon.drawMs > 10000 ||
         weapon.cooldownMs < kMinSwingMs || weapon.cooldownMs > kMaxSwingMs || weapon.windupMs > weapon.drawMs))
        return false;
    if (!none && !weapon.Ranged() && (!std::isfinite(weapon.reach) || weapon.reach > kMaxWeaponReach || !std::isfinite(weapon.angle) ||
                  weapon.angle < 1 || weapon.angle > 360 || weapon.cooldownMs < kMinSwingMs ||
                  weapon.cooldownMs > kMaxSwingMs || weapon.targets < 1 || weapon.targets > kMaxSwingTargets))
        return false;
    Player& p = s->player;
    if (none) {
        p.weapon = {};
        p.weaponOwner.clear();
        EndFight(*s);
    } else {
        p.weapon = weapon;
        p.weaponOwner = owner;
    }
    return true;
}

bool Server::ShowHurt(PlayerId id, bool blocked, float amount) {
    Session* s = Find(id);
    if (!s || !std::isfinite(amount)) return false;
    Writer w(Msg::Hurt);
    w.U8(blocked ? 1 : 0);
    w.F32(std::clamp(amount, 0.0f, 1.0e6f));
    net::Send(s->peer, net::kChanEvents, w.Data());
    return true;
}

void Server::FlushArmed(Session& s) {
    const bool armed = s.player.weapon.reach > 0;
    const uint16_t cooldown = armed ? static_cast<uint16_t>(s.player.weapon.cooldownMs) : 0;
    const uint16_t windup = armed ? static_cast<uint16_t>(s.player.weapon.windupMs) : 0;
    const bool ranged = armed && s.player.weapon.Ranged();
    const bool empty = ranged && s.player.weapon.empty;
    if (armed == s.armedSent && ranged == s.rangedSent && empty == s.emptySent && cooldown == s.cooldownSent && windup == s.windupSent) return;
    s.emptySent = empty;
    s.armedSent = armed;
    s.rangedSent = ranged;
    s.cooldownSent = cooldown;
    s.windupSent = windup;
    Writer w(Msg::Armed);
    w.U8(armed ? (ranged ? (empty ? 3 : 2) : 1) : 0);
    w.U16(cooldown);
    w.U16(windup);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

void Server::SendNear(const Player& p, const std::vector<uint8_t>& data) {
    const float view = config_.viewDistance * config_.viewDistance;
    for (auto& kv : sessions_) {
        const Player& o = kv.second->player;
        if (o.serial == p.serial || !o.hasPos || o.dimension != p.dimension) continue;
        const float dx = o.state.x - p.state.x, dy = o.state.y - p.state.y, dz = o.state.z - p.state.z;
        if (dx * dx + dy * dy + dz * dz <= view) net::Send(kv.second->peer, net::kChanEvents, data);
    }
}

namespace {
std::vector<uint8_t> SwingSeen(uint16_t wireId, uint8_t phase, Blow blow) {
    Writer w(Msg::PlayerSwing);
    w.U16(wireId);
    w.U8(phase);
    w.U8(static_cast<uint8_t>(blow));
    return w.Data();
}
}  // namespace

void Server::Guard(Session& s, bool on, Blow side, uint32_t now) {
    if (!s.guards.Take(now)) return;
    Player& p = s.player;
    const bool guard = on && p.weapon.reach > 0 && !p.weapon.Ranged() && !p.dead && p.spawned;
    if (guard && p.windup) {  // the wind-up is given up for the block
        p.windup = false;
        SendNear(p, SwingSeen(p.wireId, kSwingStop, p.windupBlow));
    }
    if (guard == p.guard && (!guard || side == p.guardSide)) return;
    p.guard = guard;
    p.guardSide = side;
    Writer seen(Msg::PlayerGuard);
    seen.U16(p.wireId);
    seen.U8(guard ? 1 : 0);
    seen.U8(static_cast<uint8_t>(side));
    SendNear(p, seen.Data());
}

void Server::EndFight(Session& s) {
    Player& p = s.player;
    s.striking = false;
    if (p.windup) {
        p.windup = false;
        if (p.hasPos) SendNear(p, SwingSeen(p.wireId, kSwingStop, p.windupBlow));
    }
    if (p.guard) {
        p.guard = false;
        Writer seen(Msg::PlayerGuard);
        seen.U16(p.wireId);
        seen.U8(0);
        seen.U8(static_cast<uint8_t>(p.guardSide));
        if (p.hasPos) SendNear(p, seen.Data());
    }
}

// A wind-up, or a blow let go that has not landed yet, comes to nothing (a hit that stuns, say).
bool Server::StopSwing(PlayerId id) {
    Session* s = Find(id);
    if (!s || !(s->player.windup || s->striking)) return false;
    const Blow blow = s->player.windup ? s->player.windupBlow : s->strike.blow;
    s->player.windup = false;
    s->striking = false;
    if (s->player.hasPos) SendNear(s->player, SwingSeen(s->player.wireId, kSwingStop, blow));
    return true;
}

// A swing is a wind-up in a direction and then its blow (or a feint: the wind-up lowered): the others see both. The blow goes when the player lets go,
// but not before the weapon's least wind-up is over, and lands strikeMs later (Land): what it reaches is judged then.
void Server::Swing(Session& s, uint8_t phase, Blow blow, int16_t pitch, int16_t yaw, const ArrowFrom& from, uint32_t now) {
    Player& p = s.player;
    if (!s.swings.Take(now)) return;
    const bool able = p.spawned && !p.dead && p.hasPos && !p.correcting && p.weapon.reach > 0 && s.freezers.empty();
    if (phase == kSwingReady) {
        if (!able || p.guard || p.windup || s.striking) return;
        if (s.swungAt && now - s.swungAt < static_cast<uint32_t>(p.weapon.cooldownMs * kCooldownSlack)) return;
        if (p.weapon.Ranged() && p.weapon.empty) {  // nothing to shoot: no draw; the gamemode says why
            if (hooks.shoot) hooks.shoot(p.serial, 0, p.weaponOwner);
            return;
        }
        p.windup = true;
        p.windupBlow = blow;
        s.windupSince = now;
        SendNear(p, SwingSeen(p.wireId, kSwingReady, blow));
        return;
    }
    if (phase == kSwingStop && p.windup) {  // a feint: the wind-up is lowered without a blow
        p.windup = false;
        SendNear(p, SwingSeen(p.wireId, kSwingStop, p.windupBlow));
        return;
    }
    if (phase != kSwingRelease || !p.windup) return;
    p.windup = false;
    if (!able) {
        SendNear(p, SwingSeen(p.wireId, kSwingStop, p.windupBlow));
        return;
    }
    if (p.weapon.Ranged()) {  // a bow: drawn long enough, the arrow flies now; let go too soon, it is not loosed
        const uint32_t held = now - s.windupSince;
        if (held < p.weapon.windupMs) {
            SendNear(p, SwingSeen(p.wireId, kSwingStop, p.windupBlow));
            return;
        }
        s.swungAt = now;
        SendNear(p, SwingSeen(p.wireId, kSwingRelease, p.windupBlow));
        const float power = std::clamp(static_cast<float>(held) / static_cast<float>(p.weapon.drawMs), 0.15f, 1.0f);
        ShootArrow(s, held, power, pitch, yaw, from, now);
        return;
    }
    const uint32_t goes = std::max(now, s.windupSince + p.weapon.windupMs);
    s.swungAt = goes;
    s.striking = true;
    s.strikeAt = goes + p.weapon.strikeMs;
    s.strike = {p.windupBlow, goes - s.windupSince};
    s.strikeWeapon = p.weapon;
    SendNear(p, SwingSeen(p.wireId, kSwingRelease, p.windupBlow));
    if (s.strikeAt <= now) Land(s, now);
}

// Whom the blow reaches: everyone else in the world and the dimension, alive, wherever the attacker saw them - as far
// back as the attacker's delay and the way the others are drawn behind, a little more than it takes a packet there and
// back - in front of the attacker within the weapon's arc and reach. The attacker stands where the server last
// accepted it, facing that way: nothing of the swing comes from the client but its direction and when it went. A block
// stops it when its holder faces the attacker and holds the side the blow comes at.
void Server::Land(Session& s, uint32_t now) {
    s.striking = false;
    Player& p = s.player;
    if (!p.spawned || p.dead || !p.hasPos || p.weapon.reach <= 0) return;  // died, or disarmed, while it went
    const Weapon weapon = s.strikeWeapon;
    SwingBlow blow = s.strike;
    blow.ranged = false, blow.power = 1;
    const uint32_t delay = s.peer ? s.peer->roundTripTime : 0;
    const uint32_t back = std::min(delay + kSeenLateMs, kMostRewindMs);
    // From the saddle the blade goes past the horse's side: a blow from the right reaches further round to the right,
    // one from the left to the left, and either a little further out.
    const bool rider = MountOf(p.serial) != 0;
    const float reach = weapon.reach + kBodyRadius + kReachSlack + (rider ? kRiderReach : 0.0f);
    const auto outOfArc = [&](float dx, float dy, float widen) {
        const float side = std::remainder(Heading(dx, dy) - p.state.yaw, 360.0f);  // positive: to the right
        float most = weapon.angle / 2 + widen + kArcSlack;
        if (rider && blow.blow == (side > 0 ? Blow::Right : Blow::Left)) most += kRiderSweep;
        return std::fabs(side) > most;
    };
    std::vector<SwingHit> hits;
    for (auto& kv : sessions_) {
        const Session& other = *kv.second;
        const Player& o = other.player;
        if (o.serial == p.serial || !o.spawned || o.dead || !o.hasPos || o.dimension != p.dimension) continue;
        // where it is now must not be far from any reach: the past is not a way to hit who went away
        const float nx = o.state.x - p.state.x, ny = o.state.y - p.state.y;
        if (nx * nx + ny * ny > (reach + 300) * (reach + 300)) continue;
        float best = -1;
        const auto consider = [&](float x, float y, float z) {
            const float dx = x - p.state.x, dy = y - p.state.y;
            const float flat = std::sqrt(dx * dx + dy * dy);
            if (flat > reach || std::fabs(z - p.state.z) > kHitHeight) return;
            if (flat > kBodyRadius) {
                const float widen = std::atan(kBodyRadius / flat) * 57.29578f;
                if (outOfArc(dx, dy, widen)) return;
            }
            if (best < 0 || flat < best) best = flat;
        };
        consider(o.state.x, o.state.y, o.state.z);
        for (const auto& point : other.trail)
            if (point.epoch == o.epoch && now - point.at <= back) consider(point.x, point.y, point.z);
        if (best < 0) continue;
        const float tx = p.state.x - o.state.x, ty = p.state.y - o.state.y;
        const bool blocked = o.guard && o.guardSide == GuardAgainst(blow.blow) &&
                             AngleBetween(Heading(tx, ty), o.state.yaw) <= kFacingBlock;
        hits.push_back({o.serial, best, blocked});
    }
    // the server's own animals (an animal's look), as big as they are; dead ones are not hit again, nor its people
    for (const auto& [id, npc] : npcs_) {
        const Player& o = npc.player;
        const Creature* creature = o.look.creature.empty() || o.look.dead ? nullptr : FindCreature(o.look.creature);
        if (!creature || o.dimension != p.dimension || id == MountOf(p.serial)) continue;  // not the horse it sits on
        const float dx = o.state.x - p.state.x, dy = o.state.y - p.state.y;
        const float flat = std::sqrt(dx * dx + dy * dy);
        if (flat > weapon.reach + creature->radius + kReachSlack + (rider ? kRiderReach : 0.0f) ||
            std::fabs(o.state.z - p.state.z) > kHitHeight)
            continue;
        if (flat > creature->radius) {
            const float widen = std::atan(creature->radius / flat) * 57.29578f;
            if (outOfArc(dx, dy, widen)) continue;
        }
        hits.push_back({id, flat, false});
    }
    std::sort(hits.begin(), hits.end(), [](const SwingHit& a, const SwingHit& b) { return a.distance < b.distance; });
    if (hits.size() > weapon.targets) hits.resize(weapon.targets);
    if (hooks.swing) hooks.swing(p.serial, hits, blow, p.weaponOwner);
}

bool Server::Kill(PlayerId id, const std::string& reason) {
    Session* s = Find(id);
    if (!s || s->player.dead || !(s->player.spawned || s->player.spawning)) return false;
    EndPlacing(*s, true);  // the dead place nothing
    s = Find(id);
    if (!s || s->player.dead) return false;
    EndFight(*s);  // before the death: the others see it lower its weapon while they still see it
    DismountPlayer(id);
    s->player.dead = true;
    s->player.hasPos = false;  // nobody sees it, and nothing it says about moving counts, until it is spawned again
    s->player.correcting = false;
    SendLife(*s);
    LogLine("[death] " + s->player.name + (reason.empty() ? std::string() : " (" + CleanText(reason).substr(0, 100) + ")"));
    if (hooks.wasted) hooks.wasted(id, reason);
    return true;
}

bool Server::Spawn(PlayerId id, SpawnPlace place) {
    Session* s = Find(id);
    if (!s) return false;
    if (place.map.empty()) place.map = config_.map;
    if (!FindMap(place.map) || !IsFinitePlace(place)) return false;
    if (!place.hasPlace) place.x = place.y = place.z = place.yaw = 0;
    EndPlacing(*s, true);  // a new entry: what was being placed is not any more
    s = Find(id);
    if (!s) return false;
    FlushPolicy(*s);   // the rules and the files of the world come before the way into it
    FlushManifest();
    DismountPlayer(id);  // a new entry: nobody rides into it
    Player& p = s->player;
    if (p.dead) {
        p.dead = false;
        SendLife(*s);  // before the way into the world: the character gets up, then goes
    }
    p.epoch++;
    p.spawning = true;
    p.spawned = false;
    p.hasPos = false;
    p.correcting = false;
    p.place = std::move(place);
    Writer w(Msg::EnterWorld);
    w.U32(p.epoch);
    w.Str(p.place.map);
    w.U8(p.place.hasPlace ? 1 : 0);
    for (float v : {p.place.x, p.place.y, p.place.z, p.place.yaw}) w.F32(v);
    LogLine("[enter] " + p.name + ": map " + p.place.map + (p.place.hasPlace ? " at a place" : ""));
    return net::Send(s->peer, net::kChanEvents, w.Data());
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
    DismountPlayer(id);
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
    const std::string clientVersion = r.Str(kMaxVersion);
    const std::string gameHash = r.Str(64);
    if (!r.Done() || !IsPlayerName(name) || clientVersion != CleanText(clientVersion) ||
        (!gameHash.empty() && !assets::IsHash(gameHash))) {
        Reject(peer, RejectReason::BadName, "bad player name or client details");
        return;
    }
    if (sessions_.size() >= static_cast<size_t>(config_.maxPlayers)) {
        Reject(peer, RejectReason::ServerFull, "the server is full");
        return;
    }
    if (NameTaken(name)) {
        Reject(peer, RejectReason::NameTaken, "this name is already on the server");
        return;
    }
    const uint16_t wire = FreeWireId();
    const std::string address = AddressText(peer->address);
    if (accounts_) {
        if (const core::Ban* ban = accounts_->AddressBan(address, std::time(nullptr))) {
            Reject(peer, RejectReason::Kicked, "you are banned from this server: " + ban->reason);
            return;
        }
    }

    // the gamemode's word on it, before anything of them is kept
    if (hooks.connect) {
        std::string reason;
        if (!hooks.connect(Joining{name, address, clientVersion, gameHash}, &reason)) {
            reason = CleanText(reason).substr(0, kMaxText);
            LogLine("[refused] " + name + ": " + reason);
            Reject(peer, RejectReason::Refused, reason.empty() ? "refused by the server" : reason);
            return;
        }
    }

    const PlayerId serial = nextSerial_++;
    auto session = std::make_unique<Session>();
    session->peer = peer;
    session->player.serial = serial;
    session->player.wireId = wire;
    session->player.name = name;
    session->player.version = clientVersion;
    session->player.gameHash = gameHash;
    session->player.address = address;
    session->player.limits = core::MoveLimits{};
    peer->data = reinterpret_cast<void*>(static_cast<uintptr_t>(serial));

    FlushManifest();  // pending changes go to the others before the newcomer gets the current list
    Writer welcome(Msg::Welcome);
    welcome.U16(wire);
    welcome.U16(static_cast<uint16_t>(config_.maxPlayers));
    welcome.Str(config_.name);
    net::Send(peer, net::kChanEvents, welcome.Data());
    for (const auto& kv : sessions_) {
        Writer w(Msg::PlayerJoined);
        w.U16(kv.second->player.wireId);
        w.Str(kv.second->player.name);
        net::Send(peer, net::kChanEvents, w.Data());
    }
    for (const auto& kv : npcs_) {
        Writer w(Msg::PlayerJoined);
        w.U16(kv.second.player.wireId);
        w.Str(kv.second.player.name);
        net::Send(peer, net::kChanEvents, w.Data());
    }
    Writer joined(Msg::PlayerJoined);
    joined.U16(wire);
    joined.Str(name);
    Broadcast(joined.Data());
    Session& s = *sessions_.emplace(serial, std::move(session)).first->second;
    FlushPolicy(s);  // first the rules: with nothing turned on, everything of the game is off
    net::Send(peer, net::kChanEvents, ManifestPacket());
    if (!mapTerrain_.pieces.empty()) {  // before any way into the world
        net::Send(peer, net::kChanEvents, TerrainPacket());
        if (!terrainEdits_.empty())
            for (const auto& packet : EditPackets(terrainEdits_, true)) net::Send(peer, net::kChanEvents, packet);
    }
    // the build of the game as the client says it: what an owner puts into rp_policy.gameBuilds
    LogLine("[join] " + name + " (player " + std::to_string(wire) + ", client " + clientVersion + ", game " +
            (gameHash.empty() ? "none" : gameHash) + ")");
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
        const uint32_t epoch = r.U32();
        const uint32_t seq = r.U32();
        const uint32_t sentAt = r.U32();
        const MoveState state = r.State();
        if (!r.Done() || !IsFiniteState(state)) return;
        // a place in the world counts only from a player who is in it, in the entry the server asked for
        if (!(state.flags & kMoveNotInWorld) && (!s.player.spawned || epoch != s.player.epoch)) return;
        if (s.player.hasPos && static_cast<int32_t>(seq - s.moveSeq) <= 0) return;  // older than what we have
        s.moveSeq = seq;
        Move(s, sentAt, state, now);
        break;
    }
    case Msg::PolicyAck: {
        const uint32_t revision = r.U32();
        const uint16_t count = r.U16();
        if (!r.Ok() || count > kMaxFeatures) return;
        std::vector<std::string> missing;
        for (uint16_t i = 0; i < count && r.Ok(); i++) missing.push_back(CleanText(r.Str(kMaxFeatureName)));
        if (!r.Done() || revision != s.policyRevision) return;
        s.player.missing = std::move(missing);
        if (!s.player.missing.empty()) {
            // what the server's rules need and the client cannot do: it does not play here
            std::string list;
            for (const auto& feature : s.player.missing) list += (list.empty() ? "" : ", ") + feature;
            LogLine("[policy] the client of " + s.player.name + " cannot switch: " + list);
            Kick(id, "this server turns on what your client cannot switch (" + list + "): update your client");
        }
        break;
    }
    case Msg::Key: {
        const std::string key = r.Str(kMaxKeyName);
        const uint8_t down = r.U8();
        // only a key somebody wants to hear (one just given up may still be on its way); a release only after its press,
        // so only presses need a limit and none can stay down here for ever
        if (!r.Done() || !s.keys.count(key)) return;
        if (down) {
            if (!s.keyPresses.Take(now) || !s.keysDown.insert(key).second) return;
        } else if (!s.keysDown.erase(key)) {
            return;
        }
        if (hooks.key) hooks.key(id, key, down != 0);
        break;
    }
    case Msg::Interact: {
        const uint32_t object = r.U32();
        if (r.Done()) Interact(s, object, now);
        break;
    }
    case Msg::UseResource: {
        const std::string layer = r.Str(kMaxResourceLayer);
        const float x = r.F32(), y = r.F32(), z = r.F32();
        if (r.Done()) UseResource(s, layer, x, y, z, now);
        break;
    }
    case Msg::Placed: {
        const uint8_t confirmed = r.U8();
        const std::string row = r.Str(kMaxGameName);
        const float x = r.F32(), y = r.F32(), z = r.F32(), yaw = r.F32();
        const int across = r.U8(), along = r.U8();
        if (r.Done() && confirmed <= 1) Placed(s, confirmed != 0, row, x, y, z, yaw, across, along, now);
        break;
    }
    case Msg::UseField: {
        const uint32_t field = r.U32();
        const int square = r.U16();
        if (r.Done()) UseField(s, field, square, now);
        break;
    }
    case Msg::Swing: {
        const uint8_t phase = r.U8(), blow = r.U8();
        const int16_t pitch = static_cast<int16_t>(r.U16()), yaw = static_cast<int16_t>(r.U16());
        ArrowFrom from;
        for (int16_t& v : from) v = static_cast<int16_t>(r.U16());
        if (r.Done() && phase <= kSwingStop && blow < kBlows && (yaw == kAimAhead || (yaw >= -1800 && yaw <= 1800)))
            Swing(s, phase, static_cast<Blow>(blow), std::clamp<int16_t>(pitch, -kMaxAimPitch, kMaxAimPitch), yaw, from, now);
        break;
    }
    case Msg::Guard: {
        const uint8_t on = r.U8(), side = r.U8();
        if (r.Done() && on <= 1 && side < kBlows) Guard(s, on != 0, static_cast<Blow>(side), now);
        break;
    }
    case Msg::Ride: {
        // only "I got off": the game's own key, or the game's horse could not be made; getting on is the server's word
        const uint8_t on = r.U8();
        if (r.Done() && on == 0) DismountPlayer(id);
        break;
    }
    case Msg::Spawned: {
        const uint32_t epoch = r.U32();
        if (!r.Done() || !s.player.spawning || epoch != s.player.epoch) return;
        s.player.spawning = false;
        s.player.spawned = true;
        // from here the movement is measured: from the place asked for, or from wherever the game starts a character
        s.check.Clear(now);
        if (s.player.place.hasPlace)
            s.check.Place(s.player.place.x, s.player.place.y, s.player.place.z, s.player.place.yaw, now);
        LogLine("[spawn] " + s.player.name + " is in the world (" + s.player.place.map + ")");
        if (hooks.spawn) hooks.spawn(id);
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
        if (!r.Done() || revision != revision_ || manifestDirty_ || s.player.ready) return;
        s.player.ready = true;
        if (hooks.ready) hooks.ready(id);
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
        auto isPassword = [](const std::string& key) {
            std::string start = key.substr(0, 8);
            for (char& ch : start)
                if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + 32);
            return start == "password";
        };
        if (s.authDocuments.count(doc) && (action == "login" || action == "register")) {
            std::string name, password;
            for (auto& [key, value] : values) {
                if (key == "name") name = value;
                if (key == "password") password = value;
                if (isPassword(key)) core::Wipe(value);
            }
            Authenticate(id, action, name, std::move(password));
            return;
        }
        // no field called password ever reaches a script, whatever window it came from
        for (auto& [key, value] : values)
            if (isPassword(key)) core::Wipe(value);
        values.erase(std::remove_if(values.begin(), values.end(), [&](const auto& v) { return isPassword(v.first); }), values.end());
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
        if (event.packet->dataLength > kMaxClientPacket) {
            enet_packet_destroy(event.packet);
            enet_peer_disconnect_later(peer, 0);
            break;
        }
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
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point from, Clock::time_point to) {
        return std::chrono::duration<double, std::milli>(to - from).count();
    };
    lastPoll_ = {};
    auto mark = Clock::now();
    ENetEvent event{};
    int result = enet_host_service(host_, &event, timeoutMs);
    lastPoll_.enet += ms(mark, Clock::now());
    // bounded, so that a flood cannot keep the server from its timers
    for (int handled = 0; result > 0 && host_; handled++) {
        mark = Clock::now();
        HandleEvent(event);
        ProcessKicks();
        const auto handledAt = Clock::now();
        lastPoll_.handling += ms(mark, handledAt);
        if (handled >= 2000) break;
        result = enet_host_service(host_, &event, 0);
        lastPoll_.enet += ms(handledAt, Clock::now());
    }
    if (!host_) return;
    mark = Clock::now();
    if (accounts_) accounts_->Poll();
    const uint32_t now = enet_time_get();
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (now - it->second.since > kHelloTimeoutMs) {
            enet_peer_disconnect_later(it->first, 0);
            it = pending_.erase(it);
        } else {
            ++it;
        }
    }
    // a client that does not obey a correction: its movement stays unheard, and the gamemode hears about it
    for (const PlayerId id : Players()) {
        Session* s = Find(id);
        if (!s || !s->player.correcting || now - s->correctedAt < kIgnoredMs) continue;
        const uint32_t epoch = s->player.epoch;
        Violation(id, {"ignored", 0, 0}, true, now);
        s = Find(id);
        if (s && s->player.epoch == epoch && s->player.correcting) Correct(*s, now);
    }
    ProcessKicks();
    std::vector<PlayerId> landing;  // a blow's hook may make others go: by id
    for (auto& kv : sessions_)
        if (kv.second->striking && static_cast<int32_t>(now - kv.second->strikeAt) >= 0) landing.push_back(kv.first);
    for (const PlayerId id : landing)
        if (Session* s = Find(id); s && s->striking) Land(*s, now);
    for (auto& kv : sessions_) {
        FlushPolicy(*kv.second);
        FlushKeys(*kv.second);
        FlushFrozen(*kv.second);
        FlushHand(*kv.second);
        FlushCarry(*kv.second);
        FlushWear(*kv.second);
        FlushArmed(*kv.second);
        FlushResources(*kv.second);
        FlushBuildings(*kv.second);
        FlushFields(*kv.second);
    }
    FlushManifest();
    UpdateWorld(now);
    if (!host_) return;
    for (auto& kv : sessions_) SendClock(*kv.second, now);
    StepNpcs(now);
    StepArrows(now);
    auto at = Clock::now();
    lastPoll_.world = ms(mark, at);
    SendSnapshots(now);
    mark = Clock::now();
    lastPoll_.snapshots = ms(at, mark);
    SendFiles(now);
    at = Clock::now();
    lastPoll_.files = ms(mark, at);
    enet_host_flush(host_);
    lastPoll_.sending = ms(at, Clock::now());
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
        const auto consider = [&](const Player& p) {
            if (p.serial == me.serial || !p.hasPos || p.dimension != me.dimension) return;
            const float dx = p.state.x - me.state.x, dy = p.state.y - me.state.y, dz = p.state.z - me.state.z;
            const float d = dx * dx + dy * dy + dz * dz;
            if (d <= limit) nearby.emplace_back(d, &p);
        };
        for (auto& other : sessions_) consider(other.second->player);
        for (auto& npc : npcs_) consider(npc.second.player);
        const size_t count = std::min(nearby.size(), static_cast<size_t>(config_.viewPlayers));
        std::partial_sort(nearby.begin(), nearby.begin() + count, nearby.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        // how those it now sees look, when it has not heard that yet. A player's look is told only to who sees them.
        for (size_t i = 0; i < count; i++) {
            const Player& p = *nearby[i].second;
            if (!p.lookRevision) continue;
            auto& heard = viewer.second->looksHeard[p.wireId];
            if (heard.first == p.serial && heard.second == p.lookRevision) continue;
            heard = {p.serial, p.lookRevision};
            Writer w(Msg::PlayerLook);
            w.U16(p.wireId);
            w.Look(p.look);
            net::Send(viewer.second->peer, net::kChanEvents, w.Data());
        }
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

bool Server::SetLook(PlayerId id, const PlayerLook& look) {
    Player* player = nullptr;
    if (Session* s = Find(id)) player = &s->player;
    else if (const auto npc = npcs_.find(id); npc != npcs_.end()) player = &npc->second.player;
    if (!player || !IsLook(look)) return false;
    if (player->look == look) return true;
    player->look = look;
    player->lookRevision++;  // those who see them hear it with the next snapshots
    return true;
}

// ---------------------------------------------------------------- figures the server moves

bool Server::NameTaken(const std::string& name) const {
    const auto lower = [](std::string v) {
        for (char& c : v)
            if (c >= 'A' && c <= 'Z') c += 32;
        return v;
    };
    const std::string wanted = lower(name);
    for (const auto& kv : sessions_)
        if (lower(kv.second->player.name) == wanted) return true;
    for (const auto& kv : npcs_)
        if (lower(kv.second.player.name) == wanted) return true;
    return false;
}

uint16_t Server::FreeWireId() const {
    std::set<uint16_t> used;
    for (const auto& kv : sessions_) used.insert(kv.second->player.wireId);
    for (const auto& kv : npcs_) used.insert(kv.second.player.wireId);
    uint16_t wire = 1;
    while (used.count(wire)) wire++;
    return wire;
}

PlayerId Server::CreateNpc(const std::string& owner, const std::string& name, const MoveState& at, uint16_t dimension) {
    if (!IsPlayerName(name) || name != CleanText(name) || npcs_.size() >= kMaxNpcs || NameTaken(name)) return 0;
    if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z) || !std::isfinite(at.yaw)) return 0;
    Npc npc;
    npc.owner = owner;
    Player& p = npc.player;
    p.serial = nextSerial_++;
    p.wireId = FreeWireId();
    p.name = name;
    p.hasPos = true;
    p.spawned = true;
    p.ready = true;
    p.dimension = dimension;
    p.state = at;
    p.state.vx = p.state.vy = p.state.vz = 0;
    p.state.flags = 0;
    p.stateTime = enet_time_get();
    p.lookRevision = 1;  // heard at once, also with nothing said of it
    const PlayerId id = p.serial;
    Writer joined(Msg::PlayerJoined);
    joined.U16(p.wireId);
    joined.Str(p.name);
    npcs_.emplace(id, std::move(npc));
    Broadcast(joined.Data());
    return id;
}

bool Server::RemoveNpc(PlayerId id) {
    const auto it = npcs_.find(id);
    if (it == npcs_.end()) return false;
    Writer w(Msg::PlayerLeft);
    w.U16(it->second.player.wireId);
    if (const PlayerId rider = RiderOf(id)) DismountPlayer(rider);
    npcs_.erase(it);
    Broadcast(w.Data());
    return true;
}

std::vector<PlayerId> Server::Npcs() const {
    std::vector<PlayerId> ids;
    for (const auto& kv : npcs_) ids.push_back(kv.first);
    return ids;
}

bool Server::WalkNpc(PlayerId id, float x, float y, float z, float speed) {
    const auto it = npcs_.find(id);
    if (it == npcs_.end() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(speed) ||
        speed <= 0 || speed > 1000)
        return false;
    Npc& npc = it->second;
    npc.walking = true;
    npc.tx = x;
    npc.ty = y;
    npc.tz = z;
    npc.speed = speed;
    npc.rest.clear();
    return true;
}

bool Server::WalkNpcPath(PlayerId id, const std::vector<std::array<float, 3>>& points, float speed) {
    if (points.empty() || points.size() > 512) return false;
    for (const auto& p : points)
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) return false;
    if (!WalkNpc(id, points[0][0], points[0][1], points[0][2], speed)) return false;
    Npc& npc = npcs_.find(id)->second;
    npc.rest.assign(points.begin() + 1, points.end());
    return true;
}

bool Server::PlaceNpc(PlayerId id, float x, float y, float z, float yaw) {
    const auto it = npcs_.find(id);
    if (it == npcs_.end() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(yaw)) return false;
    Npc& npc = it->second;
    npc.walking = false;
    npc.rest.clear();
    npc.player.state = MoveState{x, y, z, 0, 0, 0, yaw, 0};
    npc.player.stateTime = enet_time_get();
    return true;
}

bool Server::StopNpc(PlayerId id) {
    const auto it = npcs_.find(id);
    if (it == npcs_.end()) return false;
    Npc& npc = it->second;
    npc.walking = false;
    npc.rest.clear();
    npc.player.state.vx = npc.player.state.vy = npc.player.state.vz = 0;
    return true;
}

// the figures that walk, a step of the time since the last one; each is told of at the end, once it stands
void Server::StepNpcs(uint32_t now) {
    if (npcs_.empty()) {
        lastNpcStep_ = now;
        return;
    }
    const float seconds = std::min(0.25f, static_cast<float>(now - lastNpcStep_) / 1000.0f);
    lastNpcStep_ = now;
    std::vector<std::pair<PlayerId, std::string>> arrived;
    for (auto& [id, npc] : npcs_) {
        MoveState& s = npc.player.state;
        npc.player.stateTime = now;  // the picture of it stays fresh also while it stands
        if (const PlayerId rider = RiderOf(id)) {  // an animal that is ridden goes where its rider goes
            if (const Session* r = Find(rider); r && r->player.hasPos) {
                s = r->player.state;
                npc.player.dimension = r->player.dimension;
            }
            continue;
        }
        if (!npc.walking) continue;
        // with the ground of the map, only x and y are walked: the height is the ground's
        const bool onGround = terrain_.Ready();
        const float dx = npc.tx - s.x, dy = npc.ty - s.y, dz = onGround ? 0.0f : npc.tz - s.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz), step = npc.speed * seconds;
        const auto stand = [&](float x, float y) {
            float ground;
            return onGround && terrain_.Ground(x, y, &ground) ? ground + core::Terrain::kStand : s.z;
        };
        if (distance <= step || distance < 0.01f) {
            s.x = npc.tx, s.y = npc.ty, s.z = onGround ? stand(s.x, s.y) : npc.tz;
            s.vx = s.vy = s.vz = 0;
            if (!npc.rest.empty()) {  // on to the next place
                const auto next = npc.rest.front();
                npc.rest.pop_front();
                npc.tx = next[0], npc.ty = next[1], npc.tz = next[2];
                continue;
            }
            npc.walking = false;
            arrived.emplace_back(id, npc.owner);
            continue;
        }
        s.vx = dx / distance * npc.speed;
        s.vy = dy / distance * npc.speed;
        s.x += s.vx * seconds;
        s.y += s.vy * seconds;
        if (onGround) {
            const float z = stand(s.x, s.y);
            s.vz = seconds > 0 ? (z - s.z) / seconds : 0;
            s.z = z;
        } else {
            s.vz = dz / distance * npc.speed;
            s.z += s.vz * seconds;
        }
        if (dx != 0 || dy != 0) s.yaw = std::atan2(dy, dx) * 57.29578f;
    }
    for (const auto& [id, owner] : arrived)
        if (hooks.npcArrived && npcs_.count(id)) hooks.npcArrived(id, owner);
}

// ---------------------------------------------------------------- riders

bool Server::MountPlayer(PlayerId player, PlayerId animal) {
    Session* s = Find(player);
    const auto npc = npcs_.find(animal);
    if (!s || npc == npcs_.end()) return false;
    const Creature* creature = FindCreature(npc->second.player.look.creature);
    if (!creature || !creature->riderIdle || npc->second.player.look.dead) return false;
    for (const auto& [rider, under] : mounts_)
        if (under == animal && rider != player) return false;  // it carries one
    if (!s->player.look.creature.empty()) return false;
    PlayerLook look = s->player.look;
    look.mount = creature->key;
    if (!SetLook(player, look)) return false;
    mounts_[player] = animal;
    SendRide(*s, true);
    npc->second.walking = false;
    npc->second.rest.clear();
    return true;
}

bool Server::DismountPlayer(PlayerId player) {
    const auto it = mounts_.find(player);
    if (it == mounts_.end()) return false;
    const PlayerId animal = it->second;
    mounts_.erase(it);
    if (const auto npc = npcs_.find(animal); npc != npcs_.end()) {
        MoveState& m = npc->second.player.state;  // it stands where it was ridden to
        m.vx = m.vy = m.vz = 0;
    }
    if (Session* s = Find(player)) {
        if (!s->player.look.mount.empty()) {
            PlayerLook look = s->player.look;
            look.mount.clear();
            SetLook(player, look);
        }
        SendRide(*s, false);
    }
    return true;
}

PlayerId Server::MountOf(PlayerId player) const {
    const auto it = mounts_.find(player);
    return it == mounts_.end() ? 0 : it->second;
}

PlayerId Server::RiderOf(PlayerId animal) const {
    for (const auto& [rider, under] : mounts_)
        if (under == animal) return rider;
    return 0;
}

// ---------------------------------------------------------------- arrows

void Server::SendNearPoint(float x, float y, float z, uint16_t dimension, PlayerId also, const std::vector<uint8_t>& data) {
    const float view = config_.viewDistance * config_.viewDistance;
    for (auto& kv : sessions_) {
        const Player& o = kv.second->player;
        if (!o.hasPos || o.dimension != dimension) continue;
        const float dx = o.state.x - x, dy = o.state.y - y, dz = o.state.z - z;
        if (o.serial == also || dx * dx + dy * dy + dz * dz <= view) net::Send(kv.second->peer, net::kChanEvents, data);
    }
}

namespace {
constexpr float kArrowEyeUp = 60;       // cm: where an arrow leaves, above a character's middle
constexpr float kArrowAhead = 60;       // cm: ... and in front of it
constexpr float kArrowMaxMs = 7000;     // an arrow that has flown this long is lost
constexpr float kArrowMaxRange = 12000; // cm from where it left
constexpr float kRiderLift = 70;        // cm: a rider's body is this much above its character's middle
constexpr int kArrowFromAside = 200;    // cm: how far from the character's middle a client may put its arrow's start
constexpr int kArrowFromBelow = 100, kArrowFromAbove = 250;
}  // namespace

void Server::ShootArrow(Session& s, uint32_t heldMs, float power, int16_t pitchTenths, int16_t yawTenths, const ArrowFrom& from,
                        uint32_t now) {
    const Player& p = s.player;
    if (arrows_.size() >= 256) return;
    if (hooks.shoot && !hooks.shoot(p.serial, power, p.weaponOwner)) return;
    if (!Find(p.serial)) return;
    const float yaw = (yawTenths == kAimAhead ? p.state.yaw : static_cast<float>(yawTenths) * 0.1f) * 0.017453293f,
                pitch = static_cast<float>(pitchTenths) * 0.1f * 0.017453293f;
    const float cp = std::cos(pitch), dx = cp * std::cos(yaw), dy = cp * std::sin(yaw), dz = std::sin(pitch);
    FlyingArrow a;
    a.id = nextArrow_++;
    a.shooter = p.serial;
    a.owner = p.weaponOwner;
    // where the client's bow holds the arrow, when it is where a bow of this character can be; else in front of it
    if (from[0] != kNoArrowFrom && std::abs(from[0]) <= kArrowFromAside && std::abs(from[1]) <= kArrowFromAside &&
        from[2] >= -kArrowFromBelow && from[2] <= kArrowFromAbove) {
        a.x = p.state.x + from[0];
        a.y = p.state.y + from[1];
        a.z = p.state.z + from[2];
    } else {
        a.x = p.state.x + dx * kArrowAhead;
        a.y = p.state.y + dy * kArrowAhead;
        a.z = p.state.z + (p.look.mount.empty() ? 0.0f : kRiderLift) + kArrowEyeUp + dz * kArrowAhead;
    }
    a.startX = a.x, a.startY = a.y;
    const float speed = p.weapon.arrowSpeed * power;
    // a rider's arrow keeps the horse's way: what is shot from a gallop goes faster along it
    a.vx = dx * speed + p.state.vx;
    a.vy = dy * speed + p.state.vy;
    a.vz = dz * speed;
    a.dimension = p.dimension;
    a.born = now;
    a.heldMs = heldMs;
    a.power = power;
    Writer w(Msg::Arrow);
    w.U32(a.id);
    w.U16(p.wireId);
    for (const float v : {a.x, a.y, a.z, a.vx, a.vy, a.vz}) w.F32(v);
    SendNearPoint(a.x, a.y, a.z, a.dimension, p.serial, w.Data());
    arrows_.push_back(std::move(a));
}

// Each arrow goes on by the time since the last step, in short stretches that are looked along for the ground and for
// a body: a character (a cylinder around its middle) or an animal, other than the shooter's own and the one it sits on.
void Server::StepArrows(uint32_t now) {
    if (arrows_.empty()) {
        lastArrowStep_ = now;
        return;
    }
    const float seconds = std::min(0.25f, static_cast<float>(now - lastArrowStep_) / 1000.0f);
    lastArrowStep_ = now;
    struct Landed {
        FlyingArrow arrow;
        uint8_t how;
        PlayerId victim;
        bool blocked;
    };
    std::vector<Landed> done;
    for (auto it = arrows_.begin(); it != arrows_.end();) {
        FlyingArrow& a = *it;
        const Session* shooter = Find(a.shooter);
        const PlayerId own = MountOf(a.shooter);
        uint8_t how = 255;
        PlayerId victim = 0;
        bool blocked = false;
        const int pieces = std::max(1, static_cast<int>(std::ceil(std::sqrt(a.vx * a.vx + a.vy * a.vy + a.vz * a.vz) * seconds / 25.0f)));
        const float dt = seconds / static_cast<float>(pieces);
        for (int i = 0; i < pieces && how == 255; i++) {
            a.x += a.vx * dt;
            a.y += a.vy * dt;
            a.z += a.vz * dt;
            a.vz -= kArrowGravity * dt;
            float ground;
            if (terrain_.Ready() && terrain_.Ground(a.x, a.y, &ground) && a.z <= ground) {
                a.z = ground;
                how = kArrowStuck;
                break;
            }
            float best = 1e9f;
            for (auto& kv : sessions_) {
                const Player& o = kv.second->player;
                if (o.serial == a.shooter || !o.spawned || o.dead || !o.hasPos || o.dimension != a.dimension) continue;
                const float lift = !o.look.mount.empty() ? kRiderLift : 0.0f;
                const float dx = a.x - o.state.x, dy = a.y - o.state.y, dz = a.z - (o.state.z + lift);
                const float flat = std::sqrt(dx * dx + dy * dy);
                if (flat > kBodyRadius || std::fabs(dz) > 100) continue;
                if (flat < best) {
                    best = flat;
                    victim = o.serial;
                    const float tx = a.startX - o.state.x, ty = a.startY - o.state.y;
                    blocked = o.guard && AngleBetween(Heading(tx, ty), o.state.yaw) <= kFacingBlock;
                }
                how = kArrowHit;
            }
            if (how == 255)
                for (const auto& [id, npc] : npcs_) {
                    const Player& o = npc.player;
                    const Creature* creature = o.look.creature.empty() || o.look.dead ? nullptr : FindCreature(o.look.creature);
                    if (!creature || id == own || o.dimension != a.dimension) continue;
                    const float dx = a.x - o.state.x, dy = a.y - o.state.y, dz = a.z - o.state.z;
                    if (std::sqrt(dx * dx + dy * dy) > creature->radius * 0.6f || std::fabs(dz) > 90) continue;
                    victim = id;
                    blocked = false;
                    how = kArrowHit;
                    break;
                }
        }
        const float fx = a.x - a.startX, fy = a.y - a.startY;
        if (how == 255 && (now - a.born > kArrowMaxMs || fx * fx + fy * fy > kArrowMaxRange * kArrowMaxRange || a.z < -50000)) how = kArrowLost;
        if (how == 255) {
            ++it;
            continue;
        }
        done.push_back({a, how, victim, blocked});
        it = arrows_.erase(it);
        (void)shooter;
    }
    for (const Landed& d : done) {
        Writer w(Msg::ArrowEnd);
        w.U32(d.arrow.id);
        w.U8(d.how);
        w.F32(d.arrow.x);
        w.F32(d.arrow.y);
        w.F32(d.arrow.z);
        SendNearPoint(d.arrow.x, d.arrow.y, d.arrow.z, d.arrow.dimension, d.arrow.shooter, w.Data());
        if (d.how != kArrowHit || !hooks.swing || !Find(d.arrow.shooter)) continue;
        const float fx = d.arrow.x - d.arrow.startX, fy = d.arrow.y - d.arrow.startY;
        SwingBlow blow;
        blow.blow = Blow::Thrust;
        blow.heldMs = d.arrow.heldMs;
        blow.ranged = true;
        blow.power = d.arrow.power;
        blow.speed = std::sqrt(d.arrow.vx * d.arrow.vx + d.arrow.vy * d.arrow.vy + d.arrow.vz * d.arrow.vz);
        hooks.swing(d.arrow.shooter, {{d.victim, std::sqrt(fx * fx + fy * fy), d.blocked}}, blow, d.arrow.owner);
    }
}

bool Server::SetCreator(PlayerId id, const std::string& owner, const CreatorLook* look, uint8_t camera) {
    Session* s = Find(id);
    if (!s || (look && (!IsCreatorLook(*look) || camera >= kCreatorCameraCount))) return false;
    if (!look && s->creatorOwner.empty()) return true;  // there is none to take away
    s->creatorOwner = look ? owner : std::string();
    Writer w(Msg::Creator);
    w.U8(look ? 1 : 0);
    if (look) {
        w.U8(camera);
        w.Creator(*look);
    }
    return net::Send(s->peer, net::kChanEvents, w.Data());
}

bool Server::SetDimension(PlayerId id, uint16_t dimension) {
    Session* s = Find(id);
    if (!s) return false;
    s->player.dimension = dimension;  // the next look at the world brings and takes what there is
    return true;
}

bool Server::InZone(PlayerId id, uint32_t zone) const {
    const auto found = sessions_.find(id);
    return found != sessions_.end() && found->second->inZones.count(zone) != 0 && world_.FindZone(zone);
}

bool Server::SetClock(const std::string& owner, double seconds, double rate) {
    return clock_.Set(owner, seconds, rate, enet_time_get());
}

double Server::ClockSeconds() const { return clock_.At(enet_time_get()); }

void Server::SendClock(Session& s, uint32_t now) {
    if (s.clockRevision == clock_.Revision() && (!clock_.On() || now - s.clockSent < kClockMs)) return;
    // a clock that was never set is not news to somebody new
    const bool news = clock_.On() || clock_.Date().season != kNoSeason || s.clockRevision != 0;
    s.clockRevision = clock_.Revision();
    s.clockSent = now;
    if (!news) return;
    Writer w(Msg::Clock);
    w.U8(clock_.On() ? 1 : 0);
    w.F32(static_cast<float>(clock_.At(now)));
    w.F32(static_cast<float>(clock_.Rate()));
    const Calendar& date = clock_.Date();
    w.U8(date.season);
    w.U8(date.weather);
    w.U16(date.day);
    w.U16(date.year);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

void Server::UpdateWorld(uint32_t now) {
    if (now - lastWorld_ < kWorldMs) return;
    lastWorld_ = now;
    struct Crossing {
        PlayerId player;
        uint32_t zone;
        std::string owner;
        bool entered;
    };
    std::vector<Crossing> crossed;
    for (auto& [id, session] : sessions_) {
        Session& s = *session;
        const Player& p = s.player;
        const bool there = p.spawned && p.hasPos && !p.dead;  // somebody who is nowhere sees nothing and is in no zone

        std::vector<const core::WorldObject*> seen;
        if (there)
            seen = world_.Seen(p.state.x, p.state.y, p.state.z, p.dimension,
                               [&s](uint32_t object) { return s.shownObjects.count(object) != 0; });
        std::set<uint32_t> shown;
        for (const core::WorldObject* object : seen) shown.insert(object->id);
        for (const uint32_t object : s.shownObjects) {
            if (shown.count(object)) continue;
            Writer w(Msg::ObjectRemove);
            w.U32(object);
            net::Send(s.peer, net::kChanEvents, w.Data());
            s.usedAt.erase(object);
        }
        for (const core::WorldObject* object : seen) {
            if (s.shownObjects.count(object->id)) continue;
            Writer w(Msg::ObjectAdd);
            w.U32(object->id);
            for (const float v : {object->x, object->y, object->z}) w.F32(v);
            w.F32(object->prompt.empty() ? 0.0f : object->useRange);
            w.U8(object->fallback ? 1 : 0);
            w.Str(object->label);
            w.Str(object->useRange > 0 ? object->prompt : std::string());
            net::Send(s.peer, net::kChanEvents, w.Data());
        }
        s.shownObjects = std::move(shown);

        std::set<uint32_t> in;
        if (there)
            for (const auto& [zone, area] : world_.Zones())
                if (area.Holds(p.state.x, p.state.y, p.state.z, p.dimension)) in.insert(zone);
        for (const uint32_t zone : s.inZones)
            if (const core::Zone* area = world_.FindZone(zone); area && !in.count(zone)) crossed.push_back({id, zone, area->owner, false});
        for (const uint32_t zone : in)
            if (!s.inZones.count(zone)) crossed.push_back({id, zone, world_.FindZone(zone)->owner, true});
        s.inZones = std::move(in);
    }
    // the scripts hear of it after all is looked at: what they do may change the world and who is here
    for (const Crossing& c : crossed) {
        if (!Find(c.player) || !world_.FindZone(c.zone)) continue;
        if (hooks.zone) hooks.zone(c.player, c.zone, c.owner, c.entered);
        if (!host_) return;
    }
    ProcessKicks();
}

void Server::RefuseUse(Session& s, const char* why, uint32_t now) {
    s.refusedUses++;
    if (s.refusedLoggedAt && now - s.refusedLoggedAt < kRefusedLogMs) return;
    s.refusedLoggedAt = now ? now : 1;
    LogLine("[interact] " + s.player.name + ": refused (" + why + ")" +
            (s.refusedUses > 1 ? ", " + std::to_string(s.refusedUses) + " refused since joining" : ""));
}

const ResourceKind* Server::FindKind(const std::string& layer, std::string* owner) const {
    for (auto it = resourceKinds_.rbegin(); it != resourceKinds_.rend(); ++it)
        for (const ResourceKind& kind : it->second)
            if (kind.layer == layer) {
                if (owner) *owner = it->first;
                return &kind;
            }
    return nullptr;
}

bool Server::SetResourceKinds(const std::string& owner, std::vector<ResourceKind> kinds) {
    for (const ResourceKind& kind : kinds)
        if (!IsResourceLayer(kind.layer) || kind.prompt.empty() || kind.prompt.size() > kMaxResourcePrompt ||
            CleanText(kind.prompt) != kind.prompt || !kind.reach || kind.reach > kMaxResourceReach)
            return false;
    size_t all = kinds.size();
    for (const auto& [other, theirs] : resourceKinds_)
        if (other != owner) all += theirs.size();
    if (all > kMaxResourceKinds) return false;
    const auto found = std::find_if(resourceKinds_.begin(), resourceKinds_.end(),
                                    [&](const auto& one) { return one.first == owner; });
    if (found == resourceKinds_.end() ? kinds.empty() : found->second == kinds) return true;  // nothing changes
    if (found != resourceKinds_.end()) resourceKinds_.erase(found);
    if (!kinds.empty()) resourceKinds_.emplace_back(owner, std::move(kinds));
    kindsRevision_++;
    return true;
}

bool Server::SetResourceTaken(const std::string& owner, const ResourceRef& thing, bool taken, bool fell) {
    if (!IsResourceLayer(thing.layer) || std::abs(static_cast<float>(thing.x)) > kMaxResourceCoordinate ||
        std::abs(static_cast<float>(thing.y)) > kMaxResourceCoordinate)
        return false;
    const auto found = taken_.find(thing);
    if (taken) {
        if (found != taken_.end()) return found->second == owner;
        if (taken_.size() >= kMaxTakenResources) return false;
        taken_.emplace(thing, owner);
        ShareResource(fell ? ResourceOp::Fell : ResourceOp::Take, {thing});
        return true;
    }
    if (found == taken_.end() || found->second != owner) return false;
    taken_.erase(found);
    ShareResource(ResourceOp::Restore, {thing});
    return true;
}

void Server::SendResources(ENetPeer* peer, ResourceOp op, const std::vector<ResourceRef>& things) {
    for (size_t from = 0; from < things.size() || (op == ResourceOp::Reset && !from); from += kResourcesPerMessage) {
        const size_t count = std::min(kResourcesPerMessage, things.size() - std::min(from, things.size()));
        Writer w(Msg::Resources);
        // only the first message of a reset empties what the client has
        w.U8(static_cast<uint8_t>(op == ResourceOp::Reset && from ? ResourceOp::Take : op));
        w.U16(static_cast<uint16_t>(count));
        for (size_t i = from; i < from + count; i++) {
            w.Str(things[i].layer);
            w.U32(static_cast<uint32_t>(things[i].x));
            w.U32(static_cast<uint32_t>(things[i].y));
        }
        net::Send(peer, net::kChanEvents, w.Data());
        if (things.empty()) break;
    }
}

void Server::ShareResource(ResourceOp op, const std::vector<ResourceRef>& things) {
    for (auto& kv : sessions_)
        if (kv.second->takenSent) SendResources(kv.second->peer, op, things);
}

void Server::FlushResources(Session& s) {
    if (s.kindsSent != kindsRevision_) {
        std::vector<const ResourceKind*> merged;
        std::set<std::string> named;
        for (auto it = resourceKinds_.rbegin(); it != resourceKinds_.rend(); ++it)
            for (const ResourceKind& kind : it->second)
                if (named.insert(kind.layer).second) merged.push_back(&kind);
        // somebody new is not told that there are none
        if (!merged.empty() || s.kindsSent) {
            Writer w(Msg::ResourceKinds);
            w.U16(static_cast<uint16_t>(merged.size()));
            for (const ResourceKind* kind : merged) {
                w.Str(kind->layer);
                w.Str(kind->prompt);
                w.U16(kind->reach);
            }
            net::Send(s.peer, net::kChanEvents, w.Data());
        }
        s.kindsSent = kindsRevision_;
    }
    if (s.takenSent) return;
    s.takenSent = true;
    if (taken_.empty()) return;
    std::vector<ResourceRef> all;
    all.reserve(taken_.size());
    for (const auto& [thing, owner] : taken_) all.push_back(thing);
    SendResources(s.peer, ResourceOp::Reset, all);
}

void Server::SendBuildings(ENetPeer* peer, BuildingOp op, const std::vector<Building>& buildings) {
    for (size_t from = 0; from < buildings.size() || (op == BuildingOp::Reset && !from); from += kBuildingsPerMessage) {
        const size_t count = std::min(kBuildingsPerMessage, buildings.size() - std::min(from, buildings.size()));
        Writer w(Msg::Buildings);
        // only the first message of a reset empties what the client has
        w.U8(static_cast<uint8_t>(op == BuildingOp::Reset && from ? BuildingOp::Set : op));
        w.U16(static_cast<uint16_t>(count));
        for (size_t i = from; i < from + count; i++) {
            const Building& b = buildings[i];
            w.U32(b.id);
            if (op == BuildingOp::Remove) continue;
            w.U8(b.furniture ? 1 : 0);
            w.Str(b.row);
            for (const float v : {b.x, b.y, b.z, b.yaw}) w.F32(v);
            w.U32(static_cast<uint32_t>(b.built));
            w.U32(static_cast<uint32_t>(b.built >> 32));
        }
        net::Send(peer, net::kChanEvents, w.Data());
        if (buildings.empty()) break;
    }
}

void Server::ShareBuilding(BuildingOp op, const Building& building) {
    for (auto& kv : sessions_)
        if (kv.second->buildingsSent) SendBuildings(kv.second->peer, op, {building});
}

void Server::FlushBuildings(Session& s) {
    if (s.buildingsSent) return;
    s.buildingsSent = true;
    if (buildings_.Count()) SendBuildings(s.peer, BuildingOp::Reset, buildings_.All());
}

uint32_t Server::CreateBuilding(const std::string& owner, const Building& building) {
    const uint32_t id = buildings_.Add(owner, building);
    if (id) ShareBuilding(BuildingOp::Set, *buildings_.Find(id));
    return id;
}

bool Server::SetBuildingBuilt(const std::string& owner, uint32_t id, uint64_t built) {
    const Building* one = buildings_.Find(id);
    const uint64_t before = one ? one->built : 0;
    one = buildings_.SetBuilt(owner, id, built);
    if (!one) return false;
    if (one->built != before) ShareBuilding(BuildingOp::Set, *one);
    return true;
}

bool Server::DestroyBuilding(const std::string& owner, uint32_t id, bool furniture) {
    if (!buildings_.Remove(owner, id, furniture)) return false;
    Building gone;
    gone.id = id;
    ShareBuilding(BuildingOp::Remove, gone);
    return true;
}

namespace {
std::vector<uint8_t> PlacingPacket(const std::string& row, uint8_t flags = 0) {
    Writer w(Msg::Placing);
    w.U8(row.empty() ? 0 : 1);
    w.U8(row.empty() ? 0 : flags);
    w.Str(row);
    return w.Data();
}
}  // namespace

bool Server::SetPlacing(PlayerId id, const std::string& owner, const std::string& row, uint8_t flags) {
    Session* s = Find(id);
    if (!s || (!row.empty() && !IsGameName(row)) || (flags & ~kPlaceFlags)) return false;
    if (row.empty()) {  // the owner ends it: nothing comes back to it
        if (s->placing.empty() || s->placingOwner != owner) return true;
        s->placing.clear();
        s->placingOwner.clear();
    } else {
        if (!s->placing.empty() && s->placingOwner != owner) EndPlacing(*s, false);
        s = Find(id);
        if (!s) return false;
        s->placing = row;
        s->placingOwner = owner;
        s->placingFlags = flags;
    }
    return net::Send(s->peer, net::kChanEvents, PlacingPacket(row, flags));
}

void Server::EndPlacing(Session& s, bool tellClient) {
    if (s.placing.empty()) return;
    const std::string row = std::exchange(s.placing, {}), owner = std::exchange(s.placingOwner, {});
    if (tellClient) net::Send(s.peer, net::kChanEvents, PlacingPacket({}));
    if (hooks.placed) hooks.placed(s.player.serial, false, row, 0, 0, 0, 0, 0, 0, owner);
}

// A client's game decides whether the ground and the world's things let a building stand there: the server has no map.
// What it knows it checks here (it asked for this placing, the character is alive and near the place), and the scripts
// check the rest (other buildings, protected places, what the character may build).
void Server::Placed(Session& s, bool confirmed, const std::string& row, float x, float y, float z, float yaw,
                    int across, int along, uint32_t now) {
    if (s.placing.empty() || row != s.placing) return;  // not asked for, or ended meanwhile
    const Player& p = s.player;
    const auto refuse = [&](const char* why) {
        RefuseUse(s, why, now);
        EndPlacing(s, true);  // the client's ghost went with its answer: the placing is over, as one given up
    };
    if (confirmed) {
        if (!s.uses.Take(now)) return refuse("too often");
        if (!p.spawned || p.dead || !p.hasPos) return refuse("not in the world, or dead");
        if (p.correcting) return refuse("the movement is being corrected");
        if (p.dimension != 0) return refuse("another dimension");
        if (!IsBuildingPlace(x, y, z, yaw)) return refuse("not a place");
        // a field's place is its corner, and all of it may lie to one side: its nearest point is what counts
        float dx = x - p.state.x, dy = y - p.state.y;
        if (s.placingFlags & kPlaceField) {
            if (!IsFieldSize(across, along) || yaw != 0) return refuse("not a field");
            x = OnFieldGrid(x);
            y = OnFieldGrid(y);
            dx = std::max({x - p.state.x, 0.0f, p.state.x - (x + across * kFieldSquare)});
            dy = std::max({y - p.state.y, 0.0f, p.state.y - (y + along * kFieldSquare)});
        } else if (across || along) {
            return refuse("not a building");
        }
        if (dx * dx + dy * dy > kMaxPlaceDistance * kMaxPlaceDistance || std::abs(z - p.state.z) > kMaxPlaceHeight)
            return refuse("a building too far");
    } else {
        x = y = z = yaw = 0;
        across = along = 0;
    }
    const std::string owner = s.placingOwner;
    s.placing.clear();
    s.placingOwner.clear();
    if (hooks.placed) hooks.placed(p.serial, confirmed, row, x, y, z, yaw, across, along, owner);
}

void Server::SendFields(ENetPeer* peer, BuildingOp op, const std::vector<Field>& fields) {
    for (size_t from = 0; from < fields.size() || (op == BuildingOp::Reset && !from); from += kFieldsPerMessage) {
        const size_t count = std::min(kFieldsPerMessage, fields.size() - std::min(from, fields.size()));
        Writer w(Msg::Fields);
        w.U8(static_cast<uint8_t>(op == BuildingOp::Reset && from ? BuildingOp::Set : op));
        w.U8(static_cast<uint8_t>(count));
        for (size_t i = from; i < from + count; i++) {
            const Field& f = fields[i];
            w.U32(f.id);
            if (op == BuildingOp::Remove) continue;
            for (const float v : {f.x, f.y, f.z}) w.F32(v);
            w.U8(f.across);
            w.U8(f.along);
            for (const FieldSquare& square : f.squares) {
                w.U8(square.state);
                w.U8(square.seed);
                w.U8(square.stage);
            }
        }
        net::Send(peer, net::kChanEvents, w.Data());
        if (fields.empty()) break;
    }
}

void Server::ShareField(BuildingOp op, const Field& field) {
    for (auto& kv : sessions_)
        if (kv.second->fieldsSent) SendFields(kv.second->peer, op, {field});
}

std::vector<uint8_t> Server::PromptsPacket() const {
    Writer w(Msg::FieldPrompts);
    for (int state = 0; state < kFieldStates; state++)
        w.Str(fieldPrompts_.empty() ? std::string() : fieldPrompts_.back().second[state]);
    return w.Data();
}

void Server::FlushFields(Session& s) {
    if (s.promptsSent != promptsRevision_) {
        // nothing is said to a player who has heard of no prompts while there are none
        if (s.promptsSent || !fieldPrompts_.empty()) net::Send(s.peer, net::kChanEvents, PromptsPacket());
        s.promptsSent = promptsRevision_;
    }
    if (s.fieldsSent) return;
    s.fieldsSent = true;
    if (fields_.Count()) SendFields(s.peer, BuildingOp::Reset, fields_.All());
}

uint32_t Server::CreateField(const std::string& owner, const Field& field) {
    const uint32_t id = fields_.Add(owner, field);
    if (id) ShareField(BuildingOp::Set, *fields_.Find(id));
    return id;
}

bool Server::SetFieldSquare(const std::string& owner, uint32_t id, size_t square, const FieldSquare& to) {
    bool changed = false;
    const Field* field = fields_.SetSquare(owner, id, square, to, &changed);
    if (!field) return false;
    if (changed) ShareField(BuildingOp::Set, *field);
    return true;
}

bool Server::DestroyField(const std::string& owner, uint32_t id) {
    if (!fields_.Remove(owner, id)) return false;
    Field gone;
    gone.id = id;
    ShareField(BuildingOp::Remove, gone);
    return true;
}

bool Server::SetFieldPrompts(const std::string& owner, const std::array<std::string, kFieldStates>& prompts) {
    bool any = false;
    for (const std::string& prompt : prompts) {
        if (prompt.size() > kMaxFieldPrompt) return false;
        any = any || !prompt.empty();
    }
    const auto found = std::find_if(fieldPrompts_.begin(), fieldPrompts_.end(),
                                    [&](const auto& one) { return one.first == owner; });
    if (found != fieldPrompts_.end()) {
        if (any && found->second == prompts) return true;
        fieldPrompts_.erase(found);
    } else if (!any) {
        return true;
    }
    if (any) fieldPrompts_.emplace_back(owner, prompts);
    promptsRevision_++;
    return true;
}

// As with the things of the game's world, a client only asks: whether the square is there and near enough is decided
// here; what is done with it, by the script that made the field.
void Server::UseField(Session& s, uint32_t id, int square, uint32_t now) {
    const Player& p = s.player;
    const auto refuse = [&](const char* why) { RefuseUse(s, why, now); };
    if (!s.uses.Take(now)) return refuse("too often");
    if (!p.spawned || p.dead || !p.hasPos) return refuse("not in the world, or dead");
    if (p.correcting) return refuse("the movement is being corrected");
    if (p.dimension != 0) return refuse("another dimension");
    std::string owner;
    const Field* field = fields_.Find(id, &owner);
    if (!field || square < 0 || static_cast<size_t>(square) >= field->squares.size()) return refuse("no such field");
    if (fieldPrompts_.empty() || fieldPrompts_.back().second[field->squares[square].state].empty())
        return refuse("nothing to do there");
    const FieldMiddle middle = SquareMiddle(*field, square);
    const float reach = kFieldReach + core::kUseSlack;
    const float dx = middle.x - p.state.x, dy = middle.y - p.state.y;
    if (dx * dx + dy * dy > reach * reach || std::abs(field->z - p.state.z) > kFieldHeight) return refuse("too far");
    for (auto it = s.fieldUsedAt.begin(); it != s.fieldUsedAt.end();)
        it = now - it->second >= kUseAgainMs ? s.fieldUsedAt.erase(it) : std::next(it);
    if (!s.fieldUsedAt.emplace(std::make_pair(id, square), now).second) return refuse("again too soon");
    if (hooks.fieldUsed) hooks.fieldUsed(p.serial, id, square, owner);
}

void Server::UseResource(Session& s, const std::string& layer, float x, float y, float z, uint32_t now) {
    const Player& p = s.player;
    const auto refuse = [&](const char* why) { RefuseUse(s, why, now); };
    if (!s.uses.Take(now)) return refuse("too often");
    if (!p.spawned || p.dead || !p.hasPos) return refuse("not in the world, or dead");
    if (p.correcting) return refuse("the movement is being corrected");
    if (p.dimension != 0) return refuse("another dimension");
    if (!IsResourceLayer(layer) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
        std::abs(x) > kMaxResourceCoordinate || std::abs(y) > kMaxResourceCoordinate)
        return refuse("not a thing of the world");
    std::string owner;
    const ResourceKind* kind = FindKind(layer, &owner);
    if (!kind) return refuse("not something to be used here");
    const ResourceRef thing{layer, static_cast<int32_t>(std::lround(x)), static_cast<int32_t>(std::lround(y))};
    if (taken_.count(thing)) {  // the client has not heard of it yet, or lost it: it hears of it again
        SendResources(s.peer, ResourceOp::Take, {thing});
        return refuse("already taken");
    }
    const float reach = kind->reach + core::kUseSlack;
    const float dx = x - p.state.x, dy = y - p.state.y;
    // the thing's place is at its foot, the character's at its middle, and ground rises: height is looked at loosely
    if (dx * dx + dy * dy > reach * reach || std::abs(z - p.state.z) > kResourceHeight) return refuse("too far");
    for (auto it = s.resourceUsedAt.begin(); it != s.resourceUsedAt.end();)
        it = now - it->second >= kUseAgainMs ? s.resourceUsedAt.erase(it) : std::next(it);
    if (!s.resourceUsedAt.emplace(thing, now).second) return refuse("again too soon");
    if (hooks.resource) hooks.resource(p.serial, layer, x, y, z, owner);
}

// A client only asks. Whether the use is possible is decided here, by what the server knows; what it does, by a script.
void Server::Interact(Session& s, uint32_t object, uint32_t now) {
    const Player& p = s.player;
    const auto refuse = [&](const char* why) { RefuseUse(s, why, now); };
    if (!s.uses.Take(now)) return refuse("too often");
    if (!p.spawned || p.dead || !p.hasPos) return refuse("not in the world, or dead");
    if (p.correcting) return refuse("the movement is being corrected");
    const core::WorldObject* found = world_.Find(object);
    if (!found || !s.shownObjects.count(object)) return refuse("no such place for this player");
    if (found->dimension != p.dimension) return refuse("another dimension");
    if (found->useRange <= 0 || found->prompt.empty()) return refuse("it cannot be used");
    const float reach = found->useRange + core::kUseSlack;
    if (core::Distance2(*found, p.state.x, p.state.y, p.state.z) > reach * reach) return refuse("too far");
    const auto last = s.usedAt.find(object);
    if (last != s.usedAt.end() && now - last->second < kUseAgainMs) return refuse("again too soon");
    s.usedAt[object] = now;
    if (hooks.interact) hooks.interact(p.serial, object, found->owner);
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

// ---------------------------------------------------------------- the movement check

bool Server::SetMoveLimits(PlayerId id, const std::string& owner, const core::MoveLimits& limits) {
    Session* s = Find(id);
    if (!s) return false;
    for (const float value : {limits.speed, limits.rise, limits.fall})
        if (!std::isfinite(value) || value < 0 || value > 1.0e6f) return false;
    s->player.limits = limits;
    s->limitsOwner = owner;
    return true;
}

core::MoveMode Server::MoveModeOf(PlayerId id) const {
    const Player* p = Get(id);
    return p ? std::min(p->limits.mode, config_.movement) : core::MoveMode::Off;
}

void Server::Move(Session& s, uint32_t sentAt, MoveState state, uint32_t now) {
    Player& p = s.player;
    if (p.dead) return;  // wherever a dead character claims to go
    if (state.flags & kMoveNotInWorld) {  // no character now; where it was last is still where it counts from
        p.state = state;
        p.stateTime = s.clock.Take(sentAt, now);
        p.hasPos = false;
        return;
    }
    const PlayerId id = p.serial;
    const core::MoveMode mode = MoveModeOf(id);
    const core::MoveLimits limits = p.limits;
    if (mode == core::MoveMode::Off) {
        s.check.Accept(state, now, limits);
    } else if (const auto violation = s.check.Check(state, now, limits)) {
        if (mode == core::MoveMode::Log) {
            Violation(id, *violation, false, now);
            if (Session* still = Find(id)) still->check.Accept(state, now, limits);
            else return;
        } else {
            // not accepted. While a correction is on its way, what was sent before it arrived does not count either
            if (p.correcting && now - s.correctedAt < kRecorrectMs) return;
            const uint32_t epoch = p.epoch;
            const bool corrects = Violation(id, *violation, true, now);
            Session* still = Find(id);
            if (!still || still->player.epoch != epoch) return;  // a script moved the player somewhere itself
            if (corrects) {
                Correct(*still, now);
                return;
            }
            still->check.Accept(state, now, limits);  // let stand
        }
    }
    Session* still = Find(id);  // a script may have run
    if (!still) return;
    Player& player = still->player;
    player.correcting = false;
    // what others draw between two states: no faster than the limits, whatever the client says
    const float flat = std::sqrt(state.vx * state.vx + state.vy * state.vy);
    if (mode == core::MoveMode::Enforce && flat > limits.speed && flat > 0) {
        state.vx *= limits.speed / flat;
        state.vy *= limits.speed / flat;
    }
    if (mode == core::MoveMode::Enforce) state.vz = std::clamp(state.vz, -limits.fall, limits.rise);
    player.state = state;
    player.stateTime = still->clock.Take(sentAt, now);
    player.hasPos = true;
    auto& trail = still->trail;
    trail.push_back({now, player.epoch, state.x, state.y, state.z});
    while (!trail.empty() && now - trail.front().at > kTrailMs) trail.pop_front();
}

void Server::Correct(Session& s, uint32_t now) {
    Player& p = s.player;
    const MoveState to = s.check.At();
    p.epoch++;  // what was sent from before the correction does not count any more
    p.correcting = true;
    p.corrections++;
    s.correctedAt = now;
    Writer w(Msg::Correct);
    w.U32(p.epoch);
    for (const float v : {to.x, to.y, to.z, to.yaw}) w.F32(v);
    net::Send(s.peer, net::kChanEvents, w.Data());
}

bool Server::Violation(PlayerId id, const core::MoveViolation& violation, bool corrects, uint32_t now) {
    Session* s = Find(id);
    if (!s) return false;
    // in the log at most once a second; when only logging, the gamemode hears about the same ones. A movement to be
    // corrected is asked about every time (corrections are at least half a second apart): the answer decides it
    const bool aloud = !s->reported || now - s->reportedAt >= kReportMs;
    if (!aloud) s->unreported++;
    const uint32_t more = aloud ? s->unreported : 0;
    if (aloud) {
        s->unreported = 0;
        s->reported = true;
        s->reportedAt = now;
    }
    if (!aloud && !corrects) return false;
    const std::string name = s->player.name;
    bool stands = false;
    if (hooks.movementViolation)
        stands = !hooks.movementViolation(id, violation.kind, violation.moved, violation.allowed, corrects);
    if (aloud) {
        char text[160];
        std::snprintf(text, sizeof(text), "[move] %s: %s %.0f, allowed %.0f (%s)", name.c_str(), violation.kind, violation.moved,
                      violation.allowed, !corrects ? "logged" : stands ? "let stand" : "corrected");
        LogLine(std::string(text) + (more ? " (and " + std::to_string(more) + " more since the last one)" : ""));
    }
    return corrects && !stands;
}

// ---------------------------------------------------------------- accounts

void Server::AuthEnded(PlayerId id, const std::string& action, const std::string& code, const std::string& account,
                       const std::string& reason) {
    const Player* p = Get(id);
    if (!p) return;
    // The name is written down only when it is known to be an account's: what somebody typed there may be their password.
    const bool known = code == "ok" || code == "banned" || code == "already-logged-in" || code == "name-taken";
    LogLine("[auth] " + p->name + ": " + action + " " + code + (known && !account.empty() ? " (account " + account + ")" : ""));
    if (hooks.authResult) hooks.authResult(id, action, code, account, reason);
}

void Server::Authenticate(PlayerId id, const std::string& action, const std::string& name, std::string password) {
    struct Wiped {
        std::string& secret;
        ~Wiped() { core::Wipe(secret); }
    } wiped{password};
    Session* s = Find(id);
    if (!s) return;
    const bool registering = action == "register";
    // what was typed may be anything, a password in the wrong field too: only a proper name is repeated anywhere
    const std::string account = core::IsAccountName(name) ? name : std::string();
    auto end = [&](const char* code, const std::string& reason = {}) { AuthEnded(id, action, code, account, reason); };
    if (!accounts_) return end("unavailable");
    if (s->player.account) return end("already-signed-in");
    if (s->authPending || accounts_->Pending() >= kMaxPendingAuth) return end("busy");
    const uint32_t now = enet_time_get();
    const std::string address = s->player.address;
    if (!attempts_->Address(address).Take(now)) return end("too-many-attempts");
    if (account.empty()) return end(registering ? "bad-name" : "wrong-credentials");
    if (password.size() > core::kMaxPassword || (registering && password.size() < static_cast<size_t>(config_.passwordMin)))
        return end(registering ? "bad-password" : "wrong-credentials");
    const std::string key = core::Key(account);
    // A login is told of a ban only after the password: otherwise anybody could ask whose account is banned and why.
    if (registering) {
        if (const core::Ban* ban = accounts_->AccountBan(key, std::time(nullptr))) {
            const std::string why = ban->reason;
            return end("banned", why);
        }
    } else if (!attempts_->AccountFrom(key, address).Has(now) || !attempts_->Account(key).Has(now)) {
        return end("too-many-attempts");
    }
    std::string reason;
    if (hooks.authRequest && !hooks.authRequest(id, action, account, &reason)) return end("refused", reason);
    s = Find(id);  // a script may have removed the player
    if (!s) return;
    s->authPending = true;
    auto done = [this, id, action, account, key, address, registering](const core::AuthResult& result) {
        Session* session = Find(id);
        if (!session) return;  // gone meanwhile
        session->authPending = false;
        if (result.code != core::AuthCode::Ok) {
            if (result.code == core::AuthCode::WrongCredentials) {
                attempts_->AccountFrom(key, address).Take(enet_time_get());
                attempts_->Account(key).Take(enet_time_get());
            }
            const char* code = result.code == core::AuthCode::WrongCredentials ? "wrong-credentials"
                               : result.code == core::AuthCode::NameTaken      ? "name-taken"
                                                                               : "failed";
            AuthEnded(id, action, code, account);
            return;
        }
        if (const core::Ban* ban = accounts_->AccountBan(key, std::time(nullptr))) {  // banned while it was checked
            const std::string why = ban->reason;
            AuthEnded(id, action, "banned", account, why);
            return;
        }
        for (const auto& kv : sessions_)
            if (kv.second->player.account == result.account.id) {
                AuthEnded(id, action, "already-logged-in", result.account.name);
                return;
            }
        session->player.account = result.account.id;
        session->player.accountName = result.account.name;
        session->player.groups = result.account.groups;
        AuthEnded(id, action, "ok", result.account.name);
    };
    if (registering) accounts_->Register(account, std::move(password), std::move(done));
    else accounts_->Login(account, std::move(password), std::move(done));
}

PlayerId Server::PlayerOfAccount(const std::string& name) const {
    const std::string key = core::Key(name);
    for (const auto& kv : sessions_)
        if (kv.second->player.account && core::Key(kv.second->player.accountName) == key) return kv.first;
    return 0;
}

bool Server::Logout(PlayerId id) {
    Session* s = Find(id);
    if (!s || !s->player.account) return false;
    const std::string account = s->player.accountName;
    s->player.account = 0;
    s->player.accountName.clear();
    s->player.groups.clear();
    LogLine("[auth] " + s->player.name + ": logout (account " + account + ")");
    if (hooks.logout) hooks.logout(id, account);
    return true;
}

bool Server::Allowed(PlayerId id, const std::string& permission) const {
    const Player* p = Get(id);
    return p && p->account && accounts_ && accounts_->Allows(p->groups, permission);
}

bool Server::Ban(const std::string& account, const std::string& address, int64_t minutes, const std::string& reason,
                 const std::string& author) {
    if (!accounts_ || (account.empty() && address.empty()) || minutes < 0 || minutes > 100LL * 366 * 24 * 60) return false;
    core::Ban ban;
    ban.account = core::Key(account);
    ban.address = address;
    ban.reason = CleanText(reason).substr(0, 200);
    ban.author = CleanText(author).substr(0, 64);
    ban.created = static_cast<int64_t>(std::time(nullptr));
    ban.until = minutes ? ban.created + minutes * 60 : 0;
    accounts_->AddBan(ban);
    LogLine("[ban] " + (account.empty() ? std::string() : "account " + account + " ") +
            (address.empty() ? std::string() : "address " + address + " ") +
            (minutes ? "for " + std::to_string(minutes) + " min" : std::string("for ever")) + " by " + ban.author + ": " + ban.reason);
    for (const auto& kv : sessions_) {
        const Player& p = kv.second->player;
        if ((!ban.account.empty() && p.account && core::Key(p.accountName) == ban.account) || (!address.empty() && p.address == address))
            Kick(kv.first, "banned: " + ban.reason);
    }
    return true;
}

size_t Server::Unban(const std::string& accountOrAddress) {
    return accounts_ ? accounts_->RemoveBans(accountOrAddress) : 0;
}

void Server::ChangeGroup(const std::string& account, const std::string& group, bool add, core::Accounts::GroupDone done) {
    if (!accounts_ || !core::IsGroupName(group)) {
        if (done) done(false, account, {}, accounts_ ? "bad group name" : "this server has no accounts");
        return;
    }
    accounts_->ChangeGroup(account, group, add,
                           [this, done](bool ok, const std::string& name, const std::vector<std::string>& groups, const std::string& why) {
                               if (ok)
                                   if (Session* s = Find(PlayerOfAccount(name))) s->player.groups = groups;
                               if (done) done(ok, name, groups, why);
                           });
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
        if (!assets::IsPath(path) || !assets::IsAllowedType(path)) return fail("not allowed as a client file: '" + name + "' (lower case; rml, rcss, png, jpg, webp, tga, ttf, otf, glb)");
        if (bytes.empty() || bytes.size() > assets::kMaxFile) return fail("client file '" + name + "' is empty or larger than 16 MB");
        total += bytes.size();
        next[path] = std::make_shared<const std::string>(std::move(bytes));
    }
    for (const auto& [other, list] : owners_) {
        if (other == owner) continue;
        for (const auto& kv : list) total += kv.second->size();
        count += list.size();
    }
    if (total > assets::kMaxTotal || count + next.size() > assets::kMaxFiles) return fail("the client files of all resources are too large (more than 1 GB or 4096 files)");
    if (next.empty()) owners_.erase(owner);
    else owners_[owner] = std::move(next);
    RebuildAssets();
    return true;
}

void Server::RemoveOwner(const std::string& owner) {
    if (owner == mapTerrain_.owner || owner == mapTerrain_.files) ClearMapTerrain();
    for (const PlayerId id : Npcs())
        if (npcs_.at(id).owner == owner) RemoveNpc(id);
    SetResourceKinds(owner, {});
    std::vector<ResourceRef> back;
    for (auto it = taken_.begin(); it != taken_.end();) {
        if (it->second == owner) {
            back.push_back(it->first);
            it = taken_.erase(it);
        } else {
            ++it;
        }
    }
    if (!back.empty()) ShareResource(ResourceOp::Restore, back);
    for (const uint32_t id : fields_.RemoveOwner(owner)) {
        Field gone;
        gone.id = id;
        ShareField(BuildingOp::Remove, gone);
    }
    SetFieldPrompts(owner, {});
    for (const uint32_t id : buildings_.RemoveOwner(owner)) {
        Building gone;
        gone.id = id;
        ShareBuilding(BuildingOp::Remove, gone);
    }
    for (auto& kv : sessions_) {  // its placings end without a word to it: it is going
        Session& session = *kv.second;
        if (session.placingOwner != owner) continue;
        session.placing.clear();
        session.placingOwner.clear();
        net::Send(session.peer, net::kChanEvents, PlacingPacket({}));
    }
    world_.RemoveOwner(owner);
    clock_.RemoveOwner(owner);
    const std::string prefix = owner + ":";
    for (auto& kv : sessions_) {
        Session& session = *kv.second;
        session.freezers.erase(owner);
        if (session.player.weaponOwner == owner) {
            session.player.weapon = {};
            session.player.weaponOwner.clear();
            EndFight(session);
        }
        for (auto it = session.features.begin(); it != session.features.end();) {
            if (it->second.erase(owner) && it->second.empty()) {
                it = session.features.erase(it);
                session.policyDirty = true;
            } else {
                ++it;
            }
        }
        if (session.limitsOwner == owner) {
            session.limitsOwner.clear();
            session.player.limits = core::MoveLimits{};
        }
        if (session.creatorOwner == owner) {
            session.creatorOwner.clear();
            Writer w(Msg::Creator);
            w.U8(0);
            net::Send(session.peer, net::kChanEvents, w.Data());
        }
        for (auto it = session.keys.begin(); it != session.keys.end();) {
            if (it->second.erase(owner) && it->second.empty()) {
                session.keysDown.erase(it->first);
                it = session.keys.erase(it);
                session.keysDirty = true;
            } else {
                ++it;
            }
        }
        auto& shown = kv.second->shown;
        for (auto it = shown.begin(); it != shown.end();) {
            if (it->first.compare(0, prefix.size(), prefix) == 0) {
                Writer w(Msg::UiHide);
                w.Str(it->first);
                net::Send(kv.second->peer, net::kChanEvents, w.Data());
                kv.second->authDocuments.erase(it->first);
                it = shown.erase(it);
            } else {
                ++it;
            }
        }
    }
    // its models come off whoever wore them: their files go with it
    const std::string files = owner + "/";
    const auto undress = [&](PlayerId id, const PlayerLook& look) {
        PlayerLook next = look;
        std::erase_if(next.worn, [&](const std::string& path) { return path.compare(0, files.size(), files) == 0; });
        if (next.worn.size() != look.worn.size()) SetLook(id, next);
    };
    for (auto& kv : sessions_) undress(kv.second->player.serial, kv.second->player.look);
    for (auto& kv : npcs_) undress(kv.second.player.serial, kv.second.player.look);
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

bool Server::ShowUi(PlayerId id, const std::string& doc, const std::string& assetPath, bool modal, const std::string& dataJson,
                    bool auth) {
    Session* s = Find(id);
    if (!s || doc.empty() || doc.size() > kMaxDocId || dataJson.size() > kMaxUiData || !HasAsset(assetPath)) return false;
    FlushManifest();  // the client must know the file before it is told to show it
    s->shown[doc] = assetPath;
    if (auth) s->authDocuments.insert(doc);
    else s->authDocuments.erase(doc);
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
    s->authDocuments.erase(doc);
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
