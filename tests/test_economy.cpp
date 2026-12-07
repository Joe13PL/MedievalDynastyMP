// The Roleplay gamemode's money and its people (rp_economy, rp_factions, rp_jobs, rp_admin), played by clients without a
// game: the bank, the merchant, trade, factions, jobs and the staff, with what a cheat would send as well. After every
// part, and all through a run of random requests, the money is checked in the database: every coin in every container
// and the bank together are what the books say.
#include <random>
#include <set>

#include "rp_harness.h"

namespace {

const std::string kBank = "rp_economy:ui/bank.rml";
const std::string kShop = "rp_economy:ui/shop.rml";
const std::string kTrade = "rp_economy:ui/trade.rml";
const std::string kPanel = "rp_admin:ui/panel.rml";

// ---- the database, read beside the running server ----
using Value = mdmp::db::Value;
mdmp::db::Result Query(const std::string& sql, std::vector<Value> parameters = {}) {
    mdmp::db::Database database;
    std::string error;
    if (!mdmp::testdb::OpenGame(database, (g_root / "data" / "game.db").string(), &error)) {
        mdmp::db::Result failed;
        failed.error = error;
        return failed;
    }
    return database.Run({sql, std::move(parameters)});
}
int64_t Number(const std::string& sql, std::vector<Value> parameters = {}) {
    const auto result = Query(sql, std::move(parameters));
    if (!result.ok || result.rows.empty()) return -1000000;
    return result.rows[0][0].integer;
}
// how many of `item` a character carries
int64_t Has(const std::string& character, const std::string& item) {
    return Number(
        "SELECT COALESCE(SUM(i.amount), 0) FROM mdmp_items i JOIN mdmp_containers c ON c.id = i.container "
        "JOIN rp_characters r ON c.`key` = 'rp:character:' || r.id WHERE r.name = ? AND i.item = ?",
        {Value::Of(character), Value::Of(item)});
}
int64_t Cash(const std::string& character) { return Has(character, "coin"); }
int64_t Account_(const std::string& owner) {
    return Number("SELECT COALESCE((SELECT balance FROM rp_bank WHERE owner = ?), 0)", {Value::Of(owner)});
}
int64_t Bank(const std::string& character) {
    return Number(
        "SELECT COALESCE((SELECT b.balance FROM rp_bank b JOIN rp_characters r ON b.owner = 'c:' || r.id "
        "WHERE r.name = ?), 0)",
        {Value::Of(character)});
}
// all the money there is: every coin in every container, and the bank
int64_t Money() {
    return Number(
        "SELECT (SELECT COALESCE(SUM(amount), 0) FROM mdmp_items WHERE item = 'coin') + "
        "(SELECT COALESCE(SUM(balance), 0) FROM rp_bank)");
}
int64_t Books() { return Number("SELECT COALESCE(SUM(amount), 0) FROM rp_ledger"); }
// one statement: a single look at the database, whatever the server writes meanwhile
bool Balanced() {
    const int64_t difference = Number(
        "SELECT (SELECT COALESCE(SUM(amount), 0) FROM mdmp_items WHERE item = 'coin') + "
        "(SELECT COALESCE(SUM(balance), 0) FROM rp_bank) - (SELECT COALESCE(SUM(amount), 0) FROM rp_ledger)");
    if (difference) std::printf("  money differs from the books by %lld\n", static_cast<long long>(difference));
    return difference == 0;
}
int64_t Booked(const std::string& kind) {
    return Number("SELECT COALESCE(SUM(amount), 0) FROM rp_ledger WHERE kind = ?", {Value::Of(kind)});
}

// ---- windows ----
// the latest value of a name in a window's data since the window was last shown; "(closed)" without the window
std::string Raw(const Player& p, const std::string& doc, const std::string& name) {
    if (!p.Open(doc)) return "(closed)";
    for (size_t i = p.events.size(); i-- > 0;) {
        const ClientEvent& e = p.events[i];
        if (e.doc != doc || (e.type != Type::UiShow && e.type != Type::UiData)) continue;
        const std::string value = TopValue(e.data, name);
        if (!value.empty()) return value;
        if (e.type == Type::UiShow) break;
    }
    return "(not said)";
}
std::string Text(const Player& p, const std::string& doc, const std::string& name) {
    const std::string raw = Raw(p, doc, name);
    return raw.size() >= 2 && raw.front() == '"' ? raw.substr(1, raw.size() - 2) : raw;
}
std::string Said(const Player& p, const std::string& doc) { return Text(p, doc, "message"); }
// the id of the first row of a list in a window whose name is `name`; "" without one
std::string RowOf(const Player& p, const std::string& doc, const std::string& list, const std::string& name) {
    const std::string all = Raw(p, doc, list);
    for (size_t open = all.find('{'); open != std::string::npos; open = all.find('{', open + 1)) {
        const std::string object = all.substr(open, all.find('}', open) - open + 1);
        if (Part(object, "name") == name) return Part(object, "id");
    }
    return "";
}
// how many of a thing a list of the trade window shows
std::string AmountIn(const Player& p, const std::string& list, const std::string& name) {
    const std::string all = Raw(p, kTrade, list);
    for (size_t open = all.find('{'); open != std::string::npos; open = all.find('{', open + 1)) {
        const std::string object = all.substr(open, all.find('}', open) - open + 1);
        if (Part(object, "name") == name) return Part(object, "amount");
    }
    return "";
}
void Click(Player& p, const std::string& doc, const std::string& action,
           const std::vector<std::pair<std::string, std::string>>& values = {}) {
    p.client.UiEvent(doc, action, values);
}
void Deal(Player& p, const std::string& doc, const std::string& action, const std::string& amount) {
    Click(p, doc, action, {{"amount", amount}});
}

// where the latest way into the world put the player
bool At_(const Player& p, float x, float y) {
    const ClientEvent* e = p.Last(Type::EnterWorld);
    return e && std::fabs(e->place.x - x) < 1 && std::fabs(e->place.y - y) < 1;
}
double Stat_(World& w, const std::string& nick, const std::string& name) {
    const mdmp::Player* p = w.Named(nick);
    return p && p->stats.count(name) ? p->stats.at(name).value : -1;
}
// the number of the row of the staff's panel whose name begins with a character's; "" without one
std::string RowOfPanel(const Player& p, const std::string& character) {
    const std::string all = Raw(p, kPanel, "players");
    for (size_t open = all.find('{'); open != std::string::npos; open = all.find('{', open + 1)) {
        const std::string object = all.substr(open, all.find('}', open) - open + 1);
        if (Part(object, "name").rfind(character, 0) == 0) return Part(object, "id");
    }
    return "";
}

// ---- the town of the tests: the places apart from each other ----
using Settings = std::map<std::string, std::string>;
Settings Town(const Settings& more = {}) {
    Settings settings = {
        {"rp_needs.hungerMinutes", "0"},
        {"rp_needs.thirstMinutes", "0"},
        {"rp_needs.respawnSeconds", "600"},
        {"rp_inventory.starterClothes", ""},  // what is carried and weighed: the kits alone
        {"rp_world.wellValley", ""},
        {"rp_world.placeValley", ""},
        {"rp_world.dayMinutes", "0"},
        {"rp_economy.bankValley", "1000 0 0"},
        {"rp_economy.shopValley", "3000 0 0"},
        {"rp_economy.auditMinutes", "0"},
        {"rp_jobs.boardValley", "5000 0 0"},
        {"rp_jobs.heraldValley", "7000 0 0"},
        {"rp_jobs.woodyardValley", "9000 0 0"},
        {"rp_jobs.watchValley", "11000 0 0"},
        {"rp_jobs.stopsValley", "13000 0 0 Chata; 15000 0 0 Dąb; 17000 0 0 Staw"},
        {"rp_jobs.woodSeconds", "5"},
        {"rp_jobs.watchSeconds", "5"},
        {"rp_jobs.cooldownSeconds", "0"},
    };
    for (const auto& [name, value] : more) settings[name] = value;
    return settings;
}
const float kBankAt = 1000, kShopAt = 3000, kBoardAt = 5000, kHeraldAt = 7000, kWoodAt = 9000, kWatchAt = 11000;
float StopAt(const std::string& name) { return name == "Chata" ? 13000.f : name == "Dąb" ? 15000.f : 17000.f; }

// a new world: no accounts, no characters, no money
void Fresh() {
    std::error_code ec;
    fs::remove_all(g_root / "data", ec);
    fs::remove_all(g_root / "clients", ec);
    fs::remove(g_root / "core.db", ec);
    fs::remove(g_root / "core.db-wal", ec);
    fs::remove(g_root / "core.db-shm", ec);
    if (mdmp::testdb::TestServer().wanted) {
        std::string why = mdmp::testdb::TestServer().problem;
        CHECK(why.empty() && mdmp::testdb::EmptyBoth(&why));
        if (!why.empty()) std::printf("  the test database server: %s\n", why.c_str());
    }
}

std::string First(const std::string& full) { return full.substr(0, full.find(' ')); }
std::string Last_(const std::string& full) { return full.substr(full.find(' ') + 1); }

// a new account with a new character, in the world with its things
bool NewCharacter(World& w, Player& p, const std::string& nick, const std::string& account, const std::string& name) {
    if (!w.Join(p, nick) || !Account(w, p, "register", account)) return false;
    p.client.UiEvent(kCharacters, "create", {{"firstname", First(name)}, {"lastname", Last_(name)}});
    if (!Dressed(w, p)) return false;
    if (!w.Until([&] { return p.Shows(kCharacters, name); })) return false;
    p.client.UiEvent(kCharacters, "pick1");
    return w.Until([&] { return p.Open(kNeeds) && p.Wants("i") && Cash(name) == 20; });
}
// an account that has its character already
bool Back(World& w, Player& p, const std::string& nick, const std::string& account) {
    if (!w.Join(p, nick) || !Account(w, p, "login", account)) return false;
    p.client.UiEvent(kCharacters, "pick1");
    return w.Until([&] { return p.Open(kNeeds) && p.Wants("i"); });
}

std::string IdOf(World& w, const std::string& nick) {
    const mdmp::Player* p = w.Named(nick);
    return p ? std::to_string(p->wireId) : "0";
}
mdmp::PlayerId SerialOf(World& w, const std::string& nick) {
    const mdmp::Player* p = w.Named(nick);
    return p ? p->serial : 0;
}

// to a place along the road, until the server has the character there and has looked at the world
void Go(World& w, Player& p, const std::string& nick, float x, float y = 0) {
    p.Move(x, y, 0, 0);
    CHECK(w.Until([&] {
        const mdmp::Player* it = w.Named(nick);
        return it && it->hasPos && std::fabs(it->state.x - x) < 1 && std::fabs(it->state.y - y) < 1;
    }));
    w.For(300);
}
uint32_t Marked(const Player& p, const std::string& label) {
    for (const auto& [id, place] : p.places)
        if (place.label == label) return id;
    return 0;
}
// walks to the place with this label at x and uses it
void Use(World& w, Player& p, const std::string& nick, float x, const std::string& label) {
    Go(w, p, nick, x);
    CHECK(w.Until([&] { return Marked(p, label) != 0; }));
    w.For(300);  // the same place is not used again within half a second
    p.client.Interact(Marked(p, label));
}
bool Hears(World& w, const Player& p, const std::string& part, uint32_t ms = 8000) {
    const bool heard = w.Until([&] { return p.Shows(kChat, part); }, ms);
    if (!heard) std::printf("  not heard: %s\n  chat: %s\n", part.c_str(), p.Window(kChat).c_str());
    return heard;
}
// a command, and what the one who gave it hears back
bool Command(World& w, Player& p, const std::string& line, const std::string& answer) {
    return Chat(w, p, line) && Hears(w, p, answer);
}
bool Waits(World& w, const Player& p, const std::string& doc, const std::string& message) {
    const bool said = w.Until([&] { return Said(p, doc) == message; });
    if (!said) std::printf("  %s says: %s, not: %s\n", doc.c_str(), Said(p, doc).c_str(), message.c_str());
    return said;
}

const std::string kAla = "Alina Bank", kOlek = "Olek Bank", kEwa = "Ewa Bank", kAdam = "Adam Rada",
                  kMila = "Mila Rada";

// ---------------------------------------------------------------- the bank
void TestBank() {
    Fresh();
    World w("off", Town());
    Player ala("ala"), olek("olek"), ewa("ewa");
    CHECK(NewCharacter(w, ala, "Ala", "Alinka", kAla));
    CHECK(NewCharacter(w, olek, "Olek", "Olus", kOlek));
    CHECK(NewCharacter(w, ewa, "Ewa", "Ewka", kEwa));
    CHECK(Money() == 60 && Booked("kit") == 60 && Balanced());

    Use(w, ala, "Ala", kBankAt, "Bank");
    CHECK(w.Until([&] { return Raw(ala, kBank, "cash") == "20"; }));
    CHECK(Raw(ala, kBank, "balance") == "0" && Text(ala, kBank, "faction").empty());
    Deal(ala, kBank, "deposit", "15");
    CHECK(Waits(w, ala, kBank, "Wpłacono 15."));
    CHECK(w.Until([&] { return Raw(ala, kBank, "balance") == "15" && Raw(ala, kBank, "cash") == "5"; }));
    CHECK(Cash(kAla) == 5 && Bank(kAla) == 15 && Balanced());
    CHECK(Raw(ala, kBank, "history").find("wpłata: " + kAla) != std::string::npos);
    // more than there is, either way
    Deal(ala, kBank, "withdraw", "100");
    CHECK(Waits(w, ala, kBank, "Na koncie nie masz tyle."));
    Deal(ala, kBank, "deposit", "100");
    CHECK(Waits(w, ala, kBank, "Nie masz tyle przy sobie."));
    for (const char* amount : {"-5", "0", "abc", "2.5", "1e30", ""}) {
        Deal(ala, kBank, "withdraw", "100");
        CHECK(Waits(w, ala, kBank, "Na koncie nie masz tyle."));
        Deal(ala, kBank, "withdraw", amount);
        CHECK(Waits(w, ala, kBank, "Podaj kwotę: liczbę od 1."));
    }
    CHECK(Cash(kAla) == 5 && Bank(kAla) == 15 && Balanced());
    Deal(ala, kBank, "withdraw", "5");
    CHECK(Waits(w, ala, kBank, "Wypłacono 5."));
    CHECK(Cash(kAla) == 10 && Bank(kAla) == 10 && Balanced());

    // transfers: to a name, whatever its capitals
    const auto transfer = [&](Player& p, const std::string& to, const std::string& amount) {
        Click(p, kBank, "transfer", {{"amount", amount}, {"target", to}});
    };
    transfer(ala, "Jan", "1");
    CHECK(Waits(w, ala, kBank, "Podaj imię i nazwisko odbiorcy."));
    transfer(ala, "Jan Nikt", "1");
    CHECK(Waits(w, ala, kBank, "Nie ma takiej postaci."));
    transfer(ala, "alina BANK", "1");
    CHECK(Waits(w, ala, kBank, "To twoje własne konto."));
    transfer(ala, "olek bank", "4");
    CHECK(Waits(w, ala, kBank, "Przelano 4 (Olek Bank)."));
    CHECK(Hears(w, olek, "Przelew na twoje konto: 4 od: Alina Bank."));
    CHECK(Bank(kAla) == 6 && Bank(kOlek) == 4 && Balanced());
    transfer(ala, "Olek Bank", "100");
    CHECK(Waits(w, ala, kBank, "Na koncie nie masz tyle."));
    CHECK(Bank(kAla) == 6 && Bank(kOlek) == 4);

    // somebody who never put money in has no account yet: nothing comes out of nowhere
    Use(w, ewa, "Ewa", kBankAt, "Bank");
    CHECK(w.Until([&] { return ewa.Open(kBank); }));
    Deal(ewa, kBank, "withdraw", "1");
    CHECK(Waits(w, ewa, kBank, "Na koncie nie masz tyle."));
    w.For(500);
    transfer(ewa, "Olek Bank", "1");
    w.For(800);
    CHECK(Said(ewa, kBank) == "Na koncie nie masz tyle.");
    CHECK(Number("SELECT COUNT(*) FROM rp_bank WHERE balance <> 0") == 2 && Cash(kEwa) == 20 && Balanced());
    // many clicks at once: the money stays what it was
    for (int i = 0; i < 15; i++) Deal(ewa, kBank, "deposit", "3");
    w.For(1500);
    CHECK(Cash(kEwa) + Bank(kEwa) == 20 && Bank(kEwa) >= 3 && Balanced());

    // walking away closes the window, and what it sends then counts for nothing
    const int64_t kept = Bank(kEwa);
    Go(w, ewa, "Ewa", 2000);
    CHECK(w.Until([&] { return !ewa.Open(kBank); }));
    Deal(ewa, kBank, "withdraw", "1");
    w.For(500);
    CHECK(Bank(kEwa) == kept);
    // so does dying
    CHECK(ala.Open(kBank));
    CHECK(w.server.Kill(SerialOf(w, "Ala"), "test"));
    CHECK(w.Until([&] { return !ala.Open(kBank); }));
    Deal(ala, kBank, "withdraw", "1");
    w.For(500);
    CHECK(Bank(kAla) == 6 && Money() == 60 && Balanced());
    CHECK(w.lua->Errors() == 0);
}

// ---------------------------------------------------------------- the merchant
void TestShop() {
    Fresh();
    World w("off", Town());
    Player ala("ala"), olek("olek");
    CHECK(NewCharacter(w, ala, "Ala", "Alinka", kAla));
    CHECK(NewCharacter(w, olek, "Olek", "Olus", kOlek));
    Use(w, ala, "Ala", kShopAt, "Kupiec");
    CHECK(w.Until([&] { return Raw(ala, kShop, "cash") == "20"; }));
    CHECK(!RowOf(ala, kShop, "buying", "Chleb").empty() && !RowOf(ala, kShop, "selling", "Jabłko").empty() &&
          RowOf(ala, kShop, "selling", "Moneta").empty());
    Deal(ala, kShop, "buy_bread", "2");
    CHECK(Waits(w, ala, kShop, "Kupiono: 2 × Chleb za 12."));
    CHECK(Cash(kAla) == 8 && Has(kAla, "bread") == 5 && Booked("shop-buy") == -12 && Balanced());
    Deal(ala, kShop, "buy_wood", "100");
    CHECK(Waits(w, ala, kShop, "Nie stać cię na to."));
    Deal(ala, kShop, "buy_water", "101");
    CHECK(Waits(w, ala, kShop, "Podaj liczbę od 1 do 100."));
    // what is not for sale cannot be bought, whatever the window sends
    for (const char* forged : {"buy_coin", "buy_gold", "buy_BREAD", "sell_999999", "sell_coin", "buy_"}) Deal(ala, kShop, forged, "1");
    // nor another character's things sold
    const int64_t theirs = Number(
        "SELECT i.id FROM mdmp_items i JOIN mdmp_containers c ON c.id = i.container JOIN rp_characters r "
        "ON c.`key` = 'rp:character:' || r.id WHERE r.name = ? AND i.item = 'bread'", {Value::Of(kOlek)});
    CHECK(theirs > 0);
    Deal(ala, kShop, "sell_" + std::to_string(theirs), "1");
    w.For(500);
    CHECK(Cash(kAla) == 8 && Has(kAla, "wood") == 0 && Has(kOlek, "bread") == 3 && Balanced());

    const std::string apples = RowOf(ala, kShop, "selling", "Jabłko");
    Deal(ala, kShop, "sell_" + apples, "3");
    CHECK(Waits(w, ala, kShop, "Tyle nie masz."));
    Deal(ala, kShop, "sell_" + apples, "2");
    CHECK(Waits(w, ala, kShop, "Sprzedano: 2 × Jabłko za 2."));
    CHECK(w.Until([&] { return RowOf(ala, kShop, "selling", "Jabłko").empty(); }));
    CHECK(Cash(kAla) == 10 && Has(kAla, "apple") == 0 && Booked("shop-sell") == 2 && Balanced());

    // too heavy to carry what is bought
    std::string why;
    CHECK(w.lua->SetSetting("rp_inventory.capacity", "3.2", &why));
    w.For(300);
    Deal(ala, kShop, "buy_water", "2");
    CHECK(Waits(w, ala, kShop, "Tyle nie udźwigniesz."));
    CHECK(Cash(kAla) == 10 && Has(kAla, "water") == 3 && Balanced());
    CHECK(w.lua->SetSetting("rp_inventory.capacity", "30", &why));
    w.For(300);

    // a thing the window still shows, but that is gone meanwhile
    const std::string bread = RowOf(ala, kShop, "selling", "Chleb");
    Press(ala, "i");
    CHECK(w.Until([&] { return ala.Open(kBag); }));
    Click(ala, kBag, "drop_" + bread, {{"amount", "5"}});
    CHECK(w.Until([&] { return Has(kAla, "bread") == 0; }));
    Deal(ala, kShop, "sell_" + bread, "1");
    CHECK(Waits(w, ala, kShop, "Tego już nie masz."));
    CHECK(Cash(kAla) == 10 && Balanced());
    Click(ala, kShop, "close");
    CHECK(w.Until([&] { return !ala.Open(kShop); }));
    CHECK(w.lua->Errors() == 0);
}

// ---------------------------------------------------------------- trade between players
std::string Version(const Player& p) { return Text(p, kTrade, "version"); }

// both have the window and it shows this much of a thing in what the other gives
bool Shown(World& w, const Player& p, const std::string& list, const std::string& name, const std::string& amount) {
    return w.Until([&] { return AmountIn(p, list, name) == amount; });
}
bool Open2(World& w, Player& a, const std::string& aNick, Player& b, const std::string& bNick) {
    if (!Command(w, a, "/handel " + IdOf(w, bNick), "Propozycja handlu wysłana")) return false;
    if (!Hears(w, b, "proponuje ci handel")) return false;
    (void)aNick;
    return Chat(w, b, "/handel tak") && w.Until([&] { return !RowOf(a, kTrade, "bag", "Moneta").empty() &&
                                                           !RowOf(b, kTrade, "bag", "Moneta").empty(); });
}
void Offer(World& w, Player& p, const std::string& name, const std::string& amount) {
    const std::string id = RowOf(p, kTrade, "bag", name);
    CHECK(!id.empty());
    const std::string before = Version(p);
    Deal(p, kTrade, "add_" + id, amount);
    CHECK(w.Until([&] { return Version(p) != before; }));
}
// both ready, then both accept, for the offers as they are now
void Agree(World& w, Player& a, Player& b) {
    CHECK(w.Until([&] { return Version(a) == Version(b); }));
    const std::string v = Version(a);
    Click(a, kTrade, "ready_" + v);
    Click(b, kTrade, "ready_" + v);
    CHECK(w.Until([&] { return Raw(a, kTrade, "canAccept") == "true" && Raw(b, kTrade, "canAccept") == "true"; }));
    Click(a, kTrade, "accept_" + v);
    Click(b, kTrade, "accept_" + v);
}
int64_t Trades() { return Number("SELECT COUNT(*) FROM rp_trades"); }

void TestTrade() {
    Fresh();
    World w("off", Town());
    Player ala("ala"), olek("olek"), ewa("ewa");
    CHECK(NewCharacter(w, ala, "Ala", "Alinka", kAla));
    CHECK(NewCharacter(w, olek, "Olek", "Olus", kOlek));
    CHECK(NewCharacter(w, ewa, "Ewa", "Ewka", kEwa));
    Go(w, ala, "Ala", 100);
    Go(w, olek, "Olek", 200);
    Go(w, ewa, "Ewa", 2000);

    // asking
    CHECK(Command(w, ala, "/handel", "Użycie: /handel"));
    CHECK(Command(w, ala, "/handel 999", "Użycie: /handel"));
    CHECK(Command(w, ala, "/handel " + IdOf(w, "Ala"), "Nie można handlować z samym sobą."));
    CHECK(Command(w, ala, "/handel " + IdOf(w, "Ewa"), "Podejdź bliżej."));
    CHECK(Command(w, olek, "/handel tak", "Nikt teraz nie czeka na handel z tobą."));
    CHECK(Command(w, ala, "/handel " + IdOf(w, "Olek"), "Propozycja handlu wysłana"));
    CHECK(Chat(w, olek, "/handel nie") && Hears(w, ala, "Olek Bank nie chce handlować."));
    CHECK(Command(w, ala, "/handel " + IdOf(w, "Olek"), "Propozycja handlu wysłana"));
    w.Advance(40000);  // the question runs out
    CHECK(Command(w, olek, "/handel tak", "Nikt teraz nie czeka na handel z tobą."));
    CHECK(!ala.Open(kTrade) && !olek.Open(kTrade));

    CHECK(Open2(w, ala, "Ala", olek, "Olek"));
    CHECK(Text(ala, kTrade, "partner") == kOlek && Text(olek, kTrade, "partner") == kAla);
    // nothing given by either: nothing to be ready for
    Click(ala, kTrade, "ready_" + Version(ala));
    CHECK(Waits(w, ala, kTrade, "Nikt jeszcze nic nie daje."));
    Offer(w, ala, "Moneta", "10");
    CHECK(Shown(w, olek, "theirs", "Moneta", "10"));
    Deal(ala, kTrade, "add_" + RowOf(ala, kTrade, "bag", "Moneta"), "11");  // 10 are left of 20
    CHECK(Waits(w, ala, kTrade, "Podaj liczbę od 1 do 10."));
    Offer(w, olek, "Chleb", "1");
    CHECK(Shown(w, ala, "theirs", "Chleb", "1"));

    // ---- the last-moment swap: Olek is ready and about to accept ten coins; Ala changes them to one ----
    CHECK(w.Until([&] { return Version(ala) == Version(olek); }));
    const std::string seen = Version(olek);
    Click(ala, kTrade, "ready_" + seen);
    Click(olek, kTrade, "ready_" + seen);
    CHECK(w.Until([&] { return Raw(olek, kTrade, "canAccept") == "true"; }));
    Click(ala, kTrade, "accept_" + seen);
    CHECK(w.Until([&] { return Text(olek, kTrade, "theirState") == "akceptuje"; }));
    const std::string coins = RowOf(ala, kTrade, "offer", "Moneta");
    Click(ala, kTrade, "remove_" + coins);
    CHECK(w.Until([&] { return AmountIn(ala, "offer", "Moneta").empty(); }));
    Offer(w, ala, "Moneta", "1");
    Click(olek, kTrade, "accept_" + seen);  // the button Olek saw before the change
    CHECK(Waits(w, olek, kTrade, "Oferta się zmieniła: sprawdź ją jeszcze raz."));
    CHECK(Text(olek, kTrade, "myState") == "wybiera" && Text(olek, kTrade, "theirState") == "wybiera");
    Click(olek, kTrade, "accept_" + Version(olek));  // not ready for the new offer: no accept either
    w.For(500);
    CHECK(Trades() == 0 && Cash(kAla) == 20 && Cash(kOlek) == 20 && Has(kOlek, "bread") == 3);
    // taking ready back
    Click(olek, kTrade, "ready_" + Version(olek));
    CHECK(w.Until([&] { return Raw(olek, kTrade, "isReady") == "true"; }));
    Click(olek, kTrade, "unready");
    CHECK(w.Until([&] { return Raw(olek, kTrade, "isReady") == "false"; }));

    // both accept what both see: it happens once, whole
    Agree(w, ala, olek);
    CHECK(w.Until([&] { return !ala.Open(kTrade) && !olek.Open(kTrade) && Trades() == 1; }));
    CHECK(Cash(kAla) == 19 && Has(kAla, "bread") == 4 && Cash(kOlek) == 21 && Has(kOlek, "bread") == 2);
    CHECK(Hears(w, ala, "Wymiana zakończona.") && Hears(w, olek, "Wymiana zakończona."));
    CHECK(Money() == 60 && Balanced());

    // what is offered and then dropped leaves the offer, which is a change
    CHECK(Open2(w, ala, "Ala", olek, "Olek"));
    Offer(w, ala, "Chleb", "3");
    CHECK(Shown(w, olek, "theirs", "Chleb", "3"));
    CHECK(w.Until([&] { return Version(ala) == Version(olek); }));
    Click(olek, kTrade, "ready_" + Version(olek));
    CHECK(w.Until([&] { return Raw(olek, kTrade, "isReady") == "true"; }));
    const std::string bread = RowOf(ala, kTrade, "offer", "Chleb");
    Press(ala, "i");
    CHECK(w.Until([&] { return ala.Open(kBag); }));
    Click(ala, kBag, "drop_" + bread, {{"amount", "3"}});
    CHECK(Shown(w, olek, "theirs", "Chleb", "1"));
    CHECK(w.Until([&] { return Raw(olek, kTrade, "isReady") == "false"; }));
    CHECK(Said(olek, kTrade) == "Oferta się zmieniła: czegoś już nie ma.");
    Click(ala, kBag, "close");
    // what the other cannot carry does not move at all
    std::string why;
    CHECK(w.lua->SetSetting("rp_inventory.capacity", "3", &why));
    w.For(300);
    Offer(w, olek, "Moneta", "1");
    Offer(w, ala, "Jabłko", "2");
    Agree(w, ala, olek);
    CHECK(Waits(w, ala, kTrade, "Ktoś z was tego nie udźwignie."));
    CHECK(Waits(w, olek, kTrade, "Ktoś z was tego nie udźwignie."));
    CHECK(Trades() == 1 && Has(kAla, "apple") == 2 && Has(kOlek, "apple") == 2 && Cash(kAla) == 19 && Balanced());
    CHECK(w.lua->SetSetting("rp_inventory.capacity", "30", &why));
    w.For(300);
    Agree(w, ala, olek);  // the same offers, now that there is room
    CHECK(w.Until([&] { return !ala.Open(kTrade) && Trades() == 2; }));
    CHECK(Has(kOlek, "apple") == 4 && Has(kAla, "apple") == 0 && Cash(kAla) == 20 && Balanced());

    // walking away, Escape, death and leaving end it, and nothing moves
    CHECK(Open2(w, ala, "Ala", olek, "Olek"));
    Offer(w, ala, "Moneta", "5");
    Go(w, olek, "Olek", 1500);
    CHECK(w.Until([&] { return !ala.Open(kTrade) && !olek.Open(kTrade); }));
    CHECK(Hears(w, ala, "Handel przerwany: nie stoicie już obok siebie."));
    Go(w, olek, "Olek", 200);
    CHECK(Open2(w, ala, "Ala", olek, "Olek"));
    Click(olek, kTrade, "cancel");
    CHECK(w.Until([&] { return !ala.Open(kTrade) && !olek.Open(kTrade); }));
    CHECK(Hears(w, ala, "Handel przerwany przez: Olek Bank."));
    CHECK(Open2(w, ala, "Ala", olek, "Olek"));
    CHECK(w.server.Kill(SerialOf(w, "Olek"), "test"));
    CHECK(w.Until([&] { return !ala.Open(kTrade) && !olek.Open(kTrade); }));
    CHECK(Command(w, ala, "/handel " + IdOf(w, "Olek"), "Ta osoba teraz nie może handlować."));
    Go(w, ewa, "Ewa", 150);
    CHECK(Open2(w, ala, "Ala", ewa, "Ewa"));
    CHECK(Command(w, olek, "/handel " + IdOf(w, "Ala"), "Teraz nie możesz handlować."));  // dead
    // somebody outside the trade cannot touch it: the server takes clicks only from a window it showed them
    Offer(w, ala, "Moneta", "5");
    Click(olek, kTrade, "accept_" + Version(ala));
    w.Leave(ewa);
    CHECK(w.Until([&] { return !ala.Open(kTrade); }));
    CHECK(Hears(w, ala, "Handel przerwany: druga osoba wyszła."));
    CHECK(Trades() == 2 && Money() == 60 && Balanced());
    CHECK(w.lua->Errors() == 0);
}

// ---------------------------------------------------------------- factions and their money
void TestFactions() {
    Fresh();
    Player adam("adam"), ala("ala"), olek("olek"), ewa("ewa");
    {
        World w("off", Town());
        CHECK(NewCharacter(w, adam, "Adam", "Adamo", kAdam));
        CHECK(NewCharacter(w, ala, "Ala", "Alinka", kAla));
        CHECK(NewCharacter(w, olek, "Olek", "Olus", kOlek));
        CHECK(NewCharacter(w, ewa, "Ewa", "Ewka", kEwa));
        w.server.ChangeGroup("Adamo", "admin", true);
        CHECK(w.Until([&] { return w.Named("Adam") && !w.Named("Adam")->groups.empty(); }));
        w.For(300);  // the staff's permissions
        CHECK(Command(w, ala, "/ustawfrakcje " + IdOf(w, "Ala") + " straz", "Brak uprawnień."));
        CHECK(Command(w, adam, "/ustawfrakcje " + IdOf(w, "Ala") + " piraci", "Nie ma takiej frakcji."));
        CHECK(Command(w, adam, "/ustawfrakcje " + IdOf(w, "Ala") + " straz", "Alina Bank [Alinka]: straz, Kapitan."));
        CHECK(Hears(w, ala, "Alina Bank: Kapitan."));
        // the name over the head takes the faction's colour
        CHECK(w.Until([&] { return w.Named("Ala")->look.tagColor == 0x7AB4FF; }));
        CHECK(w.Named("Ala")->look.tag == "Alina Bank" && w.Named("Olek")->look.tagColor == mdmp::kDefaultTagColor);
        CHECK(Command(w, ewa, "/zapros " + IdOf(w, "Olek"), "Zaprasza tylko przywódca frakcji."));
        CHECK(Command(w, ala, "/zapros 999", "Podaj numer gracza w świecie"));
        CHECK(Command(w, olek, "/dolacz", "Nie masz zaproszenia."));
        CHECK(Command(w, ala, "/zapros " + IdOf(w, "Olek"), "Zaproszenie wysłane: Olek Bank."));
        CHECK(Hears(w, olek, "zaprasza cię do: Straż. /dolacz przyjmuje."));
        CHECK(Command(w, olek, "/dolacz", "Olek Bank dołącza do frakcji."));
        CHECK(w.Until([&] { return w.Named("Olek")->look.tagColor == 0x7AB4FF; }));
        CHECK(Command(w, ala, "/zapros " + IdOf(w, "Olek"), "Olek Bank należy już do frakcji."));
        CHECK(Command(w, olek, "/awansuj " + IdOf(w, "Ala"), "To może tylko przywódca frakcji."));
        CHECK(Command(w, ala, "/awansuj " + IdOf(w, "Ewa"), "Ewa Bank nie należy do twojej frakcji."));
        CHECK(Command(w, ala, "/awansuj " + IdOf(w, "Ala"), "Równych sobie nie zmieniasz."));
        CHECK(Command(w, ala, "/awansuj " + IdOf(w, "Olek"), "Olek Bank ma teraz rangę: Strażnik."));
        CHECK(Command(w, ala, "/awansuj " + IdOf(w, "Olek"), "Ranga się nie zmienia."));  // below the leader
        CHECK(Command(w, ala, "/zdegraduj " + IdOf(w, "Olek"), "Olek Bank ma teraz rangę: Rekrut."));
        CHECK(Command(w, olek, "/frakcja", "Straż: Rekrut. W świecie: Alina Bank (Kapitan"));
        CHECK(Command(w, ewa, "/frakcje", "Straż (straz) — w świecie: 2"));
        // the faction's own chat
        CHECK(Chat(w, olek, "/f do mnie!") && Hears(w, ala, "[Straż] Rekrut Olek Bank: do mnie!"));
        CHECK(Command(w, ewa, "/f cokolwiek", "Nie należysz do żadnej frakcji."));
        w.For(300);
        CHECK(!ewa.Heard("do mnie!") && !adam.Heard("do mnie!"));

        // the treasury: anybody of the faction puts in, only the leader takes out
        Use(w, olek, "Olek", kBankAt, "Bank");
        CHECK(w.Until([&] { return Text(olek, kBank, "faction") == "Straż"; }));
        CHECK(Raw(olek, kBank, "leader") == "false");
        Deal(olek, kBank, "treasury_deposit", "7");
        CHECK(Waits(w, olek, kBank, "Wpłacono do skarbca: 7."));
        CHECK(Account_("f:straz") == 7 && Cash(kOlek) == 13 && Balanced());
        Deal(olek, kBank, "treasury_withdraw", "1");
        CHECK(Waits(w, olek, kBank, "Ze skarbca wypłaca tylko przywódca frakcji."));
        Use(w, ala, "Ala", kBankAt, "Bank");
        CHECK(w.Until([&] { return Raw(ala, kBank, "treasury") == "7"; }));
        Deal(ala, kBank, "treasury_withdraw", "8");
        CHECK(Waits(w, ala, kBank, "W skarbcu nie ma tyle."));
        Deal(ala, kBank, "treasury_withdraw", "2");
        CHECK(Waits(w, ala, kBank, "Wypłacono ze skarbca: 2."));
        CHECK(Account_("f:straz") == 5 && Cash(kAla) == 22 && Balanced());
        Use(w, ewa, "Ewa", kBankAt, "Bank");
        CHECK(w.Until([&] { return ewa.Open(kBank); }));
        Deal(ewa, kBank, "treasury_deposit", "1");
        CHECK(Waits(w, ewa, kBank, "Nie należysz do żadnej frakcji."));
        // put out of the faction while the window is open: the treasury is asked about who they are now
        CHECK(Command(w, ala, "/wydal " + IdOf(w, "Olek"), "Olek Bank — koniec we frakcji."));
        CHECK(w.Until([&] { return w.Named("Olek")->look.tagColor == mdmp::kDefaultTagColor; }));
        CHECK(w.Named("Olek")->look.tag == "Olek Bank");
        Deal(olek, kBank, "treasury_deposit", "1");
        CHECK(Waits(w, olek, kBank, "Nie należysz do żadnej frakcji."));
        CHECK(Account_("f:straz") == 5 && Balanced());
        CHECK(Command(w, ala, "/zapros " + IdOf(w, "Ewa"), "Zaproszenie wysłane: Ewa Bank."));
        CHECK(Command(w, ewa, "/dolacz", "Ewa Bank dołącza do frakcji."));
        CHECK(w.lua->Errors() == 0);
    }
    // after a restart of the server the faction and its money are there
    {
        World w("off", Town());
        CHECK(Back(w, ala, "Ala", "Alinka"));
        CHECK(Hears(w, ala, "Twoja frakcja: Straż (Kapitan). /f pisze do niej."));
        CHECK(w.Until([&] { return w.Named("Ala")->look.tagColor == 0x7AB4FF; }));
        CHECK(Back(w, ewa, "Ewa", "Ewka"));
        CHECK(Hears(w, ewa, "Twoja frakcja: Straż (Rekrut)."));
        CHECK(Command(w, ewa, "/opusc", "Ewa Bank opuszcza frakcję."));
        CHECK(w.Until([&] { return Number("SELECT COUNT(*) FROM rp_factions") == 1; }));
        CHECK(Account_("f:straz") == 5 && Balanced());
        CHECK(w.lua->Errors() == 0);
    }
}

// ---------------------------------------------------------------- jobs
// the task on the HUD, as it is now
std::string Task(const Player& p) { return Text(p, kHud, "task"); }
// "Paczka → Dąb (2:59)" -> "Dąb"
std::string Destination(const std::string& task) {
    const std::string arrow = "→ ";
    const size_t from = task.find(arrow);
    const size_t to = task.rfind(" (");
    return from == std::string::npos || to == std::string::npos ? "" : task.substr(from + arrow.size(), to - from - arrow.size());
}
// what the task says now, after it says `part`
std::string TaskWith(World& w, const Player& p, const std::string& part) {
    CHECK(w.Until([&] { return Task(p).find(part) != std::string::npos; }));
    return Task(p);
}
void Deliver(World& w, Player& p, const std::string& nick, const std::string& stop) {
    Use(w, p, nick, StopAt(stop), stop);
}

void TestJobs() {
    Fresh();
    World w("off", Town());
    Player ala("ala");
    CHECK(NewCharacter(w, ala, "Ala", "Alinka", kAla));
    CHECK(Command(w, ala, "/praca", "Nie masz teraz zadania."));
    // ---- the courier ----
    Use(w, ala, "Ala", kBoardAt, "Tablica kurierska");
    std::string to = Destination(TaskWith(w, ala, "Paczka → "));
    CHECK(!to.empty());
    CHECK(Hears(w, ala, "Paczka dla miejsca: " + to + "."));
    CHECK(Command(w, ala, "/praca", "Paczka → " + to));
    Use(w, ala, "Ala", kBoardAt + 1, "Tablica kurierska");  // one job at a time
    CHECK(Hears(w, ala, "Masz już zadanie (/praca)."));
    const std::string wrong = to == "Chata" ? "Dąb" : "Chata";
    Deliver(w, ala, "Ala", wrong);
    CHECK(Hears(w, ala, "To nie tutaj: " + to + "."));
    CHECK(Cash(kAla) == 20);
    // from way away the server refuses the use before any script hears of it
    Go(w, ala, "Ala", StopAt(to) + 2000);
    const uint32_t stop = Marked(ala, to);
    CHECK(stop != 0);
    ala.client.Interact(stop);
    w.For(500);
    CHECK(Cash(kAla) == 20);
    Deliver(w, ala, "Ala", to);
    // 8 and a coin for every 2 m from the board
    const int64_t pay = 8 + static_cast<int64_t>((StopAt(to) - kBoardAt) / 200);
    CHECK(Hears(w, ala, "Zapłata: " + std::to_string(pay) + " monet."));
    CHECK(Cash(kAla) == 20 + pay && Booked("job") == pay && Balanced());
    CHECK(w.Until([&] { return Task(ala).empty(); }));
    w.For(600);
    ala.client.Interact(Marked(ala, to));  // there is nothing left to deliver
    CHECK(Hears(w, ala, "Nic tu teraz nie masz do oddania."));
    CHECK(Cash(kAla) == 20 + pay);

    // ---- the messenger goes round all the places, in turn ----
    int64_t have = Cash(kAla);
    Use(w, ala, "Ala", kHeraldAt, "Herold");
    std::set<std::string> visited;
    float at = kHeraldAt, way = 0;
    for (int i = 1; i <= 3; i++) {
        w.For(600);  // a place used a moment ago is not used again so soon
        to = Destination(TaskWith(w, ala, "Poselstwo " + std::to_string(i) + "/3"));
        CHECK(visited.insert(to).second);
        const std::string other = to == "Staw" ? "Dąb" : "Staw";
        Deliver(w, ala, "Ala", other);
        CHECK(Hears(w, ala, "To nie tutaj: " + to + "."));
        w.For(300);
        Deliver(w, ala, "Ala", to);
        way += std::fabs(StopAt(to) - at);
        at = StopAt(to);
    }
    const int64_t news = 20 + static_cast<int64_t>(way / 300);
    CHECK(w.Until([&] { return Cash(kAla) == have + news; }));
    CHECK(Balanced());

    // ---- time runs out; giving up ----
    std::string why;
    CHECK(w.lua->SetSetting("rp_jobs.courierSeconds", "10", &why));
    Use(w, ala, "Ala", kBoardAt, "Tablica kurierska");
    to = Destination(TaskWith(w, ala, "Paczka → "));
    w.Advance(16000);
    CHECK(Hears(w, ala, "Czas minął: zadanie przepadło."));
    CHECK(w.Until([&] { return Task(ala).empty(); }));
    Deliver(w, ala, "Ala", to);
    CHECK(Hears(w, ala, "Nic tu teraz nie masz do oddania."));
    CHECK(w.lua->SetSetting("rp_jobs.courierSeconds", "180", &why));
    Use(w, ala, "Ala", kBoardAt + 1, "Tablica kurierska");
    TaskWith(w, ala, "Paczka → ");
    CHECK(Command(w, ala, "/praca stop", "Zadanie porzucone."));
    CHECK(Command(w, ala, "/praca stop", "Nie masz teraz zadania."));
    have = Cash(kAla);

    // ---- pay that does not fit: the parcel stays to be handed in, and is paid once ----
    Use(w, ala, "Ala", kBoardAt, "Tablica kurierska");
    to = Destination(TaskWith(w, ala, "Paczka → "));
    CHECK(w.lua->SetSetting("rp_inventory.capacity", "3", &why));
    w.For(300);
    Deliver(w, ala, "Ala", to);
    CHECK(Hears(w, ala, "Nie zmieścisz zapłaty. Zrób miejsce i oddaj jeszcze raz."));
    TaskWith(w, ala, to);
    CHECK(Cash(kAla) == have && Balanced());
    CHECK(w.lua->SetSetting("rp_inventory.capacity", "30", &why));
    w.For(600);
    ala.client.Interact(Marked(ala, to));
    const int64_t once = 8 + static_cast<int64_t>((StopAt(to) - kBoardAt) / 200);
    CHECK(w.Until([&] { return Cash(kAla) == have + once; }));
    CHECK(w.Until([&] { return Task(ala).empty(); }));
    CHECK(Balanced());

    // ---- work that takes time ----
    Use(w, ala, "Ala", kWoodAt, "Drwalnia");
    CHECK(Hears(w, ala, "Praca trwa 5 s. Nie odchodź."));
    TaskWith(w, ala, "Rąbiesz drewno");
    // others see the axe in the hand while the work goes on
    CHECK(w.Until([&] { return w.Named("Ala")->look.held == "StoneAxe"; }));
    w.For(1000);
    CHECK(Has(kAla, "wood") == 0);  // not before the time is over
    w.Advance(8000);
    CHECK(w.Until([&] { return Has(kAla, "wood") == 3; }));
    CHECK(w.Until([&] { return w.Named("Ala")->look.held.empty(); }));
    Use(w, ala, "Ala", kWoodAt + 1, "Drwalnia");
    TaskWith(w, ala, "Rąbiesz drewno");
    Go(w, ala, "Ala", kWoodAt + 3000);
    CHECK(Hears(w, ala, "Odchodzisz: praca przerwana."));
    CHECK(w.Until([&] { return w.Named("Ala")->look.held.empty(); }));
    w.Advance(8000);
    w.For(500);
    CHECK(Has(kAla, "wood") == 3);
    // and the merchant buys the wood
    Use(w, ala, "Ala", kShopAt, "Kupiec");
    CHECK(w.Until([&] { return !RowOf(ala, kShop, "selling", "Drewno").empty(); }));
    have = Cash(kAla);
    Deal(ala, kShop, "sell_" + RowOf(ala, kShop, "selling", "Drewno"), "3");
    CHECK(Waits(w, ala, kShop, "Sprzedano: 3 × Drewno za 12."));
    CHECK(Cash(kAla) == have + 12 && Balanced());
    Click(ala, kShop, "close");

    // ---- standing watch is the Watch's work ----
    Use(w, ala, "Ala", kWatchAt, "Posterunek");
    CHECK(Hears(w, ala, "Wartę pełni tylko Straż."));
    CHECK(w.lua->SetSetting("rp_jobs.watchFaction", "", &why));
    have = Cash(kAla);
    w.For(600);
    ala.client.Interact(Marked(ala, "Posterunek"));
    TaskWith(w, ala, "Warta");
    w.Advance(8000);
    CHECK(w.Until([&] { return Cash(kAla) == have + 12; }));
    CHECK(Balanced());

    // ---- death takes the job; a job taken again waits when it should ----
    Use(w, ala, "Ala", kBoardAt, "Tablica kurierska");
    TaskWith(w, ala, "Paczka → ");
    CHECK(w.server.Kill(SerialOf(w, "Ala"), "test"));
    CHECK(Hears(w, ala, "Zadanie przerwane."));
    CHECK(w.Until([&] { return Task(ala).empty(); }));
    CHECK(w.lua->Errors() == 0);
}

void TestCooldown() {
    Fresh();
    World w("off", Town({{"rp_jobs.cooldownSeconds", "100"}}));
    Player ala("ala");
    CHECK(NewCharacter(w, ala, "Ala", "Alinka", kAla));
    Use(w, ala, "Ala", kBoardAt, "Tablica kurierska");
    TaskWith(w, ala, "Paczka → ");
    CHECK(Command(w, ala, "/praca stop", "Zadanie porzucone."));
    Use(w, ala, "Ala", kBoardAt + 1, "Tablica kurierska");
    CHECK(Hears(w, ala, "Na tę pracę poczekaj jeszcze"));
    // leaving the server does not shorten the wait
    w.Leave(ala);
    CHECK(Back(w, ala, "Ala", "Alinka"));
    Use(w, ala, "Ala", kBoardAt, "Tablica kurierska");
    CHECK(Hears(w, ala, "Na tę pracę poczekaj jeszcze"));
    Use(w, ala, "Ala", kHeraldAt, "Herold");  // another job does not wait
    TaskWith(w, ala, "Poselstwo 1/3");
    CHECK(w.lua->Errors() == 0);
}

// ---------------------------------------------------------------- the staff
bool Groups(World& w, const std::string& nick, bool some) {
    return w.Until([&] { return w.Named(nick) && w.Named(nick)->groups.empty() != some; });
}
bool Gone(World& w, Player& p, const std::string& reason) {
    const bool gone = w.Until([&] { return p.client.Closed(); });
    const ClientEvent* last = p.Last(Type::Rejected);
    const bool why = last && last->text.find(reason) != std::string::npos;
    if (!why) std::printf("  removed with: %s\n", last ? last->text.c_str() : "(nothing)");
    w.players.erase(std::remove(w.players.begin(), w.players.end(), &p), w.players.end());
    return gone && why;
}
// logging in to a banned account fails, and says so
bool Banned(World& w, Player& p, const std::string& nick, const std::string& account) {
    if (!w.Join(p, nick) || !w.Until([&] { return p.Open(kLogin); })) return false;
    p.client.UiEvent(kLogin, "login", {{"name", account}, {"password", kPassword}});
    const bool said = w.Until([&] { return p.Shows(kLogin, "To konto jest zbanowane."); });
    w.Leave(p);
    return said;
}

void TestAdmin() {
    Fresh();
    Player adam("adam"), mila("mila"), ala("ala"), olek("olek"), ewa("ewa");
    {
        World w("off", Town());
        CHECK(NewCharacter(w, adam, "Adam", "Adamo", kAdam));
        CHECK(NewCharacter(w, mila, "Mila", "Milka", kMila));
        CHECK(NewCharacter(w, ala, "Ala", "Alinka", kAla));
        CHECK(NewCharacter(w, olek, "Olek", "Olus", kOlek));
        // before anybody is staff: no panel, no commands
        CHECK(w.Until([&] { return adam.Wants("f4"); }));
        Press(ala, "f4");
        CHECK(Command(w, ala, "/kick " + IdOf(w, "Olek") + " bo tak", "Brak uprawnień."));
        CHECK(Command(w, ala, "/daj " + IdOf(w, "Ala") + " coin 100", "Brak uprawnień."));
        CHECK(Command(w, ala, "/grupa Alinka dodaj admin", "Brak uprawnień."));
        CHECK(!ala.Open(kPanel));
        w.server.ChangeGroup("Adamo", "admin", true);
        w.server.ChangeGroup("Milka", "moderator", true);
        CHECK(Groups(w, "Adam", true) && Groups(w, "Mila", true));
        w.For(300);
        CHECK(w.server.Accounts()->Allows({"moderator"}, "rp.admin.kick") &&
              !w.server.Accounts()->Allows({"moderator"}, "rp.economy.give") &&
              !w.server.Accounts()->Allows({"moderator"}, "rp.admin.unban") &&
              w.server.Accounts()->Allows({"admin"}, "rp.economy.give"));

        // nobody acts on somebody of their level or above
        CHECK(Command(w, mila, "/kick " + IdOf(w, "Adam") + " spam", "Nie na kimś równym ani wyższym od ciebie."));
        CHECK(Command(w, mila, "/mute " + IdOf(w, "Adam") + " 5", "Nie na kimś równym ani wyższym od ciebie."));
        CHECK(Command(w, mila, "/daj " + IdOf(w, "Ala") + " coin 100", "Brak uprawnień."));
        CHECK(Command(w, mila, "/banip " + IdOf(w, "Ala") + " 5 x", "Adresu nie możesz zablokować."));
        CHECK(Command(w, mila, "/grupa Milka dodaj admin", "Brak uprawnień."));
        CHECK(Command(w, mila, "/uprawnienie moderator rp.economy.give dodaj", "Brak uprawnień."));
        CHECK(Command(w, mila, "/ustawfrakcje " + IdOf(w, "Ala") + " straz", "Brak uprawnień."));
        CHECK(Command(w, mila, "/punktstartu", "Brak uprawnień."));
        CHECK(Command(w, mila, "/czas 1", "Brak uprawnień."));

        // ---- muting ----
        CHECK(Command(w, mila, "/mute " + IdOf(w, "Ala") + " 5 zalew", "Wyciszenie na 5 min: Alina Bank [Alinka]."));
        CHECK(Hears(w, ala, "Masz wyciszenie na 5 min: zalew."));
        for (const char* line : {"cisza?", "/me macha", "/k hej", "/o halo"})
            CHECK(Command(w, ala, line, "Masz wyciszenie jeszcze 5 min."));
        w.For(300);
        CHECK(!olek.Heard("cisza?") && !olek.Heard("macha") && !olek.Heard("halo"));
        CHECK(Command(w, mila, "/unmute " + IdOf(w, "Olek"), "Nie ma wyciszenia."));
        CHECK(Command(w, mila, "/mute " + IdOf(w, "Olek") + " 99999", "Wyciszenie: od 1 do 10080 minut."));

        // ---- teleports ----
        Go(w, adam, "Adam", 500);
        Go(w, ala, "Ala", 4000, 100);
        CHECK(Command(w, adam, "/tp " + IdOf(w, "Ala"), "Teleport do: Alina Bank [Alinka]."));
        CHECK(w.Until([&] { return At_(adam, 4120, 100); }));
        Go(w, adam, "Adam", 4120, 100);
        CHECK(Command(w, mila, "/tphere " + IdOf(w, "Ala"), "Przeniesiono do ciebie: Alina Bank [Alinka]."));
        CHECK(Hears(w, ala, "Teleport przez administrację."));
        CHECK(Command(w, adam, "/tp 111 222 33", "Teleport."));
        // numbers no place can have: told how to use it, not an error of the script (found by fuzz_server)
        for (const char* beyond : {"/tp 1e999 0 0", "/tp 0 1e308 0", "/tp 0 0 -100000001"})
            CHECK(Command(w, adam, beyond, "Użycie: /tp numer albo /tp x y z"));
        CHECK(Count("[lua] ERROR rp_admin") == 0);
        CHECK(w.Until([&] { return At_(adam, 111, 222); }));
        CHECK(Command(w, ala, "/tp 1 1 1", "Brak uprawnień."));
        // the dead are not moved (a move would bring them back); /ozyw brings them back
        CHECK(w.server.Kill(SerialOf(w, "Ala"), "test"));
        CHECK(Command(w, adam, "/tphere " + IdOf(w, "Ala"), "Ta osoba nie żyje albo nie jest w świecie."));
        CHECK(w.Named("Ala")->dead);
        CHECK(Command(w, mila, "/heal " + IdOf(w, "Ala"), "Martwą postać przywraca /ozyw."));
        CHECK(Command(w, mila, "/ozyw " + IdOf(w, "Ala"), "Postać wraca: Alina Bank [Alinka]."));
        CHECK(w.Until([&] { return !w.Named("Ala")->dead; }));
        CHECK(w.server.SetStat(SerialOf(w, "Ala"), "health", 10));
        CHECK(Command(w, mila, "/heal " + IdOf(w, "Ala"), "Pełne zdrowie: Alina Bank [Alinka]."));
        CHECK(w.Until([&] { return Stat_(w, "Ala", "health") == 100; }));

        // ---- things and money ----
        CHECK(Command(w, adam, "/daj " + IdOf(w, "Ala") + " coin 50", "Dodano monety: 50 dla Alina Bank."));
        CHECK(Hears(w, ala, "Dostajesz monety: 50."));
        CHECK(Cash(kAla) == 70 && Booked("admin") == 50 && Balanced());
        CHECK(Command(w, adam, "/daj " + IdOf(w, "Ala") + " bread 2", "Dodano."));
        CHECK(Has(kAla, "bread") == 5);
        CHECK(Command(w, adam, "/daj " + IdOf(w, "Ala") + " zloto 2", "Użycie: /daj numer przedmiot ile"));
        CHECK(Command(w, adam, "/daj " + IdOf(w, "Ala") + " coin -2", "Użycie: /daj numer przedmiot ile"));
        CHECK(Command(w, adam, "/salda", "Gotówka 130 + bank 0 = 130, w księdze 130: zgadza się."));

        // ---- the world and words to all ----
        CHECK(Command(w, adam, "/czas 22 15", "Czas ustawiony."));
        CHECK(std::fabs(w.server.ClockSeconds() - (22 * 3600 + 15 * 60)) < 120);
        CHECK(Chat(w, mila, "/ogloszenie Witajcie w Rozstajach") && Hears(w, olek, "Ogłoszenie: Witajcie w Rozstajach"));

        // ---- where new characters start ----
        Go(w, adam, "Adam", 2222, 333);
        CHECK(Command(w, adam, "/punktstartu", "Tu zaczynają teraz postacie na mapie valley."));
        CHECK(w.Join(ewa, "Ewa") && Account(w, ewa, "register", "Ewka"));
        ewa.client.UiEvent(kCharacters, "create", {{"firstname", "Ewa"}, {"lastname", "Bank"}});
        CHECK(Dressed(w, ewa));
        CHECK(w.Until([&] { return ewa.Shows(kCharacters, kEwa); }));
        ewa.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return At_(ewa, 2222, 333); }));
        CHECK(w.Until([&] { return ewa.Open(kNeeds) && Cash(kEwa) == 20; }));

        // ---- kicking and banning ----
        CHECK(Chat(w, mila, "/kick " + IdOf(w, "Ewa") + " spam"));
        CHECK(Gone(w, ewa, "Wyrzucenie z serwera: spam."));
        CHECK(Command(w, mila, "/ban " + IdOf(w, "Olek") + " 0 spam", "Możesz banować najwyżej na 10080 min."));
        CHECK(Command(w, mila, "/ban " + IdOf(w, "Olek") + " 20000 spam", "Możesz banować najwyżej na 10080 min."));
        CHECK(Command(w, mila, "/ban " + IdOf(w, "Olek") + " 60", "Podaj powód."));
        CHECK(Command(w, mila, "/ban Ewka 60 spam", "Konta, którego nie ma na serwerze, banuje administrator."));
        CHECK(Command(w, mila, "/ban " + IdOf(w, "Olek") + " 60 obrazy", "Ban na 60 min: Olek Bank [Olus]."));
        CHECK(Gone(w, olek, "obrazy"));
        CHECK(Banned(w, olek, "Olek", "Olus"));
        CHECK(Command(w, mila, "/unban Olus", "Brak uprawnień."));
        CHECK(Command(w, adam, "/bany", "Banów: 1."));
        CHECK(Command(w, adam, "/unban Olus", "Ban zdjęty: Olus."));
        CHECK(Back(w, olek, "Olek", "Olus"));
        CHECK(Command(w, adam, "/ban Ewka 0 oszustwa", "Ban na zawsze: konto Ewka."));
        CHECK(Banned(w, ewa, "Ewa", "Ewka"));

        // ---- the log ----
        CHECK(Command(w, mila, "/dziennik", "Adamo: ban Ewka (na zawsze: oszustwa)"));
        CHECK(Number("SELECT COUNT(*) FROM rp_admin_log WHERE actor = 'Milka' AND action = 'kick'") == 1);
        CHECK(Number("SELECT COUNT(*) FROM rp_admin_log WHERE action = 'mute'") == 1);
        CHECK(Number("SELECT COUNT(*) FROM rp_admin_log WHERE action = 'give'") == 2);

        // ---- the panel ----
        Press(adam, "f4");
        CHECK(w.Until([&] { return adam.Open(kPanel) && !RowOfPanel(adam, kAla).empty(); }));
        CHECK(Raw(adam, kPanel, "canBan") == "true");
        CHECK(w.Until([&] { return Raw(adam, kPanel, "log").find("oszustwa") != std::string::npos; }));
        const std::string alaRow = RowOfPanel(adam, kAla);
        Click(adam, kPanel, "select_" + alaRow);
        CHECK(w.Until([&] { return Text(adam, kPanel, "selected") == alaRow; }));
        Click(adam, kPanel, "unmute", {{"reason", ""}, {"minutes", "10"}});
        CHECK(Waits(w, adam, kPanel, "Koniec wyciszenia: Alina Bank [Alinka]."));
        CHECK(Command(w, ala, "znowu mówię", "znowu mówię"));
        Click(adam, kPanel, "mute", {{"reason", "z panelu"}, {"minutes", "3"}});
        CHECK(Waits(w, adam, kPanel, "Wyciszenie na 3 min: Alina Bank [Alinka]."));
        CHECK(w.Until([&] { return Raw(adam, kPanel, "players").find("wyciszenie 3 min") != std::string::npos; }));
        // a forged action, and a number nobody has
        Click(adam, kPanel, "give_everything");
        Click(adam, kPanel, "select_999");
        Click(adam, kPanel, "kick", {{"reason", "x"}});
        CHECK(Waits(w, adam, kPanel, "Nie ma takiego gracza (numery: /gracze, panel F4)."));
        // the moderator's panel shows what a moderator may
        Press(mila, "f4");
        CHECK(w.Until([&] { return mila.Open(kPanel) && Raw(mila, kPanel, "canBan") == "true"; }));
        Click(mila, kPanel, "select_" + IdOf(w, "Adam"));
        Click(mila, kPanel, "kick", {{"reason", "x"}});
        CHECK(Waits(w, mila, kPanel, "Nie na kimś równym ani wyższym od ciebie."));
        // losing the group closes it
        CHECK(Command(w, adam, "/grupa Milka usun moderator", "Grupy konta Milka: żadne"));
        CHECK(w.Until([&] { return !mila.Open(kPanel); }));
        Press(mila, "f4");
        w.For(500);
        CHECK(!mila.Open(kPanel));
        CHECK(Command(w, adam, "/grupa Alinka dodaj moderator", "Grupy konta Alinka: moderator"));
        CHECK(Command(w, adam, "/uprawnienie moderator", "moderator może: rp.admin.announce"));
        Press(adam, "f4");
        CHECK(w.Until([&] { return !adam.Open(kPanel); }));

        // ---- a coin from nowhere is found ----
        CHECK(Query("INSERT INTO rp_ledger(at, kind, amount, `character`, note) VALUES(0, 'test', -3, 0, '')").ok);
        CHECK(Command(w, adam, "/salda", "RÓŻNICA 3!"));
        CHECK(Query("DELETE FROM rp_ledger WHERE kind = 'test'").ok);
        CHECK(Command(w, adam, "/salda", "zgadza się."));
        CHECK(w.lua->Errors() == 0);
    }
    // ---- after a restart: the mute, the start place and the staff stay ----
    {
        World w("off", Town());
        CHECK(Back(w, ala, "Ala", "Alinka"));
        CHECK(Command(w, ala, "słychać?", "Masz wyciszenie jeszcze"));
        CHECK(Back(w, adam, "Adam", "Adamo"));
        Go(w, adam, "Adam", 2222, 333);
        CHECK(Command(w, adam, "/ozyw " + IdOf(w, "Ala"), "Ta postać żyje albo jej nie ma."));
        CHECK(Command(w, adam, "/pozycja", "obrót"));
        Player nowy("nowy");
        CHECK(w.Join(nowy, "Nowy") && Account(w, nowy, "register", "Nowik"));
        nowy.client.UiEvent(kCharacters, "create", {{"firstname", "Nowy"}, {"lastname", "Bank"}});
        CHECK(Dressed(w, nowy));
        CHECK(w.Until([&] { return nowy.Shows(kCharacters, "Nowy Bank"); }));
        nowy.client.UiEvent(kCharacters, "pick1");
        CHECK(w.Until([&] { return At_(nowy, 2222, 333); }));
        CHECK(w.lua->Errors() == 0);
        w.Leave(nowy);
    }
}

// ---------------------------------------------------------------- the money under random requests
void TestChaos() {
    Fresh();
    // the bank and the merchant side by side, so that everybody can use both from where they stand
    const Settings close = Town({{"rp_economy.bankValley", "900 0 0"}, {"rp_economy.shopValley", "1100 0 0"},
                                 {"rp_inventory.slots", "8"}, {"rp_inventory.capacity", "12"}});
    const std::string names[3] = {kAla, kOlek, kEwa};
    const std::string nicks[3] = {"Ala", "Olek", "Ewa"};
    int64_t before = 0;
    {
        World w("off", close);
        Player ala("ala"), olek("olek"), ewa("ewa");
        Player* players[3] = {&ala, &olek, &ewa};
        const std::string accounts[3] = {"Alinka", "Olus", "Ewka"};
        for (int i = 0; i < 3; i++) {
            CHECK(NewCharacter(w, *players[i], nicks[i], accounts[i], names[i]));
            Go(w, *players[i], nicks[i], 1000.0f + i);
        }
        std::mt19937 random(20261128);
        auto pick = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
        auto amount = [&] {
            static const char* odd[] = {"0", "-1", "abc", "999999999999", "1.5"};
            return pick(10) == 0 ? std::string(odd[pick(5)]) : std::to_string(1 + pick(pick(6) == 0 ? 60 : 3));
        };
        auto rows = [&](const Player& p, const std::string& doc, const std::string& list) {
            std::vector<std::string> ids;
            const std::string all = Raw(p, doc, list);
            for (size_t at = all.find("\"id\":\""); at != std::string::npos; at = all.find("\"id\":\"", at + 6))
                ids.push_back(all.substr(at + 6, all.find('"', at + 6) - at - 6));
            return ids;
        };
        auto any = [&](const std::vector<std::string>& ids) {
            return ids.empty() ? std::string("1") : ids[static_cast<size_t>(pick(static_cast<int>(ids.size())))];
        };
        int checks = 0;
        std::map<std::string, int> seen;
        for (int step = 0; step < 900; step++) {
            const int who = pick(3), other = (who + 1 + pick(2)) % 3;
            Player& p = *players[who];
            const int what = pick(20);
            if (what == 0) {
                if (Marked(p, "Bank")) p.client.Interact(Marked(p, "Bank"));
            } else if (what == 1) {
                if (Marked(p, "Kupiec")) p.client.Interact(Marked(p, "Kupiec"));
            } else if (what <= 4 && p.Open(kBank)) {
                const char* actions[] = {"deposit", "withdraw", "transfer", "treasury_deposit"};
                Click(p, kBank, actions[pick(4)], {{"amount", amount()}, {"target", names[other]}});
                seen["bank"]++;
            } else if (what <= 6 && p.Open(kShop)) {
                const char* wares[] = {"buy_bread", "buy_apple", "buy_water", "buy_wood", "buy_coin"};
                if (pick(2)) Deal(p, kShop, wares[pick(5)], amount());
                else Deal(p, kShop, "sell_" + any(rows(p, kShop, "selling")), amount());
                seen["shop"]++;
            } else if (what == 7) {
                if (p.Open(kBag)) {
                    const std::string id = any(rows(p, kBag, "items"));
                    Click(p, kBag, "select_" + id);
                    if (pick(2)) Click(p, kBag, "drop_" + id, {{"amount", amount()}});
                    else Click(p, kBag, "give_" + id + "_" + IdOf(w, nicks[other]), {{"amount", amount()}});
                    seen["bag"]++;
                } else {
                    Press(p, "i");
                }
            } else if (what == 8) {
                // picks up whatever lies here
                std::vector<uint32_t> piles;
                for (const auto& [id, place] : p.places)
                    if (place.prompt.rfind("Podnieś", 0) == 0) piles.push_back(id);
                if (!piles.empty()) {
                    p.client.Interact(piles[static_cast<size_t>(pick(static_cast<int>(piles.size())))]);
                    seen["pick"]++;
                }
            } else if (what == 9 && !p.Open(kTrade)) {
                Chat(w, p, "/handel " + IdOf(w, nicks[other]));
                Chat(w, *players[other], "/handel tak");
            } else if (what >= 10 && p.Open(kTrade)) {
                const int move = pick(24);
                const std::string v = Version(p);
                if (move <= 2) Deal(p, kTrade, "add_" + any(rows(p, kTrade, "bag")), amount());
                else if (move == 3) Click(p, kTrade, "remove_" + any(rows(p, kTrade, "offer")));
                else if (move <= 11) Click(p, kTrade, "ready_" + v);
                else if (move <= 22) Click(p, kTrade, "accept_" + (pick(6) == 0 ? std::string("1") : v));
                else if (pick(3) == 0) Click(p, kTrade, "cancel");
                seen["trade"]++;
            } else if (what == 19 && pick(3) == 0) {
                if (p.Open(kBag)) Click(p, kBag, "close");
            }
            w.For(static_cast<uint32_t>(pick(3) == 0 ? 60 : 15));
            if (step % 60 == 59) {
                w.For(400);
                CHECK(Balanced());
                checks++;
            }
        }
        w.For(1000);
        CHECK(checks == 15 && Balanced());
        CHECK(Number("SELECT COUNT(*) FROM rp_bank WHERE balance < 0") == 0);
        // enough happened of every kind for the check to mean something
        std::printf("  random requests: bank %d, merchant %d, bag %d, picked up %d, trade %d; trades done %lld, books "
                    "entries %lld\n",
                    seen["bank"], seen["shop"], seen["bag"], seen["pick"], seen["trade"],
                    static_cast<long long>(Trades()), static_cast<long long>(Number("SELECT COUNT(*) FROM rp_ledger")));
        CHECK(seen["bank"] > 30 && seen["shop"] > 20 && seen["trade"] > 30 && seen["pick"] > 3);
        CHECK(Trades() >= 3);
        CHECK(Number("SELECT COUNT(*) FROM rp_bank_log") > 5);
        CHECK(Number("SELECT COUNT(*) FROM rp_ledger WHERE kind LIKE 'shop-%'") > 8);
        CHECK(w.lua->Errors() == 0);
        before = Money();
    }
    // the server's restart changes nothing about the money
    World w("off", close);
    w.For(500);
    CHECK(Money() == before && Books() == before && Balanced());
    CHECK(w.lua->Errors() == 0);
}

// ---------------------------------------------------------------- a world from before the books
void TestOpening() {
    Fresh();
    Player ala("ala");
    {
        World w("off", Town());
        CHECK(NewCharacter(w, ala, "Ala", "Alinka", kAla));
    }
    // as it would be after the stage before: coins, no books
    CHECK(Query("DELETE FROM rp_ledger").ok && Query("DELETE FROM rp_economy_opened").ok);
    {
        World w("off", Town());
        CHECK(w.Until([&] { return Number("SELECT COUNT(*) FROM rp_economy_opened") == 1; }));
        CHECK(w.Until([&] { return Booked("opening") == 20; }));
        CHECK(Balanced());
        CHECK(w.lua->Errors() == 0);
    }
    // only once: a difference later is not written away
    CHECK(Query("DELETE FROM rp_ledger").ok);
    World w("off", Town());
    w.For(800);
    CHECK(Number("SELECT COUNT(*) FROM rp_ledger") == 0);
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_eco_" + std::to_string(enet_time_get()) + "_" +
                                          std::to_string(reinterpret_cast<uintptr_t>(&g_checks)));
    fs::remove_all(g_root);
    fs::create_directories(g_root);
    enet_initialize();
    const std::pair<const char*, void (*)()> tests[] = {
        {"the bank", TestBank},         {"the merchant", TestShop},       {"trade", TestTrade},
        {"factions", TestFactions},     {"jobs", TestJobs},               {"waiting for a job", TestCooldown},
        {"the staff", TestAdmin},       {"random requests", TestChaos},   {"the books' opening", TestOpening}};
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
