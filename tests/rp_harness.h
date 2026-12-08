// What the tests of the Roleplay gamemode share: a server with the shipped resources, and clients that are the client's
// own core without a game. Included by one source file each, into a program of its own.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../server/db/database.h"
#include "../server/scripting/lua_host.h"
#include "../server/server.h"
#include "server_db.h"

namespace fs = std::filesystem;
using Type = mdmp::ClientEvent::Type;
using mdmp::ClientEvent;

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

std::vector<std::string> g_log;
int Count(const std::string& part) {
    int n = 0;
    for (const auto& line : g_log)
        if (line.find(part) != std::string::npos) n++;
    return n;
}

fs::path g_root;

// Passwords of test accounts, the ones test_ui types into the login window.
const char* const kPassword = "tajne hasło 1";

const std::string kLogin = "rp_auth:ui/login.rml";
const std::string kCharacters = "rp_characters:ui/characters.rml";
const std::string kLook = "rp_characters:ui/look.rml";
const std::string kHud = "rp_ui:ui/hud.rml";
const std::string kWork = "rp_ui:ui/work.rml";  // the bar of a work that takes its time
const std::string kChat = "rp_chat:ui/chat.rml";
const std::string kInput = "rp_chat:ui/input.rml";
const std::string kNeeds = "rp_needs:ui/needs.rml";
const std::string kDeath = "rp_needs:ui/death.rml";
const std::string kBag = "rp_inventory:ui/inventory.rml";
const std::string kBar = "rp_inventory:ui/quick.rml";  // the quick slots

struct Player {
    mdmp::Client client;
    std::vector<ClientEvent> events;
    mdmp::MoveState at;
    bool placed = false;  // a test has said where the character is (Move)
    int corrections = 0;
    std::map<uint32_t, mdmp::WorldPlace> places;  // of the world, as the client has been told of them
    std::vector<mdmp::ResourceKind> kinds;        // of the game's resources it may use, as told last
    std::set<mdmp::ResourceRef> gone;             // what is out of its world
    std::set<mdmp::ResourceRef> fell;             // of those, the ones it saw falling
    std::map<uint32_t, mdmp::Building> buildings;  // in its world, as told
    std::map<uint32_t, mdmp::Field> fields;        // ... and its fields
    explicit Player(const std::string& name) : client(g_root / "clients" / name / "cache", g_root / "clients" / name / "known.txt") {}
    void Drain() {
        client.Poll(0);
        ClientEvent e;
        while (client.NextEvent(&e)) {
            if (e.type == Type::Policy) client.AckPolicy(e.number);
            if (e.type == Type::EnterWorld) {
                // until a test says where the character is, it stands where it is put, as the game's does
                if (!placed && e.place.hasPlace) {
                    at.x = e.place.x;
                    at.y = e.place.y;
                    at.z = e.place.z;
                    at.yaw = e.place.yaw;
                }
                client.Spawned(e.number);  // a client with no world is there at once
            }
            if (e.type == Type::ObjectAdd) places[e.object.id] = e.object;
            if (e.type == Type::ObjectRemove) places.erase(e.object.id);
            if (e.type == Type::ResourceKinds) kinds = e.kinds;
            if (e.type == Type::Buildings) {
                if (e.buildingOp == mdmp::BuildingOp::Reset) buildings.clear();
                for (const mdmp::Building& one : e.buildings)
                    if (e.buildingOp == mdmp::BuildingOp::Remove) buildings.erase(one.id);
                    else buildings[one.id] = one;
            }
            if (e.type == Type::Fields) {
                if (e.buildingOp == mdmp::BuildingOp::Reset) fields.clear();
                for (const mdmp::Field& one : e.fields)
                    if (e.buildingOp == mdmp::BuildingOp::Remove) fields.erase(one.id);
                    else fields[one.id] = one;
            }
            if (e.type == Type::Resources) {
                if (e.resourceOp == mdmp::ResourceOp::Reset) gone.clear(), fell.clear();
                for (const mdmp::ResourceRef& thing : e.things) {
                    if (e.resourceOp == mdmp::ResourceOp::Restore) gone.erase(thing), fell.erase(thing);
                    else gone.insert(thing);
                    if (e.resourceOp == mdmp::ResourceOp::Fell) fell.insert(thing);
                }
            }
            if (e.type == Type::Correct) {  // and back where it was, as the game's character would be
                corrections++;
                at.x = e.place.x;
                at.y = e.place.y;
                at.z = e.place.z;
                client.Corrected(e.number);
            }
            events.push_back(std::move(e));
        }
    }
    // the latest event of this type about this window
    const ClientEvent* Last(Type type, const std::string& doc = "") const {
        for (size_t i = events.size(); i-- > 0;)
            if (events[i].type == type && (doc.empty() || events[i].doc == doc)) return &events[i];
        return nullptr;
    }
    // the window as the client holds it now: the data it was last shown or given, or "(closed)"
    std::string Window(const std::string& doc) const {
        for (size_t i = events.size(); i-- > 0;) {
            const ClientEvent& e = events[i];
            if (e.doc != doc) continue;
            if (e.type == Type::UiHide) return "(closed)";
            if (e.type == Type::UiShow || e.type == Type::UiData) return e.data;
        }
        return "(closed)";
    }
    bool Open(const std::string& doc) const { return Window(doc) != "(closed)"; }
    // whether the window holds this now. setUIData gives only the keys it names and the client keeps the others, so a
    // later {"time": ...} does not take the name away: the keys are put together here as the client does.
    bool Shows(const std::string& doc, const std::string& part) const {
        size_t from = 0;  // the last showing, or what is left when the events were cleared after it
        bool any = false;
        for (size_t i = events.size(); i-- > 0;) {
            const ClientEvent& e = events[i];
            if (e.doc != doc) continue;
            if (e.type == Type::UiHide) return false;
            any = any || e.type == Type::UiShow || e.type == Type::UiData;
            if (e.type == Type::UiShow) {
                from = i;
                break;
            }
        }
        if (!any) return false;
        std::map<std::string, std::string> keys;  // "\"key\"" -> its whole value, as written
        for (size_t i = from; i < events.size(); i++)
            if (events[i].doc == doc && (events[i].type == Type::UiShow || events[i].type == Type::UiData))
                for (auto& [key, value] : TopKeys(events[i].data)) keys[key] = value;
        if (keys.empty()) return Window(doc).find(part) != std::string::npos;  // not an object: as it came
        std::string merged;
        for (const auto& [key, value] : keys) merged += key + ":" + value + ",";
        return merged.find(part) != std::string::npos;
    }
    // the keys of a JSON object and their values as written ({"a":1,"b":{"c":2}} -> "\"a\"" "1", "\"b\"" "{\"c\":2}")
    static std::vector<std::pair<std::string, std::string>> TopKeys(const std::string& json) {
        std::vector<std::pair<std::string, std::string>> out;
        size_t i = json.find('{');
        if (i == std::string::npos) return out;
        auto skipString = [&json](size_t at) {  // at the opening quote; returns past the closing one
            for (at++; at < json.size(); at++) {
                if (json[at] == '\\') at++;
                else if (json[at] == '"') return at + 1;
            }
            return at;
        };
        i++;
        while (i < json.size()) {
            while (i < json.size() && (json[i] == ' ' || json[i] == ',' || json[i] == '\n')) i++;
            if (i >= json.size() || json[i] != '"') break;
            const size_t keyEnd = skipString(i);
            std::string key = json.substr(i, keyEnd - i);
            i = json.find(':', keyEnd);
            if (i == std::string::npos) break;
            const size_t start = ++i;
            int depth = 0;
            while (i < json.size()) {
                const char c = json[i];
                if (c == '"') {
                    i = skipString(i);
                    continue;
                }
                if (c == '{' || c == '[') depth++;
                else if (c == '}' || c == ']') {
                    if (depth == 0) break;
                    depth--;
                } else if (c == ',' && depth == 0) break;
                i++;
            }
            out.emplace_back(std::move(key), json.substr(start, i - start));
            if (i < json.size() && json[i] == '}') break;
        }
        return out;
    }
    // whether any chat line the player was ever shown holds this
    bool Heard(const std::string& part) const {
        for (const ClientEvent& e : events)
            if (e.doc == kChat && e.data.find(part) != std::string::npos) return true;
        return false;
    }
    // whether the server keeps the character where it stands, as the client was told last
    bool Frozen() const {
        const ClientEvent* e = Last(Type::Frozen);
        return e && e->frozen;
    }
    // ... and works with the tool in its hand while it stands
    bool Swinging() const {
        const ClientEvent* e = Last(Type::Frozen);
        return e && e->swing;
    }
    // what the server said the character's own hand holds, last; "" = nothing
    std::string Hand() const {
        const ClientEvent* e = Last(Type::Hand);
        return e ? e->text : std::string();
    }
    // what the server said the character's own shoulder carries, last: "" = nothing; the count in `*count`
    std::string Carry(int* count = nullptr) const {
        const ClientEvent* e = Last(Type::Carry);
        if (count) *count = e ? static_cast<int>(e->number) : 0;
        return e ? e->text : std::string();
    }
    bool Wants(const std::string& key) const {
        const ClientEvent* e = Last(Type::Keys);
        return e && std::find(e->keys.begin(), e->keys.end(), key) != e->keys.end();
    }
    void Move(float x, float y, float z, float yaw) {
        placed = true;
        at = {};
        at.x = x;
        at.y = y;
        at.z = z;
        at.yaw = yaw;
    }
};

struct World {
    mdmp::Server server{[](const std::string& s) { g_log.push_back(s); }};
    std::unique_ptr<mdmp::LuaHost> lua;
    std::vector<Player*> players;
    uint32_t ahead = 0;  // timers can be driven ahead without waiting
    uint32_t moved = 0;
    explicit World(const char* movement = "off", std::map<std::string, std::string> settings = {}) {
        mdmp::ServerConfig config;
        config.port = 0;
        config.bind = "127.0.0.1";
        config.identity = "";
        config.map = "valley";
        config.accounts = (g_root / "core.db").string();
        const auto& db = mdmp::testdb::TestServer();
        if (db.wanted) config.accountsServer = db.accounts;
        std::string error;
        CHECK(server.Start(config, &error));
        if (!error.empty()) std::printf("  %s\n", error.c_str());
        mdmp::LuaOptions options;
        options.dataDirectory = (g_root / "data").string();
        if (db.wanted) options.databaseServer = db.game;
        options.settings["rp_policy.movement"] = movement;  // off where players are put anywhere (test_movement)
        options.settings["rp_chat.floodMessages"] = "0";
        for (const auto& [name, value] : settings) options.settings[name] = value;
        options.settings["rp_characters.saveSeconds"] = "5";
        lua = std::make_unique<mdmp::LuaHost>(server, [](const std::string& s) { g_log.push_back(s); }, options);
        lua->StartAll((fs::path(MDMP_SOURCE_DIR) / "server" / "resources").string());
    }
    // the clients of this world are let go of: they can join the next one
    ~World() {
        lua->StopAll();
        server.Poll(0);
        server.Stop();
        for (Player* p : players) p->client.Disconnect();
    }
    void Step() {
        server.Poll(1);
        lua->Tick(enet_time_get() + ahead);
        const bool move = enet_time_get() - moved >= 40;
        if (move) moved = enet_time_get();
        for (Player* p : players) {
            p->Drain();
            // as a client in the game: where the character is, while it is in the world
            if (move && p->client.Joined()) p->client.Move(p->at, enet_time_get());
        }
    }
    bool Until(const std::function<bool()>& done, uint32_t ms = 8000) {
        const uint32_t start = enet_time_get();
        while (enet_time_get() - start < ms) {
            Step();
            if (done()) return true;
        }
        return false;
    }
    void For(uint32_t ms) {
        Until([] { return false; }, ms);
    }
    // timers see this much time pass
    void Advance(uint32_t ms) {
        for (uint32_t done = 0; done < ms; done += 500) {
            ahead += 500;
            For(60);
        }
    }
    bool Join(Player& p, const std::string& nick) {
        std::string error;
        p.events.clear();
        players.push_back(&p);
        return p.client.Connect("127.0.0.1", server.Port(), nick, &error) &&
               Until([&] { return p.client.Joined() || p.client.Closed(); }) && p.client.Joined();
    }
    void Leave(Player& p) {
        p.client.Disconnect();
        players.erase(std::remove(players.begin(), players.end(), &p), players.end());
        const size_t before = server.Players().size();
        CHECK(Until([&] { return server.Players().size() < before; }, 20000));
    }
    const mdmp::Player* Named(const std::string& nick) {
        for (auto id : server.Players())
            if (server.Get(id)->name == nick) return server.Get(id);
        return nullptr;
    }
};

// Logs in or registers through the window, as clicking its buttons does.
bool Account(World& w, Player& p, const std::string& action, const std::string& account) {
    if (!w.Until([&] { return p.Open(kLogin); })) return false;
    p.client.UiEvent(kLogin, action, {{"name", account}, {"password", kPassword}});
    return w.Until([&] { return p.Open(kCharacters) && !p.Open(kLogin); });
}

// After a character is made, the window with its look comes; "Gotowe" keeps it and brings the list back.
bool Dressed(World& w, Player& p) {
    if (!w.Until([&] { return p.Open(kLook); })) return false;
    p.client.UiEvent(kLook, "done");
    return w.Until([&] { return !p.Open(kLook) && p.Open(kCharacters); });
}

// The line to type in, opened with T and sent with Enter.
bool Chat(World& w, Player& p, const std::string& text) {
    p.client.Key("t", true);
    p.client.Key("t", false);
    if (!w.Until([&] { return p.Open(kInput); })) return false;
    p.client.UiEvent(kInput, "send", {{"text", text}});
    return w.Until([&] { return !p.Open(kInput); });
}

// A name of the window's own data in one message: not a name inside one of its lists. The text of its value, or "".
std::string TopValue(const std::string& data, const std::string& name) {
    const std::string key = "\"" + name + "\":";
    int depth = 0;
    bool text = false;
    size_t from = std::string::npos;
    for (size_t i = 0; i < data.size(); i++) {
        const char c = data[i];
        if (text) {
            if (c == '\\') i++;
            else if (c == '"') text = false;
            continue;
        }
        if (from == std::string::npos && depth == 1 && data.compare(i, key.size(), key) == 0) {
            from = i + key.size();
            i = from - 1;
            continue;
        }
        if (from != std::string::npos && depth == 1 && (c == ',' || c == '}')) return data.substr(from, i - from);
        if (c == '"') text = true;
        else if (c == '{' || c == '[') depth++;
        else if (c == '}' || c == ']') depth--;
    }
    return "";
}
// The value of `name` in one object of a list: {"amount":3,"id":"1",...}.
std::string Part(const std::string& object, const std::string& name) {
    const size_t at = object.find("\"" + name + "\":");
    if (at == std::string::npos) return "";
    size_t from = at + name.size() + 3;
    if (object[from] == '"') return object.substr(from + 1, object.find('"', from + 1) - from - 1);
    return object.substr(from, object.find_first_of(",}", from) - from);
}
void Press(Player& p, const char* key) {
    p.client.Key(key, true);
    p.client.Key(key, false);
}
}  // namespace
