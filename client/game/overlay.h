// Drawing over the frames a DirectX 12 program shows (client/game/present_hook.h): for each frame of the one swapchain
// of the program's window, a command list of its own on the swapchain's queue, with the frame's back buffer as the render
// target. What is drawn is the painter's business.
//
// Nothing of the program's is kept between frames: the back buffer is asked for and given back each time, so its buffers
// can change at any moment. Something that fails turns drawing off for good; the program goes on without it.
// Calls come on the presenting threads.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "present_hook.h"

struct ID3D12CommandQueue;
struct ID3D12Device;
struct ID3D12GraphicsCommandList;
struct D3D12_CPU_DESCRIPTOR_HANDLE;

namespace mdmp::game {

struct Frame {
    ID3D12Device* device;
    ID3D12CommandQueue* queue;         // the swapchain's: what the painter runs itself must go to it too
    ID3D12GraphicsCommandList* list;   // recording; run on the queue after Paint returns
    const D3D12_CPU_DESCRIPTOR_HANDLE* target;  // the back buffer, ready to be drawn on
    unsigned width, height;
    int format;       // DXGI_FORMAT of the back buffer
    unsigned slot;    // 0 .. buffers - 1: nothing the painter used for this slot is in use by the graphics card any more
    unsigned buffers;
};

class Painter {
public:
    // Whether there is anything to draw. Asked first: without it a frame is left alone.
    virtual bool Wanted() = 0;
    virtual void Paint(const Frame& frame) = 0;
    // The swapchain is gone or changed. The graphics card is done with everything that went into its frames: what was
    // made for them may be released.
    virtual void Forget() = 0;
    // Nothing more will be drawn: release everything. Called once the calls have stopped.
    virtual void Close() {}

protected:
    ~Painter() = default;
};

class Overlay final : public PresentListener {
public:
    // window: only swapchains of a window of this class are drawn on ("" = of any window)
    Overlay(Painter& painter, std::string windowClass, std::function<void(const std::string&)> log);
    ~Overlay();
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    void OnPresent(IDXGISwapChain* swapchain, ID3D12CommandQueue* queue) override;
    void OnResize(IDXGISwapChain* swapchain) override;

    // Gives everything back, after the hook is gone.
    void Release();
    bool Failed() const { return failed_; }
    unsigned long long Drawn() const { return drawn_; }

private:
    struct Target;
    bool Prepare(IDXGISwapChain* swapchain, ID3D12CommandQueue* queue);
    bool WaitAll();  // until the graphics card has run what was drawn
    void Drop();
    void Fail(const std::string& why);

    Painter& painter_;
    const std::string window_;
    std::function<void(const std::string&)> log_;
    std::mutex mutex_;
    std::unique_ptr<Target> target_;
    std::atomic<bool> failed_{false};
    std::atomic<unsigned long long> drawn_{0};
    bool closed_ = false;
};

}  // namespace mdmp::game
