// The way into a DirectX 12 program's frames (client/game/present_hook.h), tried on swapchains of this test's own:
// every frame is seen, each swapchain gets its own queue and no other, buffers can change, and taking the hook out
// leaves the tables as they were. Needs Direct3D 12 (a graphics card or Windows' software one).
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_6.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../client/game/overlay.h"
#include "../client/game/present_hook.h"
#include "dx12_screen.h"

using namespace screen_test;

namespace {

int g_checks = 0, g_failures = 0;
#define CHECK(x)                                                         \
    do {                                                                 \
        g_checks++;                                                      \
        if (!(x)) {                                                      \
            g_failures++;                                                \
            std::printf("FAILED line %d: %s\n", __LINE__, #x);           \
        }                                                                \
    } while (0)

struct Frames final : mdmp::game::PresentListener {
    struct Call {
        IDXGISwapChain* swapchain;
        ID3D12CommandQueue* queue;
    };
    std::vector<Call> presents;
    std::vector<IDXGISwapChain*> resizes;
    void OnPresent(IDXGISwapChain* swapchain, ID3D12CommandQueue* queue) override { presents.push_back({swapchain, queue}); }
    void OnResize(IDXGISwapChain* swapchain) override { resizes.push_back(swapchain); }
};

bool Says(const std::vector<std::string>& lines, const std::string& part) {
    for (const auto& line : lines)
        if (line.find(part) != std::string::npos) return true;
    return false;
}

std::string Address(const void* value) {
    char text[24];
    std::snprintf(text, sizeof(text), "%p", value);
    return text;
}

HRESULT STDMETHODCALLTYPE SomebodyElse(IDXGISwapChain*, UINT, UINT) { return S_OK; }

// ---------------------------------------------------------------- the overlay

// R10G10B10A2
constexpr uint32_t kRed = 1023u | (3u << 30), kBlue = (1023u << 20) | (3u << 30);

struct RedSquare final : mdmp::game::Painter {
    bool wanted = true;
    int painted = 0, forgotten = 0;
    mdmp::game::Frame last{};
    bool Wanted() override { return wanted; }
    void Paint(const mdmp::game::Frame& frame) override {
        painted++;
        last = frame;
        const float red[4] = {1, 0, 0, 1};
        const D3D12_RECT where{4, 4, 20, 20};
        frame.list->ClearRenderTargetView(*frame.target, red, 1, &where);
    }
    void Forget() override { forgotten++; }
};

void TestOverlay() {
    Screen screen;
    CHECK(screen.Make());
    Runner runner(screen);
    std::vector<std::string> log;
    auto said = [&log](const std::string& line) { log.push_back(line); };
    RedSquare square;
    {
        mdmp::game::Overlay overlay(square, "Static", said);
        FillBlue(screen, runner);
        overlay.OnPresent(screen.Chain(), nullptr);  // no queue known: nothing may be drawn
        CHECK(square.painted == 0);
        overlay.OnPresent(screen.Chain(), screen.queue);
        CHECK(square.painted == 1 && overlay.Drawn() == 1 && !overlay.Failed());
        CHECK(square.last.width == 64 && square.last.height == 64 && square.last.format == 24 && square.last.buffers == 3);
        unsigned width = 0, height = 0;
        const auto pixels = ReadFrame(screen, runner, &width, &height);
        // the square is there, and the rest of the frame is as it was
        auto at = [&](unsigned x, unsigned y) { return pixels[static_cast<size_t>(y) * width + x]; };
        CHECK(width == 64 && at(4, 4) == kRed && at(19, 19) == kRed && at(10, 10) == kRed);
        CHECK(at(3, 4) == kBlue && at(20, 19) == kBlue && at(40, 40) == kBlue && at(0, 0) == kBlue);
        CHECK(Says(log, "overlay: drawing on 64x64, format 24, 3 buffers"));

        square.wanted = false;
        overlay.OnPresent(screen.Chain(), screen.queue);
        CHECK(square.painted == 1);
        square.wanted = true;
    }
    CHECK(square.forgotten == 1);

    // another program's window is left alone
    {
        mdmp::game::Overlay other(square, "UnrealWindow", said);
        other.OnPresent(screen.Chain(), screen.queue);
        CHECK(square.painted == 1);
    }

    // through the hook, frame after frame, with the buffers changing in between
    square = RedSquare{};
    mdmp::game::Overlay overlay(square, "Static", said);
    mdmp::game::PresentHook hook;
    std::string error;
    CHECK(hook.Install(&overlay, &error));
    for (int i = 0; i < 40; i++) {
        screen.Work();
        CHECK(screen.Show(i % 2 == 0));
    }
    CHECK(square.painted > 0 && square.painted == static_cast<int>(overlay.Drawn()));
    for (const unsigned size : {128u, 96u, 200u}) {
        const int before = square.forgotten;
        // fails if anything still holds one of the old buffers
        CHECK(SUCCEEDED(screen.swapchain->ResizeBuffers(0, size, size, DXGI_FORMAT_UNKNOWN, 0)));
        CHECK(square.forgotten == before + 1);
        const int painted = square.painted;
        for (int i = 0; i < 6; i++) {
            screen.Work();
            CHECK(screen.Show());
            Sleep(5);
        }
        CHECK(square.painted > painted && square.last.width == size);
    }
    CHECK(hook.Remove());
    overlay.Release();
    CHECK(!overlay.Failed());
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // Direct3D's own checks, where Windows has them: they notice wrong states and queues that would pass silently
    ID3D12Debug* debug = nullptr;
    const bool checked = SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
    if (checked) {
        debug->EnableDebugLayer();
        debug->Release();
    }
    std::printf("Direct3D's debug layer: %s\n", checked ? "on" : "not on this computer");
    Screen before;  // made before the hook, like the game's: the launcher loads the client when its window is up
    if (!before.Make()) {
        std::printf("Direct3D 12 cannot make a swapchain here\n");
        return 1;
    }
    void* const original[] = {before.Table(8), before.Table(13), before.Table(22), before.Table(39), before.QueueTable(10)};

    Frames frames;
    mdmp::game::PresentHook hook;
    std::string error;
    CHECK(hook.Install(&frames, &error));
    if (!hook.Installed()) {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    CHECK(!hook.Install(&frames, &error));
    mdmp::game::PresentHook second;
    CHECK(!second.Install(&frames, &error));
    CHECK(before.Table(8) != original[0] && before.QueueTable(10) != original[4]);
    auto news = hook.TakeNews();
    CHECK(Says(news, "keeps its queue at +0x"));

    // a frame of a queue that has not run anything yet: seen, but without a queue
    CHECK(before.Show(true));
    CHECK(frames.presents.size() == 1 && frames.presents[0].swapchain == before.Chain() && frames.presents[0].queue == nullptr);

    // once it works, it is known: through Present and through Present1
    before.Work();
    CHECK(before.Show(true));
    CHECK(frames.presents.size() == 2 && frames.presents[1].queue == before.queue);
    before.Work();
    CHECK(before.Show(false));
    CHECK(frames.presents.size() == 3 && frames.presents[2].queue == before.queue);
    news = hook.TakeNews();
    CHECK(Says(news, "64x64, format 24, 3 buffers"));
    CHECK(Says(news, "test_present_hook.exe"));
    CHECK(Says(news, "its queue " + Address(before.queue) + ", the one this thread ran work on last"));
    for (const auto& line : news) std::printf("  %s\n", line.c_str());

    // a second one made afterwards gets its own queue, also when the other one worked last on this thread
    Screen after;
    CHECK(after.Make());
    after.Work();
    before.Work();
    CHECK(after.Show(true));
    CHECK(frames.presents.back().swapchain == after.Chain() && frames.presents.back().queue == after.queue);
    CHECK(Says(hook.TakeNews(), "this thread ran work last on " + Address(before.queue)));
    CHECK(before.Show(true));
    CHECK(frames.presents.back().queue == before.queue);

    // work on a queue that cannot show frames is never taken for the swapchain's
    Screen copies;
    CHECK(copies.Make(D3D12_COMMAND_LIST_TYPE_COPY));
    copies.Work();
    CHECK(before.Show(true) && frames.presents.back().queue == before.queue);

    // a question whether a frame could be shown is not a frame
    const size_t count = frames.presents.size();
    before.swapchain->Present(0, DXGI_PRESENT_TEST);
    CHECK(frames.presents.size() == count);

    CHECK(Says(hook.Summary(), "frames in"));
    CHECK(hook.Summary().empty());

    // the buffers change: told before it happens
    CHECK(SUCCEEDED(before.swapchain->ResizeBuffers(0, 128, 96, DXGI_FORMAT_UNKNOWN, 0)));
    CHECK(frames.resizes.size() == 1 && frames.resizes[0] == before.Chain());
    before.Work();
    CHECK(before.Show(true));
    news = hook.TakeNews();
    CHECK(Says(news, "changes its buffers to 128x96") && Says(news, "128x96, format 24"));

    // somebody else replaced a function after us: it is left alone, and our code has to stay
    {
        void** table = *reinterpret_cast<void***>(static_cast<IUnknown*>(before.swapchain));
        DWORD old = 0, unused = 0;
        void* ours = table[8];
        CHECK(VirtualProtect(&table[8], sizeof(void*), PAGE_EXECUTE_READWRITE, &old));
        table[8] = reinterpret_cast<void*>(&SomebodyElse);
        CHECK(!hook.Remove());
        CHECK(table[8] == reinterpret_cast<void*>(&SomebodyElse));
        CHECK(before.Table(22) == original[2] && before.QueueTable(10) == original[4]);
        table[8] = ours;
        VirtualProtect(&table[8], sizeof(void*), old, &unused);
    }

    // taken out: the tables are as they were, and nothing is told any more
    CHECK(hook.Remove());
    CHECK(!hook.Installed());
    CHECK(before.Table(8) == original[0] && before.Table(13) == original[1] && before.Table(22) == original[2] &&
          before.Table(39) == original[3] && before.QueueTable(10) == original[4]);
    const size_t afterwards = frames.presents.size();
    before.Work();
    CHECK(before.Show(true) && frames.presents.size() == afterwards);
    CHECK(hook.Remove());  // again does nothing

    // and put in again, only watching
    CHECK(hook.Install(nullptr, &error));
    before.Work();
    CHECK(before.Show(true));
    CHECK(Says(hook.TakeNews(), "its queue " + Address(before.queue)));
    CHECK(hook.Remove());
    CHECK(before.Table(8) == original[0]);

    TestOverlay();

    // Direct3D found nothing wrong in anything that ran on this device
    if (checked) {
        ID3D12InfoQueue* messages = nullptr;
        CHECK(SUCCEEDED(before.device->QueryInterface(IID_PPV_ARGS(&messages))));
        int problems = 0;
        for (UINT64 i = 0; messages && i < messages->GetNumStoredMessages(); i++) {
            SIZE_T size = 0;
            messages->GetMessage(i, nullptr, &size);
            std::vector<char> space(size);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(space.data());
            if (FAILED(messages->GetMessage(i, message, &size)) || message->Severity > D3D12_MESSAGE_SEVERITY_ERROR) continue;
            if (problems++ < 10) std::printf("  Direct3D: %s\n", message->pDescription);
        }
        CHECK(problems == 0);
        if (messages) messages->Release();
    }

    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
