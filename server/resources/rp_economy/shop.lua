-- The merchant. What he sells and buys, and for how much, is said here; the window only names a thing. Coins paid
-- are destroyed and coins for what he buys are made, both written into the books in the same transaction. He buys
-- for less than he sells, so nothing can be sold back for a profit.
-- (linen fabric and thread: the market stall, lamps and furniture are made of them, before anybody's flax is spun;
-- leather: beds are made of it, before anybody has hunted; a knife skins what was hunted (rp_hunting); seeds, a sack
-- and fertilizer start a farm; a backpack: more to carry.
-- With the game's catalog.)
local FOR_SALE = { { "bread", 6 }, { "apple", 3 }, { "water", 2 }, { "wood", 8 }, { "torch", 4 }, { "axe", 15 }, { "knife", 12 },
    { "backpack", 60 }, { "linenfabric", 80 }, { "linenthread", 20 }, { "leather", 40 },
    { "simplesack", 14 }, { "fertilizer", 4 }, { "wheatgrain", 5 }, { "oatgrain", 4 }, { "ryegrain", 4 },
    { "flaxgrain", 6 }, { "poppyseed", 3 }, { "beetrootseed", 5 }, { "onionseed", 5 }, { "cabbageseed", 5 },
    { "carrotseed", 5 } }
for i = #FOR_SALE, 1, -1 do
    if not ITEMS[FOR_SALE[i][1]] then table.remove(FOR_SALE, i) end
end
local BUYS = { bread = 2, apple = 1, wood = 4, torch = 1, axe = 6, knife = 5,
    -- what hunting gives
    meat = 2, leather = 12, fur = 12, skull_deer = 8,
    -- harvests
    wheat = 3, oat = 3, rye = 3, flax = 4, poppy = 3, beetroot = 2, onion = 2, cabbage = 2, carrot = 1 }
local MOST = 100   -- in one deal

local price = {}
for _, ware in ipairs(FOR_SALE) do price[ware[1]] = ware[2] end

-- what he pays for one of a stack: less for what is worn or going off, nothing for what is nearly gone
local function unitPrice(stack)
    return math.floor(BUYS[stack.item] * exports.rp_inventory:stackWorth(stack))
end

REFRESH.shop = function(player, p)
    async(function()
        local ok, stacks = things(p.key)
        if not ok then return print("cannot read the cash: " .. stacks) end
        if playing[player] ~= p or p.window ~= "shop" or not isElement(player) then return end
        local cash, selling = 0, {}
        p.stacks = {}
        for _, stack in ipairs(stacks) do
            if stack.item == COIN then
                cash = cash + stack.amount
            elseif BUYS[stack.item] and unitPrice(stack) > 0 then
                local id = tostring(stack.id)
                p.stacks[id] = stack
                selling[#selling + 1] = { id = id, name = stackName(stack), amount = stack.amount,
                    price = unitPrice(stack) }
            end
        end
        local buying = {}
        for i, ware in ipairs(FOR_SALE) do buying[i] = { id = ware[1], name = itemName(ware[1]), price = ware[2] } end
        show(player, p, { cash = cash, buying = buying, selling = selling })
    end)
end

local WHY = {
    ["full"] = "Nie masz tyle wolnego miejsca.",
    ["too-heavy"] = "Tyle nie udźwigniesz.",
    ["no-item"] = "Tego już nie masz.",
}

local function deal(player, p, operations, books, done, short)
    p.busy = true
    inventoryTransaction(operations, { books }, function(ok, problem)
        p.busy = false
        local said = ok and done or (problem == "not-enough" and short) or WHY[problem]
        if not said then print("the merchant: " .. tostring(problem)) end
        inventoryChanged(player)
        if playing[player] ~= p or p.window ~= "shop" or not isElement(player) then return end
        p.message = said or "Nie udało się."
        REFRESH.shop(player, p)
    end)
end

ACTIONS.shop = function(player, p, action, values)
    local amount = amountOf(values.amount, MOST)
    if not amount then return say(player, p, "Podaj liczbę od 1 do " .. MOST .. ".") end
    local item = action:match("^buy_([%a_]+)$")
    if item and price[item] then
        local total = price[item] * amount
        return deal(player, p, { { "remove", p.key, COIN, total }, { "add", p.key, item, amount } },
            exports.rp_inventory:ledgerStatement("shop-buy", -total, p.id, item .. " x " .. amount),
            "Kupiono: " .. amount .. " × " .. itemName(item) .. " za " .. total .. ".", "Nie stać cię na to.")
    end
    local id = action:match("^sell_(%d+)$")
    local stack = id and p.stacks and p.stacks[id]
    if not stack or not BUYS[stack.item] then return end
    local each = unitPrice(stack)
    if each <= 0 then return say(player, p, "Tego już nie kupię.") end
    local total = each * amount
    deal(player, p, { { "take", p.key, stack.id, amount }, { "add", p.key, COIN, total } },
        exports.rp_inventory:ledgerStatement("shop-sell", total, p.id, stack.item .. " x " .. amount),
        "Sprzedano: " .. amount .. " × " .. itemName(stack.item) .. " za " .. total .. ".", "Tyle nie masz.")
end
