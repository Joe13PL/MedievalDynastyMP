// Research (CMake -DMDMP_RESEARCH=ON only; docs/plan-v2.md, N12): the shape of the map, for the server that moves NPCs and
// has no terrain of its own. Lines are traced straight down on a grid, and each cell keeps what the game answers: the
// ground (the game's trace type "Landscape"), the first thing the ordinary line meets (a building, a tree, water ...)
// and whether the game's navigation mesh has the place (the very data its own NPCs find their paths with). hooks.cfg:
//     do terrain.probe 0                       logs what lines traced down from the player's place meet, and the navigation
//     do terrain.scan x0 y0 x1 y1 step         traces the rectangle (cm) with that step (cm); progress goes to the log
//     do terrain.grounds 0                     logs the landscape's material and the ground textures the game has loaded
//     do terrain.stop 0                        stops a scan, keeping what was read
//     do terrain.save 0                        writes what was read (a scan that ends does it by itself)
// The result is dist\client\terrain_<map>.bin; tools/terrain_view.py reads it (a picture and the numbers).
#pragma once
#ifdef MDMP_RESEARCH
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "unreal.h"

namespace mdmp::game {

class TerrainResearch {
public:
    using Log = std::function<void(const std::string&)>;
    void Order(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const std::string& name,
               const std::vector<int64_t>& arguments, const Log& log);
    void Tick(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log);

private:
    struct Vector3 {
        float x, y, z;
    };
    struct Seen {  // what one cell holds
        int32_t ground, top, nav;
        uint8_t kind;
    };
    bool Prepare(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    // One column: false when the engine refused a call.
    bool Column(Unreal& unreal, const PlayerObjects& objects, float x, float y, Seen* out);
    bool Trace(Unreal& unreal, const PlayerObjects& objects, const Vector3& from, const Vector3& to, uint8_t channel, Vector3* point,
               std::string* what);
    uint8_t Kind(const std::string& what);
    void Probe(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log);
    static void Grounds(Unreal& unreal, const Log& log);
    void Save(const std::string& world, const Log& log);

    uintptr_t library_ = 0, statics_ = 0, navigation_ = 0;
    Function trace_, breakHit_, project_;
    uintptr_t preparedFor_ = 0;
    struct Job {
        bool on = false;
        int32_t x0 = 0, y0 = 0, step = 500, width = 0, height = 0;
        int64_t next = 0;
        uint64_t started = 0;
        uint64_t lastReport = 0;
        std::string world;
        std::vector<Seen> cells;
    } job_;
    std::vector<std::string> kinds_;  // "actor class | component class", by the number a cell keeps
    std::map<std::string, uint8_t> kindOf_;
    int64_t navTried_ = 0, navHits_ = 0;  // no navigation found in 3000 tries: it is not asked any more
    float topZ_ = 60000, bottomZ_ = -30000;
};

}  // namespace mdmp::game
#endif
