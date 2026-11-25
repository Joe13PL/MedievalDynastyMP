// No company logos at start-up. They are played by the game's AsyncLoadingScreen plugin, whose list of films is a setting of
// the "Game" configuration. The user's own Game.ini (in %LOCALAPPDATA%, not in the game's folder) overrides it, so while
// the game starts the launcher adds an empty list there and takes it out again once the game has read its settings.
// A game started without the launcher is as before.
#pragma once
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace mdmp {

class LogoSkip {
public:
    // The settings file of the game's current user.
    static std::filesystem::path DefaultFile() {
        wchar_t buffer[32768];
        const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, 32768);
        if (!n || n >= 32768) return {};
        return std::filesystem::path(buffer) / L"Medieval_Dynasty" / L"Saved" / L"Config" / L"WindowsNoEditor" / L"Game.ini";
    }

    explicit LogoSkip(std::filesystem::path file) : file_(std::move(file)) {}
    ~LogoSkip() { Restore(); }
    LogoSkip(const LogoSkip&) = delete;
    LogoSkip& operator=(const LogoSkip&) = delete;

    // False with `why` when the file was left alone (the logos will play).
    bool Apply(std::string* why) {
        std::error_code ec;
        existed_ = std::filesystem::exists(file_, ec);
        std::string content;
        if (existed_ && !Read(&content)) {
            *why = "Game.ini cannot be read";
            return false;
        }
        content = Strip(content);  // what an earlier start left behind
        if (content.find("\xFF\xFE", 0) == 0) {
            *why = "Game.ini is in another text encoding";
            return false;
        }
        if (content.find(kSection) != std::string::npos) {
            *why = "Game.ini already has its own loading screen settings: they are left as they are";
            return false;
        }
        if (!existed_) std::filesystem::create_directories(file_.parent_path(), ec);
        original_ = content;
        if (!Write(content + Block())) {
            *why = "Game.ini cannot be written";
            return false;
        }
        applied_ = true;
        return true;
    }

    void Restore() {
        if (!applied_) return;
        applied_ = false;
        std::string now;
        if (!Read(&now)) return;
        const std::string without = Strip(now);
        std::error_code ec;
        if (!existed_ && without.empty()) std::filesystem::remove(file_, ec);
        else if (without != now) Write(without);
    }

    // The text without our block. Also finds our two lines when the game rewrote the file and dropped the comments.
    static std::string Strip(std::string text) {
        const size_t begin = text.find(kBegin);
        if (begin != std::string::npos) {
            const size_t end = text.find(kEnd, begin);
            if (end != std::string::npos) text.erase(begin, end + std::string(kEnd).size() - begin);
        }
        const size_t line = text.find(kSetting);
        if (line != std::string::npos) {
            text.erase(line, std::string(kSetting).size());
            const size_t header = text.rfind(kSection, line);
            if (header != std::string::npos && header + std::string(kSection).size() == line) text.erase(header, line - header);
        }
        return text;
    }

    static std::string Block() { return std::string(kBegin) + kSection + kSetting + kEnd; }

private:
    static constexpr const char* kBegin = "; mdmp-begin\r\n";
    static constexpr const char* kSection = "[/Script/AsyncLoadingScreen.LoadingScreenSettings]\r\n";
    static constexpr const char* kSetting =
        "StartupLoadingScreen=(MoviePaths=,bAutoCompleteWhenLoadingCompletes=True,MinimumLoadingScreenDisplayTime=0)\r\n";
    static constexpr const char* kEnd = "; mdmp-end\r\n";

    bool Read(std::string* out) const {
        std::ifstream in(file_, std::ios::binary);
        if (!in) return false;
        out->assign(std::istreambuf_iterator<char>(in), {});
        return true;
    }
    // writes into the existing file (not a replacement of it): it stays the same file for whoever watches it
    bool Write(const std::string& text) const {
        std::ofstream out(file_, std::ios::binary | std::ios::trunc);
        return out && out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }

    std::filesystem::path file_;
    std::string original_;
    bool existed_ = false, applied_ = false;
};

}  // namespace mdmp
