// The server's windows without a screen: the JSON they are given, RmlUi laying them out with the example resources,
// clicks and typing, and what a window must never do. Drawing is replaced by a renderer that does nothing; the DirectX 12
// one is checked with tools/ui_preview, which takes pictures of its window.
#include <RmlUi/Core.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "../client/game/marks.h"
#include "../client/game/own_windows.h"
#include "../client/ui/json.h"
#include "../client/ui/ui_runtime.h"
#ifdef MDMP_TEST_DX12
#include "../client/ui/ui_dx12.h"
#endif

namespace fs = std::filesystem;
using mdmp::ui::Action;
using mdmp::ui::Json;
using mdmp::ui::Runtime;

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

// bytes that are not UTF-8 never reach RmlUi (client/ui/json.h)
void TestValidUtf8() {
    using mdmp::ui::ValidUtf8;
    const std::string bad = "\xEF\xBF\xBD";
    const std::string good = "abc Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87 \xE2\x82\xAC \xF0\x9F\x99\x82";
    CHECK(ValidUtf8(good) == good);
    CHECK(ValidUtf8("\x80\x80") == bad + bad);                    // only continuation bytes
    CHECK(ValidUtf8("a\xC5") == "a" + bad);                        // cut short
    CHECK(ValidUtf8("\xC0\xAF") == bad + bad);                    // written longer than needed
    CHECK(ValidUtf8("\xED\xA0\x80") == bad + bad + bad);         // half of a surrogate pair
    CHECK(ValidUtf8("\xF4\x90\x80\x80") == bad + bad + bad + bad);  // past U+10FFFF
    CHECK(ValidUtf8("\xFF") == bad);
    mdmp::ui::Json value;
    std::string error;
    CHECK(mdmp::ui::ParseJson("{\"k\x80\":\"v\x80\x80\"}", &value, &error) && value.keys[0] == "k" + bad &&
          value.items[0].text == "v" + bad + bad);
}

class NoPicture final : public Rml::RenderInterface {
public:
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>, Rml::Span<const int>) override { return 1; }
    void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle) override { drawn++; }
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String& source) override {
        pictures.push_back(source);
        size = {1, 1};
        return 1;
    }
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>, Rml::Vector2i) override { return 1; }
    void ReleaseTexture(Rml::TextureHandle) override {}
    void EnableScissorRegion(bool) override {}
    void SetScissorRegion(Rml::Rectanglei) override {}
    int drawn = 0;
    std::vector<std::string> pictures;
};

// An interface with the files in memory, plus whatever was asked for and logged.
struct Harness {
    NoPicture render;
    std::map<std::string, std::string> files;
    std::vector<std::string> asked, log;
    Runtime ui;

    Harness() {
        mdmp::ui::Settings settings;
        settings.read = [this](const std::string& path, std::string* bytes) {
            asked.push_back(path);
            const auto found = files.find(path);
            if (found == files.end()) return false;
            *bytes = found->second;
            return true;
        };
        settings.log = [this](const std::string& line) { log.push_back(line); };
        std::string error;
        CHECK(ui.Start(&render, std::move(settings), &error));
        CHECK(ui.LoadSystemFonts());
        ui.Resize(1280, 720, 1.0f);
    }

    void AddResource(const std::string& name) {
        // Roleplay's windows use the theme beside them, as a player of the whole gamemode has it
        if (name.rfind("rp_", 0) == 0 && name != "rp_theme" && !files.count("rp_theme/theme.rcss")) AddResource("rp_theme");
        const fs::path folder = fs::path(MDMP_SOURCE_DIR) / "server" / "resources" / name;
        for (const auto& entry : fs::recursive_directory_iterator(folder)) {
            if (!entry.is_regular_file()) continue;
            std::ifstream in(entry.path(), std::ios::binary);
            files[name + "/" + entry.path().lexically_relative(folder).generic_string()] =
                std::string(std::istreambuf_iterator<char>(in), {});
        }
        std::vector<std::string> paths;
        for (const auto& file : files) paths.push_back(file.first);
        ui.LoadFonts(paths);
    }

    bool Show(const std::string& doc, const std::string& path, const std::string& data = "{}", bool modal = true) {
        std::string error;
        const bool ok = ui.Show(doc, path, modal, data, &error);
        if (!ok) log.push_back("show: " + error);
        return ok;
    }

    Rml::Element* Find(const std::string& doc, const std::string& selector) {
        Rml::ElementDocument* document = ui.Document(doc);
        return document ? document->QuerySelector(selector) : nullptr;
    }
    std::string Text(const std::string& doc, const std::string& selector) {
        Rml::Element* element = Find(doc, selector);
        return element ? element->GetInnerRML() : "<no element>";
    }
    int Count(const std::string& doc, const std::string& selector) {
        Rml::ElementList found;
        if (Rml::ElementDocument* document = ui.Document(doc)) document->QuerySelectorAll(found, selector);
        return static_cast<int>(found.size());
    }

    // A real click: the pointer goes to the middle of the element, and RmlUi finds what lies there.
    bool Click(const std::string& selector) {
        Rml::Context* context = ui.InputContext();
        if (!context) return false;
        for (int i = 0; i < context->GetNumDocuments(); i++) {
            Rml::Element* element = context->GetDocument(i)->QuerySelector(selector);
            if (!element) continue;
            ui.Update();
            const Rml::Vector2f at = element->GetAbsoluteOffset(Rml::BoxArea::Border) + element->GetBox().GetSize(Rml::BoxArea::Border) * 0.5f;
            context->ProcessMouseMove(static_cast<int>(at.x), static_cast<int>(at.y), 0);
            context->ProcessMouseButtonDown(0, 0);
            context->ProcessMouseButtonUp(0, 0);
            ui.Update();
            return true;
        }
        return false;
    }
    void Type(const std::string& text) {
        if (Rml::Context* context = ui.InputContext()) context->ProcessTextInput(text);
        ui.Update();
    }
    std::vector<Action> Actions() {
        std::vector<Action> all;
        Action one;
        while (ui.TakeAction(&one)) all.push_back(one);
        return all;
    }
    std::string Logged() const {
        std::string all;
        for (const auto& line : log) all += line + "\n";
        return all;
    }
};

std::string Value(const Action& action, const std::string& name) {
    for (const auto& [key, value] : action.values)
        if (key == name) return value;
    return "<missing>";
}

bool Has(const Action& action, const std::string& name) { return Value(action, name) != "<missing>"; }

std::string Window(const std::string& body, const std::string& head = "") {
    return "<rml><head>" + head + "</head><body data-model=\"server\">" + body + "</body></rml>";
}

// ---------------------------------------------------------------- JSON

void TestJson() {
    Json value;
    std::string error;
    // (raw strings stay outside CHECK: the compiler's preprocessor cannot quote them)
    const char* good = R"( {"a":1,"b":-2.5e1,"c":"x\n\u0105\ud83d\ude00","d":[true,false,null,{}],"e":""} )";
    CHECK(mdmp::ui::ParseJson(good, &value, &error));
    CHECK(value.type == Json::Type::Object && value.items.size() == 5);
    if (value.items.size() == 5) {
        CHECK(value.Find("a")->type == Json::Type::Integer && value.Find("a")->integer == 1);
        CHECK(value.Find("b")->type == Json::Type::Number && value.Find("b")->number == -25.0);
        CHECK(value.Find("c")->text == "x\n\xC4\x85\xF0\x9F\x98\x80");
        CHECK(value.Find("d")->items.size() == 4 && value.Find("d")->items[3].type == Json::Type::Object);
        CHECK(value.Find("z") == nullptr);
    }
    CHECK(mdmp::ui::ParseJson("9223372036854775807", &value, &error) && value.integer == 9223372036854775807);
    CHECK(mdmp::ui::ParseJson("92233720368547758080", &value, &error) && value.type == Json::Type::Number);
    for (const char* bad : {"", "{", "[1,]", "{\"a\":1,}", "{\"a\" 1}", "{a:1}", "01", "1.", ".5", "+1", "NaN", "Infinity", "1e999",
                            "\"\\x\"", "\"\\ud800\"", "\"\\udc00\"", "\"a", "\"\x01\"", "[1] 2", "tru", "{\"a\":1,\"a\":2}"}) {
        const bool refused = !mdmp::ui::ParseJson(bad, &value, &error);
        CHECK(refused);
        if (!refused) std::printf("  accepted: %s\n", bad);
    }
    const std::string deep = std::string(200, '[') + std::string(200, ']');
    CHECK(!mdmp::ui::ParseJson(deep, &value, &error) && error.find("deep") != std::string::npos);
    std::string many = "[";
    for (int i = 0; i < 100001; i++) many += "1,";
    many += "1]";
    CHECK(!mdmp::ui::ParseJson(many, &value, &error) && error.find("too many") != std::string::npos);
}

// ---------------------------------------------------------------- the example window

void TestWelcome() {
    Harness h;
    h.AddResource("welcome");
    CHECK(h.Show("welcome:ui/welcome.rml", "welcome/ui/welcome.rml", R"({"name":"Zbyszek Łęcki","online":3,"clicks":0})"));
    const std::string doc = "welcome:ui/welcome.rml";
    CHECK(h.Text(doc, "h1") == "Witaj, Zbyszek Łęcki!");
    CHECK(h.Text(doc, "p") == "Graczy online: 3");

    // laid out in the middle, also after the size changes: 420dp of text, 20dp inside and 2dp of border on each side
    auto left = [&] { return h.Find(doc, ".window")->GetAbsoluteOffset(Rml::BoxArea::Border).x; };
    auto width = [&] { return h.Find(doc, ".window")->GetBox().GetSize(Rml::BoxArea::Border).x; };
    CHECK(width() == 464 && left() == (1280 - 464) / 2);
    h.ui.Resize(800, 600, 1.0f);
    CHECK(width() == 464 && left() == (800 - 464) / 2);
    h.ui.Resize(1920, 1080, 1.5f);
    CHECK(width() == 696 && left() == (1920 - 696) / 2);
    h.ui.Resize(0, 0, 1.0f);  // minimised: nothing changes
    CHECK(width() == 696);
    h.ui.Resize(1280, 720, 1.0f);
    h.ui.Update();
    h.ui.Render();
    CHECK(h.render.drawn > 0);

    // typing with Polish letters, then a click: the action carries what was typed
    CHECK(h.ui.InputContext() != nullptr);
    CHECK(h.Click("input.text"));
    h.Type("Zażółć gęślą jaźń");
    CHECK(h.Actions().empty());
    CHECK(h.Click("button[data-action=hello]"));
    auto actions = h.Actions();
    CHECK(actions.size() == 1);
    if (actions.size() == 1) {
        CHECK(actions[0].doc == doc && actions[0].action == "hello" && actions[0].values.size() == 1);
        CHECK(Value(actions[0], "message") == "Zażółć gęślą jaźń");
    }

    // the server's answer: only the given names change, and what is typed stays
    std::string error;
    CHECK(h.ui.SetData(doc, R"({"clicks":1})", &error));
    CHECK(h.Text(doc, "p:nth-of-type(2)") == "Pozdrowienia: 1");
    CHECK(h.Text(doc, "h1") == "Witaj, Zbyszek Łęcki!");
    CHECK(h.Click("button[data-action=close]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close" && Value(actions[0], "message") == "Zażółć gęślą jaźń");

    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());
}

void TestLogin() {
    Harness h;
    h.AddResource("login");
    CHECK(h.Show("login:ui/login.rml", "login/ui/login.rml", R"({"message":""})"));
    CHECK(h.Click("input.text"));
    h.Type("Jagna");
    CHECK(h.Click("input.password"));
    h.Type("tajne hasło 1");
    CHECK(h.Click("button[data-action=register]"));
    const auto actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "register");
    if (actions.size() == 1) CHECK(Value(actions[0], "name") == "Jagna" && Value(actions[0], "password") == "tajne hasło 1");
    std::string error;
    CHECK(h.ui.SetData("login:ui/login.rml", R"({"message":"Ta nazwa jest zajęta."})", &error));
    CHECK(h.Text("login:ui/login.rml", "p.message") == "Ta nazwa jest zajęta.");
    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());
}

// ---------------------------------------------------------------- Enter sends a form

void TestSubmit() {
    Harness h;
    h.files["res/ui/f.rml"] = Window(R"(<div data-submit="send">
<input type="text" name="who" />
<input type="password" name="password" />
<textarea name="note"></textarea>
<input type="checkbox" name="sure" checked />
</div>
<input type="text" class="own" name="word" data-submit="say" />
<input type="text" class="loose" name="loose" />
<div disabled data-submit="never"><input type="text" class="off" name="off" /></div>
<button data-action="press">ok</button>)");
    CHECK(h.Show("res:f", "res/ui/f.rml"));
    auto enter = [&](int key = Rml::Input::KI_RETURN) {
        if (Rml::Context* context = h.ui.InputContext()) {
            context->ProcessKeyDown(static_cast<Rml::Input::KeyIdentifier>(key), 0);
            context->ProcessKeyUp(static_cast<Rml::Input::KeyIdentifier>(key), 0);
        }
        h.ui.Update();
    };
    // in a one-line field under data-submit: that action, with the window's fields
    CHECK(h.Click("input.text"));
    h.Type("Jagna");
    CHECK(h.Actions().empty());  // typing sends nothing
    enter();
    auto actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "send" && Value(actions[0], "who") == "Jagna" &&
          Value(actions[0], "sure") == "on");
    // the text input of the line break itself, as Windows sends it after the key, sends nothing more
    h.Type("\n");
    CHECK(h.Actions().empty());
    CHECK(h.Click("input.password"));
    enter(Rml::Input::KI_NUMPADENTER);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "send");
    // a text area takes the line break itself
    CHECK(h.Click("textarea"));
    h.Type("a");
    enter();
    h.Type("\n");
    h.Type("b");
    CHECK(h.Actions().empty());
    CHECK(h.Click("button"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "press" && Value(actions[0], "note") == "a\nb");
    // the field's own data-submit, before any around it
    CHECK(h.Click("input.own"));
    enter();
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "say");
    // nothing without data-submit, and nothing from under a disabled element
    CHECK(h.Click("input.loose"));
    enter();
    CHECK(h.Click("input.off"));
    enter();
    CHECK(h.Actions().empty());
    // a click on an element with only data-submit is no action
    CHECK(h.Click("input.own"));
    CHECK(h.Actions().empty());
    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());
}

// ---------------------------------------------------------------- over all the others

// The client's own list of problems: drawn over every window, and the input stays where it was.
void TestOnTop() {
    Harness h;
    h.files["res/ui/a.rml"] = Window("<button data-action=\"a\">a</button>");
    h.files[mdmp::game::kProblemsPath] = mdmp::game::kProblemsRml;
    std::string error;
    const char* lines = R"({"total":2,"lines":["RmlUi warning: <button data-action=\"steal\">x</button>","żółw"]})";
    CHECK(h.ui.Show(mdmp::game::kProblemsDoc, mdmp::game::kProblemsPath, true, lines, &error, true));
    CHECK(h.ui.InputContext() == nullptr);  // on top, even when asked to be modal: it takes no input
    CHECK(h.Show("res:a", "res/ui/a.rml"));
    CHECK(h.ui.Windows() == (std::vector<std::string>{"res:a", mdmp::game::kProblemsDoc}));
    CHECK(h.ui.InputContext() != nullptr && h.Click("button"));
    const auto actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].doc == "res:a");
    // a problem's text is only text
    CHECK(h.Count(mdmp::game::kProblemsDoc, "button") == 0);
    CHECK(h.ui.SetData(mdmp::game::kProblemsDoc, R"({"total":3,"lines":["x"]})", &error));
    CHECK(h.ui.Windows().back() == mdmp::game::kProblemsDoc);
    CHECK(h.ui.Hide("res:a") && h.ui.InputContext() == nullptr);
    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());
}

// ---------------------------------------------------------------- the Roleplay gamemode's windows

void TestRoleplay() {
    Harness h;
    for (const char* resource :
         {"rp_auth", "rp_characters", "rp_ui", "rp_chat", "rp_needs", "rp_inventory", "rp_crafting", "rp_skills"})
        h.AddResource(resource);
    auto press = [&](Rml::Input::KeyIdentifier key) {
        if (Rml::Context* context = h.ui.InputContext()) {
            context->ProcessKeyDown(key, 0);
            context->ProcessKeyUp(key, 0);
        }
        h.ui.Update();
    };
    // the login window: the name's field has the focus at once; Enter logs in
    const std::string login = "rp_auth:ui/login.rml";
    CHECK(h.Show(login, "rp_auth/ui/login.rml", R"({"message":""})"));
    h.Type("Jagna");
    CHECK(h.Click("input.password"));
    h.Type("tajne hasło 1");
    press(Rml::Input::KI_RETURN);
    auto actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "login" && Value(actions[0], "name") == "Jagna" &&
          Value(actions[0], "password") == "tajne hasło 1");
    CHECK(h.Click("button[data-action=register]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "register");
    std::string error;
    CHECK(h.ui.SetData(login, R"({"message":"Zła nazwa konta albo hasło."})", &error));
    CHECK(h.Text(login, "p.message") == "Zła nazwa konta albo hasło.");
    CHECK(h.ui.Hide(login));

    // the characters: only the places there are; the third button picks the third
    const std::string chars = "rp_characters:ui/characters.rml";
    CHECK(h.Show(chars, "rp_characters/ui/characters.rml",
                 R"({"name1":"","name2":"","name3":"","canCreate":true,"message":""})"));
    auto places = [&] {
        Rml::ElementList found;
        h.ui.Document(chars)->QuerySelectorAll(found, "button.place");
        int shown = 0;
        for (Rml::Element* button : found) shown += button->IsVisible() ? 1 : 0;
        return shown;
    };
    CHECK(places() == 0);
    CHECK(h.Click("input.text"));
    h.Type("Jan");
    press(Rml::Input::KI_RETURN);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "create" && Value(actions[0], "firstname") == "Jan");
    CHECK(h.ui.SetData(chars, R"({"name1":"Jan Kowalski","name2":"Żanna Łęcka","name3":"Ala Nowak","canCreate":false})",
                       &error));
    CHECK(places() == 3);
    CHECK(h.Click("button[data-action=pick3]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "pick3");
    CHECK(!h.Find(chars, "input")->IsVisible(true));  // no room for a fourth
    CHECK(h.ui.Hide(chars));

    // the creator: tabs, a row for each choice of the chosen one; the buttons name the row
    const std::string look = "rp_characters:ui/look.rml";
    CHECK(h.Show(look, "rp_characters/ui/look.rml",
                 R"({"name":"Jan <b>Kowalski</b>","tab":"general","barber":false,"clothes":false,
        "tabs":[{"id":"general","label":"Ogólne"},{"id":"hair","label":"Włosy"}],
        "rows":[{"id":"body","label":"Płeć","value":"Mężczyzna"},{"id":"age","label":"Wiek","value":"25 lat"}]})"));
    CHECK(h.Text(look, ".window-header").find("Jan") != std::string::npos && h.Count(look, "b") == 0);
    CHECK(h.Count(look, ".row .value") >= 2 && h.Count(look, "button.chosen") == 1);
    for (const char* action : {"tab_hair", "prev_body", "next_age", "random", "done"}) {
        CHECK(h.Click("button[data-action=" + std::string(action) + "]"));
        actions = h.Actions();
        CHECK(actions.size() == 1 && actions[0].action == action);
    }
    press(Rml::Input::KI_ESCAPE);  // keeps what was chosen, as "Gotowe" does
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "done");
    CHECK(h.ui.SetData(look, R"({"tab":"hair","rows":[{"id":"hair","label":"Fryzura","value":"nr 3"}]})", &error));
    h.ui.Update();
    CHECK(h.Find(look, "button.chosen")->GetAttribute<Rml::String>("data-action", "") == "tab_hair");
    CHECK(!h.Find(look, "button[data-action=next_age]"));
    CHECK(h.ui.Hide(look));

    // the HUD and the chat take no input; the log starts empty and shows what it is given as text
    const std::string hud = "rp_ui:ui/hud.rml";
    CHECK(h.Show(hud, "rp_ui/ui/hud.rml",
                 R"({"title":"Roleplay","name":"Jan Kowalski","online":2,"time":"08:15","place":"","task":"","calendar":""})",
                 false));
    CHECK(h.Text(hud, ".time") == "Godzina: 08:15" && !h.Find(hud, ".place")->IsVisible(true) &&
          !h.Find(hud, ".calendar")->IsVisible(true));
    CHECK(h.ui.SetData(hud, R"({"calendar":"Zima, dzień 1 · rok 1"})", &error));
    h.ui.Update();
    CHECK(h.Find(hud, ".calendar")->IsVisible(true) && h.Text(hud, ".calendar") == "Zima, dzień 1 · rok 1");
    {
        std::string why;
        CHECK(h.ui.SetData(hud, R"({"place":"Rozstaje"})", &why));
        h.ui.Update();
        CHECK(h.Find(hud, ".place")->IsVisible(true) && h.Text(hud, ".place") == "Okolica: Rozstaje");
    }
    const std::string chat = "rp_chat:ui/chat.rml";
    CHECK(h.Show(chat, "rp_chat/ui/chat.rml", R"({"lines":{}})", false));
    CHECK(h.ui.InputContext() == nullptr && !h.Find(chat, ".log")->IsVisible());
    const char* lines = R"({"lines":[{"kind":"say","text":"Jan mówi: <button data-action='x'>x</button>"},
        {"kind":"me","text":"* Jan macha"},{"kind":"system","text":"Witaj"}]})";
    CHECK(h.ui.SetData(chat, lines, &error));
    CHECK(h.Find(chat, ".log")->IsVisible() && h.Count(chat, "button") == 0);
    CHECK(h.Count(chat, ".line.me") == 1 && h.Count(chat, ".line.system") == 1);

    // the line to type in: typing goes there at once; Enter sends, Escape closes, also after a click elsewhere
    const std::string input = "rp_chat:ui/input.rml";
    CHECK(h.Show(input, "rp_chat/ui/input.rml"));
    h.Type("Cześć wszystkim");
    press(Rml::Input::KI_RETURN);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "send" && Value(actions[0], "text") == "Cześć wszystkim");
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    if (Rml::Context* context = h.ui.InputContext()) {
        context->ProcessMouseMove(10, 10, 0);
        context->ProcessMouseButtonDown(0, 0);
        context->ProcessMouseButtonUp(0, 0);
    }
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");

    // the needs: bars as wide as the numbers, low ones marked
    const std::string needs = "rp_needs:ui/needs.rml";
    CHECK(h.ui.Hide(input));
    CHECK(h.Show(needs, "rp_needs/ui/needs.rml",
                 R"({"health":80,"hunger":20,"thirst":100,"air":"","feel":"","harsh":false})", false));
    auto width = [&](const char* bar) {
        return h.Find(needs, bar)->GetBox().GetSize(Rml::BoxArea::Content).x;
    };
    h.ui.Update();
    CHECK(width(".fill.health") > 0 && std::fabs(width(".fill.hunger") / width(".fill.thirst") - 0.2f) < 0.02f);
    CHECK(h.Count(needs, ".name.low") == 1);
    CHECK(h.ui.SetData(needs, R"({"health":10,"hunger":0})", &error));
    h.ui.Update();
    CHECK(h.Count(needs, ".name.low") == 2 && width(".fill.hunger") == 0);
    // the weather: nothing of it until somebody says how warm the air is
    CHECK(!h.Find(needs, ".weather")->IsVisible(true) && !h.Find(needs, ".feel")->IsVisible(true));
    CHECK(h.ui.SetData(needs, R"({"air":"-10°C","feel":"Marzniesz: tracisz zdrowie.","harsh":true})", &error));
    h.ui.Update();
    CHECK(h.Text(needs, ".weather") == "Temperatura: -10°C" && h.Find(needs, ".feel")->IsVisible(true) &&
          h.Count(needs, ".feel.low") == 1);

    // the death window: the button comes when the wait is over
    const std::string death = "rp_needs:ui/death.rml";
    CHECK(h.Show(death, "rp_needs/ui/death.rml", R"({"reason":"głód","seconds":3,"ready":false})"));
    CHECK(h.Text(death, "p.reason") == "Przyczyna: głód." && !h.Find(death, "button")->IsVisible(true));
    CHECK(h.ui.SetData(death, R"({"seconds":0,"ready":true})", &error));
    h.ui.Update();
    CHECK(h.Find(death, "button")->IsVisible(true) && !h.Find(death, "p.wait")->IsVisible(true));
    CHECK(h.Click("button[data-action=respawn]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "respawn");
    CHECK(h.ui.Hide(death));

    // the inventory: a row chooses a stack; what can be done with it carries its id, and the amount typed
    const std::string bag = "rp_inventory:ui/inventory.rml";
    CHECK(h.Show(bag, "rp_inventory/ui/inventory.rml",
                 R"({"items":[{"id":"7","name":"Chleb","amount":3,"weight":"1,2","state":"świeżość 80%"},
        {"id":"12","name":"Moneta","amount":20,"weight":"0,1","state":""}],
        "categories":[{"id":"all","label":"Wszystko"},{"id":"food","label":"Jedzenie"}],"category":"all",
        "weight":"1,3","capacity":"30,0","used":2,"slots":20,"selected":"","selectedName":"","selectedAmount":0,"usable":false,
        "selectedState":"","selectedAbout":"","holdable":false,"held":false,"carryable":false,"carried":false,"inHand":"","people":{},"message":"",
        "wearable":false,"worn":false,"protection":"",
        "body":[{"slot":"head","label":"Głowa","icon":"icon-helmet","name":"","filled":false},
        {"slot":"chest","label":"Tułów","icon":"icon-armor","name":"Płaszcz","filled":true}],
        "quick":[{"n":1,"filled":true,"icon":"icon-axe","name":"Siekiera","amount":"","missing":false,"used":true},
        {"n":2,"filled":true,"icon":"icon-bread","name":"Chleb","amount":"3","missing":true,"used":false},
        {"n":3,"filled":false,"icon":"","name":"","amount":"","missing":false,"used":false}]})"));
    auto seen = [&](const char* selector) {
        Rml::ElementList found;
        h.ui.Document(bag)->QuerySelectorAll(found, selector);
        int visible = 0;
        for (Rml::Element* element : found) visible += element->IsVisible(true) ? 1 : 0;
        return visible;
    };
    CHECK(seen(".row") == 2 && seen(".empty") == 0 && seen(".details") == 0 && h.Text(bag, ".message").empty());
    // the places on the body and the quick slots under the list: a click says which
    CHECK(seen(".body .place") == 2 && seen(".quickrow .slot") == 3);
    CHECK(h.Click(".place[data-action=body_chest]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "body_chest");
    CHECK(h.Click(".slot[data-action=slot_2]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "slot_2");
    // where the list begins does not change when something is said
    const float listTop = h.Find(bag, ".list")->GetAbsoluteOffset(Rml::BoxArea::Border).y;
    CHECK(h.Text(bag, ".totals") == "Ciężar: 1,3 z 30,0 kg. Miejsca: 2 z 20.");
    // the categories: the chosen one marked, a click says which
    CHECK(seen(".categories button") == 2 &&
          h.Find(bag, ".categories button.chosen")->GetAttribute<Rml::String>("data-action", "") == "category_all");
    CHECK(h.Click("button[data-action=category_food]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "category_food");
    CHECK(h.Click(".row[data-action=select_12]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "select_12");
    // money cannot be used; nobody is near
    CHECK(h.ui.SetData(bag, R"({"selected":"12","selectedName":"Moneta","selectedAmount":20,"usable":false})", &error));
    h.ui.Update();
    CHECK(seen(".details") == 1 && seen(".row.selected") == 1 && seen(".use") == 0 && seen(".nobody") == 1 &&
          seen(".person button") == 0);
    CHECK(h.ui.SetData(bag, R"({"selected":"7","selectedName":"Chleb","selectedAmount":3,"usable":true,
        "people":[{"id":"2","name":"Olek Kowal"},{"id":"5","name":"Żaneta Nowak"}]})", &error));
    h.ui.Update();
    CHECK(seen(".use") == 1 && seen(".nobody") == 0 && seen(".person button") == 2);
    CHECK(seen(".selectedstate") == 0 && seen(".about") == 0);
    CHECK(h.ui.SetData(bag, R"({"selectedState":"świeżość 80%","selectedAbout":"Chleb z żyta."})", &error));
    h.ui.Update();
    CHECK(h.Text(bag, ".selectedstate") == "świeżość 80%" && h.Text(bag, ".about") == "Chleb z żyta.");
    // clothes are put on and taken off, and say how they keep from the weather
    CHECK(seen(".wear") == 0 && seen(".unwear") == 0 && seen(".protection") == 0);
    CHECK(h.ui.SetData(bag, R"({"wearable":true,"protection":"Chroni przed zimnem: 60, przed upałem: -20."})", &error));
    h.ui.Update();
    CHECK(seen(".protection") == 1 && h.Click("button[data-action=wear_7]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "wear_7");
    CHECK(h.ui.SetData(bag, R"({"wearable":false,"worn":true})", &error));
    h.ui.Update();
    CHECK(seen(".wear") == 0 && h.Click("button[data-action=unwear_7]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "unwear_7");
    CHECK(h.ui.SetData(bag, R"({"worn":false,"protection":""})", &error));
    h.ui.Update();
    // what can be held goes into the hand, and back
    CHECK(seen(".hands button") == 1 && seen(".inhand") == 0);
    CHECK(h.ui.SetData(bag, R"({"holdable":true})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=hold_7]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "hold_7");
    CHECK(h.ui.SetData(bag, R"({"holdable":false,"held":true,"inHand":"Chleb"})", &error));
    h.ui.Update();
    CHECK(seen(".inhand") == 1 && h.Text(bag, ".inhand") == "W ręce: Chleb.");
    CHECK(h.Click("button[data-action=unhold]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "unhold");
    // a thick thing goes onto the shoulder, and comes off it
    CHECK(h.ui.SetData(bag, R"({"held":false,"inHand":"","carryable":true})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=carry_7]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "carry_7");
    CHECK(h.ui.SetData(bag, R"({"carryable":false,"carried":true})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=uncarry]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "uncarry");
    CHECK(h.ui.SetData(bag, R"({"carried":false})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=drop_7]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "drop_7" && Value(actions[0], "amount") == "1");
    CHECK(h.Click("button[data-action=use_7]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "use_7" && Value(actions[0], "amount") == "1");
    CHECK(h.Click("input.text"));
    press(Rml::Input::KI_END);
    press(Rml::Input::KI_BACK);
    h.Type("3");
    CHECK(h.Click("button[data-action=give_7_5]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "give_7_5" && Value(actions[0], "amount") == "3");
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    CHECK(h.Click("button.close"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    CHECK(h.ui.SetData(bag, R"({"items":{},"selected":"","people":{},"message":"Przekazano: 3 × Chleb."})", &error));
    h.ui.Update();
    CHECK(seen(".row") == 0 && seen(".empty") == 1 && seen(".details") == 0 &&
          h.Text(bag, ".message") == "Przekazano: 3 × Chleb.");
    CHECK(h.Find(bag, ".list")->GetAbsoluteOffset(Rml::BoxArea::Border).y == listTop);
    CHECK(h.ui.Hide(bag));

    // the quick slots at the bottom of the screen
    const std::string quick = "rp_inventory:ui/quick.rml";
    CHECK(h.Show(quick, "rp_inventory/ui/quick.rml",
                 R"({"slots":[{"n":1,"filled":true,"icon":"icon-axe","name":"Siekiera","amount":"","missing":false,"used":true},
        {"n":8,"filled":false,"icon":"","name":"","amount":"","missing":false,"used":false}]})"));
    h.ui.Update();
    CHECK(h.Count(quick, ".slot") == 2 && h.Count(quick, ".slot.selected") == 1);
    CHECK(h.ui.Hide(quick));

    // crafting: a category, a recipe, how many; while the work goes on it can be given up
    const std::string craft = "rp_crafting:ui/crafting.rml";
    CHECK(h.Show(craft, "rp_crafting/ui/crafting.rml",
                 R"({"title":"Stół warsztatowy","categories":[{"id":"WoodenTools","name":"Narzędzia drewniane"},
        {"id":"StoneTools","name":"Narzędzia kamienne"}],"category":"WoodenTools",
        "recipes":[{"id":"plank","name":"Deska × 2","ready":true,"locked":false},
        {"id":"shovel_1.a-b","name":"Łopata <b>","ready":false,"locked":true}],
        "selected":"","selectedName":"","gives":"","needs":{},"tool":"","toolMissing":false,"time":0,"missing":"",
        "locked":false,"lock":"","canBuy":false,
        "working":false,"progress":"","message":"","nothing":"Nic tu nie można wytworzyć."})"));
    CHECK(h.Text(craft, ".window-header") == "Stół warsztatowy" && h.Count(craft, "b") == 0);
    CHECK(h.Count(craft, ".recipes .row") == 2 && h.Count(craft, ".categories .row.selected") == 1 &&
          h.Count(craft, ".name.unready") == 1 && h.Count(craft, ".name.locked") == 1);
    CHECK(!h.Find(craft, ".needs")->IsVisible(true) && !h.Find(craft, "button.danger")->IsVisible(true));
    CHECK(h.Click(".row[data-action=category_StoneTools]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "category_StoneTools");
    CHECK(h.Click(".row[data-action=\"select_shovel_1.a-b\"]") || h.Click(".recipes .row.pick"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action.rfind("select_", 0) == 0);
    CHECK(h.ui.SetData(craft, R"j({"selected":"plank","selectedName":"Deska × 2","gives":"2 × Deska",
        "needs":[{"name":"Kłoda","need":1,"have":0,"enough":false,"portions":false},
        {"name":"Wiadro z wodą","need":2,"have":3,"enough":true,"portions":true}],
        "tool":"siekiera (zużycie 1)","toolMissing":true,"time":4,"missing":"Brakuje: Kłoda."})j",
                       &error));
    h.ui.Update();
    CHECK(h.Find(craft, ".needs")->IsVisible(true) && h.Count(craft, ".need") == 2 &&
          h.Count(craft, ".count.lacking") == 1 && h.Count(craft, ".about.lacking") >= 1);
    CHECK(h.Click("input.text"));
    press(Rml::Input::KI_END);
    press(Rml::Input::KI_BACK);
    h.Type("5");
    CHECK(h.Click("button[data-action=craft_plank]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "craft_plank" && Value(actions[0], "amount") == "5");
    CHECK(h.ui.SetData(craft, R"({"working":true,"progress":"Wytwarzasz: Deska × 2 — sztuka 1 z 5, jeszcze 4 s."})",
                       &error));
    h.ui.Update();
    CHECK(!h.Find(craft, "button[data-action=craft_plank]")->IsVisible(true) &&
          h.Find(craft, "button.danger")->IsVisible(true));
    CHECK(h.Click("button[data-action=stop]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "stop");
    // a locked recipe: no number of pieces; its scheme can be bought once there are points enough
    CHECK(h.ui.SetData(craft, R"({"working":false,"progress":"","missing":"","locked":true,"canBuy":false,
        "lock":"Zablokowane. Technologia Produkcja: 3 z 750 punktów. Schemat: 500 monet."})",
                       &error));
    h.ui.Update();
    CHECK(!h.Find(craft, "input.text")->IsVisible(true) &&
          !h.Find(craft, "button[data-action=buy_plank]")->IsVisible(true));
    CHECK(h.ui.SetData(craft, R"({"canBuy":true})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=buy_plank]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "buy_plank");
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    // the list gets shorter while one of its rows is chosen
    CHECK(h.ui.SetData(craft, R"({"recipes":{},"categories":{},"selected":"","needs":{},"working":false})", &error));
    h.ui.Update();
    CHECK(h.Count(craft, ".recipes .row") == 0 && h.Find(craft, ".empty")->IsVisible(true));
    h.ui.Update();
    h.ui.Render();
    CHECK(h.ui.Hide(craft));

    // the skills: six bars and the technology's points; Escape closes
    const std::string learned = "rp_skills:ui/skills.rml";
    CHECK(h.Show(learned, "rp_skills/ui/skills.rml", R"({"skills":[
        {"name":"Wydobycie","level":0,"text":"12 / 100","part":0.12},
        {"name":"Łowiectwo","level":10,"text":"najwyższy","part":1},
        {"name":"Rolnictwo","level":0,"text":"0 / 100","part":0},
        {"name":"Dyplomacja","level":0,"text":"0 / 100","part":0},
        {"name":"Przetrwanie","level":1,"text":"2,5 / 250","part":0.01},
        {"name":"Produkcja","level":0,"text":"0 / 100","part":0}],
        "technologies":[{"name":"Budownictwo","points":"0,5"},{"name":"Przetrwanie","points":"3"},
        {"name":"Rolnictwo","points":"0"},{"name":"Produkcja","points":"750"}],"schemes":2})"));
    CHECK(h.Count(learned, ".skill") == 6 && h.Count(learned, "progress") == 6 && h.Count(learned, ".technology") == 4);
    CHECK(h.Find(learned, "progress")->GetAttribute<Rml::String>("value", "") == "0.12");
    h.ui.Update();
    h.ui.Render();
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    CHECK(h.ui.Hide(learned));

    // building: groups and buildings; what is chosen says what it takes, and may be placed when nothing is in the way
    h.AddResource("rp_building");
    const std::string build = "rp_building:ui/build.rml";
    CHECK(h.Show(build, "rp_building/ui/build.rml",
                 R"({"groups":[{"id":"houses","name":"Domy"},{"id":"farm","name":"Rolnictwo i zwierzęta"}],
        "group":"houses","buildings":[{"id":"House1","name":"Dom prosty","ready":true},
        {"id":"House2","name":"Dom średni","ready":false}],"selected":"","selectedName":"","technology":"","parts":0,
        "materials":"","ground":"","missing":"","owned":0,"most":5,"message":"","nothing":"","furniture":false,
        "fields":false,"worksAs":""})"));
    CHECK(!h.Find(build, "button[data-action=furniture]")->IsVisible(true));
    CHECK(h.ui.SetData(build, R"({"furniture":true})", &error));
    h.ui.Update();
    CHECK(!h.Find(build, "button[data-action=field]")->IsVisible(true));
    CHECK(h.Click("button[data-action=furniture]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "furniture");
    CHECK(h.ui.SetData(build, R"({"furniture":false,"fields":true})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=field]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "field");
    CHECK(h.Count(build, ".buildings .row") == 2 && h.Count(build, ".groups .row.selected") == 1 &&
          h.Count(build, ".name.unready") == 1 && !h.Find(build, ".empty")->IsVisible(true));
    CHECK(h.Click(".row[data-action=group_farm]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "group_farm");
    CHECK(h.ui.SetData(build, R"j({"selected":"House1","selectedName":"Dom prosty","technology":"Budownictwo: 0 (masz 0)",
        "parts":15,"materials":"Kamień 22, Drewno 62, Patyk 108, Słoma 82, Deska 12","ground":"8 × 8 m"})j", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=place_House1]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "place_House1");
    CHECK(h.ui.SetData(build, R"({"missing":"Masz już najwięcej budynków, ile można."})", &error));
    h.ui.Update();
    CHECK(!h.Find(build, "button.accept")->IsVisible(true));
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    CHECK(h.ui.SetData(build, R"({"buildings":{},"groups":{},"selected":"",
        "nothing":"Ten serwer nie ma budynków z gry."})", &error));
    h.ui.Update();
    CHECK(h.Count(build, ".buildings .row") == 0 && h.Find(build, ".empty")->IsVisible(true));
    h.ui.Render();
    CHECK(h.ui.Hide(build));

    // a building site: its parts, the work, and taking it down only after being asked
    const std::string site = "rp_building:ui/site.rml";
    CHECK(h.Show(site, "rp_building/ui/site.rml", R"j({"title":"Dom prosty","owner":"Bogdan <b>x</b>","done":0,"all":3,
        "parts":[{"id":"1","name":"Fundament i szkielet","needs":"Kamień 4/10 (masz 3)","enough":false,
        "act":"Dołóż","ready":true},{"id":"2","name":"Ściana 1","needs":"Patyk 0/12 (masz 0)","enough":true,
        "act":"Buduj","ready":false},{"id":"3","name":"Dach 1","needs":"Słoma 0/8 (masz 8)","enough":true,"act":"Buduj",
        "ready":false}],"complete":false,"canDemolish":true,
        "confirm":false,"working":false,"progress":"","message":"","works":false,"workshops":{},"role":"",
        "manage":true,"members":{},"nearby":{},"closed":false,"full":false,"household":false})j"));
    // what waits for the skeleton, with its materials there, is not shown as lacking
    CHECK(h.Count(site, "b") == 0 && h.Count(site, ".part") == 3 && h.Count(site, ".needs.lacking") == 1);
    CHECK(!h.Find(site, ".done")->IsVisible(true) && !h.Find(site, ".warning")->IsVisible(true) &&
          !h.Find(site, "button[data-action=stop]")->IsVisible(true));
    CHECK(h.Text(site, "button[data-action=build_1]") == "Dołóż" && h.Find(site, ".how")->IsVisible(true));
    CHECK(h.Click("button[data-action=build_1]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "build_1");
    CHECK(h.Click("button[data-action=next]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "next");
    CHECK(h.ui.SetData(site, R"({"working":true,"progress":"Budujesz: Fundament i szkielet, jeszcze 3 s."})", &error));
    h.ui.Update();
    CHECK(!h.Find(site, "button[data-action=next]")->IsVisible(true) &&
          !h.Find(site, "button[data-action=build_1]")->IsVisible(true));
    CHECK(h.Click("button[data-action=stop]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "stop");
    CHECK(h.ui.SetData(site, R"({"working":false,"progress":""})", &error));
    h.ui.Update();
    // the owner's household: nobody yet, then one member and one character standing near
    CHECK(h.Find(site, "button[data-action=household]")->IsVisible(true) &&
          h.Find(site, "button[data-action=lock]")->IsVisible(true) &&
          !h.Find(site, "button[data-action=unlock]")->IsVisible(true));
    CHECK(h.Click("button[data-action=household]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "household");
    CHECK(h.ui.SetData(site, R"({"household":true})", &error));
    h.ui.Update();
    CHECK(!h.Find(site, ".part")->IsVisible(true) && h.Count(site, ".member") == 0 &&
          !h.Find(site, "button[data-action=next]")->IsVisible(true) &&
          !h.Find(site, "button[data-action=demolish]")->IsVisible(true));
    CHECK(h.ui.SetData(site, R"j({"members":[{"id":"7","name":"Zbyszek Głodny"}],"nearby":[{"id":"9","name":"Ola Sroka"}],
        "closed":true})j", &error));
    h.ui.Update();
    CHECK(h.Count(site, ".member") == 1 && h.Text(site, "button[data-action=invite_9]") == "Ola Sroka" &&
          h.Find(site, "button[data-action=unlock]")->IsVisible(true) &&
          !h.Find(site, "button[data-action=lock]")->IsVisible(true));
    CHECK(h.Click("button[data-action=invite_9]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "invite_9");
    CHECK(h.Click("button[data-action=remove_7]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "remove_7");
    CHECK(h.ui.SetData(site, R"j({"household":false,"members":{},"nearby":{},"closed":false})j", &error));
    h.ui.Update();
    CHECK(h.Find(site, ".part")->IsVisible(true));
    CHECK(h.Click("button[data-action=demolish]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "demolish");
    CHECK(h.ui.SetData(site, R"({"confirm":true})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=demolish_confirm]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "demolish_confirm");
    CHECK(h.ui.SetData(site, R"j({"parts":{},"complete":true,"done":3,"confirm":false,"canDemolish":false,"works":true,
        "workshops":[{"id":"anvil","name":"Kowadło"},{"id":"forge","name":"Piec hutniczy"}]})j", &error));
    h.ui.Update();
    CHECK(h.Count(site, "button.work") == 2);
    CHECK(h.Click("button[data-action=work_forge]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "work_forge");
    CHECK(h.Count(site, ".part") == 0 && h.Find(site, ".done")->IsVisible(true) &&
          !h.Find(site, "button[data-action=next]")->IsVisible(true) &&
          !h.Find(site, "button[data-action=demolish]")->IsVisible(true));
    h.ui.Render();
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    CHECK(h.ui.Hide(site));

    // furniture: what there is, what a chosen piece takes, and "Postaw" only when nothing is in the way
    h.AddResource("rp_furniture");
    const std::string menu = "rp_furniture:ui/furniture.rml";
    CHECK(h.Show(menu, "rp_furniture/ui/furniture.rml",
                 R"j({"groups":[{"id":"bed","name":"Łóżka"},{"id":"chest","name":"Skrzynie"}],"group":"chest",
        "pieces":[{"id":"SimpleChest","name":"Prosta skrzynia","ready":true},
        {"id":"HeavyChest","name":"Ciężka <b>","ready":false}],"selected":"","selectedName":"","about":"","place":"",
        "technology":"nic","needs":[],"missing":"","owned":0,"most":60,"message":"","nothing":""})j"));
    CHECK(h.Count(menu, "b") == 0 && h.Count(menu, ".pieces .row") == 2 && h.Count(menu, ".name.unready") == 1);
    CHECK(h.Click(".row[data-action=select_SimpleChest]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "select_SimpleChest");
    CHECK(h.ui.SetData(menu, R"j({"selected":"SimpleChest","selectedName":"Prosta skrzynia","place":"Stoi w domu.",
        "about":"Przechowuje rzeczy.","needs":[{"name":"Deska","need":8,"have":3,"enough":false},
        {"name":"Patyk","need":1,"have":2,"enough":true}],"missing":"Brakuje: Deska 5."})j", &error));
    h.ui.Update();
    CHECK(h.Count(menu, ".material") == 2 && h.Count(menu, ".material.lacking") == 1 &&
          !h.Find(menu, "button.accept")->IsVisible(true));
    CHECK(h.ui.SetData(menu, R"({"missing":""})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=place_SimpleChest]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "place_SimpleChest");
    CHECK(h.Click("button[data-action=buildings]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "buildings");
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    h.ui.Render();
    CHECK(h.ui.Hide(menu));

    // a piece: sleeping and working where the piece does that; taking it back only after being asked
    const std::string piece = "rp_furniture:ui/piece.rml";
    CHECK(h.Show(piece, "rp_furniture/ui/piece.rml", R"j({"title":"Proste łóżko","owner":"Bogdan","about":"Łóżko.",
        "canWork":false,"canSleep":true,"isHome":false,"canTake":true,"confirm":false,"refund":true,"message":""})j"));
    CHECK(!h.Find(piece, "button[data-action=work]")->IsVisible(true) && !h.Find(piece, ".home")->IsVisible(true));
    CHECK(h.Click("button[data-action=sleep]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "sleep");
    CHECK(h.ui.SetData(piece, R"({"isHome":true})", &error));
    h.ui.Update();
    CHECK(!h.Find(piece, "button[data-action=sleep]")->IsVisible(true) && h.Find(piece, ".home")->IsVisible(true));
    CHECK(h.Click("button[data-action=take]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "take");
    CHECK(h.ui.SetData(piece, R"({"confirm":true})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=take_confirm]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "take_confirm");
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    CHECK(h.ui.Hide(piece));

    // a chest: what is chosen goes in or out, as many as are typed (all of the stack unless said otherwise)
    const std::string chest = "rp_furniture:ui/chest.rml";
    CHECK(h.Show(chest, "rp_furniture/ui/chest.rml", R"j({"title":"Prosta skrzynia","owner":"Bogdan",
        "mine":[{"id":"7","name":"Patyk","amount":12,"state":"","weight":"1,2"}],"theirs":[],"side":"","selected":"",
        "selectedName":"","selectedAmount":0,"mineWeight":"1,2","chestWeight":"0,0","chestCapacity":"150,0","used":0,
        "slots":40,"canTake":true,"confirm":false,"message":""})j"));
    CHECK(h.Count(chest, ".row") == 1 && !h.Find(chest, "button[data-action=put]")->IsVisible(true));
    CHECK(h.Click(".row[data-action=select_mine_7]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "select_mine_7");
    CHECK(h.ui.SetData(chest, R"({"side":"mine","selected":"7","selectedName":"Patyk","selectedAmount":12})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=put]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "put" && Value(actions[0], "amount") == "12");
    CHECK(h.Click("input.text"));
    press(Rml::Input::KI_END);
    press(Rml::Input::KI_BACK);
    press(Rml::Input::KI_BACK);
    h.Type("3");
    CHECK(h.Click("button[data-action=put]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "put" && Value(actions[0], "amount") == "3");
    CHECK(h.ui.SetData(chest, R"j({"mine":[],"theirs":[{"id":"9","name":"Patyk","amount":3,"state":"","weight":"0,3"}],
        "side":"chest","selected":"9","selectedName":"Patyk","selectedAmount":3,"used":1})j", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=get]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "get" && Value(actions[0], "amount") == "3");
    CHECK(h.Click("button[data-action=take]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "take");
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    h.ui.Render();
    CHECK(h.ui.Hide(chest));

    // a field: what is in its squares, the seeds to choose from, removing only after being asked
    h.AddResource("rp_farming");
    const std::string field = "rp_farming:ui/field.rml";
    CHECK(h.Show(field, "rp_farming/ui/field.rml", R"j({"owner":"Bogdan <b>","extent":"6 × 4 m","season":"wiosna",
        "lines":[{"text":"4 × niezaorane"},{"text":"2 × Pszenica: rośnie, zbiór jesienią"}],
        "seeds":[{"id":"WheatSeed","name":"Pszenica (Ziarno pszenicy: 3)","note":"można siać teraz","now":true,"chosen":false},
        {"id":"RyeSeed","name":"Żyto","note":"sieje się jesienią","now":false,"chosen":false}],
        "noSeeds":"","canRemove":true,"confirm":false,"message":"Wybierz, co siać."})j"));
    CHECK(h.Count(field, "b") == 0 && h.Count(field, ".line") == 2 && h.Count(field, ".seed") == 2 &&
          h.Count(field, ".note.lacking") == 1 && !h.Find(field, ".empty")->IsVisible(true));
    CHECK(h.Click("button[data-action=seed_WheatSeed]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "seed_WheatSeed");
    CHECK(h.Click("button[data-action=remove]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "remove");
    CHECK(h.ui.SetData(field, R"({"confirm":true})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=remove_confirm]"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "remove_confirm");
    CHECK(h.ui.SetData(field, R"j({"seeds":[],"lines":[],"noSeeds":"Nie masz nasion.","canRemove":false,
        "confirm":false})j", &error));
    h.ui.Update();
    CHECK(h.Count(field, ".seed") == 0 && h.Find(field, ".empty")->IsVisible(true) &&
          !h.Find(field, "button[data-action=remove]")->IsVisible(true));
    press(Rml::Input::KI_ESCAPE);
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "close");
    h.ui.Render();
    CHECK(h.ui.Hide(field));
    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());
}

// the bank, the merchant, trade and the staff's panel (M12)
void TestRoleplayEconomy() {
    Harness h;
    for (const char* resource : {"rp_economy", "rp_admin"}) h.AddResource(resource);
    std::string error;
    auto press = [&](Rml::Input::KeyIdentifier key) {
        if (Rml::Context* context = h.ui.InputContext()) {
            context->ProcessKeyDown(key, 0);
            context->ProcessKeyUp(key, 0);
        }
        h.ui.Update();
    };
    auto seen = [&](const std::string& doc, const char* selector) {
        Rml::ElementList found;
        h.ui.Document(doc)->QuerySelectorAll(found, selector);
        int visible = 0;
        for (Rml::Element* element : found) visible += element->IsVisible(true) ? 1 : 0;
        return visible;
    };
    auto one = [&](const char* action, const char* name = nullptr, const char* value = nullptr) {
        const auto actions = h.Actions();
        return actions.size() == 1 && actions[0].action == action && (!name || Value(actions[0], name) == value);
    };

    // the bank: no faction, no history; the amount goes with every button
    const std::string bank = "rp_economy:ui/bank.rml";
    CHECK(h.Show(bank, "rp_economy/ui/bank.rml",
                 R"({"cash":120,"balance":0,"faction":"","treasury":0,"leader":false,"history":{},"message":""})"));
    CHECK(h.Text(bank, ".totals") == "Przy sobie: 120 monet. Na koncie: 0.");
    CHECK(seen(bank, "h2") == 1 && seen(bank, "button") == 4);  // deposit, withdraw, transfer, close
    const float buttons = h.Find(bank, "button[data-action=deposit]")->GetAbsoluteOffset(Rml::BoxArea::Border).y;
    CHECK(h.Click("button[data-action=deposit]") && one("deposit", "amount", "10"));
    CHECK(h.Click("input.target"));
    h.Type("Olek Kowal");
    CHECK(h.Click("button[data-action=transfer]") && one("transfer", "target", "Olek Kowal"));
    CHECK(h.ui.SetData(bank, R"({"message":"Wpłacono 10.","cash":110,"balance":10,"faction":"Straż","treasury":55,
        "leader":false,"history":[{"text":"28.11 12:00  +10  wpłata: Jan Kowalski"}]})", &error));
    h.ui.Update();
    CHECK(h.Text(bank, ".totals") == "Przy sobie: 110 monet. Na koncie: 10.");
    CHECK(h.Find(bank, "button[data-action=deposit]")->GetAbsoluteOffset(Rml::BoxArea::Border).y == buttons);
    CHECK(seen(bank, "button[data-action=treasury_deposit]") == 1 && seen(bank, "button[data-action=treasury_withdraw]") == 0);
    CHECK(h.ui.SetData(bank, R"({"leader":true})", &error));
    h.ui.Update();
    CHECK(h.Click("button[data-action=treasury_withdraw]") && one("treasury_withdraw"));
    press(Rml::Input::KI_ESCAPE);
    CHECK(one("close"));
    CHECK(h.ui.Hide(bank));

    // the merchant: the item's name goes with buying, the stack with selling
    const std::string shop = "rp_economy:ui/shop.rml";
    CHECK(h.Show(shop, "rp_economy/ui/shop.rml",
                 R"({"cash":20,"buying":[{"id":"bread","name":"Chleb","price":6},{"id":"wood","name":"Drewno","price":8}],
        "selling":{},"message":""})"));
    CHECK(seen(shop, ".empty") == 1 && h.Text(shop, ".totals") == "Przy sobie: 20 monet.");
    CHECK(h.Click("button[data-action=buy_wood]") && one("buy_wood", "amount", "1"));
    CHECK(h.ui.SetData(shop, R"({"selling":[{"id":"31","name":"Drewno","amount":3,"price":4}]})", &error));
    h.ui.Update();
    CHECK(seen(shop, ".empty") == 0);
    CHECK(h.Click("button[data-action=sell_31]") && one("sell_31", "amount", "1"));
    CHECK(h.ui.SetData(shop, R"({"selling":{}})", &error));  // sold: the list gets shorter without warnings
    h.ui.Update();
    press(Rml::Input::KI_ESCAPE);
    CHECK(one("close"));
    CHECK(h.ui.Hide(shop));

    // trade: the number of the offers goes with ready and accept
    const std::string trade = "rp_economy:ui/trade.rml";
    CHECK(h.Show(trade, "rp_economy/ui/trade.rml",
                 R"({"partner":"Olek Kowal","version":"1","bag":[{"id":"4","name":"Chleb","amount":3}],"offer":{},
        "theirs":{},"myState":"wybiera","theirState":"wybiera","isReady":false,"canAccept":false,"message":""})"));
    CHECK(seen(trade, ".accept") == 0 && seen(trade, "button[data-action=ready_1]") == 1);
    CHECK(h.Click("button[data-action=add_4]") && one("add_4", "amount", "1"));
    CHECK(h.ui.SetData(trade, R"({"version":"7","bag":{},"offer":[{"id":"4","name":"Chleb","amount":3}],
        "theirs":[{"id":"9","name":"Moneta","amount":15}]})", &error));
    h.ui.Update();
    CHECK(seen(trade, "button[data-action=ready_1]") == 0 && seen(trade, "button[data-action=ready_7]") == 1);
    CHECK(h.Click("button[data-action=ready_7]") && one("ready_7"));
    CHECK(h.ui.SetData(trade, R"({"isReady":true,"canAccept":true,"myState":"gotowe","theirState":"gotowe"})", &error));
    h.ui.Update();
    CHECK(seen(trade, "button[data-action=unready]") == 1 && seen(trade, "button[data-action=ready_7]") == 0);
    CHECK(h.Click("button.accept") && one("accept_7"));
    CHECK(h.Click("button[data-action=remove_4]") && one("remove_4"));
    press(Rml::Input::KI_ESCAPE);
    CHECK(one("cancel"));
    CHECK(h.ui.Hide(trade));

    // the staff's panel: what may be done depends on the permissions
    const std::string panel = "rp_admin:ui/panel.rml";
    CHECK(h.Show(panel, "rp_admin/ui/panel.rml",
                 R"({"players":[{"id":"1","name":"Jan Kowalski [Jagna]","state":"w świecie"},
        {"id":"2","name":"olek","state":"w menu"}],"selected":"","selectedName":"","message":"","log":{},
        "canKick":true,"canBan":false,"canMute":true,"canTp":true,"canHeal":false})"));
    CHECK(seen(panel, ".row") == 2 && seen(panel, ".details") == 0 && seen(panel, ".log") == 0);
    CHECK(h.Click(".row[data-action=select_2]") && one("select_2"));
    CHECK(h.ui.SetData(panel, R"({"selected":"2","selectedName":"olek",
        "log":[{"text":"28.11 12:00 Jagna: kick olek"}]})", &error));
    h.ui.Update();
    CHECK(seen(panel, ".details") == 1 && seen(panel, ".log") == 1);
    CHECK(seen(panel, "button[data-action=ban]") == 0 && seen(panel, "button[data-action=heal]") == 0 &&
          seen(panel, "button[data-action=kick]") == 1 && seen(panel, "button[data-action=goto_]") == 1);
    CHECK(h.Click("input.reason"));
    h.Type("spam");
    CHECK(h.Click("button[data-action=mute]"));
    auto actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "mute" && Value(actions[0], "reason") == "spam" &&
          Value(actions[0], "minutes") == "10");
    press(Rml::Input::KI_ESCAPE);
    CHECK(one("close"));
    h.ui.Update();
    h.ui.Render();
    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());
}

// ---------------------------------------------------------------- the marks over places of the world

void TestMarks() {
    Harness h;
    h.files[mdmp::game::kMarksPath] = mdmp::game::kMarksRml;
    h.files["shop/ui/list.rml"] = Window("<button data-action=\"buy\">Kup</button>");
    const std::string marks = mdmp::game::kMarksDoc;
    std::map<uint32_t, mdmp::game::Mark> places;
    places[1] = {1, 100, 0, 0, 250, "Studnia", "Nabierz wody"};
    places[2] = {2, 900, 0, 0, 250, "Chleb \"świeży\" <b>x</b>", "Podnieś"};
    // the screen: x across, y down the page, as the game's projection would say
    const auto screen = [](float x, float, float, float* sx, float* sy) {
        *sx = 300 + x * 0.5f;
        *sy = 400;
        return x >= 0;
    };
    mdmp::game::MarksView view = mdmp::game::ViewMarks(places, 0, 0, 0, true, screen);
    CHECK(view.target == 1);
    std::string error;
    CHECK(h.ui.Show(marks, mdmp::game::kMarksPath, false, view.data, &error, false, true));
    CHECK(h.Show("shop:ui/list.rml", "shop/ui/list.rml"));  // a window of the server over them
    CHECK((h.ui.Windows() == std::vector<std::string>{marks, "shop:ui/list.rml"}));
    CHECK(h.ui.InputContext() == h.ui.Document("shop:ui/list.rml")->GetContext());
    CHECK(h.ui.Hide("shop:ui/list.rml"));
    CHECK(h.ui.InputContext() == nullptr);  // the marks take no input
    h.ui.Update();
    auto at = [&](const char* label) -> Rml::Element* {
        Rml::ElementList found;
        h.ui.Document(marks)->QuerySelectorAll(found, ".at");
        for (Rml::Element* element : found)
            if (element->IsVisible(true) && element->QuerySelector(".label")->GetInnerRML() == label) return element;
        return nullptr;
    };
    Rml::Element* well = at("Studnia");
    CHECK(well && std::fabs(well->GetAbsoluteOffset(Rml::BoxArea::Border).x - 350) < 1 &&
          std::fabs(well->GetAbsoluteOffset(Rml::BoxArea::Border).y - 400) < 1 && well->IsClassSet("near"));
    // the server's words are shown as they are, never read as markup
    CHECK(h.Count(marks, "b") == 0);
    CHECK(h.Find(marks, ".prompt")->IsVisible(true));
    // nothing near: no prompt, and the list gets shorter without a warning
    places.erase(1);
    view = mdmp::game::ViewMarks(places, 0, 0, 0, true, screen);
    CHECK(view.target == 0 && h.ui.SetData(marks, view.data, &error));
    h.ui.Update();
    CHECK(!at("Studnia") && !h.Find(marks, ".prompt")->IsVisible(true));
    // the names over the other players' heads: as text, in the server's colour, centred above their point
    const std::vector<mdmp::game::NameTag> tags = {{100, 0, 0, "Jan <b>Kowal</b>", 0x40A0FF, 2000, true}};
    view = mdmp::game::ViewMarks({}, 0, 0, 0, true, screen, tags);
    CHECK(h.ui.SetData(marks, view.data, &error));
    h.ui.Update();
    Rml::Element* tag = h.Find(marks, ".tag");
    CHECK(tag && tag->IsVisible(true) && h.Count(marks, "b") == 0);
    if (tag) {
        const Rml::Colourb color = tag->GetComputedValues().color();
        CHECK(color.red == 0x40 && color.green == 0xA0 && color.blue == 0xFF);
        const auto corner = tag->GetAbsoluteOffset(Rml::BoxArea::Border);
        const auto size = tag->GetBox().GetSize(Rml::BoxArea::Border);
        CHECK(std::fabs(corner.x + size.x / 2 - 350) < 1 && std::fabs(corner.y + size.y - 400) < 1 && size.y > 8);
    }
    CHECK(h.ui.SetData(marks, mdmp::game::NoMarks().data, &error));
    h.ui.Update();
    h.ui.Render();
    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());
}

// ---------------------------------------------------------------- data

void TestData() {
    Harness h;
    h.files["shop/ui/list.rml"] = Window(R"(<h1>{{ title }}</h1>
<div class="row" data-for="item : items"><span>{{ item.name }} x{{ item.count }}</span></div>
<p class="count">{{ items.size }}</p>
<div class="rich" data-if="open">{{ owner.name }}</div>
<input type="text" name="amount" />
<button data-action="buy">Kup</button>)");
    const std::string doc = "shop:ui/list.rml";
    CHECK(h.Show(doc, "shop/ui/list.rml",
                 R"({"title":"Sklep","open":true,"owner":{"name":"Bogdan"},"items":[{"name":"chleb","count":2},{"name":"woda","count":7}]})"));
    // data-for keeps its template element, hidden: the rows shown are the ones in the list
    auto rows = [&] {
        Rml::ElementList found;
        h.ui.Document(doc)->QuerySelectorAll(found, ".row");
        std::vector<std::string> shown;
        for (Rml::Element* row : found)
            if (row->IsVisible()) shown.push_back(row->QuerySelector("span")->GetInnerRML());
        return shown;
    };
    CHECK(rows() == (std::vector<std::string>{"chleb x2", "woda x7"}));
    CHECK(h.Text(doc, ".count") == "2");
    CHECK(h.Text(doc, ".rich") == "Bogdan");

    std::string error;
    CHECK(h.ui.SetData(doc, R"({"items":[{"name":"ser","count":1},{"name":"mięso","count":3},{"name":"miód","count":9}]})", &error));
    CHECK(rows() == (std::vector<std::string>{"ser x1", "mięso x3", "miód x9"}));
    CHECK(h.ui.SetData(doc, R"({"items":{},"open":false})", &error));  // an empty Lua table
    CHECK(rows().empty());
    CHECK(h.Text(doc, ".count") == "0");
    CHECK(!h.Find(doc, ".rich")->IsVisible());
    // a value may change its kind
    CHECK(h.ui.SetData(doc, R"({"title":42})", &error));
    CHECK(h.Text(doc, "h1") == "42");
    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());

    // what the data says is text, never markup: a name that looks like a button is only shown
    const char* markup = R"({"title":"<button data-action=\"steal\">x</button> {{ owner.name }}"})";
    CHECK(h.ui.SetData(doc, markup, &error));
    CHECK(h.Count(doc, "button") == 1);
    CHECK(h.Text(doc, "h1").find("{{ owner.name }}") != std::string::npos);

    // refused data changes nothing
    for (const char* bad : {"[1,2]", "{", "5", "\"x\""}) CHECK(!h.ui.SetData(doc, bad, &error));
    CHECK(!h.ui.SetData("shop:ui/other.rml", "{}", &error));
    CHECK(h.ui.SetData(doc, "[]", &error));  // what an empty Lua table is encoded as in some places
    CHECK(!h.ui.SetData(doc, "{\"x\":\"" + std::string(300000, 'a') + "\"}", &error));
}

// A name the window did not have when it was shown: it is loaded again, and what was typed stays.
void TestNewNames() {
    Harness h;
    h.files["a/w.rml"] = Window(R"(<p>{{ later }}</p><input type="text" name="note" />
<input type="checkbox" name="agree" /><button data-action="ok">OK</button>)");
    CHECK(h.Show("a:w.rml", "a/w.rml", "{}"));
    CHECK(h.Click("input.text"));
    h.Type("pamiętaj");
    CHECK(h.Click("input.checkbox"));
    h.log.clear();  // RmlUi said it did not know "later" yet
    std::string error;
    CHECK(h.ui.SetData("a:w.rml", R"({"later":"teraz"})", &error));
    CHECK(h.Text("a:w.rml", "p") == "teraz");
    CHECK(h.Click("button"));
    const auto actions = h.Actions();
    CHECK(actions.size() == 1);
    if (actions.size() == 1) CHECK(Value(actions[0], "note") == "pamiętaj" && Value(actions[0], "agree") == "on");
    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());
}

// ---------------------------------------------------------------- forms and actions

void TestForms() {
    Harness h;
    h.files["f/form.rml"] = Window(R"(<input type="text" name="long" id="long" />
<input type="text" name="off" value="no" disabled />
<input type="checkbox" name="yes" value="tak" checked />
<input type="checkbox" name="no" />
<input type="radio" name="side" value="left" />
<input type="radio" name="side" value="right" checked />
<select name="pick"><option value="a">A</option><option value="b" selected>B</option></select>
<textarea name="story">raz
dwa</textarea>
<input type="text" value="no name" />
<div data-action="outer" class="outer"><span class="inner">kliknij mnie</span></div>
<button data-action="dead" disabled class="dead">nic</button>
<button data-action="" class="empty">pusty</button>
<button data-action="this-action-name-is-far-too-long-to-be-sent-to-any-server-because-it-is-over-64" class="huge">x</button>
<button class="plain">bez akcji</button>)",
                                    "<style>.outer { width: 200dp; height: 30dp; } button { display: block; }</style>");
    CHECK(h.Show("f:form.rml", "f/form.rml"));
    // 2047 letters and then one that takes two bytes: it does not fit in 2048 and must not be cut in half
    auto* longField = rmlui_dynamic_cast<Rml::ElementFormControl*>(h.Find("f:form.rml", "#long"));
    CHECK(longField != nullptr);
    if (longField) longField->SetValue(std::string(2047, 'a') + "\xC5\x82" + "xx");
    CHECK(h.Click(".inner"));  // a click inside an element with data-action counts for it
    auto actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "outer");
    if (actions.size() == 1) {
        const Action& a = actions[0];
        CHECK(Value(a, "long") == std::string(2047, 'a'));
        CHECK(!Has(a, "off") && !Has(a, "no"));
        CHECK(Value(a, "yes") == "tak" && Value(a, "side") == "right" && Value(a, "pick") == "b");
        CHECK(Value(a, "story") == "raz\ndwa");
        CHECK(a.values.size() == 5);
    }
    // a disabled button, an empty name, a name too long, no name at all: none of them is an action
    CHECK(h.Click(".dead"));
    CHECK(h.Click(".empty"));
    CHECK(h.Click(".huge"));
    CHECK(h.Click(".plain"));
    CHECK(h.Actions().empty());
    // clicks that nobody takes do not pile up without end
    for (int i = 0; i < 200; i++) h.Click(".inner");
    CHECK(h.Actions().size() == 64);
    // a window that is hidden takes its waiting clicks with it
    CHECK(h.Click(".inner"));
    CHECK(h.ui.Hide("f:form.rml"));
    CHECK(h.Actions().empty());
}

void TestWindows() {
    Harness h;
    h.files["hud/hud.rml"] = Window("<p>zdrowie</p><button data-action=\"hud\">x</button>");
    h.files["menu/menu.rml"] = Window("<button data-action=\"menu\">menu</button>");
    h.files["menu/ask.rml"] = Window("<button data-action=\"ask\">na pewno?</button>");
    CHECK(h.ui.InputContext() == nullptr);
    CHECK(h.Show("menu:menu.rml", "menu/menu.rml"));
    CHECK(h.Show("hud:hud.rml", "hud/hud.rml", "{}", false));
    // a window that is not modal lies under the modal ones and gets no input
    CHECK(h.ui.Windows() == (std::vector<std::string>{"hud:hud.rml", "menu:menu.rml"}));
    CHECK(h.Show("menu:ask.rml", "menu/ask.rml"));
    CHECK(h.Click("button"));
    auto actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "ask");
    CHECK(h.Show("menu:menu.rml", "menu/menu.rml"));  // shown again: on top
    CHECK(h.ui.Windows() == (std::vector<std::string>{"hud:hud.rml", "menu:ask.rml", "menu:menu.rml"}));
    CHECK(h.Click("button"));
    actions = h.Actions();
    CHECK(actions.size() == 1 && actions[0].action == "menu");
    CHECK(h.ui.Hide("menu:menu.rml") && h.ui.Hide("menu:ask.rml"));
    CHECK(!h.ui.Hide("menu:ask.rml"));
    CHECK(h.ui.InputContext() == nullptr);
    CHECK(h.ui.Windows() == std::vector<std::string>{"hud:hud.rml"});
    h.ui.HideAll();
    CHECK(h.ui.Windows().empty());
    for (int i = 0; i < 32; i++) CHECK(h.Show("menu:" + std::to_string(i), "menu/menu.rml"));
    CHECK(!h.Show("menu:one-more", "menu/menu.rml"));
    h.ui.HideAll();
}

// ---------------------------------------------------------------- files

void TestFiles() {
    Harness h;
    h.files["res/ui/main.rml"] = Window(R"(<p class="styled">x</p><img src="icon.png" /><img src="../../../windows/win.ini.png" />
<img src="C:/secret.png" /><img src="http://example.com/a.png" /><img src="\\server\share\a.png" />)",
                                        R"(<link type="text/rcss" href="style.rcss" /><link type="text/rcss" href="C:/Windows/evil.rcss" />
<link type="text/rcss" href="../../../../evil.rcss" />)");
    h.files["res/ui/style.rcss"] = ".styled { width: 123px; }";
    h.files["res/ui/icon.png"] = "not really a picture";
    CHECK(!h.Show("res:ui/none.rml", "res/ui/none.rml"));
    CHECK(!h.Show("res:bad", "C:/Windows/system.rml"));
    CHECK(!h.Show("res:bad", "res/../ui/main.rml"));
    CHECK(!h.Show("res:bad", "res/ui/style.rcss"));
    CHECK(!h.Show("", "res/ui/main.rml"));
    CHECK(h.Show("res:ui/main.rml", "res/ui/main.rml"));
    h.ui.Update();
    h.ui.Render();
    CHECK(h.Find("res:ui/main.rml", ".styled")->GetBox().GetSize(Rml::BoxArea::Border).x == 123);
    // whatever a window names, only plain relative paths with the types of the interface ever reach the files
    for (const std::string& path : h.asked) {
        const bool plain = path.find(':') == std::string::npos && path.find("..") == std::string::npos && path.find('\\') == std::string::npos &&
                           !path.empty() && path[0] != '/';
        CHECK(plain);
        if (!plain) std::printf("  asked for: %s\n", path.c_str());
    }

    // a style that changed on the server is read again once the files are forgotten
    h.files["res/ui/style.rcss"] = ".styled { width: 321px; }";
    h.ui.ForgetCachedFiles();
    CHECK(h.Show("res:ui/main.rml", "res/ui/main.rml"));
    CHECK(h.Find("res:ui/main.rml", ".styled")->GetBox().GetSize(Rml::BoxArea::Border).x == 321);

    // a broken window does not take the interface down
    h.files["res/ui/broken.rml"] = "<rml><body><div><p>no end";
    h.Show("res:ui/broken.rml", "res/ui/broken.rml");
    h.files["res/ui/noise.rml"] = std::string("\x00\x01\xff<<<>>>\"", 10);
    h.Show("res:ui/noise.rml", "res/ui/noise.rml");
    h.ui.Update();
    h.ui.Render();
    CHECK(h.ui.Document("res:ui/main.rml") != nullptr);
}

// A font that comes with the server's files. Consolas stands in for it: every one of its letters is equally wide.
void TestFonts() {
    std::ifstream in("C:/Windows/Fonts/consola.ttf", std::ios::binary);
    const std::string consolas(std::istreambuf_iterator<char>(in), {});
    CHECK(!consolas.empty());
    Harness h;
    h.files["res/ui/mono.ttf"] = consolas;
    h.files["res/ui/broken.ttf"] = "this is not a font";
    h.files["res/ui/w.rml"] = Window("<span class=\"thin\">iiiiiiiiii</span><br/><span class=\"wide\">WWWWWWWWWW</span>",
                                     "<style>span { font-family: Consolas; }</style>");
    auto width = [&](const char* which) { return h.Find("res:w", which)->GetBox().GetSize(Rml::BoxArea::Content).x; };
    CHECK(h.Show("res:w", "res/ui/w.rml"));
    h.ui.Update();
    CHECK(!h.log.empty());  // the font is not there yet: RmlUi says so
    h.log.clear();
    h.ui.LoadFonts({"res/ui/mono.ttf", "res/ui/broken.ttf", "res/ui/w.rml", "res/ui/none.ttf"});
    CHECK(h.Logged().find("the font cannot be loaded: res/ui/broken.ttf") != std::string::npos);
    CHECK(h.Logged().find("mono.ttf") == std::string::npos);
    h.log.clear();
    CHECK(h.Show("res:w", "res/ui/w.rml"));
    h.ui.Update();
    CHECK(width(".thin") > 0 && std::fabs(width(".thin") - width(".wide")) < 0.5f);
    CHECK(h.log.empty());
    if (!h.log.empty()) std::printf("%s", h.Logged().c_str());
}

// The interface can be stopped and started again in one process.
void TestAgain() {
    for (int i = 0; i < 3; i++) {
        Harness h;
        h.AddResource("welcome");
        CHECK(h.Show("welcome:ui/welcome.rml", "welcome/ui/welcome.rml", R"({"name":"a","online":1,"clicks":0})"));
        h.ui.Render();
        h.ui.Stop();
        CHECK(h.ui.Windows().empty() && h.ui.Document("welcome:ui/welcome.rml") == nullptr);
        std::string error;
        CHECK(!h.ui.Show("welcome:ui/welcome.rml", "welcome/ui/welcome.rml", true, "{}", &error));
    }
}

#ifdef MDMP_TEST_DX12
void TestPictures() {
    // 2 x 1: half-transparent red and opaque green
    const unsigned char png[] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 2, 0, 0, 0, 1, 8, 6, 0, 0, 0,
                                 244, 34, 127, 138, 0, 0, 0, 17, 73, 68, 65, 84, 120, 218, 99, 248, 207, 192, 208, 192, 240, 159, 225,
                                 63, 0, 14, 125, 3, 126, 151, 25, 12, 222, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130};
    int width = 0, height = 0;
    std::vector<uint8_t> pixels;
    CHECK(mdmp::ui::DecodePicture(std::string(reinterpret_cast<const char*>(png), sizeof(png)), &width, &height, &pixels));
    CHECK(width == 2 && height == 1 && pixels.size() == 8);
    // the colours come multiplied by alpha, as RmlUi blends them
    if (pixels.size() == 8) CHECK(pixels == (std::vector<uint8_t>{128, 0, 0, 128, 0, 255, 0, 255}));
    CHECK(!mdmp::ui::DecodePicture("", &width, &height, &pixels));
    CHECK(!mdmp::ui::DecodePicture("not a picture at all", &width, &height, &pixels));
    CHECK(!mdmp::ui::DecodePicture(std::string(reinterpret_cast<const char*>(png), 40), &width, &height, &pixels));
}
#endif

}  // namespace

int main() {
    TestValidUtf8();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::pair<const char*, void (*)()> tests[] = {
        {"json", TestJson},       {"welcome", TestWelcome}, {"login", TestLogin},     {"data", TestData},
        {"new names", TestNewNames}, {"forms", TestForms},  {"submit", TestSubmit},   {"on top", TestOnTop},   {"roleplay", TestRoleplay}, {"economy", TestRoleplayEconomy},
        {"marks", TestMarks},
        {"windows", TestWindows}, {"files", TestFiles},
        {"fonts", TestFonts},     {"again", TestAgain},
#ifdef MDMP_TEST_DX12
        {"pictures", TestPictures},
#endif
    };
    for (const auto& [name, test] : tests) {
        std::printf("-- %s\n", name);
        test();
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
