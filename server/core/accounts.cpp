#include "accounts.h"

#include <algorithm>
#include <ctime>

#include "passwords.h"

namespace mdmp::core {

namespace {
using db::Value;

// Written so that SQLite and MariaDB take it alike (docs/database.md).
const char* const kTables = R"SQL(
CREATE TABLE accounts(
    id INTEGER PRIMARY KEY,
    name VARCHAR(64) NOT NULL,
    `key` VARCHAR(64) NOT NULL UNIQUE,
    password TEXT NOT NULL,
    created INTEGER NOT NULL,
    last_login INTEGER);
CREATE TABLE account_groups(
    account INTEGER NOT NULL,
    grp VARCHAR(64) NOT NULL,
    PRIMARY KEY(account, grp),
    FOREIGN KEY(account) REFERENCES accounts(id) ON DELETE CASCADE);
CREATE TABLE group_permissions(
    grp VARCHAR(64) NOT NULL,
    permission VARCHAR(80) NOT NULL,
    PRIMARY KEY(grp, permission));
CREATE TABLE bans(
    id INTEGER PRIMARY KEY,
    account TEXT NOT NULL,
    address TEXT NOT NULL,
    reason TEXT NOT NULL,
    author TEXT NOT NULL,
    created INTEGER NOT NULL,
    `until` INTEGER NOT NULL);
)SQL";

Value Int(int64_t v) { return Value::Of(v); }
Value Str(std::string v) { return Value::Of(std::move(v)); }

bool Only(const std::string& text, const char* allowed) { return text.find_first_not_of(allowed) == std::string::npos; }

std::vector<std::string> GroupsOf(db::Database& database, int64_t account) {
    std::vector<std::string> groups;
    const db::Result result = database.Run({"SELECT grp FROM account_groups WHERE account = ? ORDER BY grp", {Int(account)}});
    for (const auto& row : result.rows) groups.push_back(row[0].text);
    return groups;
}

// A password checked for an account that does not exist takes as long as any other: the time must not tell which
// names are registered.
const std::string& DecoyHash() {
    static const std::string hash = [] {
        std::string out;
        HashPassword("nobody has this password", &out);
        return out;
    }();
    return hash;
}

}  // namespace

bool IsAccountName(const std::string& name) {
    return name.size() >= kMinAccountName && name.size() <= kMaxAccountName &&
           Only(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-");
}
bool IsGroupName(const std::string& name) {
    return !name.empty() && name.size() <= 64 && Only(name, "abcdefghijklmnopqrstuvwxyz0123456789_.-");
}
bool IsPermission(const std::string& name) {
    if (name == "*") return true;
    const bool wildcard = name.size() > 2 && name.compare(name.size() - 2, 2, ".*") == 0;
    return IsGroupName(wildcard ? name.substr(0, name.size() - 2) : name);
}
std::string Key(std::string name) {
    for (char& c : name)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return name;
}

Accounts::~Accounts() {
    worker_.reset();  // finishes what was asked to be written
}

bool Accounts::Open(const std::string& path, std::string* error) {
    worker_.reset();
    db::Options options;
    options.timeoutMs = 10000;
    if (!database_.Open(path, options, error)) return false;
    return Load(error);
}

bool Accounts::Open(const db::ServerSettings& server, std::string* error) {
    worker_.reset();
    db::Options options;
    options.timeoutMs = 10000;
    if (!database_.OpenServer(server, options, error)) return false;
    return Load(error);
}

bool Accounts::Load(std::string* error) {
    const db::Result migrated = database_.Migrate("core", {kTables});
    if (!migrated.ok) {
        if (error) *error = migrated.error;
        return false;
    }
    const db::Result bans =
        database_.Run({"SELECT account, address, reason, author, created, `until` FROM bans WHERE `until` = 0 OR `until` > ?",
                       {Int(static_cast<int64_t>(std::time(nullptr)))}});
    const db::Result permissions = database_.Run({"SELECT grp, permission FROM group_permissions", {}});
    if (!bans.ok || !permissions.ok) {
        if (error) *error = bans.ok ? permissions.error : bans.error;
        return false;
    }
    bans_.clear();
    for (const auto& row : bans.rows) bans_.push_back({row[0].text, row[1].text, row[2].text, row[3].text, row[4].integer, row[5].integer});
    permissions_.clear();
    for (const auto& row : permissions.rows) permissions_[row[0].text].insert(row[1].text);
    worker_ = std::make_unique<db::Worker>();
    return true;
}

void Accounts::Poll() {
    if (worker_) worker_->Poll();
}

void Accounts::Register(const std::string& name, std::string password, AuthDone done) {
    // the job must be copyable; the one copy of the password is wiped when it has run
    auto secret = std::make_shared<std::string>(std::move(password));
    worker_->Post([this, name, secret, done]() -> db::Worker::Done {
        AuthResult result;
        const db::Result taken = database_.Run({"SELECT 1 FROM accounts WHERE `key` = ?", {Str(Key(name))}});
        std::string hash;
        if (!taken.ok) {
            result.code = AuthCode::Failed;
        } else if (!taken.rows.empty()) {
            result.code = AuthCode::NameTaken;
        } else if (HashPassword(*secret, &hash)) {
            const int64_t now = static_cast<int64_t>(std::time(nullptr));
            const db::Result added = database_.Run({"INSERT INTO accounts(name, `key`, password, created, last_login) VALUES(?, ?, ?, ?, ?)",
                                                    {Str(name), Str(Key(name)), Str(hash), Int(now), Int(now)}});
            if (added.ok) {
                result.code = AuthCode::Ok;
                result.account = {added.lastId, name, {}};
            } else {
                result.code = added.constraint ? AuthCode::NameTaken : AuthCode::Failed;
            }
        }
        Wipe(*secret);
        return [done, result] { done(result); };
    });
}

void Accounts::Login(const std::string& name, std::string password, AuthDone done) {
    auto secret = std::make_shared<std::string>(std::move(password));
    worker_->Post([this, name, secret, done]() -> db::Worker::Done {
        AuthResult result;
        const db::Result found = database_.Run({"SELECT id, name, password FROM accounts WHERE `key` = ?", {Str(Key(name))}});
        if (!found.ok) {
            result.code = AuthCode::Failed;
        } else if (found.rows.empty()) {
            VerifyPassword(DecoyHash(), *secret);
            result.code = AuthCode::WrongCredentials;
        } else if (!VerifyPassword(found.rows[0][2].text, *secret)) {
            result.code = AuthCode::WrongCredentials;
        } else {
            const int64_t id = found.rows[0][0].integer;
            std::string hash;
            if (NeedsRehash(found.rows[0][2].text) && HashPassword(*secret, &hash))
                database_.Run({"UPDATE accounts SET password = ? WHERE id = ?", {Str(hash), Int(id)}});
            database_.Run({"UPDATE accounts SET last_login = ? WHERE id = ?", {Int(static_cast<int64_t>(std::time(nullptr))), Int(id)}});
            result.code = AuthCode::Ok;
            result.account = {id, found.rows[0][1].text, GroupsOf(database_, id)};
        }
        Wipe(*secret);
        return [done, result] { done(result); };
    });
}

void Accounts::Write(const std::string& sql, std::vector<Value> parameters) {
    worker_->Post([this, sql, parameters = std::move(parameters)]() -> db::Worker::Done {
        database_.Run({sql, parameters});
        return {};
    });
}

// ---- bans ----

const Ban* Accounts::AccountBan(const std::string& name, int64_t now) const {
    const std::string key = Key(name);
    for (const Ban& ban : bans_)
        if (!ban.account.empty() && ban.account == key && ban.Active(now)) return &ban;
    return nullptr;
}
const Ban* Accounts::AddressBan(const std::string& address, int64_t now) const {
    for (const Ban& ban : bans_)
        if (!ban.address.empty() && ban.address == address && ban.Active(now)) return &ban;
    return nullptr;
}
void Accounts::AddBan(Ban ban) {
    ban.account = Key(ban.account);
    if (ban.account.empty() && ban.address.empty()) return;
    bans_.push_back(ban);
    Write("INSERT INTO bans(account, address, reason, author, created, `until`) VALUES(?, ?, ?, ?, ?, ?)",
          {Str(ban.account), Str(ban.address), Str(ban.reason), Str(ban.author), Int(ban.created), Int(ban.until)});
}
size_t Accounts::RemoveBans(const std::string& target) {
    const std::string key = Key(target);
    const size_t before = bans_.size();
    bans_.erase(std::remove_if(bans_.begin(), bans_.end(), [&](const Ban& b) { return b.account == key || b.address == target; }),
                bans_.end());
    Write("DELETE FROM bans WHERE (account <> '' AND account = ?) OR (address <> '' AND address = ?)", {Str(key), Str(target)});
    return before - bans_.size();
}
std::vector<Ban> Accounts::Bans(int64_t now) const {
    std::vector<Ban> active;
    for (const Ban& ban : bans_)
        if (ban.Active(now)) active.push_back(ban);
    return active;
}

// ---- groups and permissions ----

void Accounts::ChangeGroup(const std::string& account, const std::string& group, bool add, GroupDone done) {
    worker_->Post([this, account, group, add, done]() -> db::Worker::Done {
        bool ok = false;
        std::string name = account, why;
        std::vector<std::string> groups;
        const db::Result found = database_.Run({"SELECT id, name FROM accounts WHERE `key` = ?", {Str(Key(account))}});
        if (!found.ok) {
            why = found.error;
        } else if (found.rows.empty()) {
            why = "there is no account '" + account + "'";
        } else {
            const int64_t id = found.rows[0][0].integer;
            name = found.rows[0][1].text;
            const db::Result changed =
                database_.Run({add ? "INSERT OR IGNORE INTO account_groups(account, grp) VALUES(?, ?)"
                                   : "DELETE FROM account_groups WHERE account = ? AND grp = ?",
                               {Int(id), Str(group)}});
            ok = changed.ok;
            why = changed.error;
            groups = GroupsOf(database_, id);
        }
        return [done, ok, name, groups, why] {
            if (done) done(ok, name, groups, why);
        };
    });
}

void Accounts::SetPermission(const std::string& group, const std::string& permission, bool allowed) {
    if (allowed) {
        permissions_[group].insert(permission);
        Write("INSERT OR IGNORE INTO group_permissions(grp, permission) VALUES(?, ?)", {Str(group), Str(permission)});
    } else {
        const auto found = permissions_.find(group);
        if (found != permissions_.end()) found->second.erase(permission);
        Write("DELETE FROM group_permissions WHERE grp = ? AND permission = ?", {Str(group), Str(permission)});
    }
}

std::vector<std::string> Accounts::Permissions(const std::string& group) const {
    const auto found = permissions_.find(group);
    return found == permissions_.end() ? std::vector<std::string>{} : std::vector<std::string>(found->second.begin(), found->second.end());
}

bool Accounts::Allows(const std::vector<std::string>& groups, const std::string& permission) const {
    auto holds = [&](const std::string& group) {
        const auto found = permissions_.find(group);
        if (found == permissions_.end()) return false;
        const auto& held = found->second;
        if (held.count(permission) || held.count("*")) return true;
        for (size_t dot = permission.rfind('.'); dot != std::string::npos && dot > 0; dot = permission.rfind('.', dot - 1))
            if (held.count(permission.substr(0, dot) + ".*")) return true;
        return false;
    };
    return holds("everyone") || std::any_of(groups.begin(), groups.end(), holds);
}

}  // namespace mdmp::core
