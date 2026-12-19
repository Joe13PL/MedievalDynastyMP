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

// A place of the world the server tells of (ObjectAdd).
struct WorldPlace {
    uint32_t id = 0;
    float x = 0, y = 0, z = 0;
    float useRange = 0;  // 0 = it cannot be used
    std::string label, prompt;
    bool fallback = false;  // used only when no other place is in reach
};

struct ClientEvent {
    enum class Type {
        Welcome, Rejected, Disconnected, PlayerJoined, PlayerLeft, Snapshot, AssetsReady, UiShow, UiHide, UiData, Policy,
        EnterWorld, Keys, Correct, Life, ObjectAdd, ObjectRemove, Clock, Look, Creator, ResourceKinds, Resources, Buildings, Placing, Fields, FieldPrompts, Frozen, Hand, Carry, Wear, Armed,
        PlayerSwing, Hurt, PlayerGuard, Arrow, ArrowEnd, Ride, Terrain, TerrainEdits, Error
    };
    Type type;
    uint16_t id = 0;        // Welcome (own id), PlayerJoined / PlayerLeft, Look, PlayerSwing, PlayerGuard (whose)
    std::string text;       // server name, reason, player name, error
    uint32_t number = 0;    // Policy: its revision; EnterWorld, Correct: its epoch
    std::vector<std::string> features;  // Policy: the features of the game that are on
    std::vector<std::string> keys;      // Keys: all the keys the server wants to hear about now
    SpawnPlace place;       // EnterWorld; Correct: where the character goes back to (no map)
    std::string doc;        // Ui*
    std::string path;       // UiShow: virtual asset path
    std::string data;       // UiShow / UiData: JSON from the server
    bool modal = false;     // UiShow
    bool alive = true;      // Life
    bool mounted = false;   // Ride: the character sits on a horse (the game's own), or not any more
    bool hideGame = false;  // Terrain: the game's own world goes out of sight
    std::vector<TerrainEdit> strokes;  // TerrainEdits: brush strokes on the terrain (alive: the earlier ones are gone)
    std::vector<std::pair<std::string, bool>> pieces;  // Terrain: asset paths of its models and whether each is solid;
                                                       // none: the game's own world
    bool frozen = false;    // Frozen
    bool swing = false;     // ... and working with the tool in its hand
    bool armed = false;     // Armed: the character fights with what is in its hand (number: the least ms between swings)
    bool ranged = false;    // Armed: ... with a bow
    bool empty = false;     // Armed: ... which has no arrow
    std::array<float, 6> arrow{};  // Arrow: where it leaves and its velocity (cm, cm/s); ArrowEnd: where it ended (x, y, z)
    uint8_t arrowHow = 0;   // ArrowEnd: kArrowLost, kArrowStuck or kArrowHit (Arrow, ArrowEnd: `number` is the arrow's id)
    uint32_t windupMs = 0;  // Armed: the least wind-up of a blow
    uint8_t phase = 0;      // PlayerSwing: kSwingReady, kSwingRelease or kSwingStop
    Blow blow = Blow::Right;  // PlayerSwing: the blow's direction; PlayerGuard: the side held (on: `alive`)
    bool blocked = false;   // Hurt: the blow was taken on its weapon (seconds: how much it took)
    WorldPlace object;      // ObjectAdd; ObjectRemove: only its id
    bool clockOn = false;   // Clock
    float seconds = 0, rate = 0;  // Clock: the time of day now, game seconds in a real one
    Calendar calendar;            // Clock
    std::vector<RemoteState> players;  // Snapshot
    PlayerLook look;                    // Look; Wear: only its worn models and its outfit
    bool creatorOn = false;             // Creator: the creator's preview is to be on the screen
    uint8_t camera = 0;                 // Creator: where it looks, a number in kCreatorCameras
    CreatorLook creator;                // Creator, when on
    std::vector<ResourceKind> kinds;    // ResourceKinds: all of them now
    ResourceOp resourceOp = ResourceOp::Reset;
    std::vector<ResourceRef> things;    // Resources
    BuildingOp buildingOp = BuildingOp::Reset;
    std::vector<Building> buildings;    // Buildings (a removed one: only its id)
    std::string placing;                // Placing: the row the player is to place; empty: no longer
    uint8_t placeFlags = 0;             // ... and what it is (PlaceFlag)
    std::vector<Field> fields;          // Fields (buildingOp says what with them; a removed one: only its id)
    std::array<std::string, kFieldStates> fieldPrompts;  // FieldPrompts: by a square's state
};

struct ServerInfo {
    uint16_t protocol = 0, players = 0, maxPlayers = 0;
    std::string name;
    std::string fingerprint;  // of the server's certificate
    // milliseconds from the question to its answer: one way there and back. Connecting takes several more of those (the
    // encryption's own greetings), which are no ping.
    int ping = 0;
};

// Asks a server who it is without joining (launcher). False = no answer in time.
bool QueryServer(const std::string& host, uint16_t port, uint32_t timeoutMs, ServerInfo* info);
// The key a client remembered of a server it joined (known_servers.txt); empty when it never joined it.
std::string KnownServerKey(const std::filesystem::path& trustFile, const std::string& host, uint16_t port);

class Client {
public:
    // trustFile: where the keys of known servers are remembered; by default known_servers.txt next to the cache folder.
    explicit Client(std::filesystem::path cacheDirectory, std::filesystem::path trustFile = {});
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    // The server must have this key (64 hex digits), whatever is remembered about it. Set before Connect; empty = no demand.
    void ExpectFingerprint(std::string fingerprint) { expected_ = std::move(fingerprint); }
    // SHA-256 (64 hex digits) of the game's exe, told to the server on joining; empty for a client without a game.
    void SetGameHash(std::string hash) { gameHash_ = std::move(hash); }
    const std::filesystem::path& TrustFile() const { return trustFile_; }
    // The local address to connect from; empty (the usual): the system chooses. For the load tool, which gives each of
    // its players an address of its own. Set before Connect.
    void BindTo(std::string address) { local_ = std::move(address); }
    // Bytes of ENet's datagrams this connection has taken in and sent out (before encryption's few dozen a datagram);
    // 32 bit counters that wrap, so ask often enough to add up the differences.
    void Traffic(uint32_t* received, uint32_t* sent) const;
    // Connections are encrypted. A server is trusted the first time; later it must show the same key.
    bool Connect(const std::string& host, uint16_t port, const std::string& name, std::string* error);
    void Disconnect();
    void Poll(uint32_t timeoutMs);
    bool NextEvent(ClientEvent* event);
    bool Joined() const { return joined_; }
    bool Closed() const { return host_ == nullptr; }
    bool AssetsComplete() const { return assetsComplete_; }

    // The answer to a Policy event: the features among them this client cannot switch (none = all are in place).
    void AckPolicy(uint32_t revision, const std::vector<std::string>& missing = {});
    // The client is in the world as the EnterWorld event with this number asked. Moves count from here on.
    void Spawned(uint32_t epoch);
    // The character is back where the Correct event with this number put it. Moves count from here on.
    void Corrected(uint32_t epoch);
    void Move(const MoveState& state, uint32_t measuredMs);  // measuredMs: when it was true, by any steady millisecond clock
    void UiEvent(const std::string& doc, const std::string& action, const std::vector<std::pair<std::string, std::string>>& values = {});
    // A key of the latest Keys event went down or up. The server ignores a key it did not ask for.
    void Key(const std::string& name, bool down);
    // While armed (an Armed event): the player winds a blow up in a direction (kSwingReady) or lets it go
    // (kSwingRelease), or holds the weapon up to block on a side (or not any more). The server decides whom it hit, and
    // ignores swings that come too often. Swing(blow): both at once (the blow goes when the least wind-up is over).
    // pitch: where a bow is aimed, in tenths of a degree (up positive); it goes with every swing, the server uses it for arrows
    void Swing(uint8_t phase, Blow blow, int16_t pitch = 0, int16_t yaw = kAimAhead, const ArrowFrom& from = kArrowFromNowhere);
    void Swing(Blow blow = Blow::Right) {
        Swing(kSwingReady, blow);
        Swing(kSwingRelease, blow);
    }
    void Guard(bool on, Blow side);
    void GotOff();  // the character is not on its horse (any more): the game's own key, or the horse could not be made
    // the player wants to use a place of the world the server told of; the server decides
    void Interact(uint32_t object);
    // asks for a tree, plant or stone of the game's world (it must be of a layer the server named)
    void UseResource(const std::string& layer, float x, float y, float z);
    // the end of a Placing: where the player wants that building (confirmed), or that they gave it up; for a field its
    // corner and its size in squares
    void Placed(bool confirmed, const std::string& row, float x, float y, float z, float yaw, int across = 0,
                int along = 0);
    // asks to work on a square of one of the server's fields
    void UseField(uint32_t field, int square);

    const assets::Manifest& Files() const { return manifest_; }
    // Where the content of a virtual path "<resource>/<file>" lies in the cache; empty when unknown or not downloaded yet.
    std::filesystem::path AssetFile(const std::string& virtualPath) const;
    uint64_t DownloadedBytes() const { return downloaded_; }

private:
    friend struct FuzzAccess;  // tests/fuzz: hands the client a server's messages without a network
    void Handle(const uint8_t* data, size_t size);
    void HandleManifest(Reader& r);
    void HandleFileData(Reader& r);
    void CheckComplete();
    void RequestFiles(const std::vector<std::string>& hashes);
    bool Cached(const std::string& hash, uint32_t size) const;
    bool Store(const std::string& hash, const std::string& bytes);
    void Held(ClientEvent event);  // after the files are there: it may need them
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
    uint32_t epoch_ = 0;  // of the entry the client said it is in
    std::string gameHash_, local_;
    std::deque<ClientEvent> events_;
    std::deque<ClientEvent> held_;  // UI commands and ways into the world that wait for the files

    assets::Manifest manifest_;
    uint32_t revision_ = 0;
    bool assetsComplete_ = false;
    std::map<std::string, uint32_t> wanted_;       // hash -> size, still missing
    std::map<std::string, std::string> partial_;   // hash -> bytes received; an entry = requested from the server
    std::map<std::string, int> retries_;
    uint64_t downloaded_ = 0;
};

}  // namespace mdmp
