// A connection to a MariaDB (or MySQL) server through MariaDB Connector/C, used by Database (server/db/database.h) in
// place of SQLite. Statements come in the platform's way of writing SQL and are translated (server/db/dialect.h); every
// one goes as a prepared statement, one at a time. A lost connection is made anew only before the next transaction or
// statement, and nothing is ever sent a second time: what was lost with it may or may not have happened.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "database.h"

struct st_mysql;

namespace mdmp::db {

class MariaDb {
public:
    // False, with why, when there is no connection that may be used: no TLS where it is asked for, a database that
    // compares text without regard to capitals, and for a script's connection a user that reaches further than its own
    // database (settings.keptOut).
    bool Connect(const ServerSettings& settings, const Options& options, std::string* error);
    ~MariaDb();

    // One statement. script: it is a script's, so it is checked first (dialect::Forbidden).
    Result Execute(const std::string& sql, const std::vector<Value>& parameters, bool script);
    Result Begin();
    Result Commit();
    void Rollback();
    // As Database::Migrate. A step that changes tables cannot be one transaction there: how far it got is written down
    // after each of its statements.
    Result Migrate(const std::string& owner, const std::vector<std::string>& steps, bool script);

private:
    bool Open(std::string* error);
    void Close();
    bool Query(const std::string& sql, std::string* error);  // the platform's own, with no parameters
    // the first column of what such a question about the server itself gives (not translated)
    bool Ask(const std::string& sql, std::vector<std::string>* rows, std::string* error);
    bool Ready(std::string* error);                           // connected, or connected anew outside a transaction
    Result Failed(unsigned code, const std::string& message, const std::string& table);

    ServerSettings settings_;
    Options options_;
    st_mysql* mysql_ = nullptr;
    bool inTransaction_ = false;
    bool lost_ = false;
};

}  // namespace mdmp::db
