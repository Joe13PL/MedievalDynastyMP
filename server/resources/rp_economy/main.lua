-- Money. Cash is the item "coin" among a character's things; the bank is this resource's tables. Every coin made or
-- destroyed goes into the books (rp_inventory:ledgerStatement) in the same transaction, so cash and the bank together
-- always add up to the books: /salda (rp_admin) and a check every few minutes see to it. Windows only ask; whether the
-- character is at the place, alive, and has the money is decided here and inside the transaction.
--
-- This file: what bank.lua, shop.lua and trade.lua share, the places, and the check of the money.
COIN = "coin"
ITEMS = exports.rp_inventory:describeItems()   -- name -> { name, weight, stack }

playing = {}       -- player -> { id, name, key, busy, window = nil | "bank" | "shop", shown, message }
local spots = {}   -- "bank" | "shop" -> { x, y, z }
local places = {}  -- the world's object -> "bank" | "shop"
WINDOWS = { bank = "ui/bank.rml", shop = "ui/shop.rml" }
REFRESH = {}       -- "bank" | "shop" -> function(player, p), in their files
ACTIONS = {}       -- "bank" | "shop" -> function(player, p, action, values)

dbMigrate({
    [[
    CREATE TABLE rp_bank(owner VARCHAR(64) PRIMARY KEY, balance INTEGER NOT NULL CHECK(balance >= 0));
    CREATE TABLE rp_bank_log(id INTEGER PRIMARY KEY, at INTEGER NOT NULL, owner VARCHAR(64) NOT NULL,
        `change` INTEGER NOT NULL, what TEXT NOT NULL);
    CREATE INDEX rp_bank_log_owner ON rp_bank_log(owner, id);
    CREATE TABLE rp_economy_opened(id BIGINT NOT NULL PRIMARY KEY CHECK(id = 1));
    ]],
    [[CREATE TABLE rp_trades(id INTEGER PRIMARY KEY, at INTEGER NOT NULL, first INTEGER NOT NULL,
        second INTEGER NOT NULL, given TEXT NOT NULL, taken TEXT NOT NULL)]],
})

-- ---- shared ----
function able(player)
    return isElement(player) and isPlayerSpawned(player) and not isPlayerDead(player)
end

function itemName(item)
    return ITEMS[item] and ITEMS[item].name or item
end
-- a stack's name with what is to be said of it: "Siekiera (stan 40%)"
function stackName(stack)
    local state = exports.rp_inventory:stackState(stack)
    return itemName(stack.item) .. (state ~= "" and " (" .. state .. ")" or "")
end

-- a whole number from 1 to `most` out of what a player typed, or nil
function amountOf(typed, most)
    local amount = math.tointeger(tonumber(typed))
    if amount and amount >= 1 and amount <= most then return amount end
end

function tell(player, text)
    if isElement(player) then exports.rp_chat:notice(player, text) end
end

-- the character's things were changed from here: an open inventory shows it
function inventoryChanged(player)
    if isElement(player) then exports.rp_inventory:changed(player) end
end

-- what is in a container, inside async()
function things(key)
    local promise, resolve = createPromise()
    getContainerItems(key, function(ok, stacks, info) resolve(ok, stacks, info) end)
    return await(promise)
end

-- ---- the windows of the bank and the merchant ----
-- close enough to the place whose window it is (the server decided that much about E; a window stays open longer)
function nearSpot(player, kind)
    local spot = spots[kind]
    local x, y, z = getPlayerPosition(player)
    return spot ~= nil and x and getPlayerDimension(player) == 0 and
        (x - spot[1]) ^ 2 + (y - spot[2]) ^ 2 + (z - spot[3]) ^ 2 <= 450 * 450 or false
end

function show(player, p, data)
    data.message = p.message or ""
    if p.shown then
        setUIData(player, WINDOWS[p.window], data)
    else
        p.shown = true
        showUI(player, WINDOWS[p.window], { data = data })
    end
end

function say(player, p, message)
    p.message = message
    if p.shown then setUIData(player, WINDOWS[p.window], { message = message }) end
end

function closeWindow(player, p)
    if p.shown and isElement(player) then hideUI(player, WINDOWS[p.window]) end
    p.window, p.shown, p.message = nil, false, nil
end

local function open(player, p, kind)
    if p.window then closeWindow(player, p) end
    p.window = kind
    REFRESH[kind](player, p)
end

addEventHandler("onPlayerInteract", function(object)
    local p = playing[source]
    if p and places[object] and able(source) then open(source, p, places[object]) end
end)

addEventHandler("onPlayerUIEvent", function(file, action, values)
    local p = playing[source]
    local kind = p and p.window
    if not kind or file ~= WINDOWS[kind] then return end
    if action == "close" then return closeWindow(source, p) end
    if not able(source) or not nearSpot(source, kind) then return closeWindow(source, p) end
    if not p.busy then ACTIONS[kind](source, p, action, values) end
end)

setTimer(function()
    for player, p in pairs(playing) do
        if p.window and (not able(player) or not nearSpot(player, p.window)) then closeWindow(player, p) end
    end
end, 500, 0)

-- the setting of the server's map, e.g. "bank" -> bankValley
local function place(kind, label, prompt)
    local map = getServerMap()
    local x, y, z = tostring(get(kind .. map:sub(1, 1):upper() .. map:sub(2)) or ""):match(
        "^%s*(%S+)%s+(%S+)%s+(%S+)%s*$")
    x, y, z = tonumber(x), tonumber(y), tonumber(z)
    if not x or not y or not z then return end
    spots[kind] = { x, y, z }
    places[createWorldObject(x, y, z, { label = label, prompt = prompt, showRange = 5000 })] = kind
end

place("bank", "Bank", "Otwórz konto")
place("shop", "Kupiec", "Porozmawiaj z kupcem")

-- ---- the check of the money ----
-- Cash in every container and the bank, against the books. The two questions are asked one after the other from here,
-- so no transaction comes between them.
local function books(done)
    local cash
    countItems(COIN, function(ok, amount) cash = ok and amount or nil end)
    dbQuery("SELECT (SELECT COALESCE(SUM(balance), 0) FROM rp_bank) AS bank, " ..
        "(SELECT COALESCE(SUM(amount), 0) FROM rp_ledger) AS books", function(ok, rows)
            if not ok or not cash then return print("cannot check the money: " .. tostring(rows)) end
            done(cash, rows[1].bank, rows[1].books)
        end)
end

local function described(cash, bank, sum)
    return string.format("Gotówka %d + bank %d = %d, w księdze %d: %s", cash, bank, cash + bank, sum,
        cash + bank == sum and "zgadza się." or "RÓŻNICA " .. (cash + bank - sum) .. "!")
end

-- the money as it is now: into the server's log, and to `player` when one is given
function audit(player)
    books(function(cash, bank, sum)
        local line = described(cash, bank, sum)
        outputServerLog(line)
        if player and isElement(player) then exports.rp_chat:notice(player, line, "admin") end
    end)
    return true
end

-- Once in the world's life: coins that were there before the books began are written in as the opening.
dbQuery("SELECT 1 AS opened FROM rp_economy_opened", function(ok, rows)
    if not ok or rows[1] then return end
    books(function(cash, bank, sum)
        local statements = { { "INSERT INTO rp_economy_opened(id) VALUES(1)" } }
        if cash + bank ~= sum then
            statements[2] = exports.rp_inventory:ledgerStatement("opening", cash + bank - sum, 0, "before the books")
        end
        dbBatch(statements)
    end)
end)

local every = math.tointeger(tonumber(get("auditMinutes"))) or 10
if every > 0 then
    setTimer(function()
        books(function(cash, bank, sum)
            if cash + bank ~= sum then outputServerLog(described(cash, bank, sum)) end
        end)
    end, math.min(1440, every) * 60000, 0)
end

-- new money for a character, written into the books (for rp_admin, which checks who may). `by` hears how it went.
function grant(player, amount, by, note)
    local p = playing[player]
    amount = amountOf(amount, 1000000)
    if not p or not amount then return false end
    inventoryTransaction({ { "add", p.key, COIN, amount } },
        { exports.rp_inventory:ledgerStatement("admin", amount, p.id, note) }, function(ok, why)
            if ok then
                tell(player, "Dostajesz monety: " .. amount .. ".")
                inventoryChanged(player)
            end
            if by and isElement(by) then
                exports.rp_chat:notice(by, ok and ("Dodano monety: " .. amount .. " dla " .. p.name .. ".")
                    or ("Nie udało się: " .. why), "admin")
            end
        end)
    return true
end

-- ---- the way in and out ----
local function start(player)
    local id = exports.rp_characters:getCharacterId(player)
    if not id or (playing[player] and playing[player].id == id) then return end
    playing[player] = { id = id, name = exports.rp_characters:getCharacterName(player), key = "rp:character:" .. id }
end

addEventHandler("rp:characterEntered", function() start(source) end)
addEventHandler("onPlayerReady", function() start(source) end)
addEventHandler("onPlayerWasted", function()
    local p = playing[source]
    if p and p.window then closeWindow(source, p) end
end)
addEventHandler("onPlayerQuit", function() playing[source] = nil end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "/handel numer — handel z osobą obok (numery: /gracze); /handel tak, /handel nie")
end)
