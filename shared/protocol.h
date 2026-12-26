// MDMP wire protocol. One ENet packet = one message: u8 type + body. Little-endian, every read is bounds-checked.
// See docs/protocol.md.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "activities.h"
#include "creatures.h"
#include "assets.h"

#include "terrain_brush.h"

namespace mdmp {

constexpr uint32_t kMagic = 0x504D444D;  // "MDMP"
// 17: clothes and armour of the server's own, made in Blender: models (.glb files among a resource's client files) a
//     character wears over its body, as others see it (PlayerLook's worn) and as it is told itself (Wear); and the
//     game's own clothes, as the game dresses its character (PlayerLook's outfitted and outfit, and Wear).
// 16: the server holds a character where it stands, as for the length of a work, with its tool swinging if it says so
//     (Frozen), lets a felled tree fall (ResourceOp::Fell), and tells a player what its
// own character takes into its hand (Hand), and what it carries on its shoulder: up to two logs, as others see it
//     (PlayerLook's carried and carriedCount) and as it is told itself (Carry).
// 15: fields: the game's own, in every player's world with what is in each of their squares (Fields, FieldPrompts), a
//     player's marking out of one (Placing's kPlaceField, Placed with its size) and their asking to work on a square
//     (UseField).
// 14: furniture: the game's own pieces among the buildings (Building's `furniture`), and placing one with the game's
//     furniture ghost (Placing's flags).
// 13: buildings: the game's own, standing in every player's world with what is built of them (Buildings), and a player's
//     placing of one with the game's ghost (Placing, Placed).
// 12: the world's calendar with its clock: the season, the day's weather, the day and the year (Clock).
// 11: the world's resources (trees, plants, stones): what a client may use of them, what is taken out of its world, and
//     its asking for one (ResourceKinds, Resources, UseResource).
// 10: the game's character creator: its preview on a player's screen (Creator), and its choices in a look.
// 9: how the others look: their appearance, name tag and what they hold (PlayerLook).
// 8: the world: places a player sees marked and uses (ObjectAdd, ObjectRemove, Interact), and its clock (Clock).
// 7: the server says whether the character lives (Life).
// 6: the server checks the movement and puts a character back (Correct).
// 5: the keys a server's scripts want to hear about (Keys, Key).
// 4: the way in is the gamemode's (Policy, EnterWorld, Spawned), moves carry the entry they belong to, no chat.
// 3: Welcome names the map. 2: every movement state carries the time its sender measured it.
// 18: fighting: the server arms a player (Armed), who swings and guards (Swing, Guard); others see the swing
//     (PlayerSwing) and the one hit feels it (Hurt). The server finds who was hit.
// 19: what a character is seen doing: one of the game's animations by a key of shared/activities.h (PlayerLook's
//     activity); a figure of the server's seen as one of the game's animals, alive or dead (PlayerLook's creature and
//     the flag 8, shared/creatures.h).
// 20: fighting in four directions: a swing is a wind-up in a direction and its release (Swing's phase and blow), the
//     blow lands a moment later; a block holds one side (Guard's side). Others see the wind-up, the blow and the block
//     (PlayerSwing's phase and blow, PlayerGuard); Armed tells the least wind-up.
// 21: a rider and a bow: a player seen on a horse (PlayerLook's mount, the animal under it is a figure of the server's
//     that goes where the rider goes); a ranged weapon (Armed's ranged flag: drawn and let go with Swing, which carries
//     the pitch of the aim) whose arrows the server flies and judges (Arrow, ArrowEnd).
// 22: riding with the game's own horse: the server tells a rider it sits on a horse (Ride), and the client, which makes the
//     game's horse and mounts it with the game's own way, says when it got off (Ride).
// 23: a bow from the saddle: Swing carries where the weapon is aimed and where the arrow is held; Armed says a bow has
//     nothing to shoot.
// 24: a map with a terrain of its own (Terrain): the pieces of the terrain, models among the client files, stand in the
//     world with collision, and the game's own world may be hidden.
constexpr uint16_t kProtocolVersion = 24;
constexpr const char* kClientVersion = "0.21.0-alpha";  // of this client (the DLL, the launcher and the bot)
constexpr size_t kMaxVersion = 32;
constexpr size_t kMaxMapName = 32;
// The maps a server can choose, and their number in the game's own list (E_Map).
struct MapChoice {
    const char* name;
    uint8_t gameValue;
};
constexpr MapChoice kMaps[] = {{"valley", 2}, {"oxbow", 3}, {"backwood", 6}};
inline const MapChoice* FindMap(std::string_view name) {
    for (const MapChoice& map : kMaps)
        if (name == map.name) return &map;
    return nullptr;
}

// What a client does only when the server turns it on (a Policy message): the game's own features, which it keeps
// blocked otherwise, and a help for the authors of windows. Only what the client can really switch is listed; everything
// else of the game stays blocked whatever a server says (client/game/game_rules.h).
struct Feature {
    const char* name;
    const char* what;
};
constexpr Feature kFeatures[] = {
    {"hud", "the game's own HUD"},
    {"sprint", "sprinting"},
    {"inventory", "the game's inventory and book (map, skills, journal) and picking things up; without it the inventory "
                  "is kept empty"},
    {"interaction", "the interaction key: doors, containers, workbenches, gathering"},
    {"building", "the building and crafting menu (Q)"},
    {"combat", "hitting and blocking with the mouse"},
    {"pause", "the game may pause itself (its menu under Esc does)"},
    {"npcs", "the game's villagers, bandits and traders, from the next time the world is loaded"},
    {"animals", "the game's wild and farm animals; the farm ones from the next time the world is loaded"},
    {"uierrors", "not of the game: a list of the problems of the server's windows on the screen, for their author"},
};
inline bool IsFeature(std::string_view name) {
    for (const Feature& feature : kFeatures)
        if (name == feature.name) return true;
    return false;
}
constexpr size_t kMaxFeatures = 64;      // in a Policy or PolicyAck
constexpr size_t kMaxFeatureName = 32;

// The keys a server may ask to hear about (a Keys message; Lua's bindKey, with the names MTA uses). Escape (the game's
// menu) and F10 (the player's way out of the windows) are never given away.
constexpr const char* kKeys[] = {
    "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t", "u", "v", "w",
    "x", "y", "z", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f11", "f12",
    "enter", "tab", "space", "backspace", "insert", "delete", "home", "end", "pgup", "pgdn",
    "arrow_l", "arrow_u", "arrow_r", "arrow_d",
    "num_0", "num_1", "num_2", "num_3", "num_4", "num_5", "num_6", "num_7", "num_8", "num_9",
    "mouse1", "mouse2"};  // the left and right mouse buttons, while no window of the server takes the mouse
inline bool IsKey(std::string_view name) {
    for (const char* key : kKeys)
        if (name == key) return true;
    return false;
}
// F1 to F12 type nothing, so they are heard also while a window of the server has the keyboard; the others are not.
inline bool IsFunctionKey(std::string_view name) {
    return name.size() > 1 && name[0] == 'f' && name[1] >= '0' && name[1] <= '9';
}
constexpr size_t kMaxKeys = 128;  // in a Keys message
constexpr size_t kMaxKeyName = 16;

// The places of the world a player is told of (ObjectAdd).
constexpr size_t kMaxShownObjects = 64;  // at once to one player: the nearest
constexpr size_t kMaxMarkLabel = 64, kMaxMarkPrompt = 64;
constexpr float kMaxUseRange = 1000;
constexpr const char* kInteractKey = "e";  // the player's key for using the place the prompt is about

// How a player looks to the others, as the server's scripts say (PlayerLook). A server names no file and no function of
// the game: the parts of a body are numbers in the game's own table of villager modules, and what is held is the name of a
// row of the game's own table of items. A client shows what its game has under them.
constexpr const char* kLookParts[] = {"head", "torso", "legs", "feet", "hat", "neck", "hair"};
constexpr size_t kLookPartCount = sizeof(kLookParts) / sizeof(kLookParts[0]);
constexpr uint8_t kNoPart = 255;
constexpr uint8_t kMaxPart = 63;
constexpr size_t kMaxGameName = 64;
constexpr uint8_t kMaxCarried = 1;  // logs on a shoulder, at most (the hand holds one; two went into the head)
constexpr size_t kMaxNameTag = 64;
// What a character wears over its body: models of the server's own, each a .glb file among the client files (an asset
// path "<resource>/<file>.glb"), skinned to the character's skeleton (client/game/glb.h).
constexpr size_t kMaxWorn = 4;
inline bool IsWornPath(std::string_view path) { return assets::IsPath(path) && path.ends_with(".glb"); }
// A map's own terrain (Terrain): its pieces are models among the client files (.glb, without a skeleton, in the game's
// place: a point (x, y, z) of the game is (x, z, y) / 100 in the file), each with collision or without (water).
constexpr size_t kMaxTerrainPieces = 2048;
constexpr uint8_t kTerrainHideGame = 1;  // Terrain's flags: the game's own world goes out of sight and out of reach
constexpr uint8_t kPieceSolid = 1;       // a piece's flags: it has collision
// The game's own clothes on a body: rows of the game's table of items, at most one for each place of the body the game
// dresses (feet, legs, chest, hands, hood, head).
constexpr size_t kMaxOutfit = 6;
constexpr float kDefaultTagRange = 1500, kMaxTagRange = 10000;  // units of the game (cm)
constexpr uint32_t kDefaultTagColor = 0xF4ECD8;                 // 0xRRGGBB
inline bool IsGameName(std::string_view name) {
    if (name.empty() || name.size() > kMaxGameName) return false;
    for (const char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

// A face and body as the game's own character creator describes them: each value is a number the creator takes, up to
// `most`. Which numbers a body really has is the game's own matter (a server's gamemode offers only those); a client puts
// them into the game's own structure. Intensities are tenths (0 to 10); scarsFlipped is 0 or 1; voice counts from 0.
struct CreatorField {
    const char* name;
    uint8_t most;
};
constexpr CreatorField kCreatorFields[] = {
    {"age", 100},       {"skinColor", 63},       {"skinType", 63},   {"face", 63},          {"eyes", 63},
    {"nose", 63},       {"mouth", 63},           {"ears", 63},       {"iris", 63},          {"secondIris", 63},
    {"eyebrows", 63},   {"eyebrowsColor", 63},   {"hair", 63},       {"hairColor", 63},     {"beard", 63},
    {"beardColor", 63}, {"scars", 63},           {"scarsIntensity", 10},                    {"scarsFlipped", 1},
    {"moles", 63},      {"molesIntensity", 10},  {"freckles", 63},   {"frecklesIntensity", 10},
    {"eyeMakeup", 63},  {"eyeMakeupColor", 63},  {"eyeMakeupIntensity", 10},                {"lipsMakeup", 63},
    {"lipsMakeupColor", 63},                     {"lipsMakeupIntensity", 10},               {"voice", 15},
};
constexpr size_t kCreatorFieldCount = sizeof(kCreatorFields) / sizeof(kCreatorFields[0]);
constexpr uint8_t kMinCreatorAge = 18;  // the creator's youngest
struct CreatorLook {
    bool female = false;
    std::array<uint8_t, kCreatorFieldCount> values = {kMinCreatorAge};
    bool operator==(const CreatorLook& o) const { return female == o.female && values == o.values; }
    bool operator!=(const CreatorLook& o) const { return !(*this == o); }
};
inline bool IsCreatorLook(const CreatorLook& look) {
    for (size_t i = 0; i < kCreatorFieldCount; i++)
        if (look.values[i] > kCreatorFields[i].most) return false;
    return look.values[0] >= kMinCreatorAge;
}
// Where the preview's camera looks.
constexpr const char* kCreatorCameras[] = {"body", "head", "hair", "eyes", "nose", "mouth", "ears"};
constexpr uint8_t kCreatorCameraCount = sizeof(kCreatorCameras) / sizeof(kCreatorCameras[0]);

struct PlayerLook {
    bool dressed = false;  // false: an appearance was not said; the client shows its usual one
    bool female = false;
    std::array<uint8_t, kLookPartCount> parts = {kNoPart, kNoPart, kNoPart, kNoPart, kNoPart, kNoPart, kNoPart};
    bool created = false;  // the head is the creator's (`creator`), in place of the parts' head and hair
    CreatorLook creator;
    std::string held;  // what is in the hand: a row of the game's table of items; empty = nothing
    std::string carried;       // what is carried on the shoulder (a log): a row of the game's table of items; empty = nothing
    uint8_t carriedCount = 0;  // ... and how many of it, up to kMaxCarried; 0 when nothing is carried
    std::string activity;      // what it is seen doing (IsActivityKey, shared/activities.h); empty = it walks or stands
    // an animal of the game in place of a body (IsCreatureKey, shared/creatures.h), and whether it lies dead; empty = a
    // character. An animal has no clothes, nothing in hand or on the shoulder and does nothing of activities.h
    std::string creature;
    bool dead = false;
    // the animal (a creature key that can be ridden: Creature's rider animations) this character sits on, empty = none;
    // the animal itself is another figure of the server's, at the same place
    std::string mount;
    std::vector<std::string> worn;  // models worn over the body (IsWornPath), up to kMaxWorn; drawn in this order
    // outfitted: the body is dressed as the game dresses its own character, in the game's clothes of `outfit` (rows of its
    // table of items, up to kMaxOutfit) and bare where none is, in place of the villager modules' torso, legs, feet, hat
    // and neck. false: `outfit` is empty
    bool outfitted = false;
    std::vector<std::string> outfit;
    std::string tag;   // the words over the head; empty = none
    uint32_t tagColor = kDefaultTagColor;
    float tagRange = kDefaultTagRange;  // seen from no further than this

    bool SameBody(const PlayerLook& o) const {
        return creature == o.creature && dressed == o.dressed && female == o.female && parts == o.parts &&
               created == o.created && (!created || creator == o.creator) && outfitted == o.outfitted && outfit == o.outfit;
    }
    bool operator==(const PlayerLook& o) const {
        return SameBody(o) && held == o.held && carried == o.carried && carriedCount == o.carriedCount &&
               activity == o.activity && creature == o.creature && dead == o.dead && mount == o.mount && worn == o.worn &&
               tag == o.tag && tagColor == o.tagColor && tagRange == o.tagRange;
    }
    bool operator!=(const PlayerLook& o) const { return !(*this == o); }
};

constexpr size_t kMaxName = 24;
constexpr size_t kMaxText = 480;         // a reason for a refusal or a kick
constexpr size_t kMaxDocId = 220;        // "<resource>:<path>"
constexpr size_t kMaxAction = 64;
constexpr size_t kMaxUiValues = 64;      // form values in one UI event
constexpr size_t kMaxUiKey = 64;
constexpr size_t kMaxUiValue = 2048;
constexpr size_t kMaxUiData = 256 * 1024;  // JSON given to a document by the server
constexpr size_t kFileChunk = 16 * 1024;
constexpr size_t kSnapshotPerPacket = 32;  // 32 * 35 bytes stays below one datagram
constexpr uint32_t kMoveIntervalMs = 30;   // a client sends at most one movement state per this (about 30 a second)
constexpr size_t kMaxClientPacket = 64 * 1024;  // the largest message a server accepts
// The largest a server sends and a client accepts: a big map's file list is over 64 KB (ENet bounds both ways alike).
constexpr size_t kMaxServerPacket = 2 * 1024 * 1024;

enum class Msg : uint8_t {
    // client -> server
    Hello = 1,     // u32 magic, u16 protocol, str name, str clientVersion, str gameHash (SHA-256 of the game's exe, or "")
    Query,         // u32 magic: server info without joining (launcher)
    Move,          // u32 epoch (of the EnterWorld it belongs to), u32 seq, u32 senderMs (when measured, sender's clock), state
    FileRequest,   // u16 count, count * str hash
    AssetsReady,   // u32 manifestRevision
    UiEvent,       // str doc, str action, u16 count, count * (str key, str value)
    PolicyAck,     // u32 policyRevision, u16 count, count * str feature the client cannot switch
    Spawned,       // u32 epoch: the client is in the world as that EnterWorld asked
    Key,           // str key, u8 down: a key the server asked to hear about went down or up
    Interact,      // u32 object: the player wants to use that place of the world
    UseResource,   // str layer, f32 x, y, z: the player wants to use that tree, plant or stone of the game's world
    Placed,        // u8 confirmed, str row, f32 x, y, z, yaw, u8 across, u8 along: the end of a Placing: where the
                   // player wants the building to stand (the game's ghost allowed it there), or that they gave it up
                   // (zeros). A field: its least corner and its size in squares; for the rest the size is zero
    UseField,      // u32 field, u16 square: the player wants to work on that square of a field
    Swing,         // u8 phase (kSwingReady: the wind-up begins, kSwingRelease: the blow goes, kSwingStop: a feint, the
                   // wind-up lowered), u8 blow (Blow), i16 pitch (tenths of a degree, up positive: where a bow is aimed;
                   // clamped), i16 yaw (tenths of a degree, -1800..1800: where it is aimed, which on a horse is not the way the
                   // character faces; kAimAhead: the way it faces), i16 x3 (cm from the character's middle: where a bow holds
                   // its arrow, which it flies from when that is near the character; kNoArrowFrom first: not said): the player
                   // swings the weapon in its hand, the way its character faces when the blow lands; a ranged weapon is drawn
                   // by the wind-up and its arrow flies when it is let go
    Guard,         // u8 on, u8 side (Blow): the player holds its weapon up to block on that side, or lowers it

    // server -> client
    Welcome = 64,  // u16 id, u16 maxPlayers, str serverName
    Reject,        // u8 reason, str text
    Info,          // u16 protocol, u16 players, u16 maxPlayers, str serverName
    PlayerJoined,  // u16 id, str name
    PlayerLeft,    // u16 id
    Snapshot,      // u32 serverMs, u8 count, count * (u16 id, u32 senderMs, state)
    Manifest,      // u32 revision, u32 count, count * (str path, str hash, u32 size)
    FileData,      // str hash, u32 offset, u32 total, u16 length, bytes
    FileMissing,   // str hash
    UiShow,        // str doc, str assetPath, u8 modal, str dataJson
    UiHide,        // str doc
    UiData,        // str doc, str dataJson
    Policy,        // u32 revision, u16 count, count * str: the features of the game that are on; all others are off
    EnterWorld,    // u32 epoch, str map, u8 hasPlace, f32 x, y, z, yaw (zero without a place: where the game starts)
    Keys,          // u16 count, count * str: the keys the server wants to hear about; all others stay the player's own
    Correct,       // u32 epoch, f32 x, y, z, yaw: the movement was not accepted; the character goes back there, and
                   // movement counts again once it carries this epoch
    Life,          // u8 alive: the character died (it lies and cannot move), or lives again (before the EnterWorld that
                   // brings it back)
    ObjectAdd,     // u32 id, f32 x, y, z, f32 useRange, u8 fallback (used only when no other place is in reach), str label,
                    // str prompt (empty: it cannot be used): a place of the
                   // world to show, also again with new words
    ObjectRemove,  // u32 id
    Clock,         // u8 on, f32 secondsOfDay, f32 rate (game seconds in a real one): the world's time now; off: the
                   // player's game keeps its own. Then the calendar: u8 season (kNoSeason: the player's game keeps its
                   // own), u8 weather, u16 day (of the season, from 1), u16 year (from 1)
    PlayerLook,    // u16 id, look (Writer::Look): how that player looks now; sent when they are first seen, and again
                   // when it changes while they are seen
    Creator,       // u8 on; when on: u8 camera (a number in kCreatorCameras), creator look (Writer::Creator): the
                   // game's character creator's preview on this player's screen, with these choices
    ResourceKinds,  // u16 count, count * (str layer, str prompt, u16 reach): the layers of the game's resources the
                    // player may use, what the prompt says of each, and from how far (cm); all others are left alone
    Resources,      // u8 op (ResourceOp), u16 count, count * (str layer, i32 x, i32 y): trees, plants and stones taken
                    // out of the player's world, or put back
    Buildings,      // u8 op (BuildingOp), u16 count, count * (building: u32 id, and unless removed u8 furniture, str row,
                    // f32 x, y, z, yaw, u32 built (low), u32 built (high)): the server's buildings and furniture in the
                    // player's world
    Placing,        // u8 on, u8 flags (PlaceFlag), str row (empty when off): the player places a building or a piece of
                    // furniture of that kind, or marks out a field, with the game's ghost
    Fields,         // u8 op (BuildingOp), u8 count, count * (u32 id, and unless removed f32 x, y, z, u8 across, u8 along,
                    // across * along * (u8 state, u8 seed, u8 stage)): the server's fields in the player's world
    FieldPrompts,   // kFieldStates * str: what the interaction key does on a square in each state; empty: nothing
    Frozen,         // u8 on, u8 swing: the character is held where it stands (it may look about), or free again; held
                    // with swing, it works with the tool in its hand: the game's own swing, again and again
    Hand,           // str item: what the player's own character takes into its hand, a row of the game's table of
                    // items; empty: nothing any more
    Carry,          // str item, u8 count (up to kMaxCarried; 0 with an empty item): what the player's own character
                    // carries on its shoulder
    Wear,           // u8 count (up to kMaxWorn), count * str path (IsWornPath), then an outfit (u8 outfitted, u8 count up
                    // to kMaxOutfit, count * str row): what the player's own character wears; the models over its body
                    // (none: nothing any more) and the game's clothes it is dressed in (not outfitted: as the game
                    // leaves it)
    Armed,          // u8 on (1 melee, 2 ranged: a bow, 3 a bow with nothing to shoot: not drawn), u16 cooldownMs, u16 windupMs: the player's own character
                    // fights with what is in its hand:
                    // the left button held winds a blow up, let go it swings (Swing, no oftener than cooldownMs; the
                    // blow goes no sooner than windupMs after the wind-up began), the right one holds it up to block
                    // (Guard); the way the mouse went last chooses the direction of either
    PlayerSwing,    // u16 id, u8 phase (kSwingReady, kSwingRelease, kSwingStop: the wind-up was given up or broken),
                    // u8 blow (Blow): that player winds up, swings or stops
    Hurt,           // u8 blocked, f32 amount: the player's own character was hit (blocked: on its weapon); only a
                    // picture: what it took is the server's
    // the public server list: a program of its own (mdmp_list, shared/server_list.h), not a game server
    Announce,       // u32 magic, u16 protocol, u16 port: a server says it is there, at the address it speaks from and
                    // this port (to the list)
    Announced,      // u8 listed, str note: the list's answer, once it has asked the server itself
    ListQuery,      // u32 magic, u16 protocol: the servers, please (a launcher, to the list)
    ServerList,     // u16 count, count * (str host, u16 port, str name, u16 players, u16 maxPlayers, u16 protocol)
    // a game server again (after the list's: their numbers stay)
    PlayerGuard,    // u16 id, u8 on, u8 side (Blow): that player holds its weapon up to block on that side, or lowers it
    Arrow,          // u32 id, u16 shooter (wire id), f32 x, y, z, f32 vx, vy, vz: an arrow flew from there with that
                    // velocity (cm and cm/s); it falls as kArrowGravity pulls it, until ArrowEnd
    ArrowEnd,       // u32 id, u8 how (ArrowEnd: 0 lost, 1 stuck in the ground, 2 hit someone), f32 x, y, z: the arrow's end
    Ride,           // u8 on. Server -> client: the character sits on a horse (1) or does not any more (0): the client makes the
                    // game's horse and mounts it, or gets off and takes it away. Client -> server: only 0, the character got off
                    // (the game's own key, or the horse could not be made)
    Terrain,        // u8 flags (kTerrainHideGame), u16 count (up to kMaxTerrainPieces), count * (str path (IsWornPath),
                    // u8 flags (kPieceSolid)): the map's own terrain, models among the client files that stand in the
                    // world as they are; none: the game's own world (from the next time it is loaded). Before the
                    // EnterWorld it is for: the client stands the terrain up before it puts the character there
    TerrainEdit,    // u8 reset, u16 count (up to kTerrainEditsPerPacket), count * (u8 op, f32 x, y, radius, amount): brush
                    // strokes on the map's own terrain (terrain_brush.h), after its Terrain and in order; reset: the strokes
                    // before are gone
};

// Arrows (Arrow, ArrowEnd): the server flies them and the clients draw the same flight from the start and the velocity.
constexpr float kArrowGravity = 980.0f;   // cm/s^2
constexpr uint8_t kArrowLost = 0, kArrowStuck = 1, kArrowHit = 2;
constexpr float kMaxArrowSpeed = 12000.0f;  // cm/s
constexpr int16_t kMaxAimPitch = 900;       // tenths of a degree
constexpr int16_t kAimAhead = 32767;        // Swing's yaw: the way the character faces
constexpr int16_t kNoArrowFrom = 32767;     // Swing's first coordinate of the arrow's start: not said
using ArrowFrom = std::array<int16_t, 3>;   // Swing: cm from the character's middle
constexpr ArrowFrom kArrowFromNowhere{kNoArrowFrom, 0, 0};

// Fighting (Armed, Swing): a weapon's reach and the most it may be swung.
constexpr float kMaxWeaponReach = 500;      // cm
constexpr uint16_t kMinSwingMs = 200, kMaxSwingMs = 10000;
constexpr uint8_t kMaxSwingTargets = 8;
constexpr uint16_t kMaxWindupMs = 3000, kMaxStrikeMs = 1000;
// The four directions of a blow, as Mount & Blade has them: from the attacker's right, from its left, from above and a
// thrust. A block holds a side as its holder sees it: the same numbers, Right and Left as the blow comes at it (a blow
// from the attacker's right comes at the one in front of it from that one's left), Overhead above, Thrust below.
enum class Blow : uint8_t { Right = 0, Left, Overhead, Thrust };
constexpr uint8_t kBlows = 4;
constexpr const char* kBlowNames[kBlows] = {"right", "left", "overhead", "thrust"};
// the side a block holds to stop this blow
constexpr Blow GuardAgainst(Blow blow) {
    return blow == Blow::Right ? Blow::Left : blow == Blow::Left ? Blow::Right : blow;
}
constexpr uint8_t kSwingReady = 0, kSwingRelease = 1, kSwingStop = 2;
// Rows of the game's table of items that are bows: what is in the hand of someone who shoots
constexpr const char* kBowItems[] = {"Bow", "LongBow", "RecursiveBow"};
inline bool IsBowItem(std::string_view row) {
    for (const char* bow : kBowItems)
        if (row == bow) return true;
    return false;
}

// The world's calendar, as the game counts it: seasons from spring, the weather of the day as one of the season's day
// presets in the game, the day within the season and the year.
constexpr const char* kSeasons[] = {"spring", "summer", "autumn", "winter"};
constexpr uint8_t kNoSeason = 255;
constexpr uint8_t kMaxWeather = 15;
constexpr uint16_t kMaxCalendarDay = 1000, kMaxYear = 10000;
struct Calendar {
    uint8_t season = kNoSeason, weather = 0;
    uint16_t day = 1, year = 1;
    bool operator==(const Calendar& o) const { return season == o.season && weather == o.weather && day == o.day && year == o.year; }
};
inline bool IsCalendar(const Calendar& c) {
    if (c.season == kNoSeason) return true;
    return c.season < 4 && c.weather <= kMaxWeather && c.day >= 1 && c.day <= kMaxCalendarDay && c.year >= 1 &&
           c.year <= kMaxYear;
}

// What a Resources message does with the player's set of things taken out of the world.
enum class ResourceOp : uint8_t {
    Reset = 0,    // these are all of them now: what was taken before comes back first (more may follow with Take)
    Take = 1,     // these are taken out too
    Restore = 2,  // these come back
    Fell = 3,     // these are taken out too, and a tree among them falls before whoever is near, as in the game
};

// The game's resource layers are named by their classes in the game ("BP_ResourceFoliage_Pine_c_C"); a thing of one is
// named by its layer and its place, x and y in centimetres (its height changes as it is taken out).
constexpr size_t kMaxResourceLayer = 64;
constexpr size_t kMaxResourcePrompt = 64;
constexpr size_t kMaxResourceKinds = 128;
constexpr size_t kResourcesPerMessage = 400;     // in one Resources message
constexpr size_t kMaxTakenResources = 100000;    // the most things taken out of a server's world at once
constexpr uint16_t kMaxResourceReach = 1000;     // cm
constexpr float kMaxResourceCoordinate = 2.0e7f;  // cm: far beyond any map of the game
inline bool IsResourceLayer(std::string_view name) {
    if (name.empty() || name.size() > kMaxResourceLayer) return false;
    for (const char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

struct ResourceKind {
    std::string layer, prompt;
    uint16_t reach = 300;
    bool operator==(const ResourceKind& o) const { return layer == o.layer && prompt == o.prompt && reach == o.reach; }
};
struct ResourceRef {
    std::string layer;
    int32_t x = 0, y = 0;
    bool operator<(const ResourceRef& o) const {
        if (x != o.x) return x < o.x;
        if (y != o.y) return y < o.y;
        return layer < o.layer;
    }
    bool operator==(const ResourceRef& o) const { return x == o.x && y == o.y && layer == o.layer; }
};

// ---- buildings ----
// A building is one of the game's, named by its row in the game's table of buildings; a client builds it with the game's
// own class of that row. What is built of it: bit 0 the skeleton (the beams on the foundation), bit 1 + s the module in
// socket s of the game's building type (walls, roofs). The foundation is there from the start.
constexpr int kMaxBuildingSocket = 61;  // so the mask stays a positive 64-bit number everywhere
constexpr size_t kMaxBuildings = 4000;         // on a server at once, furniture among them
constexpr size_t kBuildingsPerMessage = 100;   // in one Buildings message
constexpr float kMaxPlaceDistance = 3000;      // cm: how far from the character a building may be placed
constexpr float kMaxPlaceHeight = 1500;        // ... and how far above or below it
enum class BuildingOp : uint8_t {
    Reset = 0,   // these are all of them now (more may follow with Set)
    Set = 1,     // these are new, or changed
    Remove = 2,  // these are gone
};
struct Building {
    uint32_t id = 0;
    std::string row;
    float x = 0, y = 0, z = 0, yaw = 0;
    uint64_t built = 0;
    // a piece of furniture instead: a row of the game's table of furniture, with no parts to be built
    bool furniture = false;
    bool operator==(const Building& o) const {
        return id == o.id && row == o.row && x == o.x && y == o.y && z == o.z && yaw == o.yaw && built == o.built &&
               furniture == o.furniture;
    }
};
// What is placed with the game's ghost (Placing). Without kPlaceFurniture and kPlaceField it is a building.
enum PlaceFlag : uint8_t {
    kPlaceFurniture = 1,
    kPlaceTerrainOnly = 2,  // furniture: the ghost may stand only on the terrain, as the game says of some pieces
    kPlaceField = 4,        // a field: the row is kFieldRow, and the answer says its size
};
constexpr uint8_t kPlaceFlags = kPlaceFurniture | kPlaceTerrainOnly | kPlaceField;
inline uint64_t SkeletonBit() { return 1; }
inline uint64_t SocketBit(int socket) { return socket >= 0 && socket <= kMaxBuildingSocket ? 2ull << socket : 0; }

// ---- fields ----
// A field is one of the game's: a rectangle along the world's axes of squares of 2 x 2 m, as the game makes them, with 4
// places for plants each. Its place is its corner with the least x and y; the square i along x and j along y has the
// number i * along + j and its middle at x + (i + 0.5) * kFieldSquare, y + (j + 0.5) * kFieldSquare. What is in a square
// is the game's own numbers: its state (FieldState), the seed (the game's ESeeds, 0 none) and the plants' stage
// (EPlantStage, 0 none).
constexpr const char* kFieldRow = "Field";  // the game's name of the category (DT_ListOfFields)
constexpr float kFieldSquare = 200;         // cm
// squares; the game gives a field made while it runs no squares when it is only one wide (2.7.0.5)
constexpr int kMinFieldSide = 2, kMaxFieldSide = 16;
// cm: the game puts a field on this grid, and finds all its squares only when its corner is on it already
constexpr float kFieldGrid = 50;
inline float OnFieldGrid(float v) { return std::round(v / kFieldGrid) * kFieldGrid; }
constexpr size_t kMaxFields = 500;          // on a server at once
constexpr size_t kMaxFieldSquaresAll = 20000;  // of all of them together
constexpr size_t kFieldsPerMessage = 16;    // in one Fields message
enum class FieldState : uint8_t { Uncleared = 0, Unploughed, Fertilized, Ploughed, Growing, Ready };
constexpr int kFieldStates = 6;
constexpr uint8_t kMaxSeed = 14, kMaxPlantStage = 127;
constexpr size_t kMaxFieldPrompt = 64;
constexpr float kFieldReach = 250;    // cm from the middle of a square: how near it can be worked on
constexpr float kFieldHeight = 1500;  // ... and how far above or below the field's corner: fields follow the ground
struct FieldSquare {
    uint8_t state = static_cast<uint8_t>(FieldState::Unploughed), seed = 0, stage = 0;
    bool operator==(const FieldSquare& o) const { return state == o.state && seed == o.seed && stage == o.stage; }
};
inline bool IsFieldSquare(const FieldSquare& s) {
    return s.state < kFieldStates && s.seed <= kMaxSeed && s.stage <= kMaxPlantStage;
}
struct Field {
    uint32_t id = 0;
    float x = 0, y = 0, z = 0;
    uint8_t across = 0, along = 0;  // squares along x and along y
    std::vector<FieldSquare> squares;
    bool operator==(const Field& o) const {
        return id == o.id && x == o.x && y == o.y && z == o.z && across == o.across && along == o.along &&
               squares == o.squares;
    }
};
inline bool IsFieldSize(int across, int along) {
    return across >= kMinFieldSide && across <= kMaxFieldSide && along >= kMinFieldSide && along <= kMaxFieldSide;
}
struct FieldMiddle {
    float x, y;
};
inline FieldMiddle SquareMiddle(const Field& f, int square) {
    return {f.x + (static_cast<float>(square / f.along) + 0.5f) * kFieldSquare,
            f.y + (static_cast<float>(square % f.along) + 0.5f) * kFieldSquare};
}
// the square of the field that place is in; -1: none
inline int SquareAt(const Field& f, float x, float y) {
    const float i = std::floor((x - f.x) / kFieldSquare), j = std::floor((y - f.y) / kFieldSquare);
    if (!(i >= 0 && i < f.across && j >= 0 && j < f.along)) return -1;
    return static_cast<int>(i) * f.along + static_cast<int>(j);
}

enum class RejectReason : uint8_t { BadVersion = 1, ServerFull, BadName, NameTaken, Kicked, Protocol, Refused };

constexpr uint8_t kMoveNotInWorld = 0x80;  // the player has no character now (menu, loading): others stop seeing them
constexpr uint8_t kMoveAttached = 0x01;    // on a mount or another carrier

struct MoveState {
    float x = 0, y = 0, z = 0;     // world units of the game (Unreal: centimetres)
    float vx = 0, vy = 0, vz = 0;
    float yaw = 0;                 // degrees
    uint8_t flags = 0;
};

// The game's clothes on a body: rows of its table of items, none twice, and none at all when the body is not dressed in
// them.
inline bool IsOutfit(bool outfitted, const std::vector<std::string>& outfit) {
    if (outfit.size() > kMaxOutfit || (!outfitted && !outfit.empty())) return false;
    for (size_t i = 0; i < outfit.size(); i++) {
        if (!IsGameName(outfit[i])) return false;
        for (size_t k = 0; k < i; k++)
            if (outfit[k] == outfit[i]) return false;
    }
    return true;
}

// What a look may hold: parts up to kMaxPart or none, a name of the game or nothing in the hand, a short tag without
// control characters, a colour of 24 bits and a range that is one.
inline bool IsLook(const PlayerLook& look) {
    for (const uint8_t part : look.parts)
        if (part > kMaxPart && part != kNoPart) return false;
    if (look.created && !IsCreatorLook(look.creator)) return false;
    if (!look.held.empty() && !IsGameName(look.held)) return false;
    if (look.carried.empty() != (look.carriedCount == 0) || look.carriedCount > kMaxCarried ||
        (!look.carried.empty() && !IsGameName(look.carried)))
        return false;
    if (!look.activity.empty() && !IsActivityKey(look.activity)) return false;
    if (!look.creature.empty() && !IsCreatureKey(look.creature)) return false;
    if (look.dead && look.creature.empty()) return false;
    if (!look.mount.empty()) {
        const Creature* under = FindCreature(look.mount);
        if (!under || !under->riderIdle || !look.creature.empty()) return false;
    }
    if (look.worn.size() > kMaxWorn) return false;
    for (const std::string& path : look.worn)
        if (!IsWornPath(path)) return false;
    if (!IsOutfit(look.outfitted, look.outfit)) return false;
    if (look.tag.size() > kMaxNameTag) return false;
    for (const unsigned char c : look.tag)
        if (c < 0x20 || c == 0x7F) return false;
    return look.tagColor <= 0xFFFFFF && std::isfinite(look.tagRange) && look.tagRange >= 0 && look.tagRange <= kMaxTagRange;
}

// What a building may be: a name of the game's table, a place on a map, a turn that is one, and no more than the parts a
// building has.
inline bool IsBuildingPlace(float x, float y, float z, float yaw) {
    for (const float v : {x, y, z})
        if (!std::isfinite(v) || std::fabs(v) > kMaxResourceCoordinate) return false;
    return std::isfinite(yaw) && std::fabs(yaw) <= 3600;
}
inline bool IsBuilding(const Building& b) {
    return IsGameName(b.row) && IsBuildingPlace(b.x, b.y, b.z, b.yaw) && b.built < (1ull << 63) &&
           (!b.furniture || !b.built);
}
// What a field may be: a place on a map, a size that is one and as many squares as it has, each one that can be.
inline bool IsField(const Field& f) {
    if (!IsBuildingPlace(f.x, f.y, f.z, 0) || !IsFieldSize(f.across, f.along) ||
        f.squares.size() != static_cast<size_t>(f.across) * f.along)
        return false;
    for (const FieldSquare& square : f.squares)
        if (!IsFieldSquare(square)) return false;
    return true;
}

inline bool IsFiniteState(const MoveState& s) {
    for (float v : {s.x, s.y, s.z, s.vx, s.vy, s.vz, s.yaw})
        if (!std::isfinite(v) || std::fabs(v) > 1.0e8f) return false;
    return true;
}

// Where a player is taken into the world (Msg::EnterWorld).
struct SpawnPlace {
    std::string map;        // a name from kMaps
    bool hasPlace = false;  // false: where the game itself starts a new character
    float x = 0, y = 0, z = 0, yaw = 0;
};
inline bool IsFinitePlace(const SpawnPlace& p) {
    for (float v : {p.x, p.y, p.z, p.yaw})
        if (!std::isfinite(v) || std::fabs(v) > 1.0e8f) return false;
    return true;
}

class Writer {
public:
    explicit Writer(Msg type) { U8(static_cast<uint8_t>(type)); }
    void U8(uint8_t v) { buf_.push_back(v); }
    void U16(uint16_t v) { U8(static_cast<uint8_t>(v)); U8(static_cast<uint8_t>(v >> 8)); }
    void U32(uint32_t v) { U16(static_cast<uint16_t>(v)); U16(static_cast<uint16_t>(v >> 16)); }
    void F32(float v) { uint32_t u; std::memcpy(&u, &v, 4); U32(u); }
    void Bytes(const void* p, size_t n) { const auto* b = static_cast<const uint8_t*>(p); buf_.insert(buf_.end(), b, b + n); }
    void Str(std::string_view s) { U32(static_cast<uint32_t>(s.size())); Bytes(s.data(), s.size()); }
    void State(const MoveState& s) { F32(s.x); F32(s.y); F32(s.z); F32(s.vx); F32(s.vy); F32(s.vz); F32(s.yaw); U8(s.flags); }
    // u8 female, kCreatorFieldCount * u8 value
    void Creator(const CreatorLook& look) {
        U8(look.female ? 1 : 0);
        for (const uint8_t value : look.values) U8(value);
    }
    // u8 flags (1 dressed, 2 female, 4 created, 8 dead), kLookPartCount * u8 part, a creator look when created, str held,
    // str carried, u8 carriedCount, str activity, str creature, str mount, u8 worn count, worn * str path, an outfit, str tag,
    // u32 tagColor, f32 tagRange
    void Look(const PlayerLook& look) {
        U8(static_cast<uint8_t>((look.dressed ? 1 : 0) | (look.female ? 2 : 0) | (look.created ? 4 : 0) |
                                (look.dead ? 8 : 0)));
        for (const uint8_t part : look.parts) U8(part);
        if (look.created) Creator(look.creator);
        Str(look.held);
        Str(look.carried);
        U8(look.carriedCount);
        Str(look.activity);
        Str(look.creature);
        Str(look.mount);
        Worn(look.worn);
        Outfit(look.outfitted, look.outfit);
        Str(look.tag);
        U32(look.tagColor);
        F32(look.tagRange);
    }
    // u8 count, count * str path
    void Worn(const std::vector<std::string>& worn) {
        U8(static_cast<uint8_t>(worn.size()));
        for (const std::string& path : worn) Str(path);
    }
    // u8 outfitted, u8 count, count * str row
    void Outfit(bool outfitted, const std::vector<std::string>& outfit) {
        U8(outfitted ? 1 : 0);
        U8(static_cast<uint8_t>(outfit.size()));
        for (const std::string& row : outfit) Str(row);
    }
    const std::vector<uint8_t>& Data() const { return buf_; }

private:
    std::vector<uint8_t> buf_;
};

// After the first failed read Ok() stays false and every later read returns zero / empty.
class Reader {
public:
    Reader(const uint8_t* data, size_t size) : p_(data), end_(data + size) {}
    bool Ok() const { return ok_; }
    bool Done() const { return ok_ && p_ == end_; }
    size_t Left() const { return static_cast<size_t>(end_ - p_); }
    uint8_t U8() { return Need(1) ? *p_++ : 0; }
    uint16_t U16() { const uint16_t a = U8(); return static_cast<uint16_t>(a | (U8() << 8)); }
    uint32_t U32() { const uint32_t a = U16(); return a | (static_cast<uint32_t>(U16()) << 16); }
    float F32() { const uint32_t u = U32(); float v; std::memcpy(&v, &u, 4); return v; }
    const uint8_t* Bytes(size_t n) {
        if (!Need(n)) return nullptr;
        const uint8_t* r = p_;
        p_ += n;
        return r;
    }
    std::string Str(size_t maxLength) {
        const uint32_t n = U32();
        if (n > maxLength) ok_ = false;
        const uint8_t* b = Bytes(n);
        return b ? std::string(reinterpret_cast<const char*>(b), n) : std::string();
    }
    MoveState State() {
        MoveState s;
        s.x = F32(); s.y = F32(); s.z = F32(); s.vx = F32(); s.vy = F32(); s.vz = F32(); s.yaw = F32(); s.flags = U8();
        return s;
    }
    // A creator look that is none (IsCreatorLook) spoils the read.
    CreatorLook Creator() {
        CreatorLook look;
        const uint8_t female = U8();
        look.female = female != 0;
        for (uint8_t& value : look.values) value = U8();
        if (female > 1 || !IsCreatorLook(look)) ok_ = false;
        return look;
    }
    // Up to kMaxWorn paths that are IsWornPath; anything else spoils the read.
    std::vector<std::string> Worn() {
        const uint8_t count = U8();
        if (count > kMaxWorn) ok_ = false;
        std::vector<std::string> worn;
        for (uint8_t i = 0; i < count && ok_; i++) {
            worn.push_back(Str(assets::kMaxPath));
            if (!IsWornPath(worn.back())) ok_ = false;
        }
        return ok_ ? worn : std::vector<std::string>{};
    }
    // An outfit that is none (IsOutfit) spoils the read.
    void Outfit(bool* outfitted, std::vector<std::string>* outfit) {
        const uint8_t flag = U8();
        const uint8_t count = U8();
        if (flag > 1 || count > kMaxOutfit) ok_ = false;
        std::vector<std::string> rows;
        for (uint8_t i = 0; i < count && ok_; i++) rows.push_back(Str(kMaxGameName));
        if (!ok_ || !IsOutfit(flag == 1, rows)) {
            ok_ = false;
            *outfitted = false;
            outfit->clear();
            return;
        }
        *outfitted = flag == 1;
        *outfit = std::move(rows);
    }
    // A look that is none (IsLook) spoils the read.
    PlayerLook Look() {
        PlayerLook look;
        const uint8_t flags = U8();
        look.dressed = (flags & 1) != 0;
        look.female = (flags & 2) != 0;
        look.created = (flags & 4) != 0;
        look.dead = (flags & 8) != 0;
        for (uint8_t& part : look.parts) part = U8();
        if (look.created) look.creator = Creator();
        look.held = Str(kMaxGameName);
        look.carried = Str(kMaxGameName);
        look.carriedCount = U8();
        look.activity = Str(kMaxActivity);
        look.creature = Str(kMaxCreature);
        look.mount = Str(kMaxCreature);
        look.worn = Worn();
        Outfit(&look.outfitted, &look.outfit);
        look.tag = Str(kMaxNameTag);
        look.tagColor = U32();
        look.tagRange = F32();
        if (flags > 15 || !IsLook(look)) ok_ = false;
        return look;
    }

private:
    bool Need(size_t n) {
        if (ok_ && n <= Left()) return true;
        ok_ = false;
        return false;
    }
    const uint8_t* p_;
    const uint8_t* end_;
    bool ok_ = true;
};

// A player name: 1..kMaxName bytes, no control characters, no leading / trailing space.
inline bool IsPlayerName(std::string_view name) {
    if (name.empty() || name.size() > kMaxName || name.front() == ' ' || name.back() == ' ') return false;
    for (unsigned char c : name)
        if (c < 0x20 || c == 0x7F) return false;
    return true;
}

// Text with control characters removed.
inline std::string CleanText(std::string_view text) {
    std::string out;
    for (unsigned char c : text)
        if (c >= 0x20 && c != 0x7F) out += static_cast<char>(c);
    return out;
}

}  // namespace mdmp
