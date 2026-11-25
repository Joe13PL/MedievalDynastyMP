// SHA-256, HMAC-SHA-256 and PBKDF2-HMAC-SHA-256 (FIPS 180-4, RFC 2104, RFC 8018), header only, no dependencies.
// Used for the account passwords: the client sends a salted SHA-256 of what the player typed (never the password itself),
// the server keeps a PBKDF2 of that with its own random salt.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>

namespace mdmp::crypto {

class Sha256Ctx {
public:
    Sha256Ctx() { Reset(); }
    void Reset() { static const uint32_t kInit[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u}; std::memcpy(h_, kInit, sizeof h_); len_ = 0; used_ = 0; }
    void Update(const void* data, size_t n) {
        const uint8_t* p = static_cast<const uint8_t*>(data); len_ += n;
        while (n > 0) { const size_t take = (64 - used_ < n) ? 64 - used_ : n; std::memcpy(buf_ + used_, p, take); used_ += take; p += take; n -= take; if (used_ == 64) { Block(buf_); used_ = 0; } }
    }
    void Final(uint8_t out[32]) {
        const uint64_t bits = len_ * 8; const uint8_t pad = 0x80; Update(&pad, 1); const uint8_t zero = 0; while (used_ != 56) Update(&zero, 1);
        uint8_t l[8]; for (int i = 0; i < 8; i++) l[i] = static_cast<uint8_t>(bits >> (56 - i * 8)); Update(l, 8);
        for (int i = 0; i < 8; i++) for (int j = 0; j < 4; j++) out[i * 4 + j] = static_cast<uint8_t>(h_[i] >> (24 - j * 8));
    }
private:
    static uint32_t Ror(uint32_t v, int n) { return (v >> n) | (v << (32 - n)); }
    void Block(const uint8_t* m) {
        static const uint32_t K[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++) w[i] = (static_cast<uint32_t>(m[i * 4]) << 24) | (static_cast<uint32_t>(m[i * 4 + 1]) << 16) | (static_cast<uint32_t>(m[i * 4 + 2]) << 8) | m[i * 4 + 3];
        for (int i = 16; i < 64; i++) { const uint32_t s0 = Ror(w[i - 15], 7) ^ Ror(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = Ror(w[i - 2], 17) ^ Ror(w[i - 2], 19) ^ (w[i - 2] >> 10); w[i] = w[i - 16] + s0 + w[i - 7] + s1; }
        uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], hh = h_[7];
        for (int i = 0; i < 64; i++) {
            const uint32_t t1 = hh + (Ror(e, 6) ^ Ror(e, 11) ^ Ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
            const uint32_t t2 = (Ror(a, 2) ^ Ror(a, 13) ^ Ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += hh;
    }
    uint32_t h_[8]; uint64_t len_; uint8_t buf_[64]; size_t used_;
};

inline std::string Sha256(const std::string& msg) { Sha256Ctx c; c.Update(msg.data(), msg.size()); uint8_t o[32]; c.Final(o); return std::string(reinterpret_cast<char*>(o), 32); }

// HMAC with the key schedule done once: Mac() copies the prepared inner / outer states (PBKDF2 calls it tens of thousands of times).
class HmacSha256Ctx {
public:
    explicit HmacSha256Ctx(const std::string& key) {
        uint8_t k[64] = {}; if (key.size() > 64) { const std::string d = Sha256(key); std::memcpy(k, d.data(), 32); } else std::memcpy(k, key.data(), key.size());
        uint8_t ip[64], op[64]; for (int i = 0; i < 64; i++) { ip[i] = static_cast<uint8_t>(k[i] ^ 0x36); op[i] = static_cast<uint8_t>(k[i] ^ 0x5c); }
        inner_.Update(ip, 64); outer_.Update(op, 64);
    }
    void Mac(const void* msg, size_t n, uint8_t out[32]) const {
        Sha256Ctx in = inner_; in.Update(msg, n); uint8_t d[32]; in.Final(d);
        Sha256Ctx ou = outer_; ou.Update(d, 32); ou.Final(out);
    }
private:
    Sha256Ctx inner_, outer_;
};

inline std::string HmacSha256(const std::string& key, const std::string& msg) { uint8_t o[32]; HmacSha256Ctx(key).Mac(msg.data(), msg.size(), o); return std::string(reinterpret_cast<char*>(o), 32); }

// PBKDF2-HMAC-SHA-256 with a 32-byte result (one block).
inline std::string Pbkdf2Sha256(const std::string& password, const std::string& salt, uint32_t iterations) {
    const HmacSha256Ctx mac(password);
    const std::string first = salt + std::string("\0\0\0\1", 4);
    uint8_t u[32], t[32]; mac.Mac(first.data(), first.size(), u); std::memcpy(t, u, 32);
    for (uint32_t i = 1; i < iterations; i++) { mac.Mac(u, 32, u); for (int j = 0; j < 32; j++) t[j] ^= u[j]; }
    return std::string(reinterpret_cast<char*>(t), 32);
}

inline std::string ToHex(const std::string& bytes) {
    static const char* d = "0123456789abcdef"; std::string out; out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) { out.push_back(d[c >> 4]); out.push_back(d[c & 15]); }
    return out;
}
inline bool FromHex(const std::string& hex, std::string* out) {
    if (hex.size() % 2) return false; out->clear();
    auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (size_t i = 0; i < hex.size(); i += 2) { int a = v(hex[i]), b = v(hex[i + 1]); if (a < 0 || b < 0) return false; out->push_back(static_cast<char>(a * 16 + b)); }
    return true;
}
// Comparison that takes as long for every input of the same length (no early exit on the first difference).
inline bool EqualConstantTime(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false; unsigned char r = 0; for (size_t i = 0; i < a.size(); i++) r |= static_cast<unsigned char>(a[i] ^ b[i]); return r == 0;
}

// What the client sends for a password field (data-hash="<salt>"): "h1:" + hex(SHA-256(salt + "\n" + typed)) + ":" + number of characters typed.
// The server never sees the password; the length lets it refuse one that is too short.
inline std::string ClientPasswordDigest(const std::string& salt, const std::string& typed) {
    return "h1:" + ToHex(Sha256(salt + "\n" + typed)) + ":" + std::to_string(typed.size());
}

}  // namespace mdmp::crypto
