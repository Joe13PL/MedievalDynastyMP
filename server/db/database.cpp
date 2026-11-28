#include "database.h"

#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "../../third_party/sqlite/sqlite3.h"
#ifdef MDMP_WITH_MARIADB
#include "mariadb.h"
#else
namespace mdmp::db {
class MariaDb {};  // never made: OpenServer says so
}  // namespace mdmp::db
#endif

namespace mdmp::db {

namespace {

bool OurName(const char* name) {
    if (!name) return false;
    const char* prefix = "mdmp_";
    for (; *prefix; prefix++, name++)
        if (std::tolower(static_cast<unsigned char>(*name)) != *prefix) return false;
    return true;
}

// What a script's statement may do. One thing is not seen here: the new name of ALTER TABLE ... RENAME TO. A script can
// give a table of its own a name starting with "mdmp_", which only takes the table from the script; the platform's
// tables are made before any script's SQL, so their names are taken.
int Authorize(void* user, int action, const char* first, const char* second, const char*, const char*) {
    if (!static_cast<const Database*>(user)->Sandboxed()) return SQLITE_OK;
    switch (action) {
    case SQLITE_ATTACH:
    case SQLITE_DETACH:
    case SQLITE_PRAGMA:
    case SQLITE_TRANSACTION:
    case SQLITE_SAVEPOINT:
    case SQLITE_CREATE_VTABLE:
    case SQLITE_DROP_VTABLE: return SQLITE_DENY;
    case SQLITE_FUNCTION: return second && std::strcmp(second, "load_extension") == 0 ? SQLITE_DENY : SQLITE_OK;
    case SQLITE_SELECT:
    case SQLITE_RECURSIVE: return SQLITE_OK;
    case SQLITE_READ:
    case SQLITE_INSERT:
    case SQLITE_UPDATE:
    case SQLITE_DELETE:
    case SQLITE_CREATE_TABLE:
    case SQLITE_DROP_TABLE:
    case SQLITE_CREATE_VIEW:
    case SQLITE_DROP_VIEW: return OurName(first) ? SQLITE_DENY : SQLITE_OK;
    default:
        // indexes, triggers and ALTER TABLE name the object and the table in one of the two
        return OurName(first) || OurName(second) ? SQLITE_DENY : SQLITE_OK;
    }
}

bool OnlySpace(const char* text) {
    while (*text) {
        if (std::isspace(static_cast<unsigned char>(*text)) || *text == ';') {
            text++;
        } else if (text[0] == '-' && text[1] == '-') {
            while (*text && *text != '\n') text++;
        } else if (text[0] == '/' && text[1] == '*') {
            const char* end = std::strstr(text + 2, "*/");
            if (!end) return true;
            text = end + 2;
        } else {
            return false;
        }
    }
    return true;
}

// a name of a database or a user, which goes into a statement or a connection as it is
bool PlainName(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (const char c : name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') return false;
    return true;
}

}  // namespace

bool ServerSupported() {
#ifdef MDMP_WITH_MARIADB
    return true;
#else
    return false;
#endif
}

bool ReadServerSettings(const std::string& path, ServerSettings* game, ServerSettings* accounts, std::string* error) {
    std::ifstream file(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    if (!file) {
        *error = "cannot read " + path;
        return false;
    }
    ServerSettings both;
    *game = ServerSettings{};
    *accounts = ServerSettings{};
    std::string line;
    for (int number = 1; std::getline(file, line); number++) {
        if (number == 1 && line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        const size_t from = line.find_first_not_of(" \t");
        if (from == std::string::npos || line[from] == '#') continue;
        const size_t space = line.find_first_of(" \t", from);
        const std::string key = line.substr(from, space == std::string::npos ? space : space - from);
        const size_t start = space == std::string::npos ? std::string::npos : line.find_first_not_of(" \t", space);
        const std::string value = start == std::string::npos ? std::string() : line.substr(start);
        auto bad = [&](const std::string& why) {
            *error = path + ", line " + std::to_string(number) + ": " + why;  // never the line: it may hold a password
            return false;
        };
        if (key == "host" && !value.empty()) {
            both.host = value;
        } else if (key == "port") {
            const unsigned long port = std::strtoul(value.c_str(), nullptr, 10);
            if (port < 1 || port > 65535) return bad("port is from 1 to 65535");
            both.port = static_cast<uint16_t>(port);
        } else if (key == "tls") {
            if (value != "verify" && value != "off") return bad("tls is verify or off");
            both.verify = value == "verify";
        } else if (key == "ca") {
            both.ca = value;
        } else if (key == "game_database") {
            game->database = value;
        } else if (key == "game_user") {
            game->user = value;
        } else if (key == "game_password") {
            game->password = value;
        } else if (key == "accounts_database") {
            accounts->database = value;
        } else if (key == "accounts_user") {
            accounts->user = value;
        } else if (key == "accounts_password") {
            accounts->password = value;
        } else {
            return bad("there is no setting '" + key.substr(0, 32) + "'");
        }
    }
    for (ServerSettings* one : {game, accounts}) {
        one->host = both.host;
        one->port = both.port;
        one->verify = both.verify;
        one->ca = both.ca;
        if (!PlainName(one->database) || !PlainName(one->user)) {
            *error = path + ": game_database, game_user, accounts_database and accounts_user are needed (letters, digits, _)";
            return false;
        }
    }
    if (game->database == accounts->database || game->user == accounts->user) {
        *error = path + ": the accounts need a database and a user of their own, or scripts could read them";
        return false;
    }
    game->keptOut = accounts->database;
    return true;
}

Database::Database() = default;
Database::~Database() { Close(); }

bool Database::OpenServer(const ServerSettings& settings, const Options& options, std::string* error) {
    Close();
    options_ = options;
#ifdef MDMP_WITH_MARIADB
    auto server = std::make_unique<MariaDb>();
    std::string why;
    if (!server->Connect(settings, options, &why)) {
        if (error) *error = why;
        return false;
    }
    server_ = std::move(server);
    return true;
#else
    (void)settings;
    if (error) *error = "this program was built without MariaDB: build it where MariaDB Connector/C is (docs/database.md)";
    return false;
#endif
}

int Database::Progress(void* self) {
    return std::chrono::steady_clock::now() > static_cast<Database*>(self)->deadline_ ? 1 : 0;
}

void Database::Arm() { deadline_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(options_.timeoutMs); }

bool Database::Open(const std::string& path, const Options& options, std::string* error) {
    Close();
    options_ = options;
    if (path != ":memory:") {
        std::error_code ec;
        const auto folder = std::filesystem::path(path).parent_path();
        if (!folder.empty()) std::filesystem::create_directories(folder, ec);
    }
    if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK) {
        if (error) *error = db_ ? sqlite3_errmsg(db_) : "out of memory";
        Close();
        return false;
    }
    sqlite3_busy_timeout(db_, 3000);
    sqlite3_db_config(db_, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
    own_ = true;
    std::string why;
    const bool ready = (path == ":memory:" || Own("PRAGMA journal_mode=WAL", &why)) && Own("PRAGMA synchronous=FULL", &why) &&
                       Own("PRAGMA foreign_keys=ON", &why) &&
                       Own("CREATE TABLE IF NOT EXISTS mdmp_migrations(owner TEXT PRIMARY KEY, version INTEGER NOT NULL)", &why);
    own_ = false;
    if (!ready) {
        if (error) *error = why;
        Close();
        return false;
    }
    if (options_.sandbox) {
        sqlite3_limit(db_, SQLITE_LIMIT_ATTACHED, 0);
        sqlite3_limit(db_, SQLITE_LIMIT_SQL_LENGTH, 100000);
        sqlite3_limit(db_, SQLITE_LIMIT_LENGTH, 16 * 1024 * 1024);
        sqlite3_limit(db_, SQLITE_LIMIT_COLUMN, 200);
        sqlite3_limit(db_, SQLITE_LIMIT_EXPR_DEPTH, 100);
        sqlite3_limit(db_, SQLITE_LIMIT_COMPOUND_SELECT, 50);
        sqlite3_limit(db_, SQLITE_LIMIT_TRIGGER_DEPTH, 10);
        sqlite3_limit(db_, SQLITE_LIMIT_VARIABLE_NUMBER, 999);
        sqlite3_set_authorizer(db_, Authorize, this);
    }
    sqlite3_progress_handler(db_, 1000, Progress, this);
    return true;
}

void Database::Close() {
    server_.reset();
    if (db_) sqlite3_close_v2(db_);
    db_ = nullptr;
}

Result Database::Execute(const std::string& sql, const std::vector<Value>& parameters, const char** rest) {
    Result result;
    auto fail = [&](const std::string& why) {
        result.ok = false;
        result.error = why;
        return result;
    };
    if (!db_) return fail("the database is not open");
    sqlite3_stmt* statement = nullptr;
    const char* tail = nullptr;
    int code = sqlite3_prepare_v2(db_, sql.c_str(), static_cast<int>(sql.size()) + 1, &statement, &tail);
    if (rest) *rest = tail;
    if (code != SQLITE_OK) return fail(sqlite3_errmsg(db_));
    struct Finalize {
        sqlite3_stmt* s;
        ~Finalize() { sqlite3_finalize(s); }
    } finalize{statement};
    if (!statement) {
        result.ok = true;  // only a comment or nothing
        return result;
    }
    if (!rest && tail && !OnlySpace(tail)) return fail("one statement at a time");
    const int wanted = sqlite3_bind_parameter_count(statement);
    if (static_cast<int>(parameters.size()) != wanted)
        return fail("the statement has " + std::to_string(wanted) + " parameter(s), " + std::to_string(parameters.size()) + " given");
    for (int i = 0; i < wanted; i++) {
        const Value& v = parameters[static_cast<size_t>(i)];
        if (v.type == Value::Type::Null) code = sqlite3_bind_null(statement, i + 1);
        else if (v.type == Value::Type::Integer) code = sqlite3_bind_int64(statement, i + 1, v.integer);
        else if (v.type == Value::Type::Real) code = sqlite3_bind_double(statement, i + 1, v.real);
        else code = sqlite3_bind_text64(statement, i + 1, v.text.data(), v.text.size(), SQLITE_TRANSIENT, SQLITE_UTF8);
        if (code != SQLITE_OK) return fail(sqlite3_errmsg(db_));
    }
    const int columns = sqlite3_column_count(statement);
    for (int c = 0; c < columns; c++) {
        const char* name = sqlite3_column_name(statement, c);
        result.columns.emplace_back(name ? name : "");
    }
    const int changesBefore = sqlite3_total_changes(db_);
    size_t bytes = 0;
    while ((code = sqlite3_step(statement)) == SQLITE_ROW) {
        if (result.rows.size() >= options_.maxRows) return fail("more than " + std::to_string(options_.maxRows) + " rows");
        std::vector<Value> row(static_cast<size_t>(columns));
        for (int c = 0; c < columns; c++) {
            Value& v = row[static_cast<size_t>(c)];
            const int type = sqlite3_column_type(statement, c);
            if (type == SQLITE_INTEGER) v = Value::Of(static_cast<int64_t>(sqlite3_column_int64(statement, c)));
            else if (type == SQLITE_FLOAT) v = Value::Of(sqlite3_column_double(statement, c));
            else if (type == SQLITE_TEXT || type == SQLITE_BLOB) {
                const void* data = type == SQLITE_TEXT ? static_cast<const void*>(sqlite3_column_text(statement, c))
                                                       : sqlite3_column_blob(statement, c);
                const int size = sqlite3_column_bytes(statement, c);
                v = Value::Of(data ? std::string(static_cast<const char*>(data), static_cast<size_t>(size)) : std::string());
                bytes += static_cast<size_t>(size);
            }
            bytes += 16;
        }
        if (bytes > options_.maxBytes) return fail("the result is too large");
        result.rows.push_back(std::move(row));
    }
    if (code != SQLITE_DONE) {
        result.constraint = (code & 0xFF) == SQLITE_CONSTRAINT;
        return fail(code == SQLITE_INTERRUPT ? "the statement ran too long and was stopped" : sqlite3_errmsg(db_));
    }
    result.changes = sqlite3_total_changes(db_) != changesBefore ? sqlite3_changes(db_) : 0;
    result.lastId = sqlite3_last_insert_rowid(db_);
    result.ok = true;
    return result;
}

bool Database::Own(const char* sql, std::string* error) {
    const bool before = own_;
    own_ = true;
    const Result result = Execute(sql, {}, nullptr);
    own_ = before;
    if (!result.ok && error) *error = result.error;
    return result.ok;
}

Result Database::Run(const Statement& statement) {
#ifdef MDMP_WITH_MARIADB
    if (server_) return server_->Execute(statement.sql, statement.parameters, Sandboxed());
#endif
    Arm();
    return Execute(statement.sql, statement.parameters, nullptr);
}

Result Database::Platform(const Statement& statement) {
#ifdef MDMP_WITH_MARIADB
    if (server_) return server_->Execute(statement.sql, statement.parameters, false);
#endif
    Arm();
    const bool before = own_;
    own_ = true;
    const Result result = Execute(statement.sql, statement.parameters, nullptr);
    own_ = before;
    return result;
}

void Database::Rollback() {
    deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    std::string ignored;  // there may be nothing left to undo: some failures end the transaction themselves
    Own("ROLLBACK", &ignored);
}

Result Database::Transaction(const std::function<bool()>& work) {
    Result result;
#ifdef MDMP_WITH_MARIADB
    if (server_) {
        result = server_->Begin();
        if (!result.ok) return result;
        try {
            result.ok = work();
        } catch (...) {
            server_->Rollback();
            throw;
        }
        if (result.ok) result = server_->Commit();
        if (!result.ok) server_->Rollback();
        return result;
    }
#endif
    Arm();
    if (!Own("BEGIN IMMEDIATE", &result.error)) return result;
    try {
        result.ok = work();
    } catch (...) {
        Rollback();
        throw;
    }
    if (result.ok) {
        deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(30);  // the commit must not be cut short
        if (!Own("COMMIT", &result.error)) result.ok = false;
    }
    if (!result.ok) Rollback();
    return result;
}

Result Database::Batch(const std::vector<Statement>& statements) {
    Result result;
#ifdef MDMP_WITH_MARIADB
    if (server_) {
        result = server_->Begin();
        if (!result.ok) return result;
        int64_t changes = 0;
        for (size_t i = 0; i < statements.size(); i++) {
            result = server_->Execute(statements[i].sql, statements[i].parameters, Sandboxed());
            if (!result.ok) {
                result.error = "statement " + std::to_string(i + 1) + ": " + result.error;
                break;
            }
            changes += result.changes;
        }
        if (result.ok) {
            const Result committed = server_->Commit();
            if (!committed.ok) result = committed;
        }
        if (!result.ok) server_->Rollback();
        else result.changes = changes;
        return result;
    }
#endif
    Arm();
    if (!Own("BEGIN IMMEDIATE", &result.error)) return result;
    int64_t changes = 0;
    result.ok = true;
    for (size_t i = 0; i < statements.size(); i++) {
        result = Execute(statements[i].sql, statements[i].parameters, nullptr);
        if (!result.ok) {
            result.error = "statement " + std::to_string(i + 1) + ": " + result.error;
            break;
        }
        changes += result.changes;
    }
    if (result.ok) {
        deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(30);  // the commit must not be cut short
        if (!Own("COMMIT", &result.error)) result.ok = false;
    }
    if (!result.ok) {
        Rollback();
        return result;
    }
    result.changes = changes;
    return result;
}

Result Database::Migrate(const std::string& owner, const std::vector<std::string>& steps, bool platform) {
    Result result;
#ifdef MDMP_WITH_MARIADB
    if (server_) return server_->Migrate(owner, steps, options_.sandbox && !platform);
#endif
    Arm();
    own_ = true;
    const Result known = Execute("SELECT version FROM mdmp_migrations WHERE owner = ?", {Value::Of(owner)}, nullptr);
    own_ = false;
    if (!known.ok) return known;
    int64_t version = known.rows.empty() ? 0 : known.rows[0][0].integer;
    if (version > static_cast<int64_t>(steps.size())) {
        result.error = "the database is at version " + std::to_string(version) + ", newer than the " + std::to_string(steps.size()) +
                       " step(s) given: an older version of the resource?";
        return result;
    }
    for (size_t i = static_cast<size_t>(version); i < steps.size(); i++) {
        Arm();
        if (!Own("BEGIN IMMEDIATE", &result.error)) return result;
        const char* at = steps[i].c_str();
        Result done;
        done.ok = true;
        while (done.ok && !OnlySpace(at)) {
            const std::string one(at);
            const char* rest = nullptr;
            own_ = platform;
            done = Execute(one, {}, &rest);
            own_ = false;
            if (done.ok) at += rest - one.c_str();
        }
        if (done.ok) {
            own_ = true;
            done = Execute("INSERT INTO mdmp_migrations(owner, version) VALUES(?, ?) "
                           "ON CONFLICT(owner) DO UPDATE SET version = excluded.version",
                           {Value::Of(owner), Value::Of(static_cast<int64_t>(i + 1))}, nullptr);
            own_ = false;
        }
        if (done.ok && !Own("COMMIT", &done.error)) done.ok = false;
        if (!done.ok) {
            Rollback();
            result.error = "step " + std::to_string(i + 1) + ": " + done.error;
            return result;
        }
        result.changes++;  // steps that ran now
    }
    result.ok = true;
    return result;
}

}  // namespace mdmp::db
