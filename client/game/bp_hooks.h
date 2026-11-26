// Watching and blocking the game's Blueprint functions, however they are called (keyboard, menu, timers, other Blueprints).
//
// Blueprint functions are bytecode that the engine's VM runs one instruction at a time through a table of 256 handlers
// (GNatives). We give an unused instruction number our own handler and put that number in place of the FIRST byte of a
// function. Our handler then either
//   - lets it run: calls the handler of the byte it replaced, which is exactly what the VM would have done, or
//   - blocks it: points the VM at a tiny "return" program of our own; the function's body never runs, results stay empty.
// Only data changes (one table slot, one byte per function); no machine code is patched. Everything is checked with a call
// of our own before it is used, and put back before the DLL leaves.
//
// All methods run on the game thread. The handler may run on any thread.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "unreal.h"

namespace mdmp::game {

class BlueprintHooks {
public:
    // Collect: lets it run and remembers on which object, without logging. BlockAndCollect: blocks, logs and remembers.
    enum class Mode { Watch, Block, Collect, BlockAndCollect };
    using Log = std::function<void(const std::string&)>;

    // Finds the VM's table, takes a free instruction number and proves on a parameterless Blueprint function of
    // `testObject` that our handler is reached, reads the VM's frame correctly and can hand an instruction on to the VM.
    // For the test the first four bytes of that function are replaced, so NONE OF ITS OWN CODE RUNS.
    // False: nothing stays changed and nothing will be patched.
    bool Prepare(Unreal& unreal, uintptr_t testObject, std::string* why);
    bool Ready() const { return ready_; }
    // `when` (for Mode::Block): the function is blocked only while it is true, and runs as usual otherwise; only blocked
    // calls are counted. It must live as long as the patch. nullptr = always.
    bool Patch(Unreal& unreal, uintptr_t function, Mode mode, const std::string& label, std::string* why,
               const std::atomic<bool>* when = nullptr);
    // True when the function is patched to be blocked, and is blocked right now (checked in the game's memory).
    bool Blocks(Unreal& unreal, uintptr_t function) const;
    // Forgets the patches that are no longer in place (the game unloaded the function or loaded its script anew) and
    // returns their labels: whatever they did has to be done again.
    std::vector<std::string> DropStale(Unreal& unreal);
    // Puts every function back (those the game has unloaded meanwhile are only forgotten).
    void RestorePatches(Unreal& unreal, const Log& log);
    // RestorePatches and the table slot. False = something still points into the DLL: it must stay loaded.
    bool Remove(Unreal& unreal, const Log& log);
    // (object, label) of the calls to Collect functions since the last time.
    std::vector<std::pair<uintptr_t, std::string>> TakeCollected();
    // Logs the calls seen since the last report.
    void Report(const Log& log);

private:
    uintptr_t table_ = 0;     // GNatives
    uintptr_t previous_ = 0;  // what our slot held
    bool ready_ = false;
};

}  // namespace mdmp::game
