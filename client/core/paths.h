// Where the client keeps its files on the player's PC (%LOCALAPPDATA%\MDMP), and the small key=value files there.
#pragma once
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>

namespace mdmp {

inline std::filesystem::path ClientDirectory() {
    wchar_t buffer[32768];
    // MDMP_CLIENT_DIR lets tests use a folder of their own
    DWORD n = GetEnvironmentVariableW(L"MDMP_CLIENT_DIR", buffer, 32768);
    if (n && n < 32768) return std::filesystem::path(buffer);
    n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, 32768);
    if (!n || n >= 32768) return {};
    return std::filesystem::path(buffer) / L"MDMP";
}

inline std::map<std::string, std::string> ReadKeyValues(const std::filesystem::path& path) {
    std::map<std::string, std::string> values;
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t equals = line.find('=');
        if (line.empty() || line[0] == '#' || equals == std::string::npos) continue;
        values[line.substr(0, equals)] = line.substr(equals + 1);
    }
    return values;
}

// "host:port" or "host" (default port).
inline bool SplitAddress(const std::string& text, std::string* host, uint16_t* port) {
    const size_t colon = text.rfind(':');
    *host = text.substr(0, colon);
    if (colon == std::string::npos) return !host->empty();
    const std::string digits = text.substr(colon + 1);
    if (digits.empty() || digits.size() > 5 || digits.find_first_not_of("0123456789") != std::string::npos) return false;
    const unsigned long value = std::stoul(digits);
    if (!value || value > 65535) return false;
    *port = static_cast<uint16_t>(value);
    return !host->empty();
}

}  // namespace mdmp
