// The server's windows on a DirectX 12 program's frames (client/game/game_ui.h through client/game/overlay.h), on a
// pretend game of this test's own: the example window is drawn over the frame in the game's format, where it belongs,
// and the rest of the frame is left as it was; the frames can change size and the queue.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "../client/game/game_ui.h"
#include "../client/game/overlay.h"
#include "../client/game/present_hook.h"
#include "dx12_screen.h"

using namespace screen_test;
namespace fs = std::filesystem;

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

std::vector<std::string> g_log;
bool Logged(const std::string& part) {
    for (const auto& line : g_log)
        if (line.find(part) != std::string::npos) return true;
    return false;
}

struct Rgb {
    int r, g, b;  // 0 .. 255
};
Rgb Colour(uint32_t pixel) {  // R10G10B10A2
    auto byte = [](uint32_t ten) { return static_cast<int>((ten * 255 + 511) / 1023); };
    return {byte(pixel & 1023), byte((pixel >> 10) & 1023), byte((pixel >> 20) & 1023)};
}
bool Near(uint32_t pixel, Rgb want, int by) {
    const Rgb got = Colour(pixel);
    const bool ok = std::abs(got.r - want.r) <= by && std::abs(got.g - want.g) <= by && std::abs(got.b - want.b) <= by;
    if (!ok) std::printf("  a pixel is %d %d %d, not %d %d %d\n", got.r, got.g, got.b, want.r, want.g, want.b);
    return ok;
}

const Rgb kBlue{0, 0, 255};
const Rgb kBorder{0x8a, 0x6d, 0x3b};  // welcome/ui/style.rcss: the window's border
// its background, #1e1812 at 238/255, over the blue
const Rgb kInside{28, 22, 34};

struct Picture {
    std::vector<uint32_t> pixels;
    unsigned width = 0, height = 0;
    uint32_t at(unsigned x, unsigned y) const { return pixels[static_cast<size_t>(y) * width + x]; }
    // pixels in a rectangle as bright as the window's text
    int Bright(unsigned left, unsigned top, unsigned right, unsigned bottom) const {
        int n = 0;
        for (unsigned y = top; y < bottom; y++)
            for (unsigned x = left; x < right; x++) {
                const Rgb c = Colour(at(x, y));
                if (c.r > 180 && c.g > 170) n++;
            }
        return n;
    }
};

// A frame of the pretend game, all blue, shown through the overlay by hand, and what it then holds. Always with the
// swapchain's own queue: Direct3D lets no other one write its buffers.
Picture OneFrame(Screen& screen, Runner& runner, mdmp::game::Overlay& overlay) {
    FillBlue(screen, runner);
    overlay.OnPresent(screen.Chain(), screen.queue);
    Picture picture;
    picture.pixels = ReadFrame(screen, runner, &picture.width, &picture.height);
    return picture;
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Screen screen;
    if (!screen.Make(D3D12_COMMAND_LIST_TYPE_DIRECT, 1920, 1080)) {
        std::printf("Direct3D 12 cannot make a swapchain here\n");
        return 1;
    }
    Runner runner(screen);
    auto log = [](const std::string& line) { g_log.push_back(line); };
    mdmp::game::GameUi ui(log);
    mdmp::game::Overlay overlay(ui, "Static", log);

    CHECK(mdmp::game::UiScale(1080) == 1.0f && mdmp::game::UiScale(2160) == 2.0f && mdmp::game::UiScale(200) == 0.6f);
    // nothing shown: the frames are left alone, and RmlUi is not even started
    CHECK(!ui.Wanted());
    Picture picture = OneFrame(screen, runner, overlay);
    CHECK(overlay.Drawn() == 0 && Near(picture.at(960, 200), kBlue, 0));

    const fs::path resource = fs::path(MDMP_SOURCE_DIR) / "server" / "resources" / "welcome";
    ui.SetFiles({{"welcome/ui/welcome.rml", resource / "ui" / "welcome.rml"},
                 {"welcome/ui/style.rcss", resource / "ui" / "style.rcss"}});
    CHECK(ui.Wanted());
    picture = OneFrame(screen, runner, overlay);
    CHECK(!Logged("RmlUi draws"));  // files alone show nothing

    const std::string doc = "welcome:ui/welcome.rml";
    ui.Show(doc, "welcome/ui/welcome.rml", true, R"({"name":"Zbyszek","online":3,"clicks":0})");
    picture = OneFrame(screen, runner, overlay);
    CHECK(Logged("windows: RmlUi draws on the game's frames") && Logged("windows: showing " + doc));
    CHECK(!overlay.Failed() && ui.Painted() == 1);
    // 1920 wide, scale 1: the window is 464 wide in the middle, 120 down; 2 pixels of border, then its background
    CHECK(Near(picture.at(960, 120), kBorder, 3));
    CHECK(Near(picture.at(728, 200), kBorder, 3) && Near(picture.at(1191, 200), kBorder, 3));
    CHECK(Near(picture.at(735, 127), kInside, 4));
    CHECK(Near(picture.at(727, 200), kBlue, 0) && Near(picture.at(1192, 200), kBlue, 0) && Near(picture.at(960, 119), kBlue, 0));
    CHECK(Near(picture.at(10, 10), kBlue, 0) && Near(picture.at(1900, 1060), kBlue, 0));
    CHECK(picture.Bright(750, 140, 1170, 180) > 200);  // the heading

    // drawn again on the next frames, the same; new data changes what is on it
    const Picture again = OneFrame(screen, runner, overlay);
    CHECK(again.pixels == picture.pixels);
    ui.SetData(doc, R"({"name":"Zbyszek Łęcki z bardzo długim nazwiskiem"})");
    const Picture longer = OneFrame(screen, runner, overlay);
    CHECK(longer.pixels != picture.pixels);

    // the game makes another swapchain with another queue of the same device, as turning its frame generation on does:
    // the windows follow, and come back
    {
        Screen second;
        CHECK(second.Make(D3D12_COMMAND_LIST_TYPE_DIRECT, 1920, 1080));
        CHECK(second.device == screen.device && second.queue != screen.queue);
        Runner other(second);
        picture = OneFrame(second, other, overlay);
        CHECK(Logged("with another queue") && Near(picture.at(960, 120), kBorder, 3) && !overlay.Failed());
        picture = OneFrame(screen, runner, overlay);
        CHECK(Near(picture.at(960, 120), kBorder, 3));
    }
    CHECK(screen.device->GetDeviceRemovedReason() == S_OK);

    // through the hook, with the frames changing their size in between
    {
        mdmp::game::PresentHook hook;
        std::string error;
        CHECK(hook.Install(&overlay, &error));
        for (const unsigned height : {720u, 1440u, 1080u}) {
            const unsigned width = height * 16 / 9;
            CHECK(SUCCEEDED(screen.swapchain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0)));
            const auto painted = ui.Painted();
            for (int i = 0; i < 8; i++) {
                screen.Work();
                CHECK(screen.Show());
            }
            CHECK(ui.Painted() > painted);
        }
        CHECK(hook.Remove());
    }
    CHECK(SUCCEEDED(screen.swapchain->ResizeBuffers(0, 1280, 720, DXGI_FORMAT_UNKNOWN, 0)));
    picture = OneFrame(screen, runner, overlay);
    // 720 high: scale 2/3, so the window is about 309 wide, from 485, and 80 down
    CHECK(picture.width == 1280 && Near(picture.at(640, 80), kBorder, 8));
    CHECK(Near(picture.at(492, 88), kInside, 6) && Near(picture.at(470, 150), kBlue, 0) && Near(picture.at(810, 150), kBlue, 0));

    // hidden: the frames are left alone again
    ui.Hide(doc);
    picture = OneFrame(screen, runner, overlay);
    CHECK(Near(picture.at(640, 80), kBlue, 0));
    CHECK(!ui.Wanted());

    // shown again, a window that is not modal as well, then all hidden at once
    ui.Show(doc, "welcome/ui/welcome.rml", false, R"({"name":"a","online":1,"clicks":0})");
    picture = OneFrame(screen, runner, overlay);
    CHECK(Near(picture.at(640, 80), kBorder, 8));
    ui.HideAll();
    picture = OneFrame(screen, runner, overlay);
    CHECK(Near(picture.at(640, 80), kBlue, 0));

    // a window whose file the server did not list is not drawn, and nothing breaks
    ui.Show("welcome:ui/none.rml", "welcome/ui/none.rml", true, "{}");
    picture = OneFrame(screen, runner, overlay);
    CHECK(Logged("windows: cannot show welcome:ui/none.rml") && !overlay.Failed());

    CHECK(ui.TakeActions().empty());
    CHECK(screen.device->GetDeviceRemovedReason() == S_OK);
    overlay.Release();
    overlay.Release();
    picture = OneFrame(screen, runner, overlay);  // after the release nothing more is drawn
    CHECK(Near(picture.at(640, 80), kBlue, 0));

    for (const auto& line : g_log)
        if (line.find("error") != std::string::npos || line.find("warning") != std::string::npos) std::printf("  %s\n", line.c_str());
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
