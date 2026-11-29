#include "report.h"

#include <cstdint>
#include <ctime>
#include <fstream>

namespace fs = std::filesystem;

namespace mdmp::report {
namespace {

char LowerAscii(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

// where `what` stands in `text` from `from`, letters of any case (Windows' paths)
size_t Find(const std::string& text, const std::string& what, size_t from) {
    for (size_t i = from; what.size() <= text.size() && i <= text.size() - what.size(); i++) {
        size_t k = 0;
        while (k < what.size() && LowerAscii(text[i + k]) == LowerAscii(what[k])) k++;
        if (k == what.size()) return i;
    }
    return std::string::npos;
}

uint32_t Crc32(const std::string& bytes) {
    static uint32_t table[256];
    static bool made = false;
    if (!made) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        made = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (const unsigned char c : bytes) crc = table[(crc ^ c) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

void Put16(std::string& out, uint32_t v) {
    out += static_cast<char>(v & 0xFF);
    out += static_cast<char>((v >> 8) & 0xFF);
}
void Put32(std::string& out, uint32_t v) {
    Put16(out, v & 0xFFFF);
    Put16(out, v >> 16);
}

}  // namespace

std::string Redacted(std::string text, const std::string& profile) {
    if (profile.size() < 4) return text;  // nothing sensible to look for
    std::string forward = profile, backward = profile, doubled;
    for (char& c : forward)
        if (c == '\\') c = '/';
    for (char& c : backward)
        if (c == '/') c = '\\';
    for (const char c : backward) {  // as a path is written inside JSON
        doubled += c;
        if (c == '\\') doubled += c;
    }
    for (const std::string& form : {doubled, backward, forward}) {
        for (size_t at = Find(text, form, 0); at != std::string::npos; at = Find(text, form, at + 13))
            text.replace(at, form.size(), "%USERPROFILE%");
    }
    return text;
}

std::string Tail(const fs::path& path, size_t most) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const std::streamoff size = in.tellg();
    const std::streamoff from = size > static_cast<std::streamoff>(most) ? size - static_cast<std::streamoff>(most) : 0;
    in.seekg(from);
    std::string out(static_cast<size_t>(size - from), '\0');
    in.read(out.data(), static_cast<std::streamsize>(out.size()));
    out.resize(static_cast<size_t>(in.gcount()));
    return out;
}

bool WriteZip(const fs::path& path, const std::vector<std::pair<std::string, std::string>>& files, std::string* error) {
    std::error_code ec;
    if (fs::exists(path, ec)) {
        *error = "there is such a file already";
        return false;
    }
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    const uint32_t time = (local.tm_hour << 11) | (local.tm_min << 5) | (local.tm_sec / 2);
    const uint32_t date = ((local.tm_year - 80) << 9) | ((local.tm_mon + 1) << 5) | local.tm_mday;
    std::string out, central;
    for (const auto& [name, content] : files) {
        if (name.empty() || name.size() > 200 || content.size() > (64u << 20)) {
            *error = "a file cannot go into the zip";
            return false;
        }
        const uint32_t offset = static_cast<uint32_t>(out.size()), crc = Crc32(content);
        const uint32_t size = static_cast<uint32_t>(content.size()), length = static_cast<uint32_t>(name.size());
        Put32(out, 0x04034b50);  // local file header; bit 11: names are UTF-8; method 0: stored
        for (const uint32_t v : {20u, 0x0800u, 0u, time, date}) Put16(out, v);
        for (const uint32_t v : {crc, size, size}) Put32(out, v);
        Put16(out, length);
        Put16(out, 0);
        out += name + content;
        Put32(central, 0x02014b50);
        for (const uint32_t v : {20u, 20u, 0x0800u, 0u, time, date}) Put16(central, v);
        for (const uint32_t v : {crc, size, size}) Put32(central, v);
        for (const uint32_t v : {length, 0u, 0u, 0u, 0u}) Put16(central, v);
        Put32(central, 0);
        Put32(central, offset);
        central += name;
    }
    const uint32_t start = static_cast<uint32_t>(out.size()), count = static_cast<uint32_t>(files.size());
    out += central;
    Put32(out, 0x06054b50);
    for (const uint32_t v : {0u, 0u, count, count}) Put16(out, v);
    Put32(out, static_cast<uint32_t>(central.size()));
    Put32(out, start);
    Put16(out, 0);
    std::ofstream file(path, std::ios::binary);
    file.write(out.data(), static_cast<std::streamsize>(out.size()));
    file.flush();
    if (!file) {
        *error = "cannot write it";
        return false;
    }
    return true;
}

}  // namespace mdmp::report
