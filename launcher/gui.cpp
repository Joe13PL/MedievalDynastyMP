// The launcher with a window, in the look of the player's kit (the same style sheets as the server's windows in the game,
// drawn by the same RmlUi on DirectX 12). It keeps the player's servers, asks them who they are, and starts the game
// through the console launcher beside it (mdmp_launcher.exe), whose lines it shows. It changes no file of the game.
//
// Beside the exe: launcher_ui\ (this window's files and the kit), servers.txt (the servers that come with this package,
// one "host:port name" a line) and, once used, launcher.ini (the player's name, favourites and last servers). With
// aktualizacje.txt (the feed's address) it keeps itself and the client up to date at every start (update.h): only
// what the owner has signed; then it starts itself again. With lista.txt (a public server list's host:port,
// shared/server_list.h) it also shows the servers on that list that speak its protocol.
//
//   --shot FILE.png [--tab servers|favorites|direct|data] [--wait SECONDS] [--act ACTION]
//       shows the window, does a button's action if asked (for checking), saves a picture, ends
#include "../client/ui/ui_dx12.h"  // first: it includes <windows.h> the way the renderer needs it

#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi_Platform_Win32.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../client/core/client.h"
#include "../client/core/paths.h"
#include "../client/ui/ui_runtime.h"
#include "../client/ui/window_shot.h"
#include "../shared/protocol.h"
#include "../shared/server_list.h"
#include "report.h"
#include "update.h"
#include "update_key.h"

namespace fs = std::filesystem;

namespace {

constexpr char kWindow[] = "launcher:ui/launcher.rml";
constexpr char kWindowFile[] = "launcher/ui/launcher.rml";
constexpr int kWidth = 1040, kHeight = 716;  // of the inside, in dp
constexpr size_t kMaxRecent = 8, kMaxFavorites = 32, kMaxListed = 48, kMaxLog = 60;
constexpr uint32_t kQueryTimeoutMs = 1500, kQueryEveryMs = 6000;
constexpr uint32_t kListTimeoutMs = 4000, kListEveryMs = 5 * 60 * 1000;
constexpr size_t kMaxPublic = 100;  // of the public list's servers, the most players first

std::string Utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}
std::wstring Wide(const std::string& text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), n);
    return out;
}
std::string Trimmed(const std::string& text) {
    const size_t from = text.find_first_not_of(" \t\r\n");
    if (from == std::string::npos) return {};
    return text.substr(from, text.find_last_not_of(" \t\r\n") - from + 1);
}

std::string Json(const std::string& text) {
    std::string out = "\"";
    for (const unsigned char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 0x20) {
            char code[8];
            std::snprintf(code, sizeof(code), "\\u%04x", c);
            out += code;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + "\"";
}
const char* Json(bool value) { return value ? "true" : "false"; }

// "host:port" with the port written, in small letters; empty for anything else. A host is letters, digits, '.' and '-'.
std::string Address(const std::string& typed) {
    std::string host;
    uint16_t port = 7777;
    if (!mdmp::SplitAddress(Trimmed(typed), &host, &port) || host.empty() || host.size() > 100 || host[0] == '-') return {};
    for (char& c : host) {
        if (c >= 'A' && c <= 'Z') c += 32;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return {};
    }
    return host + ":" + std::to_string(port);
}

std::vector<std::string> Split(const std::string& text, char by) {
    std::vector<std::string> out;
    for (size_t from = 0; from <= text.size();) {
        const size_t to = std::min(text.find(by, from), text.size());
        if (to > from) out.push_back(text.substr(from, to - from));
        from = to + 1;
    }
    return out;
}
std::string Joined(const std::vector<std::string>& list) {
    std::string out;
    for (const std::string& one : list) out += (out.empty() ? "" : "|") + one;
    return out;
}
bool Holds(const std::vector<std::string>& list, const std::string& one) {
    return std::find(list.begin(), list.end(), one) != list.end();
}

// ---------------------------------------------------------------- what the player keeps
struct Listed {
    std::string address, name;  // from servers.txt
};

struct Kept {
    fs::path file;
    std::string name, selected, tab = "servers";
    std::vector<std::string> favorites, recent;

    void Load() {
        auto values = mdmp::ReadKeyValues(file);
        name = values["name"];
        selected = Address(values["selected"]);
        if (!values["tab"].empty()) tab = values["tab"];
        for (const std::string& one : Split(values["favorites"], '|'))
            if (const std::string a = Address(one); !a.empty() && !Holds(favorites, a) && favorites.size() < kMaxFavorites)
                favorites.push_back(a);
        for (const std::string& one : Split(values["recent"], '|'))
            if (const std::string a = Address(one); !a.empty() && !Holds(recent, a) && recent.size() < kMaxRecent)
                recent.push_back(a);
    }
    bool Save() const {
        std::ofstream out(file, std::ios::trunc | std::ios::binary);
        out << "name=" << name << "\nselected=" << selected << "\ntab=" << tab << "\nfavorites=" << Joined(favorites)
            << "\nrecent=" << Joined(recent) << '\n';
        return static_cast<bool>(out);
    }
};

std::vector<Listed> ReadList(const fs::path& file) {
    std::vector<Listed> out;
    std::ifstream in(file, std::ios::binary);
    std::string line;
    bool first = true;
    while (std::getline(in, line) && out.size() < kMaxListed) {
        if (first && line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
        first = false;
        line = Trimmed(line);
        if (line.empty() || line[0] == '#') continue;
        const size_t space = line.find_first_of(" \t");
        const std::string address = Address(line.substr(0, space));
        if (address.empty()) continue;
        out.push_back({address, space == std::string::npos ? "" : Trimmed(line.substr(space))});
    }
    return out;
}

// The public list's host:port from lista.txt beside the exe, or "" when there is none.
std::string ListAddress(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (first && line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
        first = false;
        line = Trimmed(line);
        if (line.empty() || line[0] == '#') continue;
        std::string host;
        uint16_t port = 0;
        return mdmp::list::ParseAddress(line, &host, &port) ? host + ":" + std::to_string(port) : std::string();
    }
    return {};
}

// ---------------------------------------------------------------- who the servers are, asked on a thread of its own
struct Status {
    bool asked = false, answered = false, keyChanged = false, known = false;
    mdmp::ServerInfo info;
};

class Asker {
public:
    // `list`: the public list's host:port, or "" for none. Everything goes on this one thread: the encryption is not
    // made for two at once.
    Asker(fs::path trust, std::string list)
        : trust_(std::move(trust)), list_(std::move(list)), thread_([this] { Run(); }) {}
    ~Asker() {
        quit_ = true;
        thread_.join();
    }
    void Want(std::vector<std::string> addresses) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (addresses != wanted_) {
            wanted_ = std::move(addresses);
            now_ = true;
        }
    }
    void Now() { now_ = true; }
    // the public list's servers, once more came; true then
    bool TakePublic(std::vector<Listed>* out, std::string* said) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!publicChanged_) return false;
        publicChanged_ = false;
        *out = public_;
        *said = publicSaid_;
        return true;
    }
    // what is known; true when something changed since the last call
    bool Take(std::map<std::string, Status>* out) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!changed_) return false;
        changed_ = false;
        *out = statuses_;
        return true;
    }

private:
    void FetchList() {
        std::vector<mdmp::list::Entry> entries;
        std::string error;
        const bool got = mdmp::list::Fetch(list_, kListTimeoutMs, &entries, &error);
        std::vector<Listed> found;
        for (const auto& e : entries) {
            if (e.protocol != mdmp::kProtocolVersion || found.size() >= kMaxPublic) continue;
            const std::string address = Address(e.host + ":" + std::to_string(e.port));
            if (!address.empty()) found.push_back({address, e.name});
        }
        std::lock_guard<std::mutex> lock(mutex_);
        if (got) public_ = std::move(found);  // when it does not answer, the last servers stay
        const size_t n = public_.size();
        const char* word = n == 1 ? "serwer"
                           : n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14) ? "serwery"
                                                                                          : "serwerów";
        publicSaid_ = got ? "Lista publiczna: " + std::to_string(n) + " " + word + " w tej wersji."
                          : "Lista publiczna nie odpowiada (" + error + ").";
        publicChanged_ = true;
    }

    void Run() {
        uint64_t listed = 0;  // when the list was asked last (GetTickCount64)
        while (!quit_) {
            if (!list_.empty() && (!listed || GetTickCount64() - listed >= kListEveryMs)) {
                FetchList();
                listed = GetTickCount64();
            }
            std::vector<std::string> round;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                round = wanted_;
            }
            now_ = false;
            for (const std::string& address : round) {
                if (quit_ || now_) break;  // the list changed: the new one is asked from its beginning
                std::string host;
                uint16_t port = 7777;
                if (!mdmp::SplitAddress(address, &host, &port)) continue;
                Status status;
                status.asked = true;
                status.answered = mdmp::QueryServer(host, port, kQueryTimeoutMs, &status.info);
                const std::string remembered = mdmp::KnownServerKey(trust_, host, port);
                status.known = !remembered.empty();
                status.keyChanged = status.answered && status.known && remembered != status.info.fingerprint;
                std::lock_guard<std::mutex> lock(mutex_);
                statuses_[address] = status;
                changed_ = true;
            }
            for (uint32_t waited = 0; waited < kQueryEveryMs && !quit_ && !now_; waited += 100) Sleep(100);
        }
    }

    fs::path trust_;
    std::string list_;
    std::mutex mutex_;
    std::vector<Listed> public_;
    std::string publicSaid_;
    bool publicChanged_ = false;
    std::vector<std::string> wanted_;
    std::map<std::string, Status> statuses_;
    bool changed_ = false;
    std::atomic<bool> quit_{false}, now_{false};
    std::thread thread_;
};

// ---------------------------------------------------------------- the console launcher, run for a start of the game
// An argument as CommandLineToArgvW and the C runtime read it back.
std::wstring Quoted(const std::wstring& argument) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            slashes++;
            continue;
        }
        if (c == L'"') out.append(slashes * 2 + 1, L'\\');
        else out.append(slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

class Starter {
public:
    ~Starter() {
        if (thread_.joinable()) thread_.detach();  // the game's start goes on without this window
    }
    bool Busy() const { return busy_; }
    bool Start(const fs::path& console, const std::string& server, const std::string& name, std::string* error) {
        if (busy_) return false;
        if (thread_.joinable()) thread_.join();
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        HANDLE read = nullptr, write = nullptr;
        if (!CreatePipe(&read, &write, &inherit, 0)) {
            *error = "Nie można utworzyć potoku.";
            return false;
        }
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
        std::wstring command = Quoted(console.wstring()) + L" --server " + Quoted(Wide(server)) + L" --name " + Quoted(Wide(name));
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = write;
        startup.hStdError = write;
        PROCESS_INFORMATION process{};
        const BOOL made = CreateProcessW(console.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                         console.parent_path().c_str(), &startup, &process);
        CloseHandle(write);
        if (!made) {
            CloseHandle(read);
            *error = "Nie można uruchomić " + Utf8(console.filename().wstring()) + " (błąd Windows " +
                     std::to_string(GetLastError()) + ").";
            return false;
        }
        CloseHandle(process.hThread);
        busy_ = true;
        thread_ = std::thread([this, read, handle = process.hProcess] { Follow(read, handle); });
        return true;
    }
    // the lines it printed; `ended` and `code` once, when it is over
    std::vector<std::string> Take(bool* ended, unsigned long* code) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::string> out;
        out.swap(lines_);
        *ended = ended_;
        *code = code_;
        ended_ = false;
        return out;
    }

private:
    void Follow(HANDLE read, HANDLE process) {
        std::string pending;
        char bytes[512];
        DWORD got = 0;
        while (ReadFile(read, bytes, sizeof(bytes), &got, nullptr) && got) {
            pending.append(bytes, got);
            for (size_t end = pending.find('\n'); end != std::string::npos; end = pending.find('\n')) {
                Add(Trimmed(pending.substr(0, end)));
                pending.erase(0, end + 1);
            }
        }
        if (!Trimmed(pending).empty()) Add(Trimmed(pending));
        CloseHandle(read);
        WaitForSingleObject(process, INFINITE);
        DWORD code = 1;
        GetExitCodeProcess(process, &code);
        CloseHandle(process);
        std::lock_guard<std::mutex> lock(mutex_);
        ended_ = true;
        code_ = code;
        busy_ = false;
    }
    void Add(const std::string& line) {
        if (line.empty()) return;
        std::lock_guard<std::mutex> lock(mutex_);
        lines_.push_back(line);
    }

    std::mutex mutex_;
    std::vector<std::string> lines_;
    bool ended_ = false;
    unsigned long code_ = 0;
    std::atomic<bool> busy_{false};
    std::thread thread_;
};

// ---------------------------------------------------------------- the updates, on a thread of their own
class Updater {
public:
    enum class State { Off, Checking, Downloading, Installed, Current, Failed };
    ~Updater() {
        if (thread_.joinable()) thread_.join();
    }
    void Start(const fs::path& home) {
        const std::vector<std::string> feed = mdmp::update::FeedAddresses(home);
        if (feed.empty()) return;
        Set(State::Checking, "");
        thread_ = std::thread([this, home, feed] { Run(home, mdmp::update::HttpFetch(feed)); });
    }
    State Now(std::string* said, int* percent) {
        std::lock_guard<std::mutex> lock(mutex_);
        *said = said_;
        *percent = percent_;
        return state_;
    }
    bool Busy() {
        std::lock_guard<std::mutex> lock(mutex_);
        return state_ == State::Checking || state_ == State::Downloading;
    }

private:
    void Set(State state, const std::string& said) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_ = state;
        said_ = said;
    }
    void Run(const fs::path& home, const mdmp::update::Fetch& fetch) {
        std::string text, error;
        mdmp::update::Release release;
        if (!fetch("latest.txt", mdmp::update::kMaxReleaseText + 200, &text, &error))
            return Set(State::Failed, "Nie można sprawdzić aktualizacji: " + error + ".");
        if (!mdmp::update::Read(text, mdmp::update::PublicKey(), &release, &error))
            return Set(State::Failed, "Aktualizacja odrzucona: " + error + ".");
        const uint64_t installed = mdmp::update::InstalledBuild(home);
        if (release.build < installed) return Set(State::Current, "");  // never back to an older one
        const auto changed = mdmp::update::Changed(home, release);
        if (changed.empty()) return Set(State::Current, release.version);
        Set(State::Downloading, release.version);
        const auto progress = [this](uint64_t done, uint64_t total) {
            std::lock_guard<std::mutex> lock(mutex_);
            percent_ = total ? static_cast<int>(done * 100 / total) : 100;
        };
        if (!mdmp::update::Install(home, release, changed, fetch, progress, &error))
            return Set(State::Failed, "Aktualizacja do " + release.version + " się nie udała: " + error + ".");
        Set(State::Installed, release.version);
    }

    std::mutex mutex_;
    State state_ = State::Off;
    std::string said_;
    int percent_ = 0;
    std::thread thread_;
};

// ---------------------------------------------------------------- the files servers left here
fs::path CacheFolder() {
    const fs::path home = mdmp::ClientDirectory();
    return home.empty() ? fs::path() : home / "cache";
}
void Measure(const fs::path& folder, uint64_t* bytes, size_t* files) {
    *bytes = 0;
    *files = 0;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(folder, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code one;
        if (!it->is_regular_file(one)) continue;
        const uint64_t size = it->file_size(one);
        if (!one) *bytes += size;
        (*files)++;
    }
}
std::string SizeText(uint64_t bytes) {
    char text[32];
    if (bytes < 1024 * 1024) std::snprintf(text, sizeof(text), "%.0f KB", bytes / 1024.0);
    else std::snprintf(text, sizeof(text), "%.1f MB", bytes / 1024.0 / 1024.0);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

// ---------------------------------------------------------------- the window
struct App {
    HWND window = nullptr;
    std::unique_ptr<mdmp::ui::RendererDx12> renderer;
    mdmp::ui::Runtime runtime;
    SystemInterface_Win32 platform;
    TextInputMethodEditor_Win32 ime;
    bool running = true;

    fs::path home;
    Kept kept;
    std::vector<Listed> listed;   // from servers.txt
    std::vector<Listed> publics;  // from the public list
    std::map<std::string, Status> statuses;
    std::unique_ptr<Asker> asker;
    Starter starter;
    Updater updater;
    Updater::State updating = Updater::State::Off;  // as last said
    bool justUpdated = false;                        // started by an update: it does not start itself again
    bool checking = false;                           // --shot: nothing opens beside the window
    bool restart = false;
    std::deque<std::string> log;
    std::vector<std::string> rows;  // the addresses of the open tab, as the window shows them
    std::string typedName, directNote, cacheText;
    bool logMoved = true;
    std::string shown;  // the data the window has
    std::string publicSaid;  // what the public list said last

    float Scale() const { return GetDpiForWindow(window) / 96.0f; }

    void Say(const std::string& line) {
        log.push_back(line);
        while (log.size() > kMaxLog) log.pop_front();
        logMoved = true;
    }

    std::string NameOf(const std::string& address) const {
        const auto status = statuses.find(address);
        if (status != statuses.end() && status->second.answered && !status->second.info.name.empty())
            return status->second.info.name;
        for (const auto* list : {&listed, &publics})
            for (const Listed& one : *list)
                if (one.address == address && !one.name.empty()) return one.name;
        return address;
    }

    // every address the launcher keeps, the package's first, then the public list's
    std::vector<std::string> All() const {
        std::vector<std::string> out;
        auto add = [&out](const std::string& a) {
            if (!a.empty() && !Holds(out, a)) out.push_back(a);
        };
        for (const Listed& one : listed) add(one.address);
        for (const Listed& one : publics) add(one.address);
        for (const std::string& a : kept.favorites) add(a);
        for (const std::string& a : kept.recent) add(a);
        add(kept.selected);
        return out;
    }

    std::vector<std::string> Rows() const {
        if (kept.tab == "favorites") return kept.favorites;
        if (kept.tab == "direct") return kept.recent;
        if (kept.tab == "data") return {};
        return All();
    }

    std::string Data() {
        rows = Rows();
        std::string out = "{\"tab\":" + Json(kept.tab) + ",\"version\":" + Json(std::string("wersja ") + mdmp::kClientVersion);
        out += ",\"rows\":[";
        for (size_t i = 0; i < rows.size(); i++) {
            const std::string& address = rows[i];
            const auto found = statuses.find(address);
            const Status status = found == statuses.end() ? Status() : found->second;
            std::string state = "unknown", players = "…", time = "";
            if (status.answered) {
                state = status.keyChanged || status.info.protocol != mdmp::kProtocolVersion ? "wrong" : "on";
                players = std::to_string(status.info.players) + "/" + std::to_string(status.info.maxPlayers);
                time = std::to_string(status.info.ping) + " ms";
            } else if (status.asked) {
                state = "off";
                players = "—";
                time = "brak";
            }
            out += std::string(i ? "," : "") + "{\"i\":" + Json(std::to_string(i)) + ",\"name\":" + Json(NameOf(address)) +
                   ",\"players\":" + Json(players) + ",\"time\":" + Json(time) + ",\"state\":" + Json(state) +
                   ",\"chosen\":" + Json(address == kept.selected) + ",\"star\":" + Json(Holds(kept.favorites, address)) + "}";
        }
        out += "]";

        const std::string& address = kept.selected;
        const auto found = statuses.find(address);
        const Status status = found == statuses.end() ? Status() : found->second;
        std::string line = "Wybierz serwer z listy.", note, key, players;
        bool good = false;
        if (!address.empty()) {
            if (!status.asked) {
                line = "Pytam serwer…";
            } else if (!status.answered) {
                line = "Serwer nie odpowiada.";
            } else if (status.info.protocol != mdmp::kProtocolVersion) {
                line = "Inna wersja platformy (protokół " + std::to_string(status.info.protocol) + ", tu " +
                       std::to_string(mdmp::kProtocolVersion) + ").";
            } else if (status.keyChanged) {
                line = "Klucz serwera jest INNY niż zapamiętany. Klient się z nim nie połączy.";
                note = "Może to być inny komputer udający ten serwer. Jeśli właściciel potwierdzi nowy klucz, usuń wpis " +
                       address + " z known_servers.txt.";
            } else {
                line = "Serwer działa.";
                good = true;
                note = status.known ? "Klucz zgodny z zapamiętanym." : "Pierwsze połączenie: klient zapamięta ten klucz.";
            }
            if (status.answered) {
                players = "Gracze: " + std::to_string(status.info.players) + " z " + std::to_string(status.info.maxPlayers) +
                          "  ·  ping: " + std::to_string(status.info.ping) + " ms";
                key = status.info.fingerprint;
            }
        }
        out += ",\"hasServer\":" + std::string(Json(!address.empty()));
        out += ",\"serverName\":" + Json(address.empty() ? std::string() : NameOf(address));
        out += ",\"serverAddress\":" + Json(address) + ",\"serverState\":" + Json(line) + ",\"serverGood\":" + Json(good);
        out += ",\"serverNote\":" + Json(note) + ",\"serverPlayers\":" + Json(players) + ",\"serverKey\":" + Json(key);
        out += ",\"favorite\":" + std::string(Json(Holds(kept.favorites, address)));
        std::string said;
        int percent = 0;
        const Updater::State state = updater.Now(&said, &percent);
        const std::string label = state == Updater::State::Downloading ? "Pobieram " + std::to_string(percent) + "%"
                                  : state == Updater::State::Checking  ? "Sprawdzam…"
                                  : starter.Busy()                     ? "Uruchamianie…"
                                                                       : "Graj";
        out += ",\"busy\":" + std::string(Json(starter.Busy() || updater.Busy()));
        out += ",\"playLabel\":" + Json(label);
        out += ",\"directNote\":" + Json(directNote) + ",\"cacheText\":" + Json(cacheText);
        out += ",\"log\":[";
        for (size_t i = 0; i < log.size(); i++) out += std::string(i ? "," : "") + "{\"text\":" + Json(log[i]) + "}";
        return out + "]}";
    }

    void Update() {
        const std::string data = Data();
        if (data == shown) return;
        shown = data;
        std::string error;
        if (!runtime.SetData(kWindow, data, &error)) Say("Okno: " + error);
    }

    void Choose(const std::string& address) {
        kept.selected = address;
        kept.Save();
        asker->Want(All());
    }

    void SetTab(const std::string& tab) {
        kept.tab = tab;
        directNote.clear();
        if (tab == "data") MeasureCache();
        kept.Save();
    }

    void MeasureCache() {
        uint64_t bytes = 0;
        size_t files = 0;
        Measure(CacheFolder(), &bytes, &files);
        cacheText = files ? "Pliki okien z serwerów: " + std::to_string(files) + " (" + SizeText(bytes) + ")."
                          : "Żaden serwer nie zostawił tu plików.";
    }

    // a zip on the desktop that a player can send with a bug report (report.h)
    void CollectLogs() {
        wchar_t* known = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &known))) return Say("Nie można znaleźć pulpitu.");
        const fs::path desktop = known;
        CoTaskMemFree(known);
        std::string profile;
        wchar_t buffer[32768];
        if (const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", buffer, 32768); n && n < 32768) profile = Utf8(buffer);
        SYSTEMTIME t;
        GetLocalTime(&t);
        char stamp[32];
        std::snprintf(stamp, sizeof(stamp), "%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                      t.wSecond);
        std::string said;
        for (const std::string& line : log) said += line + "\r\n";
        std::string info = std::string("MDMP ") + mdmp::kClientVersion + ", protokol " +
                           std::to_string(mdmp::kProtocolVersion) + ", wydanie " +
                           std::to_string(mdmp::update::InstalledBuild(home)) + "\r\nWybrany serwer: " + kept.selected +
                           "\r\nWindows, kompilacja: ";
        wchar_t windows[64]{};
        DWORD size = sizeof(windows);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"CurrentBuildNumber",
                         RRF_RT_REG_SZ, nullptr, windows, &size) == ERROR_SUCCESS)
            info += Utf8(windows);
        // whether the game itself crashed lately: only the names and times of its reports, never what is in them
        info += "\r\nAwarie gry (ostatnie raporty):\r\n";
        if (const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, 32768); n && n < 32768) {
            std::error_code ec;
            std::vector<fs::path> crashes;
            for (fs::directory_iterator it(fs::path(buffer) / L"Medieval_Dynasty" / L"Saved" / L"Crashes", ec);
                 !ec && it != fs::directory_iterator(); it.increment(ec))
                crashes.push_back(it->path());
            std::sort(crashes.begin(), crashes.end(), [](const fs::path& a, const fs::path& b) {
                std::error_code one, two;
                return fs::last_write_time(a, one) > fs::last_write_time(b, two);
            });
            for (size_t i = 0; i < crashes.size() && i < 5; i++) {
                WIN32_FILE_ATTRIBUTE_DATA data{};
                SYSTEMTIME utc{}, local{};
                if (!GetFileAttributesExW(crashes[i].c_str(), GetFileExInfoStandard, &data) ||
                    !FileTimeToSystemTime(&data.ftLastWriteTime, &utc) ||
                    !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
                    continue;
                char when[32];
                std::snprintf(when, sizeof(when), "%04u-%02u-%02u %02u:%02u", local.wYear, local.wMonth, local.wDay,
                              local.wHour, local.wMinute);
                info += std::string("  ") + when + "\r\n";
            }
        }
        std::vector<std::pair<std::string, std::string>> files{{"info.txt", info}, {"launcher.log", said}};
        const std::string client = mdmp::report::Tail(mdmp::ClientDirectory() / "client.log", mdmp::report::kMaxLog);
        files.push_back({"client.log", client.empty() ? "(klient nie zostawil logu)\r\n" : client});
        for (auto& [name, content] : files) content = mdmp::report::Redacted(content, profile);
        const fs::path made = desktop / (std::string("MDMP-zgloszenie-") + stamp + ".zip");
        std::string error;
        if (!mdmp::report::WriteZip(made, files, &error)) return Say("Nie można zapisać zgłoszenia: " + error);
        Say("Na pulpicie: " + Utf8(made.filename().wstring()) +
            ". Są w nim log klienta, ten dziennik i wersje (bez haseł i zapisów gry). Wyślij go razem z opisem błędu.");
        if (checking) return;
        const std::wstring select = L"/select," + Quoted(made.wstring());
        ShellExecuteW(window, L"open", L"explorer.exe", select.c_str(), nullptr, SW_SHOWNORMAL);
    }

    void ClearCache() {
        const fs::path cache = CacheFolder();
        // only ever the client's own folder of downloaded files
        if (starter.Busy() || cache.empty() || cache.filename() != "cache") return;
        if (MessageBoxW(window,
                        L"Usunąć pobrane pliki okien serwerów?\n\nPobiorą się znowu, gdy wejdziesz na serwer. Nie usuwaj ich, "
                        L"gdy gra z klientem jest uruchomiona.",
                        L"Medieval Dynasty Multiplayer", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return;
        std::error_code ec;
        fs::remove_all(cache, ec);
        Say(ec ? "Nie udało się usunąć wszystkich plików (może gra jest uruchomiona?)." : "Usunięto pobrane pliki serwerów.");
        MeasureCache();
    }

    // what the updater has come to, said once; after an update the launcher starts itself again
    void FromUpdater() {
        std::string said;
        int percent = 0;
        const Updater::State state = updater.Now(&said, &percent);
        if (state == updating) return;
        updating = state;
        if (state == Updater::State::Downloading) Say("Jest nowa wersja " + said + ": pobieram…");
        if (state == Updater::State::Failed) Say(said + " Możesz grać na tym, co jest.");
        if (state == Updater::State::Current && !said.empty()) Say("Masz najnowszą wersję " + said + ".");
        if (state == Updater::State::Installed) {
            Say("Zaktualizowano do wersji " + said + ".");
            if (justUpdated) return Say("Uruchom launcher jeszcze raz, żeby użyć nowych plików.");
            restart = true;
            running = false;
        }
    }

    void Play(const std::string& address) {
        if (starter.Busy() || updater.Busy()) return;
        if (address.empty()) return Say("Najpierw wybierz serwer.");
        const std::string name = Trimmed(typedName);
        if (!mdmp::IsPlayerName(name))
            return Say("Wpisz nick: od 1 do " + std::to_string(mdmp::kMaxName) + " znaków.");
        kept.name = name;
        kept.selected = address;
        kept.recent.erase(std::remove(kept.recent.begin(), kept.recent.end(), address), kept.recent.end());
        kept.recent.insert(kept.recent.begin(), address);
        if (kept.recent.size() > kMaxRecent) kept.recent.resize(kMaxRecent);
        if (!kept.Save()) Say("Nie można zapisać launcher.ini: ustawienia nie zostaną zapamiętane.");
        asker->Want(All());
        std::string error;
        Say("Łączę z " + address + " jako " + name + "…");
        if (!starter.Start(home / "mdmp_launcher.exe", address, name, &error)) Say(error);
    }

    void ToggleFavorite(const std::string& address) {
        if (address.empty()) return;
        auto& list = kept.favorites;
        if (Holds(list, address)) list.erase(std::remove(list.begin(), list.end(), address), list.end());
        else if (list.size() < kMaxFavorites) list.push_back(address);
        else Say("Za dużo ulubionych.");
        kept.Save();
        asker->Want(All());
    }

    void Act(const mdmp::ui::Action& action) {
        std::string typedAddress;
        for (const auto& [key, value] : action.values) {
            if (key == "nick") typedName = value;
            if (key == "address") typedAddress = value;
        }
        const std::string& what = action.action;
        if (what.starts_with("tab_")) return SetTab(what.substr(4));
        if (what.starts_with("row_")) {
            const size_t index = static_cast<size_t>(std::strtoul(what.c_str() + 4, nullptr, 10));
            if (index < rows.size() && !starter.Busy()) Choose(rows[index]);
            return;
        }
        if (what == "favorite") return ToggleFavorite(kept.selected);
        if (what == "play") return Play(kept.selected);
        if (what == "refresh") return asker->Now();
        if (what == "clear") return ClearCache();
        if (what == "logs") return CollectLogs();
        if (what == "direct" || what == "direct_favorite") {
            const std::string address = Address(typedAddress);
            if (address.empty()) {
                directNote = "Wpisz adres i port, np. 192.168.1.10:7777.";
                return;
            }
            directNote.clear();
            if (what == "direct_favorite") {
                if (!Holds(kept.favorites, address)) ToggleFavorite(address);
                Choose(address);
                directNote = "Dodano do ulubionych: " + address;
                return;
            }
            Choose(address);
            return Play(address);
        }
    }

    void FromStarter() {
        bool ended = false;
        unsigned long code = 0;
        for (const std::string& line : starter.Take(&ended, &code)) Say(line);
        if (!ended) return;
        if (code == 0) Say("Gotowe: klient jest w grze. Miłej gry!");
        else Say("Nie udało się wejść do gry (kod " + std::to_string(code) + "). Powód jest wyżej.");
    }

    // what was typed in the nick's field, also when no button was pressed since
    std::string FieldValue(const char* selector) const {
        if (Rml::ElementDocument* document = runtime.Document(kWindow))
            if (Rml::Element* field = document->QuerySelector(selector)) return field->GetAttribute<Rml::String>("value", "");
        return {};
    }

    void Frame() {
        if (!renderer || IsIconic(window)) return;
        if (!renderer->IsSwapchainValid()) renderer->RecreateSwapchain();
        if (!renderer->IsSwapchainValid()) return;
        runtime.Update();
        if (logMoved) {  // the newest line in sight
            if (Rml::ElementDocument* document = runtime.Document(kWindow))
                if (Rml::Element* box = document->QuerySelector(".log")) {
                    box->SetScrollTop(box->GetScrollHeight());
                    logMoved = false;
                }
        }
        renderer->BeginFrame();
        renderer->Clear();
        runtime.Render();
        renderer->EndFrame();
    }

    void Resized() {
        RECT inside{};
        GetClientRect(window, &inside);
        if (!renderer || inside.right <= 0 || inside.bottom <= 0) return;
        renderer->SetViewport(inside.right, inside.bottom);
        runtime.Resize(inside.right, inside.bottom, Scale());
        Frame();
    }
};
App* g_app = nullptr;

void SetInside(HWND window, float scale) {
    RECT rect{0, 0, static_cast<LONG>(kWidth * scale), static_cast<LONG>(kHeight * scale)};
    AdjustWindowRectExForDpi(&rect, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)), FALSE,
                             static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)), GetDpiForWindow(window));
    SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    App* app = g_app;
    if (!app) return DefWindowProcW(window, message, w, l);
    switch (message) {
    case WM_CLOSE: app->running = false; return 0;
    case WM_SIZE: app->Resized(); return 0;
    case WM_DPICHANGED: {
        const RECT* to = reinterpret_cast<const RECT*>(l);
        SetWindowPos(window, nullptr, to->left, to->top, to->right - to->left, to->bottom - to->top, SWP_NOZORDER | SWP_NOACTIVATE);
        app->Resized();
        return 0;
    }
    default:
        if (Rml::Context* context = app->runtime.InputContext())
            if (!RmlWin32::WindowProcedure(context, app->ime, window, message, w, l)) return 0;
        return DefWindowProcW(window, message, w, l);
    }
}

bool ReadAll(const fs::path& path, std::string* out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

int Fail(const std::wstring& why) {
    MessageBoxW(nullptr, (why + L"\n\nMożna też użyć launchera w konsoli: mdmp_launcher.exe --server adres:port --name nick").c_str(),
                L"Medieval Dynasty Multiplayer", MB_OK | MB_ICONERROR);
    return 1;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    fs::path shot;
    std::string shotTab, shotAct;
    bool updated = false;
    int shotWait = 4;
    int argc = 0;
    if (wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i + 1 < argc; i += 2) {
            const std::wstring key = argv[i];
            if (key == L"--shot") shot = argv[i + 1];
            else if (key == L"--tab") shotTab = Utf8(argv[i + 1]);
            else if (key == L"--wait") shotWait = std::clamp(_wtoi(argv[i + 1]), 1, 60);
            else if (key == L"--updated") updated = true;
            else if (key == L"--act") shotAct = Utf8(argv[i + 1]);
        }
        LocalFree(argv);
    }

    wchar_t self[32768];
    GetModuleFileNameW(nullptr, self, 32768);
    auto app = std::make_unique<App>();
    app->home = fs::path(self).parent_path();
    app->justUpdated = updated;
    app->checking = !shot.empty();
    mdmp::update::CleanUp(app->home);
    const fs::path files = app->home / "launcher_ui";

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = Procedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    windowClass.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                                        GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    windowClass.lpszClassName = L"mdmp_launcher";
    RegisterClassExW(&windowClass);
    app->window = CreateWindowExW(0, windowClass.lpszClassName, L"Medieval Dynasty Multiplayer",
                                  WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT, kWidth,
                                  kHeight, nullptr, nullptr, instance, nullptr);
    if (!app->window) return Fail(L"Nie można utworzyć okna.");
    // as large as the screen allows, when its scale would make the window taller than the screen
    float scale = app->Scale();
    MONITORINFO monitor{sizeof(monitor)};
    float fit = 1;
    if (GetMonitorInfoW(MonitorFromWindow(app->window, MONITOR_DEFAULTTOPRIMARY), &monitor)) {
        const float width = static_cast<float>(monitor.rcWork.right - monitor.rcWork.left) - 20;
        const float height = static_cast<float>(monitor.rcWork.bottom - monitor.rcWork.top) - 60;
        fit = std::min({1.0f, width / (kWidth * scale), height / (kHeight * scale)});
    }
    SetInside(app->window, scale * fit);

    Backend::RmlRendererSettings settings{};
    settings.vsync = true;
    settings.msaa_sample_count = RMLUI_RENDER_BACKEND_FIELD_MSAA_SAMPLE_COUNT;
    app->renderer = std::make_unique<mdmp::ui::RendererDx12>(app->window, settings);
    if (!*app->renderer) return Fail(L"Nie można uruchomić DirectX 12.");
    app->platform.SetWindow(app->window);

    std::string problems;
    mdmp::ui::Settings ui;
    ui.platform = &app->platform;
    ui.log = [&problems](const std::string& line) { problems += line + "\n"; };
    ui.read = [&files](const std::string& path, std::string* bytes) {
        if (path.find("..") != std::string::npos) return false;
        return ReadAll(files / fs::path(Wide(path)), bytes);
    };
    std::string error;
    if (!app->runtime.Start(app->renderer.get(), std::move(ui), &error)) return Fail(Wide(error));
    Rml::SetTextInputHandler(&app->ime);
    app->runtime.LoadSystemFonts();
    app->runtime.LoadFonts({"rp_theme/fonts/cinzel.ttf", "rp_theme/fonts/alegreya.ttf"});

    app->kept.file = app->home / "launcher.ini";
    app->kept.Load();
    if (!shotTab.empty()) app->kept.tab = shotTab;
    app->listed = ReadList(app->home / "servers.txt");
    if (app->kept.selected.empty() && !app->listed.empty()) app->kept.selected = app->listed[0].address;
    app->typedName = app->kept.name;
    if (app->kept.tab == "data") app->MeasureCache();
    app->asker = std::make_unique<Asker>(mdmp::ClientDirectory() / "known_servers.txt", ListAddress(app->home / "lista.txt"));
    app->asker->Want(app->All());
    if (!fs::exists(app->home / "mdmp_launcher.exe") || !fs::exists(app->home / "mdmp_client.dll"))
        app->Say("Obok brakuje mdmp_launcher.exe albo mdmp_client.dll: rozpakuj całą paczkę.");
    else app->Say("Wybierz serwer, wpisz nick i naciśnij „Graj”. Grę uruchomi Steam.");
    if (shot.empty()) app->updater.Start(app->home);

    app->shown = app->Data();
    if (!app->runtime.Show(kWindow, kWindowFile, true, app->shown, &error))
        return Fail(L"Brakuje plików okna (folder launcher_ui): " + Wide(error));
    if (Rml::ElementDocument* document = app->runtime.Document(kWindow))
        if (Rml::Element* field = document->QuerySelector("input.nick")) field->SetAttribute("value", app->kept.name);

    g_app = app.get();
    app->Resized();
    // the interface's own pixels for every dp, so the whole window fits a small screen
    if (fit < 1) {
        RECT inside{};
        GetClientRect(app->window, &inside);
        app->runtime.Resize(inside.right, inside.bottom, scale * fit);
    }
    ShowWindow(app->window, show == SW_HIDE ? SW_SHOWNORMAL : show);

    const auto started = std::chrono::steady_clock::now();
    int exitCode = 0;
    while (app->running) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        mdmp::ui::Action action;
        while (app->runtime.TakeAction(&action)) app->Act(action);
        app->typedName = app->FieldValue("input.nick");
        app->asker->Take(&app->statuses);
        if (std::string said; app->asker->TakePublic(&app->publics, &said)) {
            app->asker->Want(app->All());
            if (said != app->publicSaid) app->Say(said);
            app->publicSaid = said;
        }
        app->FromStarter();
        app->FromUpdater();
        app->Update();
        app->Frame();
        if (IsIconic(app->window)) Sleep(50);
        if (!shot.empty() && !shotAct.empty() && std::chrono::steady_clock::now() - started > std::chrono::seconds(1)) {
            app->Act({kWindow, shotAct, {}});
            shotAct.clear();
        }
        if (!shot.empty() && std::chrono::steady_clock::now() - started > std::chrono::seconds(shotWait)) {
            app->Frame();
            app->Frame();
            Sleep(150);  // Windows composes what was presented a moment later
            exitCode = mdmp::ui::SaveWindowPicture(app->window, shot) && problems.empty() ? 0 : 3;
            if (!problems.empty()) std::ofstream(shot.string() + ".txt") << problems;
            app->running = false;
        }
    }
    if (const std::string name = Trimmed(app->typedName); shot.empty() && mdmp::IsPlayerName(name) && name != app->kept.name) {
        app->kept.name = name;
        app->kept.Save();
    }
    g_app = nullptr;
    app->asker.reset();
    Rml::SetTextInputHandler(nullptr);
    app->runtime.Stop();
    app->renderer.reset();
    DestroyWindow(app->window);
    if (app->restart) {  // the new files, from the start
        std::wstring command = Quoted(self) + L" --updated 1";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (CreateProcessW(self, command.data(), nullptr, nullptr, FALSE, 0, nullptr, app->home.c_str(), &startup,
                           &process)) {
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
    }
    return exitCode;
}
