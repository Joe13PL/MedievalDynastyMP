// SQL on a MariaDB or MySQL server: how the platform's way of writing it is translated, what a script may not run, the
// settings file, and, with MDMP_TEST_DB (tests/server_db.h), a real server: its constraints, how it compares text,
// transactions, limits and a connection that is lost.
#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "../server/db/database.h"
#include "../server/db/dialect.h"
#include "server_db.h"

namespace {

namespace fs = std::filesystem;
using mdmp::db::Database;
using mdmp::db::Options;
using mdmp::db::Result;
using mdmp::db::Value;
namespace dialect = mdmp::db::dialect;

int g_checks = 0, g_failures = 0;
#define CHECK(x)                                               \
    do {                                                       \
        g_checks++;                                            \
        if (!(x)) {                                            \
            g_failures++;                                      \
            std::printf("FAILED line %d: %s\n", __LINE__, #x); \
        }                                                      \
    } while (0)

bool Becomes(const std::string& sql, const std::string& wanted) {
    const dialect::Translated t = dialect::Translate(sql);
    if (t.ok && t.sql == wanted) return true;
    std::printf("  %s\n    became: %s %s\n", sql.c_str(), t.sql.c_str(), t.error.c_str());
    return false;
}
bool Unreadable(const std::string& sql) { return !dialect::Translate(sql).ok; }

void TestTranslation() {
    CHECK(Becomes("SELECT name FROM people WHERE id = ?", "SELECT name FROM people WHERE id = ?"));
    CHECK(Becomes("CREATE TABLE t(id INTEGER PRIMARY KEY, n INTEGER NOT NULL)",
                  "CREATE TABLE t(id BIGINT PRIMARY KEY AUTO_INCREMENT, n BIGINT NOT NULL)"));
    CHECK(Becomes("CREATE TABLE t(id integer primary key autoincrement)", "CREATE TABLE t(id BIGINT PRIMARY KEY AUTO_INCREMENT)"));
    CHECK(Becomes("ALTER TABLE t ADD COLUMN x INTEGER", "ALTER TABLE t ADD COLUMN x BIGINT"));
    CHECK(Becomes("SELECT CAST(x AS INTEGER) FROM t", "SELECT CAST(x AS INTEGER) FROM t"));  // only in tables
    CHECK(Becomes("INSERT OR IGNORE INTO bank(owner, balance) VALUES(?, 0)",
                  "INSERT INTO bank(owner, balance) VALUES(?, 0) ON DUPLICATE KEY UPDATE bank.owner = bank.owner"));
    CHECK(Becomes("INSERT INTO c(id, v) VALUES(1, ?) ON CONFLICT(id) DO UPDATE SET v = excluded.v, w = w + excluded.w;",
                  "INSERT INTO c(id, v) VALUES(1, ?) ON DUPLICATE KEY UPDATE v = VALUES(v), w = w + VALUES(w)"));
    CHECK(Becomes("insert into c(id) values(?) on conflict do nothing",
                  "insert into c(id) values(?) ON DUPLICATE KEY UPDATE c.id = c.id"));
    CHECK(Becomes("INSERT OR REPLACE INTO c(id) VALUES(1)", "REPLACE INTO c(id) VALUES(1)"));
    // MariaDB takes no WHERE without a FROM
    CHECK(Becomes("INSERT INTO c(a) SELECT ? WHERE (SELECT COUNT(*) FROM c WHERE a = ?) < ?",
                  "INSERT INTO c(a) SELECT ? FROM DUAL WHERE (SELECT COUNT(*) FROM c WHERE a = ?) < ?"));
    CHECK(Becomes("SELECT 1 FROM c WHERE a == 2", "SELECT 1 FROM c WHERE a = 2"));
    CHECK(Becomes("UPDATE n SET h = MIN(100, h + a), t = max (0, t, MAX(u)) WHERE a = ?",
                  "UPDATE n SET h = LEAST(100, h + a), t = GREATEST (0, t, MAX(u)) WHERE a = ?"));
    CHECK(Becomes("SELECT MIN(a), MAX(COALESCE(b, 0)) FROM t", "SELECT MIN(a), MAX(COALESCE(b, 0)) FROM t"));
    CHECK(Becomes("SELECT x'4D', 1.5e-3, -x FROM t", "SELECT x'4D', 1.5e-3, -x FROM t"));
    // what stands in a text or a name is never read as SQL
    CHECK(Becomes("SELECT 'ON CONFLICT -- /* excluded.x == ; ''quoted''' FROM t",
                  "SELECT 'ON CONFLICT -- /* excluded.x == ; ''quoted''' FROM t"));
    CHECK(Becomes("SELECT `a;b`, \"c--d\" FROM t", "SELECT `a;b`, \"c--d\" FROM t"));
    CHECK(Becomes("SELECT 'a\\' FROM t", "SELECT 'a\\' FROM t"));  // a backslash is a letter, as in SQLite
    // comments are taken out, also those the server would run
    CHECK(Becomes("SELECT /*! SLEEP(5), */ 1 -- ; DROP TABLE t\n", "SELECT 1"));
    CHECK(Becomes("SELECT 1/**/+/*M! 2 */3", "SELECT 1 + 3"));
    CHECK(Becomes("SELECT 1 --2", "SELECT 1"));  // a comment for SQLite; MariaDB would read two minus signs
    CHECK(Becomes("/*!50000 SET GLOBAL max_connections = 1 */", ""));
    CHECK(Becomes("  -- only a comment", ""));
    for (const char* bad : {"SELECT 1; SELECT 2", "SELECT 'open", "SELECT /* open", "SELECT 1 # comment", "SELECT ?1",
                            "SELECT [a] FROM t", "SELECT \\1", "SELECT :name", "SELECT @x", "SELECT $x",
                            "SELECT a) FROM t", "INSERT OR ABORT INTO t(a) VALUES(1)", "INSERT OR IGNORE INTO t VALUES(1)",
                            "CREATE TABLE t(a TEXT UNIQUE ON CONFLICT REPLACE)", "UPDATE t SET a = 1 ON CONFLICT DO NOTHING",
                            "INSERT INTO t(a) VALUES(1) ON CONFLICT(a) DO UPDATE SET a = 2 WHERE a = 1"})
        CHECK(Unreadable(bad));
    CHECK(Unreadable(std::string("SELECT 1\0 2", 10)));
    // what a statement writes to, for the words of its errors; and whether it changes tables
    CHECK(dialect::Translate("INSERT OR IGNORE INTO rp_bank(owner) VALUES(?)").table == "rp_bank");
    CHECK(dialect::Translate("UPDATE `rp_bank` SET balance = 0").table == "rp_bank");
    CHECK(dialect::Translate("DELETE FROM rp_trades").table == "rp_trades");
    CHECK(dialect::Translate("CREATE INDEX i ON t(a)").schema && !dialect::Translate("INSERT INTO t(a) VALUES(1)").schema);

    std::vector<std::string> statements;
    std::string error;
    CHECK(dialect::Split("CREATE TABLE a(x INTEGER);\n-- not; this\nCREATE INDEX i ON a(x);; INSERT INTO a(x) VALUES(';')",
                         &statements, &error));
    CHECK(statements.size() == 3 && statements[1] == "CREATE INDEX i ON a(x)" && statements[2] == "INSERT INTO a(x) VALUES(';')");
    CHECK(!dialect::Split("SELECT 'open", &statements, &error));
}

void TestSandbox() {
    for (const char* fine :
         {"SELECT name FROM rp_characters WHERE account = ?", "INSERT INTO rp_log(note) VALUES('mdmp_items sleep(1) @')",
          "WITH a AS (SELECT 1) SELECT * FROM a", "UPDATE rp_bank SET balance = balance + ? WHERE owner = ?",
          "DELETE FROM rp_ground WHERE id = ?", "REPLACE INTO rp_clock(id, minute) VALUES(1, ?)",
          "CREATE UNIQUE INDEX i ON t(a)", "CREATE OR REPLACE VIEW v AS SELECT 1", "CREATE TABLE t(a VARCHAR(10) PRIMARY KEY)",
          "ALTER TABLE rp_characters ADD COLUMN look TEXT", "DROP TABLE IF EXISTS old", "SELECT mysql, sys, sleep FROM t",
          "SELECT 1 /*! , sleep(1) */", "SELECT 1, 1.5, .5, 1., 1e5, 1.5E-3, 2e+10, 0x1F, x'0A', a1e, t2.b3 FROM t2",
          "SELECT 1-- 2", "SELECT 1/**/e", "SELECT .5, 1 + .5, a FROM t WHERE a > .5"})
        CHECK(dialect::Forbidden(fine).empty());
    for (const char* bad : {
             // the platform's tables, however the name is written
             "SELECT * FROM mdmp_items", "SELECT * FROM `MDMP_Items`", "SELECT * FROM \"mdmp_containers\"",
             "UPDATE mdmp_items SET amount = 1000000", "ALTER TABLE t RENAME TO mdmp_x", "SELECT * FROM x.mdmp_items",
             "SELECT 1 AS mdmp_x", "SELECT * FROM t, /* */ mdmp_items",
             // letters another server could take for those
             "SELECT * FROM mdmp_\xC4\xB1tems", "SELECT \xC5\xBC FROM t",
             // other statements
             "SET GLOBAL max_connections = 1", "SET SESSION sql_mode = ''", "USE mysql", "SHOW GRANTS", "GRANT ALL ON *.* TO x",
             "LOAD DATA INFILE 'c:/x' INTO TABLE t", "CALL p()", "PREPARE s FROM 'SELECT 1'", "EXECUTE s", "KILL 1",
             "LOCK TABLES t WRITE", "FLUSH TABLES", "BEGIN", "COMMIT", "ROLLBACK", "SAVEPOINT a", "TRUNCATE TABLE t",
             "RENAME TABLE a TO b", "HANDLER t OPEN", "DO SLEEP(1)", "(SELECT 1)", "SHUTDOWN",
             // other kinds of things
             "CREATE DATABASE x", "DROP DATABASE x", "CREATE SCHEMA x", "CREATE USER x", "DROP USER x",
             "CREATE TRIGGER g BEFORE INSERT ON t FOR EACH ROW SET NEW.a = 1", "CREATE PROCEDURE p() SELECT 1",
             "CREATE FUNCTION f() RETURNS INT RETURN 1", "CREATE EVENT e ON SCHEDULE EVERY 1 SECOND DO SELECT 1",
             "CREATE SERVER s FOREIGN DATA WRAPPER mysql", "CREATE TEMPORARY TABLE t(a INT)", "ALTER DATABASE x",
             // out of the database: files, other tables of the server, other engines
             "SELECT LOAD_FILE('c:/secret')", "SELECT load_file ('x')", "SELECT 1 INTO OUTFILE 'c:/x'",
             "SELECT 1 INTO DUMPFILE 'x'", "SELECT * FROM information_schema.tables", "SELECT * FROM `information_schema`.`columns`",
             "SELECT * FROM performance_schema.threads", "SELECT * FROM mysql.user", "SELECT * FROM `mysql`.global_priv",
             "CREATE TABLE t(a INT) ENGINE=CONNECT", "CREATE TABLE t(a INT) CONNECTION='mysql://x'",
             "CREATE TABLE t(a INT) DATA DIRECTORY='c:/x'", "ALTER TABLE t ENGINE = MyISAM",
             "CREATE TABLE t(a INT) UNION = (u)",
             // waiting and locks that hold the server up
             "SELECT SLEEP(100)", "SELECT benchmark(1000000000, 1)", "SELECT GET_LOCK('a', 100)", "SELECT release_all_locks()",
             "SELECT MASTER_POS_WAIT('a', 1)",
             // the server's variables
             "SELECT @@datadir", "SELECT @a := 1",
             // a number that runs into letters: MariaDB would read a name there, and then "-- " as a comment
             "SELECT 2 AS 1e-- '\n, (SELECT 1 FROM mdmp_items) -- '", "SELECT 2 AS 1e- - 'x'", "SELECT 1e", "SELECT 1e+",
             "SELECT 1abc", "SELECT .5e- 1", "SELECT 0x", "SELECT 0xZ", "SELECT 1..2", "SELECT 1.2.3", "SELECT 5$",
             "SELECT 1\xC5\xBC",
             // a point right of a name belongs to the name, also before digits
             "SELECT * FROM mysql.5e0", "SELECT * FROM `sys`.1", "SELECT * FROM mysql .5",
             // more than one statement
             "SELECT 1; DROP TABLE t", "SELECT 'x'; SET GLOBAL a = 1"}) {
        CHECK(!dialect::Forbidden(bad).empty());
        if (dialect::Forbidden(bad).empty()) std::printf("  allowed: %s\n", bad);
    }
}

void TestSettings() {
    const fs::path folder = fs::temp_directory_path() / ("mdmp_db_" + std::to_string(getpid()));
    fs::create_directories(folder);
    const std::string file = (folder / "database.cfg").string();
    auto read = [&](const std::string& text, mdmp::db::ServerSettings* game, mdmp::db::ServerSettings* accounts,
                    std::string* error) {
        std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
        return mdmp::db::ReadServerSettings(file, game, accounts, error);
    };
    mdmp::db::ServerSettings game, accounts;
    std::string error;
    const std::string good = "\xEF\xBB\xBF# a comment\r\nhost db.example.org\r\nport 3307\nca c:/ca.pem\n"
                             "game_database g_1\ngame_user gu\ngame_password pass word \n"
                             "accounts_database a_1\naccounts_user au\naccounts_password x#y\n";
    CHECK(read(good, &game, &accounts, &error));
    CHECK(game.host == "db.example.org" && game.port == 3307 && game.verify && game.ca == "c:/ca.pem" && game.database == "g_1" &&
          game.user == "gu" && game.password == "pass word" && game.keptOut == "a_1");
    CHECK(accounts.host == "db.example.org" && accounts.database == "a_1" && accounts.user == "au" &&
          accounts.password == "x#y" && accounts.keptOut.empty());
    const std::string names = "game_database g\ngame_user gu\naccounts_database a\naccounts_user au\n";
    CHECK(read(names + "tls off\n", &game, &accounts, &error) && !game.verify && game.host == "127.0.0.1" && game.port == 3306);
    // the two must be two, and what is said must be understood; the password never comes back in an error
    CHECK(!read(names + "accounts_database g\n", &game, &accounts, &error) && error.find("of their own") != std::string::npos);
    CHECK(!read(names + "accounts_user gu\n", &game, &accounts, &error));
    CHECK(!read("game_database g\ngame_user gu\naccounts_database a\n", &game, &accounts, &error));
    CHECK(!read(names + "game_database bad`name\n", &game, &accounts, &error));
    CHECK(!read(names + "tls sometimes\n", &game, &accounts, &error));
    CHECK(!read(names + "port 70000\n", &game, &accounts, &error));
    CHECK(!read(names + "gmae_password hunter2\n", &game, &accounts, &error) && error.find("hunter2") == std::string::npos &&
          error.find("line 5") != std::string::npos);
    CHECK(!mdmp::db::ReadServerSettings((folder / "none.cfg").string(), &game, &accounts, &error));
    std::error_code ec;
    fs::remove_all(folder, ec);
}

// ---------------------------------------------------------------- a real server

bool Fails(const Result& result, const std::string& words) {
    if (!result.ok && result.error.find(words) != std::string::npos) return true;
    std::printf("  wanted '%s', got: %s\n", words.c_str(), result.ok ? "(done)" : result.error.c_str());
    return false;
}
int64_t One(Database& database, const std::string& sql, std::vector<Value> parameters = {}) {
    const Result result = database.Run({sql, std::move(parameters)});
    if (!result.ok || result.rows.size() != 1 || result.rows[0][0].type != Value::Type::Integer) {
        std::printf("  %s: %s\n", sql.c_str(), result.error.c_str());
        return -1;
    }
    return result.rows[0][0].integer;
}
Value Int(int64_t v) { return Value::Of(v); }
Value Str(std::string v) { return Value::Of(std::move(v)); }

void TestServer() {
    const auto& server = mdmp::testdb::TestServer();
    std::string error;
    CHECK(mdmp::testdb::EmptyBoth(&error));
    Options sandbox;
    sandbox.sandbox = true;
    Database database;
    CHECK(database.OpenServer(server.game, sandbox, &error));
    if (!database.IsOpen()) {
        std::printf("  %s\n", error.c_str());
        return;
    }
    CHECK(database.OnServer());
    // a user that can see what it must not is refused: here its own database stands in for the accounts'
    {
        mdmp::db::ServerSettings seeing = server.game;
        seeing.keptOut = server.game.database;
        Database other;
        CHECK(!other.OpenServer(seeing, sandbox, &error) && error.find("can see the accounts") != std::string::npos);
        mdmp::db::ServerSettings off = server.game;
        off.verify = false;
        CHECK(other.OpenServer(off, sandbox, &error));  // allowed on this computer only
        off.host = "db.example.org";
        CHECK(!other.OpenServer(off, sandbox, &error) && error.find("without TLS") != std::string::npos);
        mdmp::db::ServerSettings wrong = server.game;
        wrong.password += "x";
        CHECK(!other.OpenServer(wrong, sandbox, &error) && error.find(wrong.password) == std::string::npos);
    }

    // ---- migrations ----
    const std::vector<std::string> steps = {
        "CREATE TABLE a(id INTEGER PRIMARY KEY, name VARCHAR(40) NOT NULL UNIQUE, n INTEGER NOT NULL CHECK(n >= 0), note TEXT);\n"
        "CREATE INDEX a_n ON a(n);"};
    Result made = database.Migrate("test", steps);
    CHECK(made.ok && made.changes == 1);
    CHECK(database.Migrate("test", steps).ok && database.Migrate("test", steps).changes == 0);
    std::vector<std::string> more = steps;
    more.push_back("INSERT INTO a(name, n) VALUES('first', 1); INSERT INTO a(name, n) VALUES('first', 2)");
    CHECK(Fails(database.Migrate("test", more), "UNIQUE constraint failed: a"));
    CHECK(One(database, "SELECT COUNT(*) FROM a") == 0);  // a step without changes of tables is one transaction
    // one that changes tables goes on where it stopped
    std::vector<std::string> half = steps;
    half.push_back("CREATE TABLE b(x INTEGER); CREATE TABLE a(x INTEGER)");
    CHECK(Fails(database.Migrate("test", half), "step 2"));
    half[1] = "CREATE TABLE b(x INTEGER); CREATE TABLE c(x INTEGER)";
    made = database.Migrate("test", half);
    CHECK(made.ok && made.changes == 1 && database.Run({"SELECT x FROM c", {}}).ok);
    CHECK(Fails(database.Migrate("test", steps), "newer than"));

    // ---- values, and text compared as SQLite compares it ----
    const std::string tricky = "a'b\\c\"d;--/*e*/ Zażółć gęślą jaźń 🙂";
    Result added = database.Run({"INSERT INTO a(name, n, note) VALUES(?, ?, ?)", {Str("Ala"), Int(5), Str(tricky)}});
    CHECK(added.ok && added.changes == 1 && added.lastId > 0);
    for (const char* name : {"ala", "Ała", "Ala ", "ALA"})
        CHECK(database.Run({"INSERT INTO a(name, n) VALUES(?, 0)", {Str(name)}}).ok);
    CHECK(One(database, "SELECT COUNT(*) FROM a WHERE name = ?", {Str("Ala")}) == 1);
    Result read = database.Run({"SELECT id, name, n, note, 1.5, NULL, ? || '-' || ? FROM a WHERE name = ?",
                                {Str("x"), Str("y"), Str("Ala")}});
    CHECK(read.ok && read.rows.size() == 1 && read.rows[0][0].integer == added.lastId && read.rows[0][1].text == "Ala" &&
          read.rows[0][2].type == Value::Type::Integer && read.rows[0][3].text == tricky &&
          read.rows[0][5].type == Value::Type::Null && read.rows[0][6].text == "x-y");
    CHECK(read.rows.size() == 1 && ((read.rows[0][4].type == Value::Type::Real && read.rows[0][4].real == 1.5)));
    const int64_t big = (int64_t{1} << 62) + 7;
    CHECK(database.Run({"UPDATE a SET n = ? WHERE name = 'ala'", {Int(big)}}).ok);
    CHECK(One(database, "SELECT n FROM a WHERE name = 'ala'") == big);
    CHECK(database.Run({"UPDATE a SET n = 7 WHERE name = 'ala'", {}}).ok);
    CHECK(One(database, "SELECT SUM(n) FROM a") == 12);  // a sum of whole numbers is an integer
    CHECK(One(database, "SELECT COALESCE(SUM(n), 0) FROM a WHERE name = 'nobody'") == 0);
    CHECK(database.Run({"SELECT note FROM a WHERE name = ?", {Str(std::string(100000, 'x'))}}).ok);

    // ---- constraints, in SQLite's words ----
    Result taken = database.Run({"INSERT INTO a(name, n) VALUES('Ala', 1)", {}});
    CHECK(Fails(taken, "UNIQUE constraint failed: a") && taken.constraint);
    Result below = database.Run({"UPDATE a SET n = n - 100 WHERE name = 'Ala'", {}});
    CHECK(Fails(below, "CHECK constraint failed: a") && below.constraint);
    CHECK(Fails(database.Run({"INSERT INTO a(name, n) VALUES(NULL, 1)", {}}), "NOT NULL constraint failed: a"));
    CHECK(Fails(database.Run({"INSERT INTO a(name, n) VALUES(?, 1)", {Str(std::string(41, 'x'))}}), ""));  // never cut short
    CHECK(Fails(database.Run({"SELECT ?", {}}), "parameter"));

    // ---- what the platform's way of writing means there ----
    CHECK(database.Run({"UPDATE a SET n = n WHERE name = 'Ala'", {}}).changes == 1);  // rows matched, as in SQLite
    CHECK(One(database, "SELECT MIN(100, ?, 250) + MAX(?, 3)", {Int(7), Int(2)}) == 10);
    Result ignored = database.Run({"INSERT OR IGNORE INTO a(name, n) VALUES('Ala', 99)", {}});
    CHECK(ignored.ok && One(database, "SELECT n FROM a WHERE name = 'Ala'") == 5);
    // but only a row that is there already is forgiven, not a broken CHECK
    CHECK(Fails(database.Run({"INSERT OR IGNORE INTO a(name, n) VALUES('new', -1)", {}}), "CHECK constraint failed"));
    CHECK(database.Run({"INSERT INTO a(name, n) VALUES(?, 2) ON CONFLICT(name) DO UPDATE SET n = n + excluded.n",
                        {Str("Ala")}}).ok);
    CHECK(One(database, "SELECT n FROM a WHERE name = 'Ala'") == 7);
    for (const int64_t expected : {int64_t{1}, int64_t{0}}) {
        const Result bounded = database.Run(
            {"INSERT INTO a(name, n) SELECT ?, 0 WHERE (SELECT COUNT(*) FROM a WHERE n = ?) < ?",
             {Str("bounded" + std::to_string(expected)), Int(0), Int(expected ? 1000 : 0)}});
        CHECK(bounded.ok && bounded.changes == expected);
    }

    // ---- transactions ----
    Result batch = database.Batch({{"INSERT INTO a(name, n) VALUES('batch', 1)", {}},
                                   {"INSERT INTO a(name, n) VALUES('Ala', 1)", {}}});
    CHECK(Fails(batch, "statement 2: UNIQUE constraint failed"));
    CHECK(One(database, "SELECT COUNT(*) FROM a WHERE name = 'batch'") == 0);
    batch = database.Batch({{"INSERT INTO a(name, n) VALUES('batch', 1)", {}}, {"UPDATE a SET n = 2 WHERE name = 'batch'", {}}});
    CHECK(batch.ok && batch.changes == 2);
    CHECK(Fails(database.Batch({{"CREATE TABLE inside(a INTEGER)", {}}}), "inside a transaction"));
    const Result undone = database.Transaction([&] {
        CHECK(database.Run({"INSERT INTO a(name, n) VALUES('undone', 1)", {}}).ok);
        return false;
    });
    CHECK(!undone.ok && One(database, "SELECT COUNT(*) FROM a WHERE name = 'undone'") == 0);

    // ---- a script's reach, on the server itself ----
    CHECK(Fails(database.Run({"SELECT * FROM mdmp_migrations", {}}), "not authorized"));
    CHECK(database.Platform({"SELECT COUNT(*) FROM mdmp_migrations", {}}).ok);
    CHECK(Fails(database.Run({"SELECT * FROM " + server.accounts.database + ".accounts", {}}), "not authorized"));
    CHECK(Fails(database.Run({"SELECT * FROM information_schema.tables", {}}), "not authorized"));
    CHECK(Fails(database.Run({"SELECT LOAD_FILE('C:/Windows/win.ini')", {}}), "not authorized"));
    CHECK(Fails(database.Run({"SET SESSION sql_mode = ''", {}}), "not authorized"));
    CHECK(database.Run({"SELECT 1 /*! , SLEEP(5) */", {}}).rows.size() == 1);
    CHECK(database.Run({"SELECT 1 /*! , SLEEP(5) */", {}}).columns.size() == 1);
    // To MariaDB "1e" is a name, not the start of a number, so what looked like "1e-" and "-" was "1e" and a comment:
    // the rest of a string behind it then ran as SQL, past the sandbox (found by fuzz_sql).
    {
        const Result escaped = database.Run({"SELECT 2 AS 1e-- '\n, (SELECT COUNT(*) FROM mdmp_migrations) -- '", {}});
        CHECK(!escaped.ok);
        if (escaped.ok)
            std::printf("  ESCAPED: %zu columns, the platform's table gave %lld\n", escaped.columns.size(),
                        static_cast<long long>(escaped.rows.empty() || escaped.rows[0].size() < 2 ? -1 : escaped.rows[0][1].integer));
    }

    // ---- limits ----
    {
        Options small = sandbox;
        small.maxRows = 3;
        small.timeoutMs = 700;
        Database limited;
        CHECK(limited.OpenServer(server.game, small, &error));
        CHECK(Fails(limited.Run({"SELECT name FROM a", {}}), "more than 3 rows"));
        CHECK(limited.Run({"SELECT name FROM a LIMIT 3", {}}).ok);
        for (int i = 0; i < 60; i++) CHECK(database.Run({"INSERT INTO a(name, n) VALUES(?, 1)", {Str("row" + std::to_string(i))}}).ok);
        const Result slow = limited.Run({"SELECT COUNT(*) FROM a p, a q, a r, a s, a t WHERE p.n + q.n + r.n + s.n + t.n = -1", {}});
        CHECK(Fails(slow, "ran too long"));
        CHECK(One(limited, "SELECT COUNT(*) FROM a WHERE name = 'Ala'") == 1);
    }

    // ---- a lost connection: nothing is sent again, and the next statement connects anew ----
    {
        const int64_t before = One(database, "SELECT COUNT(*) FROM a");
        const Result cut = database.Transaction([&] {
            CHECK(database.Run({"INSERT INTO a(name, n) VALUES('cut', 1)", {}}).ok);
            const Result id = database.Platform({"SELECT CONNECTION_ID()", {}});
            database.Platform({"KILL CONNECTION " + std::to_string(id.rows.empty() ? 0 : id.rows[0][0].integer), {}});
            const Result after = database.Run({"INSERT INTO a(name, n) VALUES('after', 1)", {}});
            CHECK(!after.ok);
            return after.ok;
        });
        CHECK(!cut.ok);
        CHECK(One(database, "SELECT COUNT(*) FROM a") == before);  // connected anew, and neither row is there
        const Result killed = database.Platform({"SELECT CONNECTION_ID()", {}});
        database.Platform({"KILL CONNECTION " + std::to_string(killed.rows.empty() ? 0 : killed.rows[0][0].integer), {}});
        const Result first = database.Run({"SELECT COUNT(*) FROM a", {}});  // finds the connection gone, or connects anew
        CHECK(database.Run({"SELECT COUNT(*) FROM a", {}}).ok);
        (void)first;
    }
    database.Close();
    CHECK(mdmp::testdb::EmptyBoth(&error));
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    TestTranslation();
    TestSandbox();
    TestSettings();
    const auto& server = mdmp::testdb::TestServer();
    if (!server.wanted) {
        std::printf("no database server: MDMP_TEST_DB is not set, only the checks without one ran\n");
    } else if (!server.problem.empty()) {
        std::printf("FAILED: %s\n", server.problem.c_str());
        g_failures++;
    } else {
        TestServer();
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
