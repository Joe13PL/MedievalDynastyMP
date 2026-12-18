// Client asset files (RmlUi documents, styles, pictures, fonts, models of clothes). The server lists them in the manifest, the client downloads the
// missing ones over ENet and keeps them in a content-addressed cache: a file on the player's disk is named by its SHA-256, so a
// server never chooses a path there.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

#include "sha256.h"

namespace mdmp::assets {

constexpr size_t kMaxPath = 180;
constexpr uint32_t kMaxFile = 16 * 1024 * 1024;
constexpr uint64_t kMaxTotal = 1024ull * 1024 * 1024;  // a big map's terrain (docs/mapy-duze.md): up to about 0.9 GB
constexpr size_t kMaxFiles = 4096;
constexpr size_t kMaxManifestPacket = 1024 * 1024;

struct File {
    std::string hash;  // 64 lower-case hex digits
    uint32_t size = 0;
};
using Manifest = std::map<std::string, File, std::less<>>;  // virtual path "<resource>/<file>" -> content

inline bool IsHash(std::string_view hash) {
    return hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

// Relative path, lower case, no empty component, none starting or ending with a dot.
inline bool IsPath(std::string_view path) {
    if (path.empty() || path.size() > kMaxPath || path.back() == '/') return false;
    while (!path.empty()) {
        const size_t slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part.front() == '.' || part.back() == '.' ||
            part.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-.") != std::string_view::npos)
            return false;
        if (slash == std::string_view::npos) return true;
        path.remove_prefix(slash + 1);
    }
    return false;
}

// Only data the interface and the characters' clothes need (models: .glb, read with every part checked): never scripts
// or programs.
inline bool IsAllowedType(std::string_view path) {
    for (std::string_view ext : {".rml", ".rcss", ".png", ".jpg", ".jpeg", ".webp", ".tga", ".ttf", ".otf", ".glb"})
        if (path.ends_with(ext)) return true;
    return false;
}

inline std::string HashOf(const std::string& bytes) { return crypto::ToHex(crypto::Sha256(bytes)); }

}  // namespace mdmp::assets
