// A bug report a player can send: a zip with the client's log, what the launcher said, and the versions. No game files,
// no saves, no keys, nothing typed in a window (the log has only which windows and buttons); the player's folder in
// paths is written as %USERPROFILE%.
#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace mdmp::report {

constexpr size_t kMaxLog = 4u << 20;  // of one log, its end is kept

// Every way `profile` (the player's folder) may be written in a text, replaced by %USERPROFILE%.
std::string Redacted(std::string text, const std::string& profile);
// The end of a file, at most `most` bytes; empty when it cannot be read.
std::string Tail(const std::filesystem::path& path, size_t most);
// A zip of these (name, content), stored as they are. Never over a file that is there.
bool WriteZip(const std::filesystem::path& path, const std::vector<std::pair<std::string, std::string>>& files,
              std::string* error);

}  // namespace mdmp::report
