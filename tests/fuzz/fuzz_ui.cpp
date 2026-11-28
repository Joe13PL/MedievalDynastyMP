// A server's window (client/ui, RmlUi): its document, its style, the data it is given and what a player then does with
// it. Drawing goes nowhere. A case is: the document, the style sheet, two lots of data, each behind a length of two bytes,
// and after them what the player does.
#include <RmlUi/Core.h>

#include <map>

#include "../../client/ui/json.h"
#include "../../client/ui/ui_runtime.h"
#include "fuzz_common.h"

namespace {

class NoPicture final : public Rml::RenderInterface {
public:
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>, Rml::Span<const int>) override { return 1; }
    void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle) override {}
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String&) override {
        size = {64, 32};
        return 1;
    }
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>, Rml::Vector2i) override { return 1; }
    void ReleaseTexture(Rml::TextureHandle) override {}
    void EnableScissorRegion(bool) override {}
    void SetScissorRegion(Rml::Rectanglei) override {}
};

NoPicture g_picture;
std::map<std::string, std::string> g_files;
mdmp::ui::Runtime* g_ui = nullptr;

const char* const kDoc = "a:ui/a.rml";

void Frame() {
    g_ui->Update();
    g_ui->Render();
}

void Actions() {
    mdmp::ui::Action action;
    for (int i = 0; i < 16 && g_ui->TakeAction(&action); i++) {
    }
}

}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    g_ui = new mdmp::ui::Runtime;
    mdmp::ui::Settings settings;
    settings.read = [](const std::string& path, std::string* bytes) {
        const auto found = g_files.find(path);
        if (found == g_files.end()) return false;
        *bytes = found->second;
        return true;
    };
    settings.log = [](const std::string&) {};
    std::string error;
    FUZZ_EXPECT(g_ui->Start(&g_picture, std::move(settings), &error), "RmlUi did not start: " + error);
    FUZZ_EXPECT(g_ui->LoadSystemFonts(), "no system fonts");
    g_ui->Resize(1280, 720, 1.0f);
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    fuzz::Input in(data, size);
    g_files.clear();
    g_files["a/ui/a.rml"] = in.Chunk(20000);
    g_files["a/ui/a.rcss"] = in.Chunk(10000);
    const std::string first = in.Chunk(10000), second = in.Chunk(10000);

    std::string error;
    if (!g_ui->Show(kDoc, "a/ui/a.rml", true, first, &error)) {
        g_ui->HideAll();
        g_ui->ForgetCachedFiles();
        return 0;
    }
    Frame();
    g_ui->SetData(kDoc, second, &error);
    Frame();
    for (int step = 0; step < 24 && !in.Empty(); step++) {
        const uint8_t what = in.U8();
        Rml::Context* context = g_ui->InputContext();
        if (!context) break;
        switch (what % 8) {
        case 0:
        case 1: {  // a click somewhere
            context->ProcessMouseMove(in.U16() % 1280, in.U16() % 720, 0);
            context->ProcessMouseButtonDown(0, 0);
            Frame();
            context = g_ui->InputContext();
            if (context) context->ProcessMouseButtonUp(0, 0);
            break;
        }
        case 2: {  // a key
            static const Rml::Input::KeyIdentifier kKeys[] = {Rml::Input::KI_RETURN, Rml::Input::KI_ESCAPE, Rml::Input::KI_TAB,
                                                              Rml::Input::KI_BACK,   Rml::Input::KI_DELETE, Rml::Input::KI_LEFT,
                                                              Rml::Input::KI_RIGHT,  Rml::Input::KI_UP,     Rml::Input::KI_DOWN,
                                                              Rml::Input::KI_SPACE,  Rml::Input::KI_HOME,   Rml::Input::KI_END,
                                                              Rml::Input::KI_A,      Rml::Input::KI_V};
            const Rml::Input::KeyIdentifier key = in.Pick(kKeys);
            const int modifiers = in.U8() & 7;
            context->ProcessKeyDown(key, modifiers);
            context->ProcessKeyUp(key, modifiers);
            break;
        }
        case 3: context->ProcessTextInput(in.Chunk(64)); break;
        case 4: context->ProcessMouseWheel(Rml::Vector2f(0, static_cast<float>(static_cast<int8_t>(in.U8()))), 0); break;
        case 5: g_ui->SetData(kDoc, in.Chunk(4000), &error); break;
        case 6: g_ui->Resize(1 + in.U16() % 4096, 1 + in.U16() % 2160, 0.25f + (in.U8() % 32) * 0.25f); break;
        default: context->ProcessMouseMove(in.U16() % 1280, in.U16() % 720, 0); break;
        }
        Frame();
        Actions();
    }
    g_ui->HideAll();
    Frame();
    g_ui->ForgetCachedFiles();
    g_ui->Resize(1280, 720, 1.0f);
    return 0;
}
