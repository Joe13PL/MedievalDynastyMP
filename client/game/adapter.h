// The game thread's side of the client: once a frame it takes the network thread's commands (client/game/commands.h),
// keeps the multiplayer rules and the server's ones in place, takes the game where the server asks (client/game/entry.h),
// and shows the other players. Everything here runs on the game thread, apart from the atomics.
#pragma once
#include <array>
#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "../core/interpolation.h"
#include "avatars.h"
#include "buildings.h"
#include "commands.h"
#include "creator.h"
#include "entry.h"
#include "features.h"
#include "fields.h"
#include "game_rules.h"
#include "game_ui.h"
#include "marks.h"
#include "player_control.h"
#include "research_foliage.h"
#include "research_terrain.h"
#include "research_building.h"
#include "research_field.h"
#include "research_furniture.h"
#include "research_season.h"
#include "research_tools.h"
#include "riding.h"
#include "map_terrain.h"
#include "world_hider.h"
#include "resources.h"
#include "unreal.h"

namespace mdmp::game {

// What the network and game threads share. The queues keep themselves; everything else is guarded by `mutex`.
struct Link {
    BoundedQueue<Command> commands;  // network -> game
    BoundedQueue<Report> reports;    // game -> network
    std::mutex mutex;
    std::map<uint16_t, Track> remotes;  // network -> game: where the other players are, the latest news only
    std::map<uint16_t, PlayerLook> looks;  // network -> game: how they look, for those the server has said it of
    // network -> game: where the server's models of clothes lie in the cache (asset path -> file); the revision grows
    // with every new list
    std::map<std::string, std::filesystem::path> files;
    uint32_t filesRevision = 0;
    LocalPlayer local;                  // game -> network: where the local player is
    double localTime = 0;               // when the game thread read it
    bool localFresh = false;
    std::map<uint32_t, Mark> marks;     // network -> game: the places of the world the server has told of
    struct WorldTime {
        bool on = false;
        double seconds = 0, rate = 0;  // the time of day when it was told, and how it goes on
        double toldMs = 0;
        Calendar date;                 // the season, weather, day and year; season kNoSeason: the game's own
    } time;                             // network -> game
    std::atomic<uint32_t> useTarget{0};  // game -> network: the place the interaction key is about now; 0 = none
    // game -> network: the direction the mouse went last (Blow): of the next blow, or the side of the next block
    std::atomic<uint8_t> blow{static_cast<uint8_t>(Blow::Right)};
    // game -> network: where the view looks up (positive) or down, tenths of a degree: where a bow is aimed
    std::atomic<int16_t> pitch{0};
    std::atomic<int16_t> aimYaw{kAimAhead};  // and which way, tenths of a degree (kAimAhead: not read yet)
    // where the drawn bow holds its arrow, cm from the character's middle: three i16, the first in the low bits
    // (kNoArrowFrom there: no arrow is drawn)
    std::atomic<uint64_t> arrowFrom{static_cast<uint64_t>(kNoArrowFrom)};
    // network -> game: the game's resources the player may use, and what is out of the world; the revision grows with
    // every change of `taken`
    std::vector<ResourceKind> resourceKinds;
    std::set<ResourceRef> taken;
    std::set<ResourceRef> falling;  // of those, the ones just felled, until the game thread has seen them
    uint32_t takenRevision = 0;
    // game -> network: the tree, plant or stone the key is about when no place is (guarded by `mutex`)
    WorldResources::Target resourceTarget;
    // network -> game: the server's buildings (guarded by `mutex`); the revision grows with every change
    std::map<uint32_t, Building> buildings;
    uint32_t buildingsRevision = 0;
    PlaceKeys placeKeys;                  // network -> game: pressed while placing (guarded by `mutex`)
    // network -> game: the server's fields and what the key says on their squares, by a square's state (guarded by
    // `mutex`); the revision grows with every change of the fields
    std::map<uint32_t, Field> fields;
    uint32_t fieldsRevision = 0;
    std::array<std::string, kFieldStates> fieldPrompts;
    // game -> network: the square of a field the key is about when no place is (guarded by `mutex`)
    WorldFields::Target fieldTarget;
    std::atomic<bool> placing{false};     // game -> network: a ghost is being placed
    std::vector<Rule> hooks;            // network -> game: hooks.cfg (research builds)
    bool hooksChanged = false;
};

class Adapter {
public:
    using Log = std::function<void(const std::string&)>;
    Adapter(Unreal& unreal, Avatars& avatars, GameRules& rules, PlayerControl& control, FeatureSwitches& features,
            GameUi& windows, bool canSpawn, Link& link, Log log);

    void Tick();  // once a frame

    // ---- from any thread ----
    std::atomic<bool> removing{false};          // asked to take everything out (before a multiplayer world only)
    std::atomic<bool> removed{false};
    std::atomic<bool> refused{false};           // asked to remove, but latched
    std::atomic<bool> hooksGone{false};
    std::atomic<bool> latched{false};           // the game entered a multiplayer world: the rules stay until it is closed
    std::atomic<bool> protectionFailed{false};
    const std::string& Failure() const { return failure_; }  // written once, before protectionFailed is set

private:
    void TakeCommands();
    void Latch(const char* why);
    void CheckProtection();
    void ControlPlayer(const LocalPlayer& player, const PlayerObjects& objects);
    void Travel(const LocalPlayer& player, const PlayerObjects& objects, ULONGLONG now, bool groundReady);
    // The map's own terrain: its pieces stand first, then the game's world is hidden; true when the character may be put
    // in the world (nothing of the terrain is still to come)
    bool KeepTerrain(const LocalPlayer& player, const PlayerObjects& objects);
    void Correct(const LocalPlayer& player, const PlayerObjects& objects);
    // what the network sends next is measured after this, not the place from before a jump
    void DropMeasurement();
    void Join(const std::string& map, const PlayerObjects& objects);
    // The marks over places of the world, the names over the others' heads, and the server's time in the game.
    void ShowWorld(const LocalPlayer& player, const PlayerObjects& objects, const std::map<uint16_t, Remote>& others);
    // The names of the others who are shown, and whether the camera sees them (asked a few times a second).
    std::vector<NameTag> Names(const LocalPlayer& player, const PlayerObjects& objects,
                               const std::map<uint16_t, Remote>& others);
    struct Sight {
        ULONGLONG asked = 0;
        bool seen = false;
    };
    std::map<uint16_t, Sight> sight_;
    void HideMarks();
    void ShowBlows(bool shown);  // the compass of the blows (own_windows.h)
    void ShowSight(bool shown);  // the sight of a drawn bow
    WorldBuildings worldBuildings_;
    std::string placeRow_;  // what the server asks the player to place
    uint8_t placeFlags_ = 0;  // ... and what it is (PlaceFlag)
    uint32_t placeRequest_ = 0;
    void Buildings(const LocalPlayer& player, const PlayerObjects& objects);
    void AimBow(const LocalPlayer& player);
    void Answered(const PlaceAnswer& answer);  // a placing's end, to the server
    WorldFields worldFields_;
    WorldFields::Target fieldTarget_;
    void Fields(const LocalPlayer& player, const PlayerObjects& objects, const std::string& row, const PlaceKeys& keys);
    WorldResources resources_;
    WorldResources::Target resourceTarget_;
    void Resources(const PlayerObjects& objects);
    uint16_t ownHorse_ = 0;  // the server's horse under the rider of the game's horse (not drawn to him)
    Riding riding_;  // the game's own horse the server says the character rides
    bool alive_ = true;
    bool marksShown_ = false;
    bool blowsShown_ = false;
    bool sightShown_ = false;
    std::string blowsData_;
    std::string marksData_;

    Unreal& unreal_;
    Avatars& avatars_;
    GameRules& rules_;
    PlayerControl& control_;
#ifdef MDMP_RESEARCH
    FoliageResearch foliage_;
    TerrainResearch terrain_;
    ToolsResearch tools_;
    BuildingResearch buildings_;
    FurnitureResearch furniture_;
    FieldResearch field_;
#endif
    FeatureSwitches& features_;
    GameUi& windows_;
    const bool canSpawn_;
    Link& link_;
    Log log_;
    Entry entry_;
    CreatorPreview creator_;
    WorldHider hider_;  // a map with a terrain of its own: the game's world out of sight (client/game/world_hider.h)
    MapTerrain mapTerrain_;  // ... and the terrain itself (client/game/map_terrain.h)
    std::set<std::string> serverFeatures_;  // as the server said them last
    bool terrainHides_ = false;             // the server's terrain hides the game's world
    void ApplyFeatures();
    std::optional<Command> correction_;  // the latest the server sent, until the character is put back
    std::string failure_;
    uint32_t filesSeen_ = 0;
    std::string lastWhere_;
    uintptr_t world_ = 0;
    ULONGLONG worldSince_ = 0;
    bool welcomed_ = false;

#ifdef MDMP_RESEARCH
    // "do player.mark x y z": a ring from our own RmlUi on that place, moved every frame by the game's projection (0 0 0
    // takes it away). With "do player.sway" a screenshot shows how far the ring lags behind the turning view.
    void ShowMarker(const std::vector<int64_t>& a);
    void FollowMarker(const PlayerObjects& objects);
    std::array<float, 3> mark_{};
    bool marking_ = false, markLogged_ = false;
    int markFrames_ = 0;
    float swaySpeed_ = 0, swayPitch_ = 0, swayYaw_ = 0;
    ULONGLONG swaySince_ = 0;
#endif
};

}  // namespace mdmp::game
