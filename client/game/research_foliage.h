// Research (CMake -DMDMP_RESEARCH=ON only; docs/plan-v2.md, N6): the game's trees, rocks and plants. They are instances
// of the layers BP_MasterFoliage (and its kinds); here one is picked by where the camera looks, and taken out of the
// world (moved far under it, as the game does) or put back. hooks.cfg:
//     do foliage.pick 300       what the camera looks at, up to 300 cm: by the engine's line and by the instances' places
//     do foliage.hide 1         takes the picked one out of the world (0: puts it back)
//     do foliage.look 0         logs the camera's place and way
//     do foliage.fall 3000      the nearest tree within that many cm becomes the game's falling one
//                               (SpawnActorFromMasterFoliage)
//     do foliage.falls 0        logs the falling trees made: where and how they lie
//     do foliage.fell 0         takes them out of the world again
#pragma once
#ifdef MDMP_RESEARCH
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "unreal.h"

namespace mdmp::game {

class FoliageResearch {
public:
    struct Vector3 {
        float x, y, z;
    };
    using Log = std::function<void(const std::string&)>;
    void Order(Unreal& unreal, const PlayerObjects& objects, const std::string& name, const std::vector<int64_t>& arguments,
               const Log& log);

private:
    struct Layer {
        ObjectRef component;
        std::string className, id;
    };
    struct Picked {
        ObjectRef component;
        std::string className, id;
        int32_t index = -1;
        std::vector<uint8_t> before;  // the engine's transform it had (FTransform)
        bool hidden = false;
    };
    bool Prepare(Unreal& unreal, const Log& log);
    bool Camera(Unreal& unreal, const PlayerObjects& objects, Vector3* place, Vector3* way);
    void Pick(Unreal& unreal, const PlayerObjects& objects, float reach, const Log& log);
    void TraceLine(Unreal& unreal, const PlayerObjects& objects, const Vector3& from, const Vector3& to, const Log& log);
    void Hide(Unreal& unreal, bool hide, const Log& log);
    void Fall(Unreal& unreal, const PlayerObjects& objects, float reach, const Log& log);
    void Falls(Unreal& unreal, bool destroy, const Log& log);
    std::vector<ObjectRef> fallen_;

    std::vector<Layer> layers_;
    uintptr_t systemLibrary_ = 0, statics_ = 0;
    Function trace_, breakHit_, cameraPlace_, cameraWay_;
    uintptr_t world_ = 0;
    Picked picked_;
};

}  // namespace mdmp::game
#endif
