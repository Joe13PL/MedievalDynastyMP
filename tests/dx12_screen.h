// A pretend game for the tests of drawing on a DirectX 12 program's frames: a hidden window with its own queue and
// swapchain (in the format the game uses), and reading back what a frame holds.
#pragma once
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_6.h>

#include <cstdint>
#include <cstring>
#include <vector>

namespace screen_test {

// What a game has: a window, a queue it runs its work on, and a swapchain made with that queue.
struct Screen {
    HWND window = nullptr;
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    IDXGISwapChain1* swapchain = nullptr;

    bool Make(D3D12_COMMAND_LIST_TYPE type = D3D12_COMMAND_LIST_TYPE_DIRECT, unsigned width = 64, unsigned height = 64) {
        window = CreateWindowExW(0, L"STATIC", L"test", WS_POPUP, 0, 0, static_cast<int>(width), static_cast<int>(height), nullptr,
                                 nullptr, GetModuleHandleW(nullptr), nullptr);
        IDXGIFactory4* factory = nullptr;
        D3D12_COMMAND_QUEUE_DESC queueDesc{};
        queueDesc.Type = type;
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = width;
        desc.Height = height;
        desc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 3;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        const bool ok = window && SUCCEEDED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))) &&
                        SUCCEEDED(device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue))) &&
                        SUCCEEDED(device->CreateCommandAllocator(type, IID_PPV_ARGS(&allocator))) &&
                        SUCCEEDED(device->CreateCommandList(0, type, allocator, nullptr, IID_PPV_ARGS(&list))) && SUCCEEDED(list->Close()) &&
                        SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))) &&
                        (type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
                         SUCCEEDED(factory->CreateSwapChainForHwnd(queue, window, &desc, nullptr, nullptr, &swapchain)));
        if (factory) factory->Release();
        return ok;
    }
    void Work() {  // runs an empty list: how a queue shows itself
        ID3D12CommandList* lists[] = {list};
        queue->ExecuteCommandLists(1, lists);
    }
    bool Show(bool first = false) {
        if (first) return SUCCEEDED(swapchain->Present(0, 0));
        DXGI_PRESENT_PARAMETERS parameters{};
        return SUCCEEDED(swapchain->Present1(0, 0, &parameters));
    }
    IDXGISwapChain* Chain() const { return swapchain; }
    void* Table(int index) const { return (*reinterpret_cast<void***>(static_cast<IUnknown*>(swapchain)))[index]; }
    void* QueueTable(int index) const { return (*reinterpret_cast<void***>(queue))[index]; }
    ~Screen() {
        if (swapchain) swapchain->Release();
        if (list) list->Release();
        if (allocator) allocator->Release();
        if (queue) queue->Release();
        if (device) device->Release();
        if (window) DestroyWindow(window);
    }
};

// Runs commands on the screen's queue and waits for them.
struct Runner {
    Screen& screen;
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12Fence* fence = nullptr;
    UINT64 value = 0;
    explicit Runner(Screen& s) : screen(s) {
        screen.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
        screen.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, IID_PPV_ARGS(&list));
        list->Close();
        screen.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
    }
    ~Runner() {
        if (fence) fence->Release();
        if (list) list->Release();
        if (allocator) allocator->Release();
    }
    void Begin() {
        allocator->Reset();
        list->Reset(allocator, nullptr);
    }
    void Finish() {
        list->Close();
        ID3D12CommandList* lists[] = {list};
        screen.queue->ExecuteCommandLists(1, lists);
        screen.queue->Signal(fence, ++value);
        while (fence->GetCompletedValue() < value) Sleep(1);
    }
};

void Barrier(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.StateBefore = from;
    barrier.Transition.StateAfter = to;
    list->ResourceBarrier(1, &barrier);
}

ID3D12Resource* CurrentBuffer(Screen& screen) {
    IDXGISwapChain3* chain = nullptr;
    screen.swapchain->QueryInterface(IID_PPV_ARGS(&chain));
    ID3D12Resource* buffer = nullptr;
    screen.swapchain->GetBuffer(chain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&buffer));
    chain->Release();
    return buffer;
}

void FillBlue(Screen& screen, Runner& runner) {
    ID3D12DescriptorHeap* heap = nullptr;
    D3D12_DESCRIPTOR_HEAP_DESC desc{};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    desc.NumDescriptors = 1;
    screen.device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap));
    ID3D12Resource* buffer = CurrentBuffer(screen);
    const D3D12_CPU_DESCRIPTOR_HANDLE view = heap->GetCPUDescriptorHandleForHeapStart();
    screen.device->CreateRenderTargetView(buffer, nullptr, view);
    runner.Begin();
    Barrier(runner.list, buffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float blue[4] = {0, 0, 1, 1};
    runner.list->ClearRenderTargetView(view, blue, 0, nullptr);
    Barrier(runner.list, buffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    runner.Finish();
    buffer->Release();
    heap->Release();
}

// The pixels of the frame that is about to be shown, 4 bytes each.
std::vector<uint32_t> ReadFrame(Screen& screen, Runner& runner, unsigned* width, unsigned* height) {
    ID3D12Resource* buffer = CurrentBuffer(screen);
    const D3D12_RESOURCE_DESC desc = buffer->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
    UINT64 bytes = 0;
    screen.device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, nullptr, nullptr, &bytes);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC want{};
    want.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    want.Width = bytes;
    want.Height = 1;
    want.DepthOrArraySize = 1;
    want.MipLevels = 1;
    want.SampleDesc.Count = 1;
    want.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* back = nullptr;
    screen.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &want, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                           IID_PPV_ARGS(&back));
    runner.Begin();
    Barrier(runner.list, buffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION to{}, from{};
    to.pResource = back;
    to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint = layout;
    from.pResource = buffer;
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    runner.list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    Barrier(runner.list, buffer, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
    runner.Finish();
    *width = static_cast<unsigned>(desc.Width);
    *height = desc.Height;
    std::vector<uint32_t> pixels(static_cast<size_t>(*width) * *height);
    uint8_t* data = nullptr;
    back->Map(0, nullptr, reinterpret_cast<void**>(&data));
    for (unsigned y = 0; y < *height; y++)
        std::memcpy(&pixels[static_cast<size_t>(y) * *width], data + y * layout.Footprint.RowPitch, *width * 4);
    back->Unmap(0, nullptr);
    back->Release();
    buffer->Release();
    return pixels;
}

}  // namespace screen_test
