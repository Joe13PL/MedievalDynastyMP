// Riding with the game's own horse. The server says the character sits on a horse (Ride); the client makes the game's
// horse (the animals manager's SpawnHusbandryAnimal, a real building of the world as its home), mounts it with the
// plugin's own way (the controller's BeginMountingActor), gives the horse the rider (its PlayerReference, without which
// its input event does nothing) and the mount camera, and gives the controller back to the rider. From then on the game
// does the rest: the keys reach the horse through the controller's riding input mode (2), the rider's own camera and
// arms stay, and the character is attached to the horse, so the position the client reports is the horse's. Getting off
// is the same the other way round; the horse goes with it. Game thread only. docs/plan-v2.md, "Jazda z gry".
#pragma once
#include <cstdint>
#include <functional>
#include <string>

#include "features.h"
#include "game_data.h"
#include "unreal.h"

namespace mdmp::game {

class Riding {
public:
    using Log = std::function<void(const std::string&)>;

    // The server's word: the character rides, or does not any more.
    void Want(bool on) { want_ = on; }
    bool Wanted() const { return want_; }
    // Once a frame, in a world. `quiet`: no window of the server or screen of the game has the input.
    void Tick(Unreal& unreal, FeatureSwitches& features, const LocalPlayer& player, const PlayerObjects& objects, bool quiet,
              const Log& log);
    // True once when the character is off its horse though the server thinks it rides (the game's own key, or the horse
    // could not be made): the server is told.
    bool TakeGotOff() { return gotOff_ ? !(gotOff_ = false) : false; }
    // A world was left, or the server is gone: nothing of the game is touched.
    void Forget();
    bool Active() const { return state_ != State::Off; }

private:
    enum class State { Off, Made, Mounted, Riding, Leaving };
    bool Make(Unreal& unreal, FeatureSwitches& features, const LocalPlayer& player, const PlayerObjects& objects, const Log& log);
    bool Mount(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void Seat(Unreal& unreal, uintptr_t rider, const Log& log);
    void GetOff(Unreal& unreal, const PlayerObjects& objects, const Log& log);
    void Remove(Unreal& unreal, const Log& log);
    void KeepView(Unreal& unreal, uintptr_t controller, uintptr_t pawn, uint64_t now, const Log& log);
    uint64_t viewCheck_ = 0;
    bool viewTold_ = false;
    void Fail(Unreal& unreal, const char* why, const Log& log);

    GameData data_;
    State state_ = State::Off;
    bool want_ = false;
    bool gotOff_ = false;
    bool keyDown_ = false;  // the game's dismount key (X) was down last tick
    ObjectRef horse_, rider_;
    uint64_t since_ = 0;       // when the state began (ms)
    uint64_t retryAfter_ = 0;  // a horse that could not be made is not tried again at once
};

}  // namespace mdmp::game
