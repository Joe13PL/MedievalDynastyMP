// The game layer: reads the local player out of the running Unreal Engine 4.27 game, and calls the game's own reflected
// functions through UObject::ProcessEvent (only on the game thread). It patches no machine code. What it writes into the
// game is listed where it is done: the Blueprint hooks and the menu's button list.
//
// No fixed addresses: the name pool and the object array are recognised by their content, and the offsets of the properties on
// the way to the player come from the engine's own reflection. What is fixed here is the layout of the engine's core types
// (UObject, FField, FProperty, FNamePool, FUObjectArray) as UE 4.27 builds them for 64-bit Windows.
// Reads go through ReadProcessMemory, so a pointer that went stale gives a failed read, never a crash. The reads run next to
// the game's threads: a value can be torn, so everything is checked before it is used.
#pragma once
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "call_params.h"

namespace mdmp::game {

struct LocalPlayer {
    std::string world;      // name of the loaded map
    std::string pawnClass;  // empty = no pawn
    bool inWorld = false;   // a character in a game map (not the main menu)
    bool attached = false;  // the character is attached to something (a mount, a cart): the position is that of the top parent
    float x = 0, y = 0, z = 0;
    float vx = 0, vy = 0, vz = 0;
    float yaw = 0;
};

// The objects the player chain went through; 0 = not there.
struct PlayerObjects {
    uintptr_t world = 0;
    uintptr_t gameInstance = 0;
    uintptr_t pawn = 0;
};

// A function of the game that can be called, with its parameters as the engine's reflection describes them.
struct Function {
    uintptr_t object = 0;
    uint16_t paramsSize = 0;
    std::map<std::string, Param> params;  // by name; return and output values included, local variables not
};

// The parameter block of one call. A parameter that does not exist or has another size spoils the whole call.
class Call {
public:
    explicit Call(const Function& function) : function_(function), data_(function.paramsSize + 16, 0) {}
    explicit Call(Function&&) = delete;  // only a reference is kept: the description has to outlive the call
    template <class T>
    Call& Set(const char* name, const T& value) {
        if (void* at = Slot(name, sizeof(T))) std::memcpy(at, &value, sizeof(T));
        return *this;
    }
    template <class T>
    T Get(const char* name) {
        T value{};
        if (const void* at = Slot(name, sizeof(T))) std::memcpy(&value, at, sizeof(T));
        return value;
    }
    bool Valid() const { return valid_ && function_.object; }
    const Function& Target() const { return function_; }
    void* Data() { return data_.data(); }

private:
    // The engine's names do not tell capitals apart, and which a name keeps depends on what the game said first (the
    // renderer's "sex" was "Sex" in the headers): exactly first, then without regard to capitals.
    const Param* Find(const char* name) const {
        const auto exact = function_.params.find(name);
        if (exact != function_.params.end()) return &exact->second;
        for (const auto& [other, param] : function_.params)
            if (_stricmp(other.c_str(), name) == 0) return &param;
        return nullptr;
    }
    void* Slot(const char* name, size_t size) {
        const Param* found = Find(name);
        if (!found || found->size != static_cast<int32_t>(size) || found->offset < 0 ||
            static_cast<size_t>(found->offset) + size > function_.paramsSize) {
            valid_ = false;
            return nullptr;
        }
        return data_.data() + found->offset;
    }
    const Function& function_;
    std::vector<uint8_t> data_;
    bool valid_ = true;
};

// What identifies an object for as long as it lives: its address can be used again by another one.
struct ObjectRef {
    uintptr_t object = 0;
    int32_t index = -1;
    uint64_t name = 0;  // FName: index and number
};

// Used by one thread at a time: first the thread that attaches, afterwards the game thread.
class Unreal {
public:
    // False while the structures are not there (the game is still starting) or were not recognised; `why` says which.
    bool Attach(std::string* why);
    // False when the engine object is not there (yet).
    bool ReadLocalPlayer(LocalPlayer* out, PlayerObjects* objects = nullptr);
    int ObjectCount() const;

    // ---- calling the game (game thread only) ----
    // Finds objects by (name, name of the outer object); one pass over all objects. A result is 0 when not found.
    std::vector<uintptr_t> FindObjects(const std::vector<std::pair<std::string, std::string>>& wanted);
    // Whether the object, whose ObjectName is `text`, is meant by `wanted`. Also for a wanted name ending in "_12" whose
    // number the engine keeps apart from the text, as in the functions of the keys
    // (InpActEvt_QuickSlot1_K2Node_InputActionEvent_46).
    bool Matches(uintptr_t object, const std::string& text, const std::string& wanted);
    // The objects that appeared since the last call (a slot of the object array holds another pointer than then). The first
    // call only remembers what is there. Cheap: it compares pointers, a few milliseconds at most.
    std::vector<uintptr_t> NewObjects();
    // The objects of exactly that class that appeared while `make` ran. Apart from NewObjects; a few milliseconds.
    std::vector<uintptr_t> Made(uintptr_t cls, const std::function<void()>& make);
    // Every object whose class has this name (not the class default object), at most 64 of them; one pass over all objects.
    std::vector<uintptr_t> FindInstances(const std::string& className);
    // Every object whose class is this one or comes from it (no class default objects), at most `limit` of them; one pass
    // over all objects.
    std::vector<uintptr_t> FindSubclassInstances(const std::string& parent, size_t limit = 4096);
    // Every object whose name contains the text (any case), the first `limit` of them: for research.
    std::vector<uintptr_t> FindByName(const std::string& text, size_t limit);
    Function Describe(uintptr_t function);
    uintptr_t FindFunction(uintptr_t object, const std::string& name);  // in the object's class and its parents; 0 = none
    // Calls a function by name with numbers as its input parameters, in their order, each written as the parameter's own
    // type. Refused unless the number of arguments fits and every input is a plain number (nothing with memory of its own).
    bool CallByName(uintptr_t object, const std::string& name, const std::vector<int64_t>& arguments, std::string* why);
    // Finds UObject::ProcessEvent in the vtable and checks that its code is what it should be. False = calls are refused.
    bool VerifyProcessEvent(std::string* why);
    // `object`->ProcessEvent(function, params). Refused unless the object's class has the function: a function run on an
    // object of another class writes where that object has nothing, and the game crashes later (it did, on 2026-11-25).
    // False when refused or when the game raised an exception: after an exception calls stay off.
    bool Invoke(uintptr_t object, Call& call);
    bool CallsEnabled() const { return processEventOk_; }
    bool HasFunction(uintptr_t object, uintptr_t function) const;  // the function belongs to the object's class

    ObjectRef Reference(uintptr_t object) const;
    bool Alive(const ObjectRef& ref) const;
    uintptr_t Member(uintptr_t object, const char* property);  // the pointer a property holds
    int32_t PropertyOffset(uintptr_t object, const char* property);  // -1 = the class has no such property
    // A true/false or decimal-number property by name. False when the class has no such property, or it is of another type;
    // for a true/false property only its own bit is changed (game thread only for writing).
    bool GetBool(uintptr_t object, const char* property, bool* out);
    bool SetBool(uintptr_t object, const char* property, bool value);
    bool GetFloat(uintptr_t object, const char* property, float* out);
    bool SetFloat(uintptr_t object, const char* property, float value);
    // The property's type ("BoolProperty", "FloatProperty", "ByteProperty", ...), empty when there is none.
    std::string PropertyType(uintptr_t object, const char* property);
    bool Read(uintptr_t address, void* out, size_t size) const;
    uintptr_t Pointer(uintptr_t address) const { return Value<uintptr_t>(address); }  // 0 = it cannot be read
    // ---- the engine's reflection of a struct, such as the rows of a data table ----
    // The property of the struct (or one it inherits from) whose name starts with `prefix`: the game's own structs have
    // a number and an id after each name. 0 = none.
    uintptr_t FieldOf(uintptr_t structure, const char* prefix);
    // every field of the structure (parents: those of the structures it is made from too); visit(field) false stops
    void ForEachField(uintptr_t structure, bool parents, const std::function<bool(uintptr_t)>& visit);
    std::string FieldName(uintptr_t field);
    int32_t FieldOffset(uintptr_t field);  // -1 = not there
    int32_t FieldSize(uintptr_t field);    // of one element
    std::string FieldType(uintptr_t field);
    uintptr_t FieldStruct(uintptr_t field);  // the struct of a StructProperty; 0 = not one
    uintptr_t FieldItem(uintptr_t field);    // the property of one element of an ArrayProperty; 0 = not one
    uintptr_t FieldValue(uintptr_t field);   // the property of a MapProperty's values; 0 = not one
    // For the few values we set ourselves (client/game/game_rules.cpp). False when the memory cannot be written.
    bool Write(uintptr_t address, const void* data, size_t size) const;
    std::string NameAt(uintptr_t address);  // the FName stored there
    std::string ObjectName(uintptr_t object);
    std::string OuterName(uintptr_t object);  // of what it belongs to: for a function, its class
    // A look over all objects spread over frames: visit(object) for the places [from, from + count) of the engine's array
    // of objects. -> where to go on next time; 0 once the end was reached.
    int32_t VisitObjects(int32_t from, int32_t count, const std::function<void(uintptr_t)>& visit);
    uintptr_t ClassOf(uintptr_t object) const;
    // flags and class in one read (for looks over every object); false = cannot be read
    bool ObjectHead(uintptr_t object, uint32_t* flags, uintptr_t* cls) const;
    bool ClassComesFrom(uintptr_t cls, const char* parent);  // the class is that one or one of its children
    uintptr_t Outer(uintptr_t object) const;      // what it belongs to (UObjectBase::OuterPrivate); 0 = none
    uint32_t ObjectFlags(uintptr_t object) const;  // UObjectBase::ObjectFlags (EObjectFlags: 0x80000 RF_WasLoaded)
    std::string ClassName(uintptr_t object);

private:
    template <class T>
    T Value(uintptr_t address) const {
        T v{};
        if (!Read(address, &v, sizeof(T))) v = T{};
        return v;
    }
    std::string Name(int32_t index);
    uintptr_t ItemAddress(int32_t index) const;
    template <class Visit>
    void ForEachObject(Visit visit);  // visit(object) returns false to stop
    uintptr_t FindEngine();
    bool IsInstanceOf(uintptr_t object, const char* className);
    uintptr_t FindProperty(uintptr_t object, const char* property);  // the FProperty in the class chain; 0 = none
    // Where a true/false property's bit is: the byte's address and its mask.
    bool BoolPlace(uintptr_t object, const char* property, uintptr_t* byte, uint8_t* mask);

    uintptr_t nameBlocks_ = 0;
    uintptr_t objectArray_ = 0;  // FChunkedFixedUObjectArray
    uintptr_t engine_ = 0;
    bool processEventOk_ = false;
    uintptr_t lastWorld_ = 0;
    std::vector<uintptr_t> seen_;  // NewObjects: what each slot of the object array held
    std::unordered_map<int32_t, std::string> names_;
    std::map<std::pair<uintptr_t, std::string>, int32_t> offsets_;  // (class, property)
};

}  // namespace mdmp::game
