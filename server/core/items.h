// Items and the containers that hold them: the platform's own tables in the scripts' database (their names start with
// "mdmp_", so no script's SQL reaches them). An item is a stack: its id (never used twice), its type, how many, and the
// container it is in. Things change only in transactions: every operation of one happens, together with the script's own
// statements that go with it, or nothing does. The database runs one transaction at a time, and each one looks at what
// is there inside itself, so two requests for the same stack cannot both have it.
//
// What a type of item is (how many in one stack, how heavy, how much use a new one has) is the scripts' to say
// (ItemTypes), and so is who may do what with which container: nothing here comes from a client unchecked by a script.
//
// A stack also keeps two numbers of its own, the same for every item in it: `uses`, what is left of it (the strength of
// a tool, the portions in a waterskin; what it counts is the scripts' to say), and `stamp`, a number of the scripts'
// choosing set when it was made (such as the day, from which they say how fresh it is). Only stacks alike in both are
// put together.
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
constexpr int64_t kMaxUses = 1'000'000'000;
constexpr int64_t kMaxStamp = 1'000'000'000'000;
constexpr size_t kMaxSpendInto = 4;  // what a used-up item turns into

bool IsItemName(const std::string& name);     // 1..48 of a-z 0-9 _ . -
bool IsContainerKey(const std::string& key);  // 1..96 printable ASCII characters, no spaces

struct ItemType {
    int64_t stack = 1;     // the most in one stack
    int64_t weight = 0;    // of one, in grams
    int64_t uses = 0;      // what a new one has left; 0: it is not used up
    bool stamped = false;  // new ones get the stamp of the moment (ItemTypes::stamp)
};
// A type that is not there (its resource has stopped) weighs nothing here, and its stacks are never put together.
struct ItemTypes : std::map<std::string, ItemType> {
    using std::map<std::string, ItemType>::map;
    int64_t stamp = 0;  // what new ones of stamped types get
};

struct ItemStack {
    int64_t id = 0;
    std::string item;
    int64_t amount = 0;
    int64_t uses = 0;  // 0: not used up (or kept from before the type had uses: then it is as a new one)
    int64_t stamp = 0;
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
        // one item of the stack `id` in `container` loses `amount` of its uses; when none are left it is gone, and
        // what is in `into` takes its place
        Spend,
    };
    Kind kind = Kind::Add;
    std::string container, to, item;
    int64_t id = 0, amount = 0;
    int64_t uses = -1, stamp = -1;  // Add: of the new ones; -1: as the type says
    std::vector<std::pair<std::string, int64_t>> into;  // Spend: item and amount
};

// What one operation was about: the type and how many; for a Spend also what is left of that one (0: it is gone).
struct ItemDone {
    std::string item;
    int64_t amount = 0;
    int64_t uses = -1;  // -1: not a Spend
};

struct ItemResult {
    bool ok = false;
    // "no-container", "no-item" (that stack is not in that container), "not-enough", "full" (no slot left), "too-heavy",
    // "unknown-item", "same-container", "not-empty", "no-uses" (nothing of it is used up), "bad-operation"; or
    // "statement: ..." / "failed: ..." with SQLite's words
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
