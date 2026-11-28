// The server's windows on the game's frames: client/ui (RmlUi and its DirectX 12 renderer in host mode) painted through
// client/game/overlay.h.
//
// The network thread hands over what the server says; everything of RmlUi happens on the thread that shows the frames.
// The windows are drawn into a texture of their own and that is laid over the frame, whatever the frame's format.
#pragma once
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../ui/ui_runtime.h"
#include "keys.h"
#include "overlay.h"

struct HWND__;
using HWND = HWND__*;

namespace mdmp::game {

// The windows are laid out as on a screen 1080 pixels high, larger or smaller with the frame.
float UiScale(unsigned height);

class GameUi final : public Painter {
public:
    explicit GameUi(std::function<void(const std::string&)> log);
    ~GameUi();
    GameUi(const GameUi&) = delete;
    GameUi& operator=(const GameUi&) = delete;

    // ---- from any thread: applied before the next frame ----
    // the server's files: virtual path -> the file in the cache. Windows read nothing else.
    void SetFiles(std::map<std::string, std::filesystem::path> files);
    void Show(std::string doc, std::string path, bool modal, std::string data);
    void Hide(std::string doc);
    void HideAll();
    // A window of the client's own (client/game/own_windows.h) from this RML, not from a file of the server; `path` names
    // it. Shown even when the player hid the windows with F10.
    // underneath: under every other window, never taking input, and F10 stays as it was (the marks over places).
    void ShowOwn(std::string doc, std::string path, std::string rml, bool modal = true, std::string data = "{}",
                 bool underneath = false);
    void SetData(std::string doc, std::string data);
    // what was clicked since the last call, to be sent to the server
    std::vector<ui::Action> TakeActions();
    // The window with the problems of the server's windows (client/game/own_windows.h): problems are kept either way, and
    // forgotten when the server's files change.
    void ShowProblems(bool shown);
    // a problem noticed outside the windows, for that list
    void Problem(std::string line);
    // How far the mouse dragged over places no window covers since the last call, as degrees of a turn (a drag across
    // the whole width of the screen is a full turn): the creator's preview turns by it. 0 without a modal window.
    float TakeTurn();
    // The keys the server wants to hear about (client/game/keys.h), and what happened to them since the last call.
    void SetKeys(const std::vector<std::string>& keys);
    std::vector<KeyEvent> TakeKeys();
    // true while a window of the server takes the mouse and keyboard: then the game's character and camera should stay
    // still (client/game/player_control.h), whatever else may move them
    bool InputTaken() const;
    // frames that had a window on them
    unsigned long long Painted() const;
    // For tests: whether Windows shows a pointer of its own (then ours is not drawn). Set before the first frame.
    void SetSystemPointerProbe(std::function<bool()> shown);

    // ---- the game window's thread ----
    // While a modal window of the server is on the frames, input belongs to the windows: true = this message is not for
    // the game (*result is what the window procedure returns). Releases of keys and buttons always reach the game, so
    // that nothing stays held down in it. F10 gives the input back to the game and hides the windows until pressed again.
    bool OnWindowMessage(HWND window, unsigned message, unsigned long long wParam, long long lParam, long long* result);

    // ---- the thread that shows the frames ----
    bool Wanted() override;
    void Paint(const Frame& frame) override;
    void Forget() override;
    void Close() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mdmp::game
