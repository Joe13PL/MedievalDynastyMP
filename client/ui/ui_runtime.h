// The server's windows on top of RmlUi, without any graphics API: the caller gives the render interface. Used by the preview
// tool and the tests, and by the client in the game (client/game/game_ui.h).
//
// Every window the server shows is an RmlUi context of its own, with the data model "server" filled by the server's JSON.
// A click on an element with data-action="x", Enter in a one-line field inside an element with data-submit="x", or
// Escape with the focus inside an element with data-cancel="x" becomes an action that carries the values of the window's
// form fields.
// A window reads only the files the server listed. Not thread-safe: one thread calls everything, the one that draws.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Rml {
class Context;
class ElementDocument;
class RenderInterface;
class SystemInterface;
}  // namespace Rml

namespace mdmp::ui {

struct Action {
    std::string doc, action;
    std::vector<std::pair<std::string, std::string>> values;  // the window's form fields, by name
};

struct Settings {
    // The bytes of a file the server listed ("<resource>/<file>"); false for anything else. Windows get no other file.
    std::function<bool(const std::string& path, std::string* bytes)> read;
    std::function<void(const std::string& line)> log;  // problems RmlUi finds in a window, and our own
    Rml::SystemInterface* platform = nullptr;          // clock, clipboard, mouse cursor, input method; may be null
};

class Runtime {
public:
    Runtime();
    ~Runtime();  // Stop()
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    // One Runtime at a time in a process: RmlUi is global.
    bool Start(Rml::RenderInterface* render, Settings settings, std::string* error);
    void Stop();  // before the render interface is destroyed

    // Windows' Segoe UI: the font of a window that names no other. False when it cannot be loaded.
    bool LoadSystemFonts();
    // The .ttf and .otf files among these paths become available to a window's style by their family names.
    void LoadFonts(const std::vector<std::string>& paths);
    // For when files may have changed (a new file list): style sheets, templates and pictures are read again.
    void ForgetCachedFiles();

    // doc: the server's name of the window ("<resource>:<file>"). Showing it again replaces it, on top.
    // onTop: over every other window, and it never takes input (the client's list of problems). underneath: under every
    // other window, and it never takes input either (the client's marks over places of the world).
    bool Show(const std::string& doc, const std::string& path, bool modal, const std::string& data, std::string* error,
              bool onTop = false, bool underneath = false);
    bool Hide(const std::string& doc);
    void HideAll();
    // The keys given replace the window's, the others stay. A key the window did not have makes it load again, keeping what
    // is typed into it.
    bool SetData(const std::string& doc, const std::string& data, std::string* error);

    void Resize(int width, int height, float scale);  // pixels, and how many of them make one dp
    void Update();
    void Render();  // between the render interface's own begin and end of a frame

    // Input goes to the newest modal window only. Null when there is none: then the game keeps its input.
    Rml::Context* InputContext() const;
    bool TakeAction(Action* action);

    std::vector<std::string> Windows() const;  // in the order they are drawn: the last one is on top
    Rml::ElementDocument* Document(const std::string& doc) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mdmp::ui
