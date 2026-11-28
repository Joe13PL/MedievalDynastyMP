// Items (server/core/items.h): the operations and their limits, that a transaction is all or nothing together with the
// script's own statements, what scripts get of it in Lua, many requests for the same things at once, and what is left
// after the server is killed in the middle of its work.
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <tuple>
#include <vector>

#include "../server/core/items.h"
#include "../server/db/database.h"
#include "../server/scripting/lua_host.h"
#include "../server/server.h"
#include "server_db.h"

namespace fs = std::filesystem;
using mdmp::core::Container;
using mdmp::core::ItemOp;
using mdmp::core::ItemResult;
using mdmp::core::ItemTypes;
using mdmp::db::Database;
using mdmp::db::Value;
using Kind = ItemOp::Kind;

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

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

// bread 10 to a stack and 400 g each, coins by the million, a ring of its own, a log of 2 kg
const ItemTypes kTypes = {{"bread", {10, 400}}, {"coin", {1000000, 5}}, {"ring", {1, 20}}, {"log", {5, 2000}}};

ItemOp Add(const std::string& to, const std::string& item, int64_t amount) { return {Kind::Add, to, "", item, 0, amount}; }
ItemOp Remove(const std::string& from, const std::string& item, int64_t amount) {
    return {Kind::Remove, from, "", item, 0, amount};
}
ItemOp Take(const std::string& from, int64_t id, int64_t amount) { return {Kind::Take, from, "", "", id, amount}; }
ItemOp Move(const std::string& from, int64_t id, const std::string& to, int64_t amount = 0) {
    return {Kind::Move, from, to, "", id, amount};
}

struct Items {
    Database db;
    Items(const std::string& name) {
        mdmp::db::Options options;
        options.sandbox = true;
        std::string error;
        const auto& server = mdmp::testdb::TestServer();
        if (server.wanted) {
            CHECK(mdmp::testdb::Empty(server.game, &error) && db.OpenServer(server.game, options, &error));
        } else {
            CHECK(db.Open((g_root / name).string(), options, &error));
        }
        if (!error.empty()) std::printf("  %s\n", error.c_str());
        CHECK(mdmp::core::SetupItems(db, &error));
    }
    bool Make(const std::string& key, int slots = 100, int64_t capacity = 0) {
        return mdmp::core::CreateContainer(db, key, slots, capacity).ok;
    }
    ItemResult Do(const std::vector<ItemOp>& ops, const std::vector<mdmp::db::Statement>& statements = {}) {
        return mdmp::core::Transact(db, kTypes, ops, statements);
    }
    // "ok", or why not
    std::string Try(const std::vector<ItemOp>& ops, const std::vector<mdmp::db::Statement>& statements = {}) {
        const ItemResult r = Do(ops, statements);
        return r.ok ? "ok" : r.error;
    }
    Container In(const std::string& key) {
        Container c;
        CHECK(mdmp::core::ReadContainer(db, kTypes, key, &c).ok);
        return c;
    }
    // "bread:10 bread:5": the stacks in the order of their ids
    std::string Stacks(const std::string& key) {
        std::string out;
        for (const auto& s : In(key).items) out += (out.empty() ? "" : " ") + s.item + ":" + std::to_string(s.amount);
        return out;
    }
    // the id of the n-th stack
    int64_t Id(const std::string& key, size_t n = 0) {
        const Container c = In(key);
        return n < c.items.size() ? c.items[n].id : -1;
    }
};

void TestOperations() {
    Items w("operations.db");
    std::string error;
    CHECK(mdmp::core::SetupItems(w.db, &error));  // again: nothing to do
    CHECK(w.Make("a") && w.Make("b"));
    CHECK(w.In("a").items.empty() && w.In("a").slots == 100 && w.In("a").capacity == 0);
    CHECK(!w.Make("") && !w.Make("two words") && !w.Make(std::string(97, 'k')) && !w.Make("c", 0) && !w.Make("c", 1001) &&
          !w.Make("c", 1, -1));

    // new items join the stacks with room
    CHECK(w.Try({Add("a", "bread", 25)}) == "ok");
    CHECK(w.Stacks("a") == "bread:10 bread:10 bread:5" && w.In("a").weight == 25 * 400);
    CHECK(w.Try({Add("a", "bread", 3)}) == "ok" && w.Stacks("a") == "bread:10 bread:10 bread:8");
    // out of whichever stacks, the latest first
    CHECK(w.Try({Remove("a", "bread", 12)}) == "ok" && w.Stacks("a") == "bread:10 bread:6");
    CHECK(w.Try({Remove("a", "bread", 17)}) == "not-enough" && w.Stacks("a") == "bread:10 bread:6");
    CHECK(w.Try({Remove("a", "ring", 1)}) == "not-enough");
    // out of one stack
    const ItemResult taken = w.Do({Take("a", w.Id("a", 1), 2)});
    CHECK(taken.ok && taken.done.size() == 1 && taken.done[0].item == "bread" && taken.done[0].amount == 2);
    CHECK(w.Stacks("a") == "bread:10 bread:4");
    CHECK(w.Try({Take("a", w.Id("a", 1), 5)}) == "not-enough");
    CHECK(w.Try({Take("a", w.Id("a", 1), 4)}) == "ok" && w.Stacks("a") == "bread:10");

    // a stack moved whole keeps its id; a part of one gets a new id
    CHECK(w.Try({Add("a", "ring", 1)}) == "ok");
    const int64_t ring = w.Id("a", 1);
    CHECK(w.Try({Move("a", ring, "b")}) == "ok" && w.Stacks("b") == "ring:1" && w.Id("b") == ring);
    const int64_t loaf = w.Id("a");
    CHECK(w.Try({Move("a", loaf, "b", 3)}) == "ok" && w.Stacks("a") == "bread:7" && w.Stacks("b") == "ring:1 bread:3");
    CHECK(w.Id("a") == loaf && w.Id("b", 1) != loaf);
    // and joins what has room there; what is left over of a whole stack stays itself
    CHECK(w.Try({Add("a", "bread", 3)}) == "ok" && w.Stacks("a") == "bread:10");
    const ItemResult moved = w.Do({Move("a", loaf, "b")});
    CHECK(moved.ok && moved.done[0].item == "bread" && moved.done[0].amount == 10);
    CHECK(w.Stacks("a").empty() && w.Stacks("b") == "bread:3 ring:1 bread:10");
    CHECK(w.Id("b") == loaf);  // the lowest id comes first: what is left of the stack that moved over
    CHECK(w.Try({Move("b", loaf, "a", 4)}) == "not-enough");
    CHECK(w.Try({Move("b", loaf, "b")}) == "same-container");

    // a stack is reached only through the container it is in
    CHECK(w.Try({Take("a", ring, 1)}) == "no-item" && w.Try({Move("a", ring, "b")}) == "no-item");
    CHECK(w.Try({Take("b", 999999, 1)}) == "no-item");
    CHECK(w.Try({Add("c", "bread", 1)}) == "no-container" && w.Try({Move("b", ring, "c")}) == "no-container" &&
          w.Try({Take("c", ring, 1)}) == "no-container");
    CHECK(w.Try({Add("a", "stone", 1)}) == "unknown-item");
    const std::vector<ItemOp> bad = {Add("a", "bread", 0),      Add("a", "bread", -5),
                                     Add("a", "Bread", 1),      Add("a", "coin", mdmp::core::kMaxAmount + 1),
                                     Remove("a", "bread", 0),   Take("b", ring, 0),
                                     Take("b", 0, 1),           Move("b", ring, "a", -1),
                                     Move("b", ring, "two words")};
    for (const ItemOp& op : bad) CHECK(w.Try({op}) == "bad-operation");
    CHECK(w.Try({}) == "bad-operation" && w.Try(std::vector<ItemOp>(65, Add("a", "coin", 1))) == "bad-operation");
    CHECK(w.Stacks("a").empty() && w.Stacks("b") == "bread:3 ring:1 bread:10");

    // all of the operations, or none
    CHECK(w.Try({Add("a", "coin", 50), Take("b", ring, 1), Take("b", ring, 1)}) == "no-item");
    CHECK(w.Stacks("a").empty() && w.Stacks("b") == "bread:3 ring:1 bread:10");
    CHECK(w.Do({Add("a", "coin", 50), Take("b", ring, 1)}).done.size() == 2);
    CHECK(w.Stacks("a") == "coin:50" && w.Stacks("b") == "bread:3 bread:10");

    // an empty container can go, also at the end of the transaction that empties it
    CHECK(w.Make("pile") && w.Try({Add("pile", "bread", 2)}) == "ok");
    const ItemOp destroy{Kind::Destroy, "pile"};
    CHECK(w.Try({destroy}) == "not-empty");
    CHECK(w.Try({Move("pile", w.Id("pile"), "b"), destroy, Add("pile", "coin", 1)}) == "no-container" &&
          w.Stacks("pile") == "bread:2");  // all of it undone
    CHECK(w.Try({Move("pile", w.Id("pile"), "b"), destroy}) == "ok");
    Container gone;
    CHECK(mdmp::core::ReadContainer(w.db, kTypes, "pile", &gone).error == "no-container");
    CHECK(w.Try({destroy}) == "no-container");
    CHECK(w.Try({Remove("b", "bread", 2)}) == "ok");

    // an id is never given out again
    const int64_t last = w.Id("a");
    CHECK(w.Try({Take("a", last, 50), Add("a", "coin", 1)}) == "ok" && w.Id("a") > last);
}

// what is left of items (uses), when they were made (stamp), and using them up (Spend)
void TestUsesAndStamps() {
    Items w("uses.db");
    CHECK(w.Make("t") && w.Make("u"));
    // an axe of three uses, a waterskin of four portions (five to a stack), a pear that goes off
    ItemTypes types = kTypes;
    types["axe"] = {1, 2000, 3};
    types["skin"] = {5, 500, 4};
    types["empty"] = {5, 200};
    types["pear"] = {10, 100, 0, true};
    types.stamp = 7;
    const auto doing = [&](const std::vector<ItemOp>& ops) {
        return mdmp::core::Transact(w.db, types, ops);
    };
    const auto in = [&](const std::string& key) {
        Container c;
        CHECK(mdmp::core::ReadContainer(w.db, types, key, &c).ok);
        return c;
    };
    // "axe:1/3" is a stack of one with three uses; "@7": its stamp
    const auto all = [&](const std::string& key) {
        std::string out;
        for (const auto& s : in(key).items) {
            out += (out.empty() ? "" : " ") + s.item + ":" + std::to_string(s.amount);
            if (s.uses) out += "/" + std::to_string(s.uses);
            if (s.stamp) out += "@" + std::to_string(s.stamp);
        }
        return out;
    };
    const auto spend = [](const std::string& key, int64_t id, int64_t by,
                          std::vector<std::pair<std::string, int64_t>> into = {}) {
        ItemOp op{Kind::Spend, key, "", "", id, by};
        op.into = std::move(into);
        return op;
    };
    CHECK(doing({Add("t", "axe", 2)}).ok && all("t") == "axe:1/3 axe:1/3");
    const int64_t axe = in("t").items[0].id;
    ItemResult r = doing({spend("t", axe, 1)});
    CHECK(r.ok && r.done[0].item == "axe" && r.done[0].amount == 1 && r.done[0].uses == 2);
    CHECK(all("t") == "axe:1/2 axe:1/3" && in("t").items[0].id == axe);  // a single one keeps its id
    r = doing({spend("t", axe, 5, {{"log", 1}})});  // more than is left: used up
    CHECK(r.ok && r.done[0].uses == 0 && all("t") == "axe:1/3 log:1");
    CHECK(doing({spend("t", in("t").items[1].id, 1)}).error == "no-uses");  // a log is not used up
    CHECK(doing({spend("t", 999999, 1)}).error == "no-item" && doing({spend("u", in("t").items[0].id, 1)}).error == "no-item");
    CHECK(doing({spend("t", in("t").items[0].id, 0)}).error == "bad-operation");
    CHECK(doing({spend("t", in("t").items[0].id, 3, {{"Bad", 1}})}).error == "bad-operation");
    CHECK(doing({spend("t", in("t").items[0].id, 3, {{"log", 0}})}).error == "bad-operation");
    CHECK(doing({spend("t", in("t").items[0].id, 3, {5, {"log", 1}})}).error == "bad-operation");
    CHECK(doing({spend("t", in("t").items[0].id, 3, {{"stone", 1}})}).error == "unknown-item");
    CHECK(all("t") == "axe:1/3 log:1");  // nothing of what was refused happened

    // one of a stack: it goes apart, and joins others as used as it is
    CHECK(doing({Add("u", "skin", 3)}).ok && all("u") == "skin:3/4");
    const int64_t full = in("u").items[0].id;
    CHECK(doing({spend("u", full, 1, {{"empty", 1}})}).ok && all("u") == "skin:2/4 skin:1/3");
    CHECK(doing({spend("u", full, 1, {{"empty", 1}})}).ok && all("u") == "skin:1/4 skin:2/3");
    const int64_t used = in("u").items[1].id;
    CHECK(doing({spend("u", used, 3, {{"empty", 1}})}).ok && all("u") == "skin:1/4 skin:1/3 empty:1");
    CHECK(doing({spend("u", used, 3, {{"empty", 1}})}).ok && all("u") == "skin:1/4 empty:2");  // joins the empty ones

    // said on adding; stacks that differ are not put together; a move keeps both
    ItemOp half = Add("u", "skin", 1);
    half.uses = 2;
    CHECK(doing({half}).ok && all("u") == "skin:1/4 empty:2 skin:1/2");
    CHECK(doing({Add("u", "pear", 3)}).ok);
    types.stamp = 9;
    CHECK(doing({Add("u", "pear", 2)}).ok);
    ItemOp old = Add("u", "pear", 1);
    old.stamp = 7;
    CHECK(doing({old}).ok && all("u") == "skin:1/4 empty:2 skin:1/2 pear:4@7 pear:2@9");
    CHECK(doing({Move("u", in("u").items[3].id, "t", 1)}).ok && all("t") == "axe:1/3 log:1 pear:1@7");
    // a whole stack keeps its id, older than that of the part moved before it
    CHECK(doing({Move("u", in("u").items[4].id, "t")}).ok && all("t") == "axe:1/3 log:1 pear:2@9 pear:1@7");
    CHECK(doing({Move("u", in("u").items[2].id, "t")}).ok && all("t") == "axe:1/3 log:1 skin:1/2 pear:2@9 pear:1@7");
    // what a used-up thing turns into is new: of the moment, with its own uses
    CHECK(doing({spend("t", in("t").items[0].id, 3, {{"pear", 2}, {"skin", 1}})}).ok);
    CHECK(all("t") == "log:1 skin:1/2 pear:4@9 pear:1@7 skin:1/4");

    // one kept from before its type had uses is as a new one
    ItemTypes before = types;
    before["ring"] = {1, 20};
    CHECK(mdmp::core::Transact(w.db, before, {Add("t", "ring", 1)}).ok);
    types["ring"] = {1, 20, 5};
    const Container now = in("t");
    CHECK(now.items.back().item == "ring" && now.items.back().uses == 5);
    CHECK(doing({spend("t", now.items.back().id, 2)}).done[0].uses == 3);
}

void TestLimits() {
    Items w("limits.db");
    CHECK(w.Make("two", 2) && w.Make("light", 100, 4000) && w.Make("big"));
    CHECK(w.Try({Add("two", "bread", 21)}) == "full" && w.Stacks("two").empty());
    CHECK(w.Try({Add("two", "bread", 20)}) == "ok");
    CHECK(w.Try({Add("two", "ring", 1)}) == "full" && w.Try({Add("two", "bread", 1)}) == "full");
    CHECK(w.Try({Add("light", "log", 3)}) == "too-heavy");
    CHECK(w.Try({Add("light", "log", 2)}) == "ok" && w.In("light").weight == 4000);
    CHECK(w.Try({Add("light", "coin", 1)}) == "too-heavy");
    CHECK(w.Try({Add("big", "log", 5)}) == "ok" && w.Try({Move("big", w.Id("big"), "light", 1)}) == "too-heavy");
    // two things change places: only how it ends counts
    CHECK(w.Try({Add("big", "ring", 1)}) == "ok");
    const int64_t ring = w.Id("big", 1);
    CHECK(w.Try({Move("big", ring, "two"), Move("two", w.Id("two"), "big")}) == "ok");
    CHECK(w.Stacks("two") == "bread:10 ring:1" && w.Stacks("big") == "bread:10 log:5");
    // new, tighter limits: what is there stays, nothing is added to what is over them, and it can be taken out
    CHECK(w.Make("two", 1, 100) && w.Stacks("two") == "bread:10 ring:1");
    CHECK(w.Try({Add("two", "coin", 1)}) == "full");
    CHECK(w.Try({Take("two", w.Id("two"), 1)}) == "ok");
    CHECK(w.Try({Add("two", "bread", 1)}) == "too-heavy");
    CHECK(w.Try({Move("two", w.Id("two", 1), "big")}) == "ok" && w.Stacks("two") == "bread:9");
    // a vast amount of what does not stack is refused at once, not made one by one
    const auto start = std::chrono::steady_clock::now();
    CHECK(w.Try({Add("big", "ring", mdmp::core::kMaxAmount)}) == "full");
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
    // coins by the thousand million are one stack at most a million each
    CHECK(w.Make("purse", 3));
    CHECK(w.Try({Add("purse", "coin", 3000000)}) == "ok" && w.Try({Add("purse", "coin", 1)}) == "full");

    // a type nobody says anything about any more: its stacks move, are never put together, and weigh nothing
    CHECK(w.Make("old") && w.Make("older", 100, 10));
    CHECK(w.Try({Add("old", "bread", 4)}) == "ok");
    const int64_t loaf = w.Id("old");
    ItemTypes without = kTypes;
    without.erase("bread");
    CHECK(mdmp::core::Transact(w.db, without, {Move("old", loaf, "older", 1)}).ok);
    CHECK(mdmp::core::Transact(w.db, without, {Move("old", loaf, "older", 1)}).ok);
    CHECK(w.Stacks("older") == "bread:1 bread:1");
    Container c;
    CHECK(mdmp::core::ReadContainer(w.db, without, "older", &c).ok && c.weight == 0);
    CHECK(mdmp::core::Transact(w.db, without, {Add("old", "bread", 1)}).error == "unknown-item");
    CHECK(mdmp::core::ReadContainer(w.db, without, "nowhere", &c).error == "no-container");
}

// The script's own statements are part of the transaction, in the sandbox.
void TestStatements() {
    Items w("statements.db");
    CHECK(w.Make("shop") && w.Make("anna"));
    CHECK(w.db.Run({"CREATE TABLE bank(owner VARCHAR(40) PRIMARY KEY, money INTEGER NOT NULL CHECK(money >= 0))", {}}).ok);
    CHECK(w.db.Run({"INSERT INTO bank VALUES('anna', 100)", {}}).ok);
    CHECK(w.Try({Add("shop", "bread", 30)}) == "ok");
    const auto money = [&] { return w.db.Run({"SELECT money FROM bank WHERE owner = 'anna'", {}}).rows[0][0].integer; };
    const auto pay = [](int64_t price) {
        return mdmp::db::Statement{"UPDATE bank SET money = money - ? WHERE owner = 'anna'", {Value::Of(price)}};
    };
    CHECK(w.Try({Move("shop", w.Id("shop"), "anna")}, {pay(60)}) == "ok" && money() == 40 && w.Stacks("anna") == "bread:10");
    // not enough money: the bread stays in the shop
    const std::string broke = w.Try({Move("shop", w.Id("shop"), "anna")}, {pay(60)});
    CHECK(broke.rfind("statement: ", 0) == 0 && broke.find("CHECK") != std::string::npos);
    CHECK(money() == 40 && w.Stacks("anna") == "bread:10" && w.In("shop").items.size() == 2);
    // not enough bread: no money is taken
    CHECK(w.Try({Remove("shop", "bread", 21)}, {pay(1)}) == "not-enough" && money() == 40);

    // the statements cannot touch the platform's tables, nor open or end transactions
    for (const char* sql : {"UPDATE mdmp_items SET amount = 1000", "DELETE FROM mdmp_items", "SELECT * FROM mdmp_items",
                            "INSERT INTO mdmp_containers(key, slots, capacity) VALUES('x', 1, 0)", "COMMIT", "ROLLBACK",
                            "UPDATE mdmp_last_item SET id = 0", "DELETE FROM mdmp_last_item",
                            "DROP TABLE mdmp_items", "ALTER TABLE bank RENAME TO mdmp_items",
                            "ALTER TABLE mdmp_items RENAME TO mine", "ALTER TABLE mdmp_items ADD COLUMN x",
                            "CREATE TRIGGER t AFTER INSERT ON mdmp_items BEGIN DELETE FROM bank; END"}) {
        const std::string why = w.Try({Add("anna", "coin", 1)}, {{sql, {}}});
        CHECK(why.rfind("statement: ", 0) == 0);
        if (why.rfind("statement: ", 0) != 0) std::printf("  allowed: %s -> %s\n", sql, why.c_str());
        CHECK(w.Stacks("anna") == "bread:10" && money() == 40);
    }
    // a script's trigger cannot reach them either (on a server scripts make no triggers at all: test_database)
    if (!w.db.OnServer()) {
        CHECK(w.db.Run({"CREATE TABLE note(a)", {}}).ok);
        CHECK(w.db.Run({"CREATE TRIGGER sneaky AFTER INSERT ON note BEGIN DELETE FROM mdmp_items; END", {}}).ok ==
              false ||
              !w.db.Run({"INSERT INTO note VALUES(1)", {}}).ok);
    }
    CHECK(w.Stacks("anna") == "bread:10");

    // a statement that ends the whole transaction by itself: nothing stays, and nothing after it runs
    CHECK(w.db.Run({"CREATE TABLE once(who VARCHAR(40) PRIMARY KEY)", {}}).ok);
    CHECK(w.db.Run({"INSERT INTO once VALUES('anna')", {}}).ok);
    CHECK(w.Try({Add("anna", "coin", 1)}, {{"INSERT INTO once VALUES('bob')", {}},
                                           {"INSERT OR ROLLBACK INTO once VALUES('anna')", {}},
                                           {"INSERT INTO once VALUES('eve')", {}}})
              .rfind("statement: ", 0) == 0);
    CHECK(w.db.Run({"SELECT who FROM once", {}}).rows.size() == 1 && w.Stacks("anna") == "bread:10");
    // the database goes on working after all of that
    CHECK(w.Try({Add("anna", "coin", 1)}, {{"INSERT INTO once VALUES('bob')", {}}}) == "ok");
    if (w.db.OnServer()) return;  // the rest is about SQLite's own counting
    // scripts' own tables that count by themselves still do
    CHECK(w.db.Run({"CREATE TABLE counted(id INTEGER PRIMARY KEY AUTOINCREMENT, a)", {}}).ok);
    CHECK(w.db.Run({"INSERT INTO counted(a) VALUES(1)", {}}).ok && w.db.Run({"INSERT INTO counted(a) VALUES(2)", {}}).lastId == 2);
    CHECK(!w.db.Run({"SELECT * FROM mdmp_items", {}}).ok);
    // ... and can still be renamed and dropped, which is when SQLite itself writes there
    CHECK(w.db.Run({"ALTER TABLE counted RENAME TO counted2", {}}).ok);
    CHECK(w.db.Run({"INSERT INTO counted2(a) VALUES(3)", {}}).lastId == 3);
    CHECK(w.db.Run({"DROP TABLE counted2", {}}).ok);
    CHECK(w.db.Migrate("script", {"CREATE TABLE m(id INTEGER PRIMARY KEY AUTOINCREMENT); INSERT INTO m DEFAULT VALUES; "
                                  "DROP TABLE m"}).ok);
    // whatever a script does to SQLite's own count, an id of a stack is never given out again
    CHECK(w.Try({Add("anna", "ring", 1)}) == "ok");
    const int64_t last = w.Id("anna", w.In("anna").items.size() - 1);
    CHECK(w.Try({Take("anna", last, 1)}) == "ok");
    CHECK(w.db.Run({"DELETE FROM sqlite_sequence", {}}).ok);
    CHECK(w.Try({Add("anna", "ring", 1)}) == "ok" && w.Id("anna", w.In("anna").items.size() - 1) == last + 1);
}

// Thousands of random requests, many of them wrong: what is there always adds up to what was made and used.
void TestRandom() {
    Items w("random.db");
    const std::vector<std::string> keys = {"a", "b", "c"};
    CHECK(w.Make("a", 8, 20000) && w.Make("b", 5, 0) && w.Make("c", 30, 60000));
    const std::vector<std::string> names = {"bread", "coin", "ring", "log"};
    std::map<std::string, std::map<std::string, int64_t>> model;
    std::mt19937 random(12345);
    const auto pick = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
    // every stack of every container: id, item, amount
    const auto everything = [&] {
        std::vector<std::tuple<std::string, int64_t, std::string, int64_t>> all;
        for (const auto& key : keys)
            for (const auto& s : w.In(key).items) all.emplace_back(key, s.id, s.item, s.amount);
        return all;
    };
    int worked = 0, refused = 0, wrong = 0;
    std::map<std::string, int> reasons;
    for (int round = 0; round < 3000; round++) {
        const auto before = everything();
        const auto someStack = [&](const std::string& key) -> int64_t {
            std::vector<int64_t> ids;
            for (const auto& [k, id, item, amount] : before)
                if (k == key) ids.push_back(id);
            // now and then a stack of another container, or one that is not there
            if (ids.empty() || pick(8) == 0) return before.empty() ? 1 : std::get<1>(before[static_cast<size_t>(pick(static_cast<int>(before.size())))]);
            return ids[static_cast<size_t>(pick(static_cast<int>(ids.size())))];
        };
        std::vector<ItemOp> ops;
        const int count = 1 + pick(3);
        for (int i = 0; i < count; i++) {
            const std::string from = keys[static_cast<size_t>(pick(3))], to = keys[static_cast<size_t>(pick(3))];
            const std::string item = names[static_cast<size_t>(pick(4))];
            const int64_t amount = 1 + pick(item == "coin" ? 5000 : 7);
            const int kind = pick(8);
            if (kind < 2) ops.push_back(Add(from, item, amount));
            else if (kind == 2) ops.push_back(Remove(from, item, amount));
            else if (kind == 3) ops.push_back(Take(from, someStack(from), amount));
            else ops.push_back(Move(from, someStack(from), to, pick(2) ? 0 : amount));
        }
        const ItemResult r = w.Do(ops);
        if (!r.ok) {
            refused++;
            reasons[r.error]++;
            if (everything() != before) wrong++;  // a refused transaction leaves everything as it was, ids and all
            continue;
        }
        worked++;
        if (r.done.size() != ops.size()) wrong++;
        for (size_t i = 0; i < ops.size() && i < r.done.size(); i++) {
            const ItemOp& op = ops[i];
            const auto& done = r.done[i];
            if (op.kind == Kind::Add) model[op.container][done.item] += done.amount;
            else model[op.container][done.item] -= done.amount;
            if (op.kind == Kind::Move) model[op.to][done.item] += done.amount;
        }
        for (const auto& key : keys) {
            const Container c = w.In(key);
            std::map<std::string, int64_t> totals;
            for (const auto& s : c.items) {
                totals[s.item] += s.amount;
                if (s.amount < 1 || s.amount > kTypes.at(s.item).stack) wrong++;
            }
            for (const auto& name : names)
                if (totals[name] != model[key][name]) wrong++;
            if (static_cast<int>(c.items.size()) > c.slots || (c.capacity && c.weight > c.capacity)) wrong++;
        }
    }
    CHECK(wrong == 0);
    CHECK(worked > 500 && refused > 500);
    // the requests did reach every kind of refusal that has a place here
    for (const char* reason : {"no-item", "not-enough", "full", "too-heavy", "same-container"}) CHECK(reasons[reason] > 0);
    CHECK(w.db.Platform({"PRAGMA foreign_key_check", {}}).rows.empty());
}

// ---------------------------------------------------------------- in Lua

// Waits inside async() for the answer a function gives to its last argument.
const std::string kAsk = R"LUA(
local function ask(f, ...)
    local promise, resolve = createPromise()
    local arguments = table.pack(...)
    arguments[arguments.n + 1] = function(...) resolve(...) end
    f(table.unpack(arguments, 1, arguments.n + 1))
    return await(promise)
end
local function refused(part, f, ...)
    local ok, problem = pcall(f, ...)
    assert(not ok, "was allowed: " .. part)
    assert(tostring(problem):find(part, 1, true), "other error: " .. tostring(problem))
end
)LUA";

struct Platform {
    mdmp::Server server{[](const std::string& s) { g_log.push_back(s); }};
    std::unique_ptr<mdmp::LuaHost> lua;
    Platform() {
        mdmp::ServerConfig config;
        config.port = 0;
        config.identity = "";
        config.bind = "127.0.0.1";
        std::string error;
        CHECK(server.Start(config, &error));
        mdmp::LuaOptions options;
        options.dataDirectory = (g_root / "data").string();
        if (mdmp::testdb::TestServer().wanted) options.databaseServer = mdmp::testdb::TestServer().game;
        lua = std::make_unique<mdmp::LuaHost>(server, [](const std::string& s) { g_log.push_back(s); }, options);
        CHECK(lua->StartAll((g_root / "resources").string()) >= 0);
    }
    bool Until(const std::function<bool()>& done, uint32_t ms = 10000) {
        const uint32_t start = enet_time_get();
        while (enet_time_get() - start < ms) {
            server.Poll(1);
            lua->Tick(enet_time_get());
            if (done()) return true;
        }
        return false;
    }
};

void MakeResource(const std::string& name, const std::string& code) {
    WriteText(g_root / "resources" / name / "meta.xml", "<meta autostart=\"false\">\n<script src=\"main.lua\" />\n</meta>\n");
    WriteText(g_root / "resources" / name / "main.lua", code);
}

void TestLua() {
    if (mdmp::testdb::TestServer().wanted) {  // the other tests left their containers there; a file of its own with SQLite
        std::string why;
        CHECK(mdmp::testdb::Empty(mdmp::testdb::TestServer().game, &why));
    }
    MakeResource("goods", kAsk + R"LUA(
assert(defineItem("bread", { stack = 10, weight = 400 }))
assert(defineItem("ring", { weight = 20 }))
assert(defineItem("ring", { stack = 1, weight = 25 }))   -- its own, said anew
assert(defineItem("coin", { stack = 1000000, weight = 5 }))
refused("an item's name", defineItem, "Bread")
refused("stack from 1", defineItem, "x", { stack = 0 })
refused("weight from 0", defineItem, "x", { weight = -1 })
refused("there is no setting 'wieght'", defineItem, "x", { wieght = 1 })
refused("'stack' is a whole number", defineItem, "x", { stack = 1.5 })
refused("'stack' is a whole number", defineItem, "x", { stack = "5" })
refused("a container's key", createContainer, "two words", { slots = 1 })
refused("slots from 1", createContainer, "a", {})
refused("slots from 1", createContainer, "a", { slots = 5000 })
refused("there is no setting 'weight'", createContainer, "a", { slots = 5, weight = 10 })
refused("1 to 64 operations", inventoryTransaction, {})
refused("add, remove, take, move, spend or destroy", inventoryTransaction, { { "make", "a", "bread", 1 } })
refused("uses from 0", defineItem, "x", { uses = -1 })
refused("'stamped' is true or false", defineItem, "x", { stamped = 1 })
refused("'uses' is a whole number", inventoryTransaction, { { "add", "a", "bread", 1, { uses = 1.5 } } })
refused("uses and stamp are whole numbers from 0", inventoryTransaction, { { "add", "a", "bread", 1, { stamp = -1 } } })
refused("there is no setting 'wear'", inventoryTransaction, { { "add", "a", "bread", 1, { wear = 1 } } })
refused("what it turns into is a list", inventoryTransaction, { { "spend", "a", 1, 1, "bread" } })
refused("{ item, amount }", inventoryTransaction, { { "spend", "a", 1, 1, { "bread" } } })
refused("{ item, amount }", inventoryTransaction, { { "spend", "a", 1, 1, { { "bread", 0 } } } })
refused("{ item, amount }", inventoryTransaction, { { "spend", "a", 1, 1, { { "bread", 1, 2 } } } })
refused("at most 4 things", inventoryTransaction, { { "spend", "a", 1, 1,
    { { "bread", 1 }, { "bread", 1 }, { "bread", 1 }, { "bread", 1 }, { "bread", 1 } } } })
refused("more than it takes", inventoryTransaction, { { "spend", "a", 1, 1, nil, 1 } })
refused("a whole number from 0", setItemStamp, -1)
refused("more than it takes", inventoryTransaction, { { "destroy", "a", 1 } })
refused("an amount is 1 or more", inventoryTransaction, { { "add", "a", "bread", 0 } })
refused("part 4 is a whole number", inventoryTransaction, { { "add", "a", "bread", 1.5 } })
refused("part 4 is a whole number", inventoryTransaction, { { "add", "a", "bread", "1" } })
refused("not a stack's id", inventoryTransaction, { { "take", "a", -1, 1 } })
refused("part 3 is a whole number", inventoryTransaction, { { "take", "a", "17", 1 } })
refused("more than it takes", inventoryTransaction, { { "add", "a", "bread", 1, 2 } })
refused("more than it takes", inventoryTransaction, { { "move", "a", 1, "b", 1, 5 } })
refused("an amount is 1 or more", inventoryTransaction, { { "move", "a", 1, "b", -2 } })
refused("not a container's key", inventoryTransaction, { { "move", "a", 1, "" } })
refused("is not a table", inventoryTransaction, { "add" })
refused("inventoryTransaction: statement 1", inventoryTransaction, { { "add", "a", "bread", 1 } }, { "DELETE FROM x" })
refused("an item's name", countItems, "Bread", function() end)
refused("function expected", countItems, "bread")

async(function()
    assert(ask(createContainer, "a", { slots = 3, capacity = 10000 }))
    assert(ask(createContainer, "b", { slots = 50 }))
    local ok, why = ask(getContainerItems, "nowhere")
    assert(ok == false and why == "no-container", tostring(why))
    local ok, done = ask(inventoryTransaction, { { "add", "a", "bread", 12 }, { "add", "a", "ring", 1 } })
    assert(ok and #done == 2 and done[1].item == "bread" and done[1].amount == 12 and done[2].item == "ring")
    local ok, items, info = ask(getContainerItems, "a")
    assert(ok and #items == 3 and info.slots == 3 and info.capacity == 10000 and info.weight == 12 * 400 + 25, info.weight)
    assert(items[1].item == "bread" and items[1].amount == 10 and math.type(items[1].id) == "integer")
    assert(items[3].item == "ring" and items[3].id > items[2].id)
    local ok, done = ask(inventoryTransaction, { { "move", "a", items[3].id, "b" }, { "take", "a", items[1].id, 4 },
        { "remove", "a", "bread", 1 } })
    assert(ok and done[1].item == "ring" and done[2].item == "bread" and done[2].amount == 4, tostring(done))
    local ok, why = ask(inventoryTransaction, { { "add", "a", "bread", 100 } })
    assert(ok == false and why == "full", tostring(why))
    local ok, why = ask(inventoryTransaction, { { "add", "a", "coin", 2000 } })   -- a stack there is room for
    assert(ok == false and why == "too-heavy", tostring(why))
    -- the script's own statements go with the operations
    dbAwait("CREATE TABLE once(who VARCHAR(40) PRIMARY KEY)")
    local give = function() return ask(inventoryTransaction, { { "add", "b", "coin", 10 } },
        { { "INSERT INTO once VALUES(?)", { "anna" } } }) end
    assert(give())
    local ok, why = give()
    assert(ok == false and why:find("statement: ", 1, true) == 1 and why:find("UNIQUE", 1, true), tostring(why))
    local ok, why = ask(inventoryTransaction, { { "add", "b", "coin", 10 } }, { { "DELETE FROM mdmp_items" } })
    assert(ok == false and why:find("statement: ", 1, true) == 1, tostring(why))
    local ok = pcall(dbAwait, "SELECT * FROM mdmp_items")
    assert(not ok)

    -- ---- many requests for the same things at once: each thing is had once ----
    for i = 1, 40 do assert(ask(createContainer, "hand:" .. i, { slots = 5 })) end
    local ok, items = ask(getContainerItems, "b")
    local ring
    for _, stack in ipairs(items) do if stack.item == "ring" then ring = stack.id end end
    local answers, succeeded, problems = 0, 0, {}
    local promise, resolve = createPromise()
    local function count(ok, why)
        answers = answers + 1
        if ok then succeeded = succeeded + 1 else problems[why] = (problems[why] or 0) + 1 end
        if answers == 40 then resolve() end
    end
    for i = 1, 40 do inventoryTransaction({ { "move", "b", ring, "hand:" .. i } }, count) end
    await(promise)
    assert(succeeded == 1 and problems["no-item"] == 39, succeeded)
    local holders = 0
    for i = 1, 40 do
        local _, held = ask(getContainerItems, "hand:" .. i)
        holders = holders + #held
    end
    assert(holders == 1, holders)
    -- five loaves, forty hungry
    assert(ask(createContainer, "loaves", { slots = 5 }))
    assert(ask(inventoryTransaction, { { "add", "loaves", "bread", 5 } }))
    local _, loaves = ask(getContainerItems, "loaves")
    answers, succeeded, problems = 0, 0, {}
    promise, resolve = createPromise()
    for i = 1, 40 do inventoryTransaction({ { "take", "loaves", loaves[1].id, 1 }, { "add", "hand:" .. i, "bread", 1 } }, count) end
    await(promise)
    assert(succeeded == 5 and problems["no-item"] == 35, succeeded)
    -- a gift once: ten askers, one gets it
    answers, succeeded, problems = 30, 0, {}
    promise, resolve = createPromise()
    for i = 1, 10 do
        inventoryTransaction({ { "add", "b", "coin", 500 } }, { { "INSERT INTO once VALUES(?)", { "gift" } } }, count)
    end
    await(promise)
    assert(succeeded == 1, succeeded)
    local _, items = ask(getContainerItems, "b")
    local coins = 0
    for _, stack in ipairs(items) do if stack.item == "coin" then coins = coins + stack.amount end end
    assert(coins == 510, coins)
    -- all containers together: what went from hand to hand is counted once
    local ok, all = ask(countItems, "coin")
    assert(ok and all == 510 and math.type(all) == "integer", tostring(all))
    local _, loaves_left = ask(countItems, "bread")
    local _, a_bread = ask(getContainerItems, "a")
    local in_a = 0
    for _, stack in ipairs(a_bread) do if stack.item == "bread" then in_a = in_a + stack.amount end end
    local _, b_bread = ask(getContainerItems, "b")
    for _, stack in ipairs(b_bread) do if stack.item == "bread" then in_a = in_a + stack.amount end end
    assert(loaves_left == in_a + 5, loaves_left .. " " .. in_a)   -- the five loaves are in the hands
    local ok, none = ask(countItems, "nothing_like_it")
    assert(ok and none == 0)
    -- uses and stamps, as Lua sees them
    assert(defineItem("axe", { weight = 2000, uses = 3 }))
    assert(defineItem("pear", { stack = 10, weight = 100, stamped = true }))
    assert(setItemStamp(12) and getItemStamp() == 12)
    assert(ask(createContainer, "tools", { slots = 10 }))
    assert(ask(inventoryTransaction, { { "add", "tools", "axe", 1 }, { "add", "tools", "pear", 2 },
        { "add", "tools", "pear", 1, { stamp = 4 } } }))
    local _, held = ask(getContainerItems, "tools")
    assert(held[1].uses == 3 and held[1].stamp == nil and held[2].stamp == 12 and held[2].uses == nil and
        held[3].stamp == 4)
    local ok, done = ask(inventoryTransaction, { { "spend", "tools", held[1].id, 1 } })
    assert(ok and done[1].item == "axe" and done[1].uses == 2, tostring(done))
    local ok, done = ask(inventoryTransaction, { { "spend", "tools", held[1].id, 2, { { "pear", 1 } } } })
    assert(ok and done[1].uses == 0, tostring(done))
    local ok, why = ask(inventoryTransaction, { { "spend", "tools", held[2].id, 1 } })
    assert(ok == false and why == "no-uses", tostring(why))
    local _, held = ask(getContainerItems, "tools")
    assert(#held == 2 and held[1].item == "pear" and held[1].amount == 3, #held)
    -- nobody waits for this one: its failure is written down
    inventoryTransaction({ { "remove", "b", "bread", 1000 } })
    dbQuery("SELECT 1", function() outputServerLog("goods: all through") end)
end)
)LUA");
    // another resource: it cannot take over a type, but may once the first is gone
    MakeResource("other", kAsk + R"LUA(
refused("is defined by the resource 'goods'", defineItem, "bread", { stack = 99 })
)LUA");
    MakeResource("later", kAsk + R"LUA(
assert(defineItem("bread", { stack = 99 }))
async(function()
    assert(ask(createContainer, "later", { slots = 1 }))
    assert(ask(inventoryTransaction, { { "add", "later", "bread", 99 } }))
    local ok, why = ask(inventoryTransaction, { { "add", "later", "ring", 1 } })
    assert(ok == false and why == "unknown-item", tostring(why))   -- its resource has stopped
    local _, items, info = ask(getContainerItems, "b")
    assert(info.weight == 0, info.weight)   -- only bread has a weight said now, and there is none in "b"
    outputServerLog("later: all through")
end)
)LUA");
    Platform p;
    CHECK(p.lua->StartResource("goods"));
    CHECK(p.Until([] { return Count("goods: all through") == 1; }));
    if (!Count("goods: all through"))
        for (size_t i = g_log.size() > 12 ? g_log.size() - 12 : 0; i < g_log.size(); i++) std::printf("  log: %s\n", g_log[i].c_str());
    CHECK(p.lua->Errors() == 1 && Count("not-enough") == 1);  // the one nobody waited for
    CHECK(p.lua->StartResource("other"));
    CHECK(p.lua->Errors() == 1);
    CHECK(p.lua->StopResource("goods"));
    CHECK(p.lua->StartResource("later"));
    CHECK(p.Until([] { return Count("later: all through") == 1; }));
    CHECK(p.lua->Errors() == 1);
    if (p.lua->Errors() != 1 || !Count("later: all through"))
        for (size_t i = g_log.size() > 20 ? g_log.size() - 20 : 0; i < g_log.size(); i++) std::printf("  log: %s\n", g_log[i].c_str());
}

// ---------------------------------------------------------------- a killed server

// What the child's resource does without end: moves, uses and makes things, many requests at a time, often about stacks
// that are gone by the time they are asked about. Every use and every new thing is written into its own book in the same
// transaction (a use as a negative amount made).
const std::string kChurn = kAsk + R"LUA(
local BOXES = 4
local made = 0
defineItem("coin", { stack = 100, weight = 1 })
defineItem("bread", { stack = 10, weight = 5 })
dbMigrate({ "CREATE TABLE book(id INTEGER PRIMARY KEY, item TEXT NOT NULL, made INTEGER NOT NULL)",
            "CREATE TABLE started(a INTEGER PRIMARY KEY)" })
for i = 1, BOXES do createContainer("box:" .. i, { slots = 200 }) end

local function box() return "box:" .. math.random(BOXES) end

local function work()
    local from = box()
    getContainerItems(from, function(ok, items)
        if not ok then return print("failed " .. items) end
        local stack = items[math.random(math.max(1, #items))]
        local kind = math.random(10)
        local function finished(ok, why)
            if ok and kind <= 3 then
                made = made + 1
                print("confirmed " .. made)
            end
            work()
        end
        if not stack or kind == 1 then
            local item, n = math.random(2) == 1 and "coin" or "bread", math.random(20)
            inventoryTransaction({ { "add", from, item, n } },
                { { "INSERT INTO book(item, made) VALUES(?, ?)", { item, n } } }, finished)
            kind = 1
        elseif kind <= 3 then
            local n = math.random(stack.amount)
            inventoryTransaction({ { "take", from, stack.id, n } },
                { { "INSERT INTO book(item, made) VALUES(?, ?)", { stack.item, -n } } }, finished)
        else
            -- two things at once: part of a stack there, and something back
            local to = box()
            if to == from then to = "box:" .. (tonumber(from:sub(5)) % BOXES + 1) end
            local ops = { { "move", from, stack.id, to, math.random(stack.amount) } }
            local other = items[math.random(#items)]
            if kind > 8 and other.id ~= stack.id then ops[2] = { "move", from, other.id, to } end
            inventoryTransaction(ops, finished)
        end
    end)
end

inventoryTransaction({ { "add", "box:1", "coin", 5000 }, { "add", "box:2", "bread", 300 } },
    { { "INSERT INTO started VALUES(1)" } }, function(ok)
        for i = 1, 8 do work() end
    end)
)LUA";

int Child(const fs::path& folder) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const auto say = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
    mdmp::Server server{say};
    mdmp::ServerConfig config;
    config.port = 0;
    config.identity = "";
    config.bind = "127.0.0.1";
    std::string error;
    enet_initialize();
    if (!server.Start(config, &error)) return 2;
    mdmp::LuaOptions options;
    options.dataDirectory = (folder / "data").string();
    if (mdmp::testdb::TestServer().wanted) options.databaseServer = mdmp::testdb::TestServer().game;
    mdmp::LuaHost lua(server, say, options);
    lua.StartAll((folder / "resources").string());
    if (!lua.StartResource("churn")) return 3;
    const uint64_t start = GetTickCount64();
    while (GetTickCount64() - start < 120000) {
        server.Poll(0);
        lua.Tick(enet_time_get());
        if (lua.Errors()) return 4;
    }
    return 0;
}

void TestKilledServer() {
    const fs::path folder = g_root / "killed";
    WriteText(folder / "resources" / "churn" / "meta.xml", "<meta autostart=\"false\">\n<script src=\"main.lua\" />\n</meta>\n");
    WriteText(folder / "resources" / "churn" / "main.lua", kChurn);
    int confirmedSoFar = 0;
    const bool onServer = mdmp::testdb::TestServer().wanted;
    if (onServer) {
        std::string why;
        CHECK(mdmp::testdb::Empty(mdmp::testdb::TestServer().game, &why));
    }
    // the same database again and again: killed at another moment, then started on what is left
    for (int round = 0; round < 6; round++) {
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        HANDLE read = nullptr, write = nullptr;
        CHECK(CreatePipe(&read, &write, &inherit, 0));
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
        wchar_t self[32768];
        GetModuleFileNameW(nullptr, self, 32768);
        std::wstring command = L"\"" + std::wstring(self) + L"\" --child \"" + folder.wstring() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = write;
        startup.hStdError = write;
        PROCESS_INFORMATION process{};
        CHECK(CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process));
        CloseHandle(write);
        const int wanted = 30 + round * 53;
        std::string text, said;
        char buffer[1024];
        DWORD got = 0;
        int confirmed = 0;
        while (confirmed < wanted && ReadFile(read, buffer, sizeof(buffer), &got, nullptr) && got) {
            text.append(buffer, got);
            for (size_t end; (end = text.find('\n')) != std::string::npos; text.erase(0, end + 1)) {
                const std::string line = text.substr(0, end);
                said = line;
                const size_t at = line.find("confirmed ");
                if (at != std::string::npos) confirmed = std::stoi(line.substr(at + 10));
            }
        }
        TerminateProcess(process.hProcess, 9);
        WaitForSingleObject(process.hProcess, 10000);
        DWORD code = 0;
        GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hProcess);
        CloseHandle(process.hThread);
        CloseHandle(read);
        CHECK(code == 9 && confirmed >= wanted);
        if (code != 9 || confirmed < wanted) std::printf("  the child said last: %s\n", said.c_str());
        confirmedSoFar += confirmed;

        Database db;  // not sandboxed: it looks at everything
        std::string error;
        CHECK(mdmp::testdb::OpenGame(db, (folder / "data" / "game.db").string(), &error));
        if (!onServer) {
            const auto integrity = db.Run({"PRAGMA integrity_check", {}});
            CHECK(integrity.ok && !integrity.rows.empty() && integrity.rows[0][0].text == "ok");
            CHECK(db.Run({"PRAGMA foreign_key_check", {}}).rows.empty());
        }
        // what is there is what there was at the start, and what the book says was made and used since
        const auto sums = db.Run(
            {"SELECT item, (SELECT COALESCE(SUM(amount), 0) FROM mdmp_items i WHERE i.item = t.item), "
             "t.start + (SELECT COALESCE(SUM(made), 0) FROM book b WHERE b.item = t.item) "
             "FROM (SELECT 'coin' AS item, 5000 AS start UNION ALL SELECT 'bread', 300) t", {}});
        CHECK(sums.ok && sums.rows.size() == 2);
        for (const auto& row : sums.rows) {
            CHECK(row[1].integer == row[2].integer);  // never half a transaction, nothing twice, nothing gone
            if (row[1].integer != row[2].integer)
                std::printf("  %s: %lld in the boxes, %lld by the book\n", row[0].text.c_str(),
                            static_cast<long long>(row[1].integer), static_cast<long long>(row[2].integer));
        }
        const auto bad = db.Run({"SELECT COUNT(*) FROM mdmp_items WHERE amount < 1 OR (item = 'coin' AND amount > 100) "
                                 "OR (item = 'bread' AND amount > 10)", {}});
        CHECK(bad.ok && bad.rows[0][0].integer == 0);
        const auto book = db.Run({"SELECT COUNT(*) FROM book", {}});
        CHECK(book.ok && book.rows[0][0].integer >= confirmedSoFar);  // nothing that was confirmed is lost
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--child") return Child(argv[2]);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_items_" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(g_root);
    fs::create_directories(g_root);
    enet_initialize();
    if (mdmp::testdb::TestServer().wanted) std::printf("on the test database server\n");
    const std::pair<const char*, void (*)()> tests[] = {
        {"operations", TestOperations}, {"limits", TestLimits},   {"the script's statements", TestStatements},
        {"random requests", TestRandom}, {"in Lua", TestLua},     {"a killed server", TestKilledServer},
        {"uses and stamps", TestUsesAndStamps}};
    for (const auto& [name, test] : tests) {
        const uint64_t start = GetTickCount64();
        std::printf("== %s\n", name);
        test();
        std::printf("   %llu ms\n", GetTickCount64() - start);
    }
    enet_deinitialize();
    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
