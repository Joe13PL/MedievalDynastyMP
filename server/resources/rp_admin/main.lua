-- The administration: who is staff, what they may do, and the doing of it. Commands (here) and the panel (panel.lua)
-- go through the same functions in DO, and each checks the permission and the other's level at that moment. Each
-- returns whether it was done and what to say about it.
local mutes = {}   -- account (lower case) -> os.time() until which it may not talk
DO = {}            -- the actions: DO.name(actor, ...) -> ok, text

dbMigrate({
    [[
    CREATE TABLE rp_admin_log(id INTEGER PRIMARY KEY, at INTEGER NOT NULL, actor TEXT NOT NULL, action TEXT NOT NULL,
        target TEXT NOT NULL, detail TEXT NOT NULL);
    CREATE TABLE rp_admin_mutes(account VARCHAR(64) PRIMARY KEY, until_ INTEGER NOT NULL);
    CREATE TABLE rp_admin_setup(id BIGINT NOT NULL PRIMARY KEY CHECK(id = 1));
    ]],
})

-- ---- who may what ----
local MODERATOR = { "rp.admin.panel", "rp.admin.kick", "rp.admin.mute", "rp.admin.ban", "rp.admin.tp",
    "rp.admin.heal", "rp.admin.announce", "rp.admin.log" }

-- the groups get their permissions once; later changes (console, /uprawnienie) stay
dbQuery("SELECT 1 AS done FROM rp_admin_setup", function(ok, rows)
    if not ok or rows[1] then return end
    local fine, problem = pcall(function()
        for _, permission in ipairs(MODERATOR) do setGroupPermission("moderator", permission, true) end
        setGroupPermission("admin", "rp.*", true)
    end)
    if not fine then return print("cannot set the staff's permissions: " .. tostring(problem)) end
    dbQuery("INSERT OR IGNORE INTO rp_admin_setup(id) VALUES(1)")
    print("staff groups: moderator and admin. The first admin: group <account> add admin")
end)

local function level(player)
    local highest = 0
    for _, group in ipairs(getPlayerGroups(player)) do
        if group == "admin" then return 2 end
        if group == "moderator" then highest = 1 end
    end
    return highest
end

function may(player, permission)
    return hasPermission(player, "rp." .. permission)
end

-- whether the actor may act on the other: themselves, or somebody of a lower level
local function above(actor, target)
    return actor == target or level(actor) > level(target)
end

-- ---- names, the log ----
function label(player)
    local name = exports.rp_characters:getCharacterName(player) or getPlayerName(player)
    local account = getPlayerAccount(player)
    return name .. (account and (" [" .. account .. "]") or "")
end

local function who(actor)
    return getPlayerAccount(actor) or getPlayerName(actor)
end

local function record(actor, action, target, detail)
    local by = who(actor)
    outputServerLog(by .. ": " .. action .. " " .. target .. (detail and detail ~= "" and (" (" .. detail .. ")") or ""))
    dbQuery("INSERT INTO rp_admin_log(at, actor, action, target, detail) VALUES(?, ?, ?, ?, ?)",
        { os.time(), by, action, target, detail or "" })
end

-- the latest entries of the log, the newest first
function lastRecords(count, done)
    dbQuery("SELECT at, actor, action, target, detail FROM rp_admin_log ORDER BY id DESC LIMIT ?", { count },
        function(ok, rows)
            if not ok then return print("cannot read the log: " .. rows) end
            local lines = {}
            for i, row in ipairs(rows) do
                lines[i] = os.date("%d.%m %H:%M", row.at) .. " " .. row.actor .. ": " .. row.action .. " " ..
                    row.target .. (row.detail ~= "" and (" (" .. row.detail .. ")") or "")
            end
            done(lines)
        end)
end

-- the player with this number (getPlayerID), wherever they are: also in the menu or choosing a character
function anyPlayer(number)
    number = math.tointeger(tonumber(number))
    for _, player in ipairs(getPlayers()) do
        if getPlayerID(player) == number then return player end
    end
end

function say(player, text)
    if isElement(player) then exports.rp_chat:notice(player, text, "admin") end
end

-- ---- checks shared by the actions ----
local NO = "Brak uprawnień."

local function onTarget(actor, permission, target)
    if not may(actor, permission) then return NO end
    if not target or not isElement(target) then return "Nie ma takiego gracza (numery: /gracze, panel F4)." end
    if not above(actor, target) then return "Nie na kimś równym ani wyższym od ciebie." end
end

local function inWorld(player)
    return isPlayerSpawned(player) and not isPlayerDead(player)
end

local function minutesOf(typed)
    local minutes = math.tointeger(tonumber(typed))
    if minutes and minutes >= 0 and minutes <= 10 * 366 * 24 * 60 then return minutes end
end

local function lasting(minutes)
    return minutes == 0 and "na zawsze" or ("na " .. minutes .. " min")
end

-- ---- punishments ----
function DO.kick(actor, target, reason)
    local no = onTarget(actor, "admin.kick", target)
    if no then return false, no end
    local name = label(target)
    record(actor, "kick", name, reason)
    kickPlayer(target, "Wyrzucenie z serwera" .. (reason ~= "" and (": " .. reason) or "") .. ".")
    return true, "Wyrzucenie: " .. name .. "."
end

-- whether the actor may ban for this long
local function banLength(actor, minutes)
    if not minutes then return "Podaj czas w minutach (0 = na zawsze)." end
    local most = math.tointeger(tonumber(get("modBanMinutes"))) or 10080
    if (minutes == 0 or minutes > most) and not may(actor, "admin.longban") then
        return "Możesz banować najwyżej na " .. most .. " min."
    end
end

function DO.ban(actor, target, typed, reason, address)
    local no = onTarget(actor, "admin.ban", target)
    if no then return false, no end
    local minutes = minutesOf(typed)
    no = banLength(actor, minutes)
    if no then return false, no end
    if address and not may(actor, "admin.banip") then return false, "Adresu nie możesz zablokować." end
    if reason == "" then return false, "Podaj powód." end
    local name = label(target)
    if not banPlayer(target, minutes, reason, { address = address == true }) then
        return false, "Nie ma czego zablokować: ta osoba nie ma konta."
    end
    record(actor, address and "ban+ip" or "ban", name, lasting(minutes) .. ": " .. reason)
    return true, "Ban " .. lasting(minutes) .. ": " .. name .. "."
end

-- an account that is not on the server (its level cannot be asked, so this is for those who may ban for long)
function DO.banAccount(actor, account, typed, reason)
    if not may(actor, "admin.ban") then return false, NO end   -- before anything is said about the account
    local online = getAccountPlayer(account)
    if online then return DO.ban(actor, online, typed, reason) end
    if not may(actor, "admin.longban") then return false, "Konta, którego nie ma na serwerze, banuje administrator." end
    local minutes = minutesOf(typed)
    if not minutes then return false, "Podaj czas w minutach (0 = na zawsze)." end
    if reason == "" then return false, "Podaj powód." end
    if not pcall(banAccount, account, minutes, reason) then return false, "To nie jest nazwa konta." end
    record(actor, "ban", account, lasting(minutes) .. ": " .. reason)
    return true, "Ban " .. lasting(minutes) .. ": konto " .. account .. "."
end

function DO.unban(actor, target)
    if not may(actor, "admin.unban") then return false, NO end
    if not unban(target) then return false, "Nie ma takiego bana." end
    record(actor, "unban", target)
    return true, "Ban zdjęty: " .. target .. "."
end

function DO.mute(actor, target, typed, reason)
    local no = onTarget(actor, "admin.mute", target)
    if no then return false, no end
    local minutes = minutesOf(typed)
    if not minutes or minutes < 1 or minutes > 7 * 24 * 60 then return false, "Wyciszenie: od 1 do 10080 minut." end
    local account = getPlayerAccount(target)
    if not account then return false, "Ta osoba nie ma konta." end
    local untilWhen = os.time() + minutes * 60
    mutes[account:lower()] = untilWhen
    dbQuery("INSERT INTO rp_admin_mutes(account, until_) VALUES(?, ?) " ..
        "ON CONFLICT(account) DO UPDATE SET until_ = excluded.until_", { account:lower(), untilWhen })
    record(actor, "mute", label(target), minutes .. " min" .. (reason ~= "" and (": " .. reason) or ""))
    say(target, "Masz wyciszenie na " .. minutes .. " min" .. (reason ~= "" and (": " .. reason) or "") .. ".")
    return true, "Wyciszenie na " .. minutes .. " min: " .. label(target) .. "."
end

function DO.unmute(actor, target)
    local no = onTarget(actor, "admin.mute", target)
    if no then return false, no end
    local account = getPlayerAccount(target)
    if not account or not mutes[account:lower()] then return false, "Nie ma wyciszenia." end
    mutes[account:lower()] = nil
    dbQuery("DELETE FROM rp_admin_mutes WHERE account = ?", { account:lower() })
    record(actor, "unmute", label(target))
    say(target, "Możesz znowu pisać.")
    return true, "Koniec wyciszenia: " .. label(target) .. "."
end

function mutedFor(player)
    local account = getPlayerAccount(player)
    local untilWhen = account and mutes[account:lower()]
    local left = untilWhen and untilWhen - os.time() or 0
    return left > 0 and math.ceil(left / 60) or nil
end

addEventHandler("rp:chatMessage", function()
    local left = mutedFor(source)
    if left then cancelEvent("Masz wyciszenie jeszcze " .. left .. " min.") end
end)

dbQuery("SELECT account, until_ FROM rp_admin_mutes", function(ok, rows)
    if not ok then return print("cannot read the mutes: " .. rows) end
    for _, row in ipairs(rows) do
        if row.until_ > os.time() then mutes[row.account] = row.until_ end
    end
end)

-- ---- where people are ----
local function moveTo(player, x, y, z, yaw, dimension)
    setPlayerDimension(player, dimension)
    return spawnPlayer(player, { x = x, y = y, z = z, yaw = yaw or 0 })
end

-- next to somebody
local function beside(player, other)
    local x, y, z = getPlayerPosition(other)
    if not x then return false end
    return moveTo(player, x + 120, y, z + 20, getPlayerRotation(other) or 0, getPlayerDimension(other))
end

-- Moving brings back the dead (spawnPlayer), so the dead are not moved: they are brought back with revive.
function DO.goto_(actor, target)
    if not may(actor, "admin.tp") then return false, NO end
    if not target or not isElement(target) then return false, "Nie ma takiego gracza." end
    if not inWorld(actor) then return false, "Teleport tylko dla żywej postaci w świecie." end
    if not beside(actor, target) then return false, "Ta osoba nie jest w świecie." end
    record(actor, "tp", label(target))
    return true, "Teleport do: " .. label(target) .. "."
end

function DO.bring(actor, target)
    local no = onTarget(actor, "admin.tp", target)
    if no then return false, no end
    if not inWorld(target) then return false, "Ta osoba nie żyje albo nie jest w świecie." end
    if not beside(target, actor) then return false, "Nie wiadomo, gdzie jesteś." end
    record(actor, "tphere", label(target))
    say(target, "Teleport przez administrację.")
    return true, "Przeniesiono do ciebie: " .. label(target) .. "."
end

-- a coordinate the server takes, or nil: also for numbers as large as "1e999"
local function coordinate(typed)
    local value = tonumber(typed)
    if value and value >= -1e8 and value <= 1e8 then return value end
end

function DO.place(actor, x, y, z)
    if not may(actor, "admin.tp") then return false, NO end
    x, y, z = coordinate(x), coordinate(y), coordinate(z)
    if not x or not y or not z then return false, "Użycie: /tp numer albo /tp x y z" end
    if not inWorld(actor) then return false, "Teleport tylko dla żywej postaci w świecie." end
    moveTo(actor, x, y, z, getPlayerRotation(actor), getPlayerDimension(actor))
    record(actor, "tp", string.format("%.0f %.0f %.0f", x, y, z))
    return true, "Teleport."
end

function DO.startPoint(actor)
    if not may(actor, "admin.spawn") then return false, NO end
    local x, y, z = getPlayerPosition(actor)
    if not x or not inWorld(actor) then return false, "Stań tam, gdzie ma być start." end
    local map = getServerMap()
    exports.rp_characters:setStart(map, { x = x, y = y, z = z, yaw = getPlayerRotation(actor) or 0 })
    record(actor, "start", map, string.format("%.0f %.0f %.0f", x, y, z))
    return true, "Tu zaczynają teraz postacie na mapie " .. map .. "."
end

-- ---- health ----
function DO.heal(actor, target)
    local no = onTarget(actor, "admin.heal", target)
    if no then return false, no end
    if not exports.rp_needs:heal(target) then return false, "Martwą postać przywraca /ozyw." end
    record(actor, "heal", label(target))
    return true, "Pełne zdrowie: " .. label(target) .. "."
end

function DO.revive(actor, target)
    local no = onTarget(actor, "admin.heal", target)
    if no then return false, no end
    if not exports.rp_needs:revive(target) then return false, "Ta postać żyje albo jej nie ma." end
    record(actor, "revive", label(target))
    return true, "Postać wraca: " .. label(target) .. "."
end

-- ---- things and money ----
function DO.give(actor, target, item, typed)
    local no = onTarget(actor, "economy.give", target)
    if no then return false, no end
    local known = exports.rp_inventory:describeItems()[item or ""]
    local amount = math.tointeger(tonumber(typed))
    local id = exports.rp_characters:getCharacterId(target)
    if not known or not amount or amount < 1 or amount > 100000 or not id then
        return false, "Użycie: /daj numer przedmiot ile (np. bread, apple, water, wood, coin)"
    end
    record(actor, "give", label(target), item .. " x " .. amount)
    if item == "coin" then
        -- new money goes into the books
        exports.rp_economy:grant(target, amount, actor, "from " .. who(actor))
        return true, "Monety w drodze."
    end
    inventoryTransaction({ { "add", "rp:character:" .. id, item, amount } }, function(ok, why)
        if ok then
            exports.rp_inventory:changed(target)
            say(target, "Dostajesz: " .. amount .. " × " .. known.name .. ".")
        end
        say(actor, ok and "Dodano." or ("Nie udało się: " .. why))
    end)
    return true, "Dodaję: " .. amount .. " × " .. known.name .. "."
end

local FOUND = 15   -- the most /przedmiot names at once

function DO.findItem(actor, text)
    if not may(actor, "economy.give") then return false, NO end
    local wanted = text:lower()
    if #wanted < 2 then return false, "Użycie: /przedmiot część nazwy (np. chleb, axe)" end
    local found = {}
    for id, item in pairs(exports.rp_inventory:describeItems()) do
        if id:find(wanted, 1, true) or item.name:lower():find(wanted, 1, true) or item.name:find(text, 1, true) then
            found[#found + 1] = id .. " — " .. item.name
        end
    end
    table.sort(found)
    for i = 1, math.min(FOUND, #found) do say(actor, found[i]) end
    return true, #found == 0 and "Nic takiego." or ("Przedmiotów: " .. #found ..
        (#found > FOUND and " (pokazanych " .. FOUND .. ": wpisz więcej liter)." or "."))
end

function DO.faction(actor, target, key, rank)
    local no = onTarget(actor, "factions.set", target)
    if no then return false, no end
    if key == "brak" then key = nil end
    local result = exports.rp_factions:setFaction(target, key, rank)
    if not result then return false, "Nie ma takiej frakcji. /frakcje pokazuje listę." end
    record(actor, "faction", label(target), key and (key .. " " .. result) or "brak")
    return true, label(target) .. ": " .. (key and (key .. ", " .. result) or "bez frakcji") .. "."
end

-- ---- the staff ----
function DO.group(actor, account, how, group)
    if not may(actor, "admin.group") then return false, NO end
    if (how ~= "dodaj" and how ~= "usun") or not account or not group then
        return false, "Użycie: /grupa konto dodaj|usun grupa"
    end
    local change = how == "dodaj" and addAccountGroup or removeAccountGroup
    local fine = pcall(change, account, group, function(ok, result)
        if ok then
            record(actor, "group", account, how .. " " .. group)
            say(actor, "Grupy konta " .. account .. ": " .. (#result > 0 and table.concat(result, ", ") or "żadne"))
        else
            say(actor, "Nie udało się: " .. result)
        end
    end)
    if not fine then return false, "Zła nazwa konta albo grupy." end
    return true, "Zmieniam grupy..."
end

function DO.permission(actor, group, permission, how)
    if not may(actor, "admin.group") then return false, NO end
    if not group then return false, "Użycie: /uprawnienie grupa [uprawnienie dodaj|usun]" end
    if permission then
        if how ~= "dodaj" and how ~= "usun" then return false, "Na końcu: dodaj albo usun." end
        if not pcall(setGroupPermission, group, permission, how == "dodaj") then return false, "Zła nazwa." end
        record(actor, "permission", group, how .. " " .. permission)
    end
    local fine, list = pcall(getGroupPermissions, group)
    if not fine then return false, "Zła nazwa grupy." end
    return true, group .. " może: " .. (#list > 0 and table.concat(list, ", ") or "nic")
end

-- ---- the world and words to all ----
function DO.time(actor, hour, minute)
    if not may(actor, "admin.world") then return false, NO end
    hour, minute = math.tointeger(tonumber(hour)), math.tointeger(tonumber(minute or 0))
    if not hour or hour < 0 or hour > 23 or not minute or minute < 0 or minute > 59 then
        return false, "Użycie: /czas godzina [minuta]"
    end
    exports.rp_world:setTime(hour, minute)
    record(actor, "time", string.format("%02d:%02d", hour, minute))
    return true, "Czas ustawiony."
end

local SEASONS = { wiosna = "spring", lato = "summer", jesien = "autumn", ["jesień"] = "autumn", zima = "winter" }

function DO.season(actor, name)
    if not may(actor, "admin.world") then return false, NO end
    local season = SEASONS[tostring(name or ""):lower()]
    if not season then return false, "Użycie: /pora wiosna|lato|jesien|zima" end
    if not exports.rp_world:setSeason(season) then return false, "Świat jeszcze nie ma swoich dni." end
    record(actor, "season", season)
    return true, "Pora roku ustawiona: pierwszy dzień."
end

function DO.announce(actor, text)
    if not may(actor, "admin.announce") then return false, NO end
    if text == "" then return false, "Użycie: /ogloszenie tekst" end
    for _, player in ipairs(getPlayers()) do say(player, "Ogłoszenie: " .. text) end
    record(actor, "announce", "", text)
    return true, "Ogłoszono."
end

function DO.demolish(actor)
    if not may(actor, "admin.buildings") then return false, NO end
    local gone, reason = exports.rp_building:demolishNear(actor)
    if not gone then return false, reason or "W promieniu 20 m nie ma budynku." end
    record(actor, "demolish", gone)
    return true, "Rozebrano: " .. gone .. "."
end

function DO.removeFurniture(actor)
    if not may(actor, "admin.buildings") then return false, NO end
    local gone = exports.rp_furniture:removeNear(actor)
    if not gone then return false, "W promieniu 5 m nie ma mebla." end
    record(actor, "furniture", gone)
    return true, "Usunięto: " .. gone .. "."
end

-- ---- commands ----
local function done(player, _, text)
    if text then say(player, text) end
end

-- /name, run through DO with the words after it; those without any staff permission hear nothing new
local function command(name, with)
    addCommandHandler(name, function(player, _, ...)
        if not exports.rp_characters:getCharacterName(player) then return end
        if level(player) == 0 and not may(player, "admin.panel") then return say(player, NO) end
        done(player, with(player, ...))
    end)
end

local function rest(...)
    return table.concat({ ... }, " ")
end

command("kick", function(actor, number, ...) return DO.kick(actor, anyPlayer(number), rest(...)) end)
command("ban", function(actor, target, minutes, ...)
    local player = anyPlayer(target)
    if player then return DO.ban(actor, player, minutes, rest(...)) end
    if not target then return false, "Użycie: /ban numer|konto minuty powód" end
    return DO.banAccount(actor, target, minutes, rest(...))
end)
command("banip", function(actor, number, minutes, ...)
    return DO.ban(actor, anyPlayer(number), minutes, rest(...), true)
end)
command("unban", function(actor, target)
    if not target then return false, "Użycie: /unban konto|adres" end
    return DO.unban(actor, target)
end)
command("bany", function(actor)
    if not may(actor, "admin.ban") then return false, NO end
    local list = getBans()
    for i = 1, math.min(10, #list) do
        local ban = list[i]
        say(actor, (ban.account or ban.address) .. (ban.until_ > 0 and (" do " .. os.date("%d.%m %H:%M", ban.until_))
            or " na zawsze") .. " (" .. (ban.reason or "") .. ")")
    end
    return true, "Banów: " .. #list .. "."
end)
command("mute", function(actor, number, minutes, ...) return DO.mute(actor, anyPlayer(number), minutes, rest(...)) end)
command("unmute", function(actor, number) return DO.unmute(actor, anyPlayer(number)) end)
command("tp", function(actor, a, b, c)
    if b then return DO.place(actor, a, b, c) end
    return DO.goto_(actor, anyPlayer(a))
end)
command("tphere", function(actor, number) return DO.bring(actor, anyPlayer(number)) end)
command("heal", function(actor, number)
    return DO.heal(actor, number and anyPlayer(number) or (not number and actor) or nil)
end)
command("ozyw", function(actor, number) return DO.revive(actor, anyPlayer(number)) end)
command("daj", function(actor, number, item, amount) return DO.give(actor, anyPlayer(number), item, amount) end)
-- with the game's catalog there are hundreds of items: /przedmiot finds the name /daj takes
command("przedmiot", function(actor, ...) return DO.findItem(actor, rest(...)) end)
command("ustawfrakcje", function(actor, number, key, rank)
    return DO.faction(actor, anyPlayer(number), key, rank)
end)
command("grupa", function(actor, account, how, group) return DO.group(actor, account, how, group) end)
command("uprawnienie", function(actor, group, permission, how) return DO.permission(actor, group, permission, how) end)
command("punktstartu", function(actor) return DO.startPoint(actor) end)
command("czas", function(actor, hour, minute) return DO.time(actor, hour, minute) end)
command("pora", function(actor, name) return DO.season(actor, name) end)
command("rozbierz", function(actor) return DO.demolish(actor) end)
command("usunmebel", function(actor) return DO.removeFurniture(actor) end)
command("ogloszenie", function(actor, ...) return DO.announce(actor, rest(...)) end)
command("salda", function(actor)
    if not may(actor, "admin.log") then return false, NO end
    exports.rp_economy:audit(actor)
    return true
end)
command("dziennik", function(actor)
    if not may(actor, "admin.log") then return false, NO end
    lastRecords(10, function(lines)
        for i = #lines, 1, -1 do say(actor, lines[i]) end
        if #lines == 0 then say(actor, "Dziennik jest pusty.") end
    end)
    return true
end)
command("pozycja", function(actor)
    local x, y, z = getPlayerPosition(actor)
    if not x then return false, "Nie wiadomo, gdzie jesteś." end
    local text = string.format("%.0f %.0f %.0f, obrót %.0f, wymiar %d", x, y, z, getPlayerRotation(actor) or 0,
        getPlayerDimension(actor))
    outputServerLog("position of " .. label(actor) .. ": " .. text)
    return true, text
end)

addEventHandler("rp:help", function()
    if level(source) == 0 then return end
    exports.rp_chat:notice(source, "F4 /admin; /kick /ban /unban /bany /mute /unmute /tp /tphere /heal /ozyw " ..
        "/ogloszenie /dziennik /salda /pozycja", "admin")
    if level(source) == 2 then
        exports.rp_chat:notice(source, "/banip /daj /przedmiot /ustawfrakcje /grupa /uprawnienie /punktstartu /czas /rozbierz /usunmebel", "admin")
    end
end)
