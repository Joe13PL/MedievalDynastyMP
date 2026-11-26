#include "bp_hooks.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>

namespace mdmp::game {

namespace {
// UE 4.27, 64-bit
constexpr uintptr_t kStructScript = 0x60;    // UStruct::Script (TArray<uint8>: data, num, max)
constexpr uintptr_t kFunctionFlags = 0xB0;   // UFunction::FunctionFlags
constexpr uint32_t kFuncNative = 0x400;
constexpr uintptr_t kFrameNode = 0x10;       // FFrame::Node (after the FOutputDevice base)
constexpr uintptr_t kFrameCode = 0x20;       // FFrame::Code
constexpr uint8_t kExReturn = 0x04, kExNothing = 0x0B, kExEndOfScript = 0x53;
constexpr uint8_t kOurInstruction = 0xFD;    // checked to be unused before we take it
constexpr size_t kMaxPatches = 128;

using Instruction = void (*)(void* context, uint8_t* frame, void* result);

// "return nothing": where the VM is sent when a call is blocked
const uint8_t kReturnNow[] = {kExReturn, kExNothing, kExEndOfScript};

struct Slot {
    std::atomic<uint8_t*> script{nullptr};  // set last when a slot is filled, cleared first when it is emptied
    uint8_t original = 0;
    std::atomic<bool> block{false};
    std::atomic<const std::atomic<bool>*> when{nullptr};  // block only while this says so
    std::atomic<bool> collect{false};
    std::atomic<uint64_t> calls{0};
    uint64_t reported = 0;  // calls already in the log
    int lines = 0;          // lines written about them
    uint64_t lineAt = 0;    // ... and when the last one was
    ObjectRef function;
    int32_t length = 0;
    std::string label;
    std::vector<uint8_t> copy;  // the untouched script
};

std::array<Slot, kMaxPatches> g_slots;
constexpr int kLinesAtOnce = 5;
constexpr uint64_t kSumUpEveryMs = 60000;
std::mutex g_collectedMutex;
std::vector<std::pair<uintptr_t, size_t>> g_collected;  // (object, slot)
constexpr size_t kMaxCollected = 64;
Instruction* g_table = nullptr;

// the self-test: records what the handler saw, touches nothing
std::atomic<bool> g_testing{false};
std::atomic<uintptr_t> g_testNode{0}, g_testCode{0};

void OurInstruction(void* context, uint8_t* frame, void* result) {
    uint8_t* code = nullptr;
    std::memcpy(&code, frame + kFrameCode, sizeof(code));  // already past our byte
    if (g_testing) {
        // the bytes after ours are "return nothing": the function ends whatever we know about the frame
        uintptr_t node = 0;
        std::memcpy(&node, frame + kFrameNode, sizeof(node));
        g_testNode = node;
        g_testCode = reinterpret_cast<uintptr_t>(code);
        return;
    }
    for (Slot& slot : g_slots) {
        uint8_t* script = slot.script.load(std::memory_order_acquire);
        if (!script || script + 1 != code) continue;
        const std::atomic<bool>* when = slot.when.load(std::memory_order_acquire);
        const bool blocked = slot.block && (!when || when->load(std::memory_order_relaxed));
        if (!when || blocked) slot.calls.fetch_add(1, std::memory_order_relaxed);
        if (slot.collect) {
            const std::pair<uintptr_t, size_t> seen{reinterpret_cast<uintptr_t>(context), static_cast<size_t>(&slot - g_slots.data())};
            std::lock_guard<std::mutex> lock(g_collectedMutex);
            if (g_collected.size() < kMaxCollected && std::find(g_collected.begin(), g_collected.end(), seen) == g_collected.end())
                g_collected.push_back(seen);
        }
        if (blocked) {
            const uint8_t* leave = kReturnNow;
            std::memcpy(frame + kFrameCode, &leave, sizeof(leave));
        } else if (slot.original == kExReturn) {
            const uint8_t* whole = slot.copy.data();  // "return" is the VM's loop condition, not an instruction to call
            std::memcpy(frame + kFrameCode, &whole, sizeof(whole));
        } else {
            g_table[slot.original](context, frame, result);
        }
        return;
    }
    // not one of ours any more (restored while it was being entered): leave the function
    const uint8_t* leave = kReturnNow;
    std::memcpy(frame + kFrameCode, &leave, sizeof(leave));
}

bool Write(uintptr_t address, const void* data, size_t size) {
    SIZE_T written = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address), data, size, &written) && written == size;
}

bool Sections(uintptr_t* textStart, size_t* textSize, uintptr_t* dataStart, size_t* dataSize) {
    const auto* base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
    *textStart = *dataStart = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, section++) {
        const auto start = reinterpret_cast<uintptr_t>(base) + section->VirtualAddress;
        if (std::memcmp(section->Name, ".text\0\0\0", 8) == 0) *textStart = start, *textSize = section->Misc.VirtualSize;
        if (std::memcmp(section->Name, ".data\0\0\0", 8) == 0) *dataStart = start, *dataSize = section->Misc.VirtualSize;
    }
    return *textStart && *dataStart;
}

// GNatives: 256 code pointers, most of which are the same "undefined instruction" handler.
uintptr_t FindTable(const Unreal& unreal, uintptr_t* undefined) {
    uintptr_t textStart = 0, dataStart = 0;
    size_t textSize = 0, dataSize = 0;
    if (!Sections(&textStart, &textSize, &dataStart, &dataSize)) return 0;
    std::vector<uintptr_t> data(dataSize / 8);
    if (!unreal.Read(dataStart, data.data(), data.size() * 8)) return 0;
    auto inText = [&](uintptr_t p) { return p >= textStart && p < textStart + textSize; };
    uintptr_t found = 0;
    size_t run = 0;
    for (size_t i = 0; i < data.size(); i++) {
        run = inText(data[i]) ? run + 1 : 0;
        if (run < 256) continue;
        const uintptr_t* table = data.data() + i - 255;
        std::map<uintptr_t, int> counts;
        for (int k = 0; k < 256; k++) counts[table[k]]++;
        const auto common = std::max_element(counts.begin(), counts.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        if (common->second < 80) continue;
        const uintptr_t none = common->first;
        bool fits = true;
        for (int used : {0x00, 0x01, 0x06, 0x0B, 0x19, 0x1B, 0x1C, 0x45, 0x46, 0x53}) fits = fits && table[used] != none;
        for (int unused : {0x03, 0x05, 0x08, 0x0A, 0x0D, static_cast<int>(kOurInstruction)}) fits = fits && table[unused] == none;
        if (!fits) continue;
        if (found) return 0;  // two of them: we would not know which one the VM uses
        found = dataStart + (i - 255) * 8;
        *undefined = none;
        run = 0;
    }
    return found;
}

struct Script {
    uintptr_t data;
    int32_t num, max;
};

// The script of a Blueprint function, if it looks like one: not native, and ending like every script does.
bool ReadScript(const Unreal& unreal, uintptr_t function, Script* out, std::vector<uint8_t>* bytes) {
    uint32_t flags = 0;
    if (!unreal.Read(function + kFunctionFlags, &flags, 4) || (flags & kFuncNative)) return false;
    if (!unreal.Read(function + kStructScript, out, sizeof(Script)) || out->num < 3 || out->num > out->max || out->num > (4 << 20))
        return false;
    bytes->resize(static_cast<size_t>(out->num));
    return unreal.Read(out->data, bytes->data(), bytes->size()) && bytes->back() == kExEndOfScript;
}
// Any parameterless Blueprint function of the object's class that is long enough for the test bytes (and no network
// call). Its code does not run, so it does not matter which one.
uintptr_t PickTestFunction(Unreal& unreal, uintptr_t object) {
    constexpr uintptr_t kObjectClass = 0x10, kStructSuper = 0x40, kStructChildren = 0x48, kFieldNext = 0x28, kParamsSize = 0xB6;
    constexpr uint32_t kFuncNet = 0x40;
    auto pointer = [&](uintptr_t at) {
        uintptr_t v = 0;
        return unreal.Read(at, &v, 8) ? v : 0;
    };
    uintptr_t cls = pointer(object + kObjectClass);
    for (int depth = 0; cls && depth < 32; depth++, cls = pointer(cls + kStructSuper)) {
        uintptr_t child = pointer(cls + kStructChildren);
        for (int n = 0; child && n < 2000; n++, child = pointer(child + kFieldNext)) {
            uint32_t flags = 0;
            uint16_t params = 1;
            Script script{};
            std::vector<uint8_t> bytes;
            if (unreal.ObjectName(pointer(child + kObjectClass)) == "Function" && unreal.Read(child + kFunctionFlags, &flags, 4) &&
                !(flags & (kFuncNative | kFuncNet)) && unreal.Read(child + kParamsSize, &params, 2) && !params &&
                ReadScript(unreal, child, &script, &bytes) && bytes.size() >= 4 && bytes[0] != kOurInstruction)
                return child;
        }
    }
    return 0;
}
}  // namespace

bool BlueprintHooks::Prepare(Unreal& unreal, uintptr_t testObject, std::string* why) {
    if (ready_) return true;
    auto fail = [&](const char* text) {
        *why = text;
        return false;
    };
    if (!unreal.CallsEnabled() && !unreal.VerifyProcessEvent(why)) return false;
    uintptr_t undefined = 0;
    table_ = FindTable(unreal, &undefined);
    if (!table_) return fail("the Blueprint VM's table was not found (another game version?)");
    const uintptr_t testFunction = testObject ? PickTestFunction(unreal, testObject) : 0;
    Script script{};
    std::vector<uint8_t> bytes;
    const Function description = unreal.Describe(testFunction);
    if (!testFunction || !ReadScript(unreal, testFunction, &script, &bytes) || !description.object || description.paramsSize ||
        !unreal.HasFunction(testObject, testFunction))
        return fail("no function to test the hooks on");

    g_table = reinterpret_cast<Instruction*>(table_);
    previous_ = undefined;
    const uintptr_t ours = reinterpret_cast<uintptr_t>(&OurInstruction);
    if (!Write(table_ + 8 * kOurInstruction, &ours, 8)) return fail("cannot write the VM's table");
    auto undo = [&](const char* text) {
        Write(table_ + 8 * kOurInstruction, &previous_, 8);
        table_ = 0;
        return fail(text);
    };

    // 1. is our handler reached, and are the frame's fields where we think? Safe even if they are not.
    const uint8_t probe[4] = {kOurInstruction, kExReturn, kExNothing, kExEndOfScript};
    g_testNode = 0;
    g_testCode = 0;
    g_testing = true;
    bool called = false;
    if (Write(script.data, probe, 4)) {
        Call call(description);
        called = unreal.Invoke(testObject, call);
        Write(script.data, bytes.data(), 4);
    }
    g_testing = false;
    if (!called) return undo("the test call failed");
    if (g_testNode != testFunction || g_testCode != script.data + 1) return undo("the VM's frame is not laid out as expected");
    ready_ = true;

    // 2. can we hand an instruction on to the VM? "Nothing" is a real instruction that does nothing; after it comes
    // "return", so again none of the function's own code runs.
    Slot& slot = g_slots[0];
    if (slot.script) return undo("the test slot is taken");
    slot.original = kExNothing;
    slot.block = false;
    slot.when = nullptr;
    slot.collect = false;
    slot.calls = 0;
    slot.label = "self-test";
    slot.script.store(reinterpret_cast<uint8_t*>(script.data), std::memory_order_release);
    bool ran = false;
    if (Write(script.data, probe, 4)) {
        Call through(description);
        ran = unreal.Invoke(testObject, through);
        Write(script.data, bytes.data(), 4);
    }
    const uint64_t calls = slot.calls;
    slot.script.store(nullptr, std::memory_order_release);
    if (!ran || calls != 1) return undo("the pass-through test failed");
    ready_ = true;
    return true;
}

bool BlueprintHooks::Patch(Unreal& unreal, uintptr_t function, Mode mode, const std::string& label, std::string* why,
                           const std::atomic<bool>* when) {
    auto fail = [&](const char* text) {
        *why = text;
        return false;
    };
    if (!ready_) return fail("the hooks are not ready");
    Script script{};
    std::vector<uint8_t> bytes;
    if (!ReadScript(unreal, function, &script, &bytes)) return fail("not a Blueprint function");
    if (bytes[0] == kOurInstruction) return fail("already patched");
    for (Slot& slot : g_slots) {
        if (slot.script) continue;
        slot.original = bytes[0];
        slot.block = mode == Mode::Block || mode == Mode::BlockAndCollect;
        slot.when = mode == Mode::Block ? when : nullptr;
        slot.collect = mode == Mode::Collect || mode == Mode::BlockAndCollect;
        slot.calls = 0;
        slot.reported = 0;
        slot.lines = 0;
        slot.function = unreal.Reference(function);
        slot.length = script.num;
        slot.label = label;
        slot.copy = std::move(bytes);
        slot.script.store(reinterpret_cast<uint8_t*>(script.data), std::memory_order_release);  // before the byte changes
        if (!Write(script.data, &kOurInstruction, 1)) {
            slot.script = nullptr;
            return fail("cannot write the function's script");
        }
        return true;
    }
    return fail("too many patched functions");
}

bool BlueprintHooks::Blocks(Unreal& unreal, uintptr_t function) const {
    for (const Slot& slot : g_slots) {
        const std::atomic<bool>* when = slot.when.load();
        if (!slot.script || slot.function.object != function || !slot.block || (when && !when->load()) || !unreal.Alive(slot.function))
            continue;
        Script script{};
        uint8_t first = 0;
        return unreal.Read(function + kStructScript, &script, sizeof(script)) &&
               script.data == reinterpret_cast<uintptr_t>(slot.script.load()) && unreal.Read(script.data, &first, 1) &&
               first == kOurInstruction;
    }
    return false;
}

std::vector<std::string> BlueprintHooks::DropStale(Unreal& unreal) {
    std::vector<std::string> dropped;
    for (Slot& slot : g_slots) {
        uint8_t* data = slot.script.load();
        if (!data || slot.label == "self-test") continue;
        Script script{};
        uint8_t first = 0;
        if (unreal.Alive(slot.function) && unreal.Read(slot.function.object + kStructScript, &script, sizeof(script)) &&
            script.data == reinterpret_cast<uintptr_t>(data) && script.num == slot.length && unreal.Read(script.data, &first, 1) &&
            first == kOurInstruction)
            continue;
        slot.script.store(nullptr, std::memory_order_release);  // nothing is written: that memory is not ours any more
        dropped.push_back(slot.label);
    }
    return dropped;
}

void BlueprintHooks::RestorePatches(Unreal& unreal, const Log& log) {
    Report(log);
    for (Slot& slot : g_slots) {
        uint8_t* data = slot.script.load();
        if (!data) continue;
        // only write back into memory that is still that function's script, with our byte in it
        Script script{};
        uint8_t first = 0;
        if (unreal.Alive(slot.function) && unreal.Read(slot.function.object + kStructScript, &script, sizeof(script)) &&
            script.data == reinterpret_cast<uintptr_t>(data) && script.num == slot.length && unreal.Read(script.data, &first, 1) &&
            first == kOurInstruction) {
            if (!Write(script.data, &slot.original, 1)) {
                log("hooks: could not restore " + slot.label);
                continue;  // the slot stays: the handler keeps serving it
            }
        }
        slot.script.store(nullptr, std::memory_order_release);
    }
}

bool BlueprintHooks::Remove(Unreal& unreal, const Log& log) {
    if (!table_) return true;
    RestorePatches(unreal, log);
    for (const Slot& slot : g_slots)
        if (slot.script) return false;
    if (!Write(table_ + 8 * kOurInstruction, &previous_, 8)) return false;
    table_ = 0;
    ready_ = false;
    return true;
}

std::vector<std::pair<uintptr_t, std::string>> BlueprintHooks::TakeCollected() {
    std::vector<std::pair<uintptr_t, size_t>> seen;
    {
        std::lock_guard<std::mutex> lock(g_collectedMutex);
        seen.swap(g_collected);
    }
    std::vector<std::pair<uintptr_t, std::string>> out;
    for (const auto& [object, slot] : seen)
        if (g_slots[slot].script) out.emplace_back(object, g_slots[slot].label);
    return out;
}

void BlueprintHooks::Report(const Log& log) {
    for (Slot& slot : g_slots) {
        if (!slot.script || (slot.collect && !slot.block) || slot.label == "self-test") continue;
        const uint64_t calls = slot.calls;
        if (calls == slot.reported) continue;
        // the first few at once; the game calls some blocked functions for as long as it runs, so later ones are summed up
        const uint64_t now = GetTickCount64();
        if (slot.lines >= kLinesAtOnce && now - slot.lineAt < kSumUpEveryMs) continue;
        slot.lines++;
        slot.lineAt = now;
        log(std::string(slot.block ? "BLOCKED " : "called ") + slot.label + ": " + std::to_string(calls - slot.reported) + " time(s), " +
            std::to_string(calls) + " in all");
        slot.reported = calls;
    }
}

}  // namespace mdmp::game
