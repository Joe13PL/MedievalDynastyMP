// Between the server and the windows on the game's frames (client/game/game_ui.h), on the network thread: the server's
// files, windows and wanted keys go to them, and what is clicked or pressed goes to the server. Without a server only
// the client's own window is left (client/game/own_windows.h).
#pragma once
#include <filesystem>
#include <functional>
#include <map>
#include <string>

#include "../core/client.h"
#include "../game/game_ui.h"
#include "../game/own_windows.h"

namespace mdmp {

class UiBridge {
public:
    UiBridge(game::GameUi& windows, std::function<void(const std::string&)> log, std::function<void()> closeGame)
        : windows_(windows), log_(std::move(log)), closeGame_(std::move(closeGame)) {}

    // True when the event was one for the windows.
    bool Take(const ClientEvent& e, const Client& client) {
        switch (e.type) {
        case ClientEvent::Type::AssetsReady: {
            log_("interface files ready: " + std::to_string(client.Files().size()) + " files, " +
                 std::to_string(client.DownloadedBytes()) + " bytes downloaded");
            std::map<std::string, std::filesystem::path> files;
            for (const auto& [path, file] : client.Files())
                if (const auto where = client.AssetFile(path); !where.empty()) files[path] = where;
            windows_.SetFiles(std::move(files));
            return true;
        }
        case ClientEvent::Type::UiShow: windows_.Show(e.doc, e.path, e.modal, e.data); return true;
        case ClientEvent::Type::UiHide: windows_.Hide(e.doc); return true;
        case ClientEvent::Type::UiData: windows_.SetData(e.doc, e.data); return true;
        case ClientEvent::Type::Keys: {
            std::string list;
            for (const auto& key : e.keys) list += (list.empty() ? "" : ", ") + key;
            log_("keys the server wants to hear about: " + (list.empty() ? std::string("none") : list));
            windows_.SetKeys(e.keys);
            return true;
        }
        default: return false;
        }
    }

    // What was pressed and clicked since the last call. Neither the keys nor the values are logged: a window's values may
    // be a password.
    void Send(Client& client) {
        for (const auto& key : windows_.TakeKeys())
            if (!client.Closed()) client.Key(key.key, key.down);
        for (const auto& action : windows_.TakeActions()) {
            log_("windows: " + action.doc + ": " + action.action);
            // the client's own window is there only without a server: until then even its name is the server's to use
            if (!client.Closed()) client.UiEvent(action.doc, action.action, action.values);
            else if (action.doc == game::kDisconnectedDoc && action.action == game::kQuitAction) closeGame_();
        }
    }

    // Without a server its windows mean nothing; `ownWindow`: say so over the whole screen.
    void ServerGone(bool ownWindow) {
        windows_.SetKeys({});
        windows_.ShowProblems(false);
        windows_.HideAll();
        if (ownWindow) windows_.ShowOwn(game::kDisconnectedDoc, game::kDisconnectedPath, game::kDisconnectedRml);
    }

private:
    game::GameUi& windows_;
    std::function<void(const std::string&)> log_;
    std::function<void()> closeGame_;
};

}  // namespace mdmp
