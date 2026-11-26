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
#include "../client/game/own_windows.h"
#include "../client/game/present_hook.h"
#include "dx12_screen.h"

#include <windowsx.h>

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
bool g_systemPointer = false;  // whether "Windows" shows a pointer, as the test says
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


// ---- the mouse and keyboard, as the game's window gets them ----

struct Sent {
    bool taken;
    long long result;
};
Sent Send(mdmp::game::GameUi& ui, HWND window, unsigned message, unsigned long long wParam = 0, long long lParam = 0) {
    long long result = 123;
    const bool taken = ui.OnWindowMessage(window, message, wParam, lParam, &result);
    return {taken, result};
}
long long At(int x, int y) { return static_cast<long long>(MAKELPARAM(x, y)); }

// The window's inside is 1920 x 1080 while the frames are 1280 x 720 by now, as when the game renders smaller than its
// window: points of the window have to be carried over to the frame. The positions below are of the window.
void Click(mdmp::game::GameUi& ui, HWND window, int x, int y, int* ups) {
    CHECK(Send(ui, window, WM_MOUSEMOVE, 0, At(x, y)).taken);
    CHECK(Send(ui, window, WM_LBUTTONDOWN, MK_LBUTTON, At(x, y)).taken);
    // the release is for the windows and for the game
    if (!Send(ui, window, WM_LBUTTONUP, 0, At(x, y)).taken) (*ups)++;
}

void TestInput(Screen& screen, Runner& runner, mdmp::game::Overlay& overlay, mdmp::game::GameUi& ui, const std::string& doc) {
    const HWND window = screen.window;
    // no window: nothing is taken from the game
    for (const unsigned message : {WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_KEYDOWN, WM_CHAR, WM_INPUT, WM_SYSKEYDOWN})
        CHECK(!Send(ui, window, message, 'W', 1).taken);

    // a window that is not modal takes nothing either
    ui.Show(doc, "welcome/ui/welcome.rml", false, R"({"name":"a","online":1,"clicks":0})");
    OneFrame(screen, runner, overlay);
    CHECK(!Send(ui, window, WM_LBUTTONDOWN).taken && !Send(ui, window, WM_KEYDOWN, 'W').taken);

    ui.Show(doc, "welcome/ui/welcome.rml", true, R"({"name":"a","online":1,"clicks":0})");
    OneFrame(screen, runner, overlay);
    int releases = 0;
    // the text field: in the middle of the window, under the three lines of text
    Click(ui, window, 960, 262, &releases);
    CHECK(releases == 1);
    for (const wchar_t letter : std::wstring(L"Zażółć!")) {
        CHECK(Send(ui, window, WM_KEYDOWN, 'A').taken);
        CHECK(Send(ui, window, WM_CHAR, letter).taken);
        CHECK(!Send(ui, window, WM_KEYUP, 'A').taken);
    }
    // a character of two units, control characters that are not text, and a key that edits
    CHECK(Send(ui, window, WM_CHAR, 0xD83D).taken && Send(ui, window, WM_CHAR, 0xDE00).taken);
    CHECK(Send(ui, window, WM_CHAR, 8).taken && Send(ui, window, WM_CHAR, 27).taken);
    CHECK(Send(ui, window, WM_KEYDOWN, VK_BACK).taken);
    OneFrame(screen, runner, overlay);
    CHECK(ui.TakeActions().empty());
    // "Przywitaj sie", under the field to the left
    Click(ui, window, 790, 310, &releases);
    OneFrame(screen, runner, overlay);
    const auto actions = ui.TakeActions();
    CHECK(actions.size() == 1);
    if (actions.size() == 1) {
        CHECK(actions[0].doc == doc && actions[0].action == "hello");
        CHECK(actions[0].values.size() == 1 && actions[0].values[0].second == "Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87!");
        if (!actions[0].values.empty()) std::printf("  typed: %s\n", actions[0].values[0].second.c_str());
    }

    // what keeps the game's camera and pointer still
    CHECK(Send(ui, window, WM_MOUSEWHEEL, static_cast<unsigned long long>(MAKEWPARAM(0, WHEEL_DELTA))).taken);
    CHECK(Send(ui, window, WM_INPUT, 0, 0).taken);
    // the game's own handling of Windows' pointer is left alone
    CHECK(!Send(ui, window, WM_SETCURSOR, 0, At(HTCLIENT, WM_MOUSEMOVE)).taken);

    // the windows' own pointer: where the mouse is, while Windows shows none. Point 1500,900 of the window is 1000,600
    // of the frame; the arrow is 2/3 of its size on a frame 720 high.
    CHECK(Send(ui, window, WM_MOUSEMOVE, 0, At(1500, 900)).taken);
    {
        const Rgb white{255, 255, 255};
        const Picture with = OneFrame(screen, runner, overlay);
        CHECK(Near(with.at(1002, 606), white, 12));   // inside the arrow
        CHECK(Colour(with.at(1000, 605)).b < 120);    // its dark rim, over the blue
        CHECK(Near(with.at(1014, 602), kBlue, 0) && Near(with.at(1000, 620), kBlue, 0) && Near(with.at(990, 606), kBlue, 0));
        g_systemPointer = true;  // Windows shows its own: no second one
        CHECK(Near(OneFrame(screen, runner, overlay).at(1002, 606), kBlue, 0));
        g_systemPointer = false;
        CHECK(Near(OneFrame(screen, runner, overlay).at(1002, 606), white, 12));
        Send(ui, window, WM_MOUSELEAVE);  // gone from the window
        CHECK(Near(OneFrame(screen, runner, overlay).at(1002, 606), kBlue, 0));
        Send(ui, window, WM_MOUSEMOVE, 0, At(1500, 900));
        CHECK(Near(OneFrame(screen, runner, overlay).at(1002, 606), white, 12));
    }
    // what stays the system's
    CHECK(!Send(ui, window, WM_SYSKEYDOWN, VK_TAB).taken && !Send(ui, window, WM_SYSKEYDOWN, VK_F4).taken);
    CHECK(!Send(ui, window, WM_ACTIVATEAPP, 0).taken && !Send(ui, window, WM_SIZE, 0).taken && !Send(ui, window, WM_CLOSE).taken);

    // F10: the game gets its mouse and keyboard back and the windows are out of the way; again brings them back
    CHECK(Send(ui, window, WM_SYSKEYDOWN, VK_F10, 1).taken);
    Picture picture = OneFrame(screen, runner, overlay);
    CHECK(picture.width == 1280 && Near(picture.at(640, 80), kBlue, 0) && Logged("hidden with F10"));
    CHECK(!Send(ui, window, WM_LBUTTONDOWN).taken && !Send(ui, window, WM_KEYDOWN, 'W').taken && !Send(ui, window, WM_INPUT).taken);
    CHECK(Near(picture.at(1002, 606), kBlue, 0));  // hidden with the windows
    CHECK(Send(ui, window, WM_SYSKEYDOWN, VK_F10, 1).taken);
    picture = OneFrame(screen, runner, overlay);
    CHECK(Near(picture.at(640, 80), kBorder, 8) && Logged("shown again with F10"));
    CHECK(Send(ui, window, WM_KEYDOWN, 'W').taken);
    // a held F10 does not flip back and forth
    CHECK(Send(ui, window, WM_SYSKEYDOWN, VK_F10, 1LL << 30).taken);
    picture = OneFrame(screen, runner, overlay);
    CHECK(Near(picture.at(640, 80), kBorder, 8));

    // hidden by the server: the input is the game's again, and F10 too
    ui.Hide(doc);
    OneFrame(screen, runner, overlay);
    CHECK(!Send(ui, window, WM_LBUTTONDOWN).taken && !Send(ui, window, WM_SYSKEYDOWN, VK_F10, 1).taken);
    CHECK(Near(OneFrame(screen, runner, overlay).at(1002, 606), kBlue, 0));
    CHECK(ui.TakeActions().empty());
}

// The client's own window once there is no server: over the whole frame, even after the player hid the server's windows
// with F10, and its button is an action. The frames are 1280 x 720 and the game's window 1920 x 1080 inside, so a point
// of the window is the window's own dp.
void TestOwnWindow(Screen& screen, Runner& runner, mdmp::game::Overlay& overlay, mdmp::game::GameUi& ui, const std::string& doc) {
    ui.Show(doc, "welcome/ui/welcome.rml", true, R"({"name":"a","online":1,"clicks":0})");
    OneFrame(screen, runner, overlay);
    CHECK(Send(ui, screen.window, WM_SYSKEYDOWN, VK_F10, 1).taken);
    OneFrame(screen, runner, overlay);
    ui.HideAll();
    ui.ShowOwn(mdmp::game::kDisconnectedDoc, mdmp::game::kDisconnectedPath, mdmp::game::kDisconnectedRml);
    const Picture picture = OneFrame(screen, runner, overlay);
    CHECK(Logged(std::string("windows: showing ") + mdmp::game::kDisconnectedDoc));
    const Rgb dark{0x0b, 0x08, 0x06};
    CHECK(Near(picture.at(5, 5), dark, 4) && Near(picture.at(1270, 710), dark, 4));
    CHECK(Near(picture.at(640, 213), kBorder, 8));  // the box's top border: 320 dp is 213.3 pixels
    CHECK(Send(ui, screen.window, WM_KEYDOWN, 'W').taken && Send(ui, screen.window, WM_INPUT).taken);
    int releases = 0;
    Click(ui, screen.window, 832, 570, &releases);
    OneFrame(screen, runner, overlay);
    const auto actions = ui.TakeActions();
    CHECK(actions.size() == 1 && actions[0].doc == mdmp::game::kDisconnectedDoc &&
          actions[0].action == mdmp::game::kQuitAction && actions[0].values.empty());
    ui.HideAll();
    CHECK(Near(OneFrame(screen, runner, overlay).at(5, 5), kBlue, 0));
}

// Enter sends a form, the server's keys are heard from the window's messages, and the game is told when the input is the
// windows'.
void TestEnterAndKeys(Screen& screen, Runner& runner, mdmp::game::Overlay& overlay, mdmp::game::GameUi& ui, const std::string& doc) {
    const HWND window = screen.window;
    auto took = [&] {
        std::string out;
        for (const auto& e : ui.TakeKeys()) out += (out.empty() ? "" : " ") + e.key + (e.down ? "+" : "-");
        return out;
    };
    const long long held = 1LL << 30;
    ui.SetKeys({"t", "f2"});
    CHECK(!ui.InputTaken());
    // no window: the game gets the keys, and the server hears of the ones it asked for
    CHECK(!Send(ui, window, WM_KEYDOWN, 'T').taken && !Send(ui, window, WM_KEYUP, 'T').taken);
    CHECK(!Send(ui, window, WM_KEYDOWN, 'W').taken);
    CHECK(took() == "t+ t-");

    ui.Show(doc, "welcome/ui/welcome.rml", true, R"({"name":"a","online":1,"clicks":0})");
    OneFrame(screen, runner, overlay);
    CHECK(ui.InputTaken());
    // a modal window has the keyboard: "t" is typed into it, F2 is heard all the same, and the game gets neither
    CHECK(Send(ui, window, WM_KEYDOWN, 'T').taken && !Send(ui, window, WM_KEYUP, 'T').taken);
    CHECK(Send(ui, window, WM_KEYDOWN, VK_F2).taken && !Send(ui, window, WM_KEYUP, VK_F2).taken);
    CHECK(took() == "f2+ f2-");

    int releases = 0;
    Click(ui, window, 960, 262, &releases);  // the text field
    for (const wchar_t letter : std::wstring(L"hej")) CHECK(Send(ui, window, WM_CHAR, letter).taken);
    OneFrame(screen, runner, overlay);
    CHECK(ui.TakeActions().empty());
    // Enter, as Windows sends it: the key, then its character; held, the key repeats
    CHECK(Send(ui, window, WM_KEYDOWN, VK_RETURN, 1).taken && Send(ui, window, WM_CHAR, '\r').taken);
    CHECK(Send(ui, window, WM_KEYDOWN, VK_RETURN, held | 1).taken && Send(ui, window, WM_CHAR, '\r').taken);
    Send(ui, window, WM_KEYUP, VK_RETURN);
    OneFrame(screen, runner, overlay);
    const auto actions = ui.TakeActions();
    CHECK(actions.size() == 1);
    if (actions.size() == 1)
        CHECK(actions[0].action == "hello" && actions[0].values.size() == 1 && actions[0].values[0].second == "hej");

    // F10 gives the input back to the game, and says so
    CHECK(Send(ui, window, WM_SYSKEYDOWN, VK_F10, 1).taken);
    OneFrame(screen, runner, overlay);
    CHECK(!ui.InputTaken());
    CHECK(!Send(ui, window, WM_KEYDOWN, 'T').taken && !Send(ui, window, WM_KEYUP, 'T').taken && took() == "t+ t-");
    CHECK(Send(ui, window, WM_SYSKEYDOWN, VK_F10, 1).taken);
    OneFrame(screen, runner, overlay);
    CHECK(ui.InputTaken());
    ui.Hide(doc);
    OneFrame(screen, runner, overlay);
    CHECK(!ui.InputTaken());
    ui.SetKeys({});
    Send(ui, window, WM_KEYDOWN, VK_F2);
    CHECK(took() == "");
}

// The list of problems of the server's windows: only when the server turns it on, over the corner, taking no input.
void TestProblems(Screen& screen, Runner& runner, mdmp::game::Overlay& overlay, mdmp::game::GameUi& ui, const std::string& doc,
                  const std::map<std::string, fs::path>& files) {
    const Rgb red{38, 10, 33};  // #2a0b0be8 over the blue
    // a problem while the list is off: kept, not drawn
    ui.Show("welcome:ui/none.rml", "welcome/ui/none.rml", true, "{}");
    Picture picture = OneFrame(screen, runner, overlay);
    CHECK(Near(picture.at(12, 12), kBlue, 0));
    ui.ShowProblems(true);
    CHECK(ui.Wanted());
    picture = OneFrame(screen, runner, overlay);
    CHECK(Logged("windows: cannot show welcome:ui/none.rml") && Near(picture.at(12, 12), red, 6));
    CHECK(picture.Bright(14, 14, 440, 34) > 40);  // its title
    // it takes nothing, alone or over a window of the server
    CHECK(!ui.InputTaken() && !Send(ui, screen.window, WM_LBUTTONDOWN).taken && !Send(ui, screen.window, WM_KEYDOWN, 'W').taken);
    ui.Show(doc, "welcome/ui/welcome.rml", true, R"({"name":"a","online":1,"clicks":0})");
    ui.Problem("error: UI document is not in the file list: x/y.rml");
    ui.Problem("bad bytes \xff\xfe and \"quotes\" \\ <b>");
    ui.SetData("welcome:ui/nowhere.rml", "{}");
    picture = OneFrame(screen, runner, overlay);
    CHECK(Near(picture.at(12, 12), red, 6) && Near(picture.at(640, 80), kBorder, 8));
    CHECK(!Logged("the list of problems cannot be shown"));
    int releases = 0;
    Click(ui, screen.window, 960, 262, &releases);
    Send(ui, screen.window, WM_CHAR, L'x');
    Send(ui, screen.window, WM_KEYDOWN, VK_RETURN, 1);
    OneFrame(screen, runner, overlay);
    CHECK(ui.TakeActions().size() == 1);
    ui.Hide(doc);
    // new files: what was wrong may be right now
    ui.SetFiles(files);
    picture = OneFrame(screen, runner, overlay);
    CHECK(Near(picture.at(12, 12), kBlue, 0));
    ui.Problem("RmlUi warning:                  ^");  // RmlUi's further lines of one problem: not in the list
    CHECK(Near(OneFrame(screen, runner, overlay).at(12, 12), kBlue, 0));
    ui.Problem("again");
    CHECK(Near(OneFrame(screen, runner, overlay).at(12, 12), red, 6));
    ui.ShowProblems(false);
    CHECK(Near(OneFrame(screen, runner, overlay).at(12, 12), kBlue, 0));
    CHECK(!ui.Wanted());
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
    ui.SetSystemPointerProbe([] { return g_systemPointer; });
    mdmp::game::Overlay overlay(ui, "Static", log);

    CHECK(mdmp::game::UiScale(1080) == 1.0f && mdmp::game::UiScale(2160) == 2.0f && mdmp::game::UiScale(200) == 0.6f);
    // nothing shown: the frames are left alone, and RmlUi is not even started
    CHECK(!ui.Wanted());
    Picture picture = OneFrame(screen, runner, overlay);
    CHECK(overlay.Drawn() == 0 && Near(picture.at(960, 200), kBlue, 0));

    const fs::path resource = fs::path(MDMP_SOURCE_DIR) / "server" / "resources" / "welcome";
    const std::map<std::string, fs::path> files{{"welcome/ui/welcome.rml", resource / "ui" / "welcome.rml"},
                                                {"welcome/ui/style.rcss", resource / "ui" / "style.rcss"}};
    ui.SetFiles(files);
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
    TestInput(screen, runner, overlay, ui, doc);
    TestOwnWindow(screen, runner, overlay, ui, doc);
    TestEnterAndKeys(screen, runner, overlay, ui, doc);
    TestProblems(screen, runner, overlay, ui, doc, files);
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
