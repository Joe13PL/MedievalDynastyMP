// The dedicated server: ENet host, players, movement relay, client asset files and the interface (RmlUi documents) shown to players.
// It does not load the game. Everything runs on the thread that calls Poll().
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../shared/assets.h"
#include "../shared/net.h"
#include "../shared/protocol.h"
#include "../shared/secure_transport.h"

namespace mdmp {

struct ServerConfig {
    std::string name = "MDMP server";
    std::string bind;                  // empty = every address
    std::string map = "valley";        // the map every player is taken to: a name from kMaps (shared/protocol.h)
    uint16_t port = 7777;              // 0 = any free port (tests)
    int maxPlayers = 100;
    int tickRate = 30;                 // snapshots per second
    float viewDistance = 20000.0f;     // game units (cm): how far a player is sent to another
    int viewPlayers = 64;              // the most players one client is sent
    int downloadKBps = 4096;           // asset download speed limit per player
    // Every connection is encrypted (shared/secure_transport.h). The server's key and certificate live in this folder and
    // are made the first time; players know the server by it. Empty = a new one for this run only (tests).
    std::string identity = "identity";
    int perAddress = 16;               // connections from one IP address
};

// A player is named by a serial number that is never used twice, so a stale handle cannot reach another player.
using PlayerId = uint32_t;

using UiValues = std::vector<std::pair<std::string, std::string>>;

struct Player {
    PlayerId serial = 0;
    uint16_t wireId = 0;  // the short id on the wire, reused after a player left
    std::string name;
    bool ready = false;   // has every file of the current manifest
    bool hasPos = false;
    MoveState state;
    uint32_t stateTime = 0;  // when the player measured it, by their own clock
};

struct ServerHooks {
    std::function<void(PlayerId)> join;
    std::function<void(PlayerId)> ready;  // once per player: the first time all files are there
    std::function<void(PlayerId, const std::string& reason)> quit;
    std::function<bool(PlayerId, const std::string& text)> chat;  // false = do not broadcast
    std::function<void(PlayerId, const std::string& doc, const std::string& action, const UiValues&)> uiEvent;
};

class Server {
public:
    using Log = std::function<void(const std::string&)>;
    explicit Server(Log log);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    bool Start(const ServerConfig& config, std::string* error);
    void Stop();
    void Poll(uint32_t timeoutMs);
    uint16_t Port() const { return port_; }
    const std::string& Fingerprint() const { return fingerprint_; }  // of the server's certificate
    const secure::Statistics* Connections() const { return host_ ? secure::StatisticsOf(host_) : nullptr; }
    const ServerConfig& Config() const { return config_; }
    ServerHooks hooks;

    std::vector<PlayerId> Players() const;
    const Player* Get(PlayerId id) const;
    void Chat(PlayerId to, const std::string& text);  // to = 0: everybody
    void Kick(PlayerId id, const std::string& reason);  // takes effect at the end of the current Poll step

    // ---- client asset files, grouped by owner (a resource). Paths are "<owner>/<file>". ----
    bool SetAssets(const std::string& owner, std::vector<std::pair<std::string, std::string>> files, std::string* error);
    void RemoveAssets(const std::string& owner);  // also closes the owner's documents
    bool HasAsset(const std::string& path) const;
    void FlushManifest();  // sends the new file list now (also done by Poll and before ShowUi)

    // ---- interface. A document id is "<owner>:<file>". ----
    bool ShowUi(PlayerId id, const std::string& doc, const std::string& assetPath, bool modal, const std::string& dataJson);
    bool HideUi(PlayerId id, const std::string& doc);
    bool SetUiData(PlayerId id, const std::string& doc, const std::string& dataJson);

private:
    struct Session;
    struct Pending { uint32_t since; };
    void HandleEvent(ENetEvent& event);
    void HandleHello(ENetPeer* peer, Reader& r);
    void HandleMessage(Session& s, Msg type, Reader& r);
    void RemovePlayer(PlayerId id, const std::string& reason);
    void ProcessKicks();
    void SendSnapshots(uint32_t now);
    void SendFiles(uint32_t now);
    void Reject(ENetPeer* peer, RejectReason reason, const std::string& text);
    Session* Find(PlayerId id);
    void Broadcast(const std::vector<uint8_t>& data, PlayerId except = 0);
    void RebuildAssets();
    std::vector<uint8_t> ManifestPacket() const;
    void LogLine(const std::string& s) const { if (log_) log_(s); }

    Log log_;
    ServerConfig config_;
    ENetHost* host_ = nullptr;
    uint16_t port_ = 0;
    std::string fingerprint_;
    std::map<PlayerId, std::unique_ptr<Session>> sessions_;
    std::map<ENetPeer*, Pending> pending_;  // connected, no Hello yet
    std::vector<std::pair<PlayerId, std::string>> kicks_;
    PlayerId nextSerial_ = 1;
    uint32_t lastSnapshot_ = 0;

    // owner -> path -> content
    std::map<std::string, std::map<std::string, std::shared_ptr<const std::string>>> owners_;
    assets::Manifest manifest_;
    std::map<std::string, std::shared_ptr<const std::string>> blobs_;  // hash -> content
    uint32_t revision_ = 1;
    bool manifestDirty_ = false;
};

}  // namespace mdmp
