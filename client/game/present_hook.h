// A way into the frames a DirectX 12 program shows: Present and ResizeBuffers of DXGI's swapchains, and the command
// queues' ExecuteCommandLists. Only entries of the virtual tables are replaced, and every call goes on to the function
// that was there. The tables belong to DXGI and Direct3D, so this also sees a swapchain that existed before, and the
// real one behind a wrapper such as the game's frame generation (XeFG). No code is changed.
//
// What it is for: to draw on a frame, the work must go to the queue the swapchain was made with. DXGI gives no way to
// ask for it, so it is read from the swapchain's memory, at the place a swapchain of our own keeps it, and believed only
// when it is a queue that was seen running work.
//
// One per process. Calls to the listener come on the presenting threads.
#pragma once
#include <string>
#include <vector>

struct IDXGISwapChain;
struct ID3D12CommandQueue;

namespace mdmp::game {

class PresentListener {
public:
    // Before a frame goes out. queue: the swapchain's own, or null while it is not known (then nothing may be drawn).
    virtual void OnPresent(IDXGISwapChain* swapchain, ID3D12CommandQueue* queue) = 0;
    // Before a swapchain's buffers change: every reference to them must be gone when this returns.
    virtual void OnResize(IDXGISwapChain* swapchain) = 0;

protected:
    ~PresentListener() = default;
};

class PresentHook {
public:
    PresentHook() = default;
    ~PresentHook();  // Remove()
    PresentHook(const PresentHook&) = delete;
    PresentHook& operator=(const PresentHook&) = delete;

    // Makes a small swapchain of its own, hidden, to find the tables and the queue's place. listener may be null: then
    // the hook only watches.
    bool Install(PresentListener* listener, std::string* error);
    bool Installed() const { return installed_; }
    // Puts the functions back. False if somebody replaced them after us, or a call is still inside: then this code has
    // to stay in memory.
    bool Remove();

    // What was seen since the last call, for the log: a swapchain met for the first time, a change of buffers.
    std::vector<std::string> TakeNews();
    // One line for every swapchain that showed frames since the last call.
    std::vector<std::string> Summary();

private:
    bool installed_ = false;
};

}  // namespace mdmp::game
