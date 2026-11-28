// Accounts, bans and permissions: the part of the platform's data no script gets at. It has a database of its own
// (scripts write SQL for another one), and passwords never leave this file's reach.
//
// Hashing and writing happen on a thread of their own; answers come back inside Poll, on the server's thread. Bans and
// the permissions of groups are kept in memory too, so asking about them costs nothing.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../db/database.h"
#include "../db/worker.h"

namespace mdmp::core {

constexpr size_t kMinAccountName = 3, kMaxAccountName = 24, kMaxPassword = 128;

bool IsAccountName(const std::string& name);  // 3..24 of A-Z a-z 0-9 _ -
bool IsGroupName(const std::string& name);    // 1..64 of a-z 0-9 _ . -
// A permission is a name like "admin.kick"; a group may also be given "admin.*" (all below) or "*" (everything).
bool IsPermission(const std::string& name);
std::string Key(std::string name);  // account names ignore case

struct Ban {
    std::string account;  // a Key(), or empty
    std::string address;  // an IP address, or empty
    std::string reason, author;
    int64_t created = 0;
    int64_t until = 0;  // seconds since 1970; 0 = for ever
    bool Active(int64_t now) const { return !until || until > now; }
};

enum class AuthCode { Ok, WrongCredentials, NameTaken, Failed };

struct Account {
    int64_t id = 0;
    std::string name;  // as it was registered
    std::vector<std::string> groups;
};

struct AuthResult {
    AuthCode code = AuthCode::Failed;
    Account account;
};

class Accounts {
public:
    using AuthDone = std::function<void(const AuthResult&)>;
    // ok: the account is there and was changed; its groups now.
    using GroupDone = std::function<void(bool ok, const std::string& name, const std::vector<std::string>& groups, const std::string& why)>;

    ~Accounts();
    // Opens or creates the database and brings its tables up to date.
    bool Open(const std::string& path, std::string* error);
    bool Open(const db::ServerSettings& server, std::string* error);  // on a MariaDB or MySQL server

    // The password is wiped as soon as it has been used. Names and passwords must have been checked by the caller.
    void Register(const std::string& name, std::string password, AuthDone done);
    void Login(const std::string& name, std::string password, AuthDone done);
    void Poll();
    size_t Pending() const { return worker_ ? worker_->Pending() : 0; }

    // ---- bans ----
    const Ban* AccountBan(const std::string& name, int64_t now) const;
    const Ban* AddressBan(const std::string& address, int64_t now) const;
    void AddBan(Ban ban);
    size_t RemoveBans(const std::string& accountOrAddress);  // how many there were
    std::vector<Ban> Bans(int64_t now) const;               // the active ones

    // ---- groups and permissions ----
    void ChangeGroup(const std::string& account, const std::string& group, bool add, GroupDone done);
    void SetPermission(const std::string& group, const std::string& permission, bool allowed);
    std::vector<std::string> Permissions(const std::string& group) const;
    // Does one of these groups (or "everyone", which every account is in) hold the permission?
    bool Allows(const std::vector<std::string>& groups, const std::string& permission) const;

private:
    bool Load(std::string* error);  // once the database is open: its tables, bans and permissions
    void Write(const std::string& sql, std::vector<db::Value> parameters);

    db::Database database_;  // after Open only the worker's thread touches it
    std::vector<Ban> bans_;
    std::map<std::string, std::set<std::string>> permissions_;
    std::function<void(const std::string&)> log_;
    std::unique_ptr<db::Worker> worker_;  // last: it stops, finishing its work, before the database closes
};

}  // namespace mdmp::core
