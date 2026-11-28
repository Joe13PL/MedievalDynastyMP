// Shows a server's windows without the game, in DirectX 12.
//
// A resource folder, with data of your own (nothing runs on any server; actions are only printed):
//   mdmp_ui_preview --resource server\resources\welcome --window ui/welcome.rml --data-file data.json
// A running server, as a player with only the interface (windows, data and actions are real):
//   mdmp_ui_preview --server 127.0.0.1:7777 --name Preview
//
//   --size 1280x720     the size of the window's inside, in pixels
//   --scale 1.5         pixels per dp (by default what Windows says about the screen)
//   --script "..."      does these in turn and ends, for checking without hands. Commands, separated by ';':
//       wait:MS | size:WxH | minimize | maximize | restore | click:SELECTOR | type:TEXT
//       key:enter|tab|backspace|delete|end | text:SELECTOR | window:RESOURCE:FILE (waits until that window is shown)
//       shot:FILE.png | quit
//     Clicks and typing go through the same window messages as a real mouse and keyboard.
// A value of a field whose name starts with "password" is printed as ***.
// Exit code: 0, 1 bad arguments or no start, 2 the server ended the connection, 3 a command of the script failed.
#include "../client/ui/ui_dx12.h"  // first: it includes <windows.h> the way the renderer needs it

#include <RmlUi/Core.h>
#include <RmlUi_Platform_Win32.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../client/ui/ui_runtime.h"

#include <wincodec.h>
#include <wrl/client.h>

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {

struct App {
    HWND window = nullptr;
    std::unique_ptr<mdmp::ui::RendererDx12> renderer;
    mdmp::ui::Runtime runtime;
    SystemInterface_Win32 platform;
    TextInputMethodEditor_Win32 ime;
    std::unique_ptr<mdmp::Client> client;
    float fixedScale = 0;
    bool running = true;
    int errors = 0;
    int exitCode = 0;

    float Scale() const { return fixedScale > 0 ? fixedScale : GetDpiForWindow(window) / 96.0f; }

    void Frame() {
        if (!renderer || IsIconic(window)) return;
        if (!renderer->IsSwapchainValid()) renderer->RecreateSwapchain();
        if (!renderer->IsSwapchainValid()) return;
        runtime.Update();
        renderer->BeginFrame();
        renderer->Clear();
        runtime.Render();
        renderer->EndFrame();
    }

    void Resized() {
        RECT inside{};
        GetClientRect(window, &inside);
        if (!renderer || inside.right <= 0 || inside.bottom <= 0) return;
        renderer->SetViewport(inside.right, inside.bottom);
        runtime.Resize(inside.right, inside.bottom, Scale());
        Frame();  // while a border is dragged, Windows gives no other chance to draw
    }
};
App* g_app = nullptr;

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    App* app = g_app;
    if (!app) return DefWindowProcW(window, message, w, l);
    switch (message) {
    case WM_CLOSE: app->running = false; return 0;
    case WM_SIZE: app->Resized(); return 0;
    case WM_DPICHANGED: {
        const RECT* to = reinterpret_cast<const RECT*>(l);
        SetWindowPos(window, nullptr, to->left, to->top, to->right - to->left, to->bottom - to->top, SWP_NOZORDER | SWP_NOACTIVATE);
        app->Resized();
        return 0;
    }
    default:
        // input goes to the newest modal window of the server, the way it will in the game
        if (Rml::Context* context = app->runtime.InputContext())
            if (!RmlWin32::WindowProcedure(context, app->ime, window, message, w, l)) return 0;
        return DefWindowProcW(window, message, w, l);
    }
}

std::string Utf8(const wchar_t* text) { return RmlWin32::ConvertToUTF8(text); }

bool ReadAll(const fs::path& path, std::string* out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool ParseSize(const std::string& text, int* width, int* height) {
    return std::sscanf(text.c_str(), "%dx%d", width, height) == 2 && *width >= 64 && *height >= 64 && *width <= 8192 && *height <= 8192;
}

void SetInside(HWND window, int width, int height) {
    RECT rect{0, 0, width, height};
    AdjustWindowRectExForDpi(&rect, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)), FALSE,
                             static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)), GetDpiForWindow(window));
    SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// What the window shows, as Windows composes it.
bool Shot(HWND window, const fs::path& file) {
    RECT inside{};
    GetClientRect(window, &inside);
    const int width = inside.right, height = inside.bottom;
    if (width <= 0 || height <= 0) return false;
    HDC screen = GetDC(window);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bitmap) {
        HGDIOBJ before = SelectObject(memory, bitmap);
        constexpr UINT kRenderFullContent = 2;  // also what DirectX drew
        ok = PrintWindow(window, memory, PW_CLIENTONLY | kRenderFullContent) != 0;
        GdiFlush();
        auto* pixels = static_cast<BYTE*>(bits);
        for (size_t i = 3; i < static_cast<size_t>(width) * height * 4; i += 4) pixels[i] = 255;
        if (ok) {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            {
                ComPtr<IWICImagingFactory> factory;
                ComPtr<IWICStream> stream;
                ComPtr<IWICBitmapEncoder> encoder;
                ComPtr<IWICBitmapFrameEncode> frame;
                WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
                std::error_code ec;
                if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
                ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
                     SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
                     SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
                     SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
                     SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
                     SUCCEEDED(frame->SetSize(width, height)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
                     SUCCEEDED(frame->WritePixels(height, width * 4, width * height * 4, pixels)) && SUCCEEDED(frame->Commit()) &&
                     SUCCEEDED(encoder->Commit());
            }
            if (SUCCEEDED(com)) CoUninitialize();
        }
        SelectObject(memory, before);
        DeleteObject(bitmap);
    }
    DeleteDC(memory);
    ReleaseDC(window, screen);
    return ok;
}

// The element the script means: in the topmost window that has one.
Rml::Element* Find(App& app, const std::string& selector) {
    const std::vector<std::string> windows = app.runtime.Windows();
    for (auto it = windows.rbegin(); it != windows.rend(); ++it)
        if (Rml::ElementDocument* document = app.runtime.Document(*it))
            if (Rml::Element* element = document->QuerySelector(selector)) return element;
    return nullptr;
}

struct Script {
    std::deque<std::string> commands;
    std::chrono::steady_clock::time_point next = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
    std::chrono::steady_clock::time_point giveUp{};

    void Pause(int ms) { next = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms); }

    void Fail(App& app, const std::string& why) {
        std::printf("script: %s\n", why.c_str());
        app.exitCode = 3;
        app.running = false;
    }

    void Step(App& app) {
        if (std::chrono::steady_clock::now() < next) return;
        if (commands.empty()) {
            app.running = false;
            return;
        }
        const std::string command = commands.front();
        const size_t colon = command.find(':');
        const std::string what = command.substr(0, colon);
        const std::string value = colon == std::string::npos ? "" : command.substr(colon + 1);
        if (what == "window") {  // this one waits: it stays in the queue until the window is there
            const auto now = std::chrono::steady_clock::now();
            if (giveUp == std::chrono::steady_clock::time_point{}) giveUp = now + std::chrono::seconds(15);
            if (app.runtime.Document(value)) {
                commands.pop_front();
                giveUp = {};
                Pause(200);
            } else if (now > giveUp) {
                Fail(app, "the window never showed: " + value);
            }
            return;
        }
        commands.pop_front();
        Pause(150);
        std::printf("> %s\n", command.c_str());
        if (what == "wait") {
            Pause(std::atoi(value.c_str()));
        } else if (what == "size") {
            int width = 0, height = 0;
            if (!ParseSize(value, &width, &height)) return Fail(app, "size:WIDTHxHEIGHT");
            SetInside(app.window, width, height);
            Pause(300);
        } else if (what == "minimize" || what == "maximize" || what == "restore") {
            ShowWindow(app.window, what == "minimize" ? SW_MINIMIZE : what == "maximize" ? SW_MAXIMIZE : SW_RESTORE);
            Pause(600);
        } else if (what == "click") {
            Rml::Element* element = Find(app, value);
            if (!element) return Fail(app, "no such element: " + value);
            element->ScrollIntoView(false);
            app.runtime.Update();
            const Rml::Vector2f at = element->GetAbsoluteOffset(Rml::BoxArea::Border) + element->GetBox().GetSize(Rml::BoxArea::Border) * 0.5f;
            const LPARAM point = MAKELPARAM(static_cast<int>(at.x), static_cast<int>(at.y));
            PostMessageW(app.window, WM_MOUSEMOVE, 0, point);
            PostMessageW(app.window, WM_LBUTTONDOWN, MK_LBUTTON, point);
            PostMessageW(app.window, WM_LBUTTONUP, 0, point);
        } else if (what == "type") {
            for (wchar_t unit : RmlWin32::ConvertToUTF16(value)) PostMessageW(app.window, WM_CHAR, unit, 1);
        } else if (what == "key") {
            const int key = value == "enter" ? VK_RETURN : value == "tab" ? VK_TAB : value == "backspace" ? VK_BACK
                            : value == "delete" ? VK_DELETE : value == "end" ? VK_END : 0;
            if (!key) return Fail(app, "no such key: " + value);
            PostMessageW(app.window, WM_KEYDOWN, key, 1);
            PostMessageW(app.window, WM_KEYUP, key, 1);
        } else if (what == "text") {
            Rml::Element* element = Find(app, value);
            if (!element) return Fail(app, "no such element: " + value);
            std::printf("%s = %s\n", value.c_str(), element->GetInnerRML().c_str());
        } else if (what == "shot") {
            app.Frame();
            app.Frame();
            Sleep(120);  // Windows composes what was presented a moment later
            if (!Shot(app.window, fs::path(RmlWin32::ConvertToUTF16(value)))) return Fail(app, "cannot save " + value);
            std::printf("saved %s\n", value.c_str());
        } else if (what == "quit") {
            app.running = false;
        } else {
            Fail(app, "no such command: " + command);
        }
    }
};

void PrintAction(const mdmp::ui::Action& action) {
    std::printf("action %s %s", action.doc.c_str(), action.action.c_str());
    for (const auto& [key, value] : action.values)
        std::printf(" %s=\"%s\"", key.c_str(), key.starts_with("password") ? "***" : value.c_str());
    std::printf("\n");
}

void FromServer(App& app) {
    app.client->Poll(0);
    mdmp::ClientEvent e;
    using Type = mdmp::ClientEvent::Type;
    while (app.client->NextEvent(&e)) {
        std::string error;
        switch (e.type) {
        case Type::Welcome: std::printf("joined %s\n", e.text.c_str()); break;
        case Type::Rejected:
        case Type::Disconnected:
            std::printf("disconnected %s\n", e.text.c_str());
            app.exitCode = 2;
            app.running = false;
            break;
        case Type::AssetsReady: {
            app.runtime.ForgetCachedFiles();
            std::vector<std::string> paths;
            for (const auto& file : app.client->Files()) paths.push_back(file.first);
            app.runtime.LoadFonts(paths);
            std::printf("files ready: %zu\n", paths.size());
            break;
        }
        case Type::UiShow:
            std::printf("show %s (%s)\n", e.doc.c_str(), e.modal ? "modal" : "not modal");
            if (!app.runtime.Show(e.doc, e.path, e.modal, e.data, &error)) std::printf("cannot show: %s\n", error.c_str());
            break;
        case Type::UiHide:
            std::printf("hide %s\n", e.doc.c_str());
            app.runtime.Hide(e.doc);
            break;
        case Type::UiData:
            if (!app.runtime.SetData(e.doc, e.data, &error)) std::printf("data refused: %s\n", error.c_str());
            break;
        // as a player without a game: the rules are taken, and the world is entered at once
        case Type::Policy: app.client->AckPolicy(e.number); break;
        case Type::EnterWorld:
            std::printf("enter world: map %s\n", e.place.map.c_str());
            app.client->Spawned(e.number);
            break;
        case Type::Error: std::printf("error %s\n", e.text.c_str()); break;
        default: break;
        }
    }
}

int Usage() {
    std::printf("mdmp_ui_preview --resource FOLDER [--window FILE] [--data JSON | --data-file FILE]\n"
                "mdmp_ui_preview --server HOST:PORT [--name NAME]\n"
                "  [--size 1280x720] [--scale 1.0] [--script \"...\"]\n");
    return 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string server, name = "Preview", data = "{}", document, script;
    fs::path resource;
    int width = 1280, height = 720;
    float scale = 0;
    for (int i = 1; i < argc; i++) {
        const std::string key = Utf8(argv[i]);
        if (i + 1 >= argc) return Usage();
        const wchar_t* raw = argv[++i];
        const std::string value = Utf8(raw);
        if (key == "--server") server = value;
        else if (key == "--name") name = value;
        else if (key == "--resource") resource = fs::path(raw);
        else if (key == "--window") document = value;
        else if (key == "--data") data = value;
        else if (key == "--data-file") {
            if (!ReadAll(fs::path(raw), &data)) {
                std::printf("cannot read %s\n", value.c_str());
                return 1;
            }
            if (data.starts_with("\xEF\xBB\xBF")) data.erase(0, 3);
        } else if (key == "--size") {
            if (!ParseSize(value, &width, &height)) return Usage();
        } else if (key == "--scale") {
            scale = static_cast<float>(std::atof(value.c_str()));
        } else if (key == "--script") script = value;
        else return Usage();
    }
    if (server.empty() == resource.empty()) return Usage();

    App app;
    app.fixedScale = scale;
    std::string resourceName;
    if (!resource.empty()) {
        std::error_code ec;
        const fs::path folder = fs::weakly_canonical(resource, ec);
        if (ec || !fs::is_directory(folder)) {
            std::printf("not a folder: %s\n", Utf8(resource.c_str()).c_str());
            return 1;
        }
        resource = folder;
        resourceName = Utf8(folder.filename().c_str());
        if (document.empty()) {
            std::vector<std::string> found;
            for (const auto& entry : fs::recursive_directory_iterator(folder))
                if (entry.is_regular_file() && entry.path().extension() == ".rml")
                    found.push_back(Utf8(entry.path().lexically_relative(folder).generic_wstring().c_str()));
            if (found.size() != 1) {
                std::printf("say which window with --window:\n");
                for (const auto& file : found) std::printf("  %s\n", file.c_str());
                return 1;
            }
            document = found[0];
        }
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW windowClass{};
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = Procedure;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = L"mdmp_ui_preview";
    RegisterClassW(&windowClass);
    app.window = CreateWindowExW(0, windowClass.lpszClassName, L"MDMP: podgląd okien", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                 width, height, nullptr, nullptr, windowClass.hInstance, nullptr);
    if (!app.window) {
        std::printf("no window\n");
        return 1;
    }
    SetInside(app.window, width, height);

    Backend::RmlRendererSettings settings{};
    settings.vsync = true;
    settings.msaa_sample_count = RMLUI_RENDER_BACKEND_FIELD_MSAA_SAMPLE_COUNT;
    app.renderer = std::make_unique<mdmp::ui::RendererDx12>(app.window, settings);
    if (!*app.renderer) {
        std::printf("DirectX 12 cannot start\n");
        return 1;
    }
    app.platform.SetWindow(app.window);

    mdmp::ui::Settings ui;
    ui.platform = &app.platform;
    ui.log = [&app](const std::string& line) {
        app.errors++;
        std::printf("%s\n", line.c_str());
    };
    ui.read = [&](const std::string& path, std::string* bytes) {
        if (app.client) {
            const fs::path file = app.client->AssetFile(path);
            return !file.empty() && ReadAll(file, bytes);
        }
        // this resource's files, and those of the resources beside it (a theme it includes), as a player would get them
        const size_t slash = path.find('/');
        if (slash == std::string::npos) return false;
        const std::string owner = path.substr(0, slash);
        const fs::path home = owner == resourceName ? resource : resource.parent_path() / owner;
        std::error_code ec;
        if (owner != resourceName && !fs::exists(home / "meta.xml", ec)) return false;
        return ReadAll(home / fs::path(path.substr(slash + 1)), bytes);
    };
    std::string error;
    if (!app.runtime.Start(app.renderer.get(), std::move(ui), &error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    Rml::SetTextInputHandler(&app.ime);
    if (!app.runtime.LoadSystemFonts()) std::printf("Windows' Segoe UI cannot be loaded\n");

    g_app = &app;
    app.Resized();
    ShowWindow(app.window, SW_SHOWNORMAL);

    if (!server.empty()) {
        const size_t colon = server.rfind(':');
        const int port = colon == std::string::npos ? 0 : std::atoi(server.c_str() + colon + 1);
        wchar_t temporary[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, temporary);
        app.client = std::make_unique<mdmp::Client>(fs::path(temporary) / "mdmp_ui_preview" / "cache");
        if (port <= 0 || port > 65535 || !app.client->Connect(server.substr(0, colon), static_cast<uint16_t>(port), name, &error)) {
            std::printf("cannot connect: %s\n", error.empty() ? "--server HOST:PORT" : error.c_str());
            app.exitCode = 1;
            app.running = false;
        }
    } else {
        // fonts of this resource and of those beside it, as a player of the whole server would have them
        std::vector<std::string> fonts;
        std::error_code ec;
        for (const auto& beside : fs::directory_iterator(resource.parent_path(), ec)) {
            if (!beside.is_directory() || !fs::exists(beside.path() / "meta.xml", ec)) continue;
            const std::string owner = Utf8(beside.path().filename().c_str());
            for (const auto& entry : fs::recursive_directory_iterator(beside.path(), ec))
                if (entry.is_regular_file())
                    fonts.push_back(owner + "/" + Utf8(entry.path().lexically_relative(beside.path()).generic_wstring().c_str()));
        }
        app.runtime.LoadFonts(fonts);
        if (!app.runtime.Show(resourceName + ":" + document, resourceName + "/" + document, true, data, &error)) {
            std::printf("cannot show: %s\n", error.c_str());
            app.exitCode = 1;
            app.running = false;
        }
    }

    Script steps;
    for (size_t from = 0; from < script.size();) {
        size_t to = script.find(';', from);
        if (to == std::string::npos) to = script.size();
        if (to > from) steps.commands.push_back(script.substr(from, to - from));
        from = to + 1;
    }

    while (app.running) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (app.client) FromServer(app);
        mdmp::ui::Action action;
        while (app.runtime.TakeAction(&action)) {
            PrintAction(action);
            if (app.client) app.client->UiEvent(action.doc, action.action, action.values);
        }
        if (!script.empty() && app.running) steps.Step(app);
        app.Frame();
        if (IsIconic(app.window)) Sleep(20);
    }

    if (app.client) app.client->Disconnect();
    if (app.errors) std::printf("%d problem(s) reported by the interface (above)\n", app.errors);
    g_app = nullptr;
    Rml::SetTextInputHandler(nullptr);
    app.runtime.Stop();
    app.renderer.reset();
    DestroyWindow(app.window);
    return app.exitCode;
}
