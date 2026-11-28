// The database and its sandbox, password hashes, accounts, bans and permissions through a real server with Lua, and
// what survives a killed process.
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../client/core/client.h"
#include "../server/core/accounts.h"
#include "../server/core/passwords.h"
#include "../server/db/database.h"
#include "../server/scripting/lua_host.h"
#include "../server/server.h"
#include "server_db.h"

namespace fs = std::filesystem;
using Fields = std::vector<std::pair<std::string, std::string>>;
using mdmp::db::Database;
using mdmp::db::Value;
using Type = mdmp::ClientEvent::Type;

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
bool Logged(const std::string& part) {
    for (const auto& line : g_log)
        if (line.find(part) != std::string::npos) return true;
    return false;
}
fs::path g_root;

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}
std::string ReadBytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
}

// ---------------------------------------------------------------- the database

void TestDatabase() {
    std::string error;
    Database db;
    CHECK(db.Open((g_root / "db" / "plain.db").string(), {}, &error));
    CHECK(db.Run({"CREATE TABLE t(i INTEGER, r REAL, s TEXT, n TEXT)", {}}).ok);
    const std::string bytes("a\0b\xC4\x85", 5);
    CHECK(db.Run({"INSERT INTO t VALUES(?, ?, ?, ?)", {Value::Of(int64_t{9223372036854775807}), Value::Of(2.5), Value::Of(bytes), {}}}).ok);
    const auto row = db.Run({"SELECT * FROM t WHERE s = ?", {Value::Of(bytes)}});
    CHECK(row.ok && row.rows.size() == 1 && row.columns.size() == 4);
    if (row.rows.size() == 1) {
        CHECK(row.rows[0][0].integer == 9223372036854775807 && row.rows[0][1].real == 2.5);
        CHECK(row.rows[0][2].text == bytes && row.rows[0][3].type == Value::Type::Null);
    }
    // what a parameter holds is never read as SQL
    const auto nothing = db.Run({"SELECT * FROM t WHERE s = ?", {Value::Of(std::string("x' OR '1'='1"))}});
    CHECK(nothing.ok && nothing.rows.empty());
    CHECK(!db.Run({"SELECT ?", {}}).ok);
    CHECK(!db.Run({"SELECT 1", {Value::Of(int64_t{1})}}).ok);
    CHECK(db.Run({"SELECT 1; SELECT 2", {}}).error.find("one statement") != std::string::npos);
    CHECK(db.Run({"SELECT 1;  -- and a comment\n /* another */ ", {}}).ok);
    CHECK(!db.Run({"SELECT \"not a column\"", {}}).ok);  // a string in double quotes is an error

    // ---- all or nothing ----
    CHECK(db.Run({"CREATE TABLE u(name TEXT UNIQUE)", {}}).ok);
    CHECK(db.Run({"INSERT INTO u VALUES('a')", {}}).ok);
    const auto batch = db.Batch({{"INSERT INTO u VALUES('b')", {}}, {"INSERT INTO u VALUES('a')", {}}});
    CHECK(!batch.ok && batch.constraint && batch.error.find("statement 2") != std::string::npos);
    CHECK(db.Run({"SELECT * FROM u", {}}).rows.size() == 1);
    const auto good = db.Batch({{"INSERT INTO u VALUES('b')", {}}, {"INSERT INTO u VALUES('c')", {}}, {"SELECT COUNT(*) FROM u", {}}});
    CHECK(good.ok && good.changes == 2 && good.rows.size() == 1 && good.rows[0][0].integer == 3);

    // ---- migrations ----
    std::vector<std::string> steps = {"CREATE TABLE m(a); CREATE TABLE m2(b)"};
    CHECK(db.Migrate("res", steps).ok && db.Migrate("res", steps).changes == 0);
    steps.push_back("INSERT INTO m VALUES(1)");
    CHECK(db.Migrate("res", steps).changes == 1 && db.Migrate("res", steps).changes == 0);
    CHECK(db.Run({"SELECT * FROM m", {}}).rows.size() == 1);
    steps.push_back("CREATE TABLE half(a); INSERT INTO missing VALUES(1)");
    const auto broken = db.Migrate("res", steps);
    CHECK(!broken.ok && broken.error.find("step 3") != std::string::npos);
    CHECK(!db.Run({"SELECT * FROM half", {}}).ok);  // nothing of the failed step stays
    steps.resize(1);
    CHECK(!db.Migrate("res", steps).ok);            // the database is newer than what is offered
    CHECK(db.Migrate("other", steps).ok == false);  // the same table again: another resource's step fails cleanly

    // ---- what a script's SQL cannot do ----
    mdmp::db::Options options;
    options.sandbox = true;
    options.timeoutMs = 300;
    options.maxRows = 50;
    Database box;
    const fs::path stolen = g_root / "db" / "stolen.db";
    CHECK(box.Open((g_root / "db" / "box.db").string(), options, &error));
    const std::string target = stolen.generic_string();
    const std::vector<std::string> forbidden = {
        "ATTACH DATABASE '" + target + "' AS other",
        "ATTACH DATABASE '" + (g_root / "db" / "plain.db").generic_string() + "' AS other",
        "VACUUM INTO '" + target + "'",
        "DETACH DATABASE other",
        "PRAGMA writable_schema = 1",
        "PRAGMA journal_mode = DELETE",
        "PRAGMA synchronous = OFF",
        "BEGIN",
        "COMMIT",
        "SAVEPOINT s",
        "SELECT load_extension('x.dll')",
        "SELECT * FROM mdmp_migrations",
        "INSERT INTO mdmp_migrations VALUES('x', 99)",
        "UPDATE MDMP_Migrations SET version = 0",
        "DELETE FROM mdmp_migrations",
        "DROP TABLE mdmp_migrations",
        "ALTER TABLE mdmp_migrations RENAME TO taken",
        "CREATE TABLE mdmp_mine(a)",
        "CREATE INDEX i ON mdmp_migrations(owner)",
        "CREATE VIRTUAL TABLE v USING fts5(a)",
        "UPDATE sqlite_schema SET sql = ''",
    };
    for (const auto& sql : forbidden) {
        const bool refused = !box.Run({sql, {}}).ok;
        CHECK(refused);
        if (!refused) std::printf("  allowed: %s\n", sql.c_str());
    }
    CHECK(!fs::exists(stolen));
    CHECK(box.Run({"CREATE TABLE mine(a INTEGER)", {}}).ok && box.Run({"CREATE INDEX mine_a ON mine(a)", {}}).ok);
    // not through a trigger either
    const bool made = box.Run({"CREATE TRIGGER sly AFTER INSERT ON mine BEGIN DELETE FROM mdmp_migrations; END", {}}).ok;
    CHECK(!made || !box.Run({"INSERT INTO mine VALUES(1)", {}}).ok);
    box.Run({"DROP TRIGGER sly", {}});
    // a migration runs in the sandbox too, and a rolled back one leaves no trace
    CHECK(!box.Migrate("evil", {"CREATE TABLE e(a); PRAGMA writable_schema = 1"}).ok);
    CHECK(box.Migrate("fine", {"CREATE TABLE f(a)"}).ok);
    const uint64_t before = GetTickCount64();
    const auto endless = box.Run({"WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM c) SELECT COUNT(*) FROM c", {}});
    CHECK(!endless.ok && endless.error.find("too long") != std::string::npos && GetTickCount64() - before < 3000);
    CHECK(!box.Run({"WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM c LIMIT 100) SELECT x FROM c", {}}).ok);  // 50 rows at most
    CHECK(box.Run({"INSERT INTO mine VALUES(2)", {}}).ok);  // still in working order
}

void TestPasswords() {
    std::string one, two;
    CHECK(mdmp::core::HashPassword("zaq12wsx-haslo", &one) && mdmp::core::HashPassword("zaq12wsx-haslo", &two));
    CHECK(one.rfind("$argon2id$v=19$m=19456,t=2,p=1$", 0) == 0);
    CHECK(one != two);  // a salt of its own every time
    CHECK(one.find("zaq12wsx") == std::string::npos);
    CHECK(mdmp::core::VerifyPassword(one, "zaq12wsx-haslo") && mdmp::core::VerifyPassword(two, "zaq12wsx-haslo"));
    CHECK(!mdmp::core::VerifyPassword(one, "zaq12wsx-haslO") && !mdmp::core::VerifyPassword(one, ""));
    CHECK(!mdmp::core::VerifyPassword("", "x") && !mdmp::core::VerifyPassword("$argon2id$garbage", "x"));
    CHECK(!mdmp::core::NeedsRehash(one) && mdmp::core::NeedsRehash("$argon2id$v=19$m=1024,t=1,p=1$abc$def"));
    std::string secret = "abcdef";
    mdmp::core::Wipe(secret);
    CHECK(secret.empty());
    CHECK(mdmp::core::IsAccountName("Anna_1-x") && !mdmp::core::IsAccountName("ab") && !mdmp::core::IsAccountName("a b c"));
    CHECK(!mdmp::core::IsAccountName(std::string(25, 'a')) && !mdmp::core::IsAccountName("an'na"));
    CHECK(mdmp::core::IsPermission("admin.kick") && mdmp::core::IsPermission("admin.*") && mdmp::core::IsPermission("*"));
    CHECK(!mdmp::core::IsPermission("admin*") && !mdmp::core::IsPermission(".*") && !mdmp::core::IsPermission("Admin"));
}

// ---------------------------------------------------------------- through the server

const char* const kAuthScript = R"LUA(
local function say(player, text) showUI(player, "ui/say.rml", { modal = false, data = { say = text } }) end
addEventHandler("onPlayerReady", function()
    showUI(source, "ui/login.rml", { auth = true })
    showUI(source, "ui/other.rml", { modal = false })
end)
addEventHandler("onPlayerAuthRequest", function(action, account)
    if account == "zakazany" then cancelEvent("tej nazwy nie wolno") end
end)
addEventHandler("onPlayerRegister", function(account) say(source, "registered " .. account) end)
addEventHandler("onPlayerLogin", function(account)
    say(source, "login " .. account .. " is " .. tostring(getPlayerAccount(source)) .. " kick=" ..
        tostring(hasPermission(source, "admin.kick")) .. " take=" .. tostring(hasPermission(source, "bank.take")) ..
        " groups=" .. table.concat(getPlayerGroups(source), ","))
end)
addEventHandler("onPlayerAuthFailed", function(action, code, account, reason)
    say(source, "failed " .. action .. " " .. code .. " [" .. reason .. "]")
end)
addEventHandler("onPlayerLogout", function(account) say(source, "logout " .. account) end)
addEventHandler("onPlayerUIEvent", function(file, action, values)
    local list = {}
    for k, v in pairs(values) do list[#list + 1] = k .. "=" .. v end
    table.sort(list)
    print("ui " .. file .. " " .. action .. " {" .. table.concat(list, ";") .. "}")
    say(source, "ui " .. action)
    if action == "logout" then logoutPlayer(source)
    elseif action == "group" then
        local asked = source  -- a callback is not an event: it has no source
        addAccountGroup(values.who, "admin", function(ok, groups)
            say(asked, "grouped " .. tostring(ok))
        end)
        setGroupPermission("admin", "admin.*", true)
    elseif action == "ban" then banPlayer(source, 0, "bo tak")
    elseif action == "banaddress" then banPlayer(source, 60, "zly adres", { address = true })
    end
end)
)LUA";

struct TestClient {
    mdmp::Client client;
    std::vector<mdmp::ClientEvent> events;
    explicit TestClient(const std::string& name) : client(g_root / name / "cache", g_root / name / "known.txt") {}
    void Drain() {
        client.Poll(0);
        mdmp::ClientEvent e;
        while (client.NextEvent(&e)) events.push_back(std::move(e));
    }
    bool Got(Type type, const std::string& part) const {
        for (const auto& e : events)
            if (e.type == type && (e.text + "|" + e.doc + "|" + e.data).find(part) != std::string::npos) return true;
        return false;
    }
    void Send(const std::string& action, const Fields& values, const char* file = "login") {
        client.UiEvent(std::string("auth:ui/") + file + ".rml", action, values);
    }
};

struct World {
    mdmp::Server server{[](const std::string& s) { g_log.push_back(s); }};
    std::unique_ptr<mdmp::LuaHost> lua;
    std::vector<std::unique_ptr<TestClient>> clients;
    int nextClient = 0;
    explicit World(bool accounts = true) {
        mdmp::ServerConfig config;
        config.port = 0;
        config.bind = "127.0.0.1";
        config.identity = "";
        config.accounts = accounts ? (g_root / "server" / "core.db").string() : "";
        const auto& db = mdmp::testdb::TestServer();
        if (accounts && db.wanted) config.accountsServer = db.accounts;
        std::string error;
        CHECK(server.Start(config, &error));
        if (!error.empty()) std::printf("  %s\n", error.c_str());
        mdmp::LuaOptions options;
        options.dataDirectory = (g_root / "server" / "data").string();
        if (db.wanted) options.databaseServer = db.game;
        lua = std::make_unique<mdmp::LuaHost>(server, [](const std::string& s) { g_log.push_back(s); }, options);
        lua->StartAll((g_root / "resources").string());
    }
    void Step() {
        server.Poll(1);
        lua->Tick(enet_time_get());
        for (auto& c : clients) c->Drain();
    }
    bool Until(const std::function<bool()>& done, uint32_t ms = 6000) {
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
    TestClient* Join(const std::string& nick) {
        clients.push_back(std::make_unique<TestClient>("client" + std::to_string(nextClient++)));
        TestClient* c = clients.back().get();
        std::string error;
        CHECK(c->client.Connect("127.0.0.1", server.Port(), nick, &error));
        CHECK(Until([&] { return c->Got(Type::UiShow, "login.rml") && c->Got(Type::UiShow, "other.rml"); }));
        return c;
    }
    // Sends and waits for an answer (in the window say.rml) that holds `expected`.
    bool Says(TestClient* c, const std::string& action, const Fields& values, const std::string& expected,
              const char* file = "login") {
        c->events.clear();
        c->Send(action, values, file);
        const bool got = Until([&] { return c->Got(Type::UiShow, expected); });
        if (!got) {
            std::printf("  expected \"%s\", the player was told:\n", expected.c_str());
            for (const auto& e : c->events)
                if (e.type == Type::UiShow || e.type == Type::Disconnected || e.type == Type::Rejected)
                    std::printf("    %s%s\n", e.text.c_str(), e.data.c_str());
        }
        return got;
    }
};

Fields Who(const std::string& name, const std::string& password) { return {{"name", name}, {"password", password}}; }

const std::string kSecret = "TajneHaslo-ZXCVB-31337";

void TestLogin() {
    {
        World w;
        TestClient* anna = w.Join("Anna");
        CHECK(w.Says(anna, "register", Who("Anna1", "krotkie"), "failed register bad-password"));
        CHECK(w.Says(anna, "register", Who("a b", kSecret), "failed register bad-name"));
        CHECK(w.Says(anna, "register", Who("zakazany", kSecret), "failed register refused [tej nazwy nie wolno]"));
        CHECK(w.Says(anna, "register", Who("Anna1", kSecret), "login Anna1 is Anna1"));
        CHECK(anna->Got(Type::UiShow, "registered Anna1"));
        CHECK(w.server.PlayerOfAccount("anna1") != 0);
        CHECK(w.Says(anna, "login", Who("Anna1", kSecret), "failed login already-signed-in"));
        // a field called password reaches no script, from any window and under any action
        CHECK(w.Says(anna, "save", {{"password", kSecret}, {"Password2", kSecret}, {"passwordAgain", kSecret}, {"note", "x"}}, "ui save", "other"));
        CHECK(Logged("ui ui/other.rml save {note=x}"));
        CHECK(w.Says(anna, "change", {{"password", kSecret}, {"theme", "dark"}}, "ui change"));
        CHECK(Logged("ui ui/login.rml change {theme=dark}"));
        // "login" from a window that is not a login window is an ordinary event, still without the password
        CHECK(w.Says(anna, "login", Who("Anna1", kSecret), "ui login", "other"));
        CHECK(Logged("ui ui/other.rml login {name=Anna1}"));

        TestClient* bartek = w.Join("Bartek");
        CHECK(w.Says(bartek, "login", Who("anna1", kSecret), "failed login already-logged-in"));
        CHECK(w.Says(bartek, "register", Who("ANNA1", kSecret), "failed register name-taken"));
        CHECK(w.Says(bartek, "login", Who("Anna1", "zle-haslo-123"), "failed login wrong-credentials"));
        CHECK(w.Says(bartek, "login", Who("nie-ma-mnie", "zle-haslo-123"), "failed login wrong-credentials"));
        // a password typed where the name belongs is not written down
        CHECK(w.Says(bartek, "login", Who("HasloWPoluNazwy42", "x"), "failed login wrong-credentials"));
        bool inAuthLines = false;
        for (const auto& line : g_log)
            inAuthLines = inAuthLines || (line.rfind("[auth]", 0) == 0 && line.find("HasloWPoluNazwy42") != std::string::npos);
        CHECK(!inAuthLines);
        CHECK(w.Says(anna, "logout", {}, "logout Anna1"));
        CHECK(w.Says(bartek, "login", Who("Anna1", kSecret), "login Anna1"));  // free again
    }
    // neither the log nor the database holds the password
    for (const auto& line : g_log) CHECK(line.find(kSecret) == std::string::npos);
    std::string stored = ReadBytes(g_root / "server" / "core.db") + ReadBytes(g_root / "server" / "core.db-wal");
    if (mdmp::testdb::TestServer().wanted) {  // every column of every row of the accounts
        Database core;
        std::string why;
        CHECK(core.OpenServer(mdmp::testdb::TestServer().accounts, {}, &why));
        const auto rows = core.Run({"SELECT * FROM accounts", {}});
        CHECK(rows.ok && !rows.rows.empty());
        for (const auto& row : rows.rows)
            for (const auto& value : row) stored += value.text + "\n";
    }
    CHECK(stored.find(kSecret) == std::string::npos);
    CHECK(stored.find("$argon2id$v=19$m=19456,t=2,p=1$") != std::string::npos);
    // ---- another server on the same database: the account is still there ----
    World w;
    TestClient* anna = w.Join("Anna");
    CHECK(w.Says(anna, "login", Who("Anna1", kSecret), "login Anna1 is Anna1"));
    CHECK(w.Says(anna, "logout", {}, "logout Anna1"));
    // ---- guessing is stopped: after five failures even the right password has to wait ----
    CHECK(w.Says(anna, "register", Who("celeste", kSecret), "login celeste"));
    CHECK(w.Says(anna, "logout", {}, "logout celeste"));
    for (int i = 0; i < 5; i++) CHECK(w.Says(anna, "login", Who("celeste", "pudlo-" + std::to_string(i)), "wrong-credentials"));
    CHECK(w.Says(anna, "login", Who("celeste", kSecret), "failed login too-many-attempts"));
    CHECK(w.Says(anna, "login", Who("Anna1", kSecret), "login Anna1"));  // only that account
    CHECK(w.Says(anna, "logout", {}, "logout Anna1"));
    // ... and one address cannot try for ever
    bool stopped = false;
    for (int i = 0; i < 25 && !stopped; i++) {
        anna->events.clear();
        anna->Send("login", Who("kto-" + std::to_string(i), "x"));
        CHECK(w.Until([&] { return anna->Got(Type::UiShow, "failed login"); }));
        stopped = anna->Got(Type::UiShow, "too-many-attempts");
        w.For(60);
    }
    CHECK(stopped);
}

void TestPermissionsAndBans() {
    {
        World w;
        mdmp::core::Accounts& accounts = *w.server.Accounts();
        TestClient* anna = w.Join("Anna");
        TestClient* bartek = w.Join("Bartek");
        CHECK(w.Says(bartek, "register", Who("Bartek1", kSecret), "login Bartek1 is Bartek1 kick=false take=false groups="));
        const mdmp::PlayerId b = w.server.PlayerOfAccount("Bartek1");
        CHECK(!w.server.Allowed(b, "admin.kick"));
        // a script puts the account into a group while the player is there: it counts at once
        CHECK(w.Says(anna, "group", {{"who", "bartek1"}}, "grouped true", "other"));
        CHECK(w.server.Allowed(b, "admin.kick") && w.server.Allowed(b, "admin.ban.long") && !w.server.Allowed(b, "bank.take"));
        CHECK(!w.server.Allowed(w.server.PlayerOfAccount("nobody"), "admin.kick"));
        accounts.SetPermission("vip", "house.big.*", true);
        CHECK(accounts.Allows({"vip"}, "house.big.door") && !accounts.Allows({"vip"}, "house.bigger") &&
              !accounts.Allows({"vip"}, "house.big") && !accounts.Allows({}, "house.big.door"));
        accounts.SetPermission("everyone", "chat.write", true);
        CHECK(accounts.Allows({}, "chat.write"));
        accounts.SetPermission("everyone", "chat.write", false);
        CHECK(!accounts.Allows({}, "chat.write"));
        accounts.SetPermission("root", "*", true);
        CHECK(accounts.Allows({"root"}, "anything.at.all"));
    }
    {
        World w;  // groups and their permissions are still there
        TestClient* bartek = w.Join("Bartek");
        CHECK(w.Says(bartek, "login", Who("Bartek1", kSecret), "login Bartek1 is Bartek1 kick=true take=false groups=admin"));
        CHECK(w.server.Accounts()->Allows({"root"}, "x.y"));
        // ---- ban the account ----
        bartek->events.clear();
        bartek->Send("ban", {}, "other");
        CHECK(w.Until([&] { return bartek->Got(Type::Rejected, "banned: bo tak"); }));
        CHECK(w.Until([&] { return w.server.Players().empty(); }));
        TestClient* again = w.Join("Bartek");  // the address is not banned
        // without the password nobody learns of the ban
        CHECK(w.Says(again, "login", Who("Bartek1", "zgaduje-haslo"), "failed login wrong-credentials []"));
        CHECK(w.Says(again, "login", Who("Bartek1", kSecret), "failed login banned [bo tak]"));
    }
    {
        World w;  // the ban is still there
        TestClient* bartek = w.Join("Bartek");
        CHECK(w.Says(bartek, "login", Who("Bartek1", kSecret), "failed login banned"));
        CHECK(w.server.Unban("BARTEK1") == 1);
        CHECK(w.Says(bartek, "login", Who("Bartek1", kSecret), "login Bartek1"));
        // a ban that has run out stops nobody
        mdmp::core::Ban old;
        old.account = "Bartek1";
        old.reason = "dawno";
        old.until = std::time(nullptr) - 10;
        w.server.Accounts()->AddBan(old);
        CHECK(w.server.Accounts()->AccountBan("bartek1", std::time(nullptr)) == nullptr);
        // ---- ban the address: not even the door opens ----
        bartek->events.clear();
        bartek->Send("banaddress", {}, "other");
        CHECK(w.Until([&] { return bartek->Got(Type::Rejected, "banned: zly adres"); }));
        w.clients.push_back(std::make_unique<TestClient>("banned"));
        TestClient* outside = w.clients.back().get();
        std::string error;
        CHECK(outside->client.Connect("127.0.0.1", w.server.Port(), "Ktos", &error));
        CHECK(w.Until([&] { return outside->Got(Type::Rejected, "you are banned from this server: zly adres"); }));
        CHECK(w.server.Players().empty());
        CHECK(w.server.Unban("127.0.0.1") == 1 && w.server.Unban("bartek1") >= 1);
        w.Join("Ktos");
    }
}

const char* const kNoAccountsScript = R"LUA(
addEventHandler("onPlayerReady", function()
    local ok, why = pcall(showUI, source, "ui/a.rml", { auth = true })
    print("auth window without accounts: " .. tostring(ok) .. " " .. tostring(why))
    showUI(source, "ui/a.rml", {})
    local fine, problem = pcall(setGroupPermission, "admin", "x", true)
    print("permission without accounts: " .. tostring(fine) .. " " .. tostring(problem))
    showUI(source, "ui/a.rml", { data = { say = "guest " .. tostring(getPlayerAccount(source)) .. " " .. tostring(hasPermission(source, "x")) } })
end)
)LUA";

void TestNoAccounts() {
    const fs::path keep = g_root / "resources";
    const fs::path aside = g_root / "resources-main";
    fs::rename(keep, aside);
    WriteText(keep / "plain" / "meta.xml", "<meta type=\"gamemode\">\n<script src=\"main.lua\" />\n<file src=\"ui/a.rml\" />\n</meta>\n");
    WriteText(keep / "plain" / "main.lua", kNoAccountsScript);
    WriteText(keep / "plain" / "ui" / "a.rml", "<rml/>");
    {
        World w(false);
        w.clients.push_back(std::make_unique<TestClient>("none"));
        TestClient* c = w.clients.back().get();
        std::string error;
        CHECK(c->client.Connect("127.0.0.1", w.server.Port(), "Gosc", &error));
        CHECK(w.Until([&] { return c->Got(Type::UiShow, "guest false false"); }));
        CHECK(Logged("auth window without accounts: false") && Logged("permission without accounts: false"));
        CHECK(!w.server.Accounts() && !w.server.Ban("x_y_z", "", 0, "r", "t"));
    }
    fs::remove_all(keep);
    fs::rename(aside, keep);
}

const char* const kBankScript = R"LUA(
local function note(text) print("db " .. text) end
dbMigrate({
    "CREATE TABLE bank(owner VARCHAR(40) PRIMARY KEY, money INTEGER NOT NULL CHECK(money >= 0))",
    "CREATE TABLE history(id INTEGER PRIMARY KEY, what TEXT, note TEXT)",
}, function(ok, result, info) note("migrated " .. tostring(ok) .. " " .. tostring(ok and info.changes or result)) end)
dbQuery("INSERT OR IGNORE INTO bank(owner, money) VALUES(?, ?)", { "anna", 100 })
dbQuery("INSERT OR IGNORE INTO bank(owner, money) VALUES(?, ?)", { "bartek", 50 }, function(ok, rows, info)
    note("inserted " .. tostring(ok) .. " " .. info.changes)
end)
local function transfer(amount, done)
    dbBatch({
        { "UPDATE bank SET money = money + ? WHERE owner = 'bartek'", { amount } },
        { "UPDATE bank SET money = money - ? WHERE owner = 'anna'", { amount } },
    }, done)
end
transfer(30, function(ok) note("t1 " .. tostring(ok)) end)
transfer(500, function(ok, why) note("t2 " .. tostring(ok) .. " " .. tostring(why)) end)
async(function()
    local rows = dbAwait("SELECT owner, money FROM bank ORDER BY owner")
    note("anna=" .. rows[1].money .. " bartek=" .. rows[2].money .. " type=" .. math.type(rows[1].money))
    dbAwait("INSERT INTO history(what, note) VALUES(?, ?)", table.pack("first", nil))
    dbAwait("INSERT INTO history(what, note) VALUES(?, ?)", { n = 2, "second" })
    local empty = dbAwait("SELECT what, note FROM history WHERE note IS NULL ORDER BY id")
    note("nulls " .. #empty .. " " .. tostring(empty[1].note))
    local values = dbAwait("SELECT ? AS yes, ? AS half, ? AS text, ? AS quote", { true, 0.5, "za\0b", "'); DROP TABLE bank; --" })
    note("values " .. values[1].yes .. " " .. values[1].half .. " " .. #values[1].text .. " " .. values[1].quote)
    for _, sql in ipairs({
        "ATTACH DATABASE 'x.db' AS x", "VACUUM INTO 'stolen.db'", "PRAGMA writable_schema = 1", "BEGIN",
        "SELECT * FROM accounts", "SELECT * FROM mdmp_migrations", "SELECT 1; SELECT 2",
    }) do
        local ok = pcall(dbAwait, sql)
        note("allowed=" .. tostring(ok) .. " " .. sql)
    end
    local ok = pcall(dbBatchAwait, { { "UPDATE bank SET money = 1" }, { "nonsense" } })
    note("batch " .. tostring(ok) .. " sum=" .. dbAwait("SELECT SUM(money) AS s FROM bank")[1].s)
    note("done")
    dbMigrateAwait({ "SELECT 1" })  -- fewer steps than have run: an older resource
    note("after the older migration")
end)
local outside, why = pcall(dbAwait, "SELECT 1")
note("outside " .. tostring(outside) .. " " .. tostring(why))
local bad, problem = pcall(dbQuery, "SELECT ?", { {} })
note("table parameter " .. tostring(bad))
dbQuery("SELEC broken")  -- nobody waits for it: it must not fail in silence
addEventHandler("onResourceStop", function() dbQuery("INSERT INTO history(what) VALUES('saved at stop')") end)
)LUA";

void TestScriptDatabase() {
    WriteText(g_root / "resources" / "bank" / "meta.xml", "<meta autostart=\"false\">\n<script src=\"main.lua\" />\n</meta>\n");
    WriteText(g_root / "resources" / "bank" / "main.lua", kBankScript);
    WriteText(g_root / "resources" / "late" / "meta.xml", "<meta autostart=\"false\">\n<script src=\"main.lua\" />\n</meta>\n");
    WriteText(g_root / "resources" / "late" / "main.lua",
              "dbQuery('SELECT 1', function() print('db late answered') end) async(function() dbAwait('SELECT 2') print('db late woke') end)");
    {
        World w;
        const int errors = w.lua->Errors();
        CHECK(w.lua->StartResource("bank"));
        CHECK(w.Until([&] { return Logged("db done"); }, 15000));
        CHECK(Logged("db migrated true 2") && Logged("db inserted true 1") && Logged("db t1 true"));
        CHECK(Logged("db t2 false") && Logged("CHECK constraint failed"));
        CHECK(Logged("db anna=70 bartek=80 type=integer"));  // the refused transfer moved nothing, the credit neither
        CHECK(Logged("db nulls 2 nil"));
        CHECK(Logged("db values 1 0.5 4 '); DROP TABLE bank; --"));
        for (const char* sql : {"ATTACH DATABASE", "VACUUM INTO", "PRAGMA writable_schema", "BEGIN", "SELECT * FROM accounts",
                                "SELECT * FROM mdmp_migrations", "SELECT 1; SELECT 2"})
            CHECK(Logged(std::string("db allowed=false ") + sql));
        CHECK(!Logged("db allowed=true"));
        CHECK(Logged("db batch false sum=150"));
        CHECK(Logged("db outside false") && Logged("only inside async()") && Logged("db table parameter false"));
        w.For(300);
        CHECK(w.lua->Errors() == errors + 2);  // the query nobody waited for, and the older migration in async
        CHECK(Logged("SELEC") && Logged("an older version of the resource") && !Logged("after the older migration"));
        CHECK(!fs::exists("stolen.db") && !fs::exists("x.db"));
        // a resource that is gone gets no answers
        CHECK(w.lua->StartResource("late"));
        CHECK(w.lua->StopResource("late"));
        w.For(500);
        CHECK(!Logged("db late answered") && !Logged("db late woke"));
    }  // the bank resource stops with the host: what it saved then must be on disk
    std::string error;
    Database game;
    CHECK(mdmp::testdb::OpenGame(game, (g_root / "server" / "data" / "game.db").string(), &error));
    const auto saved = game.Run({"SELECT COUNT(*) FROM history WHERE what = 'saved at stop'", {}});
    CHECK(saved.ok && saved.rows[0][0].integer == 1);
    CHECK(!game.Run({"SELECT * FROM accounts", {}}).ok);  // the accounts live in another file
}

// ---------------------------------------------------------------- a killed process

// Registers accounts and moves money from one table to another, saying after each what has been confirmed.
int Child(const fs::path& folder) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    mdmp::core::Accounts accounts;
    Database money;
    std::string error;
    const auto& db = mdmp::testdb::TestServer();
    const bool opened = db.wanted ? accounts.Open(db.accounts, &error) && money.OpenServer(db.game, {}, &error)
                                  : accounts.Open((folder / "core.db").string(), &error) &&
                                        money.Open((folder / "money.db").string(), {}, &error);
    if (!opened) return 2;
    money.Migrate("test", {"CREATE TABLE cash(v INTEGER); CREATE TABLE vault(v INTEGER)",
                           "INSERT INTO cash VALUES(1000000); INSERT INTO vault VALUES(0)"});
    for (int i = 0; i < 100000; i++) {
        bool done = false, ok = false;
        accounts.Register("user" + std::to_string(i), "haslo-numer-" + std::to_string(i), [&](const mdmp::core::AuthResult& r) {
            done = true;
            ok = r.code == mdmp::core::AuthCode::Ok;
        });
        while (!done) {
            accounts.Poll();
            Sleep(1);
        }
        if (!ok) return 3;
        std::printf("account %d\n", i);
        for (int j = 0; j < 7; j++) {
            if (!money.Batch({{"UPDATE cash SET v = v - 1", {}}, {"UPDATE vault SET v = v + 1", {}}}).ok) return 4;
            std::printf("moved %d\n", i * 7 + j + 1);
        }
    }
    return 0;
}

void TestKilledProcess() {
    const fs::path folder = g_root / "killed";
    fs::create_directories(folder);
    for (int round = 0; round < 3; round++) {
        const fs::path here = folder / std::to_string(round);
        const bool onServer = mdmp::testdb::TestServer().wanted;
        if (onServer) {
            std::string why;
            CHECK(mdmp::testdb::EmptyBoth(&why));
        }
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        HANDLE read = nullptr, write = nullptr;
        CHECK(CreatePipe(&read, &write, &inherit, 0));
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
        wchar_t self[32768];
        GetModuleFileNameW(nullptr, self, 32768);
        std::wstring command = L"\"" + std::wstring(self) + L"\" --child \"" + here.wstring() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = write;
        startup.hStdError = write;
        PROCESS_INFORMATION process{};
        CHECK(CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process));
        CloseHandle(write);
        // killed at another moment every round, in the middle of its work
        const int wanted = 40 + round * 37;
        std::string text;
        char buffer[256];
        DWORD got = 0;
        int accountsSeen = 0, moved = 0;
        while (moved < wanted && ReadFile(read, buffer, sizeof(buffer), &got, nullptr) && got) {
            text.append(buffer, got);
            for (size_t end; (end = text.find('\n')) != std::string::npos; text.erase(0, end + 1)) {
                const std::string line = text.substr(0, end);
                if (line.rfind("account ", 0) == 0) accountsSeen = std::stoi(line.substr(8)) + 1;
                if (line.rfind("moved ", 0) == 0) moved = std::stoi(line.substr(6));
            }
        }
        TerminateProcess(process.hProcess, 9);
        WaitForSingleObject(process.hProcess, 10000);
        DWORD code = 0;
        GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hProcess);
        CloseHandle(process.hThread);
        CloseHandle(read);
        CHECK(code == 9 && moved >= wanted && accountsSeen >= 5);

        std::string error;
        Database money;
        CHECK(mdmp::testdb::OpenGame(money, (here / "money.db").string(), &error));
        if (!onServer) {
            const auto integrity = money.Run({"PRAGMA integrity_check", {}});
            CHECK(integrity.ok && !integrity.rows.empty() && integrity.rows[0][0].text == "ok");
        }
        const auto cash = money.Run({"SELECT v FROM cash", {}});
        const auto bank = money.Run({"SELECT v FROM vault", {}});
        CHECK(cash.ok && bank.ok);
        if (cash.ok && bank.ok) {
            CHECK(cash.rows[0][0].integer + bank.rows[0][0].integer == 1000000);  // never half a transfer
            CHECK(bank.rows[0][0].integer >= moved);                              // nothing confirmed is lost
        }
        if (!onServer) {
            Database core;
            CHECK(core.Open((here / "core.db").string(), {}, &error));
            const auto sound = core.Run({"PRAGMA integrity_check", {}});
            CHECK(sound.ok && sound.rows[0][0].text == "ok");
        }
        mdmp::core::Accounts accounts;
        CHECK(onServer ? accounts.Open(mdmp::testdb::TestServer().accounts, &error)
                       : accounts.Open((here / "core.db").string(), &error));
        int loggedIn = 0, answered = 0;
        for (int i = 0; i < accountsSeen; i++)
            accounts.Login("user" + std::to_string(i), "haslo-numer-" + std::to_string(i), [&](const mdmp::core::AuthResult& r) {
                answered++;
                loggedIn += r.code == mdmp::core::AuthCode::Ok;
            });
        const uint64_t start = GetTickCount64();
        while (answered < accountsSeen && GetTickCount64() - start < 60000) {
            accounts.Poll();
            Sleep(1);
        }
        CHECK(loggedIn == accountsSeen);  // every account that was confirmed can log in
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--child") return Child(argv[2]);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_accounts_" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(g_root);
    WriteText(g_root / "resources" / "auth" / "meta.xml",
              "<meta type=\"gamemode\">\n<script src=\"main.lua\" />\n<file src=\"ui/login.rml\" />\n<file src=\"ui/other.rml\" />\n"
              "<file src=\"ui/say.rml\" />\n</meta>\n");
    WriteText(g_root / "resources" / "auth" / "ui" / "say.rml", "<rml>say</rml>");
    WriteText(g_root / "resources" / "auth" / "main.lua", kAuthScript);
    WriteText(g_root / "resources" / "auth" / "ui" / "login.rml", "<rml>login</rml>");
    WriteText(g_root / "resources" / "auth" / "ui" / "other.rml", "<rml>other</rml>");
    enet_initialize();
    const bool onServer = mdmp::testdb::TestServer().wanted;
    if (onServer) {
        std::string why = mdmp::testdb::TestServer().problem;
        if (!why.empty() || !mdmp::testdb::EmptyBoth(&why)) {
            std::printf("FAILED: the test database server: %s\n1 checks, 1 failed\n", why.c_str());
            return 1;
        }
        std::printf("on the test database server\n");
    }
    const std::pair<const char*, void (*)()> tests[] = {
        {"database", TestDatabase},   {"passwords", TestPasswords},   {"login", TestLogin},
        {"permissions and bans", TestPermissionsAndBans}, {"no accounts", TestNoAccounts},
        {"script database", TestScriptDatabase}, {"killed process", TestKilledProcess}};
    for (const auto& [name, test] : tests) {
        if (onServer && std::string(name) == "database") continue;  // SQLite's own; a server: test_database
        const uint64_t start = GetTickCount64();
        std::printf("== %s\n", name);
        test();
        std::printf("   %llu ms\n", GetTickCount64() - start);
    }
    enet_deinitialize();
    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    if (g_failures)
        for (size_t i = g_log.size() > 40 ? g_log.size() - 40 : 0; i < g_log.size(); i++) std::printf("  log: %s\n", g_log[i].c_str());
    return g_failures ? 1 : 0;
}
