// Which builds of the game this client was tested with. The client reaches into the game by the names of its classes and
// functions, so a game update can break it: the launcher does not load it into a build that is not here unless told to
// (launcher --any-game). A server's scripts can ask for the same (the Roleplay gamemode's setting rp_policy.gameBuilds);
// what a client says its game is, is only its own word.
#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "sha256.h"

namespace mdmp {

struct GameBuild {
    const char* sha256;  // of Medieval_Dynasty-Win64-Shipping.exe
    const char* version;
};
// Add a build only after the client has been tried in it (docs/game-versions.md).
constexpr GameBuild kTestedGames[] = {
    {"a69d5bd1ebede84e06e905463531593473dcf8461c75ec10ebed80ae07335d60", "2.7.0.5 (Steam)"},
};

inline const GameBuild* FindTestedGame(std::string_view sha256) {
    for (const GameBuild& build : kTestedGames)
        if (sha256 == build.sha256) return &build;
    return nullptr;
}

// The SHA-256 of a file as 64 small hex digits; empty when it cannot be read whole.
inline std::string FileSha256(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    crypto::Sha256Ctx hash;
    std::vector<char> block(1 << 20);
    while (file.read(block.data(), static_cast<std::streamsize>(block.size())) || file.gcount() > 0)
        hash.Update(block.data(), static_cast<size_t>(file.gcount()));
    if (file.bad()) return {};
    uint8_t out[32];
    hash.Final(out);
    return crypto::ToHex(std::string(reinterpret_cast<const char*>(out), sizeof(out)));
}

}  // namespace mdmp
