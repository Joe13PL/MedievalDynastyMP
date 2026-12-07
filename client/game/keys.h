// The keys a server asked to hear about (shared/protocol.h, kKeys; Lua's bindKey), picked out of the messages of the
// game's window. The game gets every one of them as before: this only listens. Nothing of the game is touched here: the
// tests use it too.
//
// A key is reported once when it goes down (a held key repeating is not) and once when it goes up, also when the window
// loses the keyboard while it is held. While a window of the server takes the typing, only F1 to F12 are reported: the
// other keys are being typed into it.
#pragma once
#include <windows.h>

#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "../../shared/protocol.h"

namespace mdmp::game {

struct KeyEvent {
    std::string key;
    bool down;
};

// Windows' virtual key of a name from kKeys; 0 for any other name.
inline int VirtualKey(std::string_view name) {
    if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z') return name[0] - 'a' + 'A';
    if (name.size() == 1 && name[0] >= '0' && name[0] <= '9') return name[0];
    if (IsFunctionKey(name)) {
        int number = 0;
        for (const char c : name.substr(1)) number = number * 10 + (c - '0');
        return number >= 1 && number <= 12 ? VK_F1 + number - 1 : 0;
    }
    if (name == "mouse1") return VK_LBUTTON;
    if (name == "mouse2") return VK_RBUTTON;
    if (name.size() == 5 && name.substr(0, 4) == "num_" && name[4] >= '0' && name[4] <= '9') return VK_NUMPAD0 + (name[4] - '0');
    struct Named {
        std::string_view name;
        int key;
    };
    constexpr Named kNamed[] = {{"enter", VK_RETURN},   {"tab", VK_TAB},       {"space", VK_SPACE},   {"backspace", VK_BACK},
                                {"insert", VK_INSERT},  {"delete", VK_DELETE}, {"home", VK_HOME},     {"end", VK_END},
                                {"pgup", VK_PRIOR},     {"pgdn", VK_NEXT},     {"arrow_l", VK_LEFT},  {"arrow_u", VK_UP},
                                {"arrow_r", VK_RIGHT},  {"arrow_d", VK_DOWN}};
    for (const Named& one : kNamed)
        if (name == one.name) return one.key;
    return 0;
}

class KeyWatch {
public:
    // ---- from any thread ----
    // All the keys wanted now. A held key that is not wanted any more is forgotten without a release.
    void Set(const std::vector<std::string>& names) {
        std::lock_guard<std::mutex> lock(mutex_);
        wanted_.clear();
        for (const std::string& name : names)
            if (const int key = VirtualKey(name); key && IsKey(name)) wanted_[key] = name;
        for (auto it = held_.begin(); it != held_.end();) it = wanted_.count(it->first) ? std::next(it) : held_.erase(it);
        std::erase_if(events_, [this](const KeyEvent& e) { return !wanted_.count(VirtualKey(e.key)); });
    }
    // what happened since the last call, in order
    std::vector<KeyEvent> Take() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<KeyEvent> out;
        out.swap(events_);
        return out;
    }

    // ---- the game window's thread ----
    // windowsType: a window of the server takes the keyboard now.
    void OnMessage(unsigned message, unsigned long long wParam, long long lParam, bool windowsType) {
        int key = static_cast<int>(wParam);
        switch (message) {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK: {  // the buttons only while the game has the mouse: with a window it clicks the window
            key = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ? VK_LBUTTON : VK_RBUTTON;
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = wanted_.find(key);
            if (found == wanted_.end() || windowsType || held_.count(key)) return;
            if (Push({found->second, true})) held_.insert(*found);
            return;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP: {
            key = message == WM_LBUTTONUP ? VK_LBUTTON : VK_RBUTTON;
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = held_.find(key);
            if (found == held_.end()) return;
            Push({found->second, false});
            held_.erase(found);
            return;
        }
        case WM_KEYDOWN: {
            if (lParam & (1LL << 30)) return;  // held: Windows repeats it
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = wanted_.find(key);
            if (found == wanted_.end() || (windowsType && !IsFunctionKey(found->second)) || held_.count(key)) return;
            if (Push({found->second, true})) held_.insert(*found);
            return;
        }
        case WM_KEYUP:
        case WM_SYSKEYUP: {  // let go while Alt is held
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = held_.find(key);
            if (found == held_.end()) return;
            Push({found->second, false});
            held_.erase(found);
            return;
        }
        case WM_ACTIVATEAPP:
            if (wParam) return;
            [[fallthrough]];
        case WM_KILLFOCUS: {  // the releases will go to another window
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto& [held, name] : held_) Push({name, false});
            held_.clear();
            return;
        }
        default: return;
        }
    }

private:
    static constexpr size_t kMaxEvents = 64;  // nobody takes them: the oldest presses stay, new ones are dropped
    bool Push(KeyEvent event) {
        if (event.down && events_.size() >= kMaxEvents) return false;  // a release of a press that went out always goes
        events_.push_back(std::move(event));
        return true;
    }

    std::mutex mutex_;
    std::map<int, std::string> wanted_, held_;  // virtual key -> name
    std::vector<KeyEvent> events_;
};

}  // namespace mdmp::game
