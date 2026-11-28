// Items (server/core/items.h) for scripts. The types of items are said by resources and go when they stop; the
// containers and what is in them are in the scripts' database, in tables their SQL cannot reach. Everything is asked of
// the database's thread and answered later.
#include <algorithm>

#include "internal.h"

namespace mdmp {

void LuaHost::Impl::DropItemTypes(Resource* r) {
    for (auto it = itemTypes.begin(); it != itemTypes.end();) {
        if (it->second.resource != r) {
            ++it;
            continue;
        }
        it = itemTypes.erase(it);
        itemSnapshot.reset();
    }
}

std::shared_ptr<const core::ItemTypes> LuaHost::Impl::ItemTypesNow() {
    if (!itemSnapshot) {
        auto types = std::make_shared<core::ItemTypes>();
        types->stamp = itemStamp;
        for (const auto& [name, owned] : itemTypes) types->emplace(name, owned.type);
        itemSnapshot = std::move(types);
    }
    return itemSnapshot;
}

namespace {

using scripting::CheckStatements;
using scripting::CheckText;
using scripting::CurrentResource;
using scripting::Self;
using Impl = LuaHost::Impl;

std::string CheckItemName(lua_State* L, int index) {
    const std::string name = CheckText(L, index);
    luaL_argcheck(L, core::IsItemName(name), index, "an item's name: 1 to 48 of a-z 0-9 _ . -");
    return name;
}

// A table of settings: only these names (and `other`, read by the caller), each a whole number; the ones left out keep
// their values.
void ReadNumbers(lua_State* L, int index, const std::vector<std::pair<const char*, int64_t*>>& fields,
                 int64_t* given = nullptr, const char* other = nullptr) {
    luaL_checktype(L, index, LUA_TTABLE);
    index = lua_absindex(L, index);
    for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
        if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "the settings have names");
        const std::string name = lua_tostring(L, -2);
        if (other && name == other) continue;
        const auto field = std::find_if(fields.begin(), fields.end(), [&](const auto& f) { return name == f.first; });
        if (field == fields.end()) luaL_error(L, "there is no setting '%s' here", name.c_str());
        int whole = 0;
        const lua_Integer value = lua_tointegerx(L, -1, &whole);
        if (lua_type(L, -1) != LUA_TNUMBER || !whole) luaL_error(L, "'%s' is a whole number", name.c_str());
        *field->second = value;
        if (given) *given |= int64_t{1} << (field - fields.begin());
    }
}

// defineItem(name [, { stack = the most in one stack, weight = grams of one, uses = what a new one has left (0: it is
// not used up), stamped = new ones get the stamp of the moment (setItemStamp) }])
int defineItem(lua_State* L) {
    auto* resource = CurrentResource(L);
    const std::string name = CheckItemName(L, 1);
    core::ItemType type;
    if (!lua_isnoneornil(L, 2)) {
        ReadNumbers(L, 2, {{"stack", &type.stack}, {"weight", &type.weight}, {"uses", &type.uses}}, nullptr, "stamped");
        if (const int kind = lua_getfield(L, 2, "stamped"); kind != LUA_TNIL) {
            if (kind != LUA_TBOOLEAN) return luaL_error(L, "'stamped' is true or false");
            type.stamped = lua_toboolean(L, -1) != 0;
        }
        lua_pop(L, 1);
    }
    luaL_argcheck(L, type.stack >= 1 && type.stack <= core::kMaxStack, 2, "stack from 1 to 1000000000");
    luaL_argcheck(L, type.weight >= 0 && type.weight <= core::kMaxUnitWeight, 2, "weight from 0 to 1000000 grams");
    luaL_argcheck(L, type.uses >= 0 && type.uses <= core::kMaxUses, 2, "uses from 0 to 1000000000");
    Impl* self = Self(L);
    const auto found = self->itemTypes.find(name);
    if (found != self->itemTypes.end() && found->second.resource != resource)
        return luaL_error(L, "the item '%s' is defined by the resource '%s'", name.c_str(),
                          found->second.resource->name.c_str());
    if (found == self->itemTypes.end() && self->itemTypes.size() >= scripting::kMaxItemTypes)
        return luaL_error(L, "too many types of items");
    self->itemTypes[name] = {resource, type};
    self->itemSnapshot.reset();
    lua_pushboolean(L, 1);
    return 1;
}

// setItemStamp(number): what new items of stamped types get from now on (such as the world's day). It stays until it
// is set again, also when the resource that set it stops.
int setItemStamp(lua_State* L) {
    const lua_Integer stamp = luaL_checkinteger(L, 1);
    luaL_argcheck(L, stamp >= 0 && stamp <= core::kMaxStamp, 1, "a whole number from 0");
    Impl* self = Self(L);
    if (self->itemStamp != stamp) {
        self->itemStamp = stamp;
        self->itemSnapshot.reset();
    }
    lua_pushboolean(L, 1);
    return 1;
}

// getItemStamp() -> what new items of stamped types get now
int getItemStamp(lua_State* L) {
    lua_pushinteger(L, Self(L)->itemStamp);
    return 1;
}

// Runs `work` on the database's thread and hands its result to the callback: ok and what push() gives, or false and why.
template <class Answer, class Work, class Push>
void AskItems(Impl* self, lua_Integer id, const char* what, Work work, Push push) {
    self->databaseWorker->Post([self, id, what, work = std::move(work), push = std::move(push)]() -> db::Worker::Done {
        auto answer = std::make_shared<Answer>();
        const core::ItemResult result = work(self->database, *answer);
        return [self, id, what, result, answer, push] {
            self->Answer(id, result.ok, what, result.error, [&](lua_State* L) { return push(L, result, *answer); });
        };
    });
}

struct Nothing {};

std::string CheckContainerKey(lua_State* L, int index) {
    const std::string key = CheckText(L, index);
    luaL_argcheck(L, core::IsContainerKey(key), index, "a container's key: 1 to 96 characters without spaces");
    return key;
}

// createContainer(key, { slots = stacks, capacity = grams (0 = no limit) } [, callback(ok [, error])])
int createContainer(lua_State* L) {
    auto* resource = CurrentResource(L);
    Impl* self = Self(L);
    self->OpenDatabase(L);
    const std::string key = CheckContainerKey(L, 1);
    int64_t slots = 0, capacity = 0, given = 0;
    ReadNumbers(L, 2, {{"slots", &slots}, {"capacity", &capacity}}, &given);
    luaL_argcheck(L, (given & 1) && slots >= 1 && slots <= core::kMaxSlots, 2, "slots from 1 to 1000");
    luaL_argcheck(L, capacity >= 0 && capacity <= core::kMaxCapacity, 2, "capacity in grams, 0 = no limit");
    const lua_Integer id = self->Remember(L, resource, 3);
    AskItems<Nothing>(
        self, id, "createContainer",
        [key, slots, capacity](db::Database& database, Nothing&) {
            return core::CreateContainer(database, key, static_cast<int>(slots), capacity);
        },
        [](lua_State*, const core::ItemResult&, const Nothing&) { return 0; });
    lua_pushboolean(L, 1);
    return 1;
}

void Field(lua_State* L, const char* name, int64_t value) {
    lua_pushinteger(L, value);
    lua_setfield(L, -2, name);
}
void Field(lua_State* L, const char* name, const std::string& value) {
    lua_pushlstring(L, value.data(), value.size());
    lua_setfield(L, -2, name);
}

// getContainerItems(key, callback(ok, items | error, info)): items = { { id =, item =, amount =, uses =, stamp = },
// ... } in the order of their ids (uses and stamp only where they are not 0), info = { slots =, capacity =, weight = of
// what is in it }
int getContainerItems(lua_State* L) {
    auto* resource = CurrentResource(L);
    Impl* self = Self(L);
    self->OpenDatabase(L);
    const std::string key = CheckContainerKey(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    const lua_Integer id = self->Remember(L, resource, 2);
    const auto types = self->ItemTypesNow();
    AskItems<core::Container>(
        self, id, "getContainerItems",
        [key, types](db::Database& database, core::Container& out) { return core::ReadContainer(database, *types, key, &out); },
        [](lua_State* state, const core::ItemResult&, const core::Container& container) {
            lua_createtable(state, static_cast<int>(container.items.size()), 0);
            for (size_t i = 0; i < container.items.size(); i++) {
                lua_createtable(state, 0, 5);
                Field(state, "id", container.items[i].id);
                Field(state, "item", container.items[i].item);
                Field(state, "amount", container.items[i].amount);
                if (container.items[i].uses) Field(state, "uses", container.items[i].uses);
                if (container.items[i].stamp) Field(state, "stamp", container.items[i].stamp);
                lua_rawseti(state, -2, static_cast<lua_Integer>(i + 1));
            }
            lua_createtable(state, 0, 3);
            Field(state, "slots", container.slots);
            Field(state, "capacity", container.capacity);
            Field(state, "weight", container.weight);
            return 2;
        });
    lua_pushboolean(L, 1);
    return 1;
}

// countItems(item, callback(ok, amount | error)): how many there are in all containers together
int countItems(lua_State* L) {
    auto* resource = CurrentResource(L);
    Impl* self = Self(L);
    self->OpenDatabase(L);
    const std::string item = CheckItemName(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    const lua_Integer id = self->Remember(L, resource, 2);
    AskItems<int64_t>(
        self, id, "countItems",
        [item](db::Database& database, int64_t& amount) { return core::CountItem(database, item, &amount); },
        [](lua_State* state, const core::ItemResult&, const int64_t& amount) {
            lua_pushinteger(state, amount);
            return 1;
        });
    lua_pushboolean(L, 1);
    return 1;
}

// One operation: { "add", container, item, amount [, { uses =, stamp = }] }, { "remove", container, item, amount },
// { "take", container, id, amount }, { "move", from, id, to [, amount] }, { "destroy", container },
// { "spend", container, id, by [, { { item, amount }, ... }] }
core::ItemOp CheckOperation(lua_State* L, int index, int number) {
    if (!lua_istable(L, index)) luaL_error(L, "operation %d is not a table", number);
    const int table = lua_absindex(L, index);
    const int top = lua_gettop(L);
    for (int i = 1; i <= 5; i++) lua_rawgeti(L, table, i);
    const auto text = [&](int part) {
        if (lua_type(L, top + part) != LUA_TSTRING) luaL_error(L, "operation %d: part %d is a text", number, part);
        return CheckText(L, top + part);
    };
    const auto whole = [&](int part) {
        int is = 0;
        const lua_Integer value = lua_tointegerx(L, top + part, &is);
        if (lua_type(L, top + part) != LUA_TNUMBER || !is) luaL_error(L, "operation %d: part %d is a whole number", number, part);
        return value;
    };
    const auto key = [&](int part) {
        const std::string value = text(part);
        if (!core::IsContainerKey(value)) luaL_error(L, "operation %d: not a container's key: part %d", number, part);
        return value;
    };
    const auto amount = [&](int part) {
        const int64_t value = whole(part);
        if (value < 1 || value > core::kMaxAmount) luaL_error(L, "operation %d: an amount is 1 or more", number);
        return value;
    };
    const auto stack = [&](int part) {
        const int64_t value = whole(part);
        if (value < 1) luaL_error(L, "operation %d: not a stack's id", number);
        return value;
    };
    core::ItemOp op;
    const std::string kind = text(1);
    op.container = key(2);
    int parts = 4;
    const auto item = [&](const std::string& name) {
        if (!core::IsItemName(name)) luaL_error(L, "operation %d: not an item's name", number);
        return name;
    };
    if (kind == "add" || kind == "remove") {
        op.kind = kind == "add" ? core::ItemOp::Kind::Add : core::ItemOp::Kind::Remove;
        op.item = item(text(3));
        op.amount = amount(4);
        if (kind == "add") {
            parts = 5;
            if (!lua_isnil(L, top + 5)) {
                if (!lua_istable(L, top + 5))
                    luaL_error(L, "operation %d: more than it takes (an add's fifth part is { uses =, stamp = })", number);
                int64_t given = 0;
                ReadNumbers(L, top + 5, {{"uses", &op.uses}, {"stamp", &op.stamp}}, &given);
                if (((given & 1) && (op.uses < 0 || op.uses > core::kMaxUses)) ||
                    ((given & 2) && (op.stamp < 0 || op.stamp > core::kMaxStamp)))
                    luaL_error(L, "operation %d: uses and stamp are whole numbers from 0", number);
            }
        }
    } else if (kind == "spend") {
        op.kind = core::ItemOp::Kind::Spend;
        op.id = stack(3);
        op.amount = amount(4);
        parts = 5;
        if (!lua_isnil(L, top + 5)) {
            if (!lua_istable(L, top + 5)) luaL_error(L, "operation %d: what it turns into is a list", number);
            const auto many = static_cast<lua_Integer>(lua_rawlen(L, top + 5));
            if (many > static_cast<lua_Integer>(core::kMaxSpendInto))
                luaL_error(L, "operation %d: it turns into at most %d things", number, static_cast<int>(core::kMaxSpendInto));
            for (lua_Integer i = 1; i <= many; i++) {
                if (lua_rawgeti(L, top + 5, i) != LUA_TTABLE) luaL_error(L, "operation %d: { item, amount }", number);
                lua_rawgeti(L, -1, 1);
                lua_rawgeti(L, -2, 2);
                int is = 0;
                const lua_Integer count = lua_tointegerx(L, -1, &is);
                if (lua_type(L, -2) != LUA_TSTRING || lua_type(L, -1) != LUA_TNUMBER || !is || count < 1 ||
                    count > core::kMaxStack || lua_rawlen(L, -3) != 2)
                    luaL_error(L, "operation %d: { item, amount }", number);
                op.into.emplace_back(item(lua_tostring(L, -2)), count);
                lua_pop(L, 3);
            }
        }
    } else if (kind == "take") {
        op.kind = core::ItemOp::Kind::Take;
        op.id = stack(3);
        op.amount = amount(4);
    } else if (kind == "move") {
        op.kind = core::ItemOp::Kind::Move;
        op.id = stack(3);
        op.to = key(4);
        if (!lua_isnil(L, top + 5)) op.amount = amount(5);
        parts = 5;
    } else if (kind == "destroy") {
        op.kind = core::ItemOp::Kind::Destroy;
        parts = 2;
    } else {
        luaL_error(L, "operation %d: add, remove, take, move, spend or destroy", number);
    }
    // nothing more: a misplaced amount must not pass unnoticed
    for (lua_pushnil(L); lua_next(L, table); lua_pop(L, 1))
        if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) < 1 || lua_tointeger(L, -2) > parts)
            luaL_error(L, "operation %d: more than it takes", number);
    lua_settop(L, top);
    return op;
}

// inventoryTransaction(operations [, statements] [, callback(ok, done | error)]): all of the operations and of the
// statements (as for dbBatch), or none. done = { { item =, amount = }, ... }, one for each operation; a spend's also
// has uses = what is left of that one (0: it is gone).
int inventoryTransaction(lua_State* L) {
    auto* resource = CurrentResource(L);
    Impl* self = Self(L);
    self->OpenDatabase(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    const auto count = static_cast<lua_Integer>(lua_rawlen(L, 1));
    luaL_argcheck(L, count >= 1 && count <= static_cast<lua_Integer>(core::kMaxItemOps), 1, "1 to 64 operations");
    std::vector<core::ItemOp> operations;
    for (lua_Integer i = 1; i <= count; i++) {
        lua_rawgeti(L, 1, i);
        operations.push_back(CheckOperation(L, -1, static_cast<int>(i)));
        lua_pop(L, 1);
    }
    const bool noStatements = lua_isfunction(L, 2) || lua_isnoneornil(L, 2);
    std::vector<db::Statement> statements;
    if (!noStatements) statements = CheckStatements(L, 2, 0, core::kMaxItemStatements, "inventoryTransaction");
    const lua_Integer id = self->Remember(L, resource, lua_isfunction(L, 2) ? 2 : 3);
    const auto types = self->ItemTypesNow();
    AskItems<std::vector<core::ItemDone>>(
        self, id, "inventoryTransaction",
        [types, operations = std::move(operations), statements = std::move(statements)](db::Database& database,
                                                                                       std::vector<core::ItemDone>& done) {
            core::ItemResult result = core::Transact(database, *types, operations, statements);
            done = result.done;
            return result;
        },
        [](lua_State* state, const core::ItemResult&, const std::vector<core::ItemDone>& done) {
            lua_createtable(state, static_cast<int>(done.size()), 0);
            for (size_t i = 0; i < done.size(); i++) {
                lua_createtable(state, 0, 3);
                // a "destroy" is about no item: its entry is an empty table, so that the entries stay in their places
                if (!done[i].item.empty()) Field(state, "item", done[i].item);
                Field(state, "amount", done[i].amount);
                if (done[i].uses >= 0) Field(state, "uses", done[i].uses);
                lua_rawseti(state, -2, static_cast<lua_Integer>(i + 1));
            }
            return 1;
        });
    lua_pushboolean(L, 1);
    return 1;
}

}  // namespace

const luaL_Reg* LuaHost::Impl::ItemsApi() {
#define MDMP_API(name) {#name, name}
    static const luaL_Reg functions[] = {MDMP_API(defineItem), MDMP_API(setItemStamp), MDMP_API(getItemStamp),
                                         MDMP_API(createContainer), MDMP_API(getContainerItems), MDMP_API(countItems),
                                         MDMP_API(inventoryTransaction), {nullptr, nullptr}};
#undef MDMP_API
    return functions;
}

}  // namespace mdmp
