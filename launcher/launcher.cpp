// Console launcher: asks the server who it is, starts the game through Steam (or finds it running) and loads mdmp_client.dll into it.
// It changes no file of the game. For the length of the start it adds one setting to the user's Game.ini (logo_skip.h).
#include <windows.h>

#include <shellapi.h>
#include <tlhelp32.h>

#include <cstdio>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../client/core/paths.h"
#include "../shared/game_builds.h"
#include "logo_skip.h"

namespace {

constexpr wchar_t kGameExe[] = L"Medieval_Dynasty-Win64-Shipping.exe";
constexpr wchar_t kSteamUrl[] = L"steam://rungameid/1129580";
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

DWORD FindProcess(const std::wstring& exe) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    DWORD pid = 0;
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok && !pid; ok = Process32NextW(snapshot, &entry))
        if (_wcsicmp(entry.szExeFile, exe.c_str()) == 0) pid = entry.th32ProcessID;
    CloseHandle(snapshot);
    return pid;
}

bool HasModule(DWORD pid, const std::wstring& name) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    for (BOOL ok = Module32FirstW(snapshot, &entry); ok && !found; ok = Module32NextW(snapshot, &entry))
        found = _wcsicmp(entry.szModule, name.c_str()) == 0;
    CloseHandle(snapshot);
    return found;
}

// The file the process was started from; empty when Windows does not say.
std::wstring ProcessFile(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t path[32768];
    DWORD length = 32768;
    const bool ok = QueryFullProcessImageNameW(process, 0, path, &length) != 0;
    CloseHandle(process);
    return ok ? std::wstring(path, length) : std::wstring();
}

// Whether the running game is one the client was tested with (shared/game_builds.h). Says what it found.
bool TestedGame(DWORD pid) {
    const std::wstring file = ProcessFile(pid);
    const std::string hash = file.empty() ? std::string() : mdmp::FileSha256(file);
    if (const mdmp::GameBuild* build = mdmp::FindTestedGame(hash)) {
        std::printf("Game build: %s\n", build->version);
        return true;
    }
    if (hash.empty()) std::puts("The game's file cannot be read, so its build cannot be checked.");
    else std::printf("This build of the game was not tested with this client.\n  its SHA-256: %s\n", hash.c_str());
    std::string tested;
    for (const mdmp::GameBuild& build : mdmp::kTestedGames) tested += std::string(tested.empty() ? "" : ", ") + build.version;
    std::printf("  tested: %s\n", tested.c_str());
    return false;
}

struct WindowSearch {
    DWORD pid;
    bool found;
};
BOOL CALLBACK OnWindow(HWND window, LPARAM parameter) {
    auto* search = reinterpret_cast<WindowSearch*>(parameter);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == search->pid && IsWindowVisible(window)) search->found = true;
    return !search->found;
}
bool HasWindow(DWORD pid) {
    WindowSearch search{pid, false};
    EnumWindows(OnWindow, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

bool Inject(DWORD pid, const std::wstring& dll, std::string* error) {
    HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
    if (!process) {
        *error = "cannot open the game process (Windows error " + std::to_string(GetLastError()) + "; is the game run as administrator?)";
        return false;
    }
    auto fail = [&](const std::string& why) {
        *error = why;
        CloseHandle(process);
        return false;
    };
    BOOL wow = FALSE;
    if (!IsWow64Process(process, &wow) || wow) return fail("the target is not a 64-bit process");
    const size_t bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* memory = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!memory) return fail("cannot allocate memory in the game");
    if (!WriteProcessMemory(process, memory, dll.c_str(), bytes, nullptr)) {
        VirtualFreeEx(process, memory, 0, MEM_RELEASE);
        return fail("cannot write into the game");
    }
    // kernel32 has the same address in every 64-bit process of one boot session
    const auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
    HANDLE thread = CreateRemoteThread(process, nullptr, 0, loadLibrary, memory, 0, nullptr);
    if (!thread) {
        VirtualFreeEx(process, memory, 0, MEM_RELEASE);
        return fail("cannot start a thread in the game (Windows error " + std::to_string(GetLastError()) + ")");
    }
    const DWORD waited = WaitForSingleObject(thread, 15000);
    DWORD code = 0;
    GetExitCodeThread(thread, &code);
    CloseHandle(thread);
    if (waited != WAIT_OBJECT_0) return fail("the game did not load the DLL in time");  // the memory stays: the thread may still read it
    VirtualFreeEx(process, memory, 0, MEM_RELEASE);
    CloseHandle(process);
    if (!code) {  // the low half of the module handle
        *error = "the game could not load the DLL";
        return false;
    }
    return true;
}

int Usage() {
    std::puts("mdmp_launcher --server host[:port] --name NAME [options]\n"
              "  --query          only show what the server says\n"
              "  --no-start       do not start the game, only use a running one\n"
              "  --no-autojoin    stay in the game's main menu instead of going straight into the world\n"
              "  --any-game       load into a build of the game the client was not tested with (or anygame=1)\n"
              "  --process EXE    target process name (default: the game)\n"
              "  --dll PATH       default: mdmp_client.dll next to the launcher\n"
              "  --wait SECONDS   how long to wait for the game (default 180)\n"
              "Values may also stand in launcher.cfg next to the launcher (server=..., name=...).");
    return 2;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    wchar_t self[32768];
    GetModuleFileNameW(nullptr, self, 32768);
    const std::filesystem::path home = std::filesystem::path(self).parent_path();
    auto config = mdmp::ReadKeyValues(home / "launcher.cfg");

    std::string server = config["server"], name = config["name"];
    std::wstring processName = kGameExe, dll = (home / "mdmp_client.dll").wstring();
    bool queryOnly = false, start = true, autoJoin = config["autojoin"] != "0", anyGame = config["anygame"] == "1";
    int waitSeconds = 180;
    for (int i = 1; i < argc; i++) {
        const std::wstring a = argv[i];
        const bool more = i + 1 < argc;
        if (a == L"--server" && more) server = Utf8(argv[++i]);
        else if (a == L"--name" && more) name = Utf8(argv[++i]);
        else if (a == L"--process" && more) processName = argv[++i];
        else if (a == L"--dll" && more) dll = std::filesystem::absolute(argv[++i]).wstring();
        else if (a == L"--wait" && more) waitSeconds = _wtoi(argv[++i]);
        else if (a == L"--query") queryOnly = true;
        else if (a == L"--no-start") start = false;
        else if (a == L"--no-autojoin") autoJoin = false;
        else if (a == L"--any-game") anyGame = true;
        else return Usage();
    }
    std::string host;
    uint16_t port = 7777;
    if (!mdmp::SplitAddress(server, &host, &port)) return Usage();

    mdmp::ServerInfo info;
    if (!mdmp::QueryServer(host, port, 3000, &info)) {
        std::printf("No answer from %s:%u.\n", host.c_str(), port);
        return 1;
    }
    std::printf("Server: %s  (%u/%u players, protocol %u)\n", info.name.c_str(), info.players, info.maxPlayers, info.protocol);
    std::printf("Server key: %s\n", info.fingerprint.c_str());
    if (info.protocol != mdmp::kProtocolVersion) {
        std::printf("This launcher speaks protocol %u: update the client or the server.\n", mdmp::kProtocolVersion);
        return 1;
    }
    if (queryOnly) return 0;
    if (!mdmp::IsPlayerName(name)) {
        std::printf("A player name of 1 to %zu characters is needed (--name).\n", mdmp::kMaxName);
        return 2;
    }
    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::printf("Missing %s\n", Utf8(dll).c_str());
        return 1;
    }

    const auto directory = mdmp::ClientDirectory();  // where the DLL writes its log
    {
        std::ofstream session(std::filesystem::path(dll).parent_path() / "session.cfg", std::ios::trunc);
        session << "server=" << host << ':' << port << "\nname=" << name << "\nautojoin=" << (autoJoin ? 1 : 0) << '\n';
        if (!session) {
            std::puts("Cannot write session.cfg.");
            return 1;
        }
    }

    DWORD pid = FindProcess(processName);
    mdmp::LogoSkip logos(mdmp::LogoSkip::DefaultFile());  // puts Game.ini back when we leave, however we leave
    if (!pid) {
        if (!start) {
            std::printf("%s is not running.\n", Utf8(processName).c_str());
            return 1;
        }
        std::puts("Starting the game through Steam...");
        if (std::string why; processName == kGameExe && !logos.Apply(&why)) std::printf("The company logos will play: %s.\n", why.c_str());
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", kSteamUrl, nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
            std::puts("Steam did not take the start request.");
            return 1;
        }
        for (int i = 0; i < waitSeconds * 2; i++) {
            pid = FindProcess(processName);
            if (pid && HasWindow(pid)) break;
            Sleep(500);
        }
        if (!pid) {
            std::puts("The game did not appear.");
            return 1;
        }
        Sleep(3000);
    }

    const std::wstring dllName = std::filesystem::path(dll).filename().wstring();
    if (HasModule(pid, dllName)) {
        std::puts("The client is already loaded in this game. Restart the game to connect again.");
        return 1;
    }
    // an update of the game can move what the client reaches into: it is not loaded into a build nobody tried it in
    if (!TestedGame(pid)) {
        if (!anyGame) {
            std::puts("The client was not loaded. Update MDMP, or close the game and start the launcher with --any-game\n"
                      "to try anyway (the game may then crash; your saves stay blocked for as long as the client is in).");
            return 1;
        }
        std::puts("Loading anyway, as asked (--any-game).");
    }
    std::string error;
    if (!Inject(pid, dll, &error)) {
        std::printf("Loading failed: %s\n", error.c_str());
        return 1;
    }
    std::printf("Client loaded into process %lu. Log: %s\n", pid, Utf8((directory / "client.log").wstring()).c_str());
    return 0;
}
