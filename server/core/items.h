// Items and the containers that hold them: the platform's own tables in the scripts' database (their names start with
// "mdmp_", so no script's SQL reaches them). An item is a stack: its id (never used twice), its type, how many, and the
// container it is in. Things change only in transactions: every operation of one happens, together with the script's own
// statements that go with it, or nothing does. The database runs one transaction at a time, and each one looks at what
// is there inside itself, so two requests for the same stack cannot both have it.
//
// What a type of item is (how many in one stack, how heavy) is the scripts' to say (ItemTypes), and so is who may do
// what with which container: nothing here comes from a client unchecked by a script.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "../db/database.h"

namespace mdmp::core {

constexpr size_t kMaxItemName = 48, kMaxContainerKey = 96;
constexpr size_t kMaxItemOps = 64, kMaxItemStatements = 32;  // in one transaction
constexpr int64_t kMaxAmount = 1'000'000'000'000;            // in one operation
constexpr int64_t kMaxStack = 1'000'000'000;
constexpr int64_t kMaxUnitWeight = 1'000'000;  // grams: a tonne
constexpr int64_t kMaxCapacity = 1'000'000'000'000;
constexpr int kMaxSlots = 1000;

bool IsItemName(const std::string& name);     // 1..48 of a-z 0-9 _ . -
bool IsContainerKey(const std::string& key);  // 1..96 printable ASCII characters, no spaces

struct ItemType {
    int64_t stack = 1;   // the most in one stack
    int64_t weight = 0;  // of one, in grams
};
// A type that is not there (its resource has stopped) weighs nothing here, and its stacks are never put together.
using ItemTypes = std::map<std::string, ItemType>;

struct ItemStack {
    int64_t id = 0;
    std::string item;
    int64_t amount = 0;
};

struct Container {
    int slots = 0;         // the most stacks
    int64_t capacity = 0;  // the most grams, 0 = no limit
    int64_t weight = 0;    // of what is in it
    std::vector<ItemStack> items;  // in the order of their ids
};

struct ItemOp {
    enum class Kind {
        Add,     // `amount` new `item` into `container` (they join its stacks that have room)
        Remove,  // `amount` of `item` out of `container`, from whichever stacks: they are gone
        Take,    // `amount` out of the stack `id`, which must be in `container`: they are gone
        Move,    // `amount` (0 = all) of the stack `id` from `container` into `to`
        Destroy,  // `container`, which must be empty by then, is no more
    };
    Kind kind = Kind::Add;
    std::string container, to, item;
    int64_t id = 0, amount = 0;
};

// What one operation was about: the type and how many.
struct ItemDone {
    std::string item;
    int64_t amount = 0;
};

struct ItemResult {
    bool ok = false;
    // "no-container", "no-item" (that stack is not in that container), "not-enough", "full" (no slot left), "too-heavy",
    // "unknown-item", "same-container", "not-empty", "bad-operation"; or "statement: ..." / "failed: ..." with SQLite's
    // words
    std::string error;
    std::vector<ItemDone> done;  // one for each operation, when it worked
};

// Makes the tables. Before any other function here.
bool SetupItems(db::Database& database, std::string* error);

// A new container, or new limits for the one that has this key (what it holds stays, also when that is over them).
ItemResult CreateContainer(db::Database& database, const std::string& key, int slots, int64_t capacity);

ItemResult ReadContainer(db::Database& database, const ItemTypes& types, const std::string& key, Container* out);

// How many of this item there are in all containers together: what a script's books are checked against. Asked between
// two transactions, so it never sees half of one.
ItemResult CountItem(db::Database& database, const std::string& item, int64_t* amount);

// All the operations, then the script's statements, in one transaction. A container may end over its limits only when
// the transaction did not add to what is over (checked at the end: two things can change places).
ItemResult Transact(db::Database& database, const ItemTypes& types, const std::vector<ItemOp>& operations,
                    const std::vector<db::Statement>& statements = {});

}  // namespace mdmp::core
