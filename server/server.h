// The dedicated server: ENet host, players, movement relay, client asset files, the interface (RmlUi documents) shown to
// players, the client's rules and the way into the world. It has no rules of play of its own: who comes in, where to, and
// what they may do is decided through its hooks (the Lua gamemode). It does not load the game. Everything runs on the
// thread that calls Poll().
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../shared/assets.h"
#include "../shared/net.h"
#include "../shared/protocol.h"
#include "../shared/secure_transport.h"
#include "core/accounts.h"
#include "core/movement.h"
#include "core/terrain.h"
#include "core/world.h"

namespace mdmp {

struct ServerConfig {
    std::string name = "MDMP server";
    std::string bind;                  // empty = every address
    std::string map = "valley";        // the server's map, a name from kMaps (shared/protocol.h): Spawn's when none is named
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
    // How strictly movement is checked at most (server/core/movement.h): "log" never corrects, "off" never checks. A
    // gamemode sets the limits, and for each player it may check less strictly than this.
    core::MoveMode movement = core::MoveMode::Enforce;
    // ---- accounts, bans and permissions (server/core/accounts.h). Their database is not one scripts can reach. ----
    std::string accounts;              // the database file, ":memory:", or empty = no accounts
    std::optional<db::ServerSettings> accountsServer;  // on a MariaDB or MySQL server in place of that file
    int passwordMin = 8;               // characters a new password has at least
};

// A number the server keeps for a player (health, hunger, ...: whatever the gamemode makes of it), from 0 to max.
struct Stat {
    double value = 0, max = 100;
};
constexpr size_t kMaxStats = 64;
constexpr size_t kMaxStatName = 32;
constexpr double kMaxStatValue = 1.0e12;
// 1..32 of a-z 0-9 _
bool IsStatName(const std::string& name);

// A player is named by a serial number that is never used twice, so a stale handle cannot reach another player.
using PlayerId = uint32_t;

// What a player fights with (SetWeapon): how the server finds who a swing hits. The rest (how much it takes, armour) is
// the gamemode's.
struct Weapon {
    float reach = 0;            // cm from the attacker's middle to the edge of the one hit; 0 = unarmed
    float angle = 0;            // degrees: the arc it sweeps in front of the attacker, 1..360
    uint32_t cooldownMs = 0;    // the least between two swings
    uint8_t targets = 1;        // the most it hits in one swing, the nearest first
    uint32_t windupMs = 0;      // the least wind-up: a blow let go sooner goes when it is over
    uint32_t strikeMs = 0;      // from the blow going to its landing: who is reached and who blocks then counts
    // a bow: > 0 = the speed of its arrow at a full draw (cm/s); then `windupMs` is the least draw (a shot let go sooner
    // is not loosed), `drawMs` the draw that is a full one, and reach, angle and strike mean nothing
    float arrowSpeed = 0;
    uint32_t drawMs = 0;
    bool empty = false;  // a bow with no arrow for it: it is not drawn
    bool Ranged() const { return arrowSpeed > 0; }
};

// Someone a swing hit (ServerHooks::swing), the nearest first.
struct SwingHit {
    PlayerId victim = 0;
    float distance = 0;   // cm, at the moment the attacker saw
    bool blocked = false; // the victim held its weapon up (Guard) facing the attacker, on the side the blow came at
};

// A swing that landed (ServerHooks::swing): its direction and how long it was wound up.
struct SwingBlow {
    Blow blow = Blow::Right;
    uint32_t heldMs = 0;
    bool ranged = false;  // an arrow's hit (the blow is Thrust, `distance` of a hit is how far it flew)
    float power = 1;      // 0..1: how far a bow was drawn; 1 for a blow of a hand weapon
    float speed = 0;      // cm/s: how fast the arrow went when it hit
};

using UiValues = std::vector<std::pair<std::string, std::string>>;

struct Player {
    PlayerId serial = 0;
    uint16_t wireId = 0;  // the short id on the wire, reused after a player left
    std::string name;
    std::string version;   // of the client, as it said
    std::string gameHash;  // SHA-256 of the client's game exe, as it said; empty for a client without a game
    bool ready = false;    // has every file of the current manifest
    // the way into the world: Spawn starts an entry (epoch); the client says when it is there
    uint32_t epoch = 0;
    bool spawning = false, spawned = false;
    SpawnPlace place;      // of the latest Spawn
    std::vector<std::string> missing;  // features of the latest rules the client says it cannot switch: it is kicked
    bool hasPos = false;
    std::string address;  // IP address
    // set while logged in
    int64_t account = 0;
    std::string accountName;
    std::vector<std::string> groups;
    MoveState state;
    uint32_t stateTime = 0;  // when the player measured it, by their own clock
    uint16_t dimension = 0;  // players see, use and are near only what is in theirs
    // how the others see this player (shared/protocol.h, PlayerLook); kept until the player leaves
    PlayerLook look;
    uint32_t lookRevision = 0;  // 0 = never said: the others are told nothing
    // ---- the server's numbers about the character, and whether it lives ----
    std::map<std::string, Stat> stats;
    bool dead = false;  // from Kill until the next Spawn: its movement is not heard and others do not see it
    // ---- the movement check ----
    core::MoveLimits limits;   // as the gamemode set them (the mode is further limited by ServerConfig::movement)
    bool correcting = false;   // a Correct is out and the client has not moved from where it was put yet
    uint32_t corrections = 0;  // since the player joined
    // ---- fighting (SetWeapon) ----
    Weapon weapon;             // reach 0: the player's swings are not heard
    std::string weaponOwner;   // who armed it; the weapon goes with them (RemoveOwner)
    bool guard = false;        // holds its weapon up to block (only while armed and alive) ...
    Blow guardSide = Blow::Right;  // ... on this side, as it sees it
    bool windup = false;       // winds a blow up (Swing's kSwingReady) ...
    Blow windupBlow = Blow::Right;  // ... in this direction
};

// Somebody who wants in, before anything of them is kept.
struct Joining {
    std::string name, address, version, gameHash;
};

struct ServerHooks {
    std::function<bool(const Joining&, std::string* reason)> connect;  // false refuses, with `reason` for them
    std::function<void(PlayerId)> join;
    // the player has every file of the current list: each time that becomes true (after a join, after files changed)
    std::function<void(PlayerId)> ready;
    std::function<void(PlayerId)> spawn;  // the client is in the world, as the latest Spawn asked
    std::function<void(PlayerId, const std::string& reason)> quit;
    std::function<void(PlayerId, const std::string& doc, const std::string& action, const UiValues&)> uiEvent;
    // a key somebody asked to hear about (BindKey) went down or up on the player's keyboard, in that order
    std::function<void(PlayerId, const std::string& key, bool down)> key;
    // A movement outside the limits ("speed", "rise", "fall": how far, in units; "place": not where the server put the
    // character), or a correction the client has not obeyed for a while ("ignored"). `corrects`: the character is to be
    // put back, unless this returns false (then the movement stands). At most once in a second for each player.
    std::function<bool(PlayerId, const std::string& kind, float moved, float allowed, bool corrects)> movementViolation;
    std::function<void(PlayerId, const std::string& reason)> wasted;  // the character died (Kill)
    // The player uses a place of the world, and may: alive, in its dimension, near enough, not too often.
    std::function<void(PlayerId, uint32_t object, const std::string& owner)> interact;
    // The player asks for a tree, plant or stone of the game's world, and may: alive, in the world's first dimension,
    // near enough of it (the server knows no geometry: whether it is there is the script's to say), not too often.
    std::function<void(PlayerId, const std::string& layer, float x, float y, float z, const std::string& owner)> resource;
    // the end of a placing the owner asked for: where the player wants the building, or (confirmed false, zeros) that it
    // was given up
    // For a field `across` and `along` are its size in squares; otherwise zero.
    std::function<void(PlayerId, bool confirmed, const std::string& row, float x, float y, float z, float yaw, int across,
                       int along, const std::string& owner)> placed;
    // The player asks to work on a square (from 0) of a field the owner made: it lives, is near enough of it, and the
    // owner's prompts say the square's state can be worked on.
    std::function<void(PlayerId, uint32_t field, int square, const std::string& owner)> fieldUsed;
    // The player came into a zone, or out of it (not told when the zone or the player goes away).
    std::function<void(PlayerId, uint32_t zone, const std::string& owner, bool entered)> zone;
    // Somebody asks to "login" or "register". False refuses it, with `reason` for the player. No password is handed out.
    std::function<bool(PlayerId, const std::string& action, const std::string& account, std::string* reason)> authRequest;
    // How it ended: "ok", or "wrong-credentials", "name-taken", "bad-name", "bad-password", "banned", "already-logged-in",
    // "already-signed-in", "too-many-attempts", "busy", "refused", "unavailable", "failed".
    std::function<void(PlayerId, const std::string& action, const std::string& code, const std::string& account,
                       const std::string& reason)>
        authResult;
    std::function<void(PlayerId, const std::string& account)> logout;
    // A figure the server moves (CreateNpc) has walked to the place it was sent to, and stands there. `owner` made it.
    std::function<void(PlayerId, const std::string& owner)> npcArrived;
    // The player swung its weapon, and may: alive, armed, not held, not oftener than the weapon allows. `hits`: whom it
    // reached where the attacker saw them (the server goes back in time by the attacker's delay), the nearest first; it
    // may be empty. `owner` armed the player: what the swing does is its to say.
    std::function<void(PlayerId, const std::vector<SwingHit>& hits, const SwingBlow& blow, const std::string& owner)> swing;
    // A player's bow is let go and may shoot (drawn long enough, in time, alive): false = no arrow (it has none). `power`:
    // how far it was drawn, 0 to 1. `owner` armed the player.
    std::function<bool(PlayerId, float power, const std::string& owner)> shoot;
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
    // How long the parts of the last Poll took, in ms ("status"): ENet's own work of taking in (with the waiting),
    // handling what came (the scripts' events among it), the world's updates, snapshots, files, and sending out.
    struct PollParts {
        double enet = 0, handling = 0, world = 0, snapshots = 0, files = 0, sending = 0;
    };
    const PollParts& LastPoll() const { return lastPoll_; }
    uint16_t Port() const { return port_; }
    const std::string& Fingerprint() const { return fingerprint_; }  // of the server's certificate
    const secure::Statistics* Connections() const { return host_ ? secure::StatisticsOf(host_) : nullptr; }
    // Bytes of ENet's datagrams taken in and sent out since the start (before encryption's few dozen a datagram); 32 bit
    // counters that wrap, so ask often enough to add up the differences.
    void Traffic(uint32_t* received, uint32_t* sent) const {
        *received = host_ ? host_->totalReceivedData : 0;
        *sent = host_ ? host_->totalSentData : 0;
    }
    const ServerConfig& Config() const { return config_; }
    ServerHooks hooks;

    std::vector<PlayerId> Players() const;
    const Player* Get(PlayerId id) const;
    void Kick(PlayerId id, const std::string& reason);  // takes effect at the end of the current Poll step

    // ---- accounts ----
    core::Accounts* Accounts() { return accounts_.get(); }  // null = this server has none
    PlayerId PlayerOfAccount(const std::string& name) const;  // 0 = nobody online has it
    bool Logout(PlayerId id);
    bool Allowed(PlayerId id, const std::string& permission) const;  // by the groups of the account
    // minutes 0 = for ever. Bans an account, an IP address or both, and removes whoever it hits. False = nothing to ban.
    bool Ban(const std::string& account, const std::string& address, int64_t minutes, const std::string& reason,
             const std::string& author);
    size_t Unban(const std::string& accountOrAddress);
    // Online players of the account get their new groups at once.
    void ChangeGroup(const std::string& account, const std::string& group, bool add, core::Accounts::GroupDone done = {});

    // ---- the client's rules (shared/protocol.h, kFeatures). Every feature is off until an owner turns it on for a
    // player; it is on while any owner keeps it on. ----
    bool SetFeature(PlayerId id, const std::string& owner, const std::string& feature, bool on);  // false: unknown, gone
    std::vector<std::string> Features(PlayerId id) const;  // the ones that are on, in order of name

    // ---- keys (shared/protocol.h, kKeys). The client tells about a key while any owner wants to hear it. ----
    bool BindKey(PlayerId id, const std::string& owner, const std::string& key, bool wanted);  // false: unknown, gone

    // ---- stats and life. They are kept until the player leaves, whatever resources start and stop. ----
    // Sets a number (clamped to 0..max); max: the given one, or the one it has, or 100. False: no such player, a bad
    // name or number, or too many stats.
    bool SetStat(PlayerId id, const std::string& name, double value, const double* max = nullptr);
    const Stat* GetStat(PlayerId id, const std::string& name) const;  // null: no such player or stat
    // The character in the world (or on its way there) dies. False: no such player, not in the world, or dead already.
    bool Kill(PlayerId id, const std::string& reason);

    // Holds the character where it stands (it may look about) while any owner wants it so; a character is free when
    // the player joins, and an owner's hold goes with it (RemoveOwner). With `swing` it works with the tool in its hand
    // meanwhile (while any owner that holds it wants that). Only the client's picture of the rule: what depends on the
    // character staying put is checked by whoever asked for it. False: no such player.
    bool SetFrozen(PlayerId id, const std::string& owner, bool frozen, bool swing = false);
    bool IsFrozen(PlayerId id) const;

    // ---- fighting ----
    // The player fights with this weapon (reach 0: not any more): its client swings it with the left button and holds it
    // up with the right one, and the server finds whom a swing hits (hooks.swing, to `owner`). It goes with its owner
    // (RemoveOwner). False: no such player, or not a weapon (reach over kMaxWeaponReach, angle, cooldown or targets out
    // of their bounds).
    bool SetWeapon(PlayerId id, const std::string& owner, const Weapon& weapon);
    // The player's own character shows it was hit (the game's flinch, or the blow taken on its weapon). Only a picture.
    bool ShowHurt(PlayerId id, bool blocked, float amount);
    // The player's wind-up ends without a blow (broken by a hit, say): the others see it stop. False: none was wound up.
    bool StopSwing(PlayerId id);

    // ---- how the others see a player ----
    // The player's appearance, name tag and what they hold, from now on. Others hear it while they see the player. False:
    // no such player, or not a look (IsLook).
    bool SetLook(PlayerId id, const PlayerLook& look);
    // The game's character creator's preview on the player's screen (shared/protocol.h, Creator): shown or changed
    // with these choices and camera, or taken away (null). It goes with its owner (RemoveOwner). False: no such
    // player, not a creator look or camera.
    bool SetCreator(PlayerId id, const std::string& owner, const CreatorLook* look, uint8_t camera);

    // ---- figures the server moves (NPCs). The others see them as players, with a name, a look and a place; the server
    // keeps no game for them, so what they do is only what a script tells: where to stand, where to walk. They are not
    // among Players(), and never hear or say anything. They go with their owner (RemoveOwner). ----
    static constexpr size_t kMaxNpcs = 200;
    // The id of the new figure (use it like a player's: Get, SetLook), or 0: a bad name, one that is taken (by a player
    // or another figure), a bad place, or too many.
    PlayerId CreateNpc(const std::string& owner, const std::string& name, const MoveState& at, uint16_t dimension);
    bool RemoveNpc(PlayerId id);
    bool IsNpc(PlayerId id) const { return npcs_.count(id) != 0; }
    std::vector<PlayerId> Npcs() const;
    // A figure walks in a straight line to the place at `speed` (units a second; 0 to 1000), then stops (hooks.npcArrived).
    // There is no ground under the server: a walk goes through the heights it is given, so a long one is cut into short ones.
    // With the ground of the map (LoadTerrain) the figure walks over it instead: only x and y are followed, and it stands on
    // the ground's height (core::Terrain::kStand above it) wherever it is.
    bool WalkNpc(PlayerId id, float x, float y, float z, float speed);
    // The same through several places one after the other; hooks.npcArrived only after the last.
    bool WalkNpcPath(PlayerId id, const std::vector<std::array<float, 3>>& points, float speed);
    // The ground of the game's map, from a grid file (core/terrain.h); false, with why, when it cannot be read. While the
    // map has a terrain of its own (SetMapTerrain) that terrain's ground is the ground instead.
    bool LoadTerrain(const std::string& path, std::string* why);
    const core::Terrain& Ground() const { return terrain_; }
    // ---- a map's own terrain (Terrain): pieces among the client files that every player's world shows, the game's own
    // world hidden or not
    struct MapTerrain {
        std::string owner;  // the resource that asked for it: it goes when that one stops
        std::string files;  // the resource whose client files the pieces are: it goes when that one stops
        bool hideGame = false;
        std::vector<std::pair<std::string, bool>> pieces;  // asset path (IsWornPath), solid
    };
    // Every player is told now, and every one who joins later. `ground`: the grid of that terrain (not Ready(): the
    // server knows no ground while it is on). False, with why: no pieces, too many, or one that is not a client file.
    bool SetMapTerrain(MapTerrain terrain, core::Terrain ground, std::string* why);
    // The game's world again (from the next time a player's world is loaded), and the ground of the game's map.
    void ClearMapTerrain();
    const MapTerrain& GetMapTerrain() const { return mapTerrain_; }
    // Brush strokes on the map's own terrain (TerrainEdit): one more, or (`all`) all of them instead of those before. Every
    // player is told, and every one who joins later; the ground follows. False, with why: no terrain of the map's own, a
    // stroke that is none or reaches off the ground, too many.
    bool EditTerrain(const std::vector<TerrainEdit>& edits, bool all, std::string* why);
    bool PlaceNpc(PlayerId id, float x, float y, float z, float yaw);  // at once, standing
    // ---- riders. A player sits on a figure that is an animal that can be ridden (its creature's rider animations): the
    // figure goes wherever the rider's accepted movement goes, with its speed, and the others see the rider's look
    // mounted (PlayerLook's mount). The player moves as before: it is only a picture, and what a horse may do (how fast)
    // is the movement limits'. A rider is taken off when it dies, enters the world again, leaves, or its animal is removed. ----
    bool MountPlayer(PlayerId player, PlayerId animal);  // false: no such player or figure, or not an animal to ride
    bool DismountPlayer(PlayerId player);                // false: it sat on none
    PlayerId MountOf(PlayerId player) const;             // the figure it sits on, or 0
    PlayerId RiderOf(PlayerId animal) const;             // who sits on that figure, or 0
    bool StopNpc(PlayerId id);  // where it is now

    // ---- the movement check (server/core/movement.h) ----
    // The owner's limits for a player, in place of the ones before; gone with the owner (RemoveOwner).
    bool SetMoveLimits(PlayerId id, const std::string& owner, const core::MoveLimits& limits);
    // How the player is checked: their limits' mode, but never stricter than the server's.
    core::MoveMode MoveModeOf(PlayerId id) const;

    // ---- the world (server/core/world.h). What an owner puts there goes with it (RemoveOwner). ----
    uint32_t CreateObject(const core::WorldObject& object) { return world_.Add(object); }  // 0: not one that can be
    bool DestroyObject(const std::string& owner, uint32_t id) { return world_.Remove(owner, id); }
    const core::WorldObject* Object(uint32_t id) const { return world_.Find(id); }
    uint32_t CreateZone(const core::Zone& zone) { return world_.AddZone(zone); }
    bool DestroyZone(const std::string& owner, uint32_t id) { return world_.RemoveZone(owner, id); }
    const core::Zone* ZoneById(uint32_t id) const { return world_.FindZone(id); }
    bool InZone(PlayerId id, uint32_t zone) const;  // as the zones were last looked at
    bool SetDimension(PlayerId id, uint16_t dimension);
    // The world's time of day. rate: game seconds in a real second, 0 = time stands. The clock goes with its owner.
    bool SetClock(const std::string& owner, double seconds, double rate);
    bool ClockOn() const { return clock_.On(); }
    // The world's calendar (shared/protocol.h); kNoSeason gives the players' games theirs back. It goes with its owner.
    bool SetCalendar(const std::string& owner, const Calendar& calendar) { return clock_.SetCalendar(owner, calendar); }
    const Calendar& Date() const { return clock_.Date(); }
    double ClockSeconds() const;  // from midnight, now
    double ClockRate() const { return clock_.Rate(); }

    // ---- the game's resources (trees, plants, stones; shared/protocol.h) ----
    // The owner's kinds, in place of the ones it had: which layers the players may use, and what their prompts say. A
    // layer named by two owners is the later one's. False: a bad one, or more than the most all together.
    bool SetResourceKinds(const std::string& owner, std::vector<ResourceKind> kinds);
    // Takes a thing out of every player's world (and keeps it out for those who join), or puts it back. Only the owner
    // that took it can put it back. False: not one that can be, too many out already, or not the owner's.
    // `fell`: a tree taken now falls before the players who are there (those who join later find it gone).
    bool SetResourceTaken(const std::string& owner, const ResourceRef& thing, bool taken, bool fell = false);
    bool IsResourceTaken(const ResourceRef& thing) const { return taken_.count(thing) != 0; }

    // ---- buildings (shared/protocol.h; server/core/world.h). They go with their owner. ----
    uint32_t CreateBuilding(const std::string& owner, const Building& building);  // 0: not one that can be, too many
    bool SetBuildingBuilt(const std::string& owner, uint32_t id, uint64_t built);
    bool DestroyBuilding(const std::string& owner, uint32_t id, bool furniture = false);
    const Building* GetBuilding(uint32_t id) const { return buildings_.Find(id); }
    // The player places a building of that row with the game's ghost (row empty: no longer). The answer comes to the
    // owner through hooks.placed, once. False: no such player, or a row that is no name of the game's.
    bool SetPlacing(PlayerId id, const std::string& owner, const std::string& row, uint8_t flags = 0);

    // ---- fields (shared/protocol.h; server/core/world.h). They go with their owner. ----
    uint32_t CreateField(const std::string& owner, const Field& field);  // 0: not one that can be, too many
    bool SetFieldSquare(const std::string& owner, uint32_t id, size_t square, const FieldSquare& to);
    bool DestroyField(const std::string& owner, uint32_t id);
    const Field* GetField(uint32_t id) const { return fields_.Find(id); }
    // What the interaction key does on a square in each state, of this owner's fields; all empty: nothing. False: a
    // prompt longer than the protocol takes.
    bool SetFieldPrompts(const std::string& owner, const std::array<std::string, kFieldStates>& prompts);

    // ---- the way into the world ----
    // Starts a new entry: the client is told to be at `place` (map empty = the server's). The player is spawned once the
    // client says it is there; until then, and for anything older, what it says about its movement is not heard. A dead
    // character lives again.
    bool Spawn(PlayerId id, SpawnPlace place);  // false: no such player, unknown map, or a place that is no number

    // ---- client asset files, grouped by owner (a resource). Paths are "<owner>/<file>". ----
    bool SetAssets(const std::string& owner, std::vector<std::pair<std::string, std::string>> files, std::string* error);
    // Everything the owner gave goes: its documents are closed, the features it turned on and the keys it wanted go, its
    // movement limits are the usual ones again, its files leave the list.
    void RemoveOwner(const std::string& owner);
    bool HasAsset(const std::string& path) const;
    void FlushManifest();  // sends the new file list now (also done by Poll and before ShowUi)

    // ---- interface. A document id is "<owner>:<file>". ----
    // auth: a login window. Its "login" and "register" events go to the accounts, with the fields "name" and "password",
    // and never to scripts.
    bool ShowUi(PlayerId id, const std::string& doc, const std::string& assetPath, bool modal, const std::string& dataJson,
                bool auth = false);
    bool HideUi(PlayerId id, const std::string& doc);
    bool SetUiData(PlayerId id, const std::string& doc, const std::string& dataJson);

private:
    friend struct FuzzAccess;  // tests/fuzz: hands the server messages without a network
    struct Session;
    struct Pending { uint32_t since; };
    void HandleEvent(ENetEvent& event);
    void HandleHello(ENetPeer* peer, Reader& r);
    void HandleMessage(Session& s, Msg type, Reader& r);
    void RemovePlayer(PlayerId id, const std::string& reason);
    void ProcessKicks();
    void Authenticate(PlayerId id, const std::string& action, const std::string& name, std::string password);
    void AuthEnded(PlayerId id, const std::string& action, const std::string& code, const std::string& account,
                   const std::string& reason = {});
    void SendSnapshots(uint32_t now);
    void UpdateWorld(uint32_t now);  // who is told of which places, who is in which zones
    void SendClock(Session& s, uint32_t now);
    void Interact(Session& s, uint32_t object, uint32_t now);
    void UseResource(Session& s, const std::string& layer, float x, float y, float z, uint32_t now);
    void RefuseUse(Session& s, const char* why, uint32_t now);
    const ResourceKind* FindKind(const std::string& layer, std::string* owner) const;
    void FlushResources(Session& s);  // the kinds when they changed, and once all that is out of the world
    static void SendResources(ENetPeer* peer, ResourceOp op, const std::vector<ResourceRef>& things);
    void ShareResource(ResourceOp op, const std::vector<ResourceRef>& things);  // with those who have the rest
    void Placed(Session& s, bool confirmed, const std::string& row, float x, float y, float z, float yaw, int across,
                int along, uint32_t now);
    void UseField(Session& s, uint32_t field, int square, uint32_t now);
    static void SendFields(ENetPeer* peer, BuildingOp op, const std::vector<Field>& fields);
    void ShareField(BuildingOp op, const Field& field);  // with those who have the rest
    void FlushFields(Session& s);                        // the prompts when they changed, and all the fields once
    void EndPlacing(Session& s, bool tellClient);  // a placing that cannot go on: the owner hears it was given up
    static void SendBuildings(ENetPeer* peer, BuildingOp op, const std::vector<Building>& buildings);
    void ShareBuilding(BuildingOp op, const Building& building);  // with those who have the rest
    void FlushBuildings(Session& s);                               // all of them, once
    void SendFiles(uint32_t now);
    void FlushPolicy(Session& s);  // sends the client's rules when they changed
    void FlushKeys(Session& s);    // sends the keys wanted when they changed
    void Move(Session& s, uint32_t sentAt, MoveState state, uint32_t now);
    void Correct(Session& s, uint32_t now);  // puts the character back where it was last accepted
    void SendLife(Session& s);
    void SendRide(Session& s, bool on);  // the player's own horse of the game: mount it (on) or get off
    void FlushFrozen(Session& s);
    void FlushHand(Session& s);  // tells the client when it is to be held, or free again
    void FlushCarry(Session& s);  // tells the client what its character carries on its shoulder
    void FlushWear(Session& s);   // ... and what it wears over its body
    void FlushArmed(Session& s);  // ... and whether it fights
    void Swing(Session& s, uint8_t phase, Blow blow, int16_t pitch, int16_t yaw, const ArrowFrom& from, uint32_t now);  // a wind-up begins, or its blow goes
    void Land(Session& s, uint32_t now);  // the blow lands: whom it hit
    void EndFight(Session& s);            // no wind-up, blow or block any more (disarmed, dead): the others see it
    void Guard(Session& s, bool on, Blow side, uint32_t now);
    void SendNear(const Player& p, const std::vector<uint8_t>& data);  // to everyone else who can see the player
    // Reports a movement outside the limits (at most once a second a player). False: it is let stand.
    bool Violation(PlayerId id, const core::MoveViolation& violation, bool corrects, uint32_t now);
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
    std::unique_ptr<core::Accounts> accounts_;
    struct Attempts;                        // limits on logging in
    std::unique_ptr<Attempts> attempts_;
    PollParts lastPoll_;
    std::map<PlayerId, std::unique_ptr<Session>> sessions_;
    struct Npc {
        Player player;
        std::string owner;
        bool walking = false;
        float tx = 0, ty = 0, tz = 0, speed = 0;
        std::deque<std::array<float, 3>> rest;  // the places to go to after that one
    };
    core::Terrain terrain_;      // the ground now
    core::Terrain gameGround_;   // the game's map's (LoadTerrain)
    MapTerrain mapTerrain_;
    core::Terrain terrainBase_;  // ... the map's own terrain's ground before any stroke
    std::vector<TerrainEdit> terrainEdits_;
    std::vector<uint8_t> TerrainPacket() const;
    // the packets of these strokes; `reset`: the first says the earlier ones are gone
    static std::vector<std::vector<uint8_t>> EditPackets(const std::vector<TerrainEdit>& edits, bool reset);
    std::map<PlayerId, Npc> npcs_;
    uint32_t lastNpcStep_ = 0;
    void StepNpcs(uint32_t now);
    std::map<PlayerId, PlayerId> mounts_;  // rider -> the figure it sits on
    // arrows in flight (Arrow): flown by StepArrows, each ends at the ground, at someone, or when it is too far or old
    struct FlyingArrow {
        uint32_t id = 0;
        PlayerId shooter = 0;
        std::string owner;      // who armed the shooter: hears of the hit
        float x = 0, y = 0, z = 0, vx = 0, vy = 0, vz = 0;
        float startX = 0, startY = 0;
        uint16_t dimension = 0;
        uint32_t born = 0, heldMs = 0;
        float power = 1;
    };
    std::vector<FlyingArrow> arrows_;
    uint32_t nextArrow_ = 1, lastArrowStep_ = 0;
    void StepArrows(uint32_t now);
    void ShootArrow(Session& s, uint32_t heldMs, float power, int16_t pitchTenths, int16_t yawTenths, const ArrowFrom& from, uint32_t now);
    void SendNearPoint(float x, float y, float z, uint16_t dimension, PlayerId also, const std::vector<uint8_t>& data);
    uint16_t FreeWireId() const;
    bool NameTaken(const std::string& name) const;  // by a player or a figure, not counting case
    std::map<ENetPeer*, Pending> pending_;  // connected, no Hello yet
    std::vector<std::pair<PlayerId, std::string>> kicks_;
    PlayerId nextSerial_ = 1;
    uint32_t lastSnapshot_ = 0;
    core::World world_;
    std::vector<std::pair<std::string, std::vector<ResourceKind>>> resourceKinds_;  // owner -> its kinds, oldest first
    uint32_t kindsRevision_ = 1;
    std::map<ResourceRef, std::string> taken_;  // what is out of the world -> the owner that took it
    core::Clock clock_;
    core::Buildings buildings_;
    core::Fields fields_;
    std::vector<std::pair<std::string, std::array<std::string, kFieldStates>>> fieldPrompts_;  // owner -> its prompts
    uint32_t promptsRevision_ = 1;
    std::vector<uint8_t> PromptsPacket() const;  // the latest owner's, for each state
    uint32_t lastWorld_ = 0;

    // owner -> path -> content
    std::map<std::string, std::map<std::string, std::shared_ptr<const std::string>>> owners_;
    assets::Manifest manifest_;
    std::map<std::string, std::shared_ptr<const std::string>> blobs_;  // hash -> content
    uint32_t revision_ = 1;
    bool manifestDirty_ = false;
};

}  // namespace mdmp
