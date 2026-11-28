#include "ui_runtime.h"

#include <RmlUi/Core.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>

#include "../../shared/assets.h"
#include "../../shared/protocol.h"
#include "json.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace mdmp::ui {
namespace {

constexpr size_t kMaxWaitingActions = 64;
constexpr size_t kMaxWindows = 32;
const char* const kFamily = "Segoe UI";

// What a window looks like before its own style says anything. RmlUi has no built-in style: without this even a <div> would
// lie in one line with the next one. A window's own rules win over these when they are at least as specific.
const char* const kBaseStyle = R"RCSS(
body { font-family: "Segoe UI"; font-size: 16dp; color: #ffffff; }
div, p, h1, h2, h3, h4, form, ul, ol, li, table-wrapper { display: block; }
table { box-sizing: border-box; display: table; }
tr { box-sizing: border-box; display: table-row; }
td, th { box-sizing: border-box; display: table-cell; }
tbody { display: table-row-group; }
h1 { font-size: 1.6em; font-weight: bold; margin-bottom: 0.5em; }
h2 { font-size: 1.3em; font-weight: bold; margin-bottom: 0.5em; }
h3, h4 { font-weight: bold; margin-bottom: 0.4em; }
p { margin-bottom: 0.5em; }
b, strong { font-weight: bold; }
i, em { font-style: italic; }
br { display: block; }
input.text, input.password, textarea, select {
    display: block; box-sizing: border-box; padding: 4dp 6dp; background-color: #000000a0; border: 1dp #808080; color: #ffffff;
    cursor: text;
}
textarea { height: 5em; }
select { cursor: pointer; }
selectbox { background-color: #202020; border: 1dp #808080; }
selectbox option { display: block; padding: 3dp 6dp; }
selectbox option:hover { background-color: #505050; }
input.checkbox, input.radio { display: inline-block; width: 14dp; height: 14dp; border: 1dp #a0a0a0; cursor: pointer; }
input.radio { border-radius: 7dp; }
input.checkbox:checked, input.radio:checked { background-color: #e0e0e0; }
input.range { display: block; height: 16dp; }
input.range slidertrack { background-color: #00000080; }
input.range sliderbar { width: 10dp; height: 16dp; background-color: #c0c0c0; }
button { display: inline-block; padding: 4dp 12dp; background-color: #505050; text-align: center; cursor: pointer; }
[data-action] { cursor: pointer; }
scrollbarvertical { width: 8dp; }
scrollbarvertical slidertrack { background-color: #00000060; }
scrollbarvertical sliderbar { width: 8dp; min-height: 20dp; background-color: #909090; }
scrollbarhorizontal { height: 8dp; }
scrollbarhorizontal slidertrack { background-color: #00000060; }
scrollbarhorizontal sliderbar { height: 8dp; min-width: 20dp; background-color: #909090; }
)RCSS";

// The server's JSON as an RmlUi data variable. One definition serves every kind of value: RmlUi asks for a value, a size or
// a child, and the node answers by what it holds now, so data can change its kind from one update to the next.
class JsonVariable final : public Rml::VariableDefinition {
public:
    JsonVariable() : Rml::VariableDefinition(Rml::DataVariableType::Struct) {}

    bool Get(void* ptr, Rml::Variant& out) override {
        const Json& node = *static_cast<const Json*>(ptr);
        switch (node.type) {
        case Json::Type::Bool: out = node.boolean; break;
        case Json::Type::Integer: out = node.integer; break;
        case Json::Type::Number: out = node.number; break;
        case Json::Type::String: out = Rml::String(node.text); break;
        default: out = Rml::String(); break;
        }
        return true;
    }
    // a window that writes back (data-value) changes only this client's copy; the server learns values from actions
    bool Set(void* ptr, const Rml::Variant& value) override {
        Json& node = *static_cast<Json*>(ptr);
        if (node.type == Json::Type::Array || node.type == Json::Type::Object) return false;
        Json next;
        if (node.type == Json::Type::Bool) {
            next.type = Json::Type::Bool;
            next.boolean = value.Get<bool>();
        } else {
            next.type = Json::Type::String;
            next.text = value.Get<Rml::String>();
        }
        node = std::move(next);
        return true;
    }
    int Size(void* ptr) override {
        const Json& node = *static_cast<const Json*>(ptr);
        return node.type == Json::Type::Array ? static_cast<int>(node.items.size()) : 0;
    }
    Rml::DataVariable Child(void* ptr, const Rml::DataAddressEntry& address) override {
        Json& node = *static_cast<Json*>(ptr);
        if (node.type == Json::Type::Array && address.index >= 0 && address.index < static_cast<int>(node.items.size()))
            return Rml::DataVariable(this, &node.items[static_cast<size_t>(address.index)]);
        if (node.type == Json::Type::Object && !address.name.empty())
            if (Json* found = node.Find(address.name)) return Rml::DataVariable(this, found);
        // an empty Lua table arrives as {}: it is also an empty list
        if (address.name == "size" && (node.type == Json::Type::Array || node.type == Json::Type::Object))
            return Rml::MakeLiteralIntVariable(Size(ptr));
        return Rml::DataVariable();
    }
};

class System final : public Rml::SystemInterface {
public:
    Rml::SystemInterface* platform = nullptr;
    std::function<void(const std::string&)> log;

    double GetElapsedTime() override { return platform ? platform->GetElapsedTime() : Rml::SystemInterface::GetElapsedTime(); }
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (!log) return true;
        // the DirectX 12 renderer's note that a picture needs an upload buffer of its own (an atlas of a theme): it
        // draws it all the same, and nothing is wrong with the window
        if (message.starts_with("! [DirectX 12]: you are trying to upload huge texture")) return true;
        if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT) log("RmlUi error: " + message);
        else if (type == Rml::Log::LT_WARNING) log("RmlUi warning: " + message);
        return true;
    }
    void SetMouseCursor(const Rml::String& name) override {
        if (platform) platform->SetMouseCursor(name);
    }
    void SetClipboardText(const Rml::String& text) override {
        if (platform) platform->SetClipboardText(text);
        else Rml::SystemInterface::SetClipboardText(text);
    }
    void GetClipboardText(Rml::String& text) override {
        if (platform) platform->GetClipboardText(text);
        else Rml::SystemInterface::GetClipboardText(text);
    }
    void ActivateKeyboard(Rml::Vector2f caret, float lineHeight) override {
        if (platform) platform->ActivateKeyboard(caret, lineHeight);
    }
    void DeactivateKeyboard() override {
        if (platform) platform->DeactivateKeyboard();
    }
};

// RmlUi's only way to files. Everything it opens is one of the server's files, read whole.
class Files final : public Rml::FileInterface {
public:
    std::function<bool(const std::string&, std::string*)> read;

    Rml::FileHandle Open(const Rml::String& path) override {
        auto file = std::make_unique<Opened>();
        if (!read || !assets::IsPath(path) || !assets::IsAllowedType(path) || !read(path, &file->bytes)) return 0;
        if (path.ends_with(".rml") || path.ends_with(".rcss")) file->bytes = ValidUtf8(file->bytes);
        return reinterpret_cast<Rml::FileHandle>(file.release());
    }
    void Close(Rml::FileHandle handle) override { delete reinterpret_cast<Opened*>(handle); }
    size_t Read(void* buffer, size_t size, Rml::FileHandle handle) override {
        Opened& file = *reinterpret_cast<Opened*>(handle);
        const size_t n = std::min(size, file.bytes.size() - file.at);
        std::memcpy(buffer, file.bytes.data() + file.at, n);
        file.at += n;
        return n;
    }
    bool Seek(Rml::FileHandle handle, long offset, int origin) override {
        Opened& file = *reinterpret_cast<Opened*>(handle);
        long long target = offset;
        if (origin == SEEK_CUR) target += static_cast<long long>(file.at);
        else if (origin == SEEK_END) target += static_cast<long long>(file.bytes.size());
        if (target < 0 || target > static_cast<long long>(file.bytes.size())) return false;
        file.at = static_cast<size_t>(target);
        return true;
    }
    size_t Tell(Rml::FileHandle handle) override { return reinterpret_cast<Opened*>(handle)->at; }
    size_t Length(Rml::FileHandle handle) override { return reinterpret_cast<Opened*>(handle)->bytes.size(); }

private:
    struct Opened {
        std::string bytes;
        size_t at = 0;
    };
};

// At most `limit` bytes, never half of a UTF-8 character.
std::string Cut(const std::string& text, size_t limit) {
    if (text.size() <= limit) return text;
    size_t n = limit;
    while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) n--;
    return text.substr(0, n);
}

struct Field {
    Rml::Element* element;
    std::string name, type;
};

std::vector<Field> FieldsOf(Rml::ElementDocument* document) {
    Rml::ElementList found;
    document->QuerySelectorAll(found, "input, textarea, select");
    std::vector<Field> fields;
    for (Rml::Element* element : found) {
        std::string name = element->GetAttribute<Rml::String>("name", "");
        if (name.empty()) continue;
        std::string type = element->GetTagName() == "input" ? element->GetAttribute<Rml::String>("type", "text") : element->GetTagName();
        if (type == "button" || type == "submit") continue;
        fields.push_back({element, std::move(name), std::move(type)});
    }
    return fields;
}

bool IsChoice(const std::string& type) { return type == "checkbox" || type == "radio"; }

std::string ValueOf(Rml::Element* element) {
    auto* control = rmlui_dynamic_cast<Rml::ElementFormControl*>(element);
    return control ? control->GetValue() : std::string();
}

struct Window;

// A click on data-action, Enter in a one-line field under data-submit, or Escape anywhere under data-cancel.
struct Listener final : Rml::EventListener {
    std::deque<Action>* actions = nullptr;
    std::string doc;

    void ProcessEvent(Rml::Event& event) override {
        const char* attribute = "data-action";
        if (event.GetId() == Rml::EventId::Change) {
            // RmlUi tells of Enter in a one-line field as a change that is a line break (a text area takes the line break)
            if (!event.GetParameter<bool>("linebreak", false)) return;
            attribute = "data-submit";
        } else if (event.GetId() == Rml::EventId::Keydown) {
            if (event.GetParameter<int>("key_identifier", 0) != Rml::Input::KI_ESCAPE) return;
            attribute = "data-cancel";
        }
        for (Rml::Element* element = event.GetTargetElement(); element; element = element->GetParentNode()) {
            if (element->HasAttribute("disabled")) return;
            if (!element->HasAttribute(attribute)) continue;
            Action action;
            action.doc = doc;
            action.action = element->GetAttribute<Rml::String>(attribute, "");
            if (action.action.empty() || action.action.size() > kMaxAction || actions->size() >= kMaxWaitingActions) return;
            for (const Field& field : FieldsOf(element->GetOwnerDocument())) {
                if (field.element->HasAttribute("disabled")) continue;
                if (IsChoice(field.type) && !field.element->HasAttribute("checked")) continue;
                if (field.name.size() > kMaxUiKey || action.values.size() >= kMaxUiValues) continue;
                action.values.emplace_back(field.name, Cut(ValueOf(field.element), kMaxUiValue));
            }
            actions->push_back(std::move(action));
            return;
        }
    }
};

struct Window {
    std::string doc, path, context;
    bool modal = true;
    bool onTop = false;  // over all the others, and never takes input
    bool underneath = false;  // under all the others, and never takes input
    Json data;  // an object; its values are what the data model's variables point at, so they stay where they are
    std::vector<std::unique_ptr<std::pair<std::string, Json>>> slots;
    Rml::Context* rml = nullptr;
    Rml::ElementDocument* document = nullptr;
    Rml::DataModelHandle model;
    Listener listener;

    Json* Slot(const std::string& key) {
        for (auto& slot : slots)
            if (slot->first == key) return &slot->second;
        return nullptr;
    }
};

bool ParseData(const std::string& text, Json* out, std::string* error) {
    if (text.size() > kMaxUiData) {
        if (error) *error = "the data is too large";
        return false;
    }
    std::string why;
    if (!ParseJson(text, out, &why)) {
        if (error) *error = "the data is not JSON: " + why;
        return false;
    }
    // Lua writes a table that is empty as {} and a list as [..]: a window's data has names, so it is an object
    if (out->type != Json::Type::Object && !(out->type == Json::Type::Array && out->items.empty())) {
        if (error) *error = "the data of a window is a table with names";
        return false;
    }
    return true;
}

}  // namespace

struct Runtime::Impl {
    bool started = false;
    Rml::RenderInterface* render = nullptr;
    Settings settings;
    System system;
    Files files;
    JsonVariable variable;
    std::vector<std::unique_ptr<Window>> windows;  // in the order they were shown
    std::deque<Action> actions;
    std::vector<std::unique_ptr<std::string>> fontMemory;
    std::map<std::string, std::string> fonts;  // path -> hash of what was loaded
    int width = 1280, height = 720;
    float scale = 1.0f;
    uint32_t counter = 0;

    void Log(const std::string& line) {
        if (settings.log) settings.log(line);
    }

    Window* Find(const std::string& doc) {
        for (auto& window : windows)
            if (window->doc == doc) return window.get();
        return nullptr;
    }

    // Those underneath first, then the windows that are not modal, the modal ones, and those on top; each group in the
    // order they were shown.
    std::vector<Window*> Drawn() const {
        std::vector<Window*> out;
        for (auto& window : windows)
            if (window->underneath) out.push_back(window.get());
        for (bool modal : {false, true})
            for (auto& window : windows)
                if (window->modal == modal && !window->onTop && !window->underneath) out.push_back(window.get());
        for (auto& window : windows)
            if (window->onTop) out.push_back(window.get());
        return out;
    }

    void Unload(Window& window) {
        if (!window.rml) return;
        window.model = Rml::DataModelHandle();
        window.document = nullptr;
        window.rml = nullptr;
        Rml::RemoveContext(window.context);
    }

    bool Load(Window& window, std::string* error) {
        window.context = "mdmp-" + std::to_string(++counter);
        window.rml = Rml::CreateContext(window.context, Rml::Vector2i(width, height), render);
        if (!window.rml) {
            if (error) *error = "RmlUi cannot make a context";
            return false;
        }
        window.rml->SetDensityIndependentPixelRatio(scale);
        // RmlUi lays a document out while loading it, before the base style can be added. Its text takes the font from the
        // context's root, so the root needs one, worked out already.
        window.rml->GetRootElement()->SetProperty("font-family", kFamily);
        window.rml->Update();
        Rml::DataModelConstructor model = window.rml->CreateDataModel("server");
        if (!model) {
            Unload(window);
            if (error) *error = "RmlUi cannot make the data model";
            return false;
        }
        for (auto& slot : window.slots)
            model.BindCustomDataVariable(slot->first, Rml::DataVariable(&variable, &slot->second));
        window.model = model.GetModelHandle();
        window.document = window.rml->LoadDocument(window.path);
        if (!window.document) {
            Unload(window);
            if (error) *error = "the document cannot be loaded: " + window.path;
            return false;
        }
        if (auto base = Rml::Factory::InstanceStyleSheetString(kBaseStyle)) {
            const Rml::StyleSheetContainer* own = window.document->GetStyleSheetContainer();
            window.document->SetStyleSheetContainer(own ? base->CombineStyleSheetContainer(*own) : std::move(base));
        }
        window.listener.actions = &actions;
        window.listener.doc = window.doc;
        window.document->AddEventListener(Rml::EventId::Click, &window.listener);
        window.document->AddEventListener(Rml::EventId::Change, &window.listener);
        // on the way down: a text field keeps the keys it gets from going further up
        window.document->AddEventListener(Rml::EventId::Keydown, &window.listener, true);
        window.document->Show();
        window.rml->Update();
        return true;
    }

    // New names cannot be added to a window that is loaded: it is loaded again, with what was typed into it.
    bool Reload(Window& window, std::string* error) {
        struct Typed {
            std::string name, type, value;
            bool checked;
        };
        std::vector<Typed> typed;
        if (window.document)
            for (const Field& field : FieldsOf(window.document))
                typed.push_back({field.name, field.type, ValueOf(field.element), field.element->HasAttribute("checked")});
        Unload(window);
        if (!Load(window, error)) return false;
        for (const Field& field : FieldsOf(window.document)) {
            for (const Typed& old : typed) {
                if (old.name != field.name || old.type != field.type) continue;
                if (IsChoice(field.type)) {
                    if (old.value != ValueOf(field.element)) continue;
                    if (old.checked) field.element->SetAttribute("checked", "");
                    else field.element->RemoveAttribute("checked");
                } else if (auto* control = rmlui_dynamic_cast<Rml::ElementFormControl*>(field.element)) {
                    control->SetValue(old.value);
                }
                break;
            }
        }
        window.rml->Update();
        return true;
    }
};

Runtime::Runtime() : impl_(std::make_unique<Impl>()) {}
Runtime::~Runtime() { Stop(); }

bool Runtime::Start(Rml::RenderInterface* render, Settings settings, std::string* error) {
    if (impl_->started || !render) {
        if (error) *error = "the interface is already running, or has nothing to draw with";
        return false;
    }
    impl_->render = render;
    impl_->settings = std::move(settings);
    impl_->system.platform = impl_->settings.platform;
    impl_->system.log = impl_->settings.log;
    impl_->files.read = impl_->settings.read;
    Rml::SetSystemInterface(&impl_->system);
    Rml::SetFileInterface(&impl_->files);
    Rml::SetRenderInterface(render);
    if (!Rml::Initialise()) {
        if (error) *error = "RmlUi cannot start";
        return false;
    }
    impl_->started = true;
    return true;
}

void Runtime::Stop() {
    if (!impl_->started) return;
    HideAll();
    impl_->actions.clear();
    Rml::Shutdown();
    impl_->started = false;
    impl_->fonts.clear();
    impl_->fontMemory.clear();  // only now: RmlUi reads fonts from this memory as long as it runs
}

bool Runtime::LoadSystemFonts() {
    if (!impl_->started) return false;
#ifdef _WIN32
    wchar_t windows[MAX_PATH] = {};
    const UINT n = GetWindowsDirectoryW(windows, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    const std::filesystem::path folder = std::filesystem::path(windows) / "Fonts";
    struct Face {
        const char* file;
        Rml::Style::FontStyle style;
        Rml::Style::FontWeight weight;
    };
    const Face faces[] = {{"segoeui.ttf", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal},
                          {"segoeuib.ttf", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Bold},
                          {"segoeuii.ttf", Rml::Style::FontStyle::Italic, Rml::Style::FontWeight::Normal},
                          {"segoeuiz.ttf", Rml::Style::FontStyle::Italic, Rml::Style::FontWeight::Bold}};
    bool regular = false;
    for (const Face& face : faces) {
        std::ifstream in(folder / face.file, std::ios::binary);
        if (!in) continue;
        auto bytes = std::make_unique<std::string>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        const bool first = &face == &faces[0];  // also the fallback for characters another font lacks
        const Rml::Span<const Rml::byte> span(reinterpret_cast<const Rml::byte*>(bytes->data()), bytes->size());
        if (!Rml::LoadFontFace(span, kFamily, face.style, face.weight, first)) continue;
        impl_->fontMemory.push_back(std::move(bytes));
        regular = regular || first;
    }
    return regular;
#else
    return false;
#endif
}

void Runtime::LoadFonts(const std::vector<std::string>& paths) {
    if (!impl_->started || !impl_->files.read) return;
    for (const std::string& path : paths) {
        if (!path.ends_with(".ttf") && !path.ends_with(".otf")) continue;
        std::string bytes;
        if (!impl_->files.read(path, &bytes)) continue;
        const std::string hash = assets::HashOf(bytes);
        if (impl_->fonts[path] == hash) continue;
        impl_->fonts[path] = hash;
        if (!Rml::LoadFontFace(path)) impl_->Log("the font cannot be loaded: " + path);
    }
}

void Runtime::ForgetCachedFiles() {
    if (!impl_->started) return;
    Rml::Factory::ClearStyleSheetCache();
    Rml::Factory::ClearTemplateCache();
    Rml::ReleaseTextures(impl_->render);
}

bool Runtime::Show(const std::string& doc, const std::string& path, bool modal, const std::string& data, std::string* error,
                   bool onTop, bool underneath) {
    if (!impl_->started) {
        if (error) *error = "the interface is not running";
        return false;
    }
    if (doc.empty() || doc.size() > kMaxDocId || !assets::IsPath(path) || !path.ends_with(".rml")) {
        if (error) *error = "not a window: " + path;
        return false;
    }
    auto window = std::make_unique<Window>();
    window->doc = doc;
    window->path = path;
    window->modal = modal && !onTop && !underneath;
    window->onTop = onTop;
    window->underneath = underneath && !onTop;
    Json parsed;
    if (!ParseData(data, &parsed, error)) return false;
    for (size_t i = 0; i < parsed.keys.size(); i++)
        window->slots.push_back(std::make_unique<std::pair<std::string, Json>>(parsed.keys[i], std::move(parsed.items[i])));
    Hide(doc);
    if (impl_->windows.size() >= kMaxWindows) {
        if (error) *error = "too many windows";
        return false;
    }
    if (!impl_->Load(*window, error)) return false;
    impl_->windows.push_back(std::move(window));
    return true;
}

bool Runtime::Hide(const std::string& doc) {
    for (auto it = impl_->windows.begin(); it != impl_->windows.end(); ++it) {
        if ((*it)->doc != doc) continue;
        impl_->Unload(**it);
        impl_->windows.erase(it);
        // what was clicked in it and not yet taken is gone with it
        std::erase_if(impl_->actions, [&](const Action& a) { return a.doc == doc; });
        return true;
    }
    return false;
}

void Runtime::HideAll() {
    while (!impl_->windows.empty()) Hide(impl_->windows.back()->doc);
}

bool Runtime::SetData(const std::string& doc, const std::string& data, std::string* error) {
    Window* window = impl_->Find(doc);
    if (!window) {
        if (error) *error = "no such window: " + doc;
        return false;
    }
    Json parsed;
    if (!ParseData(data, &parsed, error)) return false;
    bool added = false;
    for (size_t i = 0; i < parsed.keys.size(); i++) {
        if (Json* slot = window->Slot(parsed.keys[i])) {
            *slot = std::move(parsed.items[i]);
        } else {
            window->slots.push_back(std::make_unique<std::pair<std::string, Json>>(parsed.keys[i], std::move(parsed.items[i])));
            added = true;
        }
    }
    if (window->slots.size() > kMaxJsonValues) {
        if (error) *error = "too many names in a window's data";
        Hide(doc);
        return false;
    }
    if (added) {
        if (impl_->Reload(*window, error)) return true;
        Hide(doc);
        return false;
    }
    window->model.DirtyAllVariables();
    window->rml->Update();
    return true;
}

void Runtime::Resize(int width, int height, float scale) {
    if (width <= 0 || height <= 0 || scale <= 0) return;  // minimised
    impl_->width = width;
    impl_->height = height;
    impl_->scale = scale;
    for (auto& window : impl_->windows) {
        window->rml->SetDimensions(Rml::Vector2i(width, height));
        window->rml->SetDensityIndependentPixelRatio(scale);
        window->rml->Update();
    }
}

void Runtime::Update() {
    for (Window* window : impl_->Drawn()) window->rml->Update();
}

void Runtime::Render() {
    for (Window* window : impl_->Drawn()) window->rml->Render();
}

Rml::Context* Runtime::InputContext() const {
    const std::vector<Window*> drawn = impl_->Drawn();
    for (auto it = drawn.rbegin(); it != drawn.rend(); ++it)
        if (!(*it)->onTop) return (*it)->modal ? (*it)->rml : nullptr;
    return nullptr;
}

bool Runtime::TakeAction(Action* action) {
    if (impl_->actions.empty()) return false;
    *action = std::move(impl_->actions.front());
    impl_->actions.pop_front();
    return true;
}

std::vector<std::string> Runtime::Windows() const {
    std::vector<std::string> out;
    for (Window* window : impl_->Drawn()) out.push_back(window->doc);
    return out;
}

Rml::ElementDocument* Runtime::Document(const std::string& doc) const {
    const Window* window = impl_->Find(doc);
    return window ? window->document : nullptr;
}

}  // namespace mdmp::ui
