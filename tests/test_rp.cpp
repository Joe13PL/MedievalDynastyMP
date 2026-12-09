// The Roleplay gamemode (server/resources/rp and its parts), as shipped, from a new account to the world: logging in,
// characters, the HUD and the chat between two players, positions that outlive a restart of the server, and parts that
// are restarted while players are in the world. The clients are the client's own core, without a game.
#include <cstring>

#include "rp_harness.h"
#include "../server/core/terrain.h"

namespace {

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
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return row;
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
// what the others see the player of that name doing (its look's activity); "?" when there is no such player
std::string Doing(World& w, const char* nick) {
    const mdmp::Player* p = w.Named(nick);
    return p ? p->look.activity : "?";
}

void TestTheWay() {
    World w;
    CHECK(w.lua->Gamemode() == "rp");
    Player anna("anna"), borys("borys");

    // ---- logging in ----
    CHECK(w.Join(anna, "Gracz1"));
    CHECK(w.Until([&] { return anna.Open(kLogin); }));
    CHECK(anna.Last(Type::Policy) && anna.Last(Type::Policy)->features == std::vector<std::string>{"sprint"});
    w.For(200);
    // the world was loaded first, into a waiting room of her own, at the start place; logging in happens there
    CHECK(At(anna.Last(Type::EnterWorld), 39419, 12047, 6796, -60) && !anna.Open(kCharacters));
    CHECK(w.Named("Gracz1") && w.Named("Gracz1")->spawned && w.Named("Gracz1")->dimension >= 60000);
    CHECK(anna.places.empty());  // nothing of the world is told there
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
    CHECK(Dressed(w, anna));
    CHECK(w.Until([&] { return anna.Shows(kCharacters, "\"name1\":\"Jan Kowalski\""); }));
    const int entered = Count("[enter] ");
    anna.client.UiEvent(kCharacters, "pick2");  // nothing in that place
    w.For(200);
    CHECK(Count("[enter] ") == entered && anna.Open(kCharacters) && w.Named("Gracz1")->dimension >= 60000);
    anna.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return anna.Open(kHud) && anna.Open(kChat); }));
    // a new character starts at the gamemode's place on this map
    CHECK(At(anna.Last(Type::EnterWorld), 39419, 12047, 6796, -60) && anna.Last(Type::EnterWorld)->place.map == "valley");
    CHECK(!anna.Open(kCharacters));
    CHECK(anna.Shows(kHud, "Jan Kowalski") && anna.Heard("Witaj, Jan Kowalski."));
    CHECK(w.Until([&] { return anna.Wants("t"); }));
    anna.Move(1000, 2000, 300, 90);

    // ---- a second player ----
    CHECK(w.Named("Gracz1")->dimension == 0);
    CHECK(w.Join(borys, "Gracz2"));
    CHECK(Account(w, borys, "register", "Borys"));
    // each waits in a room of their own: not seen by those in the world, seeing neither them nor anything there
    w.For(600);
    const uint16_t his = w.Named("Gracz2")->wireId, hers = w.Named("Gracz1")->wireId;
    const auto saw = [](const Player& p, uint16_t wire) {
        for (const ClientEvent& e : p.events)
            if (e.type == Type::Snapshot)
                for (const auto& other : e.players)
                    if (other.id == wire) return true;
        return false;
    };
    CHECK(!saw(anna, his));
    CHECK(!saw(borys, hers));
    CHECK(borys.places.empty());
    CHECK(w.Named("Gracz2")->dimension >= 60000 && w.Named("Gracz2")->dimension != 0);
    make(borys, "jan", "kowalski");  // taken, whatever the capitals
    CHECK(w.Until([&] { return borys.Shows(kCharacters, "Taka postać już istnieje."); }));
    make(borys, "żANNA", "łĘCKA");
    CHECK(Dressed(w, borys));
    CHECK(w.Until([&] { return borys.Shows(kCharacters, "\"name1\":\"Żanna Łęcka\""); }));
    borys.client.UiEvent(kCharacters, "pick1");
    borys.Move(1500, 2000, 300, 0);
    CHECK(w.Until([&] { return borys.Open(kHud) && borys.Wants("t"); }));
    CHECK(w.Until([&] { return anna.Heard("Żanna Łęcka wchodzi do świata."); }));
    // the HUD is given only what changed (the time too), so any of its updates may have said it
    CHECK(w.Until([&] {
        for (const ClientEvent& e : anna.events)
            if (e.doc == kHud && e.data.find("\"online\":2") != std::string::npos) return true;
        return false;
    }));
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
        CHECK(Dressed(w, many));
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
    if (!Dressed(w, p)) return false;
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
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return out;
    const auto result = database.Run(
        {"SELECT i.item, SUM(i.amount) FROM mdmp_items i JOIN mdmp_containers c ON c.id = i.container "
         "JOIN rp_characters r ON c.`key` = 'rp:character:' || r.id WHERE r.name = ? GROUP BY i.item",
         {mdmp::db::Value::Of(character)}});
    for (const auto& row : result.rows) out[row[0].text] = row[1].integer;
    return out;
}
using Things = std::map<std::string, int64_t>;

// {saved hunger, what meals gave and the saved number does not hold yet}
std::pair<double, double> SavedHunger(const std::string& character) {
    mdmp::db::Database database;
    std::string error;
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return {-1, -1};
    const auto result = database.Run(
        {"SELECT n.hunger, n.ate_hunger FROM rp_needs n JOIN rp_characters r ON r.id = n.`character` WHERE r.name = ?",
         {mdmp::db::Value::Of(character)}});
    if (!result.ok || result.rows.empty()) return {-1, -1};
    const auto number = [](const mdmp::db::Value& v) {
        return v.type == mdmp::db::Value::Type::Integer ? static_cast<double>(v.integer) : v.real;
    };
    return {number(result.rows[0][0]), number(result.rows[0][1])};
}

void Click(Player& p, const std::string& action, const std::string& amount = "1") {
    p.client.UiEvent(kBag, action, {{"amount", amount}});
}
double Stat(World& w, const std::string& nick, const std::string& name) {
    const mdmp::Player* p = w.Named(nick);
    return p && p->stats.count(name) ? p->stats.at(name).value : -1;
}

std::map<std::string, std::string> Still() {
    // without the clothes a new character starts in (TestLooks has them), so that what it carries is the kit alone
    return {{"rp_needs.hungerMinutes", "0"}, {"rp_needs.thirstMinutes", "0"}, {"rp_needs.respawnSeconds", "1"},
            {"rp_inventory.starterClothes", ""}};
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
              Said(ala, "slots") == "100" && Said(ala, "selected") == "\"\"");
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
        CHECK(mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error));
        CHECK(SavedHunger(kOlek) == std::make_pair(50.0, 0.0));
        CHECK(database.Run({"UPDATE rp_needs SET ate_hunger = 25 WHERE `character` = (SELECT id FROM rp_characters "
                            "WHERE name = ?)", {mdmp::db::Value::Of(kOlek)}}).changes == 1);
    }
    const Things before = Together(Carried(kAla), Carried(kOlek));
    // he carries more than he may now: the kit he had once is not tried again, and nothing complains of its weight
    auto heavy = Still();
    heavy["rp_inventory.capacity"] = "1";
    const int complaints = Count("cannot give the starter kit");
    World w("off", heavy);
    CHECK(w.Join(olek, "Olek"));
    CHECK(Account(w, olek, "login", "Olgierd"));
    olek.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return olek.Wants("i") && olek.Open(kNeeds); }));
    CHECK(w.Until([&] { return Stat(w, "Olek", "hunger") == 75; }));
    CHECK(SavedHunger(kOlek) == std::make_pair(75.0, 0.0));
    w.For(500);
    CHECK(Together(Carried(kAla), Carried(kOlek)) == before);  // and the server's restart changed nothing
    CHECK(Count("cannot give the starter kit") == complaints);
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
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return out;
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
    CHECK(Dressed(w, runner));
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

// ---- which builds of the game may come in (rp_policy.gameBuilds) ----
void TestGameBuilds() {
    const std::string one(64, 'a'), two = std::string(63, 'b') + "1", other(64, 'c');
    Player none("budowa0"), listed("budowa1"), second("budowa2"), wrong("budowa3");
    // as an owner may write it: spaces and capital letters
    World w("off", {{"rp_policy.gameBuilds", "  " + std::string(64, 'A') + "   " + two + " "}});
    const auto refused = [&](Player& p, const char* nick) {
        CHECK(!w.Join(p, nick));
        const ClientEvent* why = p.Last(Type::Rejected);
        CHECK(why && why->text.find("wersje gry") != std::string::npos);
    };
    refused(none, "Bez Gry");  // a client without a game says nothing about one
    wrong.client.SetGameHash(other);
    refused(wrong, "Inna Gra");
    listed.client.SetGameHash(one);
    CHECK(w.Join(listed, "Pierwsza"));
    second.client.SetGameHash(two);
    CHECK(w.Join(second, "Druga Gra"));
    CHECK(Count("game " + one + ")") == 1);  // what an owner finds in the log to list
    // emptied while the server runs: everybody again
    std::string why;
    CHECK(w.lua->SetSetting("rp_policy.gameBuilds", "", &why));
    Player later("budowa4");
    CHECK(w.Join(later, "Pozniej"));
}

// ---- how the others see a character: its look, the name over its head and what it holds ----
// What the creator's window says now in a row, or "(none)" when it has no such row.
std::string LookValue(const Player& p, const std::string& part) {
    for (size_t i = p.events.size(); i-- > 0;) {
        const ClientEvent& e = p.events[i];
        if (e.doc != kLook || (e.type != Type::UiShow && e.type != Type::UiData)) continue;
        const std::string parts = TopValue(e.data, "rows");
        for (size_t open = parts.find('{'); open != std::string::npos; open = parts.find('{', open + 1)) {
            const std::string row = parts.substr(open, parts.find('}', open) - open + 1);
            if (Part(row, "id") == part) return Part(row, "value");
        }
        if (!parts.empty()) return "(none)";
    }
    return "(none)";
}
// the place of a value of the creator, by its name
size_t CreatorIndex(const char* name) {
    for (size_t i = 0; i < mdmp::kCreatorFieldCount; i++)
        if (std::string(mdmp::kCreatorFields[i].name) == name) return i;
    CHECK(!"the creator has no such value");
    return 0;
}
// The latest this player was told of the creator's preview.
const ClientEvent* Preview(const Player& p) {
    for (size_t i = p.events.size(); i-- > 0;)
        if (p.events[i].type == Type::Creator) return &p.events[i];
    return nullptr;
}
bool Previews(const Player& p, const char* name, uint8_t value) {
    const ClientEvent* e = Preview(p);
    return e && e->creatorOn && e->creator.values[CreatorIndex(name)] == value;
}
// The latest said of how the player with this wire id looks, as this client was told.
const mdmp::PlayerLook* Told(const Player& p, uint16_t wire) {
    for (size_t i = p.events.size(); i-- > 0;)
        if (p.events[i].type == Type::Look && p.events[i].id == wire) return &p.events[i].look;
    return nullptr;
}
std::string StoredLook(const std::string& name) {
    mdmp::db::Database database;
    std::string error;
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return "(no database)";
    const auto result = database.Run({"SELECT look FROM rp_characters WHERE name = ?", {mdmp::db::Value::Of(name)}});
    return result.ok && !result.rows.empty() ? result.rows[0][0].text : "(no character)";
}

void TestLooks() {
    Player jola("jola"), zeno("zeno");
    std::string why;
    const std::string kJola = "Jola Piękna";
    uint16_t her = 0;
    auto dressed = Still();
    dressed.erase("rp_inventory.starterClothes");
    {
        World w("off", dressed);
        CHECK(w.Join(jola, "Jola"));
        CHECK(Account(w, jola, "register", "Jolanta"));
        jola.client.UiEvent(kCharacters, "create", {{"firstname", "Jola"}, {"lastname", "Piękna"}});
        // ---- the window that comes after a character is made ----
        CHECK(w.Until([&] { return jola.Open(kLook) && !jola.Open(kCharacters); }));
        CHECK(jola.Last(Type::UiShow, kLook) && jola.Last(Type::UiShow, kLook)->modal);
        CHECK(LookValue(jola, "body") == "Mężczyzna" && LookValue(jola, "age") == "25 lat" &&
              LookValue(jola, "skinColor") == "nr 2" && LookValue(jola, "torso") == "(none)");
        // the game's picture of the character, behind the window, from the start
        CHECK(w.Until([&] { return Preview(jola) && Preview(jola)->creatorOn; }));
        CHECK(Preview(jola) && !Preview(jola)->creator.female && Preview(jola)->camera == 0 && Previews(jola, "age", 25));
        auto press = [&](const char* action) { jola.client.UiEvent(kLook, action); };
        press("prev_age");
        CHECK(w.Until([&] { return LookValue(jola, "age") == "24 lata" && Previews(jola, "age", 24); }));
        press("tab_clothes");
        // the clothes she starts in: the game's, as items (one of each only: not offered)
        CHECK(w.Until([&] { return LookValue(jola, "torso") == "zwykła koszula"; }));
        CHECK(LookValue(jola, "hat") == "(none)" && LookValue(jola, "neck") == "(none)" &&
              LookValue(jola, "feet") == "zwykłe buty" && LookValue(jola, "legs") == "zwykłe spodnie" &&
              LookValue(jola, "age") == "(none)");
        press("next_torso");
        CHECK(w.Until([&] { return LookValue(jola, "torso") == "prosta tunika"; }));
        press("prev_feet");  // round the end
        CHECK(w.Until([&] { return LookValue(jola, "feet") == "proste buty"; }));
        // what the window does not offer does nothing
        const size_t said = jola.events.size();
        for (const char* forged : {"next_coin", "prev_", "next_", "tab_dragon", "tab_", "hax_torso", "next_body",
                                   "next_age", "next_face", "nextt_torso", "next_torso_", "pick1", "tab_clothes"})
            press(forged);
        w.For(400);
        for (size_t i = said; i < jola.events.size(); i++) CHECK(jola.events[i].doc != kLook);
        CHECK(w.lua->Errors() == 0);
        // a woman: her own choices, and only those there is a choice of
        press("tab_general");
        press("next_body");
        CHECK(w.Until([&] { return LookValue(jola, "body") == "Kobieta" && Preview(jola)->creator.female; }));
        CHECK(Previews(jola, "age", 24));  // what both bodies have stays
        press("tab_clothes");
        CHECK(w.Until([&] { return LookValue(jola, "torso") == "prosta sukienka"; }));
        CHECK(LookValue(jola, "feet") == "zwykłe buty" && LookValue(jola, "legs") == "zwykłe spodnie" &&
              LookValue(jola, "neck") == "(none)");
        press("tab_hair");
        CHECK(w.Until([&] { return LookValue(jola, "hair") == "nr 2"; }));
        CHECK(LookValue(jola, "beard") == "(none)" && LookValue(jola, "beardColor") == "(none)");
        CHECK(Preview(jola) && Preview(jola)->camera == 1);  // the head, from close
        press("next_hair");
        CHECK(w.Until([&] { return LookValue(jola, "hair") == "nr 3" && Previews(jola, "hair", 2); }));
        press("next_beard");  // not offered: a woman has none
        press("tab_eyes");
        CHECK(w.Until([&] { return LookValue(jola, "secondIris") == "jak pierwsza"; }));
        press("next_iris");  // both eyes, while they are alike
        CHECK(w.Until([&] { return Previews(jola, "iris", 4) && Previews(jola, "secondIris", 4); }));
        press("next_secondIris");
        CHECK(w.Until([&] { return Previews(jola, "secondIris", 5) && LookValue(jola, "secondIris") == "nr 6"; }));
        press("random");
        press("tab_hair");
        CHECK(w.Until([&] { return LookValue(jola, "hair") != "(none)"; }));
        CHECK(Preview(jola) && Preview(jola)->creator.female && Previews(jola, "age", 24) && Previews(jola, "beard", 0));
        const uint8_t hair = Preview(jola)->creator.values[CreatorIndex("hair")];
        CHECK(hair < 8);
        press("done");
        CHECK(w.Until([&] { return !jola.Open(kLook) && jola.Shows(kCharacters, "Nowa postać: Jola Piękna."); }));
        CHECK(w.Until([&] { return Preview(jola) && !Preview(jola)->creatorOn; }));
        CHECK(w.Until([&] { return StoredLook(kJola).find("\"female\"") != std::string::npos; }));
        CHECK(StoredLook(kJola).find("\"creator\"") != std::string::npos);
        // ---- into the world: dressed so, with her name over her head ----
        jola.Move(1000, 0, 0, 0);
        jola.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return jola.Open(kHud) && jola.Wants("i"); }));
        const mdmp::Player* j = w.Named("Jola");
        CHECK(j && j->look.dressed && j->look.female && j->look.created && j->look.creator.female &&
              j->look.creator.values[CreatorIndex("age")] == 24 && j->look.creator.values[CreatorIndex("hair")] == hair);
        // the villagers' hair, for a viewer whose game cannot show the creator's
        CHECK(j && j->look.parts[6] == hair % 3);
        CHECK(j && j->look.tag == kJola && j->look.tagRange == 1500 && j->look.tagColor == mdmp::kDefaultTagColor &&
              j->look.held.empty());
        if (!j) return;
        her = j->wireId;
        // another sees her so
        zeno.Move(1200, 0, 0, 0);
        CHECK(Enter(w, zeno, "Zeno", "Zenon", "Zeno"));
        CHECK(w.Until([&] { return Told(zeno, her) != nullptr; }));
        CHECK(Told(zeno, her) && Told(zeno, her)->female && Told(zeno, her)->tag == kJola);
        // ---- in the world, the barber: hair and clothes, kept when done ----
        CHECK(Chat(w, jola, "/wyglad"));
        CHECK(w.Until([&] { return jola.Open(kLook) && Preview(jola) && Preview(jola)->creatorOn; }));
        CHECK(jola.Shows(kLook, "\"barber\":true") && LookValue(jola, "hair") != "(none)");
        const size_t before = jola.events.size();
        // the clothes are changed in the inventory, not here
        for (const char* forged : {"tab_general", "tab_shape", "tab_clothes", "next_body", "next_face", "next_age", "next_torso"})
            press(forged);
        w.For(300);
        for (size_t i = before; i < jola.events.size(); i++) CHECK(jola.events[i].doc != kLook);
        press("next_hair");
        const uint8_t cut = static_cast<uint8_t>((hair + 1) % 8);
        CHECK(w.Until([&] { return Previews(jola, "hair", cut); }));
        w.For(300);
        CHECK(w.Named("Jola")->look.creator.values[CreatorIndex("hair")] == hair);  // not before it is done
        press("done");
        CHECK(w.Until([&] { return Told(zeno, her) && Told(zeno, her)->creator.values[CreatorIndex("hair")] == cut; }));
        CHECK(!jola.Open(kLook) && !jola.Open(kCharacters));
        CHECK(w.Until([&] { return Preview(jola) && !Preview(jola)->creatorOn; }));
        // a press after the window is gone changes nothing
        press("next_hair");
        w.For(300);
        CHECK(w.Named("Jola")->look.creator.values[CreatorIndex("hair")] == cut);

        // ---- in the hand ----
        // the kit, and the clothes chosen in the creator: worn, so the body shows them
        Things clothes = Carried(kJola);
        CHECK(w.Until([&] {
            clothes = Carried(kJola);
            return clothes.size() == kKit.size() + 3;
        }));
        for (const auto& [item, n] : kKit) {
            CHECK(clothes[item] == n);
            clothes.erase(item);
        }
        for (const auto& [item, n] : clothes) CHECK(n == 1 && (item == "shirt" || item == "dress" || item == "trousers" ||
                                                             item == "wraps" || item == "shoes" || item == "plainshoes"));
        CHECK(w.Until([&] { return w.Named("Jola")->look.outfitted && w.Named("Jola")->look.outfit.size() == 3; }));
        Press(jola, "i");
        CHECK(w.Until([&] { return jola.Open(kBag) && !RowId(jola, "items", "Chleb").empty(); }));
        const std::string bread = RowId(jola, "items", "Chleb"), coin = RowId(jola, "items", "Moneta"),
                          apple = RowId(jola, "items", "Jabłko");
        auto held = [&] { return w.Named("Jola")->look.held; };
        Click(jola, "select_" + bread);
        CHECK(w.Until([&] { return Said(jola, "holdable") == "true" && Said(jola, "held") == "false"; }));
        Click(jola, "hold_" + bread);
        CHECK(w.Until([&] { return held() == "RyeBread" && Said(jola, "inHand") == "\"Chleb\""; }));
        CHECK(w.Until([&] { return jola.Hand() == "RyeBread"; }));  // her own game is told too
        CHECK(Said(jola, "held") == "true" && Said(jola, "holdable") == "false");
        CHECK(w.Until([&] { return Told(zeno, her) && Told(zeno, her)->held == "RyeBread"; }));
        // money has no model; a stack that is not there is none
        for (const std::string forged : {"hold_" + coin, std::string("hold_999999"), std::string("hold_")})
            Click(jola, forged);
        w.For(400);
        CHECK(held() == "RyeBread");
        Click(jola, "unhold");
        CHECK(w.Until([&] { return held().empty() && Said(jola, "inHand") == "\"\"" && jola.Hand().empty(); }));
        // what one no longer has goes out of the hand: thrown away
        Click(jola, "hold_" + bread);
        CHECK(w.Until([&] { return held() == "RyeBread"; }));
        Click(jola, "drop_" + bread, "2");
        w.For(600);
        CHECK(held() == "RyeBread");  // one is left
        Click(jola, "drop_" + bread, "1");
        CHECK(w.Until([&] { return held().empty(); }));
        // eaten, with the window closed in between
        Click(jola, "hold_" + apple);
        CHECK(w.Until([&] { return held() == "APPLE"; }));
        Click(jola, "use_" + apple);
        w.For(600);
        CHECK(held() == "APPLE");
        Click(jola, "use_" + apple);
        CHECK(w.Until([&] { return held().empty(); }));
        // a dead character holds nothing
        const std::string water = RowId(jola, "items", "Porcja wody");
        Click(jola, "hold_" + water);
        CHECK(w.Until([&] { return held() == "Waterskin"; }));
        CHECK(w.server.Kill(w.Named("Jola")->serial, "upadek"));
        CHECK(w.Until([&] { return held().empty(); }));
        CHECK(w.Until([&] { return jola.Shows(kDeath, "\"ready\":true"); }, 15000));
        jola.client.UiEvent(kDeath, "respawn");
        CHECK(w.Until([&] { return !jola.Open(kDeath) && held().empty(); }));
        // ---- the quick slots: a thing is put into one in the window, its number key uses it ----
        CHECK(w.Until([&] { return jola.Wants("1") && jola.Wants("8") && jola.Open(kBar); }));
        Press(jola, "i");
        CHECK(w.Until([&] { return jola.Open(kBag) && !RowId(jola, "items", "Porcja wody").empty(); }));
        Click(jola, "select_" + RowId(jola, "items", "Porcja wody"));
        Click(jola, "slot_3");
        CHECK(w.Until([&] { return jola.Shows(kBar, "Porcja wody") && jola.Shows(kBag, "Porcja wody"); }));
        for (const char* forged : {"slot_0", "slot_9", "slot_x", "body_tail", "body_head"}) Click(jola, forged);
        Press(jola, "i");
        CHECK(w.Until([&] { return !jola.Open(kBag); }));
        const int64_t waters = Carried(kJola)["water"];
        Press(jola, "3");
        CHECK(w.Until([&] { return Carried(kJola)["water"] == waters - 1 && jola.Heard("Użyto: Porcja wody"); }));
        Press(jola, "5");  // an empty slot
        w.For(300);
        CHECK(Carried(kJola)["water"] == waters - 1 && held().empty());
        // ---- parts restarted: what they put into hands goes, how a character looks stays ----
        CHECK(w.Until([&] { return jola.Wants("i"); }));
        Press(jola, "i");
        CHECK(w.Until([&] { return jola.Open(kBag) && !RowId(jola, "items", "Porcja wody").empty(); }));
        Click(jola, "hold_" + RowId(jola, "items", "Porcja wody"));
        CHECK(w.Until([&] { return held() == "Waterskin"; }));
        CHECK(w.lua->RestartResource("rp_inventory"));
        CHECK(w.Until([&] { return held().empty() && jola.Hand().empty(); }));
        CHECK(w.Until([&] { return jola.Shows(kBar, "Porcja wody"); }));  // the slots are kept
        CHECK(w.lua->RestartResource("rp_characters"));
        CHECK(w.Until([&] { return jola.Wants("i") && w.Named("Jola")->look.tag == kJola; }));
        w.For(500);
        CHECK(w.Named("Jola")->look.female && w.Named("Jola")->look.creator.values[CreatorIndex("hair")] == cut);
        // no names over heads when the operator says so
        CHECK(w.lua->SetSetting("rp_characters.nametagRange", "0", &why));
        CHECK(w.lua->RestartResource("rp_characters"));
        CHECK(w.Until([&] { return w.Named("Jola")->look.tag.empty() && w.Named("Jola")->look.female; }));
        CHECK(w.lua->Errors() == 0);
    }
    // ---- after a restart of the server she looks as before; a look in the database that is none is put right ----
    {
        mdmp::db::Database database;
        std::string error;
        CHECK(mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error));
        CHECK(database.Run({"UPDATE rp_characters SET look = ? WHERE name = ?",
                            {mdmp::db::Value::Of("{\"body\":\"male\",\"torso\":99,\"head\":\"x\",\"hat\":5}"),
                             mdmp::db::Value::Of("Zeno Głodny")}})
                  .ok);
    }
    World w("off", Still());
    CHECK(w.Join(jola, "Jola"));
    CHECK(Account(w, jola, "login", "Jolanta"));
    jola.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return jola.Open(kHud); }));
    const mdmp::Player* j = w.Named("Jola");
    CHECK(j && j->look.female && j->look.created && j->look.creator.values[CreatorIndex("age")] == 24 &&
          j->look.tag == kJola);
    // a face that was never chosen is chosen before the world; left in the middle, it is chosen the next time
    CHECK(w.Join(zeno, "Zeno"));
    CHECK(Account(w, zeno, "login", "Zenon"));
    zeno.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return zeno.Open(kLook) && !zeno.Open(kCharacters); }));
    zeno.client.UiEvent(kLook, "next_age");
    w.For(400);
    CHECK(!zeno.Open(kHud));
    w.Leave(zeno);
    w.For(300);
    CHECK(StoredLook("Zeno Głodny").find("creator") == std::string::npos);
    CHECK(w.Join(zeno, "Zeno"));
    CHECK(Account(w, zeno, "login", "Zenon"));
    zeno.client.UiEvent(kCharacters, "pick1");
    CHECK(w.Until([&] { return zeno.Open(kLook) && LookValue(zeno, "age") == "25 lat"; }));
    zeno.client.UiEvent(kLook, "done");
    CHECK(w.Until([&] { return zeno.Open(kHud) && !zeno.Open(kLook); }));
    CHECK(w.Until([&] { return StoredLook("Zeno Głodny").find("creator") != std::string::npos; }));
    const mdmp::Player* z = w.Named("Zeno");
    CHECK(z && z->look.dressed && !z->look.female && z->look.parts[1] == 1 && z->look.parts[0] == 0 &&
          z->look.parts[4] == mdmp::kNoPart);  // what is none of the clothes becomes the usual
    CHECK(w.lua->Errors() == 0);
}

// ---- with a catalog of items (what tools/make_items.py makes from the game; here a made-up one) ----
const char* const kCatalog = R"JSON({"format":1,"items":[
{"id":"ryebread","row":"RyeBread","name":"Chleb żytni","weight":300,"category":"food","food":0.3,"fresh":1.0,
 "expired":[["rot",2]],"model":true},
{"id":"rot","row":"Rot","name":"Zgnilizna","weight":50,"category":"food","food":0.01,"poison":0.5},
{"id":"waterskin","row":"Waterskin","name":"Bukłak","weight":250,"category":"tools","tool":"waterskin","wear":100},
{"id":"waterskinwithwater","row":"WaterskinWithWater","name":"Bukłak z wodą","weight":500,"category":"food",
 "water":0.25,"portions":2,"exhausted":"waterskin"},
{"id":"stoneaxe","row":"StoneAxe","name":"Kamienna siekiera","weight":2500,"category":"tools","tool":"axe","wear":6,
 "about":"Do drzew.","model":true},
{"id":"potion","row":"Potion","name":"Mikstura","weight":100,"category":"food","health":0.4},
{"id":"salted","row":"SaltedMeat","name":"Solone mięso","weight":200,"category":"food","food":0.2,"water":-0.1},
{"id":"Bad Id","name":"nonsense","weight":1}]})JSON";

// What the open inventory says of the first row called `name`, or "(none)".
std::string RowState(const Player& p, const std::string& name) {
    const std::string all = Said(p, "items");
    for (size_t open = all.find('{'); open != std::string::npos; open = all.find('{', open + 1)) {
        const std::string object = all.substr(open, all.find('}', open) - open + 1);
        if (Part(object, "name") == name) return Part(object, "state");
    }
    return "(none)";
}

void TestCatalog() {
    const std::string kKuba = "Kuba Głodny";
    const fs::path catalog = g_root / "data" / "rp_inventory" / "items.json";
    fs::create_directories(catalog.parent_path());
    std::ofstream(catalog, std::ios::binary | std::ios::trunc) << kCatalog;
    {
        auto settings = Still();
        settings["rp_inventory.starterKit"] = "bread:2 waterskinwithwater:1 axe:1 potion:1 salted:1 coin:20";
        settings["rp_inventory.daysPerSeason"] = "1";
        settings["rp_inventory.spoilSeconds"] = "1";
        settings["rp_jobs.woodSeconds"] = "5";
        settings["rp_jobs.woodWear"] = "4";
        settings["rp_jobs.cooldownSeconds"] = "0";
        World w("off", settings);
        Player kuba("kuba");
        CHECK(Count("the game's item catalog: 7 items") == 1);  // all but the nonsense; "Chleb" and "Siekiera" are ours
        CHECK(Enter(w, kuba, "Kuba", "Jakub", "Kuba"));
        CHECK(w.Until([&] { return Carried(kKuba).count("coin") && Carried(kKuba).count("axe"); }));
        Press(kuba, "i");
        CHECK(w.Until([&] { return kuba.Open(kBag) && !RowId(kuba, "items", "Chleb").empty(); }));
        CHECK(RowState(kuba, "Chleb") == "świeżość 100%" && RowState(kuba, "Siekiera") == "stan 100%");
        CHECK(RowState(kuba, "Bukłak z wodą") == "porcje 2/2" && RowState(kuba, "Moneta").empty());
        CHECK(Said(kuba, "categories").find("Narzędzia") != std::string::npos);
        // ---- the categories, as the game's ----
        Click(kuba, "category_tools");
        CHECK(w.Until([&] { return RowId(kuba, "items", "Chleb").empty() && !RowId(kuba, "items", "Siekiera").empty(); }));
        Click(kuba, "category_weapons");  // there is none such
        w.For(300);
        CHECK(!RowId(kuba, "items", "Siekiera").empty());
        Click(kuba, "category_all");
        CHECK(w.Until([&] { return !RowId(kuba, "items", "Chleb").empty(); }));
        Click(kuba, "select_" + RowId(kuba, "items", "Siekiera"));
        CHECK(w.Until([&] { return Said(kuba, "selectedAbout") == "\"Do drzew.\"" && Said(kuba, "usable") == "false"; }));

        // ---- a waterskin: a portion at a time, the last leaves it empty ----
        const mdmp::PlayerId id = w.Named("Kuba")->serial;
        CHECK(w.server.SetStat(id, "thirst", 40));
        Click(kuba, "use_" + RowId(kuba, "items", "Bukłak z wodą"));
        CHECK(w.Until([&] { return Stat(w, "Kuba", "thirst") == 65 && RowState(kuba, "Bukłak z wodą") == "porcje 1/2"; }));
        CHECK(Said(kuba, "message").find("zostało porcji: 1") != std::string::npos);
        Click(kuba, "use_" + RowId(kuba, "items", "Bukłak z wodą"));
        CHECK(w.Until([&] { return Stat(w, "Kuba", "thirst") == 90 && !RowId(kuba, "items", "Bukłak").empty(); }));
        CHECK(RowId(kuba, "items", "Bukłak z wodą").empty() && RowState(kuba, "Bukłak") == "stan 100%");
        // a potion heals; salted meat feeds and makes thirsty
        CHECK(w.server.SetStat(id, "health", 50));
        Click(kuba, "use_" + RowId(kuba, "items", "Mikstura"));
        CHECK(w.Until([&] { return Stat(w, "Kuba", "health") == 90; }));
        CHECK(w.server.SetStat(id, "hunger", 50));
        Click(kuba, "use_" + RowId(kuba, "items", "Solone mięso"));
        CHECK(w.Until([&] { return Stat(w, "Kuba", "hunger") == 70 && Stat(w, "Kuba", "thirst") == 80; }));

        // ---- the well fills the empty waterskin ----
        Click(kuba, "close");
        CHECK(w.Until([&] { return !kuba.Open(kBag); }));
        kuba.Move(39700, 11560, 6760, 0);
        CHECK(w.Until([&] { return Marked(kuba, "Studnia") != 0; }));
        w.For(600);
        kuba.client.Interact(Marked(kuba, "Studnia"));
        CHECK(w.Until([&] { return kuba.Heard("Napełniasz bukłak.") && Carried(kKuba).count("waterskinwithwater"); }));
        CHECK(!Carried(kKuba).count("waterskin") && !Carried(kKuba).count("water"));

        // ---- work wears the axe, until it breaks ----
        kuba.Move(40300, 11700, 6780, 0);
        CHECK(w.Until([&] { return Marked(kuba, "Drwalnia") != 0; }));
        w.For(600);
        kuba.client.Interact(Marked(kuba, "Drwalnia"));
        CHECK(w.Until([&] { return kuba.Heard("Praca trwa"); }));
        CHECK(w.Until([&] { return kuba.Frozen() && kuba.Swinging() && kuba.Hand() == "StoneAxe"; }));
        w.Advance(6000);
        CHECK(w.Until([&] { return kuba.Heard("Masz drewno"); }));
        CHECK(w.Until([&] { return !kuba.Frozen() && kuba.Hand().empty(); }));
        Press(kuba, "i");
        CHECK(w.Until([&] { return RowState(kuba, "Siekiera") == "stan 34%"; }));  // 2 of 6
        Click(kuba, "close");
        CHECK(w.Until([&] { return !kuba.Open(kBag); }));
        w.For(1000);
        kuba.client.Interact(Marked(kuba, "Drwalnia"));
        w.For(300);
        w.Advance(6000);
        CHECK(w.Until([&] { return kuba.Heard("Zepsuło się: Siekiera.") && !Carried(kKuba).count("axe"); }));

        // ---- the days go by: what goes off turns into what it leaves ----
        std::string why;
        CHECK(Carried(kKuba)["bread"] == 2);
        CHECK(w.lua->SetSetting("rp_world.dayMinutes", "0.4", &why));
        w.Advance(30000);
        CHECK(w.Until([&] { return !Carried(kKuba).count("bread") && Carried(kKuba)["rot"] == 4; }));
        CHECK(kuba.Heard("Coś w twoich rzeczach się zepsuło."));
        Press(kuba, "i");
        CHECK(w.Until([&] { return kuba.Open(kBag) && !RowId(kuba, "items", "Zgnilizna").empty(); }));
        Click(kuba, "select_" + RowId(kuba, "items", "Zgnilizna"));
        CHECK(w.Until([&] { return Said(kuba, "usable") == "false"; }));  // poisonous: not eaten
        // the staff find an item by a part of its name
        w.server.ChangeGroup("Jakub", "admin", true);
        w.For(500);
        CHECK(Chat(w, kuba, "/przedmiot siek"));
        CHECK(w.Until([&] { return kuba.Heard("axe — Siekiera"); }));
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(catalog);
}

// ---- crafting (rp_crafting), with a made-up catalog and made-up recipes ----
const char* const kCraftItems = R"JSON({"format":1,"items":[
{"id":"log","row":"Log","name":"Kłoda","weight":2000,"category":"crafting"},
{"id":"stick","row":"Stick","name":"Patyk","weight":100,"category":"crafting"},
{"id":"rock","row":"Rock","name":"Kamień","weight":500,"category":"crafting"},
{"id":"plank","row":"Plank","name":"Deska","weight":900,"category":"crafting"},
{"id":"hammer","row":"Hammer","name":"Młotek","weight":800,"category":"tools","tool":"hammer","wear":5,
 "broken":[["stick",1]]},
{"id":"bucket","row":"Bucket","name":"Wiadro","weight":900,"category":"tools","tool":"bucket","wear":100},
{"id":"bucketwithwater","row":"BucketWithWater","name":"Wiadro z wodą","weight":2000,"category":"food",
 "water":0.1,"portions":3,"exhausted":"bucket"},
{"id":"flour","row":"Flour","name":"Mąka","weight":100,"category":"crafting","fresh":1.0,"expired":[["rot",1]]},
{"id":"rolls","row":"Rolls","name":"Bułki","weight":100,"category":"food","food":0.2,"fresh":1.0},
{"id":"rot","row":"Rot","name":"Zgnilizna","weight":50,"category":"misc"},
{"id":"simpletorch","row":"SimpleTorch","name":"Prosta pochodnia","weight":500,"category":"tools"},
{"id":"torch","row":"Torch","name":"Wielka pochodnia","weight":800,"category":"tools"}]})JSON";
const char* const kCraftRecipes = R"JSON({"format":1,"recipes":[
{"id":"sticks","gives":[["stick",4]],"needs":[["rock",1]],"time":1},
{"id":"plank","gives":[["plank",2]],"needs":[["log",1]],"time":2,"tool":"hammer","toolCost":3},
{"id":"rolls","gives":[["rolls",3]],"needs":[["flour",2],["bucketwithwater",2]],"time":2},
{"id":"ghost","gives":[["stick",1]],"needs":[["nothing_there",1]],"time":1},
{"id":"loose","gives":[["stick",1]],"needs":[],"time":1},
{"id":"simpletorch","gives":[["simpletorch",1]],"needs":[["stick",1]],"time":1},
{"id":"torch","gives":[["torch",1]],"needs":[["stick",2]],"time":1}],
"categories":[
{"id":"Handcrafts","name":"Handcrafts","recipes":["sticks","ghost","simpletorch","torch"]},
{"id":"WoodenTools","recipes":["plank"]},
{"id":"Bread","name":"Bread","recipes":["rolls"]},
{"id":"Odd","name":"Nowa kategoria","recipes":["loose"]}]})JSON";

const std::string kCraft = "rp_crafting:ui/crafting.rml";

std::string Crafting(const Player& p, const std::string& name) {
    if (!p.Open(kCraft)) return "(closed)";
    for (size_t i = p.events.size(); i-- > 0;) {
        const ClientEvent& e = p.events[i];
        if (e.doc != kCraft || (e.type != Type::UiShow && e.type != Type::UiData)) continue;
        const std::string value = TopValue(e.data, name);
        if (!value.empty()) return value;
        if (e.type == Type::UiShow) break;
    }
    return "(not said)";
}
bool Message(const Player& p, const std::string& part) { return Crafting(p, "message").find(part) != std::string::npos; }

// the uses of each stack of an item a character carries: "uses x amount", sorted
std::string StacksOf(const std::string& character, const std::string& item) {
    mdmp::db::Database database;
    std::string error, out;
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return error;
    const auto result = database.Run(
        {"SELECT i.uses, i.amount FROM mdmp_items i JOIN mdmp_containers c ON c.id = i.container "
         "JOIN rp_characters r ON c.`key` = 'rp:character:' || r.id WHERE r.name = ? AND i.item = ? "
         "ORDER BY i.uses, i.amount",
         {mdmp::db::Value::Of(character), mdmp::db::Value::Of(item)}});
    for (const auto& row : result.rows)
        out += std::to_string(row[0].integer) + "x" + std::to_string(row[1].integer) + " ";
    return out;
}

void Craft(Player& p, const std::string& recipe, const std::string& amount) {
    p.client.UiEvent(kCraft, "craft_" + recipe, {{"amount", amount}});
}

void TestCrafting() {
    const std::string kRzemek = "Rzemek Głodny";
    const fs::path items = g_root / "data" / "rp_inventory" / "items.json";
    const fs::path recipes = g_root / "data" / "rp_crafting" / "recipes.json";
    fs::create_directories(items.parent_path());
    fs::create_directories(recipes.parent_path());
    std::ofstream(items, std::ios::binary | std::ios::trunc) << kCraftItems;
    std::ofstream(recipes, std::ios::binary | std::ios::trunc) << kCraftRecipes;
    {
        auto settings = Still();
        // "wood" is the gamemode's own item for the game's "log": the recipes speak of the game's
        settings["rp_inventory.starterKit"] = "wood:4 rock:3 hammer:1 flour:6 bucketwithwater:2 coin:1";
        settings["rp_inventory.daysPerSeason"] = "1";
        settings["rp_inventory.spoilSeconds"] = "3600";  // what goes off stays as it is while the test looks at it
        settings["rp_crafting.workshopsValley"] = "smithy 9000 0 0; stove 11000 0 0; nonsense 1 2 3";
        World w("off", settings);
        Player r("rzemek");
        r.Move(1000, 0, 0, 0);
        CHECK(Count("the game's recipes: 6 (1 name items there are not)") == 1);
        CHECK(Count("a workshop that is not understood: 'nonsense 1 2 3'") == 1);
        CHECK(Enter(w, r, "Rzemek", "Rzemyk", "Rzemek"));
        CHECK(w.Until([&] { return r.Wants("c") && Carried(kRzemek).count("wood") && Carried(kRzemek)["flour"] == 6; }));
        CHECK(r.Heard("C otwiera rzemiosło pod ręką."));

        // ---- by hand: only what is made by hand ----
        Press(r, "c");
        CHECK(w.Until([&] { return r.Open(kCraft); }));
        CHECK(r.Last(Type::UiShow, kCraft)->modal);
        CHECK(Crafting(r, "title") == "\"Rzemiosło pod ręką\"" && Crafting(r, "category") == "\"Handcrafts\"");
        CHECK(Crafting(r, "categories").find("Rękodzieło") != std::string::npos);
        CHECK(Crafting(r, "categories").find("Narzędzia drewniane") == std::string::npos);
        CHECK(Crafting(r, "recipes").find("Patyk × 4") != std::string::npos);
        CHECK(Crafting(r, "recipes").find("\"ready\":true") != std::string::npos);
        // the game's two torches are two items: "torch" of the gamemode is its simple one
        CHECK(Crafting(r, "recipes").find("\"name\":\"Pochodnia\"") != std::string::npos);
        CHECK(Crafting(r, "recipes").find("Wielka pochodnia") != std::string::npos);
        // what is made at a workshop cannot be asked for here
        r.client.UiEvent(kCraft, "select_plank");
        Craft(r, "plank", "1");
        w.For(300);
        w.Advance(4000);
        CHECK(!Carried(kRzemek).count("plank") && Crafting(r, "working") == "false");
        r.client.UiEvent(kCraft, "select_sticks");
        CHECK(w.Until([&] { return Crafting(r, "selected") == "\"sticks\""; }));
        CHECK(Crafting(r, "needs").find("\"have\":3") != std::string::npos);
        CHECK(Crafting(r, "gives") == "\"4 × Patyk\"" && Crafting(r, "missing") == "\"\"");
        for (const char* bad : {"0", "-1", "21", "2,5", "x", ""}) {
            Craft(r, "sticks", bad);
            CHECK(w.Until([&] { return Message(r, "Podaj liczbę od 1 do 20."); }));
            r.client.UiEvent(kCraft, "select_sticks");  // clears what was said
            CHECK(w.Until([&] { return Crafting(r, "message") == "\"\""; }));
        }
        CHECK(Carried(kRzemek)["rock"] == 3);
        // two pieces: each takes its time, then is made on its own
        Craft(r, "sticks", "2");
        CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
        CHECK(Crafting(r, "progress").find("sztuka 1 z 2") != std::string::npos);
        w.For(300);
        CHECK(Carried(kRzemek)["rock"] == 3 && !Carried(kRzemek).count("stick"));  // nothing before the time is over
        Craft(r, "sticks", "1");  // one work at a time
        w.Advance(1500);
        CHECK(w.Until([&] { return Carried(kRzemek)["stick"] == 4 && Carried(kRzemek)["rock"] == 2; }));
        w.Advance(1500);
        CHECK(w.Until([&] { return Message(r, "Gotowe: 8 × Patyk."); }));
        CHECK(Carried(kRzemek)["stick"] == 8 && Carried(kRzemek)["rock"] == 1);
        CHECK(Crafting(r, "working") == "false" && Crafting(r, "progress") == "\"\"");
        w.Advance(3000);
        CHECK(Carried(kRzemek)["stick"] == 8);  // the work asked for while one went on was not kept
        // more than there is for: the pieces there is enough for are made, then it says what is lacking
        Craft(r, "sticks", "5");
        CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
        w.Advance(1500);
        // said at once: no time is counted for a piece there is nothing for
        CHECK(w.Until([&] { return Message(r, "Brakuje: Kamień."); }, 500));
        CHECK(Crafting(r, "working") == "false");
        CHECK(Carried(kRzemek)["stick"] == 12 && !Carried(kRzemek).count("rock"));
        for (const char* made : {"simpletorch", "torch"}) {
            Craft(r, made, "1");
            CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
            w.Advance(1500);
            CHECK(w.Until([&] { return Crafting(r, "working") == "false"; }));
        }
        CHECK(Carried(kRzemek)["torch"] == 1 && Carried(kRzemek)["game.torch"] == 1 && Carried(kRzemek)["stick"] == 9);
        Craft(r, "sticks", "1");
        w.For(300);
        CHECK(Crafting(r, "working") == "false" && Message(r, "Brakuje: Kamień."));
        r.client.UiEvent(kCraft, "close");
        CHECK(w.Until([&] { return !r.Open(kCraft); }));

        // ---- the workshop table: a tool that wears, and breaks ----
        r.Move(9000, 0, 0, 0);
        CHECK(w.Until([&] { return Marked(r, "Stół warsztatowy") != 0; }));
        w.For(600);
        r.client.Interact(Marked(r, "Stół warsztatowy"));
        CHECK(w.Until([&] { return r.Open(kCraft); }));
        CHECK(Crafting(r, "title") == "\"Stół warsztatowy\"" && Crafting(r, "category") == "\"WoodenTools\"");
        r.client.UiEvent(kCraft, "select_plank");
        CHECK(w.Until([&] { return Crafting(r, "selected") == "\"plank\""; }));
        CHECK(Crafting(r, "tool") == "\"młotek (zużycie 3)\"" && Crafting(r, "toolMissing") == "false");
        // closing the window gives the work up
        Craft(r, "plank", "1");
        CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
        r.client.UiEvent(kCraft, "close");
        CHECK(w.Until([&] { return !r.Open(kCraft) && r.Heard("Przerywasz pracę."); }));
        w.Advance(4000);
        CHECK(!Carried(kRzemek).count("plank") && Carried(kRzemek)["wood"] == 4);
        w.For(600);
        r.client.Interact(Marked(r, "Stół warsztatowy"));
        CHECK(w.Until([&] { return r.Open(kCraft); }));
        r.client.UiEvent(kCraft, "select_plank");
        // so does the button
        Craft(r, "plank", "1");
        CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
        r.client.UiEvent(kCraft, "stop");
        CHECK(w.Until([&] { return Crafting(r, "working") == "false" && Message(r, "Przerywasz pracę."); }));
        w.Advance(4000);
        CHECK(!Carried(kRzemek).count("plank"));
        // and going away: looked at when the time is over
        Craft(r, "plank", "1");
        CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
        r.Move(10000, 0, 0, 0);
        w.For(600);
        w.Advance(3000);
        CHECK(w.Until([&] { return Message(r, "Za daleko: praca przerwana."); }));
        CHECK(!Carried(kRzemek).count("plank") && Carried(kRzemek)["wood"] == 4);
        // asked for from away it does not even begin
        Craft(r, "plank", "1");
        CHECK(w.Until([&] { return Message(r, "Za daleko od warsztatu."); }));
        r.Move(9000, 0, 0, 0);
        w.For(600);
        // three pieces: the second wears the hammer out (it leaves a stick), so the third has no tool
        Craft(r, "plank", "3");
        CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
        w.Advance(2500);
        CHECK(w.Until([&] { return Carried(kRzemek)["plank"] == 2; }));
        CHECK(StacksOf(kRzemek, "hammer") == "2x1 ");
        w.Advance(2500);
        CHECK(w.Until([&] { return Message(r, "Potrzebne narzędzie: młotek."); }, 500));
        CHECK(Carried(kRzemek)["plank"] == 4 && Carried(kRzemek)["wood"] == 2 && !Carried(kRzemek).count("hammer"));
        CHECK(Carried(kRzemek)["stick"] == 10);
        CHECK(w.Until([&] { return Crafting(r, "toolMissing") == "true"; }));
        r.client.UiEvent(kCraft, "close");
        CHECK(w.Until([&] { return !r.Open(kCraft); }));

        // ---- the stove: portions of water, the begun ones first ----
        r.Move(11000, 0, 0, 0);
        CHECK(w.Until([&] { return Marked(r, "Piec chlebowy") != 0; }));
        w.For(600);
        r.client.Interact(Marked(r, "Piec chlebowy"));
        CHECK(w.Until([&] { return r.Open(kCraft); }));
        CHECK(Crafting(r, "categories").find("Chleby") != std::string::npos);
        r.client.UiEvent(kCraft, "select_rolls");
        CHECK(w.Until([&] { return Crafting(r, "selected") == "\"rolls\""; }));
        CHECK(Crafting(r, "needs").find("\"portions\":true") != std::string::npos);
        CHECK(StacksOf(kRzemek, "bucketwithwater") == "3x1 3x1 ");
        Craft(r, "rolls", "1");
        CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
        w.Advance(2500);
        CHECK(w.Until([&] { return Message(r, "Gotowe: 3 × Bułki."); }));
        CHECK(StacksOf(kRzemek, "bucketwithwater") == "1x1 3x1 " && Carried(kRzemek)["flour"] == 4);
        CHECK(Carried(kRzemek)["rolls"] == 3 && !Carried(kRzemek).count("bucket"));
        Craft(r, "rolls", "1");
        CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
        w.Advance(2500);
        CHECK(w.Until([&] { return Carried(kRzemek)["rolls"] == 6; }));
        CHECK(StacksOf(kRzemek, "bucketwithwater") == "2x1 " && Carried(kRzemek)["bucket"] == 1);
        CHECK(Carried(kRzemek)["flour"] == 2);

        // ---- dying gives the work up ----
        r.client.UiEvent(kCraft, "close");
        CHECK(w.Until([&] { return !r.Open(kCraft); }));
        w.For(600);
        r.client.Interact(Marked(r, "Piec chlebowy"));
        CHECK(w.Until([&] { return r.Open(kCraft); }));
        r.client.UiEvent(kCraft, "select_rolls");
        Craft(r, "rolls", "1");
        CHECK(w.Until([&] { return Crafting(r, "working") == "true"; }));
        CHECK(w.server.Kill(w.Named("Rzemek")->serial, "upadek"));
        CHECK(w.Until([&] { return !r.Open(kCraft) && r.Open(kDeath) && r.Heard("Praca przerwana."); }));
        w.Advance(4000);
        CHECK(Carried(kRzemek)["rolls"] == 6 && Carried(kRzemek)["flour"] == 2);
        r.client.UiEvent(kDeath, "respawn");
        CHECK(w.Until([&] { return !r.Open(kDeath); }));

        // ---- what has spoiled does not count ----
        std::string why;
        CHECK(w.lua->SetSetting("rp_world.dayMinutes", "0.4", &why));
        w.Advance(30000);
        CHECK(w.lua->SetSetting("rp_world.dayMinutes", "0", &why));
        r.Move(11000, 0, 0, 0);
        w.For(600);
        CHECK(Carried(kRzemek)["flour"] == 2);  // still there, but spoiled
        r.client.Interact(Marked(r, "Piec chlebowy"));
        CHECK(w.Until([&] { return r.Open(kCraft); }));
        r.client.UiEvent(kCraft, "select_rolls");
        CHECK(w.Until([&] { return Crafting(r, "missing") == "\"Brakuje: Mąka.\""; }));
        CHECK(Crafting(r, "needs").find("\"have\":0") != std::string::npos);
        Craft(r, "rolls", "1");
        w.For(300);
        CHECK(Crafting(r, "working") == "false");
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(items);
    fs::remove(recipes);
    // ---- without the game's recipes there is nothing to make ----
    {
        World w("off", Still());
        Player p("bez");
        CHECK(Enter(w, p, "Bez", "Bezreceptur", "Bez"));
        CHECK(w.Until([&] { return p.Wants("c"); }));
        Press(p, "c");
        CHECK(w.Until([&] { return p.Open(kCraft); }));
        CHECK(Crafting(p, "nothing") == "\"Ten serwer nie ma receptur z gry.\"" && Crafting(p, "recipes") == "{}");
        CHECK(w.lua->Errors() == 0);
    }
}

// ---- gathering (rp_gathering), in a made-up world ----
const char* const kGatherItems = R"JSON({"format":1,"items":[
{"id":"stick","row":"Stick","name":"Patyk","weight":100,"category":"crafting"},
{"id":"rock","row":"Rock","name":"Kamień","weight":500,"category":"crafting"},
{"id":"log","row":"Log","name":"Kłoda","weight":9000,"category":"crafting","model":true},
{"id":"feather","row":"Feather","name":"Pióro","weight":10,"category":"crafting"},
{"id":"morel","row":"Morel","name":"Smardz","weight":50,"category":"food","food":0.1},
{"id":"stoneaxe","row":"StoneAxe","name":"Kamienna siekiera","weight":2000,"category":"tools","tool":"axe","wear":25,"model":true},
{"id":"stonepickaxe","row":"StonePickaxe","name":"Kamienny kilof","weight":2000,"category":"tools","tool":"pickaxe",
 "wear":4,"broken":[["stick",1]],"model":true}]})JSON";
const char* const kGatherLayers = R"JSON({"format":1,"cell":20000,"layers":[
{"layer":"T_Stick_C","use":"pick","label":"Patyk","regrow":3,"forever":false,
 "skill":["survival",2],"tech":[["survival",0.1]],
 "items":{"spring":[["stick",1,1]],"summer":[["stick",1,1]],"autumn":[],"winter":[]}},
{"layer":"T_Morel_C","use":"pick","label":"Smardz","regrow":4,"forever":false,
 "items":{"spring":[["morel",1,1]],"summer":[],"autumn":[],"winter":[]}},
{"layer":"T_Pine_C","use":"fell","tool":"axe","label":"Świerk","regrow":7,"forever":false,
 "branches":[["stick",5,5],["feather",-1,0],["nosuchthing",1,1]],"logs":[["log",2]]},
{"layer":"T_Stone_C","use":"mine","tool":"pickaxe","label":"Skała","regrow":0,"forever":false,
 "items":{"spring":[["rock",2,2]],"summer":[["rock",2,2]],"autumn":[["rock",2,2]],"winter":[["rock",2,2]]}}]})JSON";
// two sticks, a morel and a pine and a stone near the start; one more stick in another square
const char* const kGatherSquare = R"JSON({"format":1,"objects":{"0":[1100,0,-90,1300,50,-90],"1":[1200,0,-90],
"2":[1500,0,-90],"3":[1900,0,-90]}})JSON";
const char* const kGatherFar = R"JSON({"format":1,"objects":{"0":[25000,100,-90]}})JSON";

bool Gone(const Player& p, const char* layer, int x, int y) { return p.gone.count({layer, x, y}) != 0; }
const mdmp::ResourceKind* Kind(const Player& p, const std::string& layer) {
    for (const auto& kind : p.kinds)
        if (kind.layer == layer) return &kind;
    return nullptr;
}
int64_t GatheredRows() {
    mdmp::db::Database database;
    std::string error;
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return -1;
    const auto result = database.Run({"SELECT COUNT(*) FROM rp_gathered", {}});
    return result.rows.empty() ? -1 : result.rows[0][0].integer;
}

// what rp_skills keeps for a character, in hundredths (a scheme: 1); -1: nothing
int64_t Progress(const std::string& character, const char* kind, const std::string& name) {
    mdmp::db::Database database;
    std::string error;
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return -2;
    const auto result = database.Run(
        {"SELECT p.amount FROM rp_progress p JOIN rp_characters r ON r.id = p.`character` "
         "WHERE r.name = ? AND p.kind = ? AND p.name = ?",
         {mdmp::db::Value::Of(character), mdmp::db::Value::Of(std::string(kind)), mdmp::db::Value::Of(name)}});
    return result.rows.empty() ? -1 : result.rows[0][0].integer;
}

void TestGathering() {
    const std::string kZbych = "Zbych Głodny";
    const fs::path items = g_root / "data" / "rp_inventory" / "items.json";
    const fs::path world = g_root / "data" / "rp_gathering" / "valley";
    fs::create_directories(items.parent_path());
    fs::create_directories(world);
    std::ofstream(items, std::ios::binary | std::ios::trunc) << kGatherItems;
    std::ofstream(world / "layers.json", std::ios::binary | std::ios::trunc) << kGatherLayers;
    std::ofstream(world / "cell_0_0.json", std::ios::binary | std::ios::trunc) << kGatherSquare;
    std::ofstream(world / "cell_1_0.json", std::ios::binary | std::ios::trunc) << kGatherFar;
    auto settings = Still();
    settings["rp_inventory.starterKit"] = "stonepickaxe:1 coin:1";
    settings["rp_inventory.daysPerSeason"] = "1";
    settings["rp_gathering.fellSeconds"] = "5";
    settings["rp_gathering.mineSeconds"] = "2";
    settings["rp_gathering.season"] = "summer";
    {
        World w("off", settings);
        Player z("zbych");
        z.Move(1000, 0, 0, 0);
        CHECK(Count("the world's catalog of valley: 4 layers") == 1);
        CHECK(Enter(w, z, "Zbych", "Zbyszek", "Zbych"));
        CHECK(w.Until([&] { return z.kinds.size() == 3 && Carried(kZbych).count("stonepickaxe"); }));
        // a plant out of its season is nobody's to pick
        CHECK(Kind(z, "T_Stick_C") && Kind(z, "T_Stick_C")->prompt == "Zbierz: Patyk" && Kind(z, "T_Stick_C")->reach == 300);
        CHECK(Kind(z, "T_Pine_C") && Kind(z, "T_Pine_C")->prompt == "Zetnij: Świerk");
        CHECK(Kind(z, "T_Stone_C") && Kind(z, "T_Stone_C")->prompt == "Wydobywaj: Skała" && !Kind(z, "T_Morel_C"));
        w.For(600);

        // ---- what the platform refuses, and what the catalog does not know ----
        z.client.UseResource("T_Morel_C", 1200, 0, -90);   // not offered
        z.client.UseResource("T_Stick_C", 2000, 0, -90);   // too far
        z.client.UseResource("T_Stick_C", 1100, 0, 900);   // too high above
        z.client.UseResource("T_Stick_C", 1105, 0, -90);   // nothing stands there: a client's invention
        w.For(600);
        w.Advance(4000);
        CHECK(!Carried(kZbych).count("stick") && z.gone.empty() && GatheredRows() == 0);
        CHECK(Count("refused (") >= 1);

        // ---- picking a stick up ----
        z.client.UseResource("T_Stick_C", 1100, 0, -90);
        CHECK(w.Until([&] { return z.Shows(kWork, "Zbierasz: Patyk") && z.Shows(kWork, "\"left\":2"); }));
        w.For(300);
        CHECK(!Carried(kZbych).count("stick"));  // the work takes its time
        CHECK(z.Frozen() && !z.Swinging() && z.Hand().empty());  // picking: it only stands
        CHECK(Doing(w, "Zbych") == "craft");                       // ... and the others see its hands at work
        w.Advance(2500);
        CHECK(w.Until([&] { return Gone(z, "T_Stick_C", 1100, 0) && z.Heard("Zebrano: 1 × Patyk."); }));
        CHECK(Carried(kZbych)["stick"] == 1 && GatheredRows() == 1);
        // it taught what the catalog says, in the same transaction
        CHECK(Progress(kZbych, "skill", "survival") == 200 && Progress(kZbych, "technology", "survival") == 10);
        // once: asked again it only hears that it is gone
        w.For(600);
        z.client.UseResource("T_Stick_C", 1100, 0, -90);
        w.For(300);
        w.Advance(3000);
        CHECK(Carried(kZbych)["stick"] == 1 && GatheredRows() == 1);

        // ---- while it works the character stands; Backspace gives the work up ----
        w.For(600);
        z.client.UseResource("T_Stick_C", 1300, 50, -90);
        CHECK(w.Until([&] { return z.Open(kWork) && z.Frozen() && z.Wants("backspace"); }));
        z.client.Key("backspace", true);
        z.client.Key("backspace", false);
        CHECK(w.Until([&] { return z.Heard("Przerywasz pracę.") && !z.Open(kWork) && !z.Frozen(); }));
        w.Advance(3000);
        CHECK(Carried(kZbych)["stick"] == 1 && !Gone(z, "T_Stick_C", 1300, 50));

        // ---- stepping away gives the work up (a game that does not hold the character: the server looks itself) ----
        w.For(600);
        z.client.UseResource("T_Stick_C", 1300, 50, -90);
        CHECK(w.Until([&] { return z.Shows(kWork, "Zbierasz: Patyk"); }));
        z.Move(1000, 400, 0, 0);
        w.For(400);
        w.Advance(3000);
        CHECK(w.Until([&] { return z.Heard("Odchodzisz: praca przerwana."); }));
        CHECK(Carried(kZbych)["stick"] == 1 && !Gone(z, "T_Stick_C", 1300, 50));

        // ---- a tree takes an axe; its logs lie by it ----
        z.Move(1400, 0, 0, 0);
        w.For(600);
        z.client.UseResource("T_Pine_C", 1500, 0, -90);
        CHECK(w.Until([&] { return z.Heard("Potrzebujesz siekiery."); }));
        w.server.ChangeGroup("Zbyszek", "admin", true);
        w.For(500);
        CHECK(Chat(w, z, "/daj " + std::to_string(w.Named("Zbych")->wireId) + " axe 1"));
        CHECK(w.Until([&] { return Carried(kZbych).count("axe"); }));
        // the axe under a number key, and out of it into the hand
        Press(z, "i");
        CHECK(w.Until([&] { return z.Open(kBag) && !RowId(z, "items", "Siekiera").empty(); }));
        Click(z, "select_" + RowId(z, "items", "Siekiera"));
        Click(z, "slot_2");
        CHECK(w.Until([&] { return z.Shows(kBar, "Siekiera"); }));
        Press(z, "i");
        CHECK(w.Until([&] { return !z.Open(kBag); }));
        Press(z, "2");
        CHECK(w.Until([&] { return z.Hand() == "StoneAxe" && w.Named("Zbych")->look.held == "StoneAxe"; }));
        w.For(600);
        z.client.UseResource("T_Pine_C", 1500, 0, -90);
        CHECK(w.Until([&] { return z.Shows(kWork, "Ścinasz: Świerk") && z.Swinging() && z.Hand() == "StoneAxe"; }));
        Press(z, "2");  // nothing is changed in the middle of a work
        CHECK(w.Until([&] { return z.Heard("Najpierw skończ to, co robisz."); }));
        CHECK(z.Hand() == "StoneAxe");
        w.Advance(6000);
        CHECK(w.Until([&] { return Gone(z, "T_Pine_C", 1500, 0); }));
        CHECK(z.fell.size() == 1 && z.fell.count({"T_Pine_C", 1500, 0}));  // a tree falls; a stick is only gone
        CHECK(w.Until([&] { return z.Heard("Kłody (2) leżą obok pnia.") && !z.Open(kWork) && !z.Frozen(); }));
        CHECK(Carried(kZbych)["stick"] == 6 && !Carried(kZbych).count("wood"));
        CHECK(StacksOf(kZbych, "axe") == "15x1 ");  // the tree wore it by 10 of its 25
        CHECK(w.Until([&] { return AllMarked(z, "Drewno × 1").size() == 2; }));  // the logs are ours: "wood"
        w.For(700);
        z.client.Interact(AllMarked(z, "Drewno × 1")[0]);
        CHECK(w.Until([&] { return Carried(kZbych)["wood"] == 1; }));
        // a log among the things goes onto the shoulder by itself (as in the game), and the hands are free of the axe
        CHECK(w.Until([&] { return w.Named("Zbych")->look.carried == "log" && z.Carry() == "log" && z.Hand().empty(); }));
        Press(z, "2");  // and the axe is put away
        CHECK(w.Until([&] { return z.Hand().empty(); }));

        // ---- a log on the shoulder: one at most, a burden for the hands and the legs ----
        CHECK(Chat(w, z, "/daj " + std::to_string(w.Named("Zbych")->wireId) + " wood 1"));
        CHECK(w.Until([&] { return Carried(kZbych)["wood"] == 2; }));
        w.For(500);
        Press(z, "i");
        CHECK(w.Until([&] { return z.Open(kBag) && !RowId(z, "items", "Drewno").empty(); }));
        const std::string log = RowId(z, "items", "Drewno");
        Click(z, "select_" + log);
        auto shoulder = [&] { return w.Named("Zbych")->look.carriedCount; };
        CHECK(w.Until([&] { return shoulder() == 1 && w.Named("Zbych")->look.carried == "log" && z.Carry() == "log"; }));
        CHECK(w.Until([&] { return Said(z, "carryable") == "false" && Said(z, "carried") == "true"; }));
        Click(z, "carry_" + log);  // a second one does not fit
        Click(z, "carry_999999");
        w.For(500);
        CHECK(shoulder() == 1);
        {
            int count = 0;
            CHECK(z.Carry(&count) == "log" && count == 1);
        }
        // the hands are taken: nothing into the hand, no work
        Click(z, "hold_" + RowId(z, "items", "Siekiera"));
        w.For(500);
        CHECK(z.Hand().empty() && w.Named("Zbych")->look.held.empty());
        Press(z, "i");
        CHECK(w.Until([&] { return !z.Open(kBag); }));
        z.Move(1800, 0, 0, 0);
        w.For(600);
        z.client.UseResource("T_Stone_C", 1900, 0, -90);
        CHECK(w.Until([&] { return z.Heard("Z ciężarem na ramieniu nic nie zrobisz. Odłóż go (I)."); }));
        CHECK(!z.Frozen() && !z.Open(kWork));
        // thrown away: with one more left among the things it stays on the shoulder; with none it goes
        Press(z, "i");
        CHECK(w.Until([&] { return z.Open(kBag); }));
        Click(z, "select_" + log);
        Click(z, "drop_" + log, "1");
        CHECK(w.Until([&] { return Carried(kZbych)["wood"] == 1 && shoulder() == 1; }));
        Click(z, "drop_" + log, "1");
        CHECK(w.Until([&] { return !Carried(kZbych).count("wood") && shoulder() == 0 && z.Carry().empty(); }));
        // wood that comes otherwise (given, from a job) is not put on the shoulder: the next swing of the axe must be possible
        CHECK(Chat(w, z, "/daj " + std::to_string(w.Named("Zbych")->wireId) + " wood 1"));
        CHECK(w.Until([&] { return Carried(kZbych)["wood"] == 1; }));
        w.For(800);
        CHECK(shoulder() == 0 && z.Carry().empty());
        CHECK(w.Until([&] { return !RowId(z, "items", "Drewno").empty(); }));
        const std::string one = RowId(z, "items", "Drewno");
        Click(z, "select_" + one);
        Click(z, "drop_" + one, "1");
        CHECK(w.Until([&] { return !Carried(kZbych).count("wood"); }));
        Click(z, "hold_" + RowId(z, "items", "Siekiera"));  // the hands are free again
        CHECK(w.Until([&] { return z.Hand() == "StoneAxe"; }));
        Click(z, "unhold");
        CHECK(w.Until([&] { return z.Hand().empty(); }));
        Press(z, "i");
        CHECK(w.Until([&] { return !z.Open(kBag); }));

        // ---- a deposit gives again and again, until the pickaxe breaks ----
        z.Move(1800, 0, 0, 0);
        w.For(600);
        for (int turn = 1; turn <= 2; turn++) {
            z.client.UseResource("T_Stone_C", 1900, 0, -90);
            CHECK(w.Until([&] { return z.Shows(kWork, "Wydobywasz: Skała") && z.Swinging() && z.Hand() == "StonePickaxe"; }));
            CHECK(Doing(w, "Zbych") == "swing");  // the others see the pickaxe swung
            w.Advance(3000);
            CHECK(w.Until([&] { return Carried(kZbych)["rock"] == 2 * turn; }));
            CHECK(w.Until([&] { return !z.Frozen() && z.Hand().empty() && Doing(w, "Zbych").empty(); }));  // put away
            w.For(600);
        }
        CHECK(!Carried(kZbych).count("stonepickaxe") && Carried(kZbych)["stick"] == 7);  // broken: it left a stick
        CHECK(!Gone(z, "T_Stone_C", 1900, 0));
        z.client.UseResource("T_Stone_C", 1900, 0, -90);
        CHECK(w.Until([&] { return z.Heard("Potrzebujesz kilofa."); }));

        // ---- a stick in another square of the catalog ----
        z.Move(24900, 100, 0, 0);
        w.For(600);
        z.client.UseResource("T_Stick_C", 25000, 100, -90);
        CHECK(w.Until([&] { return z.Shows(kWork, "Zbierasz: Patyk"); }));
        w.Advance(3000);
        CHECK(w.Until([&] { return Gone(z, "T_Stick_C", 25000, 100); }));

        // ---- who comes later finds the same world ----
        Player late("pozny");
        late.Move(1000, 0, 0, 0);
        CHECK(Enter(w, late, "Pozny", "Spozniony", "Pozny"));
        CHECK(w.Until([&] { return late.gone.size() == 3 && late.kinds.size() == 3; }));
        CHECK(Gone(late, "T_Pine_C", 1500, 0) && Gone(late, "T_Stick_C", 1100, 0) && late.fell.empty());
        CHECK(w.lua->Errors() == 0);
        w.Leave(late);
        // ---- a log among the things when entering the server: on the shoulder at once ----
        CHECK(Chat(w, z, "/daj " + std::to_string(w.Named("Zbych")->wireId) + " wood 1"));
        CHECK(w.Until([&] { return Carried(kZbych)["wood"] == 1; }));
        w.Leave(z);
        Player again("zbych2");
        CHECK(w.Join(again, "Zbych"));
        CHECK(Account(w, again, "login", "Zbyszek"));
        again.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return again.Open(kHud); }));
        CHECK(w.Until([&] { return w.Named("Zbych")->look.carried == "log" && again.Carry() == "log"; }));
        w.Leave(again);
    }
    // ---- after a restart what was taken is still gone, and grows back in its time ----
    {
        World w("off", settings);
        Player z("zbych2");
        z.Move(1000, 0, 0, 0);
        CHECK(w.Join(z, "Zbych"));
        CHECK(Account(w, z, "login", "Zbyszek"));
        z.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return z.gone.size() == 3 && z.kinds.size() == 3; }));
        std::string why;
        CHECK(w.lua->SetSetting("rp_world.dayMinutes", "0.4", &why));
        // sticks grow back in 3 seasons of a day, the pine in 7
        for (int i = 0; i < 12 && z.gone.size() == 3; i++) w.Advance(10000);
        CHECK(w.Until([&] { return z.gone.size() == 1; }));
        CHECK(Gone(z, "T_Pine_C", 1500, 0) && GatheredRows() == 1);
        for (int i = 0; i < 20 && !z.gone.empty(); i++) w.Advance(10000);
        CHECK(w.Until([&] { return z.gone.empty() && GatheredRows() == 0; }));
        CHECK(w.lua->SetSetting("rp_world.dayMinutes", "0", &why));
        // another season, other prompts: the morel in spring
        CHECK(w.lua->SetSetting("rp_gathering.season", "spring", &why));
        CHECK(w.Until([&] { return Kind(z, "T_Morel_C") != nullptr; }));
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(items);
    fs::remove_all(world);
    // ---- without the world's catalog there is nothing to gather ----
    {
        World w("off", Still());
        Player p("bezswiata");
        CHECK(Enter(w, p, "Pusty", "Pustelnik", "Pusty"));
        w.For(500);
        CHECK(p.kinds.empty() && p.gone.empty());
        CHECK(w.lua->Errors() == 0);
    }
}

// ---- building (rp_building), with made-up buildings over a made-up piece of the world ----
const char* const kBuildItems = R"JSON({"format":1,"items":[
{"id":"log","row":"Log","name":"Kłoda","weight":2000,"category":"crafting"},
{"id":"stick","row":"Stick","name":"Patyk","weight":100,"category":"crafting"},
{"id":"rock","row":"Rock","name":"Kamień","weight":500,"category":"crafting"},
{"id":"plank","row":"Plank","name":"Deska","weight":900,"category":"crafting"},
{"id":"hammer","row":"Hammer","name":"Młotek","weight":800,"category":"tools","tool":"hammer","wear":5,
 "broken":[["stick",1]]}]})JSON";
// the barn takes an item there is not: it cannot be built here
const char* const kBuildings = R"JSON({"format":1,"buildings":[
{"row":"House1","tech":["building",0],"half":[200,300],"skeleton":[["log",2],["rock",1]],
 "parts":[{"socket":0,"kind":"wall","needs":[["stick",2]]},{"socket":3,"kind":"door","needs":[["plank",1]]}]},
{"row":"Well","tech":["building",20],"half":[100,100],"skeleton":[["rock",1]],
 "parts":[{"socket":0,"kind":"other","needs":[]}]},
{"row":"Barn","tech":["farming",0],"half":[500,500],"skeleton":[["nothing_there",1]],
 "parts":[{"socket":0,"kind":"wall","needs":[]}]},
{"row":"HenHouse","tech":["farming",30],"half":[150,150],"skeleton":[["rock",1]],
 "parts":[{"socket":0,"kind":"wall","needs":[["stick",1]]}]}]})JSON";
const char* const kBuildLayers = R"JSON({"format":1,"cell":20000,"layers":[
{"layer":"T_Stick_C","use":"pick","label":"Patyk","regrow":3,"forever":false,
 "items":{"spring":[["stick",1,1]],"summer":[["stick",1,1]],"autumn":[["stick",1,1]],"winter":[["stick",1,1]]}}]})JSON";
// by the house at (1300, 0): one under it only when it is turned by 90, one only when not turned, one either way,
// one far off
const char* const kBuildSquare =
    R"JSON({"format":1,"objects":{"0":[1550,0,-90,1300,250,-90,1300,100,-90,3000,3000,-90]}})JSON";

const std::string kBuildMenu = "rp_building:ui/build.rml";
const std::string kSite = "rp_building:ui/site.rml";

std::string SiteSays(const Player& p, const std::string& name) {
    if (!p.Open(kSite)) return "(closed)";
    for (size_t i = p.events.size(); i-- > 0;) {
        const ClientEvent& e = p.events[i];
        if (e.doc != kSite || (e.type != Type::UiShow && e.type != Type::UiData)) continue;
        const std::string value = TopValue(e.data, name);
        if (!value.empty()) return value;
        if (e.type == Type::UiShow) break;
    }
    return "(not said)";
}
int64_t Counted(const std::string& sql) {
    mdmp::db::Database database;
    std::string error;
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return -1;
    const auto result = database.Run({sql, {}});
    return result.rows.empty() ? -1 : result.rows[0][0].integer;
}
int64_t BuildingRows() { return Counted("SELECT COUNT(*) FROM rp_buildings"); }
// what has been brought for parts not built yet: how many things
int64_t Brought() { return Counted("SELECT COALESCE(SUM(amount), 0) FROM rp_building_stock"); }
// what the player was last told to place: "(never)" before any asking
std::string PlacingNow(const Player& p) {
    const ClientEvent* e = p.Last(Type::Placing);
    return e ? e->placing : "(never)";
}
const mdmp::Building* BuildingAt(const Player& p, float x) {
    for (const auto& [id, one] : p.buildings)
        if (std::abs(one.x - x) < 1) return &one;
    return nullptr;
}
bool Built(const Player& p, float x, uint64_t mask) {
    const mdmp::Building* one = BuildingAt(p, x);
    return one && one->built == mask;
}
// the sign over the place at that x
uint32_t SignAt(const Player& p, float x) {
    for (const auto& [id, place] : p.places)
        if (std::abs(place.x - x) < 1) return id;
    return 0;
}
// B, the house chosen and "Postaw": the player is asked to place it
bool AskHouse(World& w, Player& p) {
    p.events.clear();
    Press(p, "b");
    if (!w.Until([&] { return p.Open(kBuildMenu); })) return false;
    p.client.UiEvent(kBuildMenu, "select_House1");
    p.client.UiEvent(kBuildMenu, "place_House1");
    return w.Until([&] { return !p.Open(kBuildMenu) && PlacingNow(p) == "House1"; });
}
// the answer of a client's ghost, after the platform's limit on how often something may be asked has room
void Answer(World& w, Player& p, float x, float y, float yaw) {
    w.For(700);
    p.client.Placed(true, "House1", x, y, -90, yaw);
}
// the next part of the open site, to its end
bool BuildNext(World& w, Player& p, uint64_t after) {
    p.client.UiEvent(kSite, "next");
    if (!w.Until([&] { return SiteSays(p, "working") == "true"; })) return false;
    w.Advance(3000);
    return w.Until([&] { return Built(p, 1300, after) && SiteSays(p, "working") == "false"; });
}

void TestBuilding() {
    const std::string kBogdan = "Bogdan Głodny";
    const fs::path items = g_root / "data" / "rp_inventory" / "items.json";
    const fs::path catalog = g_root / "data" / "rp_building" / "buildings.json";
    const fs::path world = g_root / "data" / "rp_gathering" / "valley";
    fs::create_directories(items.parent_path());
    fs::create_directories(catalog.parent_path());
    fs::create_directories(world);
    std::ofstream(items, std::ios::binary | std::ios::trunc) << kBuildItems;
    std::ofstream(catalog, std::ios::binary | std::ios::trunc) << kBuildings;
    std::ofstream(world / "layers.json", std::ios::binary | std::ios::trunc) << kBuildLayers;
    std::ofstream(world / "cell_0_0.json", std::ios::binary | std::ios::trunc) << kBuildSquare;
    auto settings = Still();
    // "wood" is the gamemode's own item for the game's "log"
    settings["rp_inventory.starterKit"] = "wood:1 rock:3 stick:5 plank:2 hammer:1 coin:1";
    settings["rp_building.partSeconds"] = "2";
    settings["rp_building.maxPerPlayer"] = "2";
    settings["rp_building.protectValley"] = "5000 0 300; nonsense";
    const uint64_t all = 1 | mdmp::SocketBit(0) | mdmp::SocketBit(3);
    {
        World w("off", settings);
        Player b("budowniczy");
        b.Move(700, 0, 0, 0);
        CHECK(Count("the game's buildings: 3 (1 cannot be used here)") == 1);
        CHECK(Enter(w, b, "Budek", "Budowlaniec", "Bogdan"));
        CHECK(w.Until([&] { return b.Wants("b") && Carried(kBogdan).count("wood") && Carried(kBogdan)["stick"] == 5; }));
        // the log of the starter kit is on the shoulder from the start (as when entering with one); it stays there: the
        // log is the wood among the things, and building takes it
        CHECK(w.Until([&] { return b.Carry() == "log"; }));
        CHECK(b.Heard("B otwiera budowanie."));
        w.server.ChangeGroup("Budowlaniec", "admin", true);  // /daj brings the logs it lacks
        w.For(600);

        // ---- the menu: what there is, what takes technology the character has not ----
        Press(b, "b");
        CHECK(w.Until([&] { return b.Open(kBuildMenu); }));
        CHECK(b.Last(Type::UiShow, kBuildMenu)->modal);
        CHECK(b.Shows(kBuildMenu, "Domy") && b.Shows(kBuildMenu, "Dom prosty") && !b.Shows(kBuildMenu, "Studnia"));
        CHECK(!b.Shows(kBuildMenu, "Stodoła"));
        // without fields a farm building asks for building points: nothing else gives farming ones
        b.client.UiEvent(kBuildMenu, "group_farm");
        CHECK(w.Until([&] { return b.Shows(kBuildMenu, "Kurnik"); }));
        b.client.UiEvent(kBuildMenu, "select_HenHouse");
        CHECK(w.Until([&] { return b.Shows(kBuildMenu, "Za mało punktów technologii (Budownictwo 30)."); }));
        b.client.UiEvent(kBuildMenu, "group_wild");
        CHECK(w.Until([&] { return b.Shows(kBuildMenu, "Studnia"); }));
        b.client.UiEvent(kBuildMenu, "select_Well");
        CHECK(w.Until([&] { return b.Shows(kBuildMenu, "Za mało punktów technologii (Budownictwo 20)."); }));
        CHECK(b.Shows(kBuildMenu, "Budownictwo 20 pkt (masz 0)"));
        std::string why;
        CHECK(w.lua->SetSetting("rp_building.technology", "false", &why));  // a server may ask for none
        b.client.UiEvent(kBuildMenu, "select_Well");
        CHECK(w.Until([&] { return b.Shows(kBuildMenu, "\"missing\":\"\""); }));
        CHECK(w.lua->SetSetting("rp_building.technology", "true", &why));
        b.client.UiEvent(kBuildMenu, "select_Well");
        CHECK(w.Until([&] { return b.Shows(kBuildMenu, "Za mało punktów technologii (Budownictwo 20)."); }));
        b.client.UiEvent(kBuildMenu, "place_Well");
        w.For(500);
        CHECK(b.Open(kBuildMenu) && PlacingNow(b) == "(never)");
        b.client.UiEvent(kBuildMenu, "group_houses");
        b.client.UiEvent(kBuildMenu, "select_House1");
        CHECK(w.Until([&] { return b.Shows(kBuildMenu, "Drewno 2, Kamień 1, Patyk 2, Deska 1"); }));
        CHECK(b.Shows(kBuildMenu, "4 × 6 m") && b.Shows(kBuildMenu, "\"technology\":\"nic\""));
        b.client.UiEvent(kBuildMenu, "close");
        CHECK(w.Until([&] { return !b.Open(kBuildMenu); }));
        // what was not asked for is not heard
        b.client.Placed(true, "House1", 1300, 0, -90, 90);
        w.For(500);
        CHECK(b.buildings.empty() && BuildingRows() == 0);

        // ---- placing: given up in the game, given up with B, refused by the platform ----
        CHECK(AskHouse(w, b));
        CHECK(w.Until([&] { return b.Shows(kHud, "Stawiasz: Dom prosty"); }));
        b.client.Placed(false, "House1", 0, 0, 0, 0);
        CHECK(w.Until([&] { return b.Heard("Stawianie anulowane.") && !b.Shows(kHud, "Stawiasz"); }));
        CHECK(AskHouse(w, b));
        Press(b, "b");
        CHECK(w.Until([&] { return PlacingNow(b).empty() && b.Heard("Stawianie anulowane."); }));
        CHECK(!b.Open(kBuildMenu));
        CHECK(AskHouse(w, b));
        w.For(700);
        b.client.Placed(true, "Well", 1300, 0, -90, 0);  // not the one asked for
        Answer(w, b, 9000, 0, 0);                         // too far from the character
        CHECK(w.Until([&] { return PlacingNow(b).empty() && b.Heard("Stawianie anulowane."); }));
        CHECK(Count("a building too far") == 1 && b.buildings.empty() && BuildingRows() == 0);

        // ---- the protected places ----
        b.Move(4000, 0, 0, 0);
        w.For(600);
        CHECK(AskHouse(w, b));
        Answer(w, b, 4700, 0, 0);
        CHECK(w.Until([&] { return b.Heard("chronione miejsce"); }));
        CHECK(b.buildings.empty() && BuildingRows() == 0);

        // ---- the site: written down, in everybody's world, what stood under it gone ----
        b.Move(700, 0, 0, 0);
        w.For(600);
        CHECK(b.gone.empty());
        CHECK(AskHouse(w, b));
        Answer(w, b, 1300, 0, 90);
        CHECK(w.Until([&] { return b.Heard("Plac budowy: Dom prosty."); }));
        CHECK(w.Until([&] { return BuildingAt(b, 1300) && Marked(b, "Plac budowy: Dom prosty") && b.gone.size() == 2; }));
        const mdmp::Building* house = BuildingAt(b, 1300);
        CHECK(house && house->row == "House1" && house->built == 0 && std::abs(house->yaw - 90) < 0.01f &&
              std::abs(house->z + 90) < 0.01f);
        // turned by 90, its long side lies along x
        CHECK(Gone(b, "T_Stick_C", 1550, 0) && Gone(b, "T_Stick_C", 1300, 100) && !Gone(b, "T_Stick_C", 1300, 250));
        CHECK(BuildingRows() == 1 && Count("[building] Bogdan Głodny placed a House1 (number 1)") == 1);
        CHECK(Carried(kBogdan)["wood"] == 1);  // placing takes nothing
        // too near it
        CHECK(AskHouse(w, b));
        Answer(w, b, 1300, 600, 0);
        CHECK(w.Until([&] { return b.Heard("Za blisko innego budynku."); }));
        CHECK(b.buildings.size() == 1);

        // ---- building: the skeleton first, then the rest, each with its materials, the hammer and time ----
        w.For(700);
        b.client.Interact(Marked(b, "Plac budowy: Dom prosty"));
        CHECK(w.Until([&] { return b.Open(kSite); }));
        CHECK(SiteSays(b, "title") == "\"Dom prosty\"" && SiteSays(b, "done") == "0" && SiteSays(b, "all") == "3");
        CHECK(b.Shows(kSite, "Fundament i szkielet") && b.Shows(kSite, "Ściana 1") &&
              b.Shows(kSite, "Ściana z drzwiami 1") && b.Shows(kSite, "Drewno 0/2 (masz 1)") &&
              b.Shows(kSite, "\"act\":\"Dołóż\""));
        CHECK(SiteSays(b, "canDemolish") == "true" && SiteSays(b, "complete") == "false");
        // the walls wait for the skeleton: not to be started, though their materials are there
        const std::string parts = SiteSays(b, "parts");   // the object of part 2: its keys come in any order
        const size_t wall = parts.find("\"id\":\"2\"");
        CHECK(wall != std::string::npos);
        const size_t from = parts.rfind('{', wall), to = parts.find('}', wall);
        CHECK(Part(parts.substr(from, to - from + 1), "enough") == "true" &&
              Part(parts.substr(from, to - from + 1), "ready") == "false");
        b.client.UiEvent(kSite, "build_2");
        CHECK(w.Until([&] { return SiteSays(b, "message") == "\"Najpierw szkielet.\""; }));
        b.client.UiEvent(kSite, "build_9");
        b.client.UiEvent(kSite, "build_1");
        CHECK(w.Until([&] { return b.Shows(kWork, "Budujesz: Fundament i szkielet") && b.Frozen(); }));
        w.For(300);
        // it takes its time, and the log stays on the shoulder (the server's look: AskHouse cleared the client's events)
        CHECK(Carried(kBogdan)["wood"] == 1 && Brought() == 0 && w.Named("Budek")->look.carried == "log");
        w.Advance(3000);
        CHECK(w.Until([&] {
            return SiteSays(b, "message") == "\"Dołożone: Drewno 1, Kamień 1. Brakuje jeszcze: Drewno 1.\"";
        }));
        // left on the site: taken from the character, nothing built, the hammer not worn, nothing learned
        CHECK(Brought() == 2 && !Carried(kBogdan).count("wood") && Carried(kBogdan)["rock"] == 2 && Built(b, 1300, 0));
        // the log went into the site: nothing on the shoulder, for the others and for the character itself
        CHECK(w.Until([&] { return w.Named("Budek")->look.carried.empty() && b.Carry().empty(); }));
        CHECK(StacksOf(kBogdan, "hammer") == "5x1 " && Progress(kBogdan, "technology", "building") <= 0);
        CHECK(w.Until([&] { return b.Shows(kSite, "Drewno 1/2 (masz 0)") && b.Shows(kSite, "Kamień 1/1"); }));
        w.For(600);
        b.client.UiEvent(kSite, "next");
        CHECK(w.Until([&] { return SiteSays(b, "message") == "\"Brakuje: Drewno.\""; }));
        b.client.UiEvent(kSite, "close");
        CHECK(w.Until([&] { return !b.Open(kSite); }));
        w.For(600);
        CHECK(Chat(w, b, "/daj " + std::to_string(w.Named("Budek")->wireId) + " wood 2"));
        CHECK(w.Until([&] { return Carried(kBogdan)["wood"] == 2; }));
        w.For(700);
        b.client.Interact(Marked(b, "Plac budowy: Dom prosty"));
        CHECK(w.Until([&] { return b.Open(kSite) && b.Shows(kSite, "Drewno 1/2 (masz 2)") &&
                                   b.Shows(kSite, "\"act\":\"Buduj\""); }));
        w.For(600);
        b.client.UiEvent(kSite, "build_1");
        CHECK(w.Until([&] { return SiteSays(b, "working") == "true"; }));
        w.Advance(3000);
        CHECK(w.Until([&] { return Built(b, 1300, 1) && SiteSays(b, "done") == "1"; }));
        CHECK(Carried(kBogdan)["wood"] == 1 && Carried(kBogdan)["rock"] == 2 && StacksOf(kBogdan, "hammer") == "4x1 ");
        CHECK(Brought() == 0 && Progress(kBogdan, "technology", "building") == 200);

        // stepping away gives the work up
        w.For(600);
        b.client.UiEvent(kSite, "next");
        CHECK(w.Until([&] { return SiteSays(b, "working") == "true"; }));
        b.Move(100, 0, 0, 0);
        w.For(400);
        w.Advance(3000);
        CHECK(w.Until([&] { return b.Heard("Odchodzisz: budowa przerwana."); }));
        CHECK(Built(b, 1300, 1) && Carried(kBogdan)["stick"] == 5);
        b.client.UiEvent(kSite, "next");
        CHECK(w.Until([&] { return SiteSays(b, "message") == "\"Za daleko.\""; }));
        b.Move(700, 0, 0, 0);
        w.For(600);
        // the wall in socket 0, the door in socket 3
        CHECK(BuildNext(w, b, 1 | mdmp::SocketBit(0)));
        w.For(600);
        CHECK(BuildNext(w, b, all));
        CHECK(w.Until([&] { return b.Heard("Gotowe: Dom prosty.") && SiteSays(b, "complete") == "true"; }));
        CHECK(Carried(kBogdan)["stick"] == 3 && Carried(kBogdan)["plank"] == 1 && StacksOf(kBogdan, "hammer") == "2x1 ");
        CHECK(Progress(kBogdan, "technology", "building") == 600);
        // the finished one has no sign of a building site over it
        CHECK(w.Until([&] { return AllMarked(b, "Plac budowy: Dom prosty").empty() && SignAt(b, 1300); }));
        b.client.UiEvent(kSite, "close");
        CHECK(w.Until([&] { return !b.Open(kSite); }));

        // ---- a second one: the materials run out; no third ----
        b.Move(2000, 0, 0, 0);
        w.For(600);
        CHECK(AskHouse(w, b));
        Answer(w, b, 2500, 0, 0);
        CHECK(w.Until([&] { return BuildingAt(b, 2500) && Marked(b, "Plac budowy: Dom prosty"); }));
        w.For(700);
        b.client.Interact(Marked(b, "Plac budowy: Dom prosty"));
        CHECK(w.Until([&] { return b.Open(kSite) && b.Shows(kSite, "Drewno 0/2 (masz 1)"); }));
        b.client.UiEvent(kSite, "next");
        CHECK(w.Until([&] { return SiteSays(b, "working") == "true"; }));
        w.Advance(3000);
        CHECK(w.Until([&] { return Brought() == 2 && !Carried(kBogdan).count("wood"); }));
        CHECK(Carried(kBogdan)["rock"] == 1 && Built(b, 2500, 0));
        b.client.UiEvent(kSite, "close");
        w.For(600);
        Press(b, "b");
        CHECK(w.Until([&] { return b.Open(kBuildMenu); }));
        b.client.UiEvent(kBuildMenu, "select_House1");
        CHECK(w.Until([&] { return b.Shows(kBuildMenu, "Masz już najwięcej budynków, ile można."); }));
        b.client.UiEvent(kBuildMenu, "close");

        // ---- who comes later sees them as they are, and may not take another's down ----
        Player late("sasiad");
        late.Move(700, 0, 0, 0);
        CHECK(Enter(w, late, "Sasiad", "Sasiedzki", "Stach"));
        CHECK(w.Until([&] { return late.buildings.size() == 2 && late.gone == b.gone && SignAt(late, 1300); }));
        CHECK(Built(late, 1300, all));
        w.For(700);
        late.client.Interact(SignAt(late, 1300));
        CHECK(w.Until([&] { return late.Open(kSite); }));
        CHECK(SiteSays(late, "canDemolish") == "false" && SiteSays(late, "complete") == "true");
        late.client.UiEvent(kSite, "demolish");
        late.client.UiEvent(kSite, "demolish_confirm");
        w.For(600);
        CHECK(BuildingRows() == 2 && late.buildings.size() == 2);
        late.client.UiEvent(kSite, "close");

        // ---- dying ends a placing ----
        w.For(600);
        CHECK(AskHouse(w, late));
        CHECK(w.server.Kill(w.Named("Sasiad")->serial, "test"));
        CHECK(w.Until([&] { return PlacingNow(late).empty() && late.Heard("Stawianie anulowane."); }));
        CHECK(w.lua->Errors() == 0);
        w.Leave(late);
        w.Leave(b);
    }
    // ---- after a restart of the server they stand as they did ----
    {
        World w("off", settings);
        Player b("budowniczy2");
        b.Move(700, 0, 0, 0);
        CHECK(w.Join(b, "Budek"));
        CHECK(Account(w, b, "login", "Budowlaniec"));
        b.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return b.buildings.size() == 2 && b.gone.size() >= 2; }));
        CHECK(Built(b, 1300, all) && Built(b, 2500, 0));
        CHECK(w.Until([&] { return SignAt(b, 1300) && SignAt(b, 2500); }));
        // what was brought waits there still
        b.Move(2000, 0, 0, 0);
        w.For(700);
        b.client.Interact(SignAt(b, 2500));
        CHECK(w.Until([&] { return b.Open(kSite) && b.Shows(kSite, "Drewno 1/2 (masz 0)"); }));
        CHECK(Brought() == 2);
        b.client.UiEvent(kSite, "close");
        CHECK(w.Until([&] { return !b.Open(kSite); }));
        b.Move(700, 0, 0, 0);
        w.For(600);
        // the gathering restarted takes what depends on it with it, and all of it comes back
        CHECK(w.lua->RestartResource("rp_gathering"));
        w.For(1500);
        CHECK(w.Until([&] {
            return b.buildings.size() == 2 && Built(b, 1300, all) && Gone(b, "T_Stick_C", 1550, 0) && SignAt(b, 1300);
        }));

        // ---- the staff takes the nearest down ----
        w.server.ChangeGroup("Budowlaniec", "admin", true);
        w.For(600);
        b.Move(2400, 0, 0, 0);
        w.For(600);
        CHECK(Chat(w, b, "/rozbierz"));
        CHECK(w.Until([&] { return b.Heard("Rozebrano: Dom prosty (Bogdan Głodny)."); }));
        CHECK(w.Until([&] { return b.buildings.size() == 1 && BuildingRows() == 1 && Brought() == 0; }));
        // ---- and its owner their own, after being asked ----
        b.Move(700, 0, 0, 0);
        w.For(700);
        b.client.Interact(SignAt(b, 1300));
        CHECK(w.Until([&] { return b.Open(kSite); }));
        b.client.UiEvent(kSite, "demolish_confirm");  // not asked yet
        w.For(500);
        CHECK(BuildingRows() == 1);
        b.client.UiEvent(kSite, "demolish");
        CHECK(w.Until([&] { return SiteSays(b, "confirm") == "true"; }));
        b.client.UiEvent(kSite, "demolish_confirm");
        CHECK(w.Until([&] { return b.buildings.empty() && BuildingRows() == 0 && !b.Open(kSite); }));
        CHECK(w.Until([&] { return b.gone.empty(); }));  // what stood under it is there again
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(items);
    fs::remove(catalog);
    fs::remove_all(world);
    // ---- without the catalog there is nothing to build ----
    {
        World w("off", Still());
        Player p("bezdomow");
        CHECK(Enter(w, p, "Bezdomny", "Bezdomek", "Beno"));
        CHECK(w.Until([&] { return p.Wants("b"); }));
        w.For(600);
        Press(p, "b");
        CHECK(w.Until([&] { return p.Shows(kBuildMenu, "Ten serwer nie ma budynków z gry."); }));
        CHECK(p.buildings.empty() && w.lua->Errors() == 0);
    }
}

// ---- furniture (rp_furniture), in a house of the building catalog ----
// the heavy chest asks technology nobody has here, the statue takes an item there is not
const char* const kFurnitureCatalog = R"JSON({"format":1,"furniture":[
{"row":"SimpleChest","name":"Prosta skrzynia","group":"chest","kind":"chest","slots":5,"floor":true,"needs":[["plank",2]]},
{"row":"HeavyChest","name":"Ciezka skrzynia","group":"chest","kind":"chest","floor":true,"needs":[["plank",1]],"tech":["building",20]},
{"row":"SimpleBed","name":"Proste lozko","group":"bed","kind":"bed","floor":true,"needs":[["stick",1]]},
{"row":"SimpleCampfire","name":"Male ognisko","group":"fire","kind":"workshop","workshop":"campfire","landscape":true,"floor":true,"needs":[["stick",2]]},
{"row":"SimpleWoodenTable","name":"Prosty stol","group":"seats","kind":"decor","needs":[["plank",1]]},
{"row":"Privy","name":"Wychodek","group":"decor","kind":"decor","landscape":true,"needs":[["plank",1]]},
{"row":"Shelf_A","name":"Polka","group":"light","kind":"decor","wall":true,"needs":[["plank",1]]},
{"row":"Anvil","name":"Kowadlo","group":"workshop","kind":"workshop","workshop":"anvil","floor":true,"needs":[]},
{"row":"Statue","name":"Posag","group":"decor","kind":"decor","floor":true,"needs":[["nothing_there",1]]}]})JSON";

const std::string kFurnitureMenu = "rp_furniture:ui/furniture.rml";
const std::string kPieceWindow = "rp_furniture:ui/piece.rml";
const std::string kChestWindow = "rp_furniture:ui/chest.rml";
const std::string kCraftWindow = "rp_crafting:ui/crafting.rml";

int64_t PieceRows() { return Counted("SELECT COUNT(*) FROM rp_furniture"); }
int64_t InChest(int number, const std::string& item) {
    return Counted("SELECT COALESCE(SUM(i.amount), 0) FROM mdmp_items i JOIN mdmp_containers c ON c.id = i.container "
                   "WHERE c.`key` = 'rp:furniture:" + std::to_string(number) + "' AND i.item = '" + item + "'");
}
const mdmp::Building* PieceAt(const Player& p, float x, float y) {
    for (const auto& [id, one] : p.buildings)
        if (one.furniture && std::abs(one.x - x) < 1 && std::abs(one.y - y) < 1) return &one;
    return nullptr;
}
// the place over a piece at that x and y, by what its prompt says
uint32_t PromptAt(const Player& p, float x, float y, const std::string& says) {
    for (const auto& [id, place] : p.places)
        if (std::abs(place.x - x) < 1 && std::abs(place.y - y) < 1 && place.prompt.find(says) != std::string::npos)
            return id;
    return 0;
}
// B, "Meble", the piece chosen and "Postaw": the player is asked to place it
bool AskPiece(World& w, Player& p, const std::string& row) {
    w.For(600);
    p.events.clear();
    Press(p, "b");
    if (!w.Until([&] { return p.Open(kBuildMenu); })) return false;
    p.client.UiEvent(kBuildMenu, "furniture");
    if (!w.Until([&] { return p.Open(kFurnitureMenu) && !p.Open(kBuildMenu); })) return false;
    p.client.UiEvent(kFurnitureMenu, "select_" + row);
    if (!w.Until([&] { return p.Shows(kFurnitureMenu, "\"selected\":\"" + row + "\""); })) return false;
    p.client.UiEvent(kFurnitureMenu, "place_" + row);
    return w.Until([&] { return !p.Open(kFurnitureMenu) && PlacingNow(p) == row; });
}
void PutPiece(World& w, Player& p, const std::string& row, float x, float y) {
    w.For(700);
    p.client.Placed(true, row, x, y, -90, 15);
}
bool Interact(World& w, Player& p, uint32_t object, const std::string& window) {
    w.For(700);
    p.client.Interact(object);
    return w.Until([&] { return p.Open(window); });
}
// ... a piece's: its place is shown again only once the server knows the character is near it
bool Use(World& w, Player& p, float x, float y, const std::string& says, const std::string& window) {
    return w.Until([&] { return PromptAt(p, x, y, says) != 0; }) && Interact(w, p, PromptAt(p, x, y, says), window);
}

// ---- farming (rp_farming), with made-up plants ----
const char* const kFarmItems = R"JSON({"format":1,"items":[
{"id":"woodenhoe","row":"WoodenHoe","name":"Motyka","weight":2000,"category":"tools","tool":"hoe","wear":20},
{"id":"simplesack","row":"SimpleSack","name":"Worek","weight":150,"category":"tools","tool":"bag","wear":30},
{"id":"stonesickle","row":"StoneSickle","name":"Sierp","weight":750,"category":"tools","tool":"scythe","wear":25},
{"id":"fertilizer","row":"Fertilizer","name":"Nawóz","weight":500,"category":"crafting","model":true},
{"id":"wheatgrain","row":"WheatGrain","name":"Ziarno pszenicy","weight":10,"category":"crafting"},
{"id":"wheat","row":"Wheat","name":"Pszenica","weight":60,"category":"crafting"},
{"id":"ryegrain","row":"RyeGrain","name":"Ziarno żyta","weight":10,"category":"crafting"},
{"id":"rye","row":"Rye","name":"Żyto","weight":60,"category":"crafting"},
{"id":"onionseed","row":"OnionSeed","name":"Nasiono cebuli","weight":10,"category":"crafting"},
{"id":"onion","row":"Onion","name":"Cebula","weight":100,"category":"crafting"},
{"id":"log","row":"Log","name":"Kłoda","weight":2000,"category":"crafting"},
{"id":"stick","row":"Stick","name":"Patyk","weight":100,"category":"crafting"},
{"id":"rock","row":"Rock","name":"Kamień","weight":500,"category":"crafting"},
{"id":"plank","row":"Plank","name":"Deska","weight":900,"category":"crafting"}]})JSON";
const char* const kCrops = R"JSON({"format":1,"crops":[
{"row":"WheatSeed","seed":1,"name":"Pszenica","item":"wheatgrain","plans":[{"season":"spring","stages":[
 {"stage":1,"gives":[]},{"stage":2,"gives":[]},{"stage":3,"gives":[["wheat",2,2]]},{"stage":4,"gives":[]}]}]},
{"row":"RyeSeed","seed":3,"name":"Żyto","item":"ryegrain","plans":[{"season":"autumn","stages":[
 {"stage":10,"gives":[]},{"stage":11,"gives":[]},{"stage":12,"gives":[["rye",1,2]]},{"stage":13,"gives":[]}]}]},
{"row":"OnionSeed","seed":6,"name":"Cebula","item":"onionseed","plans":[{"season":"spring","stages":[
 {"stage":25,"gives":[]},{"stage":26,"gives":[["onion",3,3],["onionseed",1,1]]},{"stage":27,"gives":[]}]}]},
{"row":"Nonsense","seed":99,"name":"Nic","item":"onionseed","plans":[]}]})JSON";

const std::string kFieldWindow = "rp_farming:ui/field.rml";
// a digit a square of the player's only field: its state
std::string States(const Player& p) {
    if (p.fields.size() != 1) return "(" + std::to_string(p.fields.size()) + " fields)";
    std::string out;
    for (const mdmp::FieldSquare& square : p.fields.begin()->second.squares) out += static_cast<char>('0' + square.state);
    return out;
}
bool Square(const Player& p, int index, int state, int seed, int stage) {
    if (p.fields.size() != 1) return false;
    const auto& squares = p.fields.begin()->second.squares;
    return squares[index].state == state && squares[index].seed == seed && squares[index].stage == stage;
}
// the world's time goes on until that holds
bool Worked(World& w, const std::function<bool()>& done) {
    for (int i = 0; i < 80 && !done(); i++) w.Advance(500);
    return w.Until(done, 1000);
}
void Work(World& w, Player& p, int square) {
    w.For(700);
    p.client.UseField(p.fields.empty() ? 0 : p.fields.begin()->first, square);
}
// B, "Pole": the player is asked to mark a field out
bool AskField(World& w, Player& p) {
    w.For(600);
    p.events.clear();
    Press(p, "b");
    if (!w.Until([&] { return p.Open(kBuildMenu); })) return false;
    p.client.UiEvent(kBuildMenu, "field");
    return w.Until([&] { return !p.Open(kBuildMenu) && PlacingNow(p) == "Field"; });
}
void MarkOut(World& w, Player& p, float x, float y, int across, int along) {
    w.For(700);
    p.client.Placed(true, "Field", x, y, -90, 0, across, along);
}

void TestFarming() {
    const std::string kFarmer = "Roman Głodny";
    const fs::path items = g_root / "data" / "rp_inventory" / "items.json";
    const fs::path buildings = g_root / "data" / "rp_building" / "buildings.json";
    const fs::path crops = g_root / "data" / "rp_farming" / "crops.json";
    fs::create_directories(items.parent_path());
    fs::create_directories(buildings.parent_path());
    fs::create_directories(crops.parent_path());
    std::ofstream(items, std::ios::binary | std::ios::trunc) << kFarmItems;
    std::ofstream(buildings, std::ios::binary | std::ios::trunc) << kBuildings;
    std::ofstream(crops, std::ios::binary | std::ios::trunc) << kCrops;
    {  // the world's days from the first (spring) again, and no fields of before
        mdmp::db::Database database;
        std::string error;
        if (mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error))
            database.Run({"DELETE FROM rp_days", {}});
    }
    auto settings = Still();
    settings["rp_inventory.starterKit"] =
        "woodenhoe:1 simplesack:1 stonesickle:1 wheatgrain:3 onionseed:1 ryegrain:2 fertilizer:2 coin:5";
    settings["rp_world.dayMinutes"] = "0";
    settings["rp_farming.ploughSeconds"] = "2";
    settings["rp_farming.sowSeconds"] = "1";
    settings["rp_farming.harvestSeconds"] = "1";
    settings["rp_farming.maxPerPlayer"] = "1";
    settings["rp_farming.maxSide"] = "4";
    settings["rp_farming.maxSquares"] = "6";
    settings["rp_building.protectValley"] = "5000 0 300";
    {
        World w("off", settings);
        Player r("rolnik");
        r.Move(700, 0, 0, 0);
        CHECK(Count("the game's field plants: 3") >= 1);
        CHECK(Enter(w, r, "Rolnik", "Rolniczy", "Roman"));
        CHECK(w.Until([&] { return r.Wants("b") && Carried(kFarmer)["wheatgrain"] == 3; }));
        CHECK(w.Until([&] {
            const ClientEvent* e = r.Last(Type::FieldPrompts);
            return e && e->fieldPrompts[1].find("Zaorz") == 0 && e->fieldPrompts[3] == "Zasiej" && e->fieldPrompts[0].empty();
        }));
        // farm buildings ask the points the fields give
        Press(r, "b");
        CHECK(w.Until([&] { return r.Open(kBuildMenu) && r.Shows(kBuildMenu, "\"fields\":true"); }));
        r.client.UiEvent(kBuildMenu, "group_farm");
        r.client.UiEvent(kBuildMenu, "select_HenHouse");
        CHECK(w.Until([&] { return r.Shows(kBuildMenu, "Za mało punktów technologii (Rolnictwo 30)."); }));
        r.client.UiEvent(kBuildMenu, "close");
        CHECK(w.Until([&] { return !r.Open(kBuildMenu); }));

        // ---- marking out: not asked for, too big, in a protected place, then well ----
        MarkOut(w, r, 1000, -300, 3, 2);
        w.For(500);
        CHECK(r.fields.empty() && Counted("SELECT COUNT(*) FROM rp_fields") == 0);
        CHECK(AskField(w, r));
        CHECK(r.Last(Type::Placing)->placeFlags & mdmp::kPlaceField);
        CHECK(w.Until([&] { return r.Shows(kHud, "Wytyczasz pole"); }));
        MarkOut(w, r, 1000, -300, 5, 2);
        CHECK(w.Until([&] { return r.Heard("Za duże pole") && !r.Shows(kHud, "Wytyczasz pole"); }));
        CHECK(AskField(w, r));
        MarkOut(w, r, 1000, -300, 3, 1);  // one square wide: the platform has no such field, the client does not send it
        w.For(500);
        CHECK(PlacingNow(r) == "Field" && r.fields.empty() && Counted("SELECT COUNT(*) FROM rp_fields") == 0);
        r.client.Placed(false, "Field", 0, 0, 0, 0);
        CHECK(w.Until([&] { return r.Heard("Wytyczanie anulowane."); }));
        CHECK(AskField(w, r));
        MarkOut(w, r, 1000, -300, 4, 2);
        CHECK(w.Until([&] { return r.Heard("Za duże pole"); }));
        r.Move(4500, 0, 0, 0);
        CHECK(AskField(w, r));
        MarkOut(w, r, 4800, -100, 2, 2);
        CHECK(w.Until([&] { return r.Heard("Tu nie wolno: to chronione miejsce."); }));
        r.Move(700, 0, 0, 0);
        CHECK(AskField(w, r));
        r.client.Placed(false, "Field", 0, 0, 0, 0);
        CHECK(w.Until([&] { return r.Heard("Wytyczanie anulowane."); }));
        CHECK(AskField(w, r));
        MarkOut(w, r, 1012, -310, 3, 2);  // a corner off the game's grid is taken to it
        CHECK(w.Until([&] { return States(r) == "111111" && Marked(r, "Pole: Roman Głodny") != 0; }));
        CHECK(r.fields.size() == 1 && r.fields.begin()->second.x == 1000 && r.fields.begin()->second.y == -300);
        CHECK(Counted("SELECT COUNT(*) FROM rp_fields") == 1);
        w.For(600);
        Press(r, "b");
        CHECK(w.Until([&] { return r.Open(kBuildMenu); }));
        r.client.UiEvent(kBuildMenu, "field");
        CHECK(w.Until([&] { return r.Heard("Masz już najwięcej pól, ile można."); }));
        // nothing is built on a field
        CHECK(AskHouse(w, r));
        Answer(w, r, 1300, -100, 0);
        CHECK(w.Until([&] { return r.Heard("Tu jest pole."); }));
        CHECK(r.buildings.empty());

        // ---- another's field ----
        Player s("sasiad");
        s.Move(1100, -200, 0, 0);
        CHECK(Enter(w, s, "Sasiad", "Sasiadek", "Sabina"));
        CHECK(w.Until([&] { return States(s) == "111111"; }));
        Work(w, s, 0);
        CHECK(w.Until([&] { return s.Heard("To pole należy do: Roman Głodny."); }));

        // ---- manuring with fertilizer in the hand, then the hoe: on to the squares within reach ----
        r.Move(1100, -200, 0, 0);
        w.For(600);
        Press(r, "i");
        CHECK(w.Until([&] { return r.Open(kBag) && !RowId(r, "items", "Nawóz").empty(); }));
        const std::string fertilizer = RowId(r, "items", "Nawóz");
        Click(r, "select_" + fertilizer);
        w.For(300);
        Click(r, "hold_" + fertilizer);
        CHECK(w.Until([&] { return Said(r, "held") == "true"; }));
        Click(r, "close");
        CHECK(w.Until([&] { return !r.Open(kBag); }));
        Work(w, r, 0);
        CHECK(w.Until([&] { return r.Shows(kWork, "Nawozisz"); }));
        CHECK(Worked(w, [&] { return States(r) == "221111" && !r.Shows(kWork, "Nawozisz"); }));
        CHECK(!Carried(kFarmer).count("fertilizer"));
        Work(w, r, 0);
        CHECK(w.Until([&] { return r.Shows(kWork, "Orzesz"); }));
        CHECK(Worked(w, [&] { return States(r) == "333311" && !r.Shows(kWork, "Orzesz"); }));
        CHECK(States(s) == "333311");

        // ---- sowing: two seeds of the season, so one is chosen; one running out starts no other ----
        Work(w, r, 0);
        CHECK(w.Until([&] { return r.Open(kFieldWindow) && r.Shows(kFieldWindow, "Wybierz, co siać."); }));
        CHECK(w.Until([&] { return r.Shows(kFieldWindow, "Cebula (Nasiono cebuli: 1)"); }));
        CHECK(r.Shows(kFieldWindow, "sieje się jesienią") && r.Shows(kFieldWindow, "Roman Głodny"));
        r.client.UiEvent(kFieldWindow, "seed_WheatSeed");
        CHECK(w.Until([&] { return r.Shows(kFieldWindow, "Siejesz: Pszenica."); }));
        r.client.UiEvent(kFieldWindow, "close");
        CHECK(w.Until([&] { return !r.Open(kFieldWindow); }));
        Work(w, r, 0);
        CHECK(Worked(w, [&] { return States(r) == "444311" && !r.Shows(kWork, "Siejesz"); }));
        CHECK(Square(r, 0, 4, 1, 1) && !Carried(kFarmer).count("wheatgrain") && Carried(kFarmer)["onionseed"] == 1);
        r.Move(1300, 0, 0, 0);
        w.For(600);
        Work(w, r, 3);
        CHECK(Worked(w, [&] { return Square(r, 3, 4, 6, 25) && !r.Shows(kWork, "Siejesz"); }));
        r.Move(1100, -200, 0, 0);
        w.For(600);
        Work(w, r, 0);
        CHECK(w.Until([&] { return r.Heard("Rośnie: Pszenica, zbiór jesienią."); }));

        // ---- a season goes by: the onion is ready, the wheat not yet ----
        w.server.ChangeGroup("Rolniczy", "admin", true);
        w.For(600);
        CHECK(Chat(w, r, "/pora lato"));
        CHECK(Worked(w, [&] { return Square(r, 0, 4, 1, 2) && Square(r, 3, 5, 6, 26); }));
        r.Move(1300, 0, 0, 0);
        w.For(600);
        Work(w, r, 3);
        CHECK(Worked(w, [&] { return Square(r, 3, 1, 0, 0); }));
        CHECK(w.Until([&] { return Carried(kFarmer)["onion"] == 3 && Carried(kFarmer)["onionseed"] == 1; }));
        // the post by the field tells of it
        r.Move(850, -450, 0, 0);
        w.For(600);
        CHECK(Interact(w, r, Marked(r, "Pole: Roman Głodny"), kFieldWindow));
        CHECK(w.Until([&] { return r.Shows(kFieldWindow, "3 × Pszenica: rośnie, zbiór jesienią"); }));
        r.client.UiEvent(kFieldWindow, "close");
        CHECK(w.lua->Errors() == 0);
    }
    // ---- after a restart: the field as it was; autumn, the harvest ----
    {
        World w("off", settings);
        Player r("rolnik2");
        r.Move(1100, -200, 0, 0);
        CHECK(w.Join(r, "Rolnik"));
        CHECK(Account(w, r, "login", "Rolniczy"));
        r.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return r.Open(kNeeds); }));
        CHECK(w.Until([&] { return States(r) == "444111" && Square(r, 0, 4, 1, 2); }));
        w.server.ChangeGroup("Rolniczy", "admin", true);
        w.For(600);
        CHECK(Chat(w, r, "/pora jesien"));
        CHECK(Worked(w, [&] { return States(r) == "555111" && Square(r, 0, 5, 1, 3); }));
        Work(w, r, 0);
        CHECK(Worked(w, [&] { return States(r) == "111111" && !r.Shows(kWork, "Zbierasz"); }));
        // two squares were manured: half as much again from each
        CHECK(w.Until([&] { return Carried(kFarmer)["wheat"] == 8; }));
        CHECK(Counted("SELECT amount FROM rp_progress WHERE kind = 'technology' AND name = 'farming'") > 0);
        CHECK(Counted("SELECT COUNT(*) FROM rp_squares") == 0);

        // ---- rye, sown in autumn, left on the field until it withers ----
        r.Move(1300, 0, 0, 0);
        w.For(600);
        Work(w, r, 3);
        CHECK(Worked(w, [&] { return States(r) == "333333"; }));
        w.For(700);
        Work(w, r, 3);
        CHECK(Worked(w, [&] { return States(r) == "343433" && !r.Shows(kWork, "Siejesz"); }));
        CHECK(Square(r, 3, 4, 3, 10) && !Carried(kFarmer).count("ryegrain"));
        CHECK(Chat(w, r, "/pora wiosna"));
        CHECK(Worked(w, [&] { return Square(r, 3, 5, 3, 12); }));
        CHECK(Chat(w, r, "/pora jesien"));
        CHECK(Worked(w, [&] { return Square(r, 3, 1, 0, 0); }));
        CHECK(w.Until([&] { return Counted("SELECT COUNT(*) FROM rp_squares WHERE kind = 'sown'") == 0; }));

        // ---- removing it ----
        r.Move(850, -450, 0, 0);
        w.For(600);
        CHECK(w.Until([&] { return Marked(r, "Pole: Roman Głodny") != 0; }));
        CHECK(Interact(w, r, Marked(r, "Pole: Roman Głodny"), kFieldWindow));
        r.client.UiEvent(kFieldWindow, "remove_confirm");  // not without asking first
        w.For(500);
        CHECK(r.fields.size() == 1);
        r.client.UiEvent(kFieldWindow, "remove");
        CHECK(w.Until([&] { return r.Shows(kFieldWindow, "\"confirm\":true"); }));
        r.client.UiEvent(kFieldWindow, "remove_confirm");
        CHECK(w.Until([&] { return r.fields.empty() && !r.Open(kFieldWindow) && Marked(r, "Pole: Roman Głodny") == 0; }));
        CHECK(Counted("SELECT COUNT(*) FROM rp_fields") == 0 && Counted("SELECT COUNT(*) FROM rp_squares") == 0);
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(crops);
}

const char* const kHouseRecipes = R"JSON({"format":1,"recipes":[
{"id":"roast","gives":[["rock",1]],"needs":[["stick",1]],"time":1},
{"id":"twine","gives":[["stick",1]],"needs":[],"time":1}],
"categories":[{"id":"Roasting","recipes":["roast"]},{"id":"Handcrafts","recipes":["twine"]}]})JSON";

void TestFurniture() {
    const std::string kOwner = "Meblarz Głodny";
    const fs::path items = g_root / "data" / "rp_inventory" / "items.json";
    const fs::path buildings = g_root / "data" / "rp_building" / "buildings.json";
    const fs::path catalog = g_root / "data" / "rp_furniture" / "furniture.json";
    fs::create_directories(items.parent_path());
    fs::create_directories(buildings.parent_path());
    fs::create_directories(catalog.parent_path());
    const fs::path recipes = g_root / "data" / "rp_crafting" / "recipes.json";
    fs::create_directories(recipes.parent_path());
    std::ofstream(items, std::ios::binary | std::ios::trunc) << kBuildItems;
    std::string houses = kBuildings;
    const size_t house1 = houses.find("\"row\":\"House1\",");
    CHECK(house1 != std::string::npos);
    houses.insert(house1, "\"makes\":[\"roast\",\"twine\",\"nothing\"],");
    std::ofstream(buildings, std::ios::binary | std::ios::trunc) << houses;
    std::ofstream(recipes, std::ios::binary | std::ios::trunc) << kHouseRecipes;
    std::ofstream(catalog, std::ios::binary | std::ios::trunc) << kFurnitureCatalog;
    auto settings = Still();
    settings["rp_inventory.starterKit"] = "wood:2 rock:11 stick:10 plank:8 hammer:1 coin:1";
    settings["rp_building.partSeconds"] = "1";
    settings["rp_building.technology"] = "false";
    settings["rp_building.protectValley"] = "5000 0 300";
    const uint64_t all = 1 | mdmp::SocketBit(0) | mdmp::SocketBit(3);
    {
        World w("off", settings);
        Player b("meblarz");
        b.Move(700, 0, 0, 0);
        CHECK(Count("the game's furniture: 8 (1 cannot be used here)") >= 1);
        CHECK(Count("buildings that work as workshops: House1 (Ognisko)") >= 1);
        CHECK(Enter(w, b, "Meblek", "Meblarski", "Meblarz"));
        CHECK(w.Until([&] { return b.Wants("b") && Carried(kOwner)["plank"] == 8; }));
        CHECK(w.Until([&] { return b.Carry() == "log"; }));  // the starter kit's logs: put down for the work
        Press(b, "i");
        CHECK(w.Until([&] { return b.Open(kBag); }));
        Click(b, "uncarry");
        CHECK(w.Until([&] { return b.Carry().empty(); }));
        Press(b, "i");
        CHECK(w.Until([&] { return !b.Open(kBag); }));

        // ---- a house to furnish: finished first ----
        CHECK(AskHouse(w, b));
        Answer(w, b, 1300, 0, 90);
        CHECK(w.Until([&] { return BuildingAt(b, 1300) && Marked(b, "Plac budowy: Dom prosty"); }));
        CHECK(Interact(w, b, Marked(b, "Plac budowy: Dom prosty"), kSite));
        w.For(600);
        CHECK(BuildNext(w, b, 1));
        b.Move(1100, 0, 0, 0);
        w.For(600);

        // ---- the menu: from the building window, back to it, what is barred, what hangs on walls is not there ----
        b.client.UiEvent(kSite, "close");
        w.For(600);
        Press(b, "b");
        CHECK(w.Until([&] { return b.Open(kBuildMenu) && b.Shows(kBuildMenu, "\"furniture\":true"); }));
        b.client.UiEvent(kBuildMenu, "furniture");
        CHECK(w.Until([&] { return b.Open(kFurnitureMenu) && b.Shows(kFurnitureMenu, "Łóżka"); }));
        CHECK(b.Last(Type::UiShow, kFurnitureMenu)->modal && !b.Shows(kFurnitureMenu, "Światło"));
        b.client.UiEvent(kFurnitureMenu, "group_chest");
        CHECK(w.Until([&] { return b.Shows(kFurnitureMenu, "Ciezka skrzynia"); }));
        b.client.UiEvent(kFurnitureMenu, "select_HeavyChest");
        CHECK(w.Until([&] { return b.Shows(kFurnitureMenu, "Za mało punktów technologii (Budownictwo 20)."); }));
        b.client.UiEvent(kFurnitureMenu, "place_HeavyChest");
        b.client.UiEvent(kFurnitureMenu, "group_workshop");
        b.client.UiEvent(kFurnitureMenu, "select_Anvil");
        CHECK(w.Until([&] { return b.Shows(kFurnitureMenu, "Brakuje: Drewno 2."); }));
        CHECK(PlacingNow(b) != "HeavyChest");
        b.client.UiEvent(kFurnitureMenu, "buildings");
        CHECK(w.Until([&] { return b.Open(kBuildMenu) && !b.Open(kFurnitureMenu); }));
        b.client.UiEvent(kBuildMenu, "close");

        // ---- not in an unfinished house, not a chest outdoors ----
        CHECK(AskPiece(w, b, "SimpleChest"));
        CHECK(b.Last(Type::Placing)->placeFlags == mdmp::kPlaceFurniture);
        PutPiece(w, b, "SimpleChest", 1200, 50);
        CHECK(w.Until([&] { return b.Heard("Najpierw dokończ ten budynek."); }));
        CHECK(PieceRows() == 0 && Carried(kOwner)["plank"] == 8);
        b.Move(700, 0, 0, 0);
        CHECK(Interact(w, b, SignAt(b, 1300), kSite));
        w.For(600);
        CHECK(BuildNext(w, b, 1 | mdmp::SocketBit(0)));
        w.For(600);
        CHECK(BuildNext(w, b, all));
        b.client.UiEvent(kSite, "close");
        w.For(600);
        // the finished house's place gives way to the furniture in it; a building site's did not
        CHECK(w.Until([&] { return SignAt(b, 1300) && b.places[SignAt(b, 1300)].fallback; }));
        CHECK(b.places[SignAt(b, 1300)].prompt.rfind("Pracuj: Dom prosty", 0) == 0);

        // ---- finished, it is the workshop of what is made in it ----
        Press(b, "b");
        CHECK(w.Until([&] { return b.Open(kBuildMenu); }));
        b.client.UiEvent(kBuildMenu, "select_House1");
        CHECK(w.Until([&] { return b.Shows(kBuildMenu, "\"worksAs\":\"Ognisko\""); }));
        b.client.UiEvent(kBuildMenu, "close");
        CHECK(w.Until([&] { return !b.Open(kBuildMenu); }));
        CHECK(Interact(w, b, SignAt(b, 1300), kSite));
        CHECK(w.Until([&] { return SiteSays(b, "works") == "true" && b.Shows(kSite, "Ognisko"); }));
        b.client.UiEvent(kSite, "work_anvil");  // not what is made here
        w.For(500);
        CHECK(b.Open(kSite) && !b.Open(kCraftWindow));
        b.client.UiEvent(kSite, "work_campfire");
        CHECK(w.Until([&] { return b.Open(kCraftWindow) && b.Shows(kCraftWindow, "Ognisko") && !b.Open(kSite); }));
        const int64_t stones = Carried(kOwner)["rock"], twigs = Carried(kOwner)["stick"];
        b.client.UiEvent(kCraftWindow, "select_roast");
        w.For(400);
        b.client.UiEvent(kCraftWindow, "craft_roast", {{"amount", "1"}});
        w.For(300);
        w.Advance(1500);
        CHECK(w.Until([&] { return Carried(kOwner)["rock"] == stones + 1 && Carried(kOwner)["stick"] == twigs - 1; }));
        b.client.UiEvent(kCraftWindow, "close");
        CHECK(w.Until([&] { return !b.Open(kCraftWindow); }));
        const int64_t planks = Carried(kOwner)["plank"], sticks = Carried(kOwner)["stick"];
        CHECK(planks == 7 && sticks == 7);
        CHECK(AskPiece(w, b, "SimpleChest"));
        PutPiece(w, b, "SimpleChest", 700, 400);
        CHECK(w.Until([&] { return b.Heard("Ten mebel stoi tylko w twoim gotowym budynku."); }));
        // too far from the character
        CHECK(AskPiece(w, b, "SimpleChest"));
        PutPiece(w, b, "SimpleChest", 1500, 100);
        CHECK(w.Until([&] { return b.Heard("Za daleko."); }));
        CHECK(PieceRows() == 0 && Carried(kOwner)["plank"] == planks);

        // ---- a chest in the house ----
        b.Move(1100, 0, 0, 0);
        CHECK(AskPiece(w, b, "SimpleChest"));
        CHECK(w.Until([&] { return b.Shows(kHud, "Stawiasz: Prosta skrzynia"); }));
        PutPiece(w, b, "SimpleChest", 1200, 50);
        CHECK(w.Until([&] { return b.Heard("Postawione: Prosta skrzynia."); }));
        CHECK(w.Until([&] { return PieceAt(b, 1200, 50) && PromptAt(b, 1200, 50, "Otwórz: Prosta skrzynia"); }));
        CHECK(PieceRows() == 1 && Counted("SELECT building FROM rp_furniture") == 1);
        CHECK(Carried(kOwner)["plank"] == planks - 2 && PieceAt(b, 1200, 50)->row == "SimpleChest");
        CHECK(std::abs(PieceAt(b, 1200, 50)->yaw - 15) < 0.01f);

        // ---- a campfire: in the house or out; a table with no rules: anywhere; the privy: only out ----
        b.Move(700, 0, 0, 0);
        CHECK(AskPiece(w, b, "SimpleCampfire"));
        CHECK(b.Last(Type::Placing)->placeFlags == mdmp::kPlaceFurniture);
        PutPiece(w, b, "SimpleCampfire", 700, 400);
        CHECK(w.Until([&] { return PieceAt(b, 700, 400) != nullptr; }));
        CHECK(AskPiece(w, b, "SimpleWoodenTable"));
        PutPiece(w, b, "SimpleWoodenTable", 710, 400);
        CHECK(w.Until([&] { return b.Heard("Tu już stoi mebel."); }));
        CHECK(AskPiece(w, b, "Privy"));
        CHECK(b.Last(Type::Placing)->placeFlags == (mdmp::kPlaceFurniture | mdmp::kPlaceTerrainOnly));
        b.Move(1100, 0, 0, 0);
        PutPiece(w, b, "Privy", 1400, -100);
        CHECK(w.Until([&] { return b.Heard("Tego nie stawia się w budynku."); }));
        b.Move(4700, 0, 0, 0);
        CHECK(AskPiece(w, b, "SimpleCampfire"));
        PutPiece(w, b, "SimpleCampfire", 5000, 0);
        CHECK(w.Until([&] { return b.Heard("chronione miejsce"); }));
        CHECK(PieceRows() == 2);

        // ---- the chest: things in and out ----
        b.Move(1150, 60, 0, 0);
        CHECK(Use(w, b, 1200, 50, "Otwórz", kChestWindow));
        CHECK(w.Until([&] { return b.Shows(kChestWindow, "\"used\":0"); }));
        const int64_t had = Carried(kOwner)["stick"];
        // the id of the stack of sticks, as the window names it
        std::string stick;
        CHECK(w.Until([&] {
            const std::string window = b.Window(kChestWindow);
            const size_t at = window.find("\"name\":\"Patyk\"");
            if (at == std::string::npos) return false;
            const size_t from = window.rfind('{', at), to = window.find('}', at);
            stick = Part(window.substr(from, to - from + 1), "id");
            return !stick.empty();
        }));
        b.client.UiEvent(kChestWindow, "select_mine_" + stick);
        CHECK(w.Until([&] { return b.Shows(kChestWindow, "\"selectedName\":\"Patyk\""); }));
        b.client.UiEvent(kChestWindow, "put", {{"amount", "3"}});
        CHECK(w.Until([&] { return InChest(1, "stick") == 3 && Carried(kOwner)["stick"] == had - 3; }));
        CHECK(w.Until([&] { return b.Shows(kChestWindow, "Włożone: 3 × Patyk."); }));
        // a chest with things in it is not taken
        b.client.UiEvent(kChestWindow, "take");
        CHECK(w.Until([&] { return b.Shows(kChestWindow, "\"confirm\":true"); }));
        b.client.UiEvent(kChestWindow, "take_confirm");
        CHECK(w.Until([&] { return b.Shows(kChestWindow, "Najpierw opróżnij skrzynię."); }));
        CHECK(PieceRows() == 2 && InChest(1, "stick") == 3);
        b.client.UiEvent(kChestWindow, "close");
        CHECK(w.Until([&] { return !b.Open(kChestWindow); }));

        // ---- another may neither open it, nor take the pieces, nor take the house down with them ----
        Player late("zlodziej");
        late.Move(1150, 40, 0, 0);
        CHECK(Enter(w, late, "Zlodziej", "Zlodziejski", "Zbyszek"));
        CHECK(w.Until([&] { return late.buildings.size() == 3 && PromptAt(late, 1200, 50, "Otwórz"); }));
        w.For(700);
        late.client.Interact(PromptAt(late, 1200, 50, "Otwórz"));
        CHECK(w.Until([&] { return late.Heard("Zamknięte: to nie twoja skrzynia."); }));
        CHECK(!late.Open(kChestWindow));
        CHECK(AskPiece(w, late, "SimpleBed"));
        PutPiece(w, late, "SimpleBed", 1100, -100);
        CHECK(w.Until([&] { return late.Heard("To nie twój budynek."); }));

        // ---- the household: the owner lets the other in; the chest inside opens to it, the pieces stay the owner's ----
        b.Move(1150, 0, 0, 0);
        CHECK(Interact(w, b, SignAt(b, 1300), kSite));
        CHECK(w.Until([&] { return SiteSays(b, "manage") == "true" && SiteSays(b, "closed") == "false"; }));
        b.client.UiEvent(kSite, "household");
        CHECK(w.Until([&] { return SiteSays(b, "household") == "true" && b.Shows(kSite, "Zbyszek Głodny"); }));
        const std::string invited = Part(SiteSays(b, "nearby"), "id");
        CHECK(!invited.empty());
        b.client.UiEvent(kSite, "remove_" + invited);  // not one of them yet: nothing happens
        b.client.UiEvent(kSite, "invite_" + invited);
        CHECK(w.Until([&] {
            return b.Shows(kSite, "Zbyszek Głodny jest teraz domownikiem.") && late.Heard("Jesteś teraz domownikiem");
        }));
        CHECK(Counted("SELECT COUNT(*) FROM rp_building_members") == 1);
        late.client.UiEvent(kSite, "invite_" + invited);  // only the owner manages the household
        late.client.UiEvent(kSite, "lock");
        w.For(500);
        CHECK(SiteSays(b, "closed") == "false");
        late.client.Interact(PromptAt(late, 1200, 50, "Otwórz"));
        CHECK(w.Until([&] { return late.Open(kChestWindow) && late.Shows(kChestWindow, "Patyk"); }));
        CHECK(late.Shows(kChestWindow, "\"canTake\":false"));
        late.client.UiEvent(kChestWindow, "close");
        CHECK(w.Until([&] { return !late.Open(kChestWindow); }));

        // ---- closed to strangers, and the other taken out again: the chest is shut to it, the workshop too ----
        b.client.UiEvent(kSite, "lock");
        CHECK(w.Until([&] { return SiteSays(b, "closed") == "true"; }));
        CHECK(Counted("SELECT closed FROM rp_buildings") == 1);
        b.client.UiEvent(kSite, "remove_" + invited);
        CHECK(w.Until([&] {
            return b.Shows(kSite, "Zbyszek Głodny nie jest już domownikiem.") && late.Heard("Nie jesteś już domownikiem");
        }));
        CHECK(Counted("SELECT COUNT(*) FROM rp_building_members") == 0);
        late.events.clear();
        w.For(1100);  // the same place used again: not sooner than the server lets it
        late.client.Interact(PromptAt(late, 1200, 50, "Otwórz"));
        CHECK(w.Until([&] { return late.Heard("Zamknięte: to nie twoja skrzynia."); }));
        late.Move(1150, 40, 0, 0);
        CHECK(Interact(w, late, SignAt(late, 1300), kSite));
        CHECK(w.Until([&] { return late.Shows(kSite, "Zamknięte: budują i pracują tu tylko domownicy."); }));
        CHECK(SiteSays(late, "manage") == "false");
        late.client.UiEvent(kSite, "work_campfire");
        CHECK(w.Until([&] { return late.Shows(kSite, "Zamknięte: pracują tu tylko domownicy."); }));
        CHECK(!late.Open(kCraftWindow));
        late.client.UiEvent(kSite, "close");
        b.client.UiEvent(kSite, "unlock");
        CHECK(w.Until([&] { return SiteSays(b, "closed") == "false"; }));
        CHECK(Counted("SELECT closed FROM rp_buildings") == 0);
        b.client.UiEvent(kSite, "close");
        CHECK(w.Until([&] { return !b.Open(kSite); }));
        w.Leave(late);

        // ---- the bed: where its owner comes back ----
        b.Move(1100, -50, 0, 0);
        CHECK(AskPiece(w, b, "SimpleBed"));
        PutPiece(w, b, "SimpleBed", 1100, -120);
        CHECK(w.Until([&] { return PromptAt(b, 1100, -120, "Proste lozko"); }));
        CHECK(Use(w, b, 1100, -120, "Proste lozko", kPieceWindow));
        CHECK(b.Shows(kPieceWindow, "\"canSleep\":true") && b.Shows(kPieceWindow, "\"canWork\":false"));
        b.client.UiEvent(kPieceWindow, "sleep");
        CHECK(w.Until([&] { return b.Shows(kPieceWindow, "Po śmierci wrócisz tutaj.") && b.Shows(kPieceWindow, "\"isHome\":true"); }));
        b.client.UiEvent(kPieceWindow, "close");
        b.Move(3000, 3000, 0, 0);
        w.For(800);
        b.events.clear();
        CHECK(w.server.Kill(w.Named("Meblek")->serial, "test"));
        CHECK(w.Until([&] { return b.Open(kDeath); }));
        w.Advance(1500);
        b.client.UiEvent(kDeath, "respawn");
        CHECK(w.Until([&] { return b.Last(Type::EnterWorld) != nullptr; }));
        const ClientEvent* back = b.Last(Type::EnterWorld);
        CHECK(back && std::abs(back->place.x - 1100) < 1 && std::abs(back->place.y + 50) < 1);
        b.Move(1100, -50, 0, 0);
        w.For(1000);
        // taking the bed back gives its materials, and the home is gone with it
        const int64_t before = Carried(kOwner)["stick"];
        CHECK(Use(w, b, 1100, -120, "Proste lozko", kPieceWindow));
        b.client.UiEvent(kPieceWindow, "take_confirm");  // not asked yet
        w.For(500);
        CHECK(PieceRows() == 3);
        b.client.UiEvent(kPieceWindow, "take");
        CHECK(w.Until([&] { return b.Shows(kPieceWindow, "\"confirm\":true"); }));
        b.client.UiEvent(kPieceWindow, "take_confirm");
        CHECK(w.Until([&] { return PieceRows() == 2 && Carried(kOwner)["stick"] == before + 1; }));
        CHECK(w.Until([&] { return !PieceAt(b, 1100, -120) && !PromptAt(b, 1100, -120, "Proste lozko"); }));
        CHECK(Counted("SELECT COUNT(*) FROM rp_homes") == 0);

        // ---- the campfire is a workshop ----
        b.Move(700, 350, 0, 0);
        CHECK(Use(w, b, 700, 400, "Pracuj: Male ognisko", kPieceWindow));
        CHECK(b.Shows(kPieceWindow, "\"canWork\":true"));
        b.client.UiEvent(kPieceWindow, "work");
        CHECK(w.Until([&] { return b.Open(kCraftWindow) && b.Shows(kCraftWindow, "Ognisko") && !b.Open(kPieceWindow); }));
        b.client.UiEvent(kCraftWindow, "close");
        CHECK(w.Until([&] { return !b.Open(kCraftWindow); }));

        // ---- a house with furniture inside is not taken down ----
        b.Move(700, 0, 0, 0);
        CHECK(Interact(w, b, SignAt(b, 1300), kSite));
        b.client.UiEvent(kSite, "demolish");
        CHECK(w.Until([&] { return SiteSays(b, "confirm") == "true"; }));
        b.client.UiEvent(kSite, "demolish_confirm");
        CHECK(w.Until([&] { return SiteSays(b, "message") == "\"Najpierw zabierz meble ze środka.\""; }));
        CHECK(BuildingRows() == 1);
        b.client.UiEvent(kSite, "close");
        w.server.ChangeGroup("Meblarski", "admin", true);
        w.For(600);
        CHECK(Chat(w, b, "/rozbierz"));
        CHECK(w.Until([&] { return b.Heard("Najpierw zabierz meble ze środka."); }));
        CHECK(BuildingRows() == 1 && w.lua->Errors() == 0);
        w.Leave(b);
    }
    // ---- after a restart the pieces and what the chest holds are as they were ----
    {
        World w("off", settings);
        Player b("meblarz2");
        b.Move(1150, 60, 0, 0);
        CHECK(w.Join(b, "Meblek"));
        CHECK(Account(w, b, "login", "Meblarski"));
        b.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return b.buildings.size() == 3 && PieceAt(b, 1200, 50) && PieceAt(b, 700, 400); }));
        CHECK(w.Until([&] { return PromptAt(b, 1200, 50, "Otwórz"); }));
        CHECK(InChest(1, "stick") == 3);
        CHECK(Use(w, b, 1200, 50, "Otwórz", kChestWindow));
        std::string stick;
        CHECK(w.Until([&] {
            const std::string window = b.Window(kChestWindow);
            const size_t theirs = window.find("\"theirs\":[{");
            if (theirs == std::string::npos) return false;
            const size_t from = window.find('{', theirs), to = window.find('}', from);
            stick = Part(window.substr(from, to - from + 1), "id");
            return !stick.empty();
        }));
        const int64_t had = Carried(kOwner)["stick"], planks = Carried(kOwner)["plank"];
        b.client.UiEvent(kChestWindow, "select_chest_" + stick);
        CHECK(w.Until([&] { return b.Shows(kChestWindow, "\"side\":\"chest\""); }));
        b.client.UiEvent(kChestWindow, "get", {{"amount", "3"}});
        CHECK(w.Until([&] { return InChest(1, "stick") == 0 && Carried(kOwner)["stick"] == had + 3; }));
        w.For(600);
        b.client.UiEvent(kChestWindow, "take");
        CHECK(w.Until([&] { return b.Shows(kChestWindow, "\"confirm\":true"); }));
        b.client.UiEvent(kChestWindow, "take_confirm");
        CHECK(w.Until([&] { return PieceRows() == 1 && Carried(kOwner)["plank"] == planks + 2; }));
        CHECK(Counted("SELECT COUNT(*) FROM mdmp_containers WHERE `key` = 'rp:furniture:1'") == 0);
        // the staff takes the nearest piece away
        w.server.ChangeGroup("Meblarski", "admin", true);
        b.Move(700, 350, 0, 0);
        w.For(700);
        CHECK(Chat(w, b, "/usunmebel"));
        CHECK(w.Until([&] { return b.Heard("Usunięto: Male ognisko") && PieceRows() == 0; }));
        CHECK(w.Until([&] { return b.buildings.size() == 1; }));
        // now the house comes down, and the work in it ends
        b.Move(700, 0, 0, 0);
        CHECK(Interact(w, b, SignAt(b, 1300), kSite));
        w.For(600);
        b.client.UiEvent(kSite, "work_campfire");
        CHECK(w.Until([&] { return b.Open(kCraftWindow); }));
        w.For(600);
        CHECK(Chat(w, b, "/rozbierz"));
        CHECK(w.Until([&] { return BuildingRows() == 0; }));
        CHECK(w.Until([&] { return !b.Open(kCraftWindow) && b.Heard("Warsztat został zabrany."); }));
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(items);
    fs::remove(buildings);
    fs::remove(recipes);
    fs::remove(catalog);
    // ---- without the catalog there is no furniture ----
    {
        World w("off", Still());
        Player p("bezmebli");
        CHECK(Enter(w, p, "Bezmebli", "Bezmeblowski", "Bruno"));
        CHECK(w.Until([&] { return p.Wants("b"); }));
        w.For(600);
        Press(p, "b");
        CHECK(w.Until([&] { return p.Open(kBuildMenu); }));
        p.client.UiEvent(kBuildMenu, "furniture");
        CHECK(w.Until([&] { return p.Shows(kFurnitureMenu, "Ten serwer nie ma mebli z gry."); }));
        CHECK(p.buildings.empty() && w.lua->Errors() == 0);
    }
}

// ---- skills and technology (rp_skills), with made-up recipes ----
const char* const kSkillsCatalog = R"JSON({"format":1,"skills":[
{"id":"crafting","name":"Rzemieślnictwo","needed":[10,20]},{"id":"nosuchskill","name":"Nic","needed":[1]},
{"id":"hunting","name":"Łowy","needed":[-5]}]})JSON";
const char* const kSkillRecipes = R"JSON({"format":1,"recipes":[
{"id":"sticks","gives":[["stick",1]],"needs":[],"time":1,"skill":["crafting",6],"tech":[["crafting",2.5]]},
{"id":"plank","gives":[["plank",1]],"needs":[["stick",1]],"time":1,"locked":{"tech":"crafting","points":5,"price":3}},
{"id":"rolls","gives":[["rolls",1]],"needs":[],"time":1,"locked":{"tech":"building","points":0,"price":5}},
{"id":"torch","gives":[["torch",1]],"needs":[],"time":1,"locked":{"points":0,"price":0}},
{"id":"simpletorch","gives":[["simpletorch",1]],"needs":[],"time":1,"skill":["nosuchskill",5],
 "tech":[["nosuch",1],["building",-3]]}],
"categories":[{"id":"Handcrafts","recipes":["sticks","plank","rolls","torch","simpletorch"]}]})JSON";
const char* const kOldRecipes = R"JSON({"format":1,"recipes":[
{"id":"sticks","gives":[["stick",1]],"needs":[],"time":1,"locked":true}],
"categories":[{"id":"Handcrafts","recipes":["sticks"]}]})JSON";

const std::string kSkillsWindow = "rp_skills:ui/skills.rml";

std::string Learned(const Player& p, const std::string& name) {
    if (!p.Open(kSkillsWindow)) return "(closed)";
    for (size_t i = p.events.size(); i-- > 0;) {
        const ClientEvent& e = p.events[i];
        if (e.doc != kSkillsWindow || (e.type != Type::UiShow && e.type != Type::UiData)) continue;
        const std::string value = TopValue(e.data, name);
        if (!value.empty()) return value;
        if (e.type == Type::UiShow) break;
    }
    return "(not said)";
}
bool Says(const std::string& value, const std::string& part) { return value.find(part) != std::string::npos; }

int64_t LedgerOf(const std::string& character, const char* kind) {
    mdmp::db::Database database;
    std::string error;
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return -1;
    const auto result = database.Run(
        {"SELECT COALESCE(SUM(l.amount), 0) FROM rp_ledger l JOIN rp_characters r ON r.id = l.`character` "
         "WHERE r.name = ? AND l.kind = ?",
         {mdmp::db::Value::Of(character), mdmp::db::Value::Of(std::string(kind))}});
    return result.rows.empty() ? -1 : result.rows[0][0].integer;
}

// one piece made by hand, to its end
void MakeOne(World& w, Player& p, const std::string& recipe) {
    Craft(p, recipe, "1");
    CHECK(w.Until([&] { return Crafting(p, "working") == "true"; }));
    w.Advance(1500);
    CHECK(w.Until([&] { return Crafting(p, "working") == "false"; }));
    w.For(300);
}

void TestSkills() {
    const std::string kUczen = "Uczeń Głodny";
    const fs::path items = g_root / "data" / "rp_inventory" / "items.json";
    const fs::path recipes = g_root / "data" / "rp_crafting" / "recipes.json";
    const fs::path skills = g_root / "data" / "rp_skills" / "skills.json";
    for (const fs::path& file : {items, recipes, skills}) fs::create_directories(file.parent_path());
    std::ofstream(items, std::ios::binary | std::ios::trunc) << kCraftItems;
    std::ofstream(recipes, std::ios::binary | std::ios::trunc) << kSkillRecipes;
    std::ofstream(skills, std::ios::binary | std::ios::trunc) << kSkillsCatalog;
    auto settings = Still();
    settings["rp_inventory.starterKit"] = "coin:4";
    {
        World w("off", settings);
        Player u("uczen");
        u.Move(1000, 0, 0, 0);
        CHECK(Count("the game's skills: 1") == 1);  // the unknown one and the nonsense are not taken
        CHECK(Enter(w, u, "Uczeń", "Uczniak", "Uczeń"));
        CHECK(w.Until([&] { return u.Wants("k") && u.Wants("c") && Carried(kUczen)["coin"] == 4; }));
        CHECK(u.Heard("K pokazuje umiejętności."));
        w.For(600);  // the server has taken the character's first position

        // ---- nothing learned yet ----
        Press(u, "k");
        CHECK(w.Until([&] { return u.Open(kSkillsWindow); }));
        CHECK(Says(Learned(u, "skills"), "Rzemieślnictwo") && Says(Learned(u, "skills"), "0 / 10"));
        CHECK(Says(Learned(u, "skills"), "Łowiectwo") && !Says(Learned(u, "skills"), "Łowy"));
        CHECK(Learned(u, "schemes") == "0");
        u.client.UiEvent(kSkillsWindow, "close");
        CHECK(w.Until([&] { return !u.Open(kSkillsWindow); }));

        // ---- a locked recipe: not made, and its scheme takes technology ----
        Press(u, "c");
        CHECK(w.Until([&] { return u.Open(kCraft); }));
        CHECK(Says(Crafting(u, "recipes"), "\"locked\":true"));
        u.client.UiEvent(kCraft, "select_plank");
        CHECK(w.Until([&] { return Crafting(u, "locked") == "true"; }));
        CHECK(Crafting(u, "canBuy") == "false");
        CHECK(Says(Crafting(u, "lock"), "Technologia Produkcja: 0 z 5 punktów. Schemat: 3 monet."));
        u.client.UiEvent(kCraft, "buy_plank");
        CHECK(w.Until([&] { return Message(u, "Za mało punktów technologii."); }));
        Craft(u, "plank", "1");
        CHECK(w.Until([&] { return Message(u, "Najpierw kup schemat."); }));
        CHECK(Carried(kUczen)["coin"] == 4 && Progress(kUczen, "scheme", "plank") == -1);

        // ---- work teaches; a level is said ----
        std::fflush(stdout);
        CHECK(Progress(kUczen, "skill", "crafting") == -1);
        MakeOne(w, u, "sticks");
        CHECK(Progress(kUczen, "skill", "crafting") == 600 && Progress(kUczen, "technology", "crafting") == 250);
        CHECK(!u.Heard("Rzemieślnictwo: poziom 1."));
        MakeOne(w, u, "sticks");
        CHECK(Progress(kUczen, "skill", "crafting") == 1200 && Progress(kUczen, "technology", "crafting") == 500);
        CHECK(w.Until([&] { return u.Heard("Rzemieślnictwo: poziom 1."); }));
        // what names no skill and no kind of technology there is teaches nothing
        MakeOne(w, u, "simpletorch");
        CHECK(Progress(kUczen, "skill", "nosuchskill") == -1 && Progress(kUczen, "technology", "building") == -1);

        // ---- the scheme: coins and record in one transaction, the books told ----
        u.client.UiEvent(kCraft, "select_plank");
        CHECK(w.Until([&] { return Crafting(u, "canBuy") == "true"; }));
        CHECK(Says(Crafting(u, "lock"), "5 z 5 punktów"));
        u.client.UiEvent(kCraft, "buy_plank");
        u.client.UiEvent(kCraft, "buy_plank");  // asked twice at once: paid once
        CHECK(w.Until([&] { return Message(u, "Schemat kupiony: Deska."); }));
        w.For(500);
        CHECK(Carried(kUczen)["coin"] == 1 && Progress(kUczen, "scheme", "plank") == 1);
        CHECK(LedgerOf(kUczen, "scheme") == -3);
        CHECK(w.Until([&] { return Crafting(u, "locked") == "false"; }));
        u.client.UiEvent(kCraft, "buy_plank");
        w.For(500);
        CHECK(Carried(kUczen)["coin"] == 1);
        MakeOne(w, u, "plank");
        CHECK(Carried(kUczen)["plank"] == 1);
        // too dear: nothing is paid and nothing written
        u.client.UiEvent(kCraft, "select_rolls");
        CHECK(w.Until([&] { return Crafting(u, "canBuy") == "true"; }));
        u.client.UiEvent(kCraft, "buy_rolls");
        CHECK(w.Until([&] { return Message(u, "Nie stać cię na ten schemat."); }));
        CHECK(Carried(kUczen)["coin"] == 1 && Progress(kUczen, "scheme", "rolls") == -1);
        // a scheme for nothing
        u.client.UiEvent(kCraft, "select_torch");
        CHECK(w.Until([&] { return Crafting(u, "selected") == "\"torch\""; }));
        u.client.UiEvent(kCraft, "buy_torch");
        CHECK(w.Until([&] { return Message(u, "Schemat kupiony"); }));
        CHECK(Progress(kUczen, "scheme", "torch") == 1 && Carried(kUczen)["coin"] == 1);
        u.client.UiEvent(kCraft, "close");
        CHECK(w.Until([&] { return !u.Open(kCraft); }));

        // ---- the window shows it ----
        Press(u, "k");
        CHECK(w.Until([&] { return u.Open(kSkillsWindow); }));
        CHECK(Says(Learned(u, "skills"), "2 / 20") && Learned(u, "schemes") == "2");
        CHECK(Says(Learned(u, "technologies"), "\"points\":\"5\""));
        Press(u, "k");
        CHECK(w.Until([&] { return !u.Open(kSkillsWindow); }));

        // the money still agrees with the books
        w.server.ChangeGroup("Uczniak", "admin", true);
        w.For(500);
        CHECK(Chat(w, u, "/salda"));
        CHECK(w.Until([&] { return u.Heard("zgadza się."); }));
        CHECK(w.lua->Errors() == 0);
    }
    // ---- after a restart: what was learned and bought stays; the rate; without locks ----
    {
        World w("off", settings);
        Player u("uczen2");
        u.Move(1000, 0, 0, 0);
        CHECK(w.Join(u, "Uczeń"));
        CHECK(Account(w, u, "login", "Uczniak"));
        CHECK(w.Until([&] { return u.Shows(kCharacters, kUczen); }));
        u.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return u.Wants("k") && u.Wants("c"); }));
        w.For(600);
        Press(u, "k");
        CHECK(w.Until([&] { return u.Open(kSkillsWindow); }));
        CHECK(Says(Learned(u, "skills"), "2 / 20") && Learned(u, "schemes") == "2");
        u.client.UiEvent(kSkillsWindow, "close");
        CHECK(w.Until([&] { return !u.Open(kSkillsWindow); }));
        std::string why;
        CHECK(w.lua->SetSetting("rp_skills.rate", "2", &why));
        Press(u, "c");
        CHECK(w.Until([&] { return u.Open(kCraft); }));
        u.client.UiEvent(kCraft, "select_plank");
        CHECK(w.Until([&] { return Crafting(u, "selected") == "\"plank\""; }));
        CHECK(Crafting(u, "locked") == "false");
        u.client.UiEvent(kCraft, "select_sticks");
        MakeOne(w, u, "sticks");
        CHECK(Progress(kUczen, "skill", "crafting") == 2400 && Progress(kUczen, "technology", "crafting") == 1000);
        u.client.UiEvent(kCraft, "select_rolls");
        CHECK(w.Until([&] { return Crafting(u, "locked") == "true"; }));
        CHECK(w.lua->SetSetting("rp_crafting.locks", "false", &why));
        u.client.UiEvent(kCraft, "select_rolls");
        CHECK(w.Until([&] { return Crafting(u, "locked") == "false"; }));
        MakeOne(w, u, "rolls");
        CHECK(Carried(kUczen)["rolls"] == 1);
        CHECK(w.lua->Errors() == 0);
    }
    // ---- a catalog of an older make_items.py: nothing locked, and said so ----
    std::ofstream(recipes, std::ios::binary | std::ios::trunc) << kOldRecipes;
    {
        World w("off", settings);
        CHECK(Count("the recipes are from an older version of tools/make_items.py") == 1);
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(items);
    fs::remove(recipes);
    fs::remove(skills);
}

// ---- the calendar and the weather (rp_world), with made-up seasons ----
// spring: only its second kind in the first year (the first has no chance, the third comes from the second year);
// winter: only its first
const char* const kSeasonsCatalog = R"JSON({"format":1,"curves":{"T":[[0,270.15],[0.5,280.15],[1,270.15]]},"seasons":[
{"presets":[{"probability":0,"startYear":0,"temperature":"T"},{"probability":5,"startYear":0,"rain":true,"temperature":"T"},
            {"probability":1000,"startYear":1,"temperature":"T"}]},
{"presets":[{"probability":1,"startYear":0,"temperature":"T"}]},
{"presets":[{"probability":1,"startYear":0,"temperature":"T"}]},
{"presets":[{"probability":3,"startYear":0,"temperature":"T"}]}]})JSON";

// the calendar the client was told of last; season kNoSeason when never
mdmp::Calendar Told(const Player& p) {
    const ClientEvent* e = p.Last(Type::Clock);
    return e ? e->calendar : mdmp::Calendar{};
}

// whether any message the HUD was ever given holds this (later ones may speak only of other things)
bool HudEver(const Player& p, const std::string& part) {
    for (const ClientEvent& e : p.events)
        if (e.doc == kHud && e.data.find(part) != std::string::npos) return true;
    return false;
}

void TestCalendar() {
    const fs::path file = g_root / "data" / "rp_world" / "seasons.json";
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << kSeasonsCatalog;
    {  // the world's days from the first again: the tests before have let some go by
        mdmp::db::Database database;
        std::string error;
        if (mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error))
            database.Run({"DELETE FROM rp_days", {}});
    }
    auto settings = Still();
    settings["rp_inventory.daysPerSeason"] = "2";
    settings["rp_world.dayMinutes"] = "0";
    {
        World w("off", settings);
        Player k("kalendarz");
        CHECK(Count("the game's seasons: 6 kinds of days") == 1);
        CHECK(Enter(w, k, "Kalina", "Kalinka", "Kalina"));
        CHECK(w.Until([&] { return Told(k).season == 0; }));
        CHECK(Told(k).day == 1 && Told(k).year == 1 && Told(k).weather == 1);  // the only one likely in year 1
        CHECK(w.Until([&] { return HudEver(k, "Wiosna, dzień 1 · rok 1 · deszcz"); }));
        // days go by: two to a season (a day is 24 s here)
        std::string why;
        CHECK(w.lua->SetSetting("rp_world.dayMinutes", "0.4", &why));
        for (int i = 0; i < 12 && Told(k).season == 0; i++) w.Advance(5000);
        CHECK(w.Until([&] { return Told(k).season == 1; }));
        CHECK(Told(k).day == 1 && Told(k).weather == 0);
        CHECK(w.lua->SetSetting("rp_world.dayMinutes", "0", &why));
        CHECK(w.Until([&] { return HudEver(k, "Lato, dzień 1 · rok 1"); }));
        // the staff turns the season: to the first day of winter, then spring of the next year
        w.server.ChangeGroup("Kalinka", "admin", true);
        w.For(500);
        CHECK(Chat(w, k, "/pora zima"));
        CHECK(w.Until([&] { return Told(k).season == 3; }));
        CHECK(Told(k).day == 1 && Told(k).year == 1 && Told(k).weather == 0);
        CHECK(Chat(w, k, "/pora wiosna"));
        CHECK(w.Until([&] { return Told(k).season == 0 && Told(k).year == 2; }));
        CHECK(Told(k).weather >= 1 && Told(k).weather <= 2);  // the second year's kinds too, the first never
        CHECK(Chat(w, k, "/pora srodazima"));
        CHECK(w.Until([&] { return k.Heard("Użycie: /pora"); }));
        CHECK(w.lua->Errors() == 0);
    }
    // ---- after a restart: the same day, and the same weather ----
    {
        World w("off", settings);
        Player k("kalendarz2");
        CHECK(w.Join(k, "Kalina"));
        CHECK(w.Until([&] { return Told(k).season == 0 && Told(k).year == 2; }));
        const int weather = Told(k).weather;
        CHECK(weather >= 1 && weather <= 2 && Told(k).day == 1);
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(file);
}

// ---- the weather on the characters (rp_world, rp_needs) and what they wear (rp_inventory) ----
const char* const kClothes = R"JSON({"format":1,"items":[
{"id":"coat","row":"Coat","name":"Płaszcz","weight":2000,"category":"clothes","slot":"chest","cold":0.64,"heat":-0.2},
{"id":"hat","row":"Hat","name":"Czapka","weight":300,"category":"clothes","slot":"head","cold":0.1},
{"id":"shirt","row":"Shirt","name":"Koszula","weight":500,"category":"clothes","slot":"chest","cold":0.05,"heat":0.05},
{"id":"quiver","row":"Quiver","name":"Kołczan","weight":500,"category":"clothes","slot":"ammo","cold":0.5}]})JSON";
// spring 20 degrees, summer 35, autumn from 0 at night to 20 at noon, winter -10
const char* const kWeatherSeasons = R"JSON({"format":1,"curves":{
"Wiosna":[[0,293.15],[1,293.15]],"Lato":[[0,308.15],[1,308.15]],
"Doba":[[0,273.15],[0.5,293.15],[1,273.15]],"Zima":[[0,263.15],[1,263.15]]},"seasons":[
{"presets":[{"probability":1,"startYear":0,"temperature":"Wiosna"}]},
{"presets":[{"probability":1,"startYear":0,"temperature":"Lato"}]},
{"presets":[{"probability":1,"startYear":0,"temperature":"Doba"}]},
{"presets":[{"probability":1,"startYear":0,"temperature":"Zima"}]}]})JSON";

// a value of the needs window as it was last said
std::string Needs(const Player& p, const std::string& name) {
    for (size_t i = p.events.size(); i-- > 0;) {
        const ClientEvent& e = p.events[i];
        if (e.doc != kNeeds || (e.type != Type::UiShow && e.type != Type::UiData)) continue;
        const std::string value = TopValue(e.data, name);
        if (!value.empty()) return value;
    }
    return "(not said)";
}
bool Air(const Player& p, const std::string& degrees) { return Needs(p, "air") == "\"" + degrees + "\""; }
bool Feels(const Player& p, const std::string& start) {
    return Needs(p, "feel").rfind("\"" + start, 0) == 0 && (!start.empty() || Needs(p, "feel") == "\"\"");
}

int64_t WornRows(const std::string& character) {
    mdmp::db::Database database;
    std::string error;
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) return -1;
    const auto result = database.Run(
        {"SELECT COUNT(*) FROM rp_worn w JOIN rp_characters r ON r.id = w.`character` WHERE r.name = ?",
         {mdmp::db::Value::Of(character)}});
    return result.rows.empty() ? -1 : result.rows[0][0].integer;
}

// chooses the item in the open inventory and asks for what its button asks ("wear", "unwear")
void WithItem(World& w, Player& p, const std::string& what, const std::string& item) {
    if (!p.Open(kBag)) Press(p, "i");
    CHECK(w.Until([&] { return p.Open(kBag) && !RowId(p, "items", item).empty(); }));
    const std::string id = RowId(p, "items", item);
    Click(p, "select_" + id);
    w.For(300);
    Click(p, what + "_" + id);
    w.For(400);
}

void TestTemperature() {
    const std::string kZima = "Zimek Głodny";
    const fs::path items = g_root / "data" / "rp_inventory" / "items.json";
    const fs::path seasons = g_root / "data" / "rp_world" / "seasons.json";
    fs::create_directories(items.parent_path());
    fs::create_directories(seasons.parent_path());
    std::ofstream(items, std::ios::binary | std::ios::trunc) << kClothes;
    std::ofstream(seasons, std::ios::binary | std::ios::trunc) << kWeatherSeasons;
    {
        mdmp::db::Database database;  // from the first day again
        std::string error;
        if (mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error))
            database.Run({"DELETE FROM rp_days", {}});
    }
    auto settings = Still();
    // the catalog's shirt is "game.shirt": "shirt" is the gamemode's own (the game's plain one)
    settings["rp_inventory.starterKit"] = "coat:1 hat:1 game.shirt:1 quiver:1";
    settings["rp_world.dayMinutes"] = "0";
    settings["rp_needs.hungerMinutes"] = "10";
    settings["rp_needs.thirstMinutes"] = "10";
    settings["rp_needs.starveMinutes"] = "0";
    settings["rp_needs.regenMinutes"] = "0";
    settings["rp_needs.exposureMinutes"] = "10";
    settings["rp_needs.respawnSeconds"] = "600";
    {
        World w("off", settings);
        Player z("zimek");
        z.Move(1000, 0, 0, 0);
        CHECK(Enter(w, z, "Zimek", "Zimowit", "Zimek"));
        CHECK(w.Until([&] { return Air(z, "20°C") && Feels(z, "") && Carried(kZima).count("quiver"); }));
        w.server.ChangeGroup("Zimowit", "admin", true);
        w.For(600);
        // ---- the air goes with the hour (autumn's day) ----
        CHECK(Chat(w, z, "/pora jesien"));
        CHECK(Chat(w, z, "/czas 12 0"));
        CHECK(w.Until([&] { return Air(z, "20°C") && Feels(z, ""); }, 5000));
        CHECK(Chat(w, z, "/czas 6 0"));
        CHECK(w.Until([&] { return Air(z, "10°C") && Feels(z, "Zimno"); }, 5000));
        CHECK(Needs(z, "harsh") == "false");
        CHECK(Chat(w, z, "/czas 3 0"));
        CHECK(w.Until([&] { return Air(z, "5°C"); }, 5000));

        // ---- winter without clothes: health goes, and hunger falls twice as fast ----
        CHECK(Chat(w, z, "/pora zima"));
        CHECK(w.Until([&] { return Air(z, "-10°C") && Feels(z, "Marzniesz"); }, 5000));
        CHECK(Needs(z, "harsh") == "true");
        const int health = Latest(z, "health"), hunger = Latest(z, "hunger"), thirst = Latest(z, "thirst");
        w.Advance(30000);
        const int lost = health - Latest(z, "health"), eaten = hunger - Latest(z, "hunger"),
                  drunk = thirst - Latest(z, "thirst");
        CHECK(lost >= 4 && lost <= 7);
        CHECK(eaten >= 9 && eaten <= 13 && drunk >= 4 && drunk <= 7);

        // ---- what keeps from the cold ----
        Press(z, "i");
        CHECK(w.Until([&] { return z.Open(kBag) && !RowId(z, "items", "Płaszcz").empty(); }));
        const std::string coat = RowId(z, "items", "Płaszcz");
        Click(z, "select_" + coat);
        CHECK(w.Until([&] { return z.Shows(kBag, "Chroni przed zimnem: 64, przed upałem: -20."); }));
        // what is worn nowhere on the body cannot be put on
        const std::string quiver = RowId(z, "items", "Kołczan");
        Click(z, "wear_" + quiver);
        w.For(400);
        CHECK(WornRows(kZima) == 0);
        WithItem(w, z, "wear", "Płaszcz");
        CHECK(w.Until([&] { return Feels(z, "Zimno") && Needs(z, "harsh") == "false"; }));  // 9 degrees short
        CHECK(z.Shows(kBag, "założone") && WornRows(kZima) == 1);
        const int kept = Latest(z, "health");
        w.Advance(15000);
        CHECK(Latest(z, "health") == kept);
        WithItem(w, z, "wear", "Czapka");
        CHECK(WornRows(kZima) == 2 && Feels(z, "Zimno"));
        // one thing at a place: the shirt takes the coat's
        WithItem(w, z, "wear", "Koszula");
        CHECK(w.Until([&] { return Feels(z, "Marzniesz"); }));
        CHECK(WornRows(kZima) == 2);
        WithItem(w, z, "wear", "Płaszcz");
        CHECK(w.Until([&] { return Feels(z, "Zimno"); }));
        WithItem(w, z, "unwear", "Czapka");
        CHECK(WornRows(kZima) == 1);
        WithItem(w, z, "wear", "Czapka");
        // thrown away it is worn no more
        Drop(w, z, "Płaszcz", "1");
        CHECK(w.Until([&] { return Feels(z, "Marzniesz") && WornRows(kZima) == 1; }));
        z.client.UiEvent(kBag, "close");
        CHECK(w.Until([&] { return !z.Open(kBag) && Marked(z, "Płaszcz × 1") != 0; }));
        w.For(700);
        z.client.Interact(Marked(z, "Płaszcz × 1"));
        CHECK(w.Until([&] { return Carried(kZima).count("coat"); }));
        w.For(400);
        CHECK(Feels(z, "Marzniesz") && WornRows(kZima) == 1);  // picked up is not put on
        WithItem(w, z, "wear", "Płaszcz");
        CHECK(w.Until([&] { return Feels(z, "Zimno"); }));

        // ---- summer: warm clothes are hot ----
        CHECK(Chat(w, z, "/pora lato"));
        CHECK(w.Until([&] { return Air(z, "35°C") && Feels(z, "Gorąco"); }, 5000));
        const int fed = Latest(z, "hunger"), watered = Latest(z, "thirst");
        w.Advance(15000);
        CHECK(fed - Latest(z, "hunger") <= 4 && watered - Latest(z, "thirst") >= 4);
        std::string why;
        CHECK(w.lua->SetSetting("rp_needs.severeDegrees", "5", &why));
        CHECK(w.Until([&] { return Feels(z, "Upał") && Needs(z, "harsh") == "true"; }, 5000));
        CHECK(w.lua->SetSetting("rp_needs.severeDegrees", "10", &why));
        CHECK(w.lua->SetSetting("rp_needs.temperature", "false", &why));
        CHECK(w.Until([&] { return Air(z, "") && Feels(z, ""); }, 5000));
        CHECK(w.lua->SetSetting("rp_needs.temperature", "true", &why));
        CHECK(w.Until([&] { return Feels(z, "Gorąco"); }, 5000));
        w.For(6000);  // the needs are saved
        CHECK(w.lua->Errors() == 0);
    }
    // ---- after a restart the clothes are still on ----
    {
        World w("off", settings);
        Player z("zimek2");
        z.Move(1000, 0, 0, 0);
        CHECK(w.Join(z, "Zimek"));
        CHECK(Account(w, z, "login", "Zimowit"));
        CHECK(w.Until([&] { return z.Shows(kCharacters, kZima); }));
        z.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return z.Open(kNeeds) && Air(z, "35°C") && Feels(z, "Gorąco"); }));
        w.server.ChangeGroup("Zimowit", "admin", true);
        w.For(600);
        CHECK(Chat(w, z, "/pora zima"));
        CHECK(w.Until([&] { return Air(z, "-10°C") && Feels(z, "Zimno"); }, 5000));
        // ---- the cold kills who stands in it with nothing on ----
        WithItem(w, z, "unwear", "Płaszcz");
        CHECK(w.Until([&] { return Feels(z, "Marzniesz"); }));
        z.client.UiEvent(kBag, "close");
        std::string why;
        CHECK(w.lua->SetSetting("rp_needs.exposureMinutes", "0.1", &why));
        for (int i = 0; i < 10 && !z.Open(kDeath); i++) w.Advance(3000);
        CHECK(w.Until([&] { return z.Open(kDeath); }));
        CHECK(Count("[death] Zimek (zimno)") == 1);
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(items);
    fs::remove(seasons);
}

// ---- a backpack (rp_inventory): worn on the back, its model over the body, and more is carried while it is ----
void TestBackpack() {
    auto settings = Still();
    settings["rp_inventory.starterKit"] = "backpack:1";
    World w("off", settings);
    Player wit("wedrowiec");
    wit.Move(1000, 0, 0, 0);
    CHECK(Enter(w, wit, "Wedrowiec", "Wedrek", "Wedrowiec"));
    Press(wit, "i");
    CHECK(w.Until([&] { return wit.Open(kBag) && Said(wit, "capacity") == "\"30,0\""; }));
    CHECK(Said(wit, "body").find("\"slot\":\"backpack\"") != std::string::npos);
    WithItem(w, wit, "wear", "Skórzany plecak");
    CHECK(w.Until([&] { return Said(wit, "capacity") == "\"50,0\""; }));
    CHECK(w.Until([&] { return Said(wit, "body").find("Skórzany plecak") != std::string::npos; }));
    WithItem(w, wit, "unwear", "Skórzany plecak");
    CHECK(w.Until([&] { return Said(wit, "capacity") == "\"30,0\""; }));
    CHECK(w.lua->Errors() == 0);
}

// ---- what the others see a character doing (rp_ui): sitting on the ground and gestures ----
void TestActivities() {
    World w("off", Still());
    Player s("siedzacy");
    s.Move(1000, 0, 0, 0);
    CHECK(Enter(w, s, "Sylwek", "Siadek", "Sylwek"));
    CHECK(Doing(w, "Sylwek").empty());
    CHECK(Chat(w, s, "/siad"));
    CHECK(w.Until([&] { return Doing(w, "Sylwek") == "sit_ground" && s.Frozen() && s.Heard("Siadasz na ziemi."); }));
    CHECK(Chat(w, s, "/gest czesc"));  // not while sitting
    CHECK(w.Until([&] { return s.Heard("Najpierw skończ to, co robisz."); }));
    Press(s, "backspace");
    CHECK(w.Until([&] { return Doing(w, "Sylwek").empty() && !s.Frozen() && s.Heard("Wstajesz."); }));
    // a gesture plays for a while, then the character only stands
    CHECK(Chat(w, s, "/gest Cześć"));
    CHECK(w.Until([&] { return Doing(w, "Sylwek") == "emote_hello"; }));
    CHECK(Chat(w, s, "/gest"));
    CHECK(w.Until([&] { return s.Heard("Gesty: /gest czesc, pa,"); }));
    w.Advance(5500);
    CHECK(w.Until([&] { return Doing(w, "Sylwek").empty(); }));
    // sitting is given up for a work, as it would be by standing up
    CHECK(Chat(w, s, "/siad"));
    CHECK(w.Until([&] { return Doing(w, "Sylwek") == "sit_ground"; }));
    CHECK(Chat(w, s, "/siad"));
    CHECK(w.Until([&] { return Doing(w, "Sylwek").empty() && !s.Frozen(); }));
    CHECK(w.lua->Errors() == 0);
}

// ---- a fight (rp_combat): the server finds the one hit, the gamemode what it takes ----
void TestCombat() {
    auto settings = Still();
    settings["rp_inventory.starterKit"] = "sword:1 cuirass:1";
    settings["rp_needs.regenMinutes"] = "0";
    settings["rp_needs.respawnSeconds"] = "600";
    World w("off", settings);
    Player ada("ostoja"), bor("bojan");
    ada.Move(1000, 0, 0, 0);
    bor.Move(1100, 0, 0, 180);  // in front of her, facing her
    CHECK(Enter(w, ada, "Ostoja", "Ostojka", "Ostoja"));
    CHECK(Enter(w, bor, "Bojan", "Bojanek", "Bojan"));
    const auto armed = [](const Player& p) {
        const ClientEvent* e = p.Last(Type::Armed);
        return e && e->armed ? static_cast<int>(e->number) : 0;
    };
    const auto health = [&] { return Stat(w, "Bojan", "health"); };
    const auto about = [](double a, double b) { return a > b - 0.2 && a < b + 0.2; };
    const auto swing = [&](int hits) {  // after the cooldown; `hits`: how many hits the log will have said by then
        w.For(1000);
        ada.client.Swing();
        return w.Until([&] { return Count("Ostoja Głodny hit Bojan Głodny") == hits; }, 3000);
    };
    CHECK(w.Until([&] { return about(health(), 100); }));

    // with nothing in her hand she does not fight
    CHECK(armed(ada) == 0);
    ada.client.Swing();
    w.For(500);
    CHECK(about(health(), 100));

    // the sword in her hand arms her: the game's iron sword, 0.8 of 40
    WithItem(w, ada, "hold", "Żelazny miecz");
    ada.client.UiEvent(kBag, "close");
    CHECK(w.Until([&] { return armed(ada) == 900 && ada.Hand() == "IronSword"; }));
    CHECK(swing(1));
    CHECK(w.Until([&] { return about(health(), 68); }));
    CHECK(w.Until([&] { return bor.Last(Type::Hurt) && !bor.Last(Type::Hurt)->blocked && about(bor.Last(Type::Hurt)->seconds, 32); }));
    CHECK(0 < Count("Ostoja Głodny hit Bojan Głodny: 32.0, health 68.0 left"));

    // the cuirass keeps 0.6 of a slashing blow off the chest, which takes 0.45 of it
    WithItem(w, bor, "wear", "Kirys");
    bor.client.UiEvent(kBag, "close");
    CHECK(swing(2));
    CHECK(w.Until([&] { return about(health(), 68 - 32 * 0.73); }));

    // held up, facing the blow, his own sword takes 0.95 of it
    WithItem(w, bor, "hold", "Żelazny miecz");
    bor.client.UiEvent(kBag, "close");
    CHECK(w.Until([&] { return armed(bor) == 900; }));
    bor.client.Guard(true, mdmp::Blow::Left);  // against her blow from the right
    const double before = 68 - 32 * 0.73;
    CHECK(swing(3));
    CHECK(w.Until([&] { return about(health(), before - 32 * 0.73 * 0.05); }));
    CHECK(w.Until([&] { return bor.Last(Type::Hurt) && bor.Last(Type::Hurt)->blocked; }));
    CHECK(0 < Count("(blocked)"));
    // held on the other side, a blow from the right goes through
    bor.client.Guard(true, mdmp::Blow::Right);
    w.For(200);
    const double wrong = health();
    CHECK(swing(4));
    CHECK(w.Until([&] { return about(health(), wrong - 32 * 0.73); }));
    // held up over the head, an overhead blow is kept off
    bor.client.Guard(true, mdmp::Blow::Overhead);
    w.For(1000);
    const double above = health();
    ada.client.Swing(mdmp::Blow::Overhead);
    CHECK(w.Until([&] { return Count("Ostoja Głodny hit Bojan Głodny") == 5; }, 3000));
    CHECK(w.Until([&] { return about(health(), above - 32 * 1.2 * 0.73 * 0.05); }));  // overhead: 1.2 times
    // turned away, the block is nothing (healed first: he has taken more than the rest of the fight wants)
    CHECK(w.server.SetStat(w.Named("Bojan")->serial, "health", 44.6));
    bor.client.Guard(true, mdmp::Blow::Left);
    bor.Move(1100, 0, 0, 0);
    w.For(200);
    const double turned = health();
    CHECK(swing(6));
    CHECK(w.Until([&] { return about(health(), turned - 32 * 0.73); }));
    bor.client.Guard(false, mdmp::Blow::Left);
    bor.Move(1100, 0, 0, 180);

    // out of reach, nothing; the setting turns all of it off
    ada.Move(800, 0, 0, 0);
    w.For(1200);
    const double away = health();
    ada.client.Swing();
    w.For(600);
    CHECK(about(health(), away) && Count("Ostoja Głodny hit Bojan Głodny") == 6);
    ada.Move(1000, 0, 0, 0);
    std::string why;
    CHECK(w.lua->SetSetting("rp_combat.enabled", "false", &why));
    CHECK(w.Until([&] { return armed(ada) == 0 && armed(bor) == 0; }));
    CHECK(w.lua->SetSetting("rp_combat.enabled", "true", &why));
    CHECK(w.Until([&] { return armed(ada) == 900 && armed(bor) == 900; }));

    // at no health he dies, by her hand
    for (int i = 7; i < 14 && !bor.Open(kDeath); i++) CHECK(swing(i));
    CHECK(w.Until([&] { return bor.Open(kDeath); }));
    CHECK(Count("[death] Bojan (zabity przez: Ostoja Głodny)") == 1);
    const int hits = Count("Ostoja Głodny hit Bojan Głodny");
    CHECK(!swing(hits + 1));  // the dead are not hit

    // the sword put away: unarmed
    Press(ada, "i");
    CHECK(w.Until([&] { return ada.Open(kBag); }));
    Click(ada, "unhold");
    CHECK(w.Until([&] { return armed(ada) == 0; }));
    CHECK(w.lua->Errors() == 0);
}


// ---- game in the woods (rp_hunting): animals on a flat ground, a kill, skinning, a new one, a boar that bites ----
void TestHunting() {
    // a flat ground of 200 m by 200 m: the animals need one to know where they can walk
    const fs::path ground = g_root / "data" / "terrain" / "valley.bin";
    {
        constexpr int kSide = 81;
        std::vector<int16_t> heights(kSide * kSide, 0);
        std::vector<uint8_t> flags(kSide * kSide, mdmp::core::Terrain::kGround);
        for (int y = 0; y < kSide; y++)
            for (int x = 0; x < kSide; x++)
                if (x == 0 || y == 0 || x == kSide - 1 || y == kSide - 1) flags[y * kSide + x] |= mdmp::core::Terrain::kEdge;
        fs::create_directories(ground.parent_path());
        std::ofstream out(ground, std::ios::binary | std::ios::trunc);
        out << "{\"map\": \"valley\", \"x0\": 0, \"y0\": 0, \"step\": 250, \"width\": 81, \"height\": 81}\n";
        out.write(reinterpret_cast<const char*>(heights.data()), static_cast<std::streamsize>(heights.size() * 2));
        out.write(reinterpret_cast<const char*>(flags.data()), static_cast<std::streamsize>(flags.size()));
    }
    {
        auto settings = Still();
        settings["rp_inventory.starterKit"] = "sword:1 knife:1";
        settings["rp_needs.regenMinutes"] = "0";
        settings["rp_hunting.centre"] = "5000 5000";
        settings["rp_hunting.near"] = "500";
        settings["rp_hunting.far"] = "1500";
        settings["rp_hunting.does"] = "1";
        settings["rp_hunting.bucks"] = "0";
        settings["rp_hunting.boars"] = "0";
        settings["rp_hunting.hares"] = "0";
        settings["rp_hunting.fear"] = "0";          // it does not run: it is easier to hit
        settings["rp_hunting.respawnMinutes"] = "0.05";
        settings["rp_combat.windupMs"] = "0";      // a blow lands at once: the doe runs
        settings["rp_combat.strikeMs"] = "0";
        World w("off", settings);
        // the animal of this kind the server has, alive or dead; 0 = none
        const auto animal = [&](const char* kind, bool dead) -> mdmp::PlayerId {
            for (const mdmp::PlayerId id : w.server.Npcs()) {
                const mdmp::Player* p = w.server.Get(id);
                if (p && p->look.creature == kind && p->look.dead == dead) return id;
            }
            return 0;
        };
        CHECK(w.Until([&] { return animal("doe", false) != 0; }));
        Player ada("lowczyni");
        ada.Move(15000, 15000, 110, 0);
        CHECK(Enter(w, ada, "Mysliwa", "Mysliwka", "Dobrawa"));
        const std::string kAda = "Dobrawa Głodny";
        WithItem(w, ada, "hold", "Żelazny miecz");
        ada.client.UiEvent(kBag, "close");
        CHECK(w.Until([&] { return ada.Hand() == "IronSword"; }));

        // a doe of the game's 1.3 × 50 health: three blows of the iron sword (32 each); hurt, it runs, so each blow is
        // from just behind it, facing the way it runs
        const mdmp::PlayerId doe = animal("doe", false);
        const auto behind = [&](mdmp::PlayerId id) {
            const mdmp::Player* p = w.server.Get(id);
            if (!p) return;
            const float yaw = p->state.yaw * 3.14159265f / 180;
            ada.Move(p->state.x - std::cos(yaw) * 60, p->state.y - std::sin(yaw) * 60, p->state.z, p->state.yaw);
            w.For(80);
        };
        for (int i = 0; i < 5 && animal("doe", false) == doe; i++) {
            w.For(1000);
            behind(doe);
            ada.client.Swing();
            w.For(300);
        }
        CHECK(w.Until([&] { return animal("doe", true) == doe; }));
        CHECK(Count("Dobrawa Głodny killed Sarna") == 1);
        CHECK(w.Until([&] { return Marked(ada, "Martwa sarna") != 0; }));
        ada.client.Swing();  // the dead are not hit again
        w.For(1200);
        CHECK(Count("Dobrawa Głodny killed Sarna") == 1);

        // skinning needs a knife
        Drop(w, ada, "Kamienny nóż", "1");
        CHECK(w.Until([&] { return Marked(ada, "Kamienny nóż × 1") != 0; }));
        ada.client.UiEvent(kBag, "close");
        ada.client.Interact(Marked(ada, "Martwa sarna"));
        CHECK(w.Until([&] { return ada.Heard("Potrzebujesz noża."); }));
        w.For(1100);  // one thing a second
        ada.client.Interact(Marked(ada, "Kamienny nóż × 1"));
        CHECK(w.Until([&] { return Carried(kAda).count("knife") != 0; }));
        w.For(1100);
        ada.client.Interact(Marked(ada, "Martwa sarna"));
        CHECK(w.Until([&] { return ada.Shows(kWork, "Oprawiasz: Sarna") && ada.Frozen(); }));
        w.Advance(7000);
        CHECK(w.Until([&] { return ada.Heard("Oprawiono: 10 × Mięso, 4 × Skóra."); }));
        const auto got = Carried(kAda);
        CHECK(got.count("meat") && got.at("meat") == 10 && got.count("leather") && got.at("leather") == 4);
        CHECK(w.Until([&] { return Marked(ada, "Martwa sarna") == 0 && animal("doe", true) == 0 && !ada.Frozen(); }));

        // another comes in its place, where nobody is
        ada.Move(15000, 15000, 110, 0);
        w.Advance(4000);
        CHECK(w.Until([&] { return animal("doe", false) != 0; }));

        // a boar does not suffer anybody near: it comes and bites (the game's 0.35 × 40 = 14)
        std::string why;
        CHECK(w.lua->SetSetting("rp_hunting.does", "0", &why));
        CHECK(w.lua->SetSetting("rp_hunting.boars", "1", &why));
        CHECK(w.Until([&] { return animal("boar", false) != 0 && animal("doe", false) == 0; }));
        const mdmp::PlayerId boar = animal("boar", false);
        const mdmp::Player* b = w.server.Get(boar);
        if (b) ada.Move(b->state.x - 350, b->state.y, b->state.z, 0);
        CHECK(w.Until([&] { return ada.Last(Type::Hurt) != nullptr; }, 8000));
        CHECK(w.Until([&] { return Stat(w, "Mysliwa", "health") <= 86.5; }));
        CHECK(w.lua->Errors() == 0);
    }
    fs::remove(ground);
}

}  // namespace

int main(int argc, char** argv) {  // with a word: only the parts whose name has it
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_rp_" + std::to_string(enet_time_get()) + "_" +
                                          std::to_string(reinterpret_cast<uintptr_t>(&g_checks)));
    fs::remove_all(g_root);
    fs::create_directories(g_root);
    enet_initialize();
    if (mdmp::testdb::TestServer().wanted) {
        std::string why = mdmp::testdb::TestServer().problem;
        if (!why.empty() || !mdmp::testdb::EmptyBoth(&why)) {
            std::printf("FAILED: the test database server: %s\n1 checks, 1 failed\n", why.c_str());
            return 1;
        }
        std::printf("on the test database server\n");
    }
    const std::pair<const char*, void (*)()> tests[] = {{"the shipped config", TestShippedConfig},
                                                        {"the way into the world and the chat", TestTheWay},
                                                        {"after a restart of the server", TestAfterRestart},
                                                        {"movement rules", TestMovementRules},
                                                        {"needs and death", TestNeeds},
                                                        {"what characters carry", TestInventory},
                                                        {"the world", TestWorld},
                                                        {"how characters look", TestLooks},
                                                        {"builds of the game", TestGameBuilds},
                                                        {"the game's catalog", TestCatalog},
                                                        {"crafting", TestCrafting},
                                                        {"gathering", TestGathering},
                                                        {"building", TestBuilding},
                                                        {"farming", TestFarming},
                                                        {"furniture", TestFurniture},
                                                        {"the calendar", TestCalendar},
                                                        {"skills", TestSkills},
                                                        {"the temperature", TestTemperature},
                                                        {"a fight", TestCombat},
                                                        {"a backpack", TestBackpack},
                                                        {"what characters are seen doing", TestActivities},
                                                        {"hunting", TestHunting}};
    for (const auto& [name, test] : tests) {
        if (argc > 1 && !std::strstr(name, argv[1])) continue;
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
