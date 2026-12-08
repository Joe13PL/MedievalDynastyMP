#include "crash.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
// after windows.h
#include <dbghelp.h>
#include <csignal>
#else
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace mdmp::crash {
namespace {

// Everything the handler needs is made ready here: once the process has crashed, nothing is allocated.
char g_folder[512];
char g_header[256];

// "<folder>/crash-YYYYMMDD-HHMMSS<extension>" into `out`, without the C library's allocating functions
void Name(char* out, size_t size, const char* extension) {
    std::time_t now = std::time(nullptr);
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    std::snprintf(out, size, "%s/crash-%04d%02d%02d-%02d%02d%02d%s", g_folder, t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                  t.tm_hour, t.tm_min, t.tm_sec, extension);
}

#ifdef _WIN32
volatile LONG g_writing = 0;

void Write(EXCEPTION_POINTERS* exception, const char* why) {
    if (InterlockedExchange(&g_writing, 1)) return;  // one report, even when two threads crash at once
    char text[600], dump[600];
    Name(text, sizeof(text), ".txt");
    Name(dump, sizeof(dump), ".dmp");
    HANDLE file = CreateFileA(dump, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool dumped = false;
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION info{GetCurrentThreadId(), exception, FALSE};
        dumped = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
                                   static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory |
                                                              MiniDumpWithDataSegs),
                                   exception ? &info : nullptr, nullptr, nullptr) != FALSE;
        CloseHandle(file);
    }
    FILE* out = nullptr;
    if (fopen_s(&out, text, "w") == 0 && out) {
        std::fprintf(out, "%s\n%s\n", g_header, why);
        if (exception && exception->ExceptionRecord) {
            const auto* record = exception->ExceptionRecord;
            HMODULE module = nullptr;
            char path[MAX_PATH] = "?";
            const auto address = reinterpret_cast<uintptr_t>(record->ExceptionAddress);
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(record->ExceptionAddress), &module))
                GetModuleFileNameA(module, path, sizeof(path));
            std::fprintf(out, "exception 0x%08lX at %s+0x%llx\n", record->ExceptionCode, path,
                         static_cast<unsigned long long>(address - reinterpret_cast<uintptr_t>(module)));
        }
        std::fprintf(out, "minidump: %s\n", dumped ? dump : "could not be written");
        std::fclose(out);
    }
    std::fprintf(stderr, "\nTHE SERVER CRASHED: report %s%s%s\n", text, dumped ? " and " : "", dumped ? dump : "");
    std::fflush(stderr);
}

LONG WINAPI OnException(EXCEPTION_POINTERS* exception) {
    Write(exception, "an exception nobody caught");
    return EXCEPTION_EXECUTE_HANDLER;  // the process ends, without Windows' own crash window
}

void OnAbort(int) {
    Write(nullptr, "abort (a failed check, or an exception C++ could not hand on)");
    std::_Exit(3);
}
#else
volatile sig_atomic_t g_writing = 0;
char g_stack[64 * 1024];  // its own, so that a stack overflow can be reported too

void Put(int fd, const char* text) {
    if (fd >= 0) (void)!write(fd, text, std::strlen(text));
}

void OnSignal(int signal, siginfo_t* info, void*) {
    if (!g_writing) {
        g_writing = 1;
        char text[600];
        Name(text, sizeof(text), ".txt");
        const int fd = open(text, O_WRONLY | O_CREAT | O_TRUNC, 0640);
        char line[160];
        std::snprintf(line, sizeof(line), "signal %d (%s) at address %p\n", signal,
                      signal == SIGSEGV   ? "segmentation fault"
                      : signal == SIGBUS  ? "bus error"
                      : signal == SIGFPE  ? "arithmetic error"
                      : signal == SIGILL  ? "illegal instruction"
                      : signal == SIGABRT ? "abort"
                                          : "?",
                      info ? info->si_addr : nullptr);
        Put(fd, g_header);
        Put(fd, "\n");
        Put(fd, line);
        Put(fd, "the stack (addr2line -e mdmp_server -f -C <address> for the lines):\n");
        void* frames[64];
        const int count = backtrace(frames, 64);
        if (fd >= 0) backtrace_symbols_fd(frames, count, fd);
        if (fd >= 0) close(fd);
        Put(2, "\nTHE SERVER CRASHED: report ");
        Put(2, text);
        Put(2, "\n");
        Put(2, line);
        backtrace_symbols_fd(frames, count, 2);  // also into the journal
    }
    raise(signal);  // SA_RESETHAND: now as the system would have ended it
}
#endif

}  // namespace

void Install(const std::string& folder, const std::string& version) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    std::snprintf(g_folder, sizeof(g_folder), "%s", folder.c_str());
    std::time_t now = std::time(nullptr);
    char started[32] = "?";
    std::strftime(started, sizeof(started), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    std::snprintf(g_header, sizeof(g_header), "MDMP server crash report\nversion: %s\nstarted: %s", version.c_str(), started);
#ifdef _WIN32
    LoadLibraryA("dbghelp.dll");  // now, not once the process is in trouble
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(OnException);
    std::signal(SIGABRT, OnAbort);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#else
    void* warm[1];
    backtrace(warm, 1);  // its library is loaded now: the first call allocates
    stack_t alternate{};
    alternate.ss_sp = g_stack;
    alternate.ss_size = sizeof(g_stack);
    sigaltstack(&alternate, nullptr);
    struct sigaction action{};
    action.sa_sigaction = OnSignal;
    action.sa_flags = SA_SIGINFO | SA_RESETHAND | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (int signal : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT}) sigaction(signal, &action, nullptr);
#endif
}

std::vector<std::string> Reports(const std::string& folder) {
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.rfind("crash-", 0) == 0 && it->path().extension() == ".txt") names.push_back(name);
    }
    std::sort(names.rbegin(), names.rend());  // the name is the time
    return names;
}

}  // namespace mdmp::crash
