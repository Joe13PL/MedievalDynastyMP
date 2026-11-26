// Runs our code on the game thread without patching any code: Unreal creates its window on the game thread and handles window
// messages there once a frame, before the world is ticked. We subclass the window and post ourselves a message.
#pragma once
#include <windows.h>

#include <atomic>
#include <functional>

namespace mdmp::game {

class GameThread {
public:
    // Sees the window's other messages first, on the game thread. True = the game does not get this one, and *result is
    // what the window procedure returns.
    using Filter = std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT*)>;
    // `tick` runs on the game thread, at most once per Request(). False = the game window is not there (yet).
    bool Install(std::function<void()> tick, Filter filter = {});
    void Request();  // from any thread: run `tick` soon (requests do not pile up; 3 ms pause after a tick)
    // Takes the window procedure back. False = something else subclassed the window after us: the DLL must stay loaded.
    bool Remove();
    bool Installed() const { return window_ != nullptr && IsWindow(window_); }
    DWORD ThreadId() const { return thread_; }
    HWND Window() const { return window_; }

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    HWND window_ = nullptr;
    DWORD thread_ = 0;
};

}  // namespace mdmp::game
