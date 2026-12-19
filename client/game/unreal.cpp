#include "unreal.h"

#include <cctype>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace mdmp::game {

namespace {
// UE 4.27, 64-bit
constexpr uintptr_t kObjectFlags = 0x08;      // UObjectBase::ObjectFlags
constexpr uintptr_t kObjectIndex = 0x0C;      // UObjectBase::InternalIndex
constexpr uintptr_t kObjectClass = 0x10;      // UObjectBase::ClassPrivate
constexpr uintptr_t kObjectName = 0x18;       // UObjectBase::NamePrivate
constexpr uintptr_t kStructSuper = 0x40;      // UStruct::SuperStruct
constexpr uintptr_t kStructProperties = 0x50; // UStruct::ChildProperties
constexpr uintptr_t kStructChildren = 0x48;   // UStruct::Children (functions)
constexpr uintptr_t kFieldNext2 = 0x28;       // UField::Next
constexpr uintptr_t kFieldNext = 0x20;        // FField::Next
constexpr uintptr_t kFieldName = 0x28;        // FField::NamePrivate
constexpr uintptr_t kPropertyOffset = 0x4C;   // FProperty::Offset_Internal
constexpr uintptr_t kItemSize = 24;           // FUObjectItem
constexpr int32_t kItemsPerChunk = 0x10000;
constexpr uintptr_t kItemFlags = 0x08;                 // FUObjectItem::Flags
constexpr int32_t kItemDying = (1 << 29) | (1 << 28);  // PendingKill | Unreachable
constexpr uintptr_t kObjectOuter = 0x20;               // UObjectBase::OuterPrivate
constexpr uintptr_t kFieldClass = 0x08;                // FField::ClassPrivate (FFieldClass starts with its FName)
constexpr uintptr_t kPropertySize = 0x3C;              // FProperty::ElementSize
constexpr uintptr_t kPropertyFlags = 0x40;             // FProperty::PropertyFlags
constexpr uintptr_t kBoolLayout = 0x78;                // FBoolProperty: FieldSize, ByteOffset, ByteMask, FieldMask
// what follows the common part of a property: FStructProperty::Struct, FArrayProperty::Inner, FMapProperty::KeyProp
constexpr uintptr_t kPropertyExtra = 0x78;
constexpr int kMaxFunctionFields = 4096;               // parameters and local variables
constexpr uintptr_t kFunctionParamsSize = 0xB6;        // UFunction::ParmsSize
constexpr int kProcessEventSlot = 68;                  // UObject::ProcessEvent in the vtable of UE 4.27

// UObject::ProcessEvent tests UFunction::FunctionFlags (offset 0xB0) for FUNC_Native and for FUNC_HasOutParms:
// "test dword ptr [reg+0B0h], 400h" and "..., 400000h".
bool HasFlagTest(const uint8_t* code, size_t size, uint32_t flag) {
    for (size_t i = 0; i + 10 <= size; i++) {
        uint32_t displacement, immediate;
        std::memcpy(&displacement, code + i + 2, 4);
        std::memcpy(&immediate, code + i + 6, 4);
        if (code[i] == 0xF7 && (code[i + 1] & 0xF8) == 0x80 && displacement == 0xB0 && immediate == flag) return true;
    }
    return false;
}

using ProcessEventFn = void (*)(void* object, void* function, void* params);
// No C++ objects in here: structured exception handling does not mix with them.
bool GuardedProcessEvent(ProcessEventFn call, void* object, void* function, void* params) {
    __try {
        call(object, function, params);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool LooksLikePointer(uintptr_t p) { return p >= 0x10000 && p < 0x7FFFFFFFFFFF; }

bool IsSane(float v) { return std::isfinite(v) && std::fabs(v) < 1.0e8f; }

// The writable ".data" section of the game's exe, where its global variables live.
bool DataSection(const uint8_t** start, size_t* size) {
    const auto* base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    if (!base) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, section++)
        if (std::memcmp(section->Name, ".data\0\0\0", 8) == 0) {
            *start = base + section->VirtualAddress;
            *size = section->Misc.VirtualSize;
            return true;
        }
    return false;
}

struct ChunkedArray {  // FChunkedFixedUObjectArray
    uintptr_t chunks, preallocated;
    int32_t maxElements, numElements, maxChunks, numChunks;
};
}  // namespace

bool Unreal::Read(uintptr_t address, void* out, size_t size) const {
    SIZE_T got = 0;
    return LooksLikePointer(address) &&
           ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), out, size, &got) && got == size;
}

bool Unreal::Write(uintptr_t address, const void* data, size_t size) const {
    SIZE_T written = 0;
    return LooksLikePointer(address) &&
           WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address), data, size, &written) && written == size;
}

bool Unreal::Attach(std::string* why) {
    nameBlocks_ = objectArray_ = engine_ = 0;
    names_.clear();
    offsets_.clear();
    const uint8_t* start = nullptr;
    size_t size = 0;
    if (!DataSection(&start, &size)) {
        *why = "no .data section";
        return false;
    }
    const auto first = reinterpret_cast<uintptr_t>(start);

    // FNamePool: lock, current block, cursor, block pointers. Block 0 starts with the entries "None" and "ByteProperty".
    for (size_t at = 0; at + 8 <= size && !nameBlocks_; at += 8) {
        const uintptr_t block = Pointer(first + at);
        if (!LooksLikePointer(block) || (block & 1)) continue;
        char head[24];
        if (Read(block, head, sizeof(head)) && std::memcmp(head + 2, "None", 4) == 0 && std::memcmp(head + 8, "ByteProperty", 12) == 0)
            nameBlocks_ = first + at;
    }
    if (!nameBlocks_) {
        *why = "name pool not found";
        return false;
    }

    // The object array: every object knows its own index, which proves a candidate.
    for (size_t at = 0; at + sizeof(ChunkedArray) <= size && !objectArray_; at += 8) {
        ChunkedArray a;
        std::memcpy(&a, start + at, sizeof(a));
        if (!LooksLikePointer(a.chunks) || a.numElements <= 1000 || a.numElements > a.maxElements || a.maxElements > 0x1000000 ||
            a.numChunks <= 0 || a.numChunks > a.maxChunks || a.maxChunks > 1024 ||
            (a.numElements + kItemsPerChunk - 1) / kItemsPerChunk != a.numChunks)
            continue;
        const uintptr_t items = Pointer(a.chunks);
        int good = 0;
        for (int32_t index = 1; index < 40; index++) {
            const uintptr_t object = Pointer(items + kItemSize * index);
            if (object && Value<int32_t>(object + kObjectIndex) == index) good++;
        }
        if (good >= 30) objectArray_ = first + at;
    }
    if (!objectArray_) {
        *why = "object array not found";
        return false;
    }
    engine_ = FindEngine();
    if (!engine_) {
        *why = "engine object not there yet";
        return false;
    }
    return true;
}

int Unreal::ObjectCount() const { return objectArray_ ? Value<ChunkedArray>(objectArray_).numElements : 0; }

std::string Unreal::Name(int32_t index) {
    const auto cached = names_.find(index);
    if (cached != names_.end()) return cached->second;
    std::string text;
    if (index >= 0 && (index >> 16) < 8192) {
        const uintptr_t block = Pointer(nameBlocks_ + 8 * static_cast<uintptr_t>(index >> 16));
        const uintptr_t entry = block + 2 * static_cast<uintptr_t>(index & 0xFFFF);
        const uint16_t head = block ? Value<uint16_t>(entry) : 0;
        const size_t length = head >> 6;
        if (length && length <= 1023) {
            if (head & 1) {  // wide
                std::wstring wide(length, L'\0');
                if (Read(entry + 2, wide.data(), length * 2))
                    for (wchar_t c : wide) text += c < 128 ? static_cast<char>(c) : '?';
            } else {
                text.resize(length);
                if (!Read(entry + 2, text.data(), length)) text.clear();
            }
        }
    }
    if (!text.empty()) names_.emplace(index, text);
    return text;
}

std::string Unreal::NameAt(uintptr_t address) { return Name(Value<int32_t>(address)); }

std::string Unreal::ObjectName(uintptr_t object) { return object ? Name(Value<int32_t>(object + kObjectName)) : std::string(); }
std::string Unreal::OuterName(uintptr_t object) { return object ? ObjectName(Pointer(object + kObjectOuter)) : std::string(); }
std::string Unreal::ClassName(uintptr_t object) { return object ? ObjectName(Pointer(object + kObjectClass)) : std::string(); }

bool Unreal::IsInstanceOf(uintptr_t object, const char* className) {
    uintptr_t cls = Pointer(object + kObjectClass);
    for (int depth = 0; cls && depth < 32; depth++, cls = Pointer(cls + kStructSuper))
        if (ObjectName(cls) == className) return true;
    return false;
}

template <class Visit>
void Unreal::ForEachObject(Visit visit) {
    const auto array = Value<ChunkedArray>(objectArray_);
    std::vector<uint8_t> items;
    for (int32_t chunk = 0; chunk * kItemsPerChunk < array.numElements && chunk < 1024; chunk++) {
        const int32_t count = std::min(kItemsPerChunk, array.numElements - chunk * kItemsPerChunk);
        items.resize(static_cast<size_t>(count) * kItemSize);
        if (!Read(Pointer(array.chunks + 8 * static_cast<uintptr_t>(chunk)), items.data(), items.size())) continue;
        for (int32_t i = 0; i < count; i++) {
            uintptr_t object;
            std::memcpy(&object, items.data() + static_cast<size_t>(i) * kItemSize, 8);
            if (object && !visit(object)) return;
        }
    }
}

uintptr_t Unreal::FindEngine() {
    uintptr_t engine = 0;
    ForEachObject([&](uintptr_t object) {
        if (IsInstanceOf(object, "GameEngine") && ObjectName(object).rfind("Default__", 0) != 0) engine = object;
        return !engine;
    });
    return engine;
}

// An FName is its text's place and a number: "Name_12" is "Name" with 13 (the number plus one; 0: none).
bool Unreal::Matches(uintptr_t object, const std::string& text, const std::string& wanted) {
    if (text == wanted) return true;
    const size_t at = text.size();
    if (!at || wanted.size() < at + 2 || wanted.size() > at + 10 || wanted[at] != '_' || wanted.compare(0, at, text) != 0 ||
        wanted.find_first_not_of("0123456789", at + 1) != std::string::npos)
        return false;
    return Value<uint32_t>(object + kObjectName + 4) == static_cast<uint32_t>(std::stoul(wanted.substr(at + 1))) + 1;
}

std::vector<uintptr_t> Unreal::FindObjects(const std::vector<std::pair<std::string, std::string>>& wanted) {
    std::vector<uintptr_t> found(wanted.size(), 0);
    size_t missing = wanted.size();
    ForEachObject([&](uintptr_t object) {
        const std::string name = ObjectName(object);
        for (size_t i = 0; i < wanted.size(); i++)
            if (!found[i] && Matches(object, name, wanted[i].first) &&
                ObjectName(Pointer(object + kObjectOuter)) == wanted[i].second) {
                found[i] = object;
                missing--;
            }
        return missing != 0;
    });
    return found;
}

std::vector<uintptr_t> Unreal::Made(uintptr_t cls, const std::function<void()>& make) {
    std::vector<uintptr_t> before;
    before.reserve(static_cast<size_t>(std::max(0, ObjectCount())));
    ForEachObject([&](uintptr_t object) {
        before.push_back(object);
        return true;
    });
    make();
    std::sort(before.begin(), before.end());
    std::vector<uintptr_t> made;
    ForEachObject([&](uintptr_t object) {
        if (!std::binary_search(before.begin(), before.end(), object) && Pointer(object + kObjectClass) == cls)
            made.push_back(object);
        return made.size() < 16;
    });
    return made;
}

std::vector<uintptr_t> Unreal::NewObjects() {
    std::vector<uintptr_t> appeared;
    const bool first = seen_.empty();
    const auto array = Value<ChunkedArray>(objectArray_);
    if (array.numElements <= 0 || array.numElements > array.maxElements) return appeared;
    seen_.resize(static_cast<size_t>(array.numElements), 0);
    std::vector<uint8_t> items;
    for (int32_t chunk = 0; chunk * kItemsPerChunk < array.numElements && chunk < 1024; chunk++) {
        const int32_t count = std::min(kItemsPerChunk, array.numElements - chunk * kItemsPerChunk);
        items.resize(static_cast<size_t>(count) * kItemSize);
        if (!Read(Pointer(array.chunks + 8 * static_cast<uintptr_t>(chunk)), items.data(), items.size())) continue;
        for (int32_t i = 0; i < count; i++) {
            uintptr_t object;
            std::memcpy(&object, items.data() + static_cast<size_t>(i) * kItemSize, 8);
            uintptr_t& before = seen_[static_cast<size_t>(chunk) * kItemsPerChunk + static_cast<size_t>(i)];
            if (object == before) continue;
            before = object;
            if (object && !first) appeared.push_back(object);
        }
    }
    return appeared;
}

std::vector<uintptr_t> Unreal::FindInstances(const std::string& className) {
    std::vector<uintptr_t> found;
    std::unordered_map<uintptr_t, bool> classes;  // class -> has the name
    ForEachObject([&](uintptr_t object) {
        const uintptr_t cls = Pointer(object + kObjectClass);
        auto known = classes.find(cls);
        if (known == classes.end()) known = classes.emplace(cls, ObjectName(cls) == className).first;
        if (known->second && ObjectName(object).rfind("Default__", 0) != 0) found.push_back(object);
        return found.size() < 64;
    });
    return found;
}

std::vector<uintptr_t> Unreal::FindSubclassInstances(const std::string& parent, size_t limit) {
    std::vector<uintptr_t> found;
    std::unordered_map<uintptr_t, bool> classes;  // class -> comes from the parent
    ForEachObject([&](uintptr_t object) {
        const uintptr_t cls = Pointer(object + kObjectClass);
        auto known = classes.find(cls);
        if (known == classes.end()) known = classes.emplace(cls, IsInstanceOf(object, parent.c_str())).first;
        if (known->second && ObjectName(object).rfind("Default__", 0) != 0) found.push_back(object);
        return found.size() < limit;
    });
    return found;
}

int32_t Unreal::VisitObjects(int32_t from, int32_t count, const std::function<void(uintptr_t)>& visit) {
    const auto array = Value<ChunkedArray>(objectArray_);
    from = std::max(0, from);
    const int32_t end = count >= array.numElements - from ? array.numElements : from + count;
    std::vector<uint8_t> items;
    for (int32_t at = from; at < end;) {
        const int32_t chunk = at / kItemsPerChunk, first = at % kItemsPerChunk;
        if (chunk >= 1024) break;
        const int32_t n = std::min(kItemsPerChunk - first, end - at);
        items.resize(static_cast<size_t>(n) * kItemSize);
        const uintptr_t base = Pointer(array.chunks + 8 * static_cast<uintptr_t>(chunk)) + kItemSize * static_cast<uintptr_t>(first);
        if (Read(base, items.data(), items.size()))
            for (int32_t i = 0; i < n; i++) {
                uintptr_t object;
                std::memcpy(&object, items.data() + static_cast<size_t>(i) * kItemSize, 8);
                if (object) visit(object);
            }
        at += n;
    }
    return end >= array.numElements ? 0 : end;
}

uintptr_t Unreal::ClassOf(uintptr_t object) const { return Pointer(object + kObjectClass); }

bool Unreal::ObjectHead(uintptr_t object, uint32_t* flags, uintptr_t* cls) const {
    static_assert(kObjectClass == kObjectFlags + 8, "ObjectFlags, InternalIndex, ClassPrivate follow each other");
    uint8_t head[16];
    if (!Read(object + kObjectFlags, head, sizeof(head))) return false;
    std::memcpy(flags, head, 4);
    std::memcpy(cls, head + 8, 8);
    return true;
}

bool Unreal::ClassComesFrom(uintptr_t cls, const char* parent) {
    for (int depth = 0; cls && depth < 32; depth++, cls = Pointer(cls + kStructSuper))
        if (ObjectName(cls) == parent) return true;
    return false;
}

uintptr_t Unreal::Outer(uintptr_t object) const { return Pointer(object + kObjectOuter); }

uint32_t Unreal::ObjectFlags(uintptr_t object) const { return Value<uint32_t>(object + kObjectFlags); }

std::vector<uintptr_t> Unreal::FindByName(const std::string& text, size_t limit) {
    std::string wanted = text;
    for (char& c : wanted) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::vector<uintptr_t> found;
    ForEachObject([&](uintptr_t object) {
        std::string name = ObjectName(object);
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (name.find(wanted) != std::string::npos) found.push_back(object);
        return found.size() < limit;
    });
    return found;
}

Function Unreal::Describe(uintptr_t function) {
    Function f;
    if (!function || ObjectName(Pointer(function + kObjectClass)) != "Function") return f;
    f.object = function;
    f.paramsSize = Value<uint16_t>(function + kFunctionParamsSize);
    uintptr_t field = Pointer(function + kStructProperties);
    for (int n = 0; field && n < kMaxFunctionFields; n++, field = Pointer(field + kFieldNext)) {
        Param p;
        p.flags = Value<uint64_t>(field + kPropertyFlags);
        if (!IsParam(p)) continue;  // a local variable of a Blueprint function
        p.name = Name(Value<int32_t>(field + kFieldName));
        p.type = Name(Value<int32_t>(Pointer(field + kFieldClass)));
        p.offset = Value<int32_t>(field + kPropertyOffset);
        p.size = Value<int32_t>(field + kPropertySize);
        f.params[p.name] = std::move(p);
    }
    return f;
}

uintptr_t Unreal::FindFunction(uintptr_t object, const std::string& name) {
    uintptr_t cls = object ? Pointer(object + kObjectClass) : 0;
    for (int depth = 0; cls && depth < 32; depth++, cls = Pointer(cls + kStructSuper)) {
        uintptr_t child = Pointer(cls + kStructChildren);
        for (int n = 0; child && n < 4000; n++, child = Pointer(child + kFieldNext2))
            if (ObjectName(child) == name && ObjectName(Pointer(child + kObjectClass)) == "Function") return child;
    }
    return 0;
}

bool Unreal::CallByName(uintptr_t object, const std::string& name, const std::vector<int64_t>& arguments, std::string* why) {
    const uintptr_t function = FindFunction(object, name);
    const Function description = Describe(function);
    if (!description.object) {
        *why = "no such function on this object";
        return false;
    }
    std::vector<const Param*> inputs;
    for (const auto& [parameter, p] : description.params)
        if (IsInput(p)) inputs.push_back(&p);
    std::sort(inputs.begin(), inputs.end(), [](const Param* a, const Param* b) { return a->offset < b->offset; });
    if (inputs.size() != arguments.size()) {
        *why = "it takes " + std::to_string(inputs.size()) + " argument(s)";
        return false;
    }
    Call call(description);
    for (size_t i = 0; i < inputs.size(); i++)
        if (!PutNumber(*inputs[i], arguments[i], static_cast<uint8_t*>(call.Data()), description.paramsSize, why)) return false;
    if (!Invoke(object, call)) {
        *why = "the call was refused or raised an exception";
        return false;
    }
    return true;
}

bool Unreal::VerifyProcessEvent(std::string* why) {
    processEventOk_ = false;
    // the viewport client does not override ProcessEvent, so its slot is UObject's own function
    const uintptr_t viewport = Member(engine_, "GameViewport");
    const uintptr_t vtable = viewport ? Pointer(viewport) : 0;
    const uintptr_t function = vtable ? Pointer(vtable + 8 * kProcessEventSlot) : 0;
    std::vector<uint8_t> code(0x600);
    if (!function || !Read(function, code.data(), code.size())) {
        *why = "ProcessEvent cannot be read";
        return false;
    }
    if (!HasFlagTest(code.data(), code.size(), 0x400) || !HasFlagTest(code.data(), code.size(), 0x400000)) {
        *why = "vtable slot 68 does not look like ProcessEvent (another game version?)";
        return false;
    }
    processEventOk_ = true;
    return true;
}

bool Unreal::HasFunction(uintptr_t object, uintptr_t function) const {
    const uintptr_t owner = Pointer(function + kObjectOuter);  // the class the function belongs to
    uintptr_t cls = Pointer(object + kObjectClass);
    for (int depth = 0; owner && cls && depth < 64; depth++, cls = Pointer(cls + kStructSuper))
        if (cls == owner) return true;
    return false;
}

bool Unreal::Invoke(uintptr_t object, Call& call) {
    if (!processEventOk_ || !object || !call.Valid() || !HasFunction(object, call.Target().object)) return false;
    const uintptr_t vtable = Pointer(object);
    const uintptr_t function = vtable ? Pointer(vtable + 8 * kProcessEventSlot) : 0;  // the object's own override, if it has one
    if (!function) return false;
    if (!GuardedProcessEvent(reinterpret_cast<ProcessEventFn>(function), reinterpret_cast<void*>(object),
                             reinterpret_cast<void*>(call.Target().object), call.Data())) {
        processEventOk_ = false;  // the engine may be in a bad state now: no further calls
        return false;
    }
    return true;
}

uintptr_t Unreal::ItemAddress(int32_t index) const {
    const auto array = Value<ChunkedArray>(objectArray_);
    if (index < 0 || index >= array.numElements) return 0;
    const uintptr_t chunk = Pointer(array.chunks + 8 * static_cast<uintptr_t>(index / kItemsPerChunk));
    return chunk ? chunk + kItemSize * static_cast<uintptr_t>(index % kItemsPerChunk) : 0;
}

ObjectRef Unreal::Reference(uintptr_t object) const {
    ObjectRef ref;
    if (!object) return ref;
    ref.object = object;
    ref.index = Value<int32_t>(object + kObjectIndex);
    ref.name = Value<uint64_t>(object + kObjectName);
    return ref;
}

bool Unreal::Alive(const ObjectRef& ref) const {
    if (!ref.object) return false;
    const uintptr_t item = ItemAddress(ref.index);
    return item && Pointer(item) == ref.object && !(Value<int32_t>(item + kItemFlags) & kItemDying) &&
           Value<uint64_t>(ref.object + kObjectName) == ref.name;
}

int32_t Unreal::PropertyOffset(uintptr_t object, const char* property) {
    const uintptr_t cls = object ? Pointer(object + kObjectClass) : 0;
    if (!cls) return -1;
    const auto key = std::make_pair(cls, std::string(property));
    const auto cached = offsets_.find(key);
    if (cached != offsets_.end()) return cached->second;
    uintptr_t walk = cls;
    for (int depth = 0; walk && depth < 32; depth++, walk = Pointer(walk + kStructSuper)) {
        uintptr_t field = Pointer(walk + kStructProperties);
        for (int n = 0; field && n < 4096; n++, field = Pointer(field + kFieldNext))
            if (Name(Value<int32_t>(field + kFieldName)) == property) {
                const int32_t offset = Value<int32_t>(field + kPropertyOffset);
                if (offset <= 0 || offset > 0x100000) return -1;
                offsets_.emplace(key, offset);
                return offset;
            }
    }
    return -1;  // not cached: a failed read must not stick
}

uintptr_t Unreal::Member(uintptr_t object, const char* property) {
    const int32_t offset = PropertyOffset(object, property);
    return offset < 0 ? 0 : Pointer(object + static_cast<uintptr_t>(offset));
}

uintptr_t Unreal::FindProperty(uintptr_t object, const char* property) {
    uintptr_t walk = object ? Pointer(object + kObjectClass) : 0;
    for (int depth = 0; walk && depth < 32; depth++, walk = Pointer(walk + kStructSuper)) {
        uintptr_t field = Pointer(walk + kStructProperties);
        for (int n = 0; field && n < 4096; n++, field = Pointer(field + kFieldNext))
            if (Name(Value<int32_t>(field + kFieldName)) == property) return field;
    }
    return 0;
}

uintptr_t Unreal::FieldOf(uintptr_t structure, const char* prefix) {
    const size_t length = std::strlen(prefix);
    for (int depth = 0; structure && depth < 32; depth++, structure = Pointer(structure + kStructSuper)) {
        uintptr_t field = Pointer(structure + kStructProperties);
        for (int n = 0; field && n < 4096; n++, field = Pointer(field + kFieldNext))
            if (Name(Value<int32_t>(field + kFieldName)).compare(0, length, prefix) == 0) return field;
    }
    return 0;
}

void Unreal::ForEachField(uintptr_t structure, bool parents, const std::function<bool(uintptr_t)>& visit) {
    for (int depth = 0; structure && depth < 32; depth++, structure = Pointer(structure + kStructSuper)) {
        uintptr_t field = Pointer(structure + kStructProperties);
        for (int n = 0; field && n < 4096; n++, field = Pointer(field + kFieldNext))
            if (!visit(field)) return;
        if (!parents) return;
    }
}

std::string Unreal::FieldName(uintptr_t field) { return field ? Name(Value<int32_t>(field + kFieldName)) : std::string(); }

int32_t Unreal::FieldOffset(uintptr_t field) {
    const int32_t offset = field ? Value<int32_t>(field + kPropertyOffset) : -1;
    return offset >= 0 && offset <= 0x100000 ? offset : -1;
}

int32_t Unreal::FieldSize(uintptr_t field) { return field ? Value<int32_t>(field + kPropertySize) : 0; }

std::string Unreal::FieldType(uintptr_t field) {
    const uintptr_t type = field ? Pointer(field + kFieldClass) : 0;
    return type ? Name(Value<int32_t>(type)) : std::string();
}

uintptr_t Unreal::FieldStruct(uintptr_t field) {
    if (FieldType(field) != "StructProperty") return 0;
    const uintptr_t structure = Pointer(field + kPropertyExtra);
    const std::string kind = structure ? ClassName(structure) : std::string();
    return kind == "ScriptStruct" || kind == "UserDefinedStruct" ? structure : 0;
}

// The pointers after the common part are checked to be properties: their class's name ends with "Property".
uintptr_t Unreal::FieldItem(uintptr_t field) {
    if (FieldType(field) != "ArrayProperty") return 0;
    const uintptr_t item = Pointer(field + kPropertyExtra);
    const std::string type = FieldType(item);
    return type.size() > 8 && type.compare(type.size() - 8, 8, "Property") == 0 ? item : 0;
}

uintptr_t Unreal::FieldValue(uintptr_t field) {
    if (FieldType(field) != "MapProperty") return 0;
    const uintptr_t value = Pointer(field + kPropertyExtra + 8);
    const std::string type = FieldType(value);
    return type.size() > 8 && type.compare(type.size() - 8, 8, "Property") == 0 ? value : 0;
}

std::string Unreal::PropertyType(uintptr_t object, const char* property) {
    const uintptr_t field = FindProperty(object, property);
    const uintptr_t type = field ? Pointer(field + kFieldClass) : 0;
    return type ? Name(Value<int32_t>(type)) : std::string();
}

bool Unreal::BoolPlace(uintptr_t object, const char* property, uintptr_t* byte, uint8_t* mask) {
    if (PropertyType(object, property) != "BoolProperty") return false;
    const uintptr_t field = FindProperty(object, property);
    const int32_t offset = Value<int32_t>(field + kPropertyOffset);
    struct Layout {
        uint8_t fieldSize, byteOffset, byteMask, fieldMask;
    } const layout = Value<Layout>(field + kBoolLayout);
    // a plain bool is one byte with the whole mask 0xFF; a bit field names its single bit
    if (offset <= 0 || offset > 0x100000 || layout.fieldSize != 1 || layout.byteOffset > 7 || !layout.fieldMask) return false;
    *byte = object + static_cast<uintptr_t>(offset) + layout.byteOffset;
    *mask = layout.fieldMask;
    return true;
}

bool Unreal::GetBool(uintptr_t object, const char* property, bool* out) {
    uintptr_t at = 0;
    uint8_t mask = 0, value = 0;
    if (!BoolPlace(object, property, &at, &mask) || !Read(at, &value, 1)) return false;
    *out = (value & mask) != 0;
    return true;
}

bool Unreal::SetBool(uintptr_t object, const char* property, bool value) {
    uintptr_t at = 0;
    uint8_t mask = 0, byte = 0;
    if (!BoolPlace(object, property, &at, &mask) || !Read(at, &byte, 1)) return false;
    const uint8_t next = static_cast<uint8_t>(value ? (byte | (mask == 0xFF ? 1 : mask)) : (byte & ~mask));
    return next == byte || Write(at, &next, 1);
}

bool Unreal::GetFloat(uintptr_t object, const char* property, float* out) {
    if (PropertyType(object, property) != "FloatProperty") return false;
    const int32_t offset = PropertyOffset(object, property);
    return offset > 0 && Read(object + static_cast<uintptr_t>(offset), out, sizeof(float));
}

bool Unreal::SetFloat(uintptr_t object, const char* property, float value) {
    float now = 0;
    if (!GetFloat(object, property, &now)) return false;
    const int32_t offset = PropertyOffset(object, property);
    return now == value || Write(object + static_cast<uintptr_t>(offset), &value, sizeof(value));
}

bool Unreal::ReadLocalPlayer(LocalPlayer* out, PlayerObjects* objects) {
    *out = LocalPlayer{};
    if (objects) *objects = PlayerObjects{};
    if (!engine_) return false;
    // GameEngine.GameViewport.World.OwningGameInstance.LocalPlayers[0].PlayerController.Pawn.RootComponent
    const uintptr_t viewport = Member(engine_, "GameViewport");
    if (!viewport) return false;
    const uintptr_t world = Member(viewport, "World");
    if (!world) return true;  // between two maps
    out->world = ObjectName(world);
    if (objects) objects->world = world;
    if (world != lastWorld_) {
        // a new world can load other Blueprint classes at the addresses of old ones
        offsets_.clear();
        lastWorld_ = world;
    }
    const uintptr_t instance = Member(world, "OwningGameInstance");
    if (objects) objects->gameInstance = instance;
    const uintptr_t players = Member(instance, "LocalPlayers");  // TArray: the data pointer comes first
    const uintptr_t local = players ? Pointer(players) : 0;
    const uintptr_t controller = Member(local, "PlayerController");
    uintptr_t pawn = Member(controller, "AcknowledgedPawn");
    if (!pawn) pawn = Member(controller, "Pawn");
    if (!pawn) return true;
    if (objects) objects->pawn = pawn;
    out->pawnClass = ObjectName(Pointer(pawn + kObjectClass));
    uintptr_t root = Member(pawn, "RootComponent");
    if (!root) return true;

    // an attached component keeps its location relative to the parent: take the top one, whose relative is the world location
    for (int depth = 0; depth < 8; depth++) {
        const uintptr_t parent = Member(root, "AttachParent");
        if (!parent) break;
        root = parent;
        out->attached = true;
    }

    struct Vector {
        float x, y, z;
    };
    const int32_t location = PropertyOffset(root, "RelativeLocation");
    const int32_t rotation = PropertyOffset(root, "RelativeRotation");
    const int32_t velocity = PropertyOffset(root, "ComponentVelocity");
    Vector p{}, r{}, v{};
    if (location < 0 || rotation < 0 || !Read(root + location, &p, sizeof(p)) || !Read(root + rotation, &r, sizeof(r))) return true;
    if (velocity >= 0 && !Read(root + velocity, &v, sizeof(v))) v = {};
    for (float value : {p.x, p.y, p.z, r.x, r.y, r.z, v.x, v.y, v.z})
        if (!IsSane(value)) return true;
    out->x = p.x;
    out->y = p.y;
    out->z = p.z;
    out->vx = v.x;
    out->vy = v.y;
    out->vz = v.z;
    out->yaw = r.y;  // FRotator: pitch, yaw, roll
    // only a real character counts: the start-up map and the menu have placeholder pawns (DefaultPawn, P_InitPawn_C)
    // (riding with the game's own mechanism, the controller possesses the horse: the character is on it)
    out->inWorld = out->world != "Map_MainMenu" && (IsInstanceOf(pawn, "BP_BaseCharacter_C") || IsInstanceOf(pawn, "BP_AnimalBase_C"));
    return true;
}

}  // namespace mdmp::game
