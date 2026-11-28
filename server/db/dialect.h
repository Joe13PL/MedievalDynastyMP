// SQL for MariaDB and MySQL. The platform and the scripts write SQL the way SQLite takes it, in the common part of the
// two (docs/database.md); this turns a statement into what the other server takes, and says whether a script may run it
// there. SQLite itself gets every statement as it is written.
//
// The result is put together again from the very tokens that were looked at, without comments: the server never gets
// anything the look did not see (a comment it would run, or one only SQLite takes for a comment).
#pragma once
#include <string>
#include <vector>

namespace mdmp::db::dialect {

struct Translated {
    bool ok = false;
    std::string error;
    std::string sql;     // one statement, without a ";" at its end; empty: there was only a comment
    std::string table;   // what it writes to ("insert into T", "update T", "delete from T"), for the words of an error
    bool schema = false; // it changes tables (create, alter, drop): MariaDB commits whatever came before it at once
};

// One statement. More than one is an error.
Translated Translate(const std::string& sql);

// The statements of a text that may hold several (a step of a migration), without the empty ones. False, with why, for
// a text that cannot be read.
bool Split(const std::string& sql, std::vector<std::string>* statements, std::string* error);

// Why a script's statement is not run on such a server, or "" when it is. The database's own rights keep a script in its
// database; this keeps it from the platform's tables (names starting with "mdmp_") and from what reaches out of the
// database: files, other schemas, the server's settings and locks, anything but tables, indexes and views.
std::string Forbidden(const std::string& sql);

}  // namespace mdmp::db::dialect
