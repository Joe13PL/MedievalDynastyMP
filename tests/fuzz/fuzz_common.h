// What the fuzz programs share (tools/fuzz.bat): reading a case, and saying that something was found.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace fuzz {

// A case is read from its start; past its end everything is zero and empty.
class Input {
public:
    Input(const uint8_t* data, size_t size) : p_(data), end_(data + size) {}
    bool Empty() const { return p_ == end_; }
    size_t Left() const { return static_cast<size_t>(end_ - p_); }
    uint8_t U8() { return p_ < end_ ? *p_++ : 0; }
    uint16_t U16() {
        const uint16_t low = U8();
        return static_cast<uint16_t>(low | (U8() << 8));
    }
    uint32_t U32() {
        const uint32_t low = U16();
        return low | (static_cast<uint32_t>(U16()) << 16);
    }
    float F32() {
        const uint32_t bits = U32();
        float value;
        std::memcpy(&value, &bits, 4);
        return value;
    }
    uint32_t Below(uint32_t n) { return n > 256 ? U16() % n : n ? U8() % n : 0; }
    std::string Bytes(size_t n) {
        n = n < Left() ? n : Left();
        std::string out(reinterpret_cast<const char*>(p_), n);
        p_ += n;
        return out;
    }
    // a length of two bytes, then that much (as much of it as is there, and at most `most`)
    std::string Chunk(size_t most = 65535) {
        size_t n = U16();
        return Bytes(n < most ? n : most);
    }
    std::string Rest() { return Bytes(Left()); }
    template <class T, size_t N>
    const T& Pick(const T (&list)[N]) {
        return list[Below(static_cast<uint32_t>(N))];
    }

private:
    const uint8_t* p_;
    const uint8_t* end_;
};

// Something that must not happen. libFuzzer keeps the case that did it.
[[noreturn]] inline void Finding(const std::string& what) {
    std::fprintf(stderr, "\n==FINDING== %s\n", what.c_str());
    std::fflush(stderr);
    volatile int* nowhere = nullptr;
    *nowhere = 0;  // AddressSanitizer reports it with the stack, and libFuzzer writes the case down
    std::abort();
}
#define FUZZ_EXPECT(condition, what) \
    do {                             \
        if (!(condition)) fuzz::Finding(what); \
    } while (0)

}  // namespace fuzz
