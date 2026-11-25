#include "present_hook.h"

#include <windows.h>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <set>

namespace mdmp::game {
namespace {

// places in the virtual tables (the order of the methods in dxgi1_4.h and d3d12.h)
constexpr int kPresent = 8, kResizeBuffers = 13, kPresent1 = 22, kResizeBuffers1 = 39;
constexpr int kExecuteCommandLists = 10;
constexpr size_t kScanBytes = 8192;  // how far into a swapchain the queue is looked for
constexpr int kMaxQueues = 64, kMaxSwapchains = 16;

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using Resize1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*);
using ExecuteFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

struct Seen {
    IDXGISwapChain* swapchain = nullptr;
    unsigned long long frames = 0, framesSaid = 0;
    ULONGLONG said = 0;
    ID3D12CommandQueue* queue = nullptr;
    bool announced = false;
    std::set<std::string> callers;
    std::set<DWORD> threads;
};

struct State {
    std::atomic<PresentListener*> listener{nullptr};
    std::atomic<int> inside{0};

    PresentFn present = nullptr;
    Present1Fn present1 = nullptr;
    ResizeFn resize = nullptr;
    Resize1Fn resize1 = nullptr;
    ExecuteFn execute = nullptr;
    void** swapTable = nullptr;
    void** queueTable = nullptr;

    std::vector<size_t> queueOffsets;  // where our own swapchain keeps its queue; fixed while installed
    std::atomic<ID3D12CommandQueue*> directQueues[kMaxQueues]{};
    std::atomic<ID3D12CommandQueue*> otherQueues[kMaxQueues]{};

    std::mutex mutex;  // everything below
    Seen seen[kMaxSwapchains];
    std::vector<std::string> news;
};
State g;

// the queue each thread last ran work on, only to say in the log whether it is the swapchain's
thread_local ID3D12CommandQueue* t_lastQueue = nullptr;
// a swapchain may call its own Present from inside Present1 (or a layer does): the frame counts once
thread_local int t_presenting = 0;

struct Inside {
    Inside() { g.inside++; }
    ~Inside() { g.inside--; }
};

bool ReadPointer(const void* at, void** value) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), at, value, sizeof(*value), &got) && got == sizeof(*value);
}

bool Holds(const std::atomic<ID3D12CommandQueue*>* list, const void* queue) {
    for (int i = 0; i < kMaxQueues; i++) {
        const ID3D12CommandQueue* entry = list[i].load(std::memory_order_acquire);
        if (!entry) return false;
        if (entry == queue) return true;
    }
    return false;
}

void Remember(std::atomic<ID3D12CommandQueue*>* list, ID3D12CommandQueue* queue) {
    for (int i = 0; i < kMaxQueues; i++) {
        ID3D12CommandQueue* expected = nullptr;
        if (list[i].compare_exchange_strong(expected, queue) || expected == queue) return;
    }
}

ID3D12CommandQueue* QueueOf(IDXGISwapChain* swapchain) {
    for (size_t offset : g.queueOffsets) {
        void* value = nullptr;
        if (ReadPointer(reinterpret_cast<const char*>(swapchain) + offset, &value) && value && Holds(g.directQueues, value))
            return static_cast<ID3D12CommandQueue*>(value);
    }
    return nullptr;
}

std::string ModuleOf(const void* address) {
    HMODULE module = nullptr;
    wchar_t path[MAX_PATH] = {};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            static_cast<LPCWSTR>(address), &module) ||
        !GetModuleFileNameW(module, path, MAX_PATH))
        return "?";
    const wchar_t* name = path;
    for (const wchar_t* at = path; *at; at++)
        if (*at == L'\\') name = at + 1;
    std::string out;
    for (; *name; name++) out += *name < 128 ? static_cast<char>(*name) : '?';
    return out;
}

std::string Hex(const void* value) {
    char text[24];
    std::snprintf(text, sizeof(text), "%p", value);
    return text;
}

std::string Describe(IDXGISwapChain* swapchain) {
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(swapchain->GetDesc(&desc))) return "(no description)";
    wchar_t wide[64] = {};
    GetClassNameW(desc.OutputWindow, wide, 64);
    std::string windowClass;
    for (const wchar_t* at = wide; *at; at++) windowClass += *at < 128 ? static_cast<char>(*at) : '?';
    char text[256];
    std::snprintf(text, sizeof(text), "%ux%u, format %d, %u buffers, swap effect %d, flags 0x%x, %s, window '%s'%s",
                  desc.BufferDesc.Width, desc.BufferDesc.Height, static_cast<int>(desc.BufferDesc.Format), desc.BufferCount,
                  static_cast<int>(desc.SwapEffect), desc.Flags, desc.Windowed ? "windowed" : "full screen", windowClass.c_str(),
                  IsWindowVisible(desc.OutputWindow) ? "" : " (hidden)");
    return text;
}

// Under g.mutex.
Seen* Find(IDXGISwapChain* swapchain) {
    Seen* free = nullptr;
    for (Seen& one : g.seen) {
        if (one.swapchain == swapchain) return &one;
        if (!one.swapchain && !free) free = &one;
    }
    if (!free) {  // forget the one that has shown nothing for the longest
        free = &g.seen[0];
        for (Seen& one : g.seen)
            if (one.said < free->said) free = &one;
    }
    *free = Seen{};
    free->swapchain = swapchain;
    free->said = GetTickCount64();
    return free;
}

void OnFrame(IDXGISwapChain* swapchain, const void* caller, const char* how, UINT sync) {
    ID3D12CommandQueue* queue = QueueOf(swapchain);
    {
        std::lock_guard<std::mutex> lock(g.mutex);
        Seen& one = *Find(swapchain);
        one.frames++;
        const bool newCaller = one.callers.size() < 8 && one.callers.insert(ModuleOf(caller)).second;
        if (one.threads.size() < 8) one.threads.insert(GetCurrentThreadId());
        const bool newQueue = queue && queue != one.queue;
        if (queue) one.queue = queue;
        // said once the queue is known, or after a while without it
        if ((!one.announced && (queue || one.frames >= 120)) || (one.announced && (newCaller || newQueue))) {
            std::string line = one.announced ? "display: swapchain " + Hex(swapchain) + " changed: "
                                             : "display: swapchain " + Hex(swapchain) + ": " + Describe(swapchain) + "; ";
            line += std::string(how) + " (sync " + std::to_string(sync) + ") called from";
            for (const std::string& name : one.callers) line += " " + name;
            line += one.queue ? "; its queue " + Hex(one.queue) : std::string("; its queue is NOT known");
            line += t_lastQueue == one.queue && one.queue ? ", the one this thread ran work on last"
                    : t_lastQueue ? ", this thread ran work last on " + Hex(t_lastQueue)
                                  : ", this thread runs no work itself";
            g.news.push_back(std::move(line));
            one.announced = true;
        }
    }
    if (PresentListener* listener = g.listener.load()) listener->OnPresent(swapchain, queue);
}

void OnBuffers(IDXGISwapChain* swapchain, UINT count, UINT width, UINT height) {
    {
        std::lock_guard<std::mutex> lock(g.mutex);
        if (g.news.size() < 256)
            g.news.push_back("display: swapchain " + Hex(swapchain) + " changes its buffers to " + std::to_string(width) + "x" +
                             std::to_string(height) + ", " + std::to_string(count) + " (0 = as before)");
        Find(swapchain)->announced = false;  // described again with the next frame
    }
    if (PresentListener* listener = g.listener.load()) listener->OnResize(swapchain);
}

HRESULT STDMETHODCALLTYPE HookedPresent(IDXGISwapChain* swapchain, UINT sync, UINT flags) {
    const Inside inside;
    if (!t_presenting && !(flags & DXGI_PRESENT_TEST)) OnFrame(swapchain, _ReturnAddress(), "Present", sync);
    t_presenting++;
    const HRESULT result = g.present(swapchain, sync, flags);
    t_presenting--;
    return result;
}

HRESULT STDMETHODCALLTYPE HookedPresent1(IDXGISwapChain1* swapchain, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* parameters) {
    const Inside inside;
    if (!t_presenting && !(flags & DXGI_PRESENT_TEST)) OnFrame(swapchain, _ReturnAddress(), "Present1", sync);
    t_presenting++;
    const HRESULT result = g.present1(swapchain, sync, flags, parameters);
    t_presenting--;
    return result;
}

HRESULT STDMETHODCALLTYPE HookedResize(IDXGISwapChain* swapchain, UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT flags) {
    const Inside inside;
    OnBuffers(swapchain, count, width, height);
    return g.resize(swapchain, count, width, height, format, flags);
}

HRESULT STDMETHODCALLTYPE HookedResize1(IDXGISwapChain3* swapchain, UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT flags,
                                        const UINT* masks, IUnknown* const* queues) {
    const Inside inside;
    OnBuffers(swapchain, count, width, height);
    return g.resize1(swapchain, count, width, height, format, flags, masks, queues);
}

void STDMETHODCALLTYPE HookedExecute(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists) {
    const Inside inside;
    if (!Holds(g.directQueues, queue) && !Holds(g.otherQueues, queue))
        Remember(queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT ? g.directQueues : g.otherQueues, queue);
    t_lastQueue = queue;
    g.execute(queue, count, lists);
}

// Replaces one entry of a table. The page keeps whatever it allowed before, and may be written for a moment.
bool Replace(void** table, int index, void* with, void** previous) {
    void** entry = table + index;
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(entry, &info, sizeof(info))) return false;
    const bool runs = (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
    DWORD old = 0;
    if (!VirtualProtect(entry, sizeof(void*), runs ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE, &old)) return false;
    void* was = InterlockedExchangePointer(entry, with);
    VirtualProtect(entry, sizeof(void*), old, &old);
    if (previous) *previous = was;
    return true;
}

// The original function is known before the table points at ours: a call may come at once.
template <class Fn>
bool Hook(void** table, int index, Fn* original, Fn replacement) {
    *original = reinterpret_cast<Fn>(table[index]);
    return Replace(table, index, reinterpret_cast<void*>(replacement), nullptr);
}

template <class Fn>
bool Unhook(void** table, int index, Fn original, Fn ours) {
    if (!original) return true;
    if (table[index] == reinterpret_cast<void*>(original)) return true;
    if (table[index] != reinterpret_cast<void*>(ours)) return false;  // somebody came after us
    return Replace(table, index, reinterpret_cast<void*>(original), nullptr);
}

template <class T>
void Release(T*& object) {
    if (object) object->Release();
    object = nullptr;
}

// A hidden window, a queue and a swapchain of our own: their tables are the ones every other one uses.
struct Probe {
    HWND window = nullptr;
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    IDXGIFactory4* factory = nullptr;
    IDXGISwapChain1* first = nullptr;
    IDXGISwapChain3* swapchain = nullptr;

    bool Make(std::string* error) {
        auto fail = [error](const char* what, HRESULT result) {
            char text[128];
            std::snprintf(text, sizeof(text), "%s failed (0x%08lx)", what, static_cast<unsigned long>(result));
            *error = text;
            return false;
        };
        window = CreateWindowExW(0, L"STATIC", L"MDMP probe", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window) return fail("making a window", HRESULT_FROM_WIN32(GetLastError()));
        HRESULT result = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
        if (FAILED(result)) return fail("D3D12CreateDevice", result);
        D3D12_COMMAND_QUEUE_DESC queueDesc{};
        queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        result = device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue));
        if (FAILED(result)) return fail("CreateCommandQueue", result);
        result = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
        if (FAILED(result)) return fail("CreateDXGIFactory2", result);
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = 16;
        desc.Height = 16;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        result = factory->CreateSwapChainForHwnd(queue, window, &desc, nullptr, nullptr, &first);
        if (FAILED(result)) return fail("CreateSwapChainForHwnd", result);
        result = first->QueryInterface(IID_PPV_ARGS(&swapchain));
        if (FAILED(result)) return fail("the swapchain's third interface", result);
        return true;
    }
    ~Probe() {
        Release(swapchain);
        Release(first);
        Release(factory);
        Release(queue);
        Release(device);
        if (window) DestroyWindow(window);
    }
};

}  // namespace

PresentHook::~PresentHook() { Remove(); }

bool PresentHook::Install(PresentListener* listener, std::string* error) {
    std::string unused;
    if (!error) error = &unused;
    if (installed_ || g.swapTable) {
        *error = "already installed";
        return false;
    }
    Probe probe;
    if (!probe.Make(error)) return false;

    g.queueOffsets.clear();
    for (size_t offset = 0; offset + sizeof(void*) <= kScanBytes; offset += sizeof(void*)) {
        void* value = nullptr;
        if (!ReadPointer(reinterpret_cast<const char*>(static_cast<IDXGISwapChain*>(probe.swapchain)) + offset, &value)) break;
        if (value == probe.queue) g.queueOffsets.push_back(offset);
    }
    if (g.queueOffsets.empty()) {
        *error = "a swapchain does not keep its command queue where it can be found";
        return false;
    }
    for (auto& queue : g.directQueues) queue = nullptr;
    for (auto& queue : g.otherQueues) queue = nullptr;
    {
        std::lock_guard<std::mutex> lock(g.mutex);
        for (Seen& one : g.seen) one = Seen{};
        g.news.clear();
        std::string line = "display: watching frames; a swapchain keeps its queue at";
        for (size_t offset : g.queueOffsets) {
            char text[16];
            std::snprintf(text, sizeof(text), " +0x%zx", offset);
            line += text;
        }
        g.news.push_back(std::move(line));
    }
    g.listener = listener;
    g.swapTable = *reinterpret_cast<void***>(static_cast<IDXGISwapChain*>(probe.swapchain));
    g.queueTable = *reinterpret_cast<void***>(probe.queue);
    installed_ = true;
    const bool ok = Hook(g.queueTable, kExecuteCommandLists, &g.execute, &HookedExecute) &&
                    Hook(g.swapTable, kResizeBuffers, &g.resize, &HookedResize) &&
                    Hook(g.swapTable, kResizeBuffers1, &g.resize1, &HookedResize1) &&
                    Hook(g.swapTable, kPresent1, &g.present1, &HookedPresent1) &&
                    Hook(g.swapTable, kPresent, &g.present, &HookedPresent);
    if (!ok) {
        *error = "a table cannot be written";
        Remove();
        return false;
    }
    return true;
}

bool PresentHook::Remove() {
    if (!installed_) return true;
    g.listener = nullptr;
    bool ok = Unhook(g.swapTable, kPresent, g.present, &HookedPresent);
    ok = Unhook(g.swapTable, kPresent1, g.present1, &HookedPresent1) && ok;
    ok = Unhook(g.swapTable, kResizeBuffers, g.resize, &HookedResize) && ok;
    ok = Unhook(g.swapTable, kResizeBuffers1, g.resize1, &HookedResize1) && ok;
    ok = Unhook(g.queueTable, kExecuteCommandLists, g.execute, &HookedExecute) && ok;
    // a call that started before may still be on its way through ours (Present can wait for the screen)
    for (int i = 0; i < 500 && g.inside; i++) Sleep(10);
    Sleep(50);
    if (!ok || g.inside) return false;
    installed_ = false;
    g.swapTable = nullptr;
    g.queueTable = nullptr;
    g.present = nullptr;
    g.present1 = nullptr;
    g.resize = nullptr;
    g.resize1 = nullptr;
    g.execute = nullptr;
    return true;
}

std::vector<std::string> PresentHook::TakeNews() {
    std::lock_guard<std::mutex> lock(g.mutex);
    std::vector<std::string> out;
    out.swap(g.news);
    return out;
}

std::vector<std::string> PresentHook::Summary() {
    std::lock_guard<std::mutex> lock(g.mutex);
    std::vector<std::string> out;
    const ULONGLONG now = GetTickCount64();
    for (Seen& one : g.seen) {
        if (!one.swapchain || one.frames == one.framesSaid) continue;
        const double seconds = std::max<ULONGLONG>(now - one.said, 1) / 1000.0;
        char text[200];
        std::snprintf(text, sizeof(text), "display: swapchain %p showed %llu frames in %.1f s (%.1f a second), %zu thread(s), queue %p",
                      static_cast<void*>(one.swapchain), one.frames - one.framesSaid, seconds, (one.frames - one.framesSaid) / seconds,
                      one.threads.size(), static_cast<void*>(one.queue));
        out.emplace_back(text);
        one.framesSaid = one.frames;
        one.said = now;
    }
    return out;
}

}  // namespace mdmp::game
