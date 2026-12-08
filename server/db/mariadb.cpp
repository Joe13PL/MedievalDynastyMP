#include "mariadb.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <mysql.h>
#include <errmsg.h>

#include "mariadb_library.h"  // on Linux: the system's library, loaded when it is first needed

#include <charconv>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>

#include "dialect.h"

namespace mdmp::db {

namespace {

// the server's error numbers that mean something to us (mysqld_error.h differs between the two servers)
constexpr unsigned kDuplicate = 1062, kDuplicateLong = 1586, kCheckMariaDb = 4025, kCheckMySql = 3819, kNotNull = 1048,
                   kForeignKeyParent = 1451, kForeignKeyChild = 1452, kTooLongMariaDb = 1969, kTooLongMySql = 3024,
                   kNoDatabaseAccess = 1044, kNoTableAccess = 1142, kNoColumnAccess = 1143, kNoSuchTable = 1146;

// Connector/C keeps data for every thread that uses it.
void ForThisThread() {
    static std::once_flag once;
    std::call_once(once, [] { mysql_library_init(0, nullptr, nullptr); });
    struct Thread {
        Thread() { mysql_thread_init(); }
        ~Thread() { mysql_thread_end(); }
    };
    static thread_local Thread thread;
    (void)thread;
}

bool Loopback(const std::string& host) { return host == "127.0.0.1" || host == "::1" || host == "localhost"; }

// where the server's own plugins for signing in lie: next to the program on Windows; on Linux the system's own
std::string PluginFolder() {
#ifndef _WIN32
    return {};
#else
    wchar_t program[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, program, MAX_PATH);
    const auto folder = std::filesystem::path(program).parent_path() / "mariadb-plugins";
    std::error_code ec;
    return std::filesystem::is_directory(folder, ec) ? folder.string() : std::string();
#endif
}

struct Statement_ {
    MYSQL_STMT* s;
    ~Statement_() {
        if (s) mysql_stmt_close(s);
    }
};

}  // namespace

MariaDb::~MariaDb() { Close(); }

void MariaDb::Close() {
    if (mysql_) {
        ForThisThread();
        mysql_close(mysql_);
    }
    mysql_ = nullptr;
    inTransaction_ = false;
}

bool MariaDb::Query(const std::string& sql, std::string* error) {
    if (mysql_real_query(mysql_, sql.c_str(), static_cast<unsigned long>(sql.size())) != 0) {
        if (error) *error = mysql_error(mysql_);
        return false;
    }
    if (MYSQL_RES* rows = mysql_store_result(mysql_)) mysql_free_result(rows);
    return true;
}

bool MariaDb::Ask(const std::string& sql, std::vector<std::string>* rows, std::string* error) {
    rows->clear();
    MYSQL_RES* result = nullptr;
    if (mysql_real_query(mysql_, sql.c_str(), static_cast<unsigned long>(sql.size())) == 0) result = mysql_store_result(mysql_);
    if (!result) {
        *error = mysql_error(mysql_);
        return false;
    }
    while (MYSQL_ROW row = mysql_fetch_row(result)) rows->emplace_back(row[0] ? row[0] : "");
    mysql_free_result(result);
    return true;
}

bool MariaDb::Open(std::string* error) {
    ForThisThread();
    Close();
    mysql_ = mysql_init(nullptr);
    if (!mysql_) {
        *error = "out of memory";
        return false;
    }
    const unsigned connectSeconds = 5, ioSeconds = 60;
    const my_bool no = 0, yes = 1;
    const unsigned noFiles = 0;
    mysql_optionsv(mysql_, MYSQL_OPT_CONNECT_TIMEOUT, &connectSeconds);
    mysql_optionsv(mysql_, MYSQL_OPT_READ_TIMEOUT, &ioSeconds);
    mysql_optionsv(mysql_, MYSQL_OPT_WRITE_TIMEOUT, &ioSeconds);
    mysql_optionsv(mysql_, MYSQL_SET_CHARSET_NAME, "utf8mb4");
    mysql_optionsv(mysql_, MYSQL_OPT_RECONNECT, &no);  // never on its own: a transaction would be cut in two
    mysql_optionsv(mysql_, MYSQL_OPT_LOCAL_INFILE, &noFiles);  // the server may not ask for files of ours
    const std::string plugins = PluginFolder();
    if (!plugins.empty()) mysql_optionsv(mysql_, MYSQL_PLUGIN_DIR, plugins.c_str());
    mysql_optionsv(mysql_, MYSQL_OPT_SSL_ENFORCE, settings_.verify ? &yes : &no);
    mysql_optionsv(mysql_, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, settings_.verify ? &yes : &no);
    if (!settings_.ca.empty()) mysql_optionsv(mysql_, MYSQL_OPT_SSL_CA, settings_.ca.c_str());
    // rows matched are counted, as SQLite counts them; one statement at a time (no CLIENT_MULTI_STATEMENTS)
    if (!mysql_real_connect(mysql_, settings_.host.c_str(), settings_.user.c_str(), settings_.password.c_str(),
                            settings_.database.c_str(), settings_.port, nullptr, CLIENT_FOUND_ROWS)) {
        *error = std::string("cannot connect to the database server: ") + mysql_error(mysql_);
        Close();
        return false;
    }
    if (settings_.verify && !mysql_get_ssl_cipher(mysql_)) {
        *error = "the connection to the database server is not encrypted";
        Close();
        return false;
    }
    // the way SQLite takes SQL: || joins text, "..." is a name, \ is an ordinary letter; and nothing is cut short quietly
    if (!Query("SET SESSION sql_mode = 'STRICT_ALL_TABLES,PIPES_AS_CONCAT,ANSI_QUOTES,NO_BACKSLASH_ESCAPES,"
               "ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION'",
               error) ||
        !Query("SET NAMES utf8mb4", error) || !Query("SET SESSION collation_connection = @@collation_database", error) ||
        !Query("SET SESSION default_storage_engine = InnoDB", error) || !Query("SET SESSION autocommit = 1", error)) {
        Close();
        return false;
    }
    // how long one statement may run: MariaDB's setting, or MySQL's (which stops only SELECTs)
    std::string ignored;
    const int ms = options_.timeoutMs;
    if (!Query("SET SESSION max_statement_time = " + std::to_string(ms / 1000) + "." + std::to_string(1000 + ms % 1000).substr(1),
               &ignored))
        Query("SET SESSION max_execution_time = " + std::to_string(ms), &ignored);
    lost_ = false;
    return true;
}

bool MariaDb::Connect(const ServerSettings& settings, const Options& options, std::string* error) {
    settings_ = settings;
    options_ = options;
#ifndef _WIN32
    if (!library::Load(error)) return false;
#endif
    if (!settings_.verify && !Loopback(settings_.host)) {
        *error = "without TLS only a server on this computer";
        return false;
    }
    if (!Open(error)) return false;
    auto refuse = [&](const std::string& why) {
        *error = why;
        Close();
        return false;
    };
    std::vector<std::string> collation;
    std::string asked;
    if (!Ask("SELECT @@collation_database", &collation, &asked) || collation.empty())
        return refuse("cannot read the database's collation: " + asked);
    const std::string& name = collation[0];
    if (name.size() < 4 || name.compare(name.size() - 4, 4, "_bin") != 0)
        return refuse("the database compares text without regard to capitals (collation " + name +
                      "): make it with CHARACTER SET utf8mb4 COLLATE utf8mb4_nopad_bin (docs/database.md)");
    if (options_.sandbox) {
        // a script's SQL is checked, but the database's rights are what keeps it in: they may reach no further
        std::vector<std::string> grants;
        if (!Ask("SHOW GRANTS", &grants, &asked)) return refuse("cannot read the user's rights: " + asked);
        for (const std::string& line : grants) {
            if (line.find(" ON *.* ") != std::string::npos && line.rfind("GRANT USAGE ON *.* ", 0) != 0)
                return refuse("the scripts' database user has rights on every database: give it rights on its own only");
        }
        if (!settings_.keptOut.empty()) {
            const std::string probe = "SELECT 1 FROM `" + settings_.keptOut + "`.`accounts` LIMIT 1";
            const bool read = mysql_real_query(mysql_, probe.c_str(), static_cast<unsigned long>(probe.size())) == 0;
            const unsigned code = read ? 0 : mysql_errno(mysql_);
            if (read)
                if (MYSQL_RES* rows = mysql_store_result(mysql_)) mysql_free_result(rows);
            if (read || code == kNoSuchTable)
                return refuse("the scripts' database user can see the accounts' database '" + settings_.keptOut +
                              "': give the two users each their own database only");
            if (code != kNoTableAccess && code != kNoDatabaseAccess && code != kNoColumnAccess)
                return refuse(std::string("cannot check that the accounts are out of reach: ") + mysql_error(mysql_));
        }
    }
    std::string why;
    if (!Query("CREATE TABLE IF NOT EXISTS mdmp_migrations(owner VARCHAR(190) PRIMARY KEY, version BIGINT NOT NULL, "
               "done BIGINT NOT NULL DEFAULT 0)",
               &why))
        return refuse(why);
    return true;
}

bool MariaDb::Ready(std::string* error) {
    if (mysql_ && !lost_) return true;
    if (inTransaction_) {
        *error = "the connection to the database server was lost";
        return false;
    }
    return Open(error);
}

Result MariaDb::Failed(unsigned code, const std::string& message, const std::string& table) {
    Result result;
    result.error = message;
    // the same words as SQLite's for what scripts look for
    switch (code) {
    case kDuplicate:
    case kDuplicateLong:
        result.constraint = true;
        result.error = "UNIQUE constraint failed: " + table + " (" + message + ")";
        break;
    case kCheckMariaDb:
    case kCheckMySql:
        result.constraint = true;
        result.error = "CHECK constraint failed: " + table + " (" + message + ")";
        break;
    case kNotNull:
        result.constraint = true;
        result.error = "NOT NULL constraint failed: " + table + " (" + message + ")";
        break;
    case kForeignKeyParent:
    case kForeignKeyChild:
        result.constraint = true;
        result.error = "FOREIGN KEY constraint failed (" + message + ")";
        break;
    case kTooLongMariaDb:
    case kTooLongMySql: result.error = "the statement ran too long and was stopped"; break;
    case kNoDatabaseAccess:
    case kNoTableAccess:
    case kNoColumnAccess: result.error = "not authorized: " + message; break;
    case CR_SERVER_GONE_ERROR:
    case CR_SERVER_LOST:
        lost_ = true;
        result.error = "the connection to the database server was lost (" + message + ")";
        break;
    default: break;
    }
    return result;
}

Result MariaDb::Execute(const std::string& sql, const std::vector<Value>& parameters, bool script) {
    Result result;
    auto fail = [&](const std::string& why) {
        result.ok = false;
        result.error = why;
        return result;
    };
    if (script) {
        const std::string why = dialect::Forbidden(sql);
        if (!why.empty()) return fail(why);
    }
    const dialect::Translated translated = dialect::Translate(sql);
    if (!translated.ok) return fail(translated.error);
    if (translated.sql.empty()) {
        result.ok = true;  // only a comment or nothing
        return result;
    }
    if (inTransaction_ && translated.schema)
        return fail("tables cannot be changed inside a transaction on this database (use dbMigrate)");
    std::string problem;
    if (!Ready(&problem)) return fail(problem);
    ForThisThread();

    Statement_ statement{mysql_stmt_init(mysql_)};
    MYSQL_STMT* s = statement.s;
    if (!s) return fail("out of memory");
    // a statement stopped while its rows were read is told of by the connection, not the statement
    auto failed = [&] {
        if (mysql_stmt_errno(s)) return Failed(mysql_stmt_errno(s), mysql_stmt_error(s), translated.table);
        const unsigned code = mysql_errno(mysql_);
        return Failed(code, code ? mysql_error(mysql_) : "the statement failed without saying why", translated.table);
    };
    if (mysql_stmt_prepare(s, translated.sql.c_str(), static_cast<unsigned long>(translated.sql.size())) != 0) return failed();
    const unsigned long wanted = mysql_stmt_param_count(s);
    if (parameters.size() != wanted)
        return fail("the statement has " + std::to_string(wanted) + " parameter(s), " + std::to_string(parameters.size()) +
                    " given");
    std::vector<MYSQL_BIND> in(parameters.size());
    std::vector<unsigned long> lengths(parameters.size());
    for (size_t i = 0; i < parameters.size(); i++) {
        const Value& v = parameters[i];
        MYSQL_BIND& bind = in[i];
        std::memset(&bind, 0, sizeof(bind));
        if (v.type == Value::Type::Null) {
            bind.buffer_type = MYSQL_TYPE_NULL;
        } else if (v.type == Value::Type::Integer) {
            bind.buffer_type = MYSQL_TYPE_LONGLONG;
            bind.buffer = const_cast<int64_t*>(&v.integer);
        } else if (v.type == Value::Type::Real) {
            bind.buffer_type = MYSQL_TYPE_DOUBLE;
            bind.buffer = const_cast<double*>(&v.real);
        } else {
            bind.buffer_type = MYSQL_TYPE_STRING;
            bind.buffer = const_cast<char*>(v.text.data());
            lengths[i] = static_cast<unsigned long>(v.text.size());
            bind.buffer_length = lengths[i];
            bind.length = &lengths[i];
        }
    }
    if (!in.empty() && mysql_stmt_bind_param(s, in.data()) != 0) return failed();
    if (mysql_stmt_execute(s) != 0) return failed();

    MYSQL_RES* meta = mysql_stmt_result_metadata(s);
    if (!meta) {
        const my_ulonglong changed = mysql_stmt_affected_rows(s);
        result.changes = changed == static_cast<my_ulonglong>(-1) ? 0 : static_cast<int64_t>(changed);
        result.lastId = static_cast<int64_t>(mysql_stmt_insert_id(s));
        result.ok = true;
        return result;
    }
    struct Free {
        MYSQL_RES* r;
        ~Free() { mysql_free_result(r); }
    } release{meta};
    const unsigned columns = mysql_num_fields(meta);
    const MYSQL_FIELD* fields = mysql_fetch_fields(meta);
    // each column as a number, or as bytes read once their length is known
    struct Column {
        enum class As { Integer, Real, Decimal, Bytes } as = As::Bytes;
        long long integer = 0;
        double real = 0;
        unsigned long length = 0;
        my_bool null = 0, cut = 0;
        bool unsignedValue = false;
    };
    std::vector<Column> column(columns);
    std::vector<MYSQL_BIND> out(columns);
    for (unsigned c = 0; c < columns; c++) {
        result.columns.emplace_back(fields[c].name ? fields[c].name : "");
        Column& one = column[c];
        MYSQL_BIND& bind = out[c];
        std::memset(&bind, 0, sizeof(bind));
        bind.length = &one.length;
        bind.is_null = &one.null;
        bind.error = &one.cut;
        switch (fields[c].type) {
        case MYSQL_TYPE_TINY:
        case MYSQL_TYPE_SHORT:
        case MYSQL_TYPE_INT24:
        case MYSQL_TYPE_LONG:
        case MYSQL_TYPE_LONGLONG:
        case MYSQL_TYPE_YEAR:
            one.as = Column::As::Integer;
            one.unsignedValue = (fields[c].flags & UNSIGNED_FLAG) != 0;
            bind.buffer_type = MYSQL_TYPE_LONGLONG;
            bind.buffer = &one.integer;
            bind.is_unsigned = one.unsignedValue;
            break;
        case MYSQL_TYPE_FLOAT:
        case MYSQL_TYPE_DOUBLE:
            one.as = Column::As::Real;
            bind.buffer_type = MYSQL_TYPE_DOUBLE;
            bind.buffer = &one.real;
            break;
        default:
            one.as = fields[c].type == MYSQL_TYPE_NEWDECIMAL || fields[c].type == MYSQL_TYPE_DECIMAL ? Column::As::Decimal
                                                                                                     : Column::As::Bytes;
            bind.buffer_type = MYSQL_TYPE_STRING;
            bind.buffer = nullptr;
            bind.buffer_length = 0;
            break;
        }
    }
    if (mysql_stmt_bind_result(s, out.data()) != 0) return failed();
    size_t bytes = 0;
    for (;;) {
        const int code = mysql_stmt_fetch(s);
        if (code == MYSQL_NO_DATA) break;
        if (code != 0 && code != MYSQL_DATA_TRUNCATED) return failed();
        if (result.rows.size() >= options_.maxRows) return fail("more than " + std::to_string(options_.maxRows) + " rows");
        std::vector<Value> row(columns);
        for (unsigned c = 0; c < columns; c++) {
            const Column& one = column[c];
            Value& v = row[c];
            bytes += 16;
            if (one.null) continue;
            if (one.as == Column::As::Integer) {
                if (one.unsignedValue && one.integer < 0) v = Value::Of(static_cast<double>(static_cast<unsigned long long>(one.integer)));
                else v = Value::Of(static_cast<int64_t>(one.integer));
            } else if (one.as == Column::As::Real) {
                v = Value::Of(one.real);
            } else {
                const unsigned long length = one.length;
                bytes += length;
                if (bytes > options_.maxBytes) return fail("the result is too large");
                std::string text(length, '\0');
                if (length) {
                    MYSQL_BIND whole;
                    std::memset(&whole, 0, sizeof(whole));
                    unsigned long got = 0;
                    whole.buffer_type = MYSQL_TYPE_STRING;
                    whole.buffer = text.data();
                    whole.buffer_length = length;
                    whole.length = &got;
                    if (mysql_stmt_fetch_column(s, &whole, c, 0) != 0) return failed();
                }
                if (one.as == Column::As::Bytes) {
                    v = Value::Of(std::move(text));
                } else {
                    // a sum of whole numbers comes as a decimal without places: an integer, as SQLite's
                    int64_t whole = 0;
                    const auto read = std::from_chars(text.data(), text.data() + text.size(), whole);
                    if (read.ec == std::errc() && read.ptr == text.data() + text.size()) v = Value::Of(whole);
                    else v = Value::Of(std::strtod(text.c_str(), nullptr));
                }
            }
        }
        if (bytes > options_.maxBytes) return fail("the result is too large");
        result.rows.push_back(std::move(row));
    }
    result.ok = true;
    return result;
}

Result MariaDb::Begin() {
    Result result;
    if (!Ready(&result.error)) return result;
    ForThisThread();
    if (mysql_real_query(mysql_, "START TRANSACTION", 17) != 0) return Failed(mysql_errno(mysql_), mysql_error(mysql_), {});
    inTransaction_ = true;
    result.ok = true;
    return result;
}

Result MariaDb::Commit() {
    Result result;
    ForThisThread();
    const bool done = mysql_ && !lost_ && mysql_real_query(mysql_, "COMMIT", 6) == 0;
    if (!done) {
        const unsigned code = mysql_ ? mysql_errno(mysql_) : 0;
        result = Failed(code, mysql_ ? mysql_error(mysql_) : "no connection", {});
        if (lost_) result.error = "the connection was lost while committing: the change may or may not be there";
        return result;
    }
    inTransaction_ = false;
    result.ok = true;
    return result;
}

void MariaDb::Rollback() {
    ForThisThread();
    // a connection that is gone takes its transaction with it
    if (mysql_ && !lost_ && mysql_real_query(mysql_, "ROLLBACK", 8) != 0) lost_ = true;
    inTransaction_ = false;
}

Result MariaDb::Migrate(const std::string& owner, const std::vector<std::string>& steps, bool script) {
    Result result;
    const Result known = Execute("SELECT version, done FROM mdmp_migrations WHERE owner = ?", {Value::Of(owner)}, false);
    if (!known.ok) return known;
    const int64_t version = known.rows.empty() ? 0 : known.rows[0][0].integer;
    int64_t done = known.rows.empty() ? 0 : known.rows[0][1].integer;
    if (version > static_cast<int64_t>(steps.size())) {
        result.error = "the database is at version " + std::to_string(version) + ", newer than the " + std::to_string(steps.size()) +
                       " step(s) given: an older version of the resource?";
        return result;
    }
    const auto note = [&](size_t newVersion, size_t newDone) {
        return Execute("INSERT INTO mdmp_migrations(owner, version, done) VALUES(?, ?, ?) "
                       "ON CONFLICT(owner) DO UPDATE SET version = excluded.version, done = excluded.done",
                       {Value::Of(owner), Value::Of(static_cast<int64_t>(newVersion)), Value::Of(static_cast<int64_t>(newDone))},
                       false);
    };
    for (size_t i = static_cast<size_t>(version); i < steps.size(); i++, done = 0) {
        const std::string step = "step " + std::to_string(i + 1) + ": ";
        std::vector<std::string> statements;
        std::string problem;
        if (!dialect::Split(steps[i], &statements, &problem)) {
            result.error = step + problem;
            return result;
        }
        bool schema = false;
        for (const std::string& one : statements) {
            const dialect::Translated translated = dialect::Translate(one);
            if (!translated.ok) {
                result.error = step + translated.error;
                return result;
            }
            schema = schema || translated.schema;
        }
        Result ran;
        ran.ok = true;
        if (!schema) {
            ran = Begin();
            if (ran.ok) {
                for (const std::string& one : statements)
                    if (!(ran = Execute(one, {}, script)).ok) break;
                if (ran.ok) ran = note(i + 1, 0);
                if (ran.ok) ran = Commit();
                if (!ran.ok) Rollback();
            }
        } else {
            // changes of tables are kept at once, one by one: where to go on is written after each of them
            for (size_t k = static_cast<size_t>(done); ran.ok && k < statements.size(); k++) {
                ran = Execute(statements[k], {}, script);
                if (ran.ok) ran = note(i, k + 1);
                else if (k) ran.error += " (the statements before it have run and stay)";
            }
            if (ran.ok) ran = note(i + 1, 0);
        }
        if (!ran.ok) {
            result.error = step + ran.error;
            return result;
        }
        result.changes++;  // steps that ran now
    }
    result.ok = true;
    return result;
}

}  // namespace mdmp::db
