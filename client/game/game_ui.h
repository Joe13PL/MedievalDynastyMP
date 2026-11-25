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
#include "overlay.h"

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
    void SetData(std::string doc, std::string data);
    // what was clicked since the last call, to be sent to the server
    std::vector<ui::Action> TakeActions();
    // frames that had a window on them
    unsigned long long Painted() const;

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
