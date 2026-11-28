#include "items.h"

#include <algorithm>

namespace mdmp::core {

namespace {

using db::Value;

// Written so that SQLite and MariaDB take it alike (docs/database.md): texts that keys are made of are VARCHAR, and
// foreign keys stand on their own (MariaDB passes over those written at a column).
const char* const kTables = R"SQL(
CREATE TABLE mdmp_containers(
    id INTEGER PRIMARY KEY,
    `key` VARCHAR(128) NOT NULL UNIQUE,
    slots INTEGER NOT NULL,
    capacity INTEGER NOT NULL);
-- the last id given to a stack. Not SQLite's AUTOINCREMENT: its table is one a script's SQL can write to
CREATE TABLE mdmp_last_item(id INTEGER NOT NULL);
INSERT INTO mdmp_last_item VALUES(0);
CREATE TABLE mdmp_items(
    id INTEGER PRIMARY KEY,
    container INTEGER NOT NULL,
    item VARCHAR(64) NOT NULL,
    amount INTEGER NOT NULL CHECK(amount > 0),
    FOREIGN KEY(container) REFERENCES mdmp_containers(id));
CREATE INDEX mdmp_items_container ON mdmp_items(container);
)SQL";

// what is left of the items of a stack, and when they were made (0: not kept)
const char* const kUsesAndStamp = R"SQL(
ALTER TABLE mdmp_items ADD COLUMN uses INTEGER NOT NULL DEFAULT 0;
ALTER TABLE mdmp_items ADD COLUMN stamp INTEGER NOT NULL DEFAULT 0;
)SQL";

Value Int(int64_t v) { return Value::Of(v); }
Value Str(std::string v) { return Value::Of(std::move(v)); }

bool Only(const std::string& text, const char* allowed) { return text.find_first_not_of(allowed) == std::string::npos; }

// Why a transaction is given up: a code for the script.
struct Refused {
    std::string code;
};

// The work of one transaction. Every failure throws Refused, and the transaction is undone.
class Work {
public:
    Work(db::Database& database, const ItemTypes& types) : database_(database), types_(types) {}

    ItemDone Do(const ItemOp& op) {
        switch (op.kind) {
        case ItemOp::Kind::Add: {
            const auto type = types_.find(op.item);
            if (type == types_.end()) throw Refused{"unknown-item"};
            Put(Touch(op.container).id, op.item, op.amount, op.uses >= 0 ? op.uses : type->second.uses,
                op.stamp >= 0 ? op.stamp : type->second.stamped ? types_.stamp : 0);
            return {op.item, op.amount};
        }
        case ItemOp::Kind::Spend: {
            const int64_t container = Touch(op.container).id;
            const ItemStack stack = Find(container, op.id);
            const auto type = types_.find(stack.item);
            // a stack kept from before its type had uses is as a new one
            const int64_t had = stack.uses ? stack.uses : type != types_.end() ? type->second.uses : 0;
            if (had <= 0) throw Refused{"no-uses"};
            const int64_t left = std::max<int64_t>(0, had - op.amount);
            if (left && stack.amount == 1) {
                Run("UPDATE mdmp_items SET uses = ? WHERE id = ?", {Int(left), Int(stack.id)});
            } else {
                Shrink(stack.id, stack.amount, 1);
                if (left) {
                    // the one used apart from the others of its stack, with others as used as it is
                    if (!Join(container, stack.item, 1, left, stack.stamp)) Insert(container, stack.item, 1, left, stack.stamp);
                } else {
                    for (const auto& [item, amount] : op.into) {
                        const auto becomes = types_.find(item);
                        if (becomes == types_.end()) throw Refused{"unknown-item"};
                        Put(container, item, amount, becomes->second.uses, becomes->second.stamped ? types_.stamp : 0);
                    }
                }
            }
            return {stack.item, 1, left};
        }
        case ItemOp::Kind::Remove: {
            const int64_t container = Touch(op.container).id;
            const auto stacks = Ask("SELECT id, amount FROM mdmp_items WHERE container = ? AND item = ? ORDER BY id DESC",
                                    {Int(container), Str(op.item)});
            int64_t left = op.amount;
            for (const auto& row : stacks.rows) {
                if (!left) break;
                const int64_t some = std::min(left, row[1].integer);
                Shrink(row[0].integer, row[1].integer, some);
                left -= some;
            }
            if (left) throw Refused{"not-enough"};
            return {op.item, op.amount};
        }
        case ItemOp::Kind::Take: {
            const ItemStack stack = Find(Touch(op.container).id, op.id);
            if (op.amount > stack.amount) throw Refused{"not-enough"};
            Shrink(stack.id, stack.amount, op.amount);
            return {stack.item, op.amount};
        }
        case ItemOp::Kind::Move: {
            if (op.container == op.to) throw Refused{"same-container"};
            const int64_t from = Touch(op.container).id;
            const int64_t to = Touch(op.to).id;
            const ItemStack stack = Find(from, op.id);
            const int64_t amount = op.amount ? op.amount : stack.amount;
            if (amount > stack.amount) throw Refused{"not-enough"};
            const int64_t left = amount - Join(to, stack.item, amount, stack.uses, stack.stamp);
            if (amount == stack.amount) {
                // the whole stack goes: what did not join another one stays itself, with its id
                if (left) Run("UPDATE mdmp_items SET container = ?, amount = ? WHERE id = ?", {Int(to), Int(left), Int(stack.id)});
                else Run("DELETE FROM mdmp_items WHERE id = ?", {Int(stack.id)});
            } else {
                Shrink(stack.id, stack.amount, amount);
                if (left) Insert(to, stack.item, left, stack.uses, stack.stamp);
            }
            return {stack.item, amount};
        }
        case ItemOp::Kind::Destroy: {
            const int64_t container = Touch(op.container).id;
            if (Count(container).stacks) throw Refused{"not-empty"};
            Run("DELETE FROM mdmp_containers WHERE id = ?", {Int(container)});
            touched_.erase(op.container);  // no limits to check any more; anything more with it finds no container
            return {};
        }
        }
        throw Refused{"bad-operation"};
    }

    // Nothing may have gone further over a container's limits than it was.
    void CheckLimits() {
        for (const auto& [key, touched] : touched_) {
            const Totals after = Count(touched.id);
            if (after.stacks > touched.slots && after.stacks > touched.before.stacks) throw Refused{"full"};
            if (touched.capacity > 0 && after.weight > touched.capacity && after.weight > touched.before.weight)
                throw Refused{"too-heavy"};
        }
    }

private:
    struct Totals {
        int64_t stacks = 0, weight = 0;
    };
    struct Touched {
        int64_t id = 0, slots = 0, capacity = 0;
        Totals before;
    };

    db::Result Ask(const char* sql, std::vector<Value> parameters) {
        db::Result result = database_.Platform({sql, std::move(parameters)});
        if (!result.ok) throw Refused{"failed: " + result.error};
        return result;
    }
    void Run(const char* sql, std::vector<Value> parameters) { Ask(sql, std::move(parameters)); }

    Totals Count(int64_t container) {
        Totals totals;
        const auto rows = Ask("SELECT item, amount FROM mdmp_items WHERE container = ?", {Int(container)});
        for (const auto& row : rows.rows) {
            totals.stacks++;
            const auto type = types_.find(row[0].text);
            if (type != types_.end()) totals.weight += row[1].integer * type->second.weight;
        }
        return totals;
    }
    // A container the transaction works with, as it was before its first operation on it.
    const Touched& Touch(const std::string& key) {
        const auto known = touched_.find(key);
        if (known != touched_.end()) return known->second;
        const auto found = Ask("SELECT id, slots, capacity FROM mdmp_containers WHERE `key` = ?", {Str(key)});
        if (found.rows.empty()) throw Refused{"no-container"};
        Touched touched{found.rows[0][0].integer, found.rows[0][1].integer, found.rows[0][2].integer, {}};
        touched.before = Count(touched.id);
        return touched_.emplace(key, touched).first->second;
    }
    ItemStack Find(int64_t container, int64_t id) {
        const auto found = Ask("SELECT item, amount, uses, stamp FROM mdmp_items WHERE id = ? AND container = ?",
                               {Int(id), Int(container)});
        if (found.rows.empty()) throw Refused{"no-item"};
        return {id, found.rows[0][0].text, found.rows[0][1].integer, found.rows[0][2].integer, found.rows[0][3].integer};
    }
    void Shrink(int64_t id, int64_t had, int64_t less) {
        if (less == had) Run("DELETE FROM mdmp_items WHERE id = ?", {Int(id)});
        else Run("UPDATE mdmp_items SET amount = ? WHERE id = ?", {Int(had - less), Int(id)});
    }
    // a new stack, with an id no stack has had
    void Insert(int64_t container, const std::string& item, int64_t amount, int64_t uses, int64_t stamp) {
        // inside the transaction nobody else counts between the two
        Run("UPDATE mdmp_last_item SET id = id + 1", {});
        const db::Result id = Ask("SELECT id FROM mdmp_last_item", {});
        if (id.rows.size() != 1) throw Refused{"failed: no count of the ids"};
        Run("INSERT INTO mdmp_items(id, container, item, amount, uses, stamp) VALUES(?, ?, ?, ?, ?, ?)",
            {id.rows[0][0], Int(container), Str(item), Int(amount), Int(uses), Int(stamp)});
    }
    // Adds to the container's stacks of this type, as used and as old, that have room; how many found some.
    int64_t Join(int64_t container, const std::string& item, int64_t amount, int64_t uses, int64_t stamp) {
        const auto type = types_.find(item);
        if (type == types_.end()) return 0;
        const int64_t most = type->second.stack;
        const auto stacks = Ask("SELECT id, amount FROM mdmp_items WHERE container = ? AND item = ? AND uses = ? AND "
                                "stamp = ? AND amount < ? ORDER BY id",
                                {Int(container), Str(item), Int(uses), Int(stamp), Int(most)});
        int64_t joined = 0;
        for (const auto& row : stacks.rows) {
            if (joined == amount) break;
            const int64_t some = std::min(amount - joined, most - row[1].integer);
            Run("UPDATE mdmp_items SET amount = ? WHERE id = ?", {Int(row[1].integer + some), Int(row[0].integer)});
            joined += some;
        }
        return joined;
    }
    // New items: into the stacks with room, the rest as new ones.
    void Put(int64_t container, const std::string& item, int64_t amount, int64_t uses, int64_t stamp) {
        const int64_t most = types_.at(item).stack;
        int64_t left = amount - Join(container, item, amount, uses, stamp);
        if (left / most >= kMaxSlots) throw Refused{"full"};  // more stacks than any container holds
        for (; left > 0; left -= std::min(left, most)) Insert(container, item, std::min(left, most), uses, stamp);
    }

    db::Database& database_;
    const ItemTypes& types_;
    std::map<std::string, Touched> touched_;
};

bool Sound(const ItemOp& op) {
    if (!IsContainerKey(op.container)) return false;
    const bool amount = op.amount >= 1 && op.amount <= kMaxAmount;
    switch (op.kind) {
    case ItemOp::Kind::Add:
        return amount && IsItemName(op.item) && op.uses <= kMaxUses && op.stamp <= kMaxStamp;
    case ItemOp::Kind::Remove: return amount && IsItemName(op.item);
    case ItemOp::Kind::Spend:
        return amount && op.amount <= kMaxUses && op.id > 0 && op.into.size() <= kMaxSpendInto &&
               std::all_of(op.into.begin(), op.into.end(), [](const auto& one) {
                   return IsItemName(one.first) && one.second >= 1 && one.second <= kMaxStack;
               });
    case ItemOp::Kind::Take: return amount && op.id > 0;
    case ItemOp::Kind::Move: return (amount || op.amount == 0) && op.id > 0 && IsContainerKey(op.to);
    case ItemOp::Kind::Destroy: return true;
    }
    return false;
}

// work() in one transaction; what it refuses, and what the database cannot do, undoes all of it.
ItemResult InTransaction(db::Database& database, const std::function<void(ItemResult&)>& work) {
    ItemResult result;
    const db::Result committed = database.Transaction([&] {
        try {
            work(result);
            return true;
        } catch (const Refused& refused) {
            result.error = refused.code;
            return false;
        }
    });
    result.ok = committed.ok;
    if (!result.ok) {
        result.done.clear();
        if (result.error.empty()) result.error = "failed: " + committed.error;
    }
    return result;
}

}  // namespace

bool IsItemName(const std::string& name) {
    return !name.empty() && name.size() <= kMaxItemName && Only(name, "abcdefghijklmnopqrstuvwxyz0123456789_.-");
}

bool IsContainerKey(const std::string& key) {
    return !key.empty() && key.size() <= kMaxContainerKey &&
           std::all_of(key.begin(), key.end(), [](char c) { return c > ' ' && c < 127; });
}

bool SetupItems(db::Database& database, std::string* error) {
    const db::Result made = database.MigratePlatform("mdmp:items", {kTables, kUsesAndStamp});
    if (!made.ok && error) *error = made.error;
    return made.ok;
}

ItemResult CreateContainer(db::Database& database, const std::string& key, int slots, int64_t capacity) {
    ItemResult result;
    if (!IsContainerKey(key) || slots < 1 || slots > kMaxSlots || capacity < 0 || capacity > kMaxCapacity) {
        result.error = "bad-operation";
        return result;
    }
    const db::Result done = database.Platform(
        {"INSERT INTO mdmp_containers(`key`, slots, capacity) VALUES(?, ?, ?) "
         "ON CONFLICT(`key`) DO UPDATE SET slots = excluded.slots, capacity = excluded.capacity",
         {Str(key), Int(slots), Int(capacity)}});
    result.ok = done.ok;
    if (!done.ok) result.error = "failed: " + done.error;
    return result;
}

ItemResult ReadContainer(db::Database& database, const ItemTypes& types, const std::string& key, Container* out) {
    ItemResult result;
    const db::Result container = database.Platform({"SELECT id, slots, capacity FROM mdmp_containers WHERE `key` = ?", {Str(key)}});
    if (!container.ok || container.rows.empty()) {
        result.error = container.ok ? "no-container" : "failed: " + container.error;
        return result;
    }
    const db::Result items = database.Platform(
        {"SELECT id, item, amount, uses, stamp FROM mdmp_items WHERE container = ? ORDER BY id", {container.rows[0][0]}});
    if (!items.ok) {
        result.error = "failed: " + items.error;
        return result;
    }
    *out = {};
    out->slots = static_cast<int>(container.rows[0][1].integer);
    out->capacity = container.rows[0][2].integer;
    for (const auto& row : items.rows) {
        out->items.push_back({row[0].integer, row[1].text, row[2].integer, row[3].integer, row[4].integer});
        const auto type = types.find(row[1].text);
        if (type == types.end()) continue;
        out->weight += row[2].integer * type->second.weight;
        if (!out->items.back().uses) out->items.back().uses = type->second.uses;  // from before it had uses: as new
    }
    result.ok = true;
    return result;
}

ItemResult CountItem(db::Database& database, const std::string& item, int64_t* amount) {
    ItemResult result;
    if (!IsItemName(item)) {
        result.error = "bad-operation";
        return result;
    }
    const db::Result counted =
        database.Platform({"SELECT COALESCE(SUM(amount), 0) FROM mdmp_items WHERE item = ?", {Str(item)}});
    result.ok = counted.ok && counted.rows.size() == 1;
    if (!result.ok) result.error = "failed: " + counted.error;
    else *amount = counted.rows[0][0].integer;
    return result;
}

ItemResult Transact(db::Database& database, const ItemTypes& types, const std::vector<ItemOp>& operations,
                    const std::vector<db::Statement>& statements) {
    if (operations.empty() || operations.size() > kMaxItemOps || statements.size() > kMaxItemStatements ||
        !std::all_of(operations.begin(), operations.end(), Sound)) {
        ItemResult bad;
        bad.error = "bad-operation";
        return bad;
    }
    return InTransaction(database, [&](ItemResult& result) {
        Work work(database, types);
        for (const ItemOp& op : operations) result.done.push_back(work.Do(op));
        work.CheckLimits();
        // the script's own, in its sandbox, in the same transaction. After one that fails, no other runs.
        for (const db::Statement& statement : statements) {
            const db::Result done = database.Run(statement);
            if (!done.ok) throw Refused{"statement: " + done.error};
        }
    });
}

}  // namespace mdmp::core
