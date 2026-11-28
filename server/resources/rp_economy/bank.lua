-- The bank: a character's account ("c:<id>") and its faction's treasury ("f:<key>"). A deposit takes coins and adds
-- to the account in one transaction, a withdrawal the other way round; the account cannot go below nothing (CHECK). A
-- row is made before it is changed: an UPDATE of a row that is not there would change nothing and say nothing, and
-- the coins of a withdrawal would come from nowhere.
local MOST = 1000000000

local function row(owner)
    return { "INSERT OR IGNORE INTO rp_bank(owner, balance) VALUES(?, 0)", { owner } }
end
local function change(owner, by)
    return { "UPDATE rp_bank SET balance = balance + ? WHERE owner = ?", { by, owner } }
end
local function note(owner, by, what)
    return { "INSERT INTO rp_bank_log(at, owner, `change`, what) VALUES(?, ?, ?, ?)", { os.time(), owner, by, what } }
end

REFRESH.bank = function(player, p)
    local faction = exports.rp_factions:getFaction(player)
    async(function()
        local ok, stacks = things(p.key)
        if not ok then return print("cannot read the cash: " .. stacks) end
        local mine, treasury = "c:" .. p.id, faction and ("f:" .. faction.key) or ""
        local accounts = dbAwait("SELECT owner, balance FROM rp_bank WHERE owner IN (?, ?)", { mine, treasury })
        local history = dbAwait("SELECT at, `change`, what FROM rp_bank_log WHERE owner = ? ORDER BY id DESC LIMIT 5",
            { mine })
        if playing[player] ~= p or p.window ~= "bank" or not isElement(player) then return end
        local cash, balance, saved = 0, 0, 0
        for _, stack in ipairs(stacks) do
            if stack.item == COIN then cash = cash + stack.amount end
        end
        for _, account in ipairs(accounts) do
            if account.owner == mine then balance = account.balance else saved = account.balance end
        end
        local lines = {}
        for i, entry in ipairs(history) do
            lines[i] = { text = string.format("%s  %+d  %s", os.date("%d.%m %H:%M", entry.at), entry.change, entry.what) }
        end
        show(player, p, {
            cash = cash, balance = balance, history = lines,
            faction = faction and faction.name or "", treasury = saved, leader = faction and faction.leader or false,
        })
    end)
end

local WHY = {
    ["not-enough"] = "Nie masz tyle przy sobie.",
    ["full"] = "Nie masz miejsca na monety.",
    ["too-heavy"] = "Tylu monet nie udźwigniesz.",
}

local function why(problem, short)
    problem = tostring(problem)
    if problem:find("CHECK constraint failed", 1, true) then return short end
    return WHY[problem]
end

-- One change of the money: with operations a transaction of the items, else of the database alone. `done` is what the
-- window says when it worked, `short` when the account does not have enough; `after` runs when it worked.
local function run(player, p, operations, statements, done, short, after)
    p.busy = true
    local function finished(ok, problem)
        p.busy = false
        local said = ok and done or why(problem, short)
        if not said then print("bank: " .. tostring(problem)) end
        if ok and after then after() end
        inventoryChanged(player)
        if playing[player] ~= p or p.window ~= "bank" or not isElement(player) then return end
        p.message = said or "Nie udało się."
        REFRESH.bank(player, p)
    end
    if operations then inventoryTransaction(operations, statements, finished)
    else dbBatch(statements, finished) end
end

local function deposit(player, p, owner, amount, done)
    run(player, p, { { "remove", p.key, COIN, amount } },
        { row(owner), change(owner, amount), note(owner, amount, "wpłata: " .. p.name) }, done)
end

local function withdraw(player, p, owner, amount, done, short)
    run(player, p, { { "add", p.key, COIN, amount } },
        { row(owner), change(owner, -amount), note(owner, -amount, "wypłata: " .. p.name) }, done, short)
end

local function transfer(player, p, typed, amount)
    local key = exports.rp_characters:keyOfName(typed or "")
    if not key then return say(player, p, "Podaj imię i nazwisko odbiorcy.") end
    p.busy = true
    -- characters are never taken away, so one found here is still there when the money moves
    dbQuery("SELECT id, name FROM rp_characters WHERE name_key = ?", { key }, function(ok, rows)
        p.busy = false
        if playing[player] ~= p or p.window ~= "bank" or not isElement(player) then return end
        local target = ok and rows[1]
        if not target then return say(player, p, "Nie ma takiej postaci.") end
        if target.id == p.id then return say(player, p, "To twoje własne konto.") end
        local from, to = "c:" .. p.id, "c:" .. target.id
        run(player, p, nil, {
            row(from), row(to), change(from, -amount), change(to, amount),
            note(from, -amount, "przelew do: " .. target.name), note(to, amount, "przelew od: " .. p.name),
        }, "Przelano " .. amount .. " (" .. target.name .. ").", "Na koncie nie masz tyle.", function()
            for other, theirs in pairs(playing) do
                if theirs.id == target.id then tell(other, "Przelew na twoje konto: " .. amount .. " od: " .. p.name .. ".") end
            end
        end)
    end)
end

ACTIONS.bank = function(player, p, action, values)
    local amount = amountOf(values.amount, MOST)
    if not amount then return say(player, p, "Podaj kwotę: liczbę od 1.") end
    local mine = "c:" .. p.id
    if action == "deposit" then
        deposit(player, p, mine, amount, "Wpłacono " .. amount .. ".")
    elseif action == "withdraw" then
        withdraw(player, p, mine, amount, "Wypłacono " .. amount .. ".", "Na koncie nie masz tyle.")
    elseif action == "transfer" then
        transfer(player, p, values.target, amount)
    elseif action == "treasury_deposit" or action == "treasury_withdraw" then
        -- the window may be old: who is in which faction is asked now
        local faction = exports.rp_factions:getFaction(player)
        if not faction then return say(player, p, "Nie należysz do żadnej frakcji.") end
        local treasury = "f:" .. faction.key
        if action == "treasury_deposit" then
            deposit(player, p, treasury, amount, "Wpłacono do skarbca: " .. amount .. ".")
        elseif not faction.leader then
            say(player, p, "Ze skarbca wypłaca tylko przywódca frakcji.")
        else
            withdraw(player, p, treasury, amount, "Wypłacono ze skarbca: " .. amount .. ".", "W skarbcu nie ma tyle.")
        end
    end
end
