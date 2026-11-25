// The client side of the protocol, without anything of the game: used by the DLL in the game, the test bot and the tests.
// It downloads the server's interface files into a cache and hands UI commands over only when their files are there.
// Not thread-safe: one thread calls everything.
#pragma once
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../shared/assets.h"
#include "../../shared/net.h"
#include "../../shared/protocol.h"
#include "../../shared/secure_transport.h"

namespace mdmp {

struct RemoteState {
    uint16_t id;
    uint32_t time;  // when that player measured it, by their own clock
    MoveState state;
};

struct ClientEvent {
    enum class Type { Welcome, Rejected, Disconnected, Chat, PlayerJoined, PlayerLeft, Snapshot, AssetsReady, UiShow, UiHide, UiData, Error };
    Type type;
    uint16_t id = 0;        // Welcome (own id), PlayerJoined / PlayerLeft
    std::string text;       // server name, reason, chat line, player name, error
    std::string map;        // Welcome: the map the server runs
    std::string doc;        // Ui*
    std::string path;       // UiShow: virtual asset path
    std::string data;       // UiShow / UiData: JSON from the server
    bool modal = false;     // UiShow
    std::vector<RemoteState> players;  // Snapshot
};

struct ServerInfo {
    uint16_t protocol = 0, players = 0, maxPlayers = 0;
    std::string name;
    std::string fingerprint;  // of the server's certificate
};

// Asks a server who it is without joining (launcher). False = no answer in time.
bool QueryServer(const std::string& host, uint16_t port, uint32_t timeoutMs, ServerInfo* info);

class Client {
public:
    // trustFile: where the keys of known servers are remembered; by default known_servers.txt next to the cache folder.
    explicit Client(std::filesystem::path cacheDirectory, std::filesystem::path trustFile = {});
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    // The server must have this key (64 hex digits), whatever is remembered about it. Set before Connect; empty = no demand.
    void ExpectFingerprint(std::string fingerprint) { expected_ = std::move(fingerprint); }
    const std::filesystem::path& TrustFile() const { return trustFile_; }
    // Connections are encrypted. A server is trusted the first time; later it must show the same key.
    bool Connect(const std::string& host, uint16_t port, const std::string& name, std::string* error);
    void Disconnect();
    void Poll(uint32_t timeoutMs);
    bool NextEvent(ClientEvent* event);
    bool Joined() const { return joined_; }
    bool Closed() const { return host_ == nullptr; }
    bool AssetsComplete() const { return assetsComplete_; }

    void Chat(const std::string& text);
    void Move(const MoveState& state, uint32_t measuredMs);  // measuredMs: when it was true, by any steady millisecond clock
    void UiEvent(const std::string& doc, const std::string& action, const std::vector<std::pair<std::string, std::string>>& values = {});

    const assets::Manifest& Files() const { return manifest_; }
    // Where the content of a virtual path "<resource>/<file>" lies in the cache; empty when unknown or not downloaded yet.
    std::filesystem::path AssetFile(const std::string& virtualPath) const;
    uint64_t DownloadedBytes() const { return downloaded_; }

private:
    void Handle(const uint8_t* data, size_t size);
    void HandleManifest(Reader& r);
    void HandleFileData(Reader& r);
    void CheckComplete();
    void RequestFiles(const std::vector<std::string>& hashes);
    bool Cached(const std::string& hash, uint32_t size) const;
    bool Store(const std::string& hash, const std::string& bytes);
    void Ui(ClientEvent event);
    void Push(ClientEvent event) { events_.push_back(std::move(event)); }
    void Fail(const std::string& why);
    void Close();

    std::filesystem::path cache_, trustFile_;
    std::string server_;                        // "host:port" as it was asked for: what a key is remembered under
    std::string expected_, known_;              // what the key has to be: asked for, or remembered
    std::shared_ptr<std::string> shownKey_;     // what the server showed (filled by the transport)
    ENetHost* host_ = nullptr;
    ENetPeer* peer_ = nullptr;
    std::string name_;
    bool joined_ = false;
    uint32_t connectStarted_ = 0;
    uint32_t moveSeq_ = 0;
    std::deque<ClientEvent> events_;
    std::deque<ClientEvent> heldUi_;  // UI commands that wait for the files

    assets::Manifest manifest_;
    uint32_t revision_ = 0;
    bool assetsComplete_ = false;
    std::map<std::string, uint32_t> wanted_;       // hash -> size, still missing
    std::map<std::string, std::string> partial_;   // hash -> bytes received; an entry = requested from the server
    std::map<std::string, int> retries_;
    uint64_t downloaded_ = 0;
};

}  // namespace mdmp
