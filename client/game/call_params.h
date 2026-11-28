// What a reflected game function takes, and how a number is written into its parameter block. Nothing of the game in here:
// the tests use it too.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace mdmp::game {

// One FProperty of a function.
struct Param {
    std::string name, type;  // type: the property's class, "IntProperty", "FloatProperty", ...
    uint64_t flags = 0;      // EPropertyFlags
    int32_t offset = 0, size = 0;
};

// EPropertyFlags (UE 4.27). A Blueprint function's local variables are properties too, but without kParm.
constexpr uint64_t kParmConst = 0x2;
constexpr uint64_t kParm = 0x80;
constexpr uint64_t kParmOut = 0x100;
constexpr uint64_t kParmReturn = 0x400;
constexpr uint64_t kParmReference = 0x08000000;

inline bool IsParam(const Param& p) { return (p.flags & kParm) != 0; }
// Does the caller provide it? Not the return value, and not a pure output ("const T&" is marked as output but is an input).
inline bool IsInput(const Param& p) {
    if (!IsParam(p) || (p.flags & kParmReturn)) return false;
    return !(p.flags & kParmOut) || (p.flags & (kParmReference | kParmConst)) != 0;
}

// Writes `value` into the parameter's place in `params`, as the property's own type. False, with `why`, for a type that is
// not a plain number, for a value the type cannot hold, and for a place outside the block.
inline bool PutNumber(const Param& p, int64_t value, uint8_t* params, size_t paramsSize, std::string* why) {
    auto fail = [&](const char* text) {
        *why = "parameter " + p.name + " (" + p.type + "): " + text;
        return false;
    };
    uint8_t bytes[8] = {};
    int32_t size = 0;
    int64_t lowest = 0, highest = 0;
    auto whole = [&](int32_t width, int64_t low, int64_t high) { size = width, lowest = low, highest = high; };
    if (p.type == "BoolProperty") whole(1, 0, 1);
    else if (p.type == "ByteProperty" || p.type == "EnumProperty") whole(1, 0, UINT8_MAX);
    else if (p.type == "Int8Property") whole(1, INT8_MIN, INT8_MAX);
    else if (p.type == "Int16Property") whole(2, INT16_MIN, INT16_MAX);
    else if (p.type == "UInt16Property") whole(2, 0, UINT16_MAX);
    else if (p.type == "IntProperty") whole(4, INT32_MIN, INT32_MAX);
    else if (p.type == "UInt32Property") whole(4, 0, UINT32_MAX);
    else if (p.type == "Int64Property") whole(8, INT64_MIN, INT64_MAX);
    else if (p.type == "UInt64Property") whole(8, 0, INT64_MAX);
    else if (p.type == "NameProperty") whole(8, 0, 0);  // only "no name" (None) can be said with a number
    else if (p.type == "FloatProperty") {
        const float number = static_cast<float>(value);
        std::memcpy(bytes, &number, size = 4);
    } else if (p.type == "DoubleProperty") {
        const double number = static_cast<double>(value);
        std::memcpy(bytes, &number, size = 8);
    } else {
        return fail("not a plain number");
    }
    if (p.size != size) return fail("it has another size than its type");
    if (p.type != "FloatProperty" && p.type != "DoubleProperty") {
        if (value < lowest || value > highest) return fail("the value does not fit");
        std::memcpy(bytes, &value, static_cast<size_t>(size));  // little endian
    }
    if (p.offset < 0 || static_cast<size_t>(p.offset) + static_cast<size_t>(size) > paramsSize) return fail("outside the parameter block");
    std::memcpy(params + p.offset, bytes, static_cast<size_t>(size));
    return true;
}

}  // namespace mdmp::game
