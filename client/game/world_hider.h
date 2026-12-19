// The game's own world out of sight and out of reach, for a map with a terrain of its own (docs/plan-v2.md, "Mapy z
// własnym terenem"). Every actor that the game's levels loaded (RF_WasLoaded) is hidden and loses its collision, apart
// from what lights and frames the picture (the sun, the sky's light, sky, fog, post process, reflections) and what
// runs the game (world settings, managers, the game mode, characters, controllers). The landscape's ground cannot be
// switched off and is destroyed, the collision of the foliage (trees, rocks, plants) is turned off, and the sounds of
// the hidden actors stop. The game also makes much of the valley at run time: the villages' furniture, piles, items.
// Of it only what is of the game's kinds is hidden (GameMade), at Start and later; what SetOurs names
// (players, the server's buildings and furniture, the map's terrain) is never touched. What the game's levels load later is hidden the same way: when the engine has more or fewer objects than at
// the last look by 2000 (a level loaded), and every minute anyway, all objects are looked over again, a slice each frame.
// The ground stays destroyed until the world is loaded again: Stop() only forgets, it does not bring the world back.
#pragma once
#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "unreal.h"

namespace mdmp::game {

class WorldHider {
public:
    using Log = std::function<void(const std::string&)>;
    // Hides the world of `world` (the UWorld the player is in) and keeps it hidden. All of Valley takes about 1 s of looking:
    // a few milliseconds of it a frame. True once all of it is hidden (call it each frame until then).
    bool Start(Unreal& unreal, uintptr_t world, const Log& log);
    void Stop();
    bool On() const { return world_ != 0 && first_ == 0; }
    // Every frame. Another world than at Start: stops.
    void Tick(Unreal& unreal, uintptr_t world, const Log& log);
    // Research (hooks.cfg, research builds only): do world.hide 0 (Start), do world.stop 0, do world.status 0 (what of
    // the levels is not hidden).
    void Order(Unreal& unreal, uintptr_t world, const std::string& name, const Log& log);

    // Our own actors, never hidden, nor what hangs on them or belongs to them (doors, squares): the client names them
    // (client/game/adapter.cpp: the map's terrain, the server's buildings, furniture and fields, of the game's classes).
    void SetOurs(std::function<bool(uintptr_t)> ours) { ours_ = std::move(ours); }

    // Whether an actor of this class stays: the picture or the game needs it.
    static bool Keeps(const std::string& cls);
    // Whether the game makes actors of this class at run time as part of its world (village furniture, items, piles).
    static bool GameMade(const std::string& cls);

private:
    enum class Kind : uint8_t { Other, Actor, Ground, Plants, Sound };
    enum Phase { kActors = 1, kParts = 2, kMade = 4 };  // kMade: also what was made at run time, of any kind (research)
    struct Pass {
        size_t actors = 0, kept = 0, made = 0, madeHidden = 0, hidden = 0, ground = 0, plants = 0, sounds = 0;
        ULONGLONG ms = 0;
    };
    bool Prepare(Unreal& unreal, const Log& log);
    Kind KindOf(Unreal& unreal, uintptr_t cls);
    void Look(Unreal& unreal, uintptr_t object, int phases, Pass& pass);
    bool Hide(Unreal& unreal, uintptr_t actor);
    bool Ours(Unreal& unreal, uintptr_t actor);  // SetOurs names it, or what it hangs on or belongs to
    std::string Line(const Pass& pass) const;

    uintptr_t world_ = 0;
    bool ready_ = false;
    Function hide_, collide_, solid_, destroy_;  // the last: ActorComponent.K2_DestroyComponent
    std::unordered_set<uintptr_t> hidden_, done_;  // actors hidden; components whose ground, collision or sound was taken
    std::unordered_map<uintptr_t, Kind> kinds_;     // class -> what its objects are to us
    std::unordered_map<uintptr_t, bool> keeps_;     // class of an actor -> it stays
    std::unordered_map<uintptr_t, bool> made_;      // class of an actor -> the game makes it at run time for its world
    std::function<bool(uintptr_t)> ours_;
    // the first look, spread over frames: 0 done (or never), else the phase it is in (kActors, then kParts)
    int first_ = 0;
    ULONGLONG firstMs_ = 0, firstLongest_ = 0, firstAt_ = 0;  // the last: when the last step of it was made
    // the look spread over frames
    bool looking_ = false;
    int32_t at_ = 0;    // the next place in the engine's array of objects
    int32_t seen_ = 0;  // the engine's number of objects when the last look began
    ULONGLONG nextCount_ = 0, nextLook_ = 0;
    Pass pass_;
    int frames_ = 0;  // of the look going on
    int looks_ = 0;  // the first looks are logged also when they find nothing: what one costs
};

}  // namespace mdmp::game
