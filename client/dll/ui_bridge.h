// Between the server and the windows on the game's frames (client/game/game_ui.h), on the network thread: the server's
// files, windows and wanted keys go to them, and what is clicked or pressed goes to the server. Without a server only
// the client's own window is left (client/game/own_windows.h).
#pragma once
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../core/client.h"
#include "../game/commands.h"
#include "../game/fields.h"
#include "../game/game_ui.h"
#include "../game/own_windows.h"
#include "../game/resources.h"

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
            serverKeys_ = std::set<std::string>(e.keys.begin(), e.keys.end());
            Watch();
            return true;
        }
        default: return false;
        }
    }

    // useTarget: the place of the world the interaction key is about now (0 = none); field: else the square of a field
    // it is about; resource: else the tree, plant or stone (on = false: none). While there is any, the key is watched
    // too, and pressing it asks the server for it.
    void UseTarget(uint32_t useTarget, const game::WorldFields::Target& field,
                   const game::WorldResources::Target& resource) {
        const bool before = Targeting();
        useTarget_ = useTarget;
        field_ = field;
        resource_ = resource;
        if (Targeting() != before) Watch();
    }

    // While the game places a building with its ghost, these keys are the placing's: R turns it, Enter puts it there,
    // Backspace gives it up. `pressed` hears of them; they do not go to the server unless it asked for them too.
    void SetPlacing(bool placing, std::function<void(const std::string& key)> pressed) {
        if (placing == placing_) return;
        placing_ = placing;
        pressed_ = std::move(pressed);
        Watch();
    }

    // While the server arms the character (cooldownMs: the least between two swings), the left mouse button swings what
    // is in its hand and the right one holds it up: `fight` hears it for the game (Attack, Guard; down or up) and the
    // server is told (Swing, Guard). A swing sooner than the cooldown is not made at all.
    void SetArmed(bool armed, uint32_t cooldownMs, std::function<void(game::Command::Kind, bool)> fight) {
        armed_ = armed;
        cooldownMs_ = cooldownMs;
        fight_ = std::move(fight);
        Watch();
    }

    // What was pressed and clicked since the last call. Neither the keys nor the values are logged: a window's values may
    // be a password.
    void Send(Client& client) {
        for (const auto& key : windows_.TakeKeys()) {
            if (client.Closed()) continue;
            if (placing_ && key.down && IsPlaceKey(key.key) && pressed_) pressed_(key.key);
            if (key.key == "mouse1" || key.key == "mouse2") Fight(client, key);
            if (key.down && key.key == kInteractKey && useTarget_) {
                log_("use of the place " + std::to_string(useTarget_));
                client.Interact(useTarget_);
            } else if (key.down && key.key == kInteractKey && field_.on) {
                log_("use of square " + std::to_string(field_.square) + " of field " + std::to_string(field_.field));
                client.UseField(field_.field, field_.square);
            } else if (key.down && key.key == kInteractKey && resource_.on) {
                log_("use of " + resource_.layer + " at " + std::to_string(static_cast<int>(resource_.x)) + " " +
                     std::to_string(static_cast<int>(resource_.y)));
                client.UseResource(resource_.layer, resource_.x, resource_.y, resource_.z);
            }
            // what the server did not ask for stays here
            if (serverKeys_.count(key.key)) client.Key(key.key, key.down);
        }
        for (const auto& action : windows_.TakeActions()) {
            log_("windows: " + action.doc + ": " + action.action);
            // the client's own window is there only without a server: until then even its name is the server's to use
            if (!client.Closed()) client.UiEvent(action.doc, action.action, action.values);
            else if (action.doc == game::kDisconnectedDoc && action.action == game::kQuitAction) closeGame_();
        }
    }

    // Without a server its windows mean nothing; `ownWindow`: say so over the whole screen.
    void ServerGone(bool ownWindow) {
        serverKeys_.clear();
        armed_ = attacking_ = guarding_ = false;
        useTarget_ = 0;
        field_ = {};
        resource_ = {};
        windows_.SetKeys({});
        windows_.ShowProblems(false);
        windows_.HideAll();
        if (ownWindow) windows_.ShowOwn(game::kDisconnectedDoc, game::kDisconnectedPath, game::kDisconnectedRml);
    }

private:
    static bool IsPlaceKey(const std::string& key) { return key == "r" || key == "enter" || key == "backspace"; }
    void Fight(Client& client, const game::KeyEvent& key) {
        const uint64_t now = GetTickCount64();
        if (key.key == "mouse1") {
            if (key.down && armed_ && !attacking_ && now - swungAt_ >= cooldownMs_) {
                attacking_ = true;
                swungAt_ = now;
                client.Swing();
                if (fight_) fight_(game::Command::Kind::Attack, true);
            } else if (!key.down && attacking_) {
                attacking_ = false;
                if (fight_) fight_(game::Command::Kind::Attack, false);
            }
        } else if (key.down != guarding_ && (armed_ || !key.down)) {
            guarding_ = key.down;
            client.Guard(guarding_);
            if (fight_) fight_(game::Command::Kind::Guard, guarding_);
        }
    }
    bool Targeting() const { return useTarget_ || field_.on || resource_.on; }
    void Watch() {
        std::set<std::string> watched = serverKeys_;
        if (placing_) watched.insert({"r", "enter", "backspace"});
        if (Targeting()) watched.insert(kInteractKey);
        if (armed_ || attacking_ || guarding_) watched.insert({"mouse1", "mouse2"});
        windows_.SetKeys(std::vector<std::string>(watched.begin(), watched.end()));
    }

    std::set<std::string> serverKeys_;
    bool armed_ = false, attacking_ = false, guarding_ = false;
    uint32_t cooldownMs_ = 0;
    uint64_t swungAt_ = 0;
    std::function<void(game::Command::Kind, bool)> fight_;
    bool placing_ = false;
    std::function<void(const std::string&)> pressed_;
    uint32_t useTarget_ = 0;
    game::WorldFields::Target field_;
    game::WorldResources::Target resource_;
    game::GameUi& windows_;
    std::function<void(const std::string&)> log_;
    std::function<void()> closeGame_;
};

}  // namespace mdmp
