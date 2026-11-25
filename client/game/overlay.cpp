#include "overlay.h"

#include <windows.h>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdio>
#include <vector>

namespace mdmp::game {

using Microsoft::WRL::ComPtr;

namespace {
constexpr unsigned kMaxBuffers = 16;
constexpr DWORD kWaitMs = 2000;
}  // namespace

// What belongs to one swapchain.
struct Overlay::Target {
    IDXGISwapChain* swapchain = nullptr;  // only to know it again; never kept alive by us
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12DescriptorHeap> views;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    HANDLE event = nullptr;
    UINT64 signalled = 0;
    struct Slot {
        ComPtr<ID3D12CommandAllocator> allocator;
        UINT64 done = 0;  // the fence's value once the graphics card has run what was recorded with it
    };
    std::vector<Slot> slots;
    unsigned width = 0, height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    ~Target() {
        if (event) CloseHandle(event);
    }
};

Overlay::Overlay(Painter& painter, std::string windowClass, std::function<void(const std::string&)> log)
    : painter_(painter), window_(std::move(windowClass)), log_(std::move(log)) {}

Overlay::~Overlay() { Release(); }

void Overlay::Fail(const std::string& why) {
    if (failed_.exchange(true)) return;
    if (log_) log_("overlay: " + why + "; nothing more is drawn");
}

bool Overlay::WaitAll() {
    if (!target_ || !target_->fence || target_->fence->GetCompletedValue() >= target_->signalled) return true;
    if (FAILED(target_->fence->SetEventOnCompletion(target_->signalled, target_->event))) return false;
    return WaitForSingleObject(target_->event, kWaitMs) == WAIT_OBJECT_0;
}

void Overlay::Drop() {
    if (!target_) return;
    if (!WaitAll()) {
        // releasing what the graphics card may still use would bring the program down: it is left alone
        Fail("the graphics card did not finish in time");
        static_cast<void>(target_.release());
        return;
    }
    painter_.Forget();
    target_.reset();
}

void Overlay::Release() {
    std::lock_guard<std::mutex> lock(mutex_);
    Drop();
    if (closed_) return;
    closed_ = true;
    painter_.Close();
}

void Overlay::OnResize(IDXGISwapChain* swapchain) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_ && target_->swapchain == swapchain) Drop();
}

bool Overlay::Prepare(IDXGISwapChain* swapchain, ID3D12CommandQueue* queue) {
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(swapchain->GetDesc(&desc))) return false;
    if (!window_.empty()) {
        char name[128] = {};
        if (!GetClassNameA(desc.OutputWindow, name, sizeof(name)) || window_ != name) return false;
    }
    if (target_ && target_->swapchain == swapchain && target_->queue.Get() == queue && target_->width == desc.BufferDesc.Width &&
        target_->height == desc.BufferDesc.Height && target_->format == desc.BufferDesc.Format &&
        target_->slots.size() == desc.BufferCount)
        return true;
    Drop();
    if (failed_) return false;
    if (!desc.BufferDesc.Width || !desc.BufferDesc.Height || desc.BufferCount < 1 || desc.BufferCount > kMaxBuffers ||
        desc.SampleDesc.Count != 1)
        return false;

    auto next = std::make_unique<Target>();
    next->swapchain = swapchain;
    next->queue = queue;
    next->width = desc.BufferDesc.Width;
    next->height = desc.BufferDesc.Height;
    next->format = desc.BufferDesc.Format;
    next->slots.resize(desc.BufferCount);
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap.NumDescriptors = 1;  // written again for every frame: a view is read while recording, not later
    bool ok = SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&next->device))) &&
              SUCCEEDED(next->device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&next->views))) &&
              SUCCEEDED(next->device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&next->fence)));
    for (auto& slot : next->slots)
        ok = ok && SUCCEEDED(next->device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator)));
    ok = ok &&
         SUCCEEDED(next->device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, next->slots[0].allocator.Get(), nullptr,
                                                   IID_PPV_ARGS(&next->list))) &&
         SUCCEEDED(next->list->Close()) && (next->event = CreateEventW(nullptr, FALSE, FALSE, nullptr)) != nullptr;
    if (!ok) {
        Fail("what drawing needs cannot be made");
        return false;
    }
    target_ = std::move(next);
    if (log_) {
        char text[128];
        std::snprintf(text, sizeof(text), "overlay: drawing on %ux%u, format %d, %u buffers", target_->width, target_->height,
                      static_cast<int>(target_->format), desc.BufferCount);
        log_(text);
    }
    return true;
}

void Overlay::OnPresent(IDXGISwapChain* swapchain, ID3D12CommandQueue* queue) {
    if (failed_ || !queue) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (closed_ || !painter_.Wanted()) return;
    if (!Prepare(swapchain, queue)) return;
    Target& target = *target_;

    ComPtr<IDXGISwapChain3> chain;
    ComPtr<ID3D12Resource> buffer;
    if (FAILED(swapchain->QueryInterface(IID_PPV_ARGS(&chain)))) return Fail("the swapchain has no third interface");
    const unsigned index = chain->GetCurrentBackBufferIndex();
    if (index >= target.slots.size() || FAILED(swapchain->GetBuffer(index, IID_PPV_ARGS(&buffer))))
        return Fail("the back buffer cannot be had");
    Target::Slot& slot = target.slots[index];
    // the card has not finished the last frame drawn with this slot: this frame goes without rather than holding it up
    if (target.fence->GetCompletedValue() < slot.done) return;
    if (FAILED(slot.allocator->Reset()) || FAILED(target.list->Reset(slot.allocator.Get(), nullptr)))
        return Fail("the command list cannot be started");

    const D3D12_CPU_DESCRIPTOR_HANDLE view = target.views->GetCPUDescriptorHandleForHeapStart();
    target.device->CreateRenderTargetView(buffer.Get(), nullptr, view);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = buffer.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    target.list->ResourceBarrier(1, &barrier);
    target.list->OMSetRenderTargets(1, &view, FALSE, nullptr);

    Frame frame{target.device.Get(), queue,         target.list.Get(), &view, target.width, target.height,
                static_cast<int>(target.format),    index,             static_cast<unsigned>(target.slots.size())};
    painter_.Paint(frame);

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    target.list->ResourceBarrier(1, &barrier);
    if (FAILED(target.list->Close())) return Fail("the command list cannot be closed");
    ID3D12CommandList* lists[] = {target.list.Get()};
    queue->ExecuteCommandLists(1, lists);
    if (FAILED(queue->Signal(target.fence.Get(), ++target.signalled))) return Fail("the queue does not take a signal");
    slot.done = target.signalled;
    drawn_++;
}

}  // namespace mdmp::game
