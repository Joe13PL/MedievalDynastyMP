// The tests' MariaDB (docs/database.md). When the environment variable MDMP_TEST_DB names a settings file, the tests of
// the databases and of the gamemode keep their data on that server, in the two databases the file names, which they
// empty. Without it they use SQLite files, as before.
#pragma once
#include <cstdlib>
#include <string>

#include "../server/db/database.h"

namespace mdmp::testdb {

struct Server {
    bool wanted = false;  // MDMP_TEST_DB is set
    std::string problem;  // why it cannot be used
    db::ServerSettings game, accounts;
};

inline const Server& TestServer() {
    static const Server server = [] {
        Server out;
#ifdef _WIN32
        char* value = nullptr;
        size_t length = 0;
        if (_dupenv_s(&value, &length, "MDMP_TEST_DB") != 0 || !value || !*value) {
            std::free(value);
            return out;
        }
        const std::string path = value;
        std::free(value);
#else
        const char* value = std::getenv("MDMP_TEST_DB");
        if (!value || !*value) return out;
        const std::string path = value;
#endif
        out.wanted = true;
        if (!db::ReadServerSettings(path, &out.game, &out.accounts, &out.problem)) return out;
        if (!db::ServerSupported()) out.problem = "this build has no MariaDB";
        return out;
    }();
    return server;
}

// Takes every table and view out of a database of the tests. Only databases whose name starts with "mdmp_test".
inline bool Empty(const db::ServerSettings& settings, std::string* error) {
    if (settings.database.rfind("mdmp_test", 0) != 0) {
        *error = "the tests empty only databases whose name starts with mdmp_test, not " + settings.database;
        return false;
    }
    db::Database database;
    if (!database.OpenServer(settings, {}, error)) return false;
    const db::Result tables = database.Platform({"SHOW FULL TABLES", {}});
    if (!tables.ok) {
        *error = tables.error;
        return false;
    }
    database.Platform({"SET SESSION foreign_key_checks = 0", {}});
    for (const auto& row : tables.rows) {
        const bool view = row.size() > 1 && row[1].text == "VIEW";
        const db::Result dropped = database.Platform({std::string(view ? "DROP VIEW `" : "DROP TABLE `") + row[0].text + "`", {}});
        if (!dropped.ok) {
            *error = dropped.error;
            return false;
        }
    }
    return true;
}

// Both databases empty: a new world.
inline bool EmptyBoth(std::string* error) {
    return Empty(TestServer().game, error) && Empty(TestServer().accounts, error);
}

// The database the scripts write to, read beside a running server: the file `path`, or the tests' server.
inline bool OpenGame(db::Database& database, const std::string& path, std::string* error) {
    if (!TestServer().wanted) return database.Open(path, {}, error);
    db::ServerSettings settings = TestServer().game;
    settings.keptOut.clear();
    return database.OpenServer(settings, {}, error);
}

}  // namespace mdmp::testdb
