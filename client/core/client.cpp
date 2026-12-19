#include "client.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>

namespace mdmp {

namespace fs = std::filesystem;

namespace {
constexpr uint32_t kConnectTimeoutMs = 12000;  // the encrypted handshake and the join, on a network that loses datagrams

// known_servers.txt: "host:port fingerprint" lines.
std::string RememberedKey(const fs::path& file, const std::string& server) {
    std::ifstream in(file);
    std::string name, key;
    while (in >> name >> key)
        if (name == server) return key;
    return {};
}
void RememberKey(const fs::path& file, const std::string& server, const std::string& key) {
    if (!RememberedKey(file, server).empty()) return;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream(file, std::ios::app) << server << ' ' << key << '\n';
}

bool Resolve(const std::string& host, uint16_t port, ENetAddress* address) {
    *address = ENetAddress{};
    address->port = port;
    return net::SetHost(address, host.c_str());
}
}  // namespace

std::string KnownServerKey(const fs::path& trustFile, const std::string& host, uint16_t port) {
    std::string server = host + ":" + std::to_string(port);
    for (char& ch : server)
        if (ch >= 'A' && ch <= 'Z') ch += 32;
    return RememberedKey(trustFile, server);
}

bool QueryServer(const std::string& host, uint16_t port, uint32_t timeoutMs, ServerInfo* info) {
    if (enet_initialize() != 0) return false;
    bool answered = false;
    ENetHost* client = enet_host_create(nullptr, 1, net::kChannelCount, 0, 0);
    ENetAddress address{};
    auto shown = std::make_shared<std::string>();
    std::string error;
    // any key will do for asking who is there: nothing is sent that matters, and nothing is remembered
    const bool secured = client && secure::AttachClient(client, [shown](const std::string& key) {
        *shown = key;
        return true;
    }, &error);
    if (secured && Resolve(host, port, &address)) {
        if (ENetPeer* peer = enet_host_connect(client, &address, net::kChannelCount, 0)) {
            const uint32_t start = enet_time_get();
            auto asked = std::chrono::steady_clock::now();
            bool open = true;
            while (open && !answered && enet_time_get() - start < timeoutMs) {
                ENetEvent event{};
                if (enet_host_service(client, &event, 20) <= 0) continue;
                if (event.type == ENET_EVENT_TYPE_CONNECT) {
                    Writer w(Msg::Query);
                    w.U32(kMagic);
                    net::Send(peer, net::kChanEvents, w.Data());
                    enet_host_flush(client);  // it leaves now: the time to its answer is measured from here
                    asked = std::chrono::steady_clock::now();
                } else if (event.type == ENET_EVENT_TYPE_RECEIVE) {
                    Reader r(event.packet->data, event.packet->dataLength);
                    if (static_cast<Msg>(r.U8()) == Msg::Info) {
                        info->protocol = r.U16();
                        info->players = r.U16();
                        info->maxPlayers = r.U16();
                        info->name = CleanText(r.Str(200));
                        info->fingerprint = *shown;
                        info->ping = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                          std::chrono::steady_clock::now() - asked)
                                                          .count());
                        answered = r.Done();
                    }
                    enet_packet_destroy(event.packet);
                } else if (event.type == ENET_EVENT_TYPE_DISCONNECT || event.type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT) {
                    open = false;
                }
            }
            if (open) enet_peer_reset(peer);
        }
    }
    if (client) enet_host_destroy(client);
    enet_deinitialize();
    return answered;
}

Client::Client(fs::path cacheDirectory, fs::path trustFile)
    : cache_(std::move(cacheDirectory)),
      trustFile_(trustFile.empty() ? cache_.parent_path() / "known_servers.txt" : std::move(trustFile)) {}
Client::~Client() { Disconnect(); }

bool Client::Connect(const std::string& host, uint16_t port, const std::string& name, std::string* error) {
    Disconnect();
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    if (!IsPlayerName(name)) return fail("bad player name");
    std::error_code ec;
    fs::create_directories(cache_, ec);
    if (ec) return fail("cannot create the cache folder");
    if (enet_initialize() != 0) return fail("ENet could not start");
    ENetAddress local{};
    if (!local_.empty() && !net::SetIp(&local, local_.c_str())) {
        enet_deinitialize();
        return fail("bad local address");
    }
    host_ = enet_host_create(local_.empty() ? nullptr : &local, 1, net::kChannelCount, 0, 0);
    auto abandon = [&] {
        if (host_) enet_host_destroy(host_);
        host_ = nullptr;
        peer_ = nullptr;
        enet_deinitialize();
    };
    server_ = host + ":" + std::to_string(port);
    for (char& ch : server_)
        if (ch >= 'A' && ch <= 'Z') ch += 32;
    known_ = RememberedKey(trustFile_, server_);
    shownKey_ = std::make_shared<std::string>();
    const std::string required = !expected_.empty() ? expected_ : known_;
    std::string why;
    if (host_ && !secure::AttachClient(host_, [required, shown = shownKey_](const std::string& key) {
            *shown = key;
            return required.empty() || key == required;
        }, &why)) {
        abandon();
        if (error) *error = "encryption cannot start: " + why;
        return false;
    }
    ENetAddress address{};
    if (!host_ || !Resolve(host, port, &address) || !(peer_ = enet_host_connect(host_, &address, net::kChannelCount, 0))) {
        abandon();
        return fail("cannot connect (bad address?)");
    }
    host_->maximumPacketSize = kMaxServerPacket;
    name_ = name;
    joined_ = false;
    connectStarted_ = enet_time_get();
    moveSeq_ = 0;
    epoch_ = 0;
    events_.clear();
    held_.clear();
    manifest_.clear();
    wanted_.clear();
    partial_.clear();
    retries_.clear();
    revision_ = 0;
    assetsComplete_ = false;
    downloaded_ = 0;
    return true;
}

void Client::Close() {
    if (!host_) return;
    enet_host_destroy(host_);
    host_ = nullptr;
    peer_ = nullptr;
    joined_ = false;
    enet_deinitialize();
}

void Client::Traffic(uint32_t* received, uint32_t* sent) const {
    *received = host_ ? host_->totalReceivedData : 0;
    *sent = host_ ? host_->totalSentData : 0;
}

void Client::Disconnect() {
    if (!host_) return;
    enet_peer_disconnect_now(peer_, 0);
    enet_host_flush(host_);
    Close();
}

void Client::Fail(const std::string& why) {
    ClientEvent e{ClientEvent::Type::Error};
    e.text = why;
    Push(std::move(e));
}

bool Client::NextEvent(ClientEvent* event) {
    if (events_.empty()) return false;
    *event = std::move(events_.front());
    events_.pop_front();
    return true;
}

void Client::Poll(uint32_t timeoutMs) {
    if (!host_) return;
    ENetEvent event{};
    int result = enet_host_service(host_, &event, timeoutMs);
    for (int handled = 0; result > 0 && host_ && handled < 2000; handled++) {
        if (event.type == ENET_EVENT_TYPE_CONNECT) {
            enet_peer_timeout(peer_, 0, 5000, 15000);
            Writer w(Msg::Hello);
            w.U32(kMagic);
            w.U16(kProtocolVersion);
            w.Str(name_);
            w.Str(kClientVersion);
            w.Str(gameHash_);
            net::Send(peer_, net::kChanEvents, w.Data());
        } else if (event.type == ENET_EVENT_TYPE_RECEIVE) {
            Handle(event.packet->data, event.packet->dataLength);
            enet_packet_destroy(event.packet);
        } else if (event.type == ENET_EVENT_TYPE_DISCONNECT || event.type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT) {
            Push(ClientEvent{ClientEvent::Type::Disconnected});
            Close();
            return;
        }
        result = host_ ? enet_host_service(host_, &event, 0) : 0;
    }
    if (host_) {
        std::string why = secure::Failure(host_);
        if (!why.empty()) {
            if (secure::Refused(host_))
                why = "this is not the server this client knows as " + server_ + ": its key is " + *shownKey_ + ", expected " +
                      (!expected_.empty() ? expected_ : known_) + ". If its owner set the server up again, delete its line in " +
                      trustFile_.string();
            ClientEvent e{ClientEvent::Type::Disconnected};
            e.text = why;
            Push(std::move(e));
            Close();  // nothing was sent to it that it could read
            return;
        }
    }
    if (host_ && !joined_ && enet_time_get() - connectStarted_ > kConnectTimeoutMs) {
        ClientEvent e{ClientEvent::Type::Disconnected};
        e.text = "the server does not answer";
        Push(std::move(e));
        Disconnect();
        return;
    }
    if (host_) enet_host_flush(host_);
}

void Client::Held(ClientEvent event) {
    if (assetsComplete_) Push(std::move(event));
    else held_.push_back(std::move(event));
}

void Client::Handle(const uint8_t* data, size_t size) {
    Reader r(data, size);
    const auto type = static_cast<Msg>(r.U8());
    switch (type) {
    case Msg::Welcome: {
        ClientEvent e{ClientEvent::Type::Welcome};
        e.id = r.U16();
        r.U16();
        e.text = CleanText(r.Str(200));
        if (!r.Done()) return;
        joined_ = true;
        RememberKey(trustFile_, server_, *shownKey_);  // the first time; from now on it has to be this one
        Push(std::move(e));
        break;
    }
    case Msg::Reject: {
        ClientEvent e{ClientEvent::Type::Rejected};
        r.U8();
        e.text = CleanText(r.Str(400));
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::Policy: {
        ClientEvent e{ClientEvent::Type::Policy};
        e.number = r.U32();
        const uint16_t count = r.U16();
        if (!r.Ok() || count > kMaxFeatures) return;
        for (uint16_t i = 0; i < count && r.Ok(); i++) e.features.push_back(CleanText(r.Str(kMaxFeatureName)));
        if (r.Done()) Push(std::move(e));  // at once: the rules come before the files they may be about
        break;
    }
    case Msg::EnterWorld: {
        ClientEvent e{ClientEvent::Type::EnterWorld};
        e.number = r.U32();
        e.place.map = r.Str(kMaxMapName);
        e.place.hasPlace = r.U8() != 0;
        e.place.x = r.F32();
        e.place.y = r.F32();
        e.place.z = r.F32();
        e.place.yaw = r.F32();
        // only a map of the list: its number in the game is the client's own business
        if (!r.Done() || !FindMap(e.place.map) || !IsFinitePlace(e.place)) {
            Fail("the server asked for an unknown map or place");
            return;
        }
        Held(std::move(e));
        break;
    }
    case Msg::Life: {
        ClientEvent e{ClientEvent::Type::Life};
        e.alive = r.U8() != 0;
        if (r.Done()) Push(std::move(e));  // at once: it is about the world the player is in
        break;
    }
    case Msg::Frozen: {
        ClientEvent e{ClientEvent::Type::Frozen};
        const uint8_t frozen = r.U8(), swing = r.U8();
        if (r.Done() && frozen <= 1 && swing <= frozen) {
            e.frozen = frozen != 0;
            e.swing = swing != 0;
            Push(std::move(e));
        }
        break;
    }
    case Msg::Hand: {
        ClientEvent e{ClientEvent::Type::Hand};
        e.text = r.Str(kMaxGameName);
        if (r.Done() && (e.text.empty() || IsGameName(e.text))) Push(std::move(e));
        break;
    }
    case Msg::Carry: {
        ClientEvent e{ClientEvent::Type::Carry};
        e.text = r.Str(kMaxGameName);
        e.number = r.U8();
        if (r.Done() && e.number <= kMaxCarried && e.text.empty() == (e.number == 0) && (e.text.empty() || IsGameName(e.text)))
            Push(std::move(e));
        break;
    }
    case Msg::Armed: {
        ClientEvent e{ClientEvent::Type::Armed};
        const uint8_t on = r.U8();
        e.number = r.U16();
        e.windupMs = r.U16();
        if (r.Done() && on <= 3 && e.windupMs <= kMaxWindupMs &&
            (on ? e.number >= kMinSwingMs && e.number <= kMaxSwingMs : e.number == 0 && e.windupMs == 0)) {
            e.armed = on != 0;
            e.ranged = on >= 2;
            e.empty = on == 3;
            Push(std::move(e));
        }
        break;
    }
    case Msg::Arrow: {
        ClientEvent e{ClientEvent::Type::Arrow};
        e.number = r.U32();
        e.id = r.U16();
        for (float& v : e.arrow) v = r.F32();
        bool finite = true;
        for (const float v : e.arrow) finite = finite && std::isfinite(v);
        if (r.Done() && finite) Push(std::move(e));
        break;
    }
    case Msg::ArrowEnd: {
        ClientEvent e{ClientEvent::Type::ArrowEnd};
        e.number = r.U32();
        e.arrowHow = r.U8();
        for (int i = 0; i < 3; i++) e.arrow[i] = r.F32();
        if (r.Done() && e.arrowHow <= kArrowHit && std::isfinite(e.arrow[0]) && std::isfinite(e.arrow[1]) && std::isfinite(e.arrow[2]))
            Push(std::move(e));
        break;
    }
    case Msg::Terrain: {
        ClientEvent e{ClientEvent::Type::Terrain};
        const uint8_t flags = r.U8();
        const uint16_t count = r.U16();
        if (flags & ~kTerrainHideGame || count > kMaxTerrainPieces) break;
        e.hideGame = (flags & kTerrainHideGame) != 0;
        bool good = true;
        for (uint16_t i = 0; i < count && good; i++) {
            std::string path = r.Str(assets::kMaxPath);
            const uint8_t piece = r.U8();
            good = IsWornPath(path) && !(piece & ~kPieceSolid);
            e.pieces.emplace_back(std::move(path), (piece & kPieceSolid) != 0);
        }
        if (good && r.Done()) Push(std::move(e));
        break;
    }
    case Msg::TerrainEdit: {
        ClientEvent e{ClientEvent::Type::TerrainEdits};
        const uint8_t reset = r.U8();
        const uint16_t count = r.U16();
        if (reset > 1 || count > kTerrainEditsPerPacket) break;
        e.alive = reset != 0;
        bool good = true;
        for (uint16_t i = 0; i < count && good; i++) {
            TerrainEdit edit;
            edit.op = r.U8();
            edit.x = r.F32(), edit.y = r.F32(), edit.radius = r.F32(), edit.amount = r.F32();
            good = Valid(edit);
            e.strokes.push_back(edit);
        }
        if (good && r.Done()) Push(std::move(e));
        break;
    }
    case Msg::Ride: {
        ClientEvent e{ClientEvent::Type::Ride};
        const uint8_t on = r.U8();
        if (r.Done() && on <= 1) {
            e.mounted = on != 0;
            Push(std::move(e));
        }
        break;
    }
    case Msg::PlayerSwing: {
        ClientEvent e{ClientEvent::Type::PlayerSwing};
        e.id = r.U16();
        e.phase = r.U8();
        const uint8_t blow = r.U8();
        if (r.Done() && e.phase <= kSwingStop && blow < kBlows) {
            e.blow = static_cast<Blow>(blow);
            Push(std::move(e));
        }
        break;
    }
    case Msg::PlayerGuard: {
        ClientEvent e{ClientEvent::Type::PlayerGuard};
        e.id = r.U16();
        const uint8_t on = r.U8(), side = r.U8();
        if (r.Done() && on <= 1 && side < kBlows) {
            e.alive = on != 0;
            e.blow = static_cast<Blow>(side);
            Push(std::move(e));
        }
        break;
    }
    case Msg::Hurt: {
        ClientEvent e{ClientEvent::Type::Hurt};
        const uint8_t blocked = r.U8();
        e.seconds = r.F32();
        if (r.Done() && blocked <= 1 && std::isfinite(e.seconds) && e.seconds >= 0) {
            e.blocked = blocked != 0;
            Push(std::move(e));
        }
        break;
    }
    case Msg::Wear: {
        ClientEvent e{ClientEvent::Type::Wear};
        e.look.worn = r.Worn();
        r.Outfit(&e.look.outfitted, &e.look.outfit);
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::ObjectAdd: {
        ClientEvent e{ClientEvent::Type::ObjectAdd};
        WorldPlace& place = e.object;
        place.id = r.U32();
        place.x = r.F32();
        place.y = r.F32();
        place.z = r.F32();
        place.useRange = r.F32();
        const uint8_t fallback = r.U8();
        if (fallback > 1) break;
        place.fallback = fallback != 0;
        place.label = CleanText(r.Str(kMaxMarkLabel));
        place.prompt = CleanText(r.Str(kMaxMarkPrompt));
        SpawnPlace where{{}, true, place.x, place.y, place.z, 0};
        if (r.Done() && IsFinitePlace(where) && place.useRange >= 0 && place.useRange <= kMaxUseRange) Push(std::move(e));
        break;
    }
    case Msg::ObjectRemove: {
        ClientEvent e{ClientEvent::Type::ObjectRemove};
        e.object.id = r.U32();
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::Clock: {
        ClientEvent e{ClientEvent::Type::Clock};
        e.clockOn = r.U8() != 0;
        e.seconds = r.F32();
        e.rate = r.F32();
        e.calendar.season = r.U8();
        e.calendar.weather = r.U8();
        e.calendar.day = r.U16();
        e.calendar.year = r.U16();
        if (r.Done() && e.seconds >= 0 && e.seconds < 86400 && e.rate >= 0 && e.rate <= 3600 && IsCalendar(e.calendar))
            Push(std::move(e));
        break;
    }
    case Msg::Correct: {
        ClientEvent e{ClientEvent::Type::Correct};
        e.number = r.U32();
        e.place.hasPlace = true;
        e.place.x = r.F32();
        e.place.y = r.F32();
        e.place.z = r.F32();
        e.place.yaw = r.F32();
        if (r.Done() && IsFinitePlace(e.place)) Push(std::move(e));  // at once: it is about the world the player is in
        break;
    }
    case Msg::Keys: {
        ClientEvent e{ClientEvent::Type::Keys};
        const uint16_t count = r.U16();
        if (!r.Ok() || count > kMaxKeys) return;
        for (uint16_t i = 0; i < count && r.Ok(); i++) {
            std::string key = r.Str(kMaxKeyName);
            if (IsKey(key)) e.keys.push_back(std::move(key));  // a name from a newer server is left to the player
        }
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::PlayerJoined: {
        ClientEvent e{ClientEvent::Type::PlayerJoined};
        e.id = r.U16();
        e.text = CleanText(r.Str(kMaxName));
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::PlayerLeft: {
        ClientEvent e{ClientEvent::Type::PlayerLeft};
        e.id = r.U16();
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::Snapshot: {
        ClientEvent e{ClientEvent::Type::Snapshot};
        r.U32();
        const uint8_t count = r.U8();
        if (count > kSnapshotPerPacket) return;
        for (uint8_t i = 0; i < count && r.Ok(); i++) {
            const uint16_t id = r.U16();
            const uint32_t time = r.U32();
            const MoveState state = r.State();
            if (IsFiniteState(state)) e.players.push_back({id, time, state});
        }
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::PlayerLook: {
        ClientEvent e{ClientEvent::Type::Look};
        e.id = r.U16();
        e.look = r.Look();
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::ResourceKinds: {
        ClientEvent e{ClientEvent::Type::ResourceKinds};
        const uint16_t count = r.U16();
        if (count > kMaxResourceKinds) return;
        for (uint16_t i = 0; i < count && r.Ok(); i++) {
            ResourceKind kind;
            kind.layer = r.Str(kMaxResourceLayer);
            kind.prompt = CleanText(r.Str(kMaxResourcePrompt));
            kind.reach = r.U16();
            if (!r.Ok() || !IsResourceLayer(kind.layer) || kind.reach > kMaxResourceReach) return;
            e.kinds.push_back(std::move(kind));
        }
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::Resources: {
        ClientEvent e{ClientEvent::Type::Resources};
        const uint8_t op = r.U8();
        const uint16_t count = r.U16();
        if (op > static_cast<uint8_t>(ResourceOp::Fell) || count > kResourcesPerMessage) return;
        e.resourceOp = static_cast<ResourceOp>(op);
        for (uint16_t i = 0; i < count && r.Ok(); i++) {
            ResourceRef thing;
            thing.layer = r.Str(kMaxResourceLayer);
            thing.x = static_cast<int32_t>(r.U32());
            thing.y = static_cast<int32_t>(r.U32());
            if (!r.Ok() || !IsResourceLayer(thing.layer)) return;
            e.things.push_back(std::move(thing));
        }
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::Buildings: {
        ClientEvent e{ClientEvent::Type::Buildings};
        const uint8_t op = r.U8();
        const uint16_t count = r.U16();
        if (op > static_cast<uint8_t>(BuildingOp::Remove) || count > kBuildingsPerMessage) return;
        e.buildingOp = static_cast<BuildingOp>(op);
        for (uint16_t i = 0; i < count && r.Ok(); i++) {
            Building b;
            b.id = r.U32();
            if (e.buildingOp != BuildingOp::Remove) {
                const uint8_t furniture = r.U8();
                if (furniture > 1) return;
                b.furniture = furniture != 0;
                b.row = r.Str(kMaxGameName);
                b.x = r.F32();
                b.y = r.F32();
                b.z = r.F32();
                b.yaw = r.F32();
                const uint64_t low = r.U32();
                b.built = low | (static_cast<uint64_t>(r.U32()) << 32);
                if (!r.Ok() || !IsBuilding(b)) return;
            }
            e.buildings.push_back(std::move(b));
        }
        if (!r.Done()) return;
        Push(std::move(e));
        break;
    }
    case Msg::Placing: {
        ClientEvent e{ClientEvent::Type::Placing};
        const uint8_t on = r.U8();
        e.placeFlags = r.U8();
        e.placing = r.Str(kMaxGameName);
        if (!r.Done() || on > 1 || (e.placeFlags & ~kPlaceFlags) || (on != 0) != !e.placing.empty() ||
            (on && !IsGameName(e.placing)))
            return;
        Push(std::move(e));
        break;
    }
    case Msg::Fields: {
        ClientEvent e{ClientEvent::Type::Fields};
        const uint8_t op = r.U8();
        const uint8_t count = r.U8();
        if (op > static_cast<uint8_t>(BuildingOp::Remove) || count > kFieldsPerMessage) return;
        e.buildingOp = static_cast<BuildingOp>(op);
        for (uint8_t i = 0; i < count && r.Ok(); i++) {
            Field f;
            f.id = r.U32();
            if (e.buildingOp != BuildingOp::Remove) {
                f.x = r.F32();
                f.y = r.F32();
                f.z = r.F32();
                f.across = r.U8();
                f.along = r.U8();
                if (!r.Ok() || !IsFieldSize(f.across, f.along)) return;
                f.squares.resize(static_cast<size_t>(f.across) * f.along);
                for (FieldSquare& square : f.squares) {
                    square.state = r.U8();
                    square.seed = r.U8();
                    square.stage = r.U8();
                }
                if (!r.Ok() || !IsField(f)) return;
            }
            e.fields.push_back(std::move(f));
        }
        if (!r.Done()) return;
        Push(std::move(e));
        break;
    }
    case Msg::FieldPrompts: {
        ClientEvent e{ClientEvent::Type::FieldPrompts};
        for (std::string& prompt : e.fieldPrompts) prompt = CleanText(r.Str(kMaxFieldPrompt));
        if (r.Done()) Push(std::move(e));
        break;
    }
    case Msg::Creator: {
        ClientEvent e{ClientEvent::Type::Creator};
        const uint8_t on = r.U8();
        e.creatorOn = on != 0;
        if (e.creatorOn) {
            e.camera = r.U8();
            e.creator = r.Creator();
        }
        if (r.Done() && on <= 1 && e.camera < kCreatorCameraCount) Push(std::move(e));
        break;
    }
    case Msg::Manifest: HandleManifest(r); break;
    case Msg::FileData: HandleFileData(r); break;
    case Msg::FileMissing: {
        const std::string hash = r.Str(64);
        if (!r.Done() || !partial_.erase(hash)) return;
        // normally the file changed and a new list is on its way; if the list still names it, ask again a few times
        if (wanted_.count(hash)) {
            if (++retries_[hash] <= 3) RequestFiles({hash});
            else Fail("the server cannot deliver a file it lists");
        }
        break;
    }
    case Msg::UiShow: {
        ClientEvent e{ClientEvent::Type::UiShow};
        e.doc = r.Str(kMaxDocId);
        e.path = r.Str(assets::kMaxPath);
        e.modal = r.U8() != 0;
        e.data = r.Str(kMaxUiData);
        if (!r.Done()) return;
        if (!manifest_.count(e.path)) {
            Fail("UI document is not in the file list: " + CleanText(e.path));
            return;
        }
        Held(std::move(e));
        break;
    }
    case Msg::UiHide: {
        ClientEvent e{ClientEvent::Type::UiHide};
        e.doc = r.Str(kMaxDocId);
        if (r.Done()) Held(std::move(e));
        break;
    }
    case Msg::UiData: {
        ClientEvent e{ClientEvent::Type::UiData};
        e.doc = r.Str(kMaxDocId);
        e.data = r.Str(kMaxUiData);
        if (r.Done()) Held(std::move(e));
        break;
    }
    default: break;
    }
}

bool Client::Cached(const std::string& hash, uint32_t size) const {
    std::ifstream file(cache_ / hash, std::ios::binary | std::ios::ate);
    if (!file || static_cast<long long>(file.tellg()) != static_cast<long long>(size)) return false;
    std::string bytes(size, '\0');
    file.seekg(0);
    return file.read(bytes.data(), size) && assets::HashOf(bytes) == hash;  // a damaged or edited file is fetched again
}

bool Client::Store(const std::string& hash, const std::string& bytes) {
    const fs::path target = cache_ / hash, temporary = cache_ / (hash + "." + std::to_string(reinterpret_cast<uintptr_t>(this)) + ".tmp");
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file || !file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return false;
    }
    std::error_code ec;
    fs::rename(temporary, target, ec);
    if (ec) {
        fs::remove(temporary, ec);
        return Cached(hash, static_cast<uint32_t>(bytes.size()));  // another client on this PC may have written it
    }
    return true;
}

void Client::RequestFiles(const std::vector<std::string>& hashes) {
    // in messages of 500: a map of a thousand files asked for at once would not fit in what the server accepts (kMaxClientPacket)
    constexpr size_t kAtOnce = 500;
    for (size_t from = 0; from < hashes.size(); from += kAtOnce) {
        const size_t count = std::min(kAtOnce, hashes.size() - from);
        Writer w(Msg::FileRequest);
        w.U16(static_cast<uint16_t>(count));
        for (size_t i = from; i < from + count; i++) {
            w.Str(hashes[i]);
            partial_[hashes[i]].clear();
        }
        net::Send(peer_, net::kChanEvents, w.Data());
    }
}

void Client::HandleManifest(Reader& r) {
    const uint32_t revision = r.U32();
    const uint32_t count = r.U32();
    if (!r.Ok() || count > assets::kMaxFiles) return Fail("bad file list from the server");
    assets::Manifest next;
    uint64_t total = 0;
    for (uint32_t i = 0; i < count; i++) {
        const std::string path = r.Str(assets::kMaxPath);
        assets::File file;
        file.hash = r.Str(64);
        file.size = r.U32();
        total += file.size;
        if (!r.Ok() || !assets::IsPath(path) || !assets::IsAllowedType(path) || !assets::IsHash(file.hash) || !file.size ||
            file.size > assets::kMaxFile || total > assets::kMaxTotal)
            return Fail("bad file list from the server");
        next[path] = std::move(file);
    }
    if (!r.Done()) return Fail("bad file list from the server");
    manifest_ = std::move(next);
    revision_ = revision;
    assetsComplete_ = false;
    wanted_.clear();
    retries_.clear();
    std::set<std::string> checked;
    std::vector<std::string> request;
    for (const auto& kv : manifest_) {
        const assets::File& file = kv.second;
        if (!checked.insert(file.hash).second || Cached(file.hash, file.size)) continue;
        wanted_[file.hash] = file.size;
        if (!partial_.count(file.hash)) request.push_back(file.hash);
    }
    RequestFiles(request);
    CheckComplete();
}

void Client::HandleFileData(Reader& r) {
    const std::string hash = r.Str(64);
    const uint32_t offset = r.U32();
    const uint32_t total = r.U32();
    const uint16_t length = r.U16();
    const uint8_t* bytes = r.Bytes(length);
    if (!bytes || !r.Done()) return;
    const auto found = partial_.find(hash);
    if (found == partial_.end()) return;  // not asked for
    std::string& buffer = found->second;
    if (offset == 0) buffer.clear();
    if (!total || total > assets::kMaxFile || offset != buffer.size() || buffer.size() + length > total) {
        partial_.erase(found);
        return Fail("broken file transfer");
    }
    buffer.append(reinterpret_cast<const char*>(bytes), length);
    downloaded_ += length;
    if (buffer.size() < total) return;
    const std::string content = std::move(buffer);
    partial_.erase(found);
    if (assets::HashOf(content) != hash) return Fail("a downloaded file does not match its checksum");
    if (!Store(hash, content)) return Fail("cannot write into the cache folder");
    wanted_.erase(hash);
    CheckComplete();
}

void Client::CheckComplete() {
    if (assetsComplete_ || !wanted_.empty() || !peer_) return;
    assetsComplete_ = true;
    Writer w(Msg::AssetsReady);
    w.U32(revision_);
    net::Send(peer_, net::kChanEvents, w.Data());
    Push(ClientEvent{ClientEvent::Type::AssetsReady});
    while (!held_.empty()) {
        Push(std::move(held_.front()));
        held_.pop_front();
    }
}

std::filesystem::path Client::AssetFile(const std::string& virtualPath) const {
    const auto found = manifest_.find(virtualPath);
    if (found == manifest_.end() || wanted_.count(found->second.hash)) return {};
    return cache_ / found->second.hash;
}

void Client::AckPolicy(uint32_t revision, const std::vector<std::string>& missing) {
    if (!joined_ || missing.size() > kMaxFeatures) return;
    Writer w(Msg::PolicyAck);
    w.U32(revision);
    w.U16(static_cast<uint16_t>(missing.size()));
    for (const auto& feature : missing) w.Str(std::string_view(feature).substr(0, kMaxFeatureName));
    net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::Spawned(uint32_t epoch) {
    if (!joined_) return;
    epoch_ = epoch;
    Writer w(Msg::Spawned);
    w.U32(epoch);
    net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::Corrected(uint32_t epoch) {
    if (joined_ && static_cast<int32_t>(epoch - epoch_) > 0) epoch_ = epoch;  // not older than a later way into the world
}

void Client::Move(const MoveState& state, uint32_t measuredMs) {
    if (!joined_ || !IsFiniteState(state)) return;
    Writer w(Msg::Move);
    w.U32(epoch_);
    w.U32(++moveSeq_);
    w.U32(measuredMs);
    w.State(state);
    net::Send(peer_, net::kChanMovement, w.Data());
}

void Client::UiEvent(const std::string& doc, const std::string& action, const std::vector<std::pair<std::string, std::string>>& values) {
    if (!joined_ || doc.size() > kMaxDocId || action.empty() || action.size() > kMaxAction || values.size() > kMaxUiValues) return;
    Writer w(Msg::UiEvent);
    w.Str(doc);
    w.Str(action);
    w.U16(static_cast<uint16_t>(values.size()));
    for (const auto& [key, value] : values) {
        if (key.size() > kMaxUiKey || value.size() > kMaxUiValue) return;
        w.Str(key);
        w.Str(value);
    }
    if (w.Data().size() <= kMaxClientPacket) net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::Interact(uint32_t object) {
    if (!joined_) return;
    Writer w(Msg::Interact);
    w.U32(object);
    net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::UseResource(const std::string& layer, float x, float y, float z) {
    if (!joined_ || !IsResourceLayer(layer)) return;
    Writer w(Msg::UseResource);
    w.Str(layer);
    for (const float v : {x, y, z}) w.F32(v);
    net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::Placed(bool confirmed, const std::string& row, float x, float y, float z, float yaw, int across,
                    int along) {
    if (!joined_ || !IsGameName(row) || (confirmed && !IsBuildingPlace(x, y, z, yaw))) return;
    if (confirmed && (across || along) && !IsFieldSize(across, along)) return;
    Writer w(Msg::Placed);
    w.U8(confirmed ? 1 : 0);
    w.Str(row);
    for (const float v : {x, y, z, yaw}) w.F32(confirmed ? v : 0.0f);
    w.U8(confirmed ? static_cast<uint8_t>(across) : 0);
    w.U8(confirmed ? static_cast<uint8_t>(along) : 0);
    net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::UseField(uint32_t field, int square) {
    if (!joined_ || square < 0 || square >= kMaxFieldSide * kMaxFieldSide) return;
    Writer w(Msg::UseField);
    w.U32(field);
    w.U16(static_cast<uint16_t>(square));
    net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::Swing(uint8_t phase, Blow blow, int16_t pitch, int16_t yaw, const ArrowFrom& from) {
    if (!joined_ || phase > kSwingStop) return;
    Writer w(Msg::Swing);
    w.U8(phase);
    w.U8(static_cast<uint8_t>(blow));
    w.U16(static_cast<uint16_t>(std::clamp<int16_t>(pitch, -kMaxAimPitch, kMaxAimPitch)));
    w.U16(static_cast<uint16_t>(yaw));
    for (const int16_t v : from) w.U16(static_cast<uint16_t>(v));
    net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::Guard(bool on, Blow side) {
    if (!joined_) return;
    Writer w(Msg::Guard);
    w.U8(on ? 1 : 0);
    w.U8(static_cast<uint8_t>(side));
    net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::GotOff() {
    if (!joined_) return;
    Writer w(Msg::Ride);
    w.U8(0);
    net::Send(peer_, net::kChanEvents, w.Data());
}

void Client::Key(const std::string& name, bool down) {
    if (!joined_ || !IsKey(name)) return;
    Writer w(Msg::Key);
    w.Str(name);
    w.U8(down ? 1 : 0);
    net::Send(peer_, net::kChanEvents, w.Data());
}

}  // namespace mdmp
