#include "riding.h"

#include <windows.h>

#include <cmath>
#include <vector>

namespace mdmp::game {
namespace {

struct Vec {
    float x, y, z;
};
struct Response {
    uint8_t status, custom, success;
};

constexpr const char* kHorse = "/Game/Blueprints/Animals/GroundAnimals/HusbandryAnimals/Horse/BP_Horse_Male";
constexpr const char* kMare = "/Game/Blueprints/Animals/GroundAnimals/HusbandryAnimals/Horse/BP_Horse_Female";
constexpr uint8_t kRidingInputMode = 2;  // the controller's InputMode while riding: its forward and back keys reach the mount
constexpr uint64_t kSettleMs = 400;      // the game's horse is let to start up before it is mounted
constexpr uint64_t kSeatMs = 300;        // ... and the mounting before the rider gets the controller back
constexpr uint64_t kLeaveMs = 1500;      // the dismounting is let to finish before the horse is taken away
constexpr uint64_t kRetryMs = 3000;
constexpr float kBeside = 300;           // cm, where the horse is made, in front of the character

uint64_t Now() { return GetTickCount64(); }

// A parameter of the call by the start of its name (the game's own have a number and an id after them) and its size.
template <class T>
void Put(Call& call, const Function& function, const char* prefix, const T& value) {
    for (const auto& [name, param] : function.params)
        if (name.rfind(prefix, 0) == 0 && param.size == static_cast<int32_t>(sizeof(T))) {
            call.Set(name.c_str(), value);
            return;
        }
}
template <class T>
T Take(Call& call, const Function& function, const char* prefix) {
    for (const auto& [name, param] : function.params)
        if (name.rfind(prefix, 0) == 0 && param.size == static_cast<int32_t>(sizeof(T))) return call.Get<T>(name.c_str());
    return T{};
}

bool Location(Unreal& unreal, uintptr_t actor, Vec* out) {
    const Function f = unreal.Describe(unreal.FindFunction(actor, "K2_GetActorLocation"));
    if (!f.object) return false;
    Call call(f);
    if (!unreal.Invoke(actor, call)) return false;
    *out = call.Get<Vec>("ReturnValue");
    return std::isfinite(out->x) && std::isfinite(out->y) && std::isfinite(out->z);
}

uintptr_t ControllerOf(Unreal& unreal, uintptr_t pawn) { return pawn ? unreal.Member(pawn, "Controller") : 0; }

}  // namespace

void Riding::Forget() {
    state_ = State::Off;
    want_ = false;
    gotOff_ = false;
    horse_ = {};
    rider_ = {};
    data_.Forget();
}

void Riding::Fail(Unreal& unreal, const char* why, const Log& log) {
    log(std::string("riding: ") + why + ": the character is told to be on foot");
    Remove(unreal, log);
    state_ = State::Off;
    want_ = false;
    gotOff_ = true;
    retryAfter_ = Now() + kRetryMs;
}

void Riding::Remove(Unreal& unreal, const Log& log) {
    viewTold_ = false;
    // the mounting switches the rider's movement off (the game's own end of the dismounting switches it on again, and it does
    // not run here): without this the character stands, looks around and does not walk
    if (rider_.object && unreal.Alive(rider_)) {
        if (const uintptr_t movement = unreal.Member(rider_.object, "CharacterMovement")) {
            const Function active = unreal.Describe(unreal.FindFunction(movement, "SetActive"));
            if (active.object) {
                Call call(active);
                call.Set("bNewActive", true).Set("bReset", false);
                unreal.Invoke(movement, call);
            }
            const Function tick = unreal.Describe(unreal.FindFunction(movement, "SetComponentTickEnabled"));
            if (tick.object) {
                Call call(tick);
                call.Set("bEnabled", true);
                unreal.Invoke(movement, call);
            }
            log("riding: the rider's movement is switched on");
        }
        // ... and its own camera back: the game's dismounting ends with this call, and without it the game thinks an action
        // camera is still in use and does not let the character go to the third person (the P key)
        const Function view = unreal.Describe(unreal.FindFunction(rider_.object, "Change Camera"));
        if (view.object) {
            Call call(view);
            call.Set("bUsePlayerCamera", true).Set("BlendTime", 0.0f);
            log(std::string("riding: the rider's own camera ") + (unreal.Invoke(rider_.object, call) ? "is back" : "was refused"));
        } else {
            log("riding: the rider has no camera change");
        }
    }
    if (horse_.object && unreal.Alive(horse_)) {
        const Function destroy = unreal.Describe(unreal.FindFunction(horse_.object, "K2_DestroyActor"));
        if (destroy.object) {
            Call call(destroy);
            unreal.Invoke(horse_.object, call);
        }
    }
    horse_ = {};
    rider_ = {};
}

bool Riding::Make(Unreal& unreal, FeatureSwitches& features, const LocalPlayer& player, const PlayerObjects&, const Log& log) {
    const auto managers = unreal.FindSubclassInstances("BP_AnimalsManager_C");
    if (managers.empty()) {
        log("riding: there is no animals manager in this world");
        return false;
    }
    const uintptr_t manager = managers.front();
    const Function spawn = unreal.Describe(unreal.FindFunction(manager, "SpawnHusbandryAnimal"));
    if (!spawn.object) {
        log("riding: the animals manager has no SpawnHusbandryAnimal");
        return false;
    }
    std::string why;
    if (!data_.Prepare(unreal, &why)) {
        log("riding: " + why);
        return false;
    }
    // the horse's classes have to be in memory: the manager resolves a soft class pointer only then
    data_.LoadClass(unreal, kHorse);
    data_.LoadClass(unreal, kMare);
    const uint64_t row = data_.MakeName(unreal, "Horse_Male");
    if (!row) {
        log("riding: the game's name of the horse cannot be made");
        return false;
    }
    // the game makes its farm animals at a building of the world: the nearest one is the horse's home
    uintptr_t home = 0;
    double best = 1e30;
    for (const uintptr_t building : unreal.FindSubclassInstances("BP_MasterBuilding_C")) {
        Vec at{};
        if (!Location(unreal, building, &at)) continue;
        const double d = std::pow(at.x - player.x, 2.0) + std::pow(at.y - player.y, 2.0);
        if (d < best) {
            best = d;
            home = building;
        }
    }
    if (!home) {
        log("riding: there is no building of the world for the horse's home");
        return false;
    }
    const float yaw = player.yaw * 3.14159265f / 180.0f, half = yaw / 2;
    struct Place {
        float rotation[4], translation[4], scale[4];
    };
    const Place place{{0, 0, std::sin(half), std::cos(half)},
                      {player.x + std::cos(yaw) * kBeside, player.y + std::sin(yaw) * kBeside, player.z, 0},
                      {1, 1, 1, 0}};
    Call call(spawn);
    Put(call, spawn, "Name", row);
    Put(call, spawn, "Ownership", static_cast<uint8_t>(1));
    Put(call, spawn, "UseTransform", false);  // true gives no horse: it is made at its home and moved after
    Put(call, spawn, "Home", static_cast<uintptr_t>(home));
    Put(call, spawn, "SpawnTransform", place);
    Put(call, spawn, "Save", false);
    Put(call, spawn, "RandomVariation", true);
    bool allowed = false;
    const bool known = unreal.GetBool(manager, "AllowSpawnAnimals", &allowed);
    if (known && !allowed) unreal.SetBool(manager, "AllowSpawnAnimals", true);
    features.Lend("animals", true);  // the block on the game's own animals is lifted for this one call
    const bool ran = unreal.Invoke(manager, call);
    features.Lend("animals", false);
    if (known && !allowed) unreal.SetBool(manager, "AllowSpawnAnimals", false);
    const uintptr_t actor = Take<uintptr_t>(call, spawn, "Actor");
    if (!ran || !Take<bool>(call, spawn, "Success") || !actor) {
        log(std::string("riding: the game made no horse (") + (ran ? "it said no" : "the call was refused") + ")");
        return false;
    }
    horse_ = unreal.Reference(actor);
    // beside the character
    const Function put = unreal.Describe(unreal.FindFunction(actor, "K2_SetActorLocation"));
    if (put.object) {
        Call move(put);
        move.Set("NewLocation", Vec{place.translation[0], place.translation[1], place.translation[2]});
        move.Set("bSweep", false);
        move.Set("bTeleport", true);
        unreal.Invoke(actor, move);
    }
    log("riding: the game's horse is made, " + std::to_string(static_cast<int>(std::sqrt(best))) + " cm from its home");
    return true;
}

bool Riding::Mount(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const uintptr_t controller = ControllerOf(unreal, objects.pawn);
    const Function mount = unreal.Describe(unreal.FindFunction(controller, "BeginMountingActor"));
    if (!controller || !mount.object) {
        log("riding: the controller has no BeginMountingActor");
        return false;
    }
    Call call(mount);
    call.Set("newMount", static_cast<uintptr_t>(horse_.object)).Set("linkedActor", uintptr_t{0});
    rider_ = unreal.Reference(objects.pawn);
    const bool ran = unreal.Invoke(controller, call);
    const Response response = call.Get<Response>("mountingResponse");
    log(std::string("riding: BeginMountingActor ") + (ran ? "ran" : "was refused") + ", success " + std::to_string(response.success));
    return ran && response.success;
}

// The mounting leaves the horse as the controller's pawn, without its rider and with its camera inside it.
void Riding::Seat(Unreal& unreal, uintptr_t rider, const Log& log) {
    const uintptr_t horse = horse_.object;
    // the horse's input event does nothing without its rider
    if (const int32_t at = unreal.PropertyOffset(horse, "PlayerReference"); at > 0) {
        const uint64_t value = rider;
        unreal.Write(horse + static_cast<uintptr_t>(at), &value, sizeof(value));
    }
    // its camera: from the rider's height, outside the horse
    const Function camera = unreal.Describe(unreal.FindFunction(horse, "UpdateMountCamera"));
    if (camera.object) {
        Call call(camera);
        call.Set("ViewMode", static_cast<uint8_t>(0)).Set("Force", true);
        unreal.Invoke(horse, call);
    }
    // the rider has the controller again (his camera, his arms); the controller still drives the horse
    const uintptr_t controller = unreal.Member(horse, "Controller");
    const Function possess = unreal.Describe(unreal.FindFunction(controller, "Possess"));
    if (controller && possess.object) {
        Call call(possess);
        call.Set("InPawn", static_cast<uintptr_t>(rider));
        unreal.Invoke(controller, call);
    }
    log("riding: the character sits on the horse");
}

void Riding::GetOff(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    const uintptr_t controller = ControllerOf(unreal, objects.pawn);
    const Function off = unreal.Describe(unreal.FindFunction(controller, "BeginDismountingActor"));
    if (controller && off.object) {
        Call call(off);
        const bool ran = unreal.Invoke(controller, call);
        log(std::string("riding: BeginDismountingActor ") + (ran ? "ran" : "was refused"));
        if (const int32_t at = unreal.PropertyOffset(controller, "InputMode"); at > 0) {
            const uint8_t normal = 0;
            unreal.Write(controller + static_cast<uintptr_t>(at), &normal, 1);
        }
    }
    state_ = State::Leaving;
    since_ = Now();
}

// The mounting leaves the horse as the view of the controller (its camera, 300 cm behind the rider when the P key asks for
// the third person and not back for the first person: the rider's own cameras are not the ones seen). The view goes back to the
// rider, whose own first and third person (the P key) are then the game's own, as on foot.
void Riding::KeepView(Unreal& unreal, uintptr_t controller, uintptr_t pawn, uint64_t now, const Log& log) {
    // On a horse the game does not turn the controller with the mouse: the mouse turns the horse's own camera (GetMountCameraRotation),
    // a world rotation that starts at the horse's heading. The rider's cameras and the blow direction follow the controller, so the
    // controller is made to look the same way (the horse itself is steered by A and D).
    struct Rotation {
        float pitch, yaw, roll;
    };
    if (unreal.Alive(horse_)) {
        const Function ask = unreal.Describe(unreal.FindFunction(horse_.object, "GetMountCameraRotation"));
        const Function set = unreal.Describe(unreal.FindFunction(controller, "SetControlRotation"));
        if (ask.object && set.object) {
            Call get(ask);
            if (unreal.Invoke(horse_.object, get)) {
                const Rotation look = get.Get<Rotation>("Rotation");
                if (std::isfinite(look.pitch) && std::isfinite(look.yaw)) {
                    Call turn(set);
                    turn.Set("NewRotation", look);
                    unreal.Invoke(controller, turn);
                }
            }
        }
    }
    if (now < viewCheck_) return;
    viewCheck_ = now + 200;
    const uintptr_t manager = unreal.Member(controller, "PlayerCameraManager");
    const int32_t at = manager ? unreal.PropertyOffset(manager, "ViewTarget") : -1;
    uint64_t target = 0;
    if (at <= 0 || !unreal.Read(manager + static_cast<uintptr_t>(at), &target, sizeof(target)) || target == pawn) return;
    const Function view = unreal.Describe(unreal.FindFunction(controller, "SetViewTargetWithBlend"));
    if (!view.object) return;
    Call call(view);
    call.Set("NewViewTarget", static_cast<uintptr_t>(pawn)).Set("BlendTime", 0.0f);
    if (unreal.Invoke(controller, call) && !viewTold_) log("riding: the view is the rider's own again");
    viewTold_ = true;
}

void Riding::Tick(Unreal& unreal, FeatureSwitches& features, const LocalPlayer& player, const PlayerObjects& objects, bool quiet,
                  const Log& log) {
    const uint64_t now = Now();
    switch (state_) {
    case State::Off: {
        if (!want_ || now < retryAfter_) return;
        if (!player.inWorld || player.attached || player.pawnClass != "BP_PlayerCharacter_C") {
            if (!player.inWorld) return;  // not in a world yet: it is tried again
            return Fail(unreal, "the character is not on foot", log);
        }
        if (!Make(unreal, features, player, objects, log)) return Fail(unreal, "no horse", log);
        state_ = State::Made;
        since_ = now;
        return;
    }
    case State::Made: {
        if (!unreal.Alive(horse_)) return Fail(unreal, "the horse is gone", log);
        if (now - since_ < kSettleMs) return;
        if (!Mount(unreal, objects, log)) return Fail(unreal, "the horse cannot be mounted", log);
        state_ = State::Mounted;
        since_ = now;
        return;
    }
    case State::Mounted: {
        if (!unreal.Alive(horse_) || !unreal.Alive(rider_)) return Fail(unreal, "the horse or the rider is gone", log);
        if (now - since_ < kSeatMs) return;
        Seat(unreal, rider_.object, log);
        state_ = State::Riding;
        since_ = now;
        return;
    }
    case State::Riding: {
        if (!want_) return GetOff(unreal, objects, log);
        // the game's own key to get off (X, its DismountAction): its input does not reach the rider (the controller drives the
        // horse from the rider), so the key is read here and the server is asked, which answers with the getting off
        const bool pressed = quiet && (GetAsyncKeyState('X') & 0x8000) != 0 && GetForegroundWindow() != nullptr;
        DWORD process = 0;
        if (pressed) GetWindowThreadProcessId(GetForegroundWindow(), &process);
        const bool down = pressed && process == GetCurrentProcessId();
        if (down && !keyDown_ && now - since_ > 1000) {
            log("riding: the dismount key was pressed");
            gotOff_ = true;
        }
        keyDown_ = down;
        const bool here = unreal.Alive(horse_) && unreal.Alive(rider_);
        const uintptr_t controller = here ? ControllerOf(unreal, objects.pawn) : 0;
        const uintptr_t component = controller ? unreal.Member(controller, "riderController") : 0;
        const uintptr_t mount = component ? unreal.Member(component, "mountActor") : 0;
        if (!here || !controller || (mount != horse_.object && now - since_ > 1000)) {
            // the game's own key got the character off, or the horse is gone
            log("riding: the character is off its horse");
            Remove(unreal, log);
            state_ = State::Off;
            gotOff_ = true;
            want_ = false;
            return;
        }
        if (objects.pawn != rider_.object) {  // the controller has to be the rider's
            const Function possess = unreal.Describe(unreal.FindFunction(controller, "Possess"));
            if (possess.object && now - since_ > 1000) {
                Call call(possess);
                call.Set("InPawn", static_cast<uintptr_t>(rider_.object));
                unreal.Invoke(controller, call);
                since_ = now;
            }
            return;
        }
        // the game puts the input mode back when the controller changes its pawn: the riding mode is kept
        if (quiet) {
            if (const int32_t at = unreal.PropertyOffset(controller, "InputMode"); at > 0) {
                uint8_t mode = 0;
                if (unreal.Read(controller + static_cast<uintptr_t>(at), &mode, 1) && mode != kRidingInputMode)
                    unreal.Write(controller + static_cast<uintptr_t>(at), &kRidingInputMode, 1);
            }
        }
        KeepView(unreal, controller, rider_.object, now, log);
        // ... and the horse keeps its rider
        if (const int32_t at = unreal.PropertyOffset(horse_.object, "PlayerReference"); at > 0 && !unreal.Member(horse_.object, "PlayerReference")) {
            const uint64_t value = rider_.object;
            unreal.Write(horse_.object + static_cast<uintptr_t>(at), &value, sizeof(value));
        }
        return;
    }
    case State::Leaving: {
        if (now - since_ < kLeaveMs) return;
        Remove(unreal, log);
        state_ = State::Off;
        return;
    }
    }
}

}  // namespace mdmp::game
