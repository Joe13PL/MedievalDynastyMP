// One SQLite connection: statements with parameters, transactions and migrations. Used by one thread at a time (the
// worker, server/db/worker.h).
//
// A sandboxed connection is one scripts write SQL for. It cannot leave its file (no ATTACH, no VACUUM INTO), cannot
// change how the database works (no PRAGMA), cannot open or close transactions (Batch does that), cannot touch the
// platform's own tables (names starting with "mdmp_"), and a statement that runs too long or gives too much is stopped.
#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct sqlite3;

namespace mdmp::db {

struct Value {
    enum class Type { Null, Integer, Real, Text };
    Type type = Type::Null;
    int64_t integer = 0;
    double real = 0;
    std::string text;  // any bytes
    Value() = default;
    static Value Of(int64_t v) {
        Value x;
        x.type = Type::Integer;
        x.integer = v;
        return x;
    }
    static Value Of(double v) {
        Value x;
        x.type = Type::Real;
        x.real = v;
        return x;
    }
    static Value Of(std::string v) {
        Value x;
        x.type = Type::Text;
        x.text = std::move(v);
        return x;
    }
};

struct Statement {
    std::string sql;
    std::vector<Value> parameters;  // as many as the statement has "?"
};

struct Result {
    bool ok = false;
    std::string error;
    bool constraint = false;  // the error is a broken constraint (a name that is there already)
    std::vector<std::string> columns;
    std::vector<std::vector<Value>> rows;
    int64_t changes = 0, lastId = 0;
};

struct Options {
    bool sandbox = false;
    int timeoutMs = 5000;                     // for one call of Run, Batch or Migrate
    size_t maxRows = 100000;
    size_t maxBytes = 16 * 1024 * 1024;       // of one result
};

class Database {
public:
    Database() = default;
    ~Database() { Close(); }
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    // A file (its folder is made) or ":memory:". Files use write-ahead logging, and a committed transaction is on disk:
    // it survives the process being killed and the power going out.
    bool Open(const std::string& path, const Options& options, std::string* error);
    void Close();
    bool IsOpen() const { return db_ != nullptr; }

    Result Run(const Statement& statement);  // exactly one statement
    // All of them in one transaction: any failure undoes everything. The result is that of the last one, with the
    // changes of all together.
    Result Batch(const std::vector<Statement>& statements);
    // Brings `owner`'s tables up to date: steps[i] is version i+1 and runs once, ever. A step may hold several
    // statements. Each step and the note that it ran are one transaction.
    Result Migrate(const std::string& owner, const std::vector<std::string>& steps) { return Migrate(owner, steps, false); }

    // ---- the platform's own tables (names starting with "mdmp_"), which a sandbox keeps from scripts ----
    Result Platform(const Statement& statement);  // exactly one statement of the platform's own
    Result MigratePlatform(const std::string& owner, const std::vector<std::string>& steps) { return Migrate(owner, steps, true); }
    // work() inside one transaction, which commits when it returns true and is undone otherwise (also when it throws).
    // Inside, Platform runs the platform's statements and Run a script's, in the sandbox. A statement that fails may
    // end the transaction (ON CONFLICT ROLLBACK): after one, work() must return false and run nothing more. The result
    // says whether it was committed.
    Result Transaction(const std::function<bool()>& work);

    // For the authorizer.
    bool Sandboxed() const { return options_.sandbox && !own_; }

private:
    Result Migrate(const std::string& owner, const std::vector<std::string>& steps, bool platform);
    Result Execute(const std::string& sql, const std::vector<Value>& parameters, const char** rest);
    bool Own(const char* sql, std::string* error);  // the platform's own statement, outside the sandbox
    void Rollback();
    void Arm();

    sqlite3* db_ = nullptr;
    Options options_;
    bool own_ = false;  // the platform is running its own SQL
    std::chrono::steady_clock::time_point deadline_;
    static int Progress(void* self);
};

}  // namespace mdmp::db
