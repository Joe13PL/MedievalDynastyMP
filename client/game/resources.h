// The game's resources in a multiplayer world (shared/protocol.h, ResourceKinds and Resources): what the server took
// out is moved far under the world (as the game itself does with what is taken; its picture and its collision go) and
// put back when the server says so; and which tree, plant or stone of the kinds the server named the player means by
// looking, for the prompt and the interaction key. The game's own gathering stays blocked: nothing of the game's counts
// is changed. The things are instances of the game's layers BP_MasterFoliage (docs/plan-v2.md, N6).
//
// Everything runs on the game thread.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../../shared/protocol.h"
#include "resource_index.h"
#include "unreal.h"

namespace mdmp::game {

class WorldResources {
public:
    using Log = std::function<void(const std::string&)>;
    struct Target {
        bool on = false;
        std::string layer, prompt;
        float x = 0, y = 0, z = 0;
    };
    // Every frame while the character is in a multiplayer world: brings the world to what `taken` says (a few at a
    // time), and, when `usable`, says what the player means by looking (looked for a few times a second).
    Target Tick(Unreal& unreal, const PlayerObjects& objects, const std::vector<ResourceKind>& kinds,
                const std::set<ResourceRef>& taken, uint32_t takenRevision, bool usable, const Log& log);
    // These of what is about to be taken were just felled: a tree among them that is near falls first, as in the game,
    // and lies for a few seconds.
    void Fall(const std::set<ResourceRef>& things) { falling_.insert(things.begin(), things.end()); }
    // The world is gone (or another): what was done to it went with it.
    void Forget();

private:
    struct Component {
        ObjectRef ref;
        uint16_t layer = 0;  // its number in layers_
        int32_t data = -1;   // the offset of its PerInstanceSMData
    };
    struct Layer {
        std::string name;
        bool indexed = false;
    };
    struct Moved {
        uint16_t component;
        int32_t index;
        std::vector<uint8_t> before;  // the engine's transform it had
    };
    bool FindLayers(Unreal& unreal, const Log& log);
    void Index(Unreal& unreal, const std::set<std::string>& wanted, const Log& log);
    bool CurrentPlace(Unreal& unreal, const Component& component, int32_t index, float* x, float* y, float* z) const;
    bool Move(Unreal& unreal, Moved& moved, bool out, const Log& log);
    void Apply(Unreal& unreal, const PlayerObjects& objects, const std::set<ResourceRef>& taken, uint32_t revision,
               const Log& log);
    // The game's falling tree in the place of that instance, which is still there. False: it is no such thing.
    bool Topple(Unreal& unreal, const PlayerObjects& objects, const ResourceSpot& spot, const Log& log);
    void ClearFallen(Unreal& unreal);
    bool Camera(Unreal& unreal, const PlayerObjects& objects, float* place, float* way);

    uintptr_t world_ = 0;
    bool searched_ = false;
    std::vector<Layer> layers_;
    std::vector<Component> components_;
    std::map<uint16_t, Function> reading_, writing_;  // layer -> GetInstanceTransform, UpdateInstanceTransform
    ResourceGrid grid_;                               // a spot's layer is its component's number here
    std::map<ResourceRef, std::vector<Moved>> out_;   // what this client has taken out, also nothing found of it
    std::vector<ResourceRef> toTake_, toRestore_;
    std::set<ResourceRef> falling_;
    struct Fallen {
        ObjectRef actor;
        uint64_t until;
    };
    std::vector<Fallen> fallen_;  // the falling trees made here, until they are taken away
    uint32_t revision_ = 0;
    Target target_;
    uint64_t nextPick_ = 0, nextCheck_ = 0;
    Function cameraPlace_, cameraWay_;
    bool cameraSought_ = false;
};

}  // namespace mdmp::game
