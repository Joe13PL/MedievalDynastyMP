#include "game_ui.h"

#include "../ui/ui_dx12.h"  // first: it includes <windows.h> the way the renderer needs it

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <fstream>
#include <mutex>

namespace mdmp::game {

using Microsoft::WRL::ComPtr;

float UiScale(unsigned height) { return std::clamp(static_cast<float>(height) / 1080.0f, 0.6f, 3.0f); }

namespace {

// Lays a texture of premultiplied colour over the frame, pixel for pixel.
const char* const kShader = R"HLSL(
Texture2D windows : register(t0);
float4 Vertex(uint id : SV_VertexID) : SV_Position {
    float2 corner = float2((id << 1) & 2, id & 2);  // one triangle that covers the whole frame
    return float4(corner * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 Pixel(float4 position : SV_Position) : SV_Target {
    return windows.Load(int3(position.xy, 0));
}
)HLSL";

class Layer {
public:
    // Records into the frame's list: `windows` (in the COMMON state, the frame's size) over the frame's target.
    bool Draw(const Frame& frame, ID3D12Resource* windows, std::string* error) {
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
        D3D12_ROOT_PARAMETER parameter{};
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.DescriptorTable.NumDescriptorRanges = 1;
        parameter.DescriptorTable.pDescriptorRanges = &range;
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC root{};
        root.NumParameters = 1;
        root.pParameters = &parameter;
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
    enum class Type { Files, Show, Hide, HideAll, Data } type;
    std::string doc, path, data;
    bool modal = true;
    std::map<std::string, std::filesystem::path> files;
};

}  // namespace

struct GameUi::Impl {
    std::function<void(const std::string&)> log;

    std::mutex mutex;  // commands and actions
    std::vector<Command> commands;
    std::vector<ui::Action> actions;
    std::atomic<bool> waiting{false};
    std::atomic<unsigned long long> painted{0};

    // below: the thread that shows the frames only
    std::map<std::string, std::filesystem::path> files;
    bool filesChanged = false;
    std::unique_ptr<ui::RendererDx12> renderer;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ui::Runtime runtime;
    Layer layer;
    size_t shown = 0;
    bool broken = false;

    void Log(const std::string& line) {
        if (log) log(line);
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
        setup.log = log;
        setup.read = [this](const std::string& path, std::string* bytes) {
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
        case Command::Type::Files: break;  // taken before the renderer starts
        case Command::Type::Show:
            if (runtime.Show(command.doc, command.path, command.modal, command.data, &error)) Log("windows: showing " + command.doc);
            else Log("windows: cannot show " + command.doc + ": " + error);
            break;
        case Command::Type::Hide: runtime.Hide(command.doc); break;
        case Command::Type::HideAll: runtime.HideAll(); break;
        case Command::Type::Data:
            if (!runtime.SetData(command.doc, command.data, &error)) Log("windows: data for " + command.doc + " refused: " + error);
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
void GameUi::SetData(std::string doc, std::string data) {
    Command command{Command::Type::Data};
    command.doc = std::move(doc);
    command.data = std::move(data);
    impl_->Put(std::move(command));
}

std::vector<ui::Action> GameUi::TakeActions() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::vector<ui::Action> out;
    out.swap(impl_->actions);
    return out;
}

unsigned long long GameUi::Painted() const { return impl_->painted; }

bool GameUi::Wanted() { return !impl_->broken && (impl_->waiting || impl_->shown > 0); }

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
        }
        needed = needed || command.type == Command::Type::Show;
    }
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
    ui.shown = ui.runtime.Windows().size();
    if (!ui.shown) return;
    ui.runtime.Update();
    ui.Collect();
    // the windows into their texture, with a list of the renderer's own, run now; then that texture over the frame, with
    // the frame's list, which runs after it on the same queue
    ui.renderer->BeginFrame();
    ui.renderer->Clear();
    ui.runtime.Render();
    ui.renderer->EndFrame();
    std::string error;
    ID3D12Resource* windows = ui.renderer->Get_HostOutput();
    if (!windows || !ui.layer.Draw(frame, windows, &error)) return ui.GiveUp(error.empty() ? "the renderer drew nothing" : error);
    ui.painted++;
}

void GameUi::Forget() {
    // the layer's pipeline is made for a format and the slots of a swapchain; it is made again when they differ
}

void GameUi::Close() { impl_->Stop(); }

}  // namespace mdmp::game
