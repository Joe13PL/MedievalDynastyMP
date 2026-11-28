#include "game_ui.h"

#include "../ui/ui_dx12.h"  // first: it includes <windows.h> the way the renderer needs it

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi_Platform_Win32.h>

#include <d3dcompiler.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <fstream>
#include <mutex>

#include "own_windows.h"

namespace mdmp::game {

using Microsoft::WRL::ComPtr;

float UiScale(unsigned height) { return std::clamp(static_cast<float>(height) / 1080.0f, 0.6f, 3.0f); }

namespace {

// Lays a texture of premultiplied colour over the frame, pixel for pixel, and on top of it a mouse pointer: the game
// keeps Windows' one hidden (it sets no shape, again and again), so the windows bring their own.
const char* const kShader = R"HLSL(
Texture2D windows : register(t0);
cbuffer Pointer : register(b0) {
    float2 tip;     // in pixels of the frame
    float size;     // pixels per unit of the arrow
    float visible;
};
static const float2 arrow[7] = { float2(0, 0), float2(0, 17), float2(4, 13.2), float2(7, 20), float2(10, 18.6),
                                 float2(7.1, 12), float2(12.2, 12) };
float4 Vertex(uint id : SV_VertexID) : SV_Position {
    float2 corner = float2((id << 1) & 2, id & 2);  // one triangle that covers the whole frame
    return float4(corner * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 Pixel(float4 position : SV_Position) : SV_Target {
    float4 colour = windows.Load(int3(position.xy, 0));
    const float2 p = (position.xy - tip) / size;
    if (visible > 0 && p.x > -2 && p.y > -2 && p.x < 15 && p.y < 23) {
        bool inside = false;
        float nearest = 1000;
        for (int i = 0, j = 6; i < 7; j = i++) {
            const float2 a = arrow[i], edge = arrow[j] - a, from = p - a;
            nearest = min(nearest, length(from - edge * saturate(dot(from, edge) / dot(edge, edge))));
            if ((a.y > p.y) != (arrow[j].y > p.y) && p.x < a.x + edge.x * (p.y - a.y) / edge.y) inside = !inside;
        }
        float4 mine = inside ? float4(1, 1, 1, 1) : float4(0, 0, 0, 0);
        mine = lerp(mine, float4(0, 0, 0, 1), saturate(1.8 - nearest));  // a dark rim: seen on light and dark
        colour = mine + colour * (1 - mine.a);
    }
    return colour;
}
)HLSL";

struct Pointer {  // as the shader's constants
    float x = 0, y = 0, size = 1, visible = 0;
};

class Layer {
public:
    // Records into the frame's list: `windows` (in the COMMON state, the frame's size) over the frame's target.
    bool Draw(const Frame& frame, ID3D12Resource* windows, const Pointer& pointer, std::string* error) {
        if (!Prepare(frame, error)) return false;
        const UINT step = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_CPU_DESCRIPTOR_HANDLE cpu = views_->GetCPUDescriptorHandleForHeapStart();
        D3D12_GPU_DESCRIPTOR_HANDLE gpu = views_->GetGPUDescriptorHandleForHeapStart();
        cpu.ptr += static_cast<SIZE_T>(frame.slot) * step;  // the slot's own: the card may still read the others
        gpu.ptr += static_cast<UINT64>(frame.slot) * step;
        device_->CreateShaderResourceView(windows, nullptr, cpu);

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = windows;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        ID3D12GraphicsCommandList* list = frame.list;
        list->ResourceBarrier(1, &barrier);
        ID3D12DescriptorHeap* heaps[] = {views_.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetGraphicsRootSignature(signature_.Get());
        list->SetPipelineState(pipeline_.Get());
        list->SetGraphicsRootDescriptorTable(0, gpu);
        list->SetGraphicsRoot32BitConstants(1, 4, &pointer, 0);
        const D3D12_VIEWPORT viewport{0, 0, static_cast<float>(frame.width), static_cast<float>(frame.height), 0, 1};
        const D3D12_RECT all{0, 0, static_cast<LONG>(frame.width), static_cast<LONG>(frame.height)};
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &all);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3, 1, 0, 0);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        list->ResourceBarrier(1, &barrier);
        return true;
    }

    void Release() {
        pipeline_.Reset();
        signature_.Reset();
        views_.Reset();
        device_.Reset();
        format_ = 0;
    }

private:
    bool Prepare(const Frame& frame, std::string* error) {
        if (device_.Get() == frame.device && format_ == frame.format && slots_ >= frame.buffers) return true;
        Release();
        auto fail = [&](const char* what) {
            *error = what;
            Release();
            return false;
        };
        device_ = frame.device;
        format_ = frame.format;
        slots_ = frame.buffers;
        D3D12_DESCRIPTOR_HEAP_DESC heap{};
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.NumDescriptors = slots_;
        heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(device_->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&views_)))) return fail("no descriptors");

        D3D12_DESCRIPTOR_RANGE range{};
        range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors = 1;
        D3D12_ROOT_PARAMETER parameters[2]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable.NumDescriptorRanges = 1;
        parameters[0].DescriptorTable.pDescriptorRanges = &range;
        parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants.Num32BitValues = 4;
        parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC root{};
        root.NumParameters = 2;
        root.pParameters = parameters;
        ComPtr<ID3DBlob> blob, problems, vertex, pixel;
        if (FAILED(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &problems)) ||
            FAILED(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&signature_))))
            return fail("no root signature");
        const size_t length = std::strlen(kShader);
        if (FAILED(D3DCompile(kShader, length, nullptr, nullptr, nullptr, "Vertex", "vs_5_0", 0, 0, &vertex, &problems)) ||
            FAILED(D3DCompile(kShader, length, nullptr, nullptr, nullptr, "Pixel", "ps_5_0", 0, 0, &pixel, &problems)))
            return fail("the shaders do not compile");

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = signature_.Get();
        pipeline.VS = {vertex->GetBufferPointer(), vertex->GetBufferSize()};
        pipeline.PS = {pixel->GetBufferPointer(), pixel->GetBufferSize()};
        D3D12_RENDER_TARGET_BLEND_DESC& blend = pipeline.BlendState.RenderTarget[0];
        blend.BlendEnable = TRUE;  // premultiplied: what the windows cover of the frame goes, the rest stays
        blend.SrcBlend = D3D12_BLEND_ONE;
        blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        blend.BlendOp = D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        blend.LogicOp = D3D12_LOGIC_OP_NOOP;
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.SampleMask = UINT_MAX;
        pipeline.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pipeline.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.NumRenderTargets = 1;
        pipeline.RTVFormats[0] = static_cast<DXGI_FORMAT>(format_);
        pipeline.SampleDesc.Count = 1;
        if (FAILED(device_->CreateGraphicsPipelineState(&pipeline, IID_PPV_ARGS(&pipeline_)))) return fail("no pipeline for this format");
        return true;
    }

    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12DescriptorHeap> views_;
    ComPtr<ID3D12RootSignature> signature_;
    ComPtr<ID3D12PipelineState> pipeline_;
    int format_ = 0;
    unsigned slots_ = 0;
};

struct Command {
    enum class Type { Files, Show, Own, Hide, HideAll, Data, ShowProblems, Problem } type;
    std::string doc, path, data, rml;  // Problem: the line in `data`
    bool modal = true;                 // ShowProblems: whether
    bool underneath = false;           // Own
    std::map<std::string, std::filesystem::path> files;
};

constexpr size_t kProblemsKept = 8;
constexpr size_t kProblemLength = 300;  // bytes

// A line as a JSON string. A byte that is not part of a UTF-8 character becomes "?": a message may quote any bytes.
std::string Quoted(const std::string& line) {
    std::string out = "\"";
    for (size_t i = 0; i < line.size();) {
        const auto c = static_cast<unsigned char>(line[i]);
        const size_t length = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        bool whole = length != 0 && i + length <= line.size() && c != 0xC0 && c != 0xC1 && c < 0xF5;
        for (size_t k = 1; whole && k < length; k++) whole = (static_cast<unsigned char>(line[i + k]) & 0xC0) == 0x80;
        if (whole && length == 3) {  // not too long a form, and not half of a pair
            const auto next = static_cast<unsigned char>(line[i + 1]);
            whole = !(c == 0xE0 && next < 0xA0) && !(c == 0xED && next >= 0xA0);
        }
        if (whole && length == 4) {
            const auto next = static_cast<unsigned char>(line[i + 1]);
            whole = !(c == 0xF0 && next < 0x90) && !(c == 0xF4 && next >= 0x90);
        }
        if (!whole) {
            out += '?';
            i++;
        } else if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
            i++;
        } else if (c < 0x20 || c == 0x7F) {
            out += ' ';
            i++;
        } else {
            out.append(line, i, length);
            i += length;
        }
    }
    return out + "\"";
}

// What the mouse and keyboard did, noted on the window's thread and given to the windows on the thread that draws.
struct Input {
    enum class Type { Move, Leave, Down, Up, Wheel, KeyDown, KeyUp, Text } type;
    int x = 0, y = 0;                    // Move: pixels of the window's inside
    int clientWidth = 0, clientHeight = 0;  // ... whose size that is, which need not be the frame's
    int button = 0;                      // Down, Up: 0 left, 1 right, 2 middle
    float wheel = 0;
    Rml::Input::KeyIdentifier key = Rml::Input::KI_UNKNOWN;
    Rml::Character character{};
    int modifiers = 0;
};
// Windows' clipboard for the windows' fields. RmlUi uses it only when the player copies or pastes in a field.
class Clipboard final : public Rml::SystemInterface {
public:
    std::atomic<HWND> owner{nullptr};

    void SetClipboardText(const Rml::String& text) override {
        const std::wstring wide = RmlWin32::ConvertToUTF16(text);
        if (!OpenClipboard(owner)) return;
        EmptyClipboard();
        if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (wide.size() + 1) * sizeof(wchar_t))) {
            if (void* to = GlobalLock(memory)) {
                std::memcpy(to, wide.c_str(), (wide.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(memory);
                if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
            } else {
                GlobalFree(memory);
            }
        }
        CloseClipboard();
    }
    void GetClipboardText(Rml::String& text) override {
        text.clear();
        if (!OpenClipboard(owner)) return;
        if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
            if (const auto* wide = static_cast<const wchar_t*>(GlobalLock(data))) {
                const size_t length = wcsnlen(wide, std::min<size_t>(GlobalSize(data) / sizeof(wchar_t), kMaxPaste));
                std::wstring copy(wide, length);
                std::erase(copy, L'\r');
                text = RmlWin32::ConvertToUTF8(copy);
                GlobalUnlock(data);
            }
        }
        CloseClipboard();
    }

private:
    static constexpr size_t kMaxPaste = 4096;
};

constexpr size_t kMaxInput = 512;
constexpr unsigned kEmergencyKey = VK_F10;

}  // namespace

struct GameUi::Impl {
    std::function<void(const std::string&)> log;

    std::mutex mutex;  // commands, actions and input
    std::vector<Command> commands;
    std::vector<ui::Action> actions;
    std::vector<Input> input;
    std::atomic<bool> waiting{false};
    std::atomic<unsigned long long> painted{0};
    std::atomic<bool> modal{false};   // a modal window is there: input belongs to the windows
    std::atomic<bool> hidden{false};  // F10: the player took the screen and the input back
    KeyWatch keys;                    // the server's keys, from the window's messages

    // the window's thread only
    bool tracking = false;           // WM_MOUSELEAVE was asked for
    wchar_t surrogate = 0;           // the first half of a character outside the basic plane
    void Note(Input event) {
        std::lock_guard<std::mutex> lock(mutex);
        // moves pile up while no frames come: only the last one matters
        if (event.type == Input::Type::Move && !input.empty() && input.back().type == Input::Type::Move) input.back() = event;
        else if (input.size() < kMaxInput) input.push_back(event);
    }

    // Gives the windows what the mouse and keyboard did since the last frame.
    void Feed(const Frame& frame) {
        std::vector<Input> events;
        {
            std::lock_guard<std::mutex> lock(mutex);
            events.swap(input);
        }
        for (const Input& event : events) {
            Rml::Context* context = runtime.InputContext();  // again each time: a click can change the windows
            if (!context) return;
            switch (event.type) {
            case Input::Type::Move: {
                if (event.clientWidth <= 0 || event.clientHeight <= 0) break;
                const int x = static_cast<int>(static_cast<long long>(event.x) * frame.width / event.clientWidth);
                const int y = static_cast<int>(static_cast<long long>(event.y) * frame.height / event.clientHeight);
                context->ProcessMouseMove(x, y, event.modifiers);
                if (turning && frame.width > 0) {
                    std::lock_guard<std::mutex> lock(mutex);
                    turned += static_cast<float>(x - pointerX) * 360.0f / static_cast<float>(frame.width);
                }
                pointerX = x;
                pointerY = y;
                pointerThere = true;
                break;
            }
            case Input::Type::Leave:
                context->ProcessMouseLeave();
                pointerThere = false;
                turning = false;
                break;
            case Input::Type::Down:
                if (event.button == 0) {
                    // a drag that starts where no window is (a document's own empty body counts as none)
                    Rml::Element* over = context->GetHoverElement();
                    turning = !over || over == context->GetRootElement() ||
                              over == static_cast<Rml::Element*>(over->GetOwnerDocument());
                }
                context->ProcessMouseButtonDown(event.button, event.modifiers);
                break;
            case Input::Type::Up:
                if (event.button == 0) turning = false;
                context->ProcessMouseButtonUp(event.button, event.modifiers);
                break;
            case Input::Type::Wheel: context->ProcessMouseWheel(Rml::Vector2f(0.0f, event.wheel), event.modifiers); break;
            case Input::Type::KeyDown: context->ProcessKeyDown(event.key, event.modifiers); break;
            case Input::Type::KeyUp: context->ProcessKeyUp(event.key, event.modifiers); break;
            case Input::Type::Text: context->ProcessTextInput(event.character); break;
            }
            runtime.Update();
        }
    }

    // below: the thread that shows the frames only
    int pointerX = 0, pointerY = 0;  // pixels of the frame
    bool pointerThere = false;       // the mouse has moved over the window
    bool turning = false;            // a drag that started where no window is
    float turned = 0;                // degrees since the last TakeTurn, guarded by `mutex`
    std::function<bool()> systemPointerShown = [] {
        CURSORINFO info{sizeof(info)};
        return GetCursorInfo(&info) && (info.flags & CURSOR_SHOWING) != 0 && info.hCursor != nullptr;
    };
    std::map<std::string, std::filesystem::path> files;
    std::map<std::string, std::string> own;  // the client's own windows: path -> RML
    bool filesChanged = false;
    std::unique_ptr<ui::RendererDx12> renderer;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    Clipboard clipboard;
    ui::Runtime runtime;
    Layer layer;
    std::atomic<size_t> shown{0};  // windows the server has up
    std::atomic<bool> broken{false};
    // what went wrong with the server's windows, and the window that lists it
    std::deque<std::pair<std::string, unsigned>> problems;  // line, how often in a row
    unsigned long long problemCount = 0;
    bool showProblems = false;
    bool problemsChanged = false;
    bool quiet = false;  // the list itself is being drawn: it never reports on itself

    void Log(const std::string& line) {
        if (log) log(line);
    }

    // The thread that shows the frames (RmlUi's own reports come there too).
    void Note(const std::string& line) {
        if (quiet) return;
        // where in an expression RmlUi stumbled comes on further lines, indented, with a "^" under the place: they say
        // nothing in a list, client.log has them
        for (const std::string_view prefix : {"RmlUi warning: ", "RmlUi error: "})
            if (line.size() > prefix.size() && line.starts_with(prefix) && line[prefix.size()] == ' ') return;
        std::string text = line.substr(0, kProblemLength);  // a character cut in half becomes "?" in the list
        problemCount++;
        for (auto& [known, times] : problems)
            if (known == text) {
                times++;
                text.clear();
                break;
            }
        if (!text.empty()) {
            problems.emplace_back(std::move(text), 1);
            if (problems.size() > kProblemsKept) problems.pop_front();
        }
        problemsChanged = true;
        if (showProblems) waiting = true;  // a frame to put it on
    }

    void Trouble(const std::string& line) {
        Log("windows: " + line);
        Note(line);
    }

    // Puts the list of problems on the screen, up to date, or takes it off.
    void SyncProblems() {
        const bool wanted = showProblems && !problems.empty();
        const bool there = runtime.Document(kProblemsDoc) != nullptr;
        if (!wanted) {
            if (there) runtime.Hide(kProblemsDoc);
            return;
        }
        if (there && !problemsChanged) return;
        problemsChanged = false;
        std::string data = "{\"total\":" + std::to_string(problemCount) + ",\"lines\":[";
        for (size_t i = 0; i < problems.size(); i++) {
            const auto& [line, times] = problems[i];
            data += (i ? "," : "") + Quoted(times > 1 ? line + " (x" + std::to_string(times) + ")" : line);
        }
        data += "]}";
        std::string error;
        quiet = true;
        own[kProblemsPath] = kProblemsRml;
        const bool done = there ? runtime.SetData(kProblemsDoc, data, &error)
                                : runtime.Show(kProblemsDoc, kProblemsPath, false, data, &error, true);
        quiet = false;
        if (!done) Log("windows: the list of problems cannot be shown: " + error);
    }

    void Put(Command command) {
        std::lock_guard<std::mutex> lock(mutex);
        if (commands.size() >= 4096) commands.erase(commands.begin());  // nothing is drawn for a long time: keep the news
        commands.push_back(std::move(command));
        waiting = true;
    }

    void GiveUp(const std::string& why) {
        broken = true;
        Log("windows: " + why + "; they are not drawn");
        Stop();
    }

    // RmlUi and its renderer, with the game's device and queue.
    bool Start(const Frame& frame) {
        if (renderer && device.Get() != frame.device) {
            GiveUp("the game changed its graphics device");
            return false;
        }
        if (renderer) {
            if (queue.Get() != frame.queue) {
                renderer->Set_HostQueue(frame.queue);
                queue = frame.queue;
                Log("windows: the game shows its frames with another queue now");
            }
            return true;
        }
        Backend::RmlRendererSettings settings{};
        settings.msaa_sample_count = RMLUI_RENDER_BACKEND_FIELD_MSAA_SAMPLE_COUNT;
        renderer = std::make_unique<ui::RendererDx12>(frame.device, frame.queue, settings);
        if (!*renderer) {
            renderer.reset();
            GiveUp("the renderer cannot start on the game's device");
            return false;
        }
        device = frame.device;
        queue = frame.queue;
        renderer->SetViewport(static_cast<int>(frame.width), static_cast<int>(frame.height));
        ui::Settings setup;
        setup.log = [this](const std::string& line) {  // RmlUi's errors and warnings, and ours about the windows
            Log(line);
            Note(line);
        };
        setup.platform = &clipboard;
        setup.read = [this](const std::string& path, std::string* bytes) {
            if (const auto mine = own.find(path); mine != own.end()) {  // before the server's: it cannot stand in for them
                *bytes = mine->second;
                return true;
            }
            const auto found = files.find(path);
            if (found == files.end()) return false;
            std::ifstream in(found->second, std::ios::binary);
            if (!in) return false;
            bytes->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            return true;
        };
        std::string error;
        if (!runtime.Start(renderer.get(), std::move(setup), &error)) {
            GiveUp(error);
            return false;
        }
        if (!runtime.LoadSystemFonts()) Log("windows: Windows' Segoe UI cannot be loaded");
        filesChanged = !files.empty();
        Log("windows: RmlUi draws on the game's frames");
        return true;
    }

    void Apply(Command& command) {
        std::string error;
        switch (command.type) {
        case Command::Type::Files:  // taken before the renderer starts, as are these two
        case Command::Type::ShowProblems:
        case Command::Type::Problem: break;
        case Command::Type::Show:
            if (runtime.Show(command.doc, command.path, command.modal, command.data, &error)) Log("windows: showing " + command.doc);
            else Trouble("cannot show " + command.doc + ": " + error);
            break;
        case Command::Type::Own:
            own[command.path] = std::move(command.rml);
            if (!command.underneath) hidden = false;  // F10 was about the server's windows
            if (runtime.Show(command.doc, command.path, command.modal, command.data, &error, false, command.underneath))
                Log("windows: showing " + command.doc);
            else Trouble("cannot show " + command.doc + ": " + error);
            break;
        case Command::Type::Hide: runtime.Hide(command.doc); break;
        case Command::Type::HideAll: runtime.HideAll(); break;
        case Command::Type::Data:
            if (!runtime.SetData(command.doc, command.data, &error)) Trouble("data for " + command.doc + " refused: " + error);
            break;
        }
    }

    void Collect() {
        ui::Action action;
        std::vector<ui::Action> taken;
        while (runtime.TakeAction(&action)) taken.push_back(std::move(action));
        if (taken.empty()) return;
        std::lock_guard<std::mutex> lock(mutex);
        for (auto& one : taken)
            if (actions.size() < 256) actions.push_back(std::move(one));
    }

    void Stop() {
        modal = false;
        runtime.Stop();  // while the renderer is there
        renderer.reset();
        layer.Release();
        queue.Reset();
        device.Reset();
        shown = 0;
    }
};

GameUi::GameUi(std::function<void(const std::string&)> log) : impl_(std::make_unique<Impl>()) { impl_->log = std::move(log); }
GameUi::~GameUi() { Close(); }

void GameUi::SetFiles(std::map<std::string, std::filesystem::path> files) {
    Command command{Command::Type::Files};
    command.files = std::move(files);
    impl_->Put(std::move(command));
}
void GameUi::Show(std::string doc, std::string path, bool modal, std::string data) {
    Command command{Command::Type::Show};
    command.doc = std::move(doc);
    command.path = std::move(path);
    command.modal = modal;
    command.data = std::move(data);
    impl_->Put(std::move(command));
}
void GameUi::Hide(std::string doc) {
    Command command{Command::Type::Hide};
    command.doc = std::move(doc);
    impl_->Put(std::move(command));
}
void GameUi::HideAll() { impl_->Put(Command{Command::Type::HideAll}); }
void GameUi::ShowOwn(std::string doc, std::string path, std::string rml, bool modal, std::string data, bool underneath) {
    Command command{Command::Type::Own};
    command.underneath = underneath;
    command.doc = std::move(doc);
    command.path = std::move(path);
    command.rml = std::move(rml);
    command.modal = modal;
    command.data = std::move(data);
    impl_->Put(std::move(command));
}
void GameUi::SetData(std::string doc, std::string data) {
    Command command{Command::Type::Data};
    command.doc = std::move(doc);
    command.data = std::move(data);
    impl_->Put(std::move(command));
}

void GameUi::ShowProblems(bool shown) {
    Command command{Command::Type::ShowProblems};
    command.modal = shown;
    impl_->Put(std::move(command));
}
void GameUi::Problem(std::string line) {
    Command command{Command::Type::Problem};
    command.data = std::move(line);
    impl_->Put(std::move(command));
}
void GameUi::SetKeys(const std::vector<std::string>& keys) { impl_->keys.Set(keys); }
std::vector<KeyEvent> GameUi::TakeKeys() { return impl_->keys.Take(); }
bool GameUi::InputTaken() const { return impl_->modal && !impl_->hidden && !impl_->broken; }

float GameUi::TakeTurn() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const float degrees = impl_->modal && !impl_->hidden ? impl_->turned : 0;
    impl_->turned = 0;
    return degrees;
}

std::vector<ui::Action> GameUi::TakeActions() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::vector<ui::Action> out;
    out.swap(impl_->actions);
    return out;
}

unsigned long long GameUi::Painted() const { return impl_->painted; }
void GameUi::SetSystemPointerProbe(std::function<bool()> shown) { impl_->systemPointerShown = std::move(shown); }

bool GameUi::Wanted() { return !impl_->broken && (impl_->waiting || impl_->shown > 0); }

bool GameUi::OnWindowMessage(HWND window, unsigned message, unsigned long long wParam, long long lParam, long long* result) {
    Impl& ui = *impl_;
    ui.clipboard.owner = window;
    // F10 comes as a system key; it is ours while the server has windows up, shown or hidden
    if ((message == WM_SYSKEYDOWN || message == WM_KEYDOWN) && wParam == kEmergencyKey && ui.shown > 0) {
        if (!(lParam & (1LL << 30))) {  // not a repeat of a held key
            ui.hidden = !ui.hidden;
            ui.waiting = true;  // a frame to take the change over
            ui.Log(ui.hidden ? "windows: hidden with F10; the game has the mouse and keyboard" : "windows: shown again with F10");
        }
        *result = 0;
        return true;
    }
    const bool windowsTake = ui.modal && !ui.hidden && !ui.broken;
    ui.keys.OnMessage(message, wParam, lParam, windowsTake);  // the server's keys are only listened for
    if (!windowsTake) return false;
    Input event{};
    event.modifiers = RmlWin32::GetKeyModifierState();  // as it is on this thread, where the keys arrive
    *result = 0;
    switch (message) {
    case WM_MOUSEMOVE: {
        RECT inside{};
        GetClientRect(window, &inside);
        event.type = Input::Type::Move;
        event.x = GET_X_LPARAM(lParam);
        event.y = GET_Y_LPARAM(lParam);
        event.clientWidth = inside.right;
        event.clientHeight = inside.bottom;
        ui.Note(event);
        if (!ui.tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            ui.tracking = TrackMouseEvent(&track) != FALSE;
        }
        return true;
    }
    case WM_MOUSELEAVE:
        ui.tracking = false;
        event.type = Input::Type::Leave;
        ui.Note(event);
        return false;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONDBLCLK:
        event.type = Input::Type::Down;
        event.button = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK   ? 0
                       : message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK ? 1
                                                                                  : 2;
        SetCapture(window);  // a drag that leaves the window still ends here
        ui.Note(event);
        return true;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        event.type = Input::Type::Up;
        event.button = message == WM_LBUTTONUP ? 0 : message == WM_RBUTTONUP ? 1 : 2;
        if (GetCapture() == window) ReleaseCapture();
        ui.Note(event);
        return false;  // releases reach the game too
    case WM_XBUTTONDOWN:
    case WM_XBUTTONDBLCLK: *result = TRUE; return true;
    case WM_MOUSEWHEEL:
        event.type = Input::Type::Wheel;
        event.wheel = -static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA;
        ui.Note(event);
        return true;
    case WM_MOUSEHWHEEL: return true;
    case WM_INPUT:
        // raw mouse movement turns the game's camera; Windows still wants its own part done
        *result = DefWindowProcW(window, message, static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam));
        return true;
    case WM_KEYDOWN:
        // a held Enter sends a form once, and a held Escape cancels once
        if ((wParam == VK_RETURN || wParam == VK_ESCAPE) && (lParam & (1LL << 30))) return true;
        event.type = Input::Type::KeyDown;
        event.key = RmlWin32::ConvertKey(static_cast<int>(wParam));
        ui.Note(event);
        return true;
    case WM_KEYUP:
        event.type = Input::Type::KeyUp;
        event.key = RmlWin32::ConvertKey(static_cast<int>(wParam));
        ui.Note(event);
        return false;
    case WM_CHAR: {
        const wchar_t unit = static_cast<wchar_t>(wParam);
        if (IS_HIGH_SURROGATE(unit)) {
            ui.surrogate = unit;
            return true;
        }
        uint32_t code = unit;
        if (IS_LOW_SURROGATE(unit)) {
            if (!ui.surrogate) return true;
            code = 0x10000u + ((static_cast<uint32_t>(ui.surrogate) - 0xD800u) << 10) + (unit - 0xDC00u);
        }
        ui.surrogate = 0;
        if (code == '\r') code = '\n';
        if ((code < 32 && code != '\n') || code == 127) return true;  // keys arrive as keys; these are not text
        event.type = Input::Type::Text;
        event.character = static_cast<Rml::Character>(code);
        ui.Note(event);
        return true;
    }
    default: return false;  // system keys (Alt+Tab, Alt+F4) and everything else stay as they were
    }
}

void GameUi::Paint(const Frame& frame) {
    Impl& ui = *impl_;
    if (ui.broken) return;
    std::vector<Command> commands;
    {
        std::lock_guard<std::mutex> lock(ui.mutex);
        commands.swap(ui.commands);
        ui.waiting = false;
    }
    bool needed = ui.renderer != nullptr;
    for (Command& command : commands) {
        if (command.type == Command::Type::Files) {
            ui.files = std::move(command.files);
            ui.filesChanged = true;
            // new files may have put right what was wrong with the old ones
            ui.problems.clear();
            ui.problemCount = 0;
            ui.problemsChanged = true;
        } else if (command.type == Command::Type::ShowProblems) {
            ui.showProblems = command.modal;
            ui.problemsChanged = true;
        } else if (command.type == Command::Type::Problem) {
            ui.Note(command.data);
        }
        needed = needed || command.type == Command::Type::Show || command.type == Command::Type::Own;
    }
    needed = needed || (ui.showProblems && !ui.problems.empty());
    if (!needed) return;  // nothing has been shown yet: RmlUi is not started for nothing
    if (!ui.Start(frame)) return;
    if (ui.filesChanged) {
        ui.filesChanged = false;
        ui.runtime.ForgetCachedFiles();
        std::vector<std::string> paths;
        for (const auto& file : ui.files) paths.push_back(file.first);
        ui.runtime.LoadFonts(paths);
    }
    ui.renderer->SetViewport(static_cast<int>(frame.width), static_cast<int>(frame.height));
    ui.runtime.Resize(static_cast<int>(frame.width), static_cast<int>(frame.height), UiScale(frame.height));
    for (Command& command : commands) ui.Apply(command);
    ui.SyncProblems();
    ui.shown = ui.runtime.Windows().size();
    if (!ui.shown) ui.hidden = false;  // F10 is about the windows that were there
    if (ui.hidden) {
        ui.modal = false;
        return;
    }
    ui.runtime.Update();
    ui.Feed(frame);
    ui.Collect();
    ui.shown = ui.runtime.Windows().size();
    ui.modal = ui.runtime.InputContext() != nullptr;
    if (!ui.shown) return;
    ui.runtime.Update();
    // the windows into their texture, with a list of the renderer's own, run now; then that texture over the frame, with
    // the frame's list, which runs after it on the same queue
    ui.renderer->BeginFrame();
    ui.renderer->Clear();
    ui.runtime.Render();
    ui.renderer->EndFrame();
    std::string error;
    ID3D12Resource* windows = ui.renderer->Get_HostOutput();
    Pointer pointer;
    if (ui.modal && ui.pointerThere && !ui.systemPointerShown()) {
        pointer = {static_cast<float>(ui.pointerX), static_cast<float>(ui.pointerY), UiScale(frame.height), 1.0f};
    }
    if (!windows || !ui.layer.Draw(frame, windows, pointer, &error))
        return ui.GiveUp(error.empty() ? "the renderer drew nothing" : error);
    ui.painted++;
}

void GameUi::Forget() {
    // the layer's pipeline is made for a format and the slots of a swapchain; it is made again when they differ
}

void GameUi::Close() { impl_->Stop(); }

}  // namespace mdmp::game
