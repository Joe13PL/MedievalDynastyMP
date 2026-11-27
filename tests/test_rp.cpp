// The Roleplay gamemode (server/resources/rp and its parts), as shipped, from a new account to the world: logging in,
// characters, the HUD and the chat between two players, positions that outlive a restart of the server, and parts that
// are restarted while players are in the world. The clients are the client's own core, without a game.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../server/db/database.h"
#include "../server/scripting/lua_host.h"
#include "../server/server.h"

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
const std::string kHud = "rp_ui:ui/hud.rml";
const std::string kChat = "rp_chat:ui/chat.rml";
const std::string kInput = "rp_chat:ui/input.rml";
const std::string kNeeds = "rp_needs:ui/needs.rml";
const std::string kDeath = "rp_needs:ui/death.rml";
const std::string kBag = "rp_inventory:ui/inventory.rml";

struct Player {
    mdmp::Client client;
    std::vector<ClientEvent> events;
    mdmp::MoveState at;
    int corrections = 0;
    std::map<uint32_t, mdmp::WorldPlace> places;  // of the world, as the client has been told of them
    explicit Player(const std::string& name) : client(g_root / "clients" / name / "cache", g_root / "clients" / name / "known.txt") {}
    void Drain() {
        client.Poll(0);
        ClientEvent e;
        while (client.NextEvent(&e)) {
            if (e.type == Type::Policy) client.AckPolicy(e.number);
            if (e.type == Type::EnterWorld) client.Spawned(e.number);  // a client with no world is there at once
            if (e.type == Type::ObjectAdd) places[e.object.id] = e.object;
            if (e.type == Type::ObjectRemove) places.erase(e.object.id);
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
    bool Shows(const std::string& doc, const std::string& part) const { return Window(doc).find(part) != std::string::npos; }
    // whether any chat line the player was ever shown holds this
    bool Heard(const std::string& part) const {
        for (const ClientEvent& e : events)
            if (e.doc == kChat && e.data.find(part) != std::string::npos) return true;
        return false;
    }
    bool Wants(const std::string& key) const {
        const ClientEvent* e = Last(Type::Keys);
        return e && std::find(e->keys.begin(), e->keys.end(), key) != e->keys.end();
    }
    void Move(float x, float y, float z, float yaw) {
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
        std::string error;
        CHECK(server.Start(config, &error));
        mdmp::LuaOptions options;
        options.dataDirectory = (g_root / "data").string();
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

// The line to type in, opened with T and sent with Enter.
bool Chat(World& w, Player& p, const std::string& text) {
    p.client.Key("t", true);
    p.client.Key("t", false);
    if (!w.Until([&] { return p.Open(kInput); })) return false;
    p.client.UiEvent(kInput, "send", {{"text", text}});
    return w.Until([&] { return !p.Open(kInput); });
}

struct Row {
    std::string name;
    double x = 0, y = 0, z = 0, yaw = 0;
    bool placed = false;
};
// What is in the database now, read beside the running server.
Row Stored(const std::string& name) {
    mdmp::db::Database database;
    std::string error;
    Row row;
    if (!database.Open((g_root / "data" / "game.db").string(), {}, &error)) return row;
    const auto result = database.Run({"SELECT name, x, y, z, yaw FROM rp_characters WHERE name = ?", {mdmp::db::Value::Of(name)}});
    if (!result.ok || result.rows.empty()) return row;
    const auto& values = result.rows[0];
    row.name = values[0].text;
    row.placed = values[1].type != mdmp::db::Value::Type::Null;
    row.x = values[1].real;
    row.y = values[2].real;
    row.z = values[3].real;
    row.yaw = values[4].real;
    return row;
}

bool At(const ClientEvent* entry, float x, float y, float z, float yaw) {
    return entry && entry->place.hasPlace && std::fabs(entry->place.x - x) < 0.01f && std::fabs(entry->place.y - y) < 0.01f &&
           std::fabs(entry->place.z - z) < 0.01f && std::fabs(entry->place.yaw - yaw) < 0.01f;
}

// ---- from nothing to the world, with a second player ----
void TestTheWay() {
    World w;
    CHECK(w.lua->Gamemode() == "rp");
    Player anna("anna"), borys("borys");

    // ---- logging in ----
    CHECK(w.Join(anna, "Gracz1"));
    CHECK(w.Until([&] { return anna.Open(kLogin); }));
    CHECK(anna.Last(Type::Policy) && anna.Last(Type::Policy)->features == std::vector<std::string>{"sprint"});
    w.For(200);
    CHECK(!anna.Last(Type::EnterWorld) && !anna.Open(kCharacters));
    anna.client.UiEvent(kLogin, "login", {{"name", "Jagna"}, {"password", kPassword}});
    CHECK(w.Until([&] { return anna.Shows(kLogin, "Zła nazwa konta albo hasło."); }));
    anna.client.UiEvent(kLogin, "register", {{"name", "Jagna"}, {"password", "krótk"}});
    CHECK(w.Until([&] { return anna.Shows(kLogin, "za krótkie"); }));
    CHECK(Account(w, anna, "register", "Jagna"));
    CHECK(anna.Shows(kCharacters, "\"canCreate\":true") && anna.Shows(kCharacters, "\"name1\":\"\""));

    // ---- a character ----
    auto make = [&](Player& p, const char* first, const char* last) {
        p.client.UiEvent(kCharacters, "create", {{"firstname", first}, {"lastname", last}});
    };
    const std::pair<const char*, const char*> bad[] = {
        {"J4n", "Kowalski"}, {"Jan", "K"}, {"Jan", ""}, {"Jan Maria", "Kowalski"}, {"<b>", "x"},
        {"Abcdefghijklmnopq", "Kowalski"}, {"Jan\xff", "Kowalski"}};
    for (const auto& [first, last] : bad) {
        anna.events.erase(std::remove_if(anna.events.begin(), anna.events.end(),
                                         [](const ClientEvent& e) { return e.type == Type::UiData; }),
                          anna.events.end());
        make(anna, first, last);
        CHECK(w.Until([&] { return anna.Shows(kCharacters, "po 2–16 liter"); }));
    }
    CHECK(Stored("Jan Kowalski").name.empty());
    make(anna, "  jan ", "KOWALSKI");
    CHECK(w.Until([&] { return anna.Shows(kCharacters, "\"name1\":\"Jan Kowalski\""); }));
    anna.client.UiEvent(kCharacters, "pick2");  // nothing in that place
    w.For(200);
    CHECK(!anna.Last(Type::EnterWorld) && anna.Open(kCharacters));
    anna.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return anna.Open(kHud) && anna.Open(kChat); }));
    // a new character starts at the gamemode's place on this map
    CHECK(At(anna.Last(Type::EnterWorld), 39419, 12047, 6796, -60) && anna.Last(Type::EnterWorld)->place.map == "valley");
    CHECK(!anna.Open(kCharacters));
    CHECK(anna.Shows(kHud, "Jan Kowalski") && anna.Heard("Witaj, Jan Kowalski."));
    CHECK(w.Until([&] { return anna.Wants("t"); }));
    anna.Move(1000, 2000, 300, 90);

    // ---- a second player ----
    CHECK(w.Join(borys, "Gracz2"));
    CHECK(Account(w, borys, "register", "Borys"));
    make(borys, "jan", "kowalski");  // taken, whatever the capitals
    CHECK(w.Until([&] { return borys.Shows(kCharacters, "Taka postać już istnieje."); }));
    make(borys, "żANNA", "łĘCKA");
    CHECK(w.Until([&] { return borys.Shows(kCharacters, "\"name1\":\"Żanna Łęcka\""); }));
    borys.client.UiEvent(kCharacters, "pick1");
    borys.Move(1500, 2000, 300, 0);
    CHECK(w.Until([&] { return borys.Open(kHud) && borys.Wants("t"); }));
    CHECK(w.Until([&] { return anna.Heard("Żanna Łęcka wchodzi do świata.") && anna.Shows(kHud, "\"online\":2"); }));
    CHECK(!borys.Heard("Żanna Łęcka wchodzi do świata."));

    // ---- the chat ----
    w.For(200);
    CHECK(Chat(w, anna, "Cześć, Żanno!"));
    CHECK(w.Until([&] { return borys.Heard("Jan Kowalski mówi: Cześć, Żanno!"); }));
    CHECK(anna.Heard("Jan Kowalski mówi: Cześć, Żanno!"));
    // Escape closes the line and sends nothing
    anna.client.Key("t", true);
    anna.client.Key("t", false);
    CHECK(w.Until([&] { return anna.Open(kInput); }));
    CHECK(anna.Last(Type::UiShow, kInput)->modal && !anna.Last(Type::UiShow, kChat)->modal &&
          !anna.Last(Type::UiShow, kHud)->modal);
    anna.client.UiEvent(kInput, "close", {{"text", "nie wysyłaj"}});
    CHECK(w.Until([&] { return !anna.Open(kInput); }));
    CHECK(Chat(w, anna, "   "));
    CHECK(!borys.Heard("nie wysyłaj") && !borys.Heard("mówi: \""));
    // text is text
    CHECK(Chat(w, anna, "<button data-action='x'>{{ lines.size }}</button>\n\tkoniec"));
    CHECK(w.Until([&] { return borys.Heard("mówi: <button data-action='x'>{{ lines.size }}</button>  koniec"); }));
    CHECK(Chat(w, anna, std::string(300, 'a')));
    CHECK(w.Until([&] { return borys.Heard("mówi: " + std::string(200, 'a') + "\""); }));
    CHECK(!borys.Heard(std::string(201, 'a')));
    std::string polish;
    for (int i = 0; i < 250; i++) polish += "ż";
    CHECK(Chat(w, anna, polish));
    CHECK(w.Until([&] { return borys.Heard("mówi: " + polish.substr(0, 400) + "\""); }));  // 200 letters of 2 bytes

    // ---- ranges: 40 m apart ----
    borys.Move(5000, 2000, 300, 0);
    w.For(300);
    CHECK(Chat(w, anna, "tego nie słychać"));
    CHECK(Chat(w, anna, "/k pomocy"));
    CHECK(w.Until([&] { return borys.Heard("Jan Kowalski krzyczy: pomocy"); }));
    CHECK(anna.Heard("mówi: tego nie słychać") && !borys.Heard("tego nie słychać"));
    CHECK(Chat(w, anna, "/me macha ręką"));
    CHECK(Chat(w, anna, "/o wszyscy słyszą"));
    CHECK(w.Until([&] { return borys.Heard("(( OOC Jan Kowalski: wszyscy słyszą ))"); }));
    CHECK(anna.Heard("* Jan Kowalski macha ręką") && !borys.Heard("macha ręką"));
    // 5 m: not a whisper
    borys.Move(1500, 2000, 300, 0);
    w.For(300);
    CHECK(Chat(w, anna, "/sz sekret"));
    CHECK(Chat(w, anna, "/do Wiatr szumi."));
    CHECK(Chat(w, anna, "/b zaraz wracam"));
    CHECK(w.Until([&] { return borys.Heard("(( Jan Kowalski: zaraz wracam ))"); }));
    CHECK(borys.Heard("* Wiatr szumi. (( Jan Kowalski ))") && !borys.Heard("sekret"));
    borys.Move(1100, 2000, 300, 0);
    w.For(300);
    CHECK(Chat(w, anna, "/sz drugi sekret"));
    CHECK(w.Until([&] { return borys.Heard("Jan Kowalski szepcze: drugi sekret"); }));
    // more words than a command line used to take
    std::string words;
    for (int i = 0; i < 60; i++) words += "ab ";
    CHECK(Chat(w, anna, "/me " + words));
    CHECK(w.Until([&] { return borys.Heard("* Jan Kowalski " + words.substr(0, words.size() - 1) + "\""); }));
    CHECK(Chat(w, anna, "/pomoc"));
    CHECK(Chat(w, anna, "/gracze"));
    CHECK(Chat(w, anna, "/nie-ma"));
    CHECK(Chat(w, anna, "/me"));
    CHECK(w.Until([&] { return anna.Heard("Użycie: /me czynność"); }));
    const mdmp::Player* a = w.Named("Gracz1");
    const mdmp::Player* b = w.Named("Gracz2");
    CHECK(a && b);
    if (a && b)
        CHECK(anna.Heard("W świecie: Jan Kowalski (" + std::to_string(a->wireId) + "), Żanna Łęcka (" +
                         std::to_string(b->wireId) + ")"));
    CHECK(anna.Heard("/sz tekst — szept") && anna.Heard("Nie ma takiej komendy. /pomoc"));
    CHECK(!borys.Heard("Nie ma takiej komendy") && !borys.Heard("W świecie:"));
    // flood: with a limit of 3, the fourth message in a row does not go out
    std::string why;
    CHECK(w.lua->SetSetting("rp_chat.floodMessages", "3", &why));
    for (const char* line : {"raz", "dwa", "trzy", "cztery"}) CHECK(Chat(w, borys, line));
    CHECK(w.Until([&] { return borys.Heard("Zwolnij trochę."); }));
    CHECK(anna.Heard("mówi: trzy") && !anna.Heard("mówi: cztery"));
    CHECK(w.lua->SetSetting("rp_chat.floodMessages", "0", &why));

    // ---- the rules follow the setting ----
    CHECK(w.lua->SetSetting("rp_policy.features", "sprint hud", &why));
    CHECK(w.Until([&] { return anna.Last(Type::Policy)->features == (std::vector<std::string>{"hud", "sprint"}); }));
    CHECK(w.lua->SetSetting("rp_policy.features", "sprint", &why));
    CHECK(w.Until([&] { return anna.Last(Type::Policy)->features == std::vector<std::string>{"sprint"}; }));

    // ---- where they are is saved while they play ----
    anna.Move(1200, 2100, 310, 45);
    w.Advance(6000);
    CHECK(w.Until([&] { return Stored("Jan Kowalski").x == 1200; }));
    const Row saved = Stored("Jan Kowalski");
    CHECK(saved.placed && saved.y == 2100 && saved.z == 310 && saved.yaw == 45);

    // ---- parts restarted while everybody plays ----
    const int entries = Count("[enter] ");
    anna.events.clear();
    borys.events.clear();
    CHECK(w.lua->RestartResource("rp_chat"));
    CHECK(w.Until([&] { return anna.Open(kChat) && borys.Open(kChat) && anna.Wants("t"); }));
    CHECK(!anna.Heard("wchodzi do świata"));
    CHECK(Chat(w, borys, "jestem"));
    CHECK(w.Until([&] { return anna.Heard("Żanna Łęcka mówi: jestem"); }));
    anna.events.clear();
    borys.events.clear();
    CHECK(w.lua->RestartResource("rp_characters"));  // the gamemode and the parts that need it restart too
    CHECK(w.lua->Gamemode() == "rp");
    CHECK(w.Until([&] { return anna.Shows(kHud, "Jan Kowalski") && borys.Shows(kHud, "Żanna Łęcka") && anna.Wants("t"); }));
    CHECK(!anna.Open(kCharacters) && !anna.Open(kLogin) && Count("[enter] ") == entries);
    CHECK(Chat(w, anna, "nadal tu jestem"));
    CHECK(w.Until([&] { return borys.Heard("Jan Kowalski mówi: nadal tu jestem"); }));
    CHECK(w.players.size() == 2 && w.Named("Gracz1") && w.Named("Gracz2"));

    // ---- one account, one player ----
    Player thief("thief");
    CHECK(w.Join(thief, "Gracz3"));
    CHECK(w.Until([&] { return thief.Open(kLogin); }));
    thief.client.UiEvent(kLogin, "login", {{"name", "jagna"}, {"password", kPassword}});
    CHECK(w.Until([&] { return thief.Shows(kLogin, "Ktoś jest już na tym koncie."); }));
    // somebody without a character is not in the chat
    CHECK(!thief.Open(kChat) && !thief.Wants("t") && !thief.Open(kHud));
    CHECK(Chat(w, anna, "bez obcych"));
    w.For(200);
    CHECK(!thief.Heard("bez obcych"));
    w.Leave(thief);

    // ---- leaving by the game's menu: the last place seen in the world is the one kept ----
    anna.Move(5000, -3000, 700, 135);
    w.For(900);
    anna.at.flags = mdmp::kMoveNotInWorld;  // the game is in its menu now
    w.For(300);
    w.Leave(anna);
    CHECK(w.Until([&] { return Stored("Jan Kowalski").x == 5000; }));
    CHECK(Stored("Jan Kowalski").y == -3000 && Stored("Jan Kowalski").yaw == 135);
    CHECK(w.Until([&] { return borys.Heard("Jan Kowalski opuszcza świat.") && borys.Shows(kHud, "\"online\":1"); }));

    // Żanna is in the world when the server stops
    borys.Move(123, 456, 789, 10);
    w.For(900);
    CHECK(w.lua->Errors() == 0);
    CHECK(Count(kPassword) == 0 && Count("krótk") == 0);
}

// ---- after a restart of the server ----
void TestAfterRestart() {
    CHECK(Stored("Żanna Łęcka").x == 123 && Stored("Żanna Łęcka").yaw == 10);  // saved while the server stopped
    World w;
    Player anna("anna"), borys("borys");
    CHECK(w.Join(anna, "Gracz1"));
    CHECK(Account(w, anna, "login", "Jagna"));
    CHECK(anna.Shows(kCharacters, "\"name1\":\"Jan Kowalski\""));
    anna.Move(0, 0, 0, 0);
    anna.at.flags = mdmp::kMoveNotInWorld;
    anna.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return anna.Open(kHud); }));
    CHECK(At(anna.Last(Type::EnterWorld), 5000, -3000, 700, 135));
    CHECK(w.Join(borys, "Gracz2"));
    CHECK(Account(w, borys, "login", "Borys"));
    borys.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return borys.Open(kHud); }));
    CHECK(At(borys.Last(Type::EnterWorld), 123, 456, 789, 10));
    // nothing in the world was reported yet: the saved place stays
    w.Leave(anna);
    w.For(300);
    CHECK(Stored("Jan Kowalski").x == 5000 && Stored("Jan Kowalski").yaw == 135);

    // ---- no more characters than the window has places for ----
    Player many("many");
    CHECK(w.Join(many, "Gracz4"));
    CHECK(Account(w, many, "register", "Celina"));
    const char* names[] = {"Ala", "Ola", "Ela", "Ula"};
    for (int i = 0; i < 3; i++) {
        many.client.UiEvent(kCharacters, "create", {{"firstname", names[i]}, {"lastname", "Nowak"}});
        CHECK(w.Until([&] { return many.Shows(kCharacters, std::string(names[i]) + " Nowak"); }));
    }
    CHECK(many.Shows(kCharacters, "\"canCreate\":false"));
    many.client.UiEvent(kCharacters, "create", {{"firstname", names[3]}, {"lastname", "Nowak"}});
    w.For(400);
    CHECK(Stored("Ula Nowak").name.empty());
    // the one played last is first the next time
    many.client.UiEvent(kCharacters, "pick2");
    CHECK(w.Until([&] { return many.Open(kHud); }));
    CHECK(many.Shows(kHud, "Ola Nowak"));
    w.For(300);
    w.Leave(many);
    CHECK(w.Join(many, "Gracz4"));
    CHECK(Account(w, many, "login", "Celina"));
    CHECK(many.Shows(kCharacters, "\"name1\":\"Ola Nowak\""));
    w.Leave(many);

    // ---- another gamemode: nothing of the Roleplay one stays ----
    borys.events.clear();
    CHECK(w.lua->ChangeGamemode("welcome"));
    CHECK(w.lua->Gamemode() == "welcome");
    CHECK(w.Until([&] { return !borys.Open(kHud) && borys.Last(Type::UiHide, kHud) && borys.Last(Type::UiHide, kChat); }));
    const std::string running = w.lua->Describe();
    for (const char* part :
         {"rp", "rp_policy", "rp_auth", "rp_characters", "rp_ui", "rp_chat", "rp_needs", "rp_inventory", "rp_world"})
        CHECK(running.find(std::string(part) + (std::string(part) == "rp" ? " [gamemode] (stopped)" : " (stopped)")) !=
              std::string::npos);
    CHECK(w.Until([&] { return borys.Wants("f2") && !borys.Wants("t"); }));
    CHECK(w.lua->Errors() == 0);
    CHECK(Count(kPassword) == 0);
}

// ---- needs, death and coming back ----
// A number of the needs window's data: "health":57 -> 57; -1 when it is not there.
int Number(const Player& p, const std::string& name) {
    const std::string data = p.Window(kNeeds);
    const size_t at = data.find("\"" + name + "\":");
    return at == std::string::npos ? -1 : std::atoi(data.c_str() + at + name.size() + 3);
}
// What the data of the character's needs window say now, from the whole run of updates.
int Latest(const Player& p, const std::string& name) {
    for (size_t i = p.events.size(); i-- > 0;) {
        const ClientEvent& e = p.events[i];
        if (e.doc != kNeeds) continue;
        const size_t at = e.data.find("\"" + name + "\":");
        if (at != std::string::npos) return std::atoi(e.data.c_str() + at + name.size() + 3);
    }
    return -1;
}

std::map<std::string, std::string> Hungry() {
    return {{"rp_needs.hungerMinutes", "1"}, {"rp_needs.thirstMinutes", "0"}, {"rp_needs.starveMinutes", "1"},
            {"rp_needs.regenMinutes", "1"}, {"rp_needs.respawnSeconds", "600"}, {"rp_needs.saveSeconds", "5"}};
}

bool Enter(World& w, Player& p, const std::string& nick, const std::string& account, const char* first) {
    if (!w.Join(p, nick)) return false;
    if (!Account(w, p, "register", account)) return false;
    p.client.UiEvent(kCharacters, "create", {{"firstname", first}, {"lastname", "Głodny"}});
    if (!w.Until([&] { return p.Shows(kCharacters, std::string(first) + " Głodny"); })) return false;
    p.client.UiEvent(kCharacters, "pick1");
    return w.Until([&] { return p.Open(kNeeds); });
}

void TestNeeds() {
    Player hungry("hungry"), other("other");
    std::string why;
    {
        World w("off", Hungry());
        CHECK(Enter(w, hungry, "Glodny", "Glodek", "Gerard"));
        CHECK(Latest(hungry, "health") == 100 && Latest(hungry, "hunger") == 100 && Latest(hungry, "thirst") == 100);
        CHECK(hungry.Last(Type::UiShow, kNeeds) && !hungry.Last(Type::UiShow, kNeeds)->modal);
        // a minute from full to empty; half a minute takes half
        w.Advance(30000);
        const int half = Latest(hungry, "hunger");
        CHECK(half >= 40 && half <= 55 && Latest(hungry, "health") == 100 && Latest(hungry, "thirst") == 100);
        // then health goes
        w.Advance(40000);
        CHECK(Latest(hungry, "hunger") == 0);
        const int hurt = Latest(hungry, "health");
        CHECK(hurt < 100 && hurt > 0);
        CHECK(!hungry.Open(kDeath));
        w.Advance(70000);
        CHECK(w.Until([&] { return hungry.Open(kDeath); }));
        CHECK(hungry.Last(Type::Life) && !hungry.Last(Type::Life)->alive);
        CHECK(Latest(hungry, "health") == 0 && Count("[death] Glodny (głód)") == 1);
        const ClientEvent* shown = hungry.Last(Type::UiShow, kDeath);
        CHECK(shown && shown->data.find("głód") != std::string::npos && shown->modal);
        // the dead do not speak, but out of character they may
        CHECK(Chat(w, hungry, "pomocy"));
        CHECK(Chat(w, hungry, "/me wstaje"));
        CHECK(Chat(w, hungry, "/b chyba nie żyję"));
        CHECK(w.Until([&] { return hungry.Heard("(( Gerard Głodny: chyba nie żyję ))"); }));
        CHECK(hungry.Heard("Teraz twoja postać nic nie powie.") && hungry.Heard("Teraz twoja postać nic nie zrobi.") &&
              !hungry.Heard("mówi: pomocy") && !hungry.Heard("* Gerard Głodny wstaje"));
        // a button pressed too early, or one the window does not show yet, brings nobody back
        const int entries = Count("[enter] ");
        hungry.client.UiEvent(kDeath, "respawn");
        w.For(300);
        const mdmp::Player* p = w.Named("Glodny");
        CHECK(p && p->dead && Count("[enter] ") == entries);
        // dead through a restart of this part of the gamemode (which then waits only 3 s)
        CHECK(w.lua->SetSetting("rp_needs.respawnSeconds", "3", &why));
        hungry.events.erase(std::remove_if(hungry.events.begin(), hungry.events.end(),
                                           [](const ClientEvent& e) { return e.doc == kDeath; }),
                            hungry.events.end());
        CHECK(w.lua->RestartResource("rp_needs"));
        CHECK(w.Until([&] { return hungry.Open(kDeath); }));
        p = w.Named("Glodny");
        CHECK(p && p->dead && Count("[enter] ") == entries);
        w.Advance(5000);
        CHECK(w.Until([&] { return hungry.Shows(kDeath, "\"ready\":true"); }));
        hungry.client.UiEvent(kDeath, "respawn");
        CHECK(w.Until([&] { return !hungry.Open(kDeath) && hungry.Last(Type::Life)->alive; }));
        CHECK(At(hungry.Last(Type::EnterWorld), 39419, 12047, 6796, -60));
        CHECK(w.lua->SetSetting("rp_needs.hungerMinutes", "0", &why));  // the numbers stay still from here
        CHECK(w.Until([&] { return Latest(hungry, "health") == 100 && Latest(hungry, "hunger") == 50; }));
        // asking again while alive changes nothing
        const int after = Count("[enter] ");
        hungry.client.UiEvent(kDeath, "respawn");
        w.For(300);
        CHECK(Count("[enter] ") == after);

        // ---- what a client's game says about its numbers does not matter: there is no message for it ----
        p = w.Named("Glodny");
        CHECK(p && p->stats.count("health") && p->stats.at("health").value == 100);

        // ---- left while dead: dead again on the next visit ----
        CHECK(Enter(w, other, "Drugi", "Drugi1", "Dagmara"));
        const mdmp::Player* d = w.Named("Drugi");
        CHECK(d != nullptr);
        if (d) CHECK(w.server.Kill(d->serial, "upadek"));
        CHECK(w.Until([&] {
            const ClientEvent* e = other.Last(Type::UiShow, kDeath);
            return e && e->data.find("upadek") != std::string::npos;
        }));
        w.For(300);
        w.Leave(other);
        CHECK(w.lua->Errors() == 0);
    }
    // ---- after a restart of the server ----
    World w("off", {{"rp_needs.hungerMinutes", "0"}, {"rp_needs.thirstMinutes", "0"}, {"rp_needs.respawnSeconds", "1"}});
    CHECK(w.Join(hungry, "Glodny"));
    CHECK(Account(w, hungry, "login", "Glodek"));
    hungry.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return hungry.Open(kNeeds); }));
    CHECK(Latest(hungry, "health") == 100 && Latest(hungry, "hunger") == 50);
    CHECK(!hungry.Open(kDeath));
    CHECK(w.Join(other, "Drugi"));
    CHECK(Account(w, other, "login", "Drugi1"));
    other.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return other.Open(kDeath); }));
    const mdmp::Player* d = w.Named("Drugi");
    CHECK(d && d->dead);
    w.Advance(3000);
    CHECK(w.Until([&] { return other.Shows(kDeath, "\"ready\":true"); }));
    other.client.UiEvent(kDeath, "respawn");
    CHECK(w.Until([&] { return !other.Open(kDeath); }));
    CHECK(w.Until([&] { return Latest(other, "health") == 100; }));
    CHECK(w.lua->Errors() == 0);
}

// ---- what characters carry ----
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
// A name of the inventory window's data as it is now: the latest that was said since the window was shown.
std::string Said(const Player& p, const std::string& name) {
    if (!p.Open(kBag)) return "(closed)";
    for (size_t i = p.events.size(); i-- > 0;) {
        const ClientEvent& e = p.events[i];
        if (e.doc != kBag || (e.type != Type::UiShow && e.type != Type::UiData)) continue;
        const std::string value = TopValue(e.data, name);
        if (!value.empty()) return value;
        if (e.type == Type::UiShow) break;
    }
    return "(not said)";
}
// The value of `name` in one object of a list: {"amount":3,"id":"1",...}.
std::string Part(const std::string& object, const std::string& name) {
    const size_t at = object.find("\"" + name + "\":");
    if (at == std::string::npos) return "";
    size_t from = at + name.size() + 3;
    if (object[from] == '"') return object.substr(from + 1, object.find('"', from + 1) - from - 1);
    return object.substr(from, object.find_first_of(",}", from) - from);
}
// The id of the first row of a list whose `name` is this, as the window shows it now; "" when there is none.
std::string RowId(const Player& p, const std::string& list, const std::string& name) {
    const std::string all = Said(p, list);
    for (size_t open = all.find('{'); open != std::string::npos; open = all.find('{', open + 1)) {
        const std::string object = all.substr(open, all.find('}', open) - open + 1);
        if (Part(object, "name") == name) return Part(object, "id");
    }
    return "";
}

// What the database says a character carries, read beside the running server: item -> how many.
std::map<std::string, int64_t> Carried(const std::string& character) {
    mdmp::db::Database database;
    std::string error;
    std::map<std::string, int64_t> out;
    if (!database.Open((g_root / "data" / "game.db").string(), {}, &error)) return out;
    const auto result = database.Run(
        {"SELECT i.item, SUM(i.amount) FROM mdmp_items i JOIN mdmp_containers c ON c.id = i.container "
         "JOIN rp_characters r ON c.key = 'rp:character:' || r.id WHERE r.name = ? GROUP BY i.item",
         {mdmp::db::Value::Of(character)}});
    for (const auto& row : result.rows) out[row[0].text] = row[1].integer;
    return out;
}
using Things = std::map<std::string, int64_t>;

// {saved hunger, what meals gave and the saved number does not hold yet}
std::pair<double, double> SavedHunger(const std::string& character) {
    mdmp::db::Database database;
    std::string error;
    if (!database.Open((g_root / "data" / "game.db").string(), {}, &error)) return {-1, -1};
    const auto result = database.Run(
        {"SELECT n.hunger, n.ate_hunger FROM rp_needs n JOIN rp_characters r ON r.id = n.character WHERE r.name = ?",
         {mdmp::db::Value::Of(character)}});
    if (!result.ok || result.rows.empty()) return {-1, -1};
    const auto number = [](const mdmp::db::Value& v) {
        return v.type == mdmp::db::Value::Type::Integer ? static_cast<double>(v.integer) : v.real;
    };
    return {number(result.rows[0][0]), number(result.rows[0][1])};
}

void Press(Player& p, const char* key) {
    p.client.Key(key, true);
    p.client.Key(key, false);
}
void Click(Player& p, const std::string& action, const std::string& amount = "1") {
    p.client.UiEvent(kBag, action, {{"amount", amount}});
}
double Stat(World& w, const std::string& nick, const std::string& name) {
    const mdmp::Player* p = w.Named(nick);
    return p && p->stats.count(name) ? p->stats.at(name).value : -1;
}

std::map<std::string, std::string> Still() {
    return {{"rp_needs.hungerMinutes", "0"}, {"rp_needs.thirstMinutes", "0"}, {"rp_needs.respawnSeconds", "1"}};
}

const std::string kAla = "Alina Głodny", kOlek = "Olek Głodny";
const Things kKit = {{"apple", 2}, {"bread", 3}, {"coin", 20}, {"water", 3}};

Things Together(const Things& a, const Things& b) {
    Things sum = a;
    for (const auto& [item, n] : b) sum[item] += n;
    return sum;
}

void TestInventory() {
    Player ala("ala"), olek("olek");
    std::string why;
    {
        World w("off", Still());
        ala.Move(1000, 0, 0, 0);
        olek.Move(1100, 0, 0, 0);
        CHECK(Enter(w, ala, "Ala", "Alinka", "Alina"));
        CHECK(w.Until([&] { return ala.Wants("i") && Carried(kAla) == kKit; }));
        CHECK(ala.Heard("I otwiera ekwipunek."));
        // ---- the window ----
        Press(ala, "i");
        CHECK(w.Until([&] { return ala.Open(kBag); }));
        CHECK(ala.Last(Type::UiShow, kBag) && ala.Last(Type::UiShow, kBag)->modal);
        CHECK(Said(ala, "weight") == "\"3,1\"" && Said(ala, "capacity") == "\"30,0\"" && Said(ala, "used") == "4" &&
              Said(ala, "slots") == "20" && Said(ala, "selected") == "\"\"");
        const std::string bread = RowId(ala, "items", "Chleb"), apple = RowId(ala, "items", "Jabłko"),
                          coin = RowId(ala, "items", "Moneta");
        CHECK(!bread.empty() && !apple.empty() && !coin.empty() && !RowId(ala, "items", "Porcja wody").empty());
        CHECK(Said(ala, "people") == "{}" || Said(ala, "people") == "[]");
        Click(ala, "select_" + bread);
        CHECK(w.Until([&] { return Said(ala, "selected") == "\"" + bread + "\""; }));
        CHECK(Said(ala, "selectedName") == "\"Chleb\"" && Said(ala, "usable") == "true" && Said(ala, "selectedAmount") == "3");
        Click(ala, "select_" + coin);
        CHECK(w.Until([&] { return Said(ala, "usable") == "false"; }));

        // ---- eating: the bread goes, hunger comes back, and what is saved holds it ----
        const mdmp::Player* a = w.Named("Ala");
        CHECK(a && w.server.SetStat(a->serial, "hunger", 40));
        Click(ala, "use_" + bread);
        CHECK(w.Until([&] { return Said(ala, "message") == "\"Użyto: Chleb.\""; }));
        CHECK(Stat(w, "Ala", "hunger") == 65);
        CHECK(w.Until([&] { return Carried(kAla)["bread"] == 2 && SavedHunger(kAla) == std::make_pair(65.0, 0.0); }));
        // what cannot be used, and what is not hers, changes nothing
        const int errors = w.lua->Errors();
        Click(ala, "use_" + coin);
        Click(ala, "use_999999");
        Click(ala, "select_999999");
        Click(ala, "use_");
        Click(ala, "give_" + bread + "_1");  // nobody was offered
        w.For(500);
        Things afterMeal = kKit;
        afterMeal["bread"] = 2;
        CHECK(Carried(kAla) == afterMeal && w.lua->Errors() == errors);

        // ---- somebody near ----
        CHECK(Enter(w, olek, "Olek", "Olgierd", "Olek"));
        CHECK(w.Until([&] { return !RowId(ala, "people", kOlek).empty(); }));
        const std::string him = RowId(ala, "people", kOlek);
        for (const char* amount : {"0", "-1", "1.5", "abc", "", "999", "1e300"}) {
            Click(ala, "give_" + apple + "_" + him, amount);
            CHECK(w.Until([&] { return Said(ala, "message") == "\"Podaj liczbę od 1 do 2.\""; }));
        }
        CHECK(Carried(kAla) == afterMeal && Carried(kOlek) == kKit);
        Click(ala, "give_" + apple + "_" + him, "2");
        CHECK(w.Until([&] { return olek.Heard("Dostajesz: 2 × Jabłko (" + kAla + ")."); }));
        CHECK(w.Until([&] { return ala.Heard("Przekazano: 2 × Jabłko (" + kOlek + ")."); }));
        CHECK(!Carried(kAla).count("apple") && Carried(kOlek)["apple"] == 4);
        CHECK(w.Until([&] { return RowId(ala, "items", "Jabłko").empty(); }));
        Click(ala, "give_" + apple + "_" + him);  // a button of a stack that is gone
        w.For(300);
        CHECK(Carried(kOlek)["apple"] == 4);
        // he walks away: first the list empties; a press from before it did is answered the same way
        olek.Move(5000, 0, 0, 0);
        w.For(300);
        Click(ala, "give_" + coin + "_" + him);
        CHECK(w.Until([&] { return Said(ala, "message") == "\"Tej osoby nie ma już w pobliżu.\""; }));
        CHECK(w.Until([&] { return RowId(ala, "people", kOlek).empty(); }));
        CHECK(Carried(kAla)["coin"] == 20);
        olek.Move(1100, 0, 0, 0);
        CHECK(w.Until([&] { return !RowId(ala, "people", kOlek).empty(); }));

        // ---- too much to carry ----
        CHECK(w.lua->SetSetting("rp_inventory.capacity", "1", &why));
        w.For(500);
        Click(ala, "give_" + coin + "_" + RowId(ala, "people", kOlek), "5");
        CHECK(w.Until([&] { return Said(ala, "message") == "\"Ta osoba więcej nie udźwignie.\""; }));
        CHECK(Carried(kAla)["coin"] == 20 && Carried(kOlek)["coin"] == 20);
        CHECK(w.lua->SetSetting("rp_inventory.capacity", "30", &why));
        w.For(500);

        // ---- both give at once, many times, without waiting for any answer: nothing is lost or doubled ----
        Press(olek, "i");
        CHECK(w.Until([&] { return olek.Open(kBag) && !RowId(olek, "people", kAla).empty(); }));
        const Things total = Together(Carried(kAla), Carried(kOlek));
        const size_t from[] = {ala.events.size(), olek.events.size()};
        const char* const kNames[] = {"Chleb", "Jabłko", "Porcja wody", "Moneta"};
        for (int round = 0; round < 30; round++) {
            for (Player* p : {&ala, &olek}) {
                const std::string other = RowId(*p, "people", p == &ala ? kOlek : kAla);
                const std::string item = RowId(*p, "items", kNames[(round + (p == &ala ? 0 : 1)) % 4]);
                if (other.empty() || item.empty()) continue;
                // twice the same: the second is not heard while the first is on its way
                Click(*p, "give_" + item + "_" + other, "1");
                Click(*p, "give_" + item + "_" + other, "1");
            }
            w.For(110);  // within the server's limit on what comes from windows (20 a second)
        }
        w.For(1500);
        CHECK(Together(Carried(kAla), Carried(kOlek)) == total);
        // and things did change hands, both ways
        for (int side = 0; side < 2; side++) {
            const Player& p = side ? olek : ala;
            int given = 0;
            for (size_t i = from[side]; i < p.events.size(); i++)
                // once for each: the answer says only the message, the list comes after it
                given += p.events[i].doc == kBag && TopValue(p.events[i].data, "items").empty() &&
                         TopValue(p.events[i].data, "message").rfind("\"Przekazano: ", 0) == 0;
            std::printf("  given at once, side %d: %d\n", side, given);
            CHECK(given >= 5);
        }
        CHECK(w.lua->Errors() == errors);
        CHECK(w.Until([&] { return Said(ala, "items") != "(not said)" && ala.Open(kBag); }));

        // ---- the dead keep what they have and do nothing with it ----
        a = w.Named("Ala");
        CHECK(a && w.server.Kill(a->serial, "upadek"));
        CHECK(w.Until([&] { return !ala.Open(kBag) && ala.Open(kDeath); }));
        CHECK(w.Until([&] { return RowId(olek, "people", kAla).empty(); }));
        const Things hers = Carried(kAla), his = Carried(kOlek);
        Press(ala, "i");
        ala.client.UiEvent(kBag, "use_" + bread);
        w.For(500);
        CHECK(!ala.Open(kBag) && Carried(kAla) == hers);
        CHECK(!olek.Heard("Dostajesz: 999"));
        w.Advance(3000);
        CHECK(w.Until([&] { return ala.Shows(kDeath, "\"ready\":true"); }));
        ala.client.UiEvent(kDeath, "respawn");
        CHECK(w.Until([&] { return !ala.Open(kDeath); }));
        CHECK(Carried(kAla) == hers && Carried(kOlek) == his);

        // ---- a restart of the part: the same things, and the first kit is not given twice ----
        CHECK(w.lua->RestartResource("rp_inventory"));
        CHECK(w.Until([&] { return !olek.Open(kBag); }));
        w.For(800);
        CHECK(Carried(kAla) == hers && Carried(kOlek) == his);
        ala.events.erase(std::remove_if(ala.events.begin(), ala.events.end(), [](const ClientEvent& e) { return e.doc == kBag; }),
                         ala.events.end());
        Press(ala, "i");
        CHECK(w.Until([&] { return ala.Open(kBag) && Said(ala, "items") != "(not said)"; }));
        Click(ala, "close");
        CHECK(w.Until([&] { return !ala.Open(kBag); }));
        CHECK(w.lua->Errors() == errors);
        const mdmp::Player* o = w.Named("Olek");
        CHECK(o && w.server.SetStat(o->serial, "hunger", 50));
        w.For(300);
        w.Leave(ala);
        w.Leave(olek);
    }
    // ---- as if the server had been killed after a meal's transaction and before the numbers were saved ----
    {
        mdmp::db::Database database;
        std::string error;
        CHECK(database.Open((g_root / "data" / "game.db").string(), {}, &error));
        CHECK(SavedHunger(kOlek) == std::make_pair(50.0, 0.0));
        CHECK(database.Run({"UPDATE rp_needs SET ate_hunger = 25 WHERE character = (SELECT id FROM rp_characters "
                            "WHERE name = ?)", {mdmp::db::Value::Of(kOlek)}}).changes == 1);
    }
    const Things before = Together(Carried(kAla), Carried(kOlek));
    World w("off", Still());
    CHECK(w.Join(olek, "Olek"));
    CHECK(Account(w, olek, "login", "Olgierd"));
    olek.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return olek.Wants("i") && olek.Open(kNeeds); }));
    CHECK(w.Until([&] { return Stat(w, "Olek", "hunger") == 75; }));
    CHECK(SavedHunger(kOlek) == std::make_pair(75.0, 0.0));
    w.For(500);
    CHECK(Together(Carried(kAla), Carried(kOlek)) == before);  // and the server's restart changed nothing
    CHECK(w.lua->Errors() == 0);
}

// ---- the world: time, places, the well, things on the ground ----
std::map<std::string, std::string> Village() {
    return {{"rp_needs.hungerMinutes", "0"}, {"rp_needs.thirstMinutes", "0"}, {"rp_world.wellValley", "1150 0 -60"},
            {"rp_world.placeValley", "1000 0 0 500 Rozstaje"}, {"rp_world.wellSeconds", "1"}};
}

// the place the player was told of whose label is this; 0 = none
uint32_t Marked(const Player& p, const std::string& label) {
    for (const auto& [id, place] : p.places)
        if (place.label == label) return id;
    return 0;
}
// The ids of the places with this label, as the player knows them now.
std::vector<uint32_t> AllMarked(const Player& p, const std::string& label) {
    std::vector<uint32_t> ids;
    for (const auto& [id, place] : p.places)
        if (place.label == label) ids.push_back(id);
    return ids;
}

// What lies on the ground, as the database says: rows, how many things they hold, and whether each row has its container
// with exactly its things (and no other container of the ground has any).
struct Ground {
    int rows = 0;
    int64_t things = 0;
    bool sound = false;
};
Ground OnGround() {
    mdmp::db::Database database;
    std::string error;
    Ground out;
    if (!database.Open((g_root / "data" / "game.db").string(), {}, &error)) return out;
    const auto rows = database.Run(
        {"SELECT g.amount, (SELECT COALESCE(SUM(i.amount), 0) FROM mdmp_items i JOIN mdmp_containers c ON c.id = i.container "
         "WHERE c.key = 'rp:ground:' || g.id AND i.item = g.item) FROM rp_ground g", {}});
    const auto lost = database.Run(
        {"SELECT COUNT(*) FROM mdmp_containers c WHERE c.key LIKE 'rp:ground:%' AND NOT EXISTS "
         "(SELECT 1 FROM rp_ground g WHERE c.key = 'rp:ground:' || g.id)", {}});
    if (!rows.ok || !lost.ok) return out;
    out.rows = static_cast<int>(rows.rows.size());
    out.sound = lost.rows[0][0].integer == 0;  // no container of a pile that is not there
    for (const auto& row : rows.rows) {
        out.things += row[0].integer;
        out.sound = out.sound && row[0].integer == row[1].integer;
    }
    return out;
}

std::string Hud(const Player& p, const std::string& name) {
    for (size_t i = p.events.size(); i-- > 0;) {
        const ClientEvent& e = p.events[i];
        if (e.doc != kHud || (e.type != Type::UiShow && e.type != Type::UiData)) continue;
        const std::string value = TopValue(e.data, name);
        if (!value.empty()) return value;
    }
    return "(not said)";
}

// Drops `amount` of what the open inventory calls `item`.
void Drop(World& w, Player& p, const std::string& item, const std::string& amount) {
    if (!p.Open(kBag)) Press(p, "i");
    CHECK(w.Until([&] { return p.Open(kBag) && !RowId(p, "items", item).empty(); }));
    Click(p, "drop_" + RowId(p, "items", item), amount);
}

void TestWorld() {
    const std::string kAda = "Ada Głodny", kBen = "Benek Głodny";
    Player ada("ada"), ben("benek");
    std::string why;
    {
        World w("off", Village());
        ada.Move(1000, 0, 0, 0);
        ben.Move(1100, 0, 0, 0);
        CHECK(Enter(w, ada, "Ada", "Adrian", "Ada"));
        CHECK(Enter(w, ben, "Benek", "Beniamin", "Benek"));
        // ---- the time and the place on the HUD ----
        CHECK(w.Until([&] { return Hud(ada, "time").rfind("\"08:", 0) == 0; }));
        CHECK(w.Until([&] { return Hud(ada, "place") == "\"Rozstaje\""; }));
        CHECK(w.Until([&] { return ada.Last(Type::Clock) && ada.Last(Type::Clock)->clockOn; }));
        CHECK(std::fabs(ada.Last(Type::Clock)->rate - 30) < 0.01f);  // a day in 48 minutes
        ada.Move(3000, 0, 0, 0);
        CHECK(w.Until([&] { return Hud(ada, "place") == "\"\""; }));
        ada.Move(1000, 0, 0, 0);
        CHECK(w.Until([&] { return Hud(ada, "place") == "\"Rozstaje\""; }));

        // ---- the well ----
        CHECK(w.Until([&] { return Marked(ada, "Studnia") && Carried(kAda).count("water"); }));
        const uint32_t well = Marked(ada, "Studnia");
        CHECK(ada.places[well].prompt == "Nabierz wody" && Carried(kAda)["water"] == 3);
        ada.client.Interact(well);
        CHECK(w.Until([&] { return ada.Heard("Nabierasz porcję wody.") && Carried(kAda)["water"] == 4; }));
        w.For(600);
        ada.client.Interact(well);
        CHECK(w.Until([&] { return ada.Heard("Studnia: poczekaj chwilę."); }));
        w.For(1500);
        CHECK(Carried(kAda)["water"] == 4);
        CHECK(w.lua->SetSetting("rp_inventory.capacity", "3", &why));
        w.For(600);
        ada.client.Interact(well);
        CHECK(w.Until([&] { return ada.Heard("Więcej nie udźwigniesz."); }));
        CHECK(Carried(kAda)["water"] == 4);
        CHECK(w.lua->SetSetting("rp_inventory.capacity", "30", &why));

        // ---- onto the ground ----
        const Things total = Together(Carried(kAda), Carried(kBen));
        const int errors = w.lua->Errors();
        Drop(w, ada, "Moneta", "0");
        CHECK(w.Until([&] { return Said(ada, "message") == "\"Podaj liczbę od 1 do 20.\""; }));
        CHECK(OnGround().rows == 0);
        Drop(w, ada, "Moneta", "5");
        CHECK(w.Until([&] { return Marked(ben, "Moneta × 5") != 0; }));
        CHECK(w.Until([&] { return Said(ada, "message") == "\"Wyrzucono: 5 × Moneta.\""; }));
        CHECK(Carried(kAda)["coin"] == 15 && OnGround().rows == 1 && OnGround().things == 5 && OnGround().sound);
        const uint32_t coins = Marked(ben, "Moneta × 5");
        CHECK(ben.places[coins].prompt == "Podnieś: 5 × Moneta" && ben.places[coins].z == -60 &&
              ben.places[coins].x == 1000);
        // from too far, nothing: the server refuses it before any script hears
        ben.Move(2000, 0, 0, 0);
        w.For(500);
        ben.client.Interact(coins);
        w.For(500);
        CHECK(OnGround().rows == 1 && Carried(kBen)["coin"] == 20);
        ben.Move(1100, 0, 0, 0);
        w.For(500);

        // ---- two reach for the same pile at once, again and again: one gets it, nothing is lost or doubled ----
        CHECK(w.Until([&] { return Marked(ada, "Moneta × 5") != 0; }));
        Click(ada, "close");
        CHECK(w.Until([&] { return !ada.Open(kBag); }));
        w.For(600);
        ada.client.Interact(coins);
        ben.client.Interact(coins);
        CHECK(w.Until([&] { return OnGround().rows == 0; }));
        w.For(500);
        const int quicker = (ada.Heard("Ktoś był szybszy.") ? 1 : 0) + (ben.Heard("Ktoś był szybszy.") ? 1 : 0);
        const int got = (ada.Heard("Podnosisz: 5 × Moneta.") ? 1 : 0) + (ben.Heard("Podnosisz: 5 × Moneta.") ? 1 : 0);
        CHECK(got == 1 && quicker <= 1);  // the loser hears so, unless the place was gone before its request came
        CHECK(Together(Carried(kAda), Carried(kBen)) == total && OnGround().sound);
        CHECK(!Marked(ada, "Moneta × 5") && !Marked(ben, "Moneta × 5"));
        for (int round = 0; round < 6; round++) {
            Drop(w, ada, "Moneta", "1");
            CHECK(w.Until([&] { return Marked(ada, "Moneta × 1") && Marked(ben, "Moneta × 1"); }));
            Click(ada, "close");
            CHECK(w.Until([&] { return !ada.Open(kBag); }));
            const uint32_t one = Marked(ada, "Moneta × 1");
            w.For(250);
            ada.client.Interact(one);
            ben.client.Interact(one);
            CHECK(w.Until([&] { return OnGround().rows == 0 && !Marked(ada, "Moneta × 1"); }));
            CHECK(Together(Carried(kAda), Carried(kBen)) == total && OnGround().sound);
        }
        CHECK(w.lua->Errors() == errors);

        // ---- full: it stays on the ground ----
        Drop(w, ada, "Chleb", "2");
        CHECK(w.Until([&] { return Marked(ben, "Chleb × 2") != 0; }));
        Click(ada, "close");
        CHECK(w.lua->SetSetting("rp_inventory.capacity", "1", &why));
        w.For(600);
        ben.client.Interact(Marked(ben, "Chleb × 2"));
        CHECK(w.Until([&] { return ben.Heard("Więcej nie udźwigniesz."); }));
        CHECK(OnGround().rows == 1 && OnGround().things == 2 && Marked(ben, "Chleb × 2"));
        CHECK(w.lua->SetSetting("rp_inventory.capacity", "30", &why));

        // ---- dimensions: out of sight, out of reach, out of earshot ----
        const mdmp::Player* a = w.Named("Ada");
        CHECK(a && w.server.SetDimension(a->serial, 3));
        CHECK(w.Until([&] { return !Marked(ada, "Chleb × 2") && !Marked(ada, "Studnia") == false; }, 1000) == false);
        CHECK(w.Until([&] { return !Marked(ada, "Chleb × 2"); }));
        CHECK(Chat(w, ada, "czy ktoś mnie słyszy"));
        w.For(400);
        CHECK(ada.Heard("czy ktoś mnie słyszy") && !ben.Heard("czy ktoś mnie słyszy"));
        Press(ada, "i");
        CHECK(w.Until([&] { return ada.Open(kBag) && Said(ada, "items") != "(not said)"; }));
        CHECK(RowId(ada, "people", kBen).empty());
        Drop(w, ada, "Jabłko", "1");
        CHECK(w.Until([&] { return Marked(ada, "Jabłko × 1") != 0; }));
        w.For(500);
        CHECK(!Marked(ben, "Jabłko × 1"));
        Click(ada, "close");
        CHECK(w.server.SetDimension(w.Named("Ada")->serial, 0));
        CHECK(w.Until([&] { return Marked(ada, "Chleb × 2") && !Marked(ada, "Jabłko × 1"); }));

        // ---- a restart of the part: what lies there lies there still, once ----
        CHECK(w.lua->RestartResource("rp_inventory"));
        CHECK(w.Until([&] { return AllMarked(ben, "Chleb × 2").size() == 1; }));
        w.For(600);
        CHECK(AllMarked(ben, "Chleb × 2").size() == 1 && OnGround().rows == 2 && OnGround().sound);
        CHECK(w.Until([&] { return AllMarked(ben, "Studnia").size() == 1 && Hud(ben, "place") == "\"Rozstaje\""; }));
        CHECK(w.lua->Errors() == 0);
        w.Advance(61000);  // the time is written down once a minute, and when the server stops
        w.Leave(ada);
        w.Leave(ben);
    }
    // ---- after a restart of the server ----
    const Ground left = OnGround();
    CHECK(left.rows == 2 && left.things == 3 && left.sound);
    ada.places.clear();
    World w("off", Village());
    ada.Move(1000, 0, 0, 0);
    CHECK(w.Join(ada, "Ada"));
    CHECK(Account(w, ada, "login", "Adrian"));
    ada.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return ada.Open(kHud) && Marked(ada, "Chleb × 2") != 0; }));
    CHECK(!Marked(ada, "Jabłko × 1"));  // that one lies in another dimension
    CHECK(w.Until([&] { return Hud(ada, "time").rfind("\"08:", 0) == 0 || Hud(ada, "time").rfind("\"09:", 0) == 0; }));
    const Things before = Carried(kAda);
    ada.client.Interact(Marked(ada, "Chleb × 2"));
    CHECK(w.Until([&] { return ada.Heard("Podnosisz: 2 × Chleb.") && OnGround().rows == 1; }));
    CHECK(Carried(kAda)["bread"] == before.at("bread") + 2 && OnGround().sound);
    CHECK(w.lua->Errors() == 0);
}

// ---- the gamemode's movement rules ----
void TestMovementRules() {
    World w("enforce");
    Player runner("runner");
    CHECK(w.Join(runner, "Biegacz"));
    CHECK(Account(w, runner, "register", "Roman"));
    runner.client.UiEvent(kCharacters, "create", {{"firstname", "Roman"}, {"lastname", "Bieg"}});
    CHECK(w.Until([&] { return runner.Shows(kCharacters, "Roman Bieg"); }));
    runner.Move(39419, 12047, 6796, -60);  // where the gamemode starts a new character
    runner.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return runner.Open(kHud); }));
    const mdmp::Player* r = w.Named("Biegacz");
    CHECK(r && r->limits.speed == 800 && w.server.MoveModeOf(r->serial) == mdmp::core::MoveMode::Enforce);
    // without sprinting the limit is the walking one
    std::string why;
    CHECK(w.lua->SetSetting("rp_policy.features", "", &why));
    CHECK(w.Until([&] { return w.Named("Biegacz") && w.Named("Biegacz")->limits.speed == 500; }));
    CHECK(w.lua->SetSetting("rp_policy.features", "sprint", &why));
    CHECK(w.Until([&] { return w.Named("Biegacz")->limits.speed == 800; }));
    // a teleport is put back, and what was saved is where the character really was
    w.For(1500);
    CHECK(runner.corrections == 0);
    runner.at.x += 5000;
    CHECK(w.Until([&] { return runner.corrections == 1; }));
    CHECK(runner.at.x == 39419);
    w.Advance(6000);
    CHECK(Stored("Roman Bieg").x == 39419);
    // somebody who keeps at it is removed
    CHECK(w.lua->SetSetting("rp_policy.kickAfter", "3", &why));
    const bool removed = w.Until([&] {
        if (runner.client.Closed()) return true;
        if (runner.at.x == 39419) runner.at.x += 5000;
        return false;
    }, 15000);
    CHECK(removed);
    CHECK(runner.Last(Type::Rejected) && runner.Last(Type::Rejected)->text == "Za dużo niedozwolonych ruchów.");
    CHECK(w.lua->Errors() == 0);
}

// ---- what the shipped server.cfg starts ----
void TestShippedConfig() {
    std::ifstream in(fs::path(MDMP_SOURCE_DIR) / "server" / "server.cfg");
    const std::string cfg((std::istreambuf_iterator<char>(in)), {});
    CHECK(cfg.find("\ngamemode rp") != std::string::npos);
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_rp_" + std::to_string(enet_time_get()) + "_" +
                                          std::to_string(reinterpret_cast<uintptr_t>(&g_checks)));
    fs::remove_all(g_root);
    fs::create_directories(g_root);
    enet_initialize();
    const std::pair<const char*, void (*)()> tests[] = {{"the shipped config", TestShippedConfig},
                                                        {"the way into the world and the chat", TestTheWay},
                                                        {"after a restart of the server", TestAfterRestart},
                                                        {"movement rules", TestMovementRules},
                                                        {"needs and death", TestNeeds},
                                                        {"what characters carry", TestInventory},
                                                        {"the world", TestWorld}};
    for (const auto& [name, test] : tests) {
        std::printf("== %s\n", name);
        const size_t from = g_log.size();
        const int before = g_failures;
        test();
        if (g_failures > before)
            for (size_t i = std::max(from, g_log.size() > 40 ? g_log.size() - 40 : 0); i < g_log.size(); i++)
                std::printf("  log: %s\n", g_log[i].c_str());
    }
    enet_deinitialize();
    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
