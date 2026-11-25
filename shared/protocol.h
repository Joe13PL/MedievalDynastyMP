// MDMP wire protocol. One ENet packet = one message: u8 type + body. Little-endian, every read is bounds-checked.
// See docs/protocol.md.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace mdmp {

constexpr uint32_t kMagic = 0x504D444D;  // "MDMP"
constexpr uint16_t kProtocolVersion = 3;  // 3: Welcome names the map. 2: every movement state carries the time its sender measured it
constexpr size_t kMaxMapName = 32;
// The maps a server can choose, and their number in the game's own list (E_Map).
struct MapChoice {
    const char* name;
    uint8_t gameValue;
};
constexpr MapChoice kMaps[] = {{"valley", 2}, {"oxbow", 3}, {"backwood", 6}};
inline const MapChoice* FindMap(std::string_view name) {
    for (const MapChoice& map : kMaps)
        if (name == map.name) return &map;
    return nullptr;
}

constexpr size_t kMaxName = 24;
constexpr size_t kMaxChat = 240;
constexpr size_t kMaxDocId = 220;        // "<resource>:<path>"
constexpr size_t kMaxAction = 64;
constexpr size_t kMaxUiValues = 64;      // form values in one UI event
constexpr size_t kMaxUiKey = 64;
constexpr size_t kMaxUiValue = 2048;
constexpr size_t kMaxUiData = 256 * 1024;  // JSON given to a document by the server
constexpr size_t kFileChunk = 16 * 1024;
constexpr size_t kSnapshotPerPacket = 32;  // 32 * 35 bytes stays below one datagram
constexpr uint32_t kMoveIntervalMs = 30;   // a client sends at most one movement state per this (about 30 a second)
constexpr size_t kMaxClientPacket = 64 * 1024;  // the largest message a server accepts

enum class Msg : uint8_t {
    // client -> server
    Hello = 1,     // u32 magic, u16 protocol, str name
    Query,         // u32 magic: server info without joining (launcher)
    Chat,          // str text
    Move,          // u32 seq, u32 senderMs (when the state was measured, by the sender's clock), state
    FileRequest,   // u16 count, count * str hash
    AssetsReady,   // u32 manifestRevision
    UiEvent,       // str doc, str action, u16 count, count * (str key, str value)

    // server -> client
    Welcome = 64,  // u16 id, u16 maxPlayers, str serverName, str map
    Reject,        // u8 reason, str text
    Info,          // u16 protocol, u16 players, u16 maxPlayers, str serverName
    ChatLine,      // str text
    PlayerJoined,  // u16 id, str name
    PlayerLeft,    // u16 id
    Snapshot,      // u32 serverMs, u8 count, count * (u16 id, u32 senderMs, state)
    Manifest,      // u32 revision, u32 count, count * (str path, str hash, u32 size)
    FileData,      // str hash, u32 offset, u32 total, u16 length, bytes
    FileMissing,   // str hash
    UiShow,        // str doc, str assetPath, u8 modal, str dataJson
    UiHide,        // str doc
    UiData,        // str doc, str dataJson
};

enum class RejectReason : uint8_t { BadVersion = 1, ServerFull, BadName, NameTaken, Kicked, Protocol };

constexpr uint8_t kMoveNotInWorld = 0x80;  // the player has no character now (menu, loading): others stop seeing them
constexpr uint8_t kMoveAttached = 0x01;    // on a mount or another carrier

struct MoveState {
    float x = 0, y = 0, z = 0;     // world units of the game (Unreal: centimetres)
    float vx = 0, vy = 0, vz = 0;
    float yaw = 0;                 // degrees
    uint8_t flags = 0;
};

inline bool IsFiniteState(const MoveState& s) {
    for (float v : {s.x, s.y, s.z, s.vx, s.vy, s.vz, s.yaw})
        if (!std::isfinite(v) || std::fabs(v) > 1.0e8f) return false;
    return true;
}

class Writer {
public:
    explicit Writer(Msg type) { U8(static_cast<uint8_t>(type)); }
    void U8(uint8_t v) { buf_.push_back(v); }
    void U16(uint16_t v) { U8(static_cast<uint8_t>(v)); U8(static_cast<uint8_t>(v >> 8)); }
    void U32(uint32_t v) { U16(static_cast<uint16_t>(v)); U16(static_cast<uint16_t>(v >> 16)); }
    void F32(float v) { uint32_t u; std::memcpy(&u, &v, 4); U32(u); }
    void Bytes(const void* p, size_t n) { const auto* b = static_cast<const uint8_t*>(p); buf_.insert(buf_.end(), b, b + n); }
    void Str(std::string_view s) { U32(static_cast<uint32_t>(s.size())); Bytes(s.data(), s.size()); }
    void State(const MoveState& s) { F32(s.x); F32(s.y); F32(s.z); F32(s.vx); F32(s.vy); F32(s.vz); F32(s.yaw); U8(s.flags); }
    const std::vector<uint8_t>& Data() const { return buf_; }

private:
    std::vector<uint8_t> buf_;
};

// After the first failed read Ok() stays false and every later read returns zero / empty.
class Reader {
public:
    Reader(const uint8_t* data, size_t size) : p_(data), end_(data + size) {}
    bool Ok() const { return ok_; }
    bool Done() const { return ok_ && p_ == end_; }
    size_t Left() const { return static_cast<size_t>(end_ - p_); }
    uint8_t U8() { return Need(1) ? *p_++ : 0; }
    uint16_t U16() { const uint16_t a = U8(); return static_cast<uint16_t>(a | (U8() << 8)); }
    uint32_t U32() { const uint32_t a = U16(); return a | (static_cast<uint32_t>(U16()) << 16); }
    float F32() { const uint32_t u = U32(); float v; std::memcpy(&v, &u, 4); return v; }
    const uint8_t* Bytes(size_t n) {
        if (!Need(n)) return nullptr;
        const uint8_t* r = p_;
        p_ += n;
        return r;
    }
    std::string Str(size_t maxLength) {
        const uint32_t n = U32();
        if (n > maxLength) ok_ = false;
        const uint8_t* b = Bytes(n);
        return b ? std::string(reinterpret_cast<const char*>(b), n) : std::string();
    }
    MoveState State() {
        MoveState s;
        s.x = F32(); s.y = F32(); s.z = F32(); s.vx = F32(); s.vy = F32(); s.vz = F32(); s.yaw = F32(); s.flags = U8();
        return s;
    }

private:
    bool Need(size_t n) {
        if (ok_ && n <= Left()) return true;
        ok_ = false;
        return false;
    }
    const uint8_t* p_;
    const uint8_t* end_;
    bool ok_ = true;
};

// A player name: 1..kMaxName bytes, no control characters, no leading / trailing space.
inline bool IsPlayerName(std::string_view name) {
    if (name.empty() || name.size() > kMaxName || name.front() == ' ' || name.back() == ' ') return false;
    for (unsigned char c : name)
        if (c < 0x20 || c == 0x7F) return false;
    return true;
}

// Chat text with control characters removed.
inline std::string CleanText(std::string_view text) {
    std::string out;
    for (unsigned char c : text)
        if (c >= 0x20 && c != 0x7F) out += static_cast<char>(c);
    return out;
}

}  // namespace mdmp
