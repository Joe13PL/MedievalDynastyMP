#include "game_thread.h"

#include <cwchar>

namespace mdmp::game {

namespace {
// one per process: the window procedure has no context argument
std::function<void()> g_tick;
GameThread::Filter g_filter;
std::atomic<WNDPROC> g_original{nullptr};
std::atomic<UINT> g_message{0};
std::atomic<bool> g_pending{false};
std::atomic<bool> g_active{false};
std::atomic<int> g_inside{0};
std::atomic<ULONGLONG> g_lastEnd{0};  // microseconds
// after a tick the next request waits this long: the message pump must run empty, however long a tick takes
constexpr ULONGLONG kMinGapUs = 3000;

ULONGLONG Microseconds() {
    static const LONGLONG frequency = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<ULONGLONG>(now.QuadPart / frequency * 1000000 + now.QuadPart % frequency * 1000000 / frequency);
}

struct Search {
    DWORD pid;
    HWND window;
};
BOOL CALLBACK OnWindow(HWND window, LPARAM parameter) {
    auto* search = reinterpret_cast<Search*>(parameter);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    wchar_t name[64] = {};
    if (pid == search->pid && IsWindowVisible(window) && GetClassNameW(window, name, 64) && std::wcscmp(name, L"UnrealWindow") == 0)
        search->window = window;
    return !search->window;
}
}  // namespace

LRESULT CALLBACK GameThread::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    g_inside++;
    LRESULT result = 0;
    if (message == g_message) {
        // reentry = something inside the tick pumps messages: skip
        static bool running = false;
        if (g_active && !running) {
            running = true;
            g_tick();
            running = false;
        }
        g_lastEnd = Microseconds();
        g_pending = false;
    } else {
        LRESULT filtered = 0;
        if (g_active && g_filter && g_filter(window, message, wParam, lParam, &filtered)) result = filtered;
        else result = CallWindowProcW(g_original, window, message, wParam, lParam);
    }
    g_inside--;
    return result;
}

bool GameThread::Install(std::function<void()> tick, Filter filter) {
    Search search{GetCurrentProcessId(), nullptr};
    EnumWindows(OnWindow, reinterpret_cast<LPARAM>(&search));
    if (!search.window) return false;
    g_tick = std::move(tick);
    g_filter = std::move(filter);
    g_message = RegisterWindowMessageW(L"MDMP.GameThreadTick");
    g_original = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(search.window, GWLP_WNDPROC));
    if (!g_message || !g_original.load()) return false;
    g_pending = false;
    g_active = true;
    if (!SetWindowLongPtrW(search.window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Procedure))) {
        g_active = false;
        return false;
    }
    window_ = search.window;
    thread_ = GetWindowThreadProcessId(search.window, nullptr);
    return true;
}

void GameThread::Request() {
    if (Microseconds() - g_lastEnd < kMinGapUs) return;
    if (window_ && !g_pending.exchange(true) && !PostMessageW(window_, g_message, 0, 0)) g_pending = false;
}

bool GameThread::Remove() {
    g_active = false;
    if (!window_) return true;
    const HWND window = window_;
    window_ = nullptr;
    if (!IsWindow(window)) return true;
    if (GetWindowLongPtrW(window, GWLP_WNDPROC) != reinterpret_cast<LONG_PTR>(&Procedure)) return false;
    SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_original.load()));
    // a round trip through the window's thread, then nobody is inside our procedure any more
    DWORD_PTR unused = 0;
    const bool answered = SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_NORMAL, 5000, &unused) != 0;
    for (int i = 0; i < 500 && g_inside; i++) Sleep(10);
    Sleep(100);
    return answered && !g_inside;
}

}  // namespace mdmp::game
