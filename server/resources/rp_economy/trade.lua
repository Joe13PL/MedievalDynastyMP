-- Trade between two characters standing together: /handel number, then /handel tak. Each side picks what it gives,
-- both say they are ready, and both accept. The offers have a number: every change gives them a new one and takes
-- back both sides' ready and accept, and a button only counts for the number the player's window showed. So nobody
-- can change an offer at the last moment. The exchange is one transaction of all that both give: it happens whole or
-- not at all, also when something was eaten or dropped meanwhile.
local WINDOW = "ui/trade.rml"
local ASK_SECONDS = 30
local MOST_STACKS = 10    -- offered by one side

local requests = {}  -- who is asked -> { from, seconds }
local trades = {}    -- player -> the trade (the same table for both)
local open = {}      -- the trades going on -> true

local function range()
    return math.max(100, tonumber(get("tradeRange")) or 400)
end

local function together(a, b, slack)
    local x, y, z = getPlayerPosition(a)
    local bx, by, bz = getPlayerPosition(b)
    local reach = range() * (slack or 1)
    return x and bx and getPlayerDimension(a) == getPlayerDimension(b) and
        (x - bx) ^ 2 + (y - by) ^ 2 + (z - bz) ^ 2 <= reach * reach or false
end

local function other(t, player)
    return t.sides[1] == player and t.sides[2] or t.sides[1]
end

-- ---- the window ----
local function sortedIds(offer)
    local ids = {}
    for id in pairs(offer) do ids[#ids + 1] = id end
    table.sort(ids, function(a, b) return tonumber(a) < tonumber(b) end)
    return ids
end

local function listed(t, side)
    local rows = {}
    for _, id in ipairs(sortedIds(t.offer[side])) do
        local stack = t.bags[side][id]
        rows[#rows + 1] = { id = id, name = stack and itemName(stack.item) or "?", amount = t.offer[side][id] }
    end
    return rows
end

local function state(t, side)
    return t.accepted[side] and "akceptuje" or t.ready[side] and "gotowe" or "wybiera"
end

local function data(t, me)
    local them = other(t, me)
    local free = {}
    for _, stack in ipairs(t.lists[me]) do
        local id = tostring(stack.id)
        local left = stack.amount - (t.offer[me][id] or 0)
        if left > 0 then free[#free + 1] = { id = id, name = itemName(stack.item), amount = left } end
    end
    return {
        partner = playing[them] and playing[them].name or "?",
        version = tostring(t.version), bag = free, offer = listed(t, me), theirs = listed(t, them),
        myState = state(t, me), theirState = state(t, them),
        isReady = t.ready[me] == true,
        canAccept = (t.ready[me] and t.ready[them] and not t.accepted[me]) == true,
        message = t.message[me] or "",
    }
end

local function send(t)
    for _, side in ipairs(t.sides) do
        if isElement(side) then
            if t.shown[side] then
                setUIData(side, WINDOW, data(t, side))
            else
                t.shown[side] = true
                showUI(side, WINDOW, { data = data(t, side) })
            end
        end
    end
end

local function finish(t, first, second)
    if t.over then return end
    t.over = true
    open[t] = nil
    for i, side in ipairs(t.sides) do
        if trades[side] == t then trades[side] = nil end
        if isElement(side) then
            if t.shown[side] then hideUI(side, WINDOW) end
            local text = i == 1 and first or second or first
            if text then tell(side, text) end
        end
    end
end

local function unready(t)
    t.ready, t.accepted = {}, {}
end

local function changedOffer(t)
    t.version = t.version + 1
    unready(t)
end

local function signature(stacks)
    local parts = {}
    for i, stack in ipairs(stacks) do parts[i] = stack.id .. ":" .. stack.amount end
    return table.concat(parts, " ")
end

-- Reads what both carry now, then shows it. An offer of something that is no longer there (eaten, dropped) shrinks,
-- which is a change like any other.
local function refresh(t, always)
    local a, b = t.sides[1], t.sides[2]
    async(function()
        local first, second = playing[a], playing[b]
        if not first or not second then return end
        local ok1, mine = things(first.key)
        local ok2, theirs = things(second.key)
        if t.over or not ok1 or not ok2 then return end
        local changed = false
        for side, stacks in pairs({ [a] = mine, [b] = theirs }) do
            local bag = {}
            for _, stack in ipairs(stacks) do bag[tostring(stack.id)] = stack end
            t.bags[side], t.lists[side] = bag, stacks
            for id, amount in pairs(t.offer[side]) do
                local have = bag[id] and bag[id].amount or 0
                if amount > have and not t.executing then
                    t.offer[side][id] = have > 0 and have or nil
                    changed = true
                end
            end
        end
        if changed then
            changedOffer(t)
            for _, side in ipairs(t.sides) do t.message[side] = "Oferta się zmieniła: czegoś już nie ma." end
        end
        local now = signature(mine) .. "|" .. signature(theirs)
        if always or changed or now ~= t.signature then
            t.signature = now
            send(t)
        end
    end)
end

-- ---- the exchange ----
local FAILED = {
    ["full"] = "Ktoś z was nie ma na to wolnego miejsca.",
    ["too-heavy"] = "Ktoś z was tego nie udźwignie.",
    ["no-item"] = "Czegoś z oferty już nie ma.",
    ["not-enough"] = "Czegoś z oferty już nie ma.",
}

local function execute(t)
    local a, b = t.sides[1], t.sides[2]
    local first, second = playing[a], playing[b]
    local operations, given = {}, {}
    for _, side in ipairs(t.sides) do
        local from, to = playing[side].key, playing[other(t, side)].key
        local sum = {}
        for _, id in ipairs(sortedIds(t.offer[side])) do
            -- always the offered number, never "all": a stack that grew meanwhile gives only what was offered
            operations[#operations + 1] = { "move", from, math.tointeger(tonumber(id)), to, t.offer[side][id] }
            local item = t.bags[side][id].item
            sum[item] = (sum[item] or 0) + t.offer[side][id]
        end
        given[#given + 1] = sum
    end
    t.executing = true
    inventoryTransaction(operations, { {
        "INSERT INTO rp_trades(at, first, second, given, taken) VALUES(?, ?, ?, ?, ?)",
        { os.time(), first.id, second.id, toJSON(given[1]), toJSON(given[2]) },
    } }, function(ok, why)
        t.executing = false
        inventoryChanged(a)
        inventoryChanged(b)
        if ok then
            outputServerLog("trade: " .. first.name .. " gave " .. toJSON(given[1]) .. ", " .. second.name ..
                " gave " .. toJSON(given[2]))
            if t.over then   -- somebody left while it was on its way: what it did stays done
                tell(a, "Wymiana zakończona.")
                return tell(b, "Wymiana zakończona.")
            end
            return finish(t, "Wymiana zakończona.")
        end
        if not FAILED[why] then print("cannot trade: " .. why) end
        if t.over then return end
        changedOffer(t)
        for _, side in ipairs(t.sides) do t.message[side] = FAILED[why] or "Wymiana się nie udała." end
        refresh(t, true)
    end)
end

-- ---- what the window asks ----
local function add(t, me, id, typed)
    local stack = t.bags[me] and t.bags[me][id]
    if not stack then return end
    local left = stack.amount - (t.offer[me][id] or 0)
    local amount = amountOf(typed, left)
    if not amount then
        t.message[me] = left > 0 and ("Podaj liczbę od 1 do " .. left .. ".") or "Wszystko jest już w ofercie."
        return send(t)
    end
    if not t.offer[me][id] and #sortedIds(t.offer[me]) >= MOST_STACKS then
        t.message[me] = "Więcej rzeczy naraz nie można."
        return send(t)
    end
    t.offer[me][id] = (t.offer[me][id] or 0) + amount
    changedOffer(t)
    t.message = {}
    send(t)
end

addEventHandler("onPlayerUIEvent", function(file, action, values)
    if file ~= WINDOW then return end
    local me, t = source, trades[source]
    if not t or t.executing then return end
    if action == "cancel" then
        return finish(t, "Handel przerwany przez: " .. (playing[me] and playing[me].name or "?") .. ".")
    end
    local them = other(t, me)
    if not (able(me) and able(them) and together(me, them, 1.5)) then
        return finish(t, "Handel przerwany: nie stoicie już obok siebie.")
    end
    local id = action:match("^add_(%d+)$")
    if id then return add(t, me, id, values.amount) end
    id = action:match("^remove_(%d+)$")
    if id then
        if t.offer[me][id] then
            t.offer[me][id] = nil
            changedOffer(t)
            t.message = {}
            send(t)
        end
        return
    end
    if action == "unready" then
        if t.ready[me] then
            t.ready[me] = nil
            t.accepted = {}
            send(t)
        end
        return
    end
    local what, number = action:match("^(%a+)_(%d+)$")
    if what ~= "ready" and what ~= "accept" then return end
    if tonumber(number) ~= t.version then
        t.message[me] = "Oferta się zmieniła: sprawdź ją jeszcze raz."
        return send(t)
    end
    t.message[me] = nil
    if what == "ready" then
        if not next(t.offer[me]) and not next(t.offer[them]) then
            t.message[me] = "Nikt jeszcze nic nie daje."
        else
            t.ready[me] = true
        end
        return send(t)
    end
    if not (t.ready[me] and t.ready[them]) then return send(t) end
    t.accepted[me] = true
    if t.accepted[them] then return execute(t) end
    send(t)
end)

-- ---- asking ----
local function start(a, b)
    local t = {
        sides = { a, b }, offer = { [a] = {}, [b] = {} }, bags = {}, lists = {}, shown = {},
        ready = {}, accepted = {}, message = {}, version = 1,
        seconds = math.max(30, math.tointeger(tonumber(get("tradeSeconds"))) or 300),
    }
    trades[a], trades[b], open[t] = t, t, true
    for _, side in ipairs(t.sides) do
        closeWindow(side, playing[side])
        t.message[side] = "Wybierz, co dajesz. Każda zmiana oferty cofa zgody obu stron."
    end
    refresh(t, true)
end

local function canTrade(player)
    return playing[player] and able(player) and not trades[player]
end

addCommandHandler("handel", function(player, _, word)
    if not playing[player] then return end
    if not able(player) then return tell(player, "Teraz nie możesz handlować.") end
    if trades[player] then return tell(player, "Już handlujesz.") end
    local request = requests[player]
    if word == "nie" then
        requests[player] = nil
        if request and isElement(request.from) then tell(request.from, playing[player].name .. " nie chce handlować.") end
        return
    end
    if word == "tak" then
        requests[player] = nil
        if not request or not canTrade(request.from) then return tell(player, "Nikt teraz nie czeka na handel z tobą.") end
        if not together(player, request.from) then return tell(player, "Podejdź bliżej.") end
        return start(request.from, player)
    end
    local target = word and exports.rp_characters:findPlayer(word)
    if not target then return tell(player, "Użycie: /handel numer (numery: /gracze), potem /handel tak albo /handel nie") end
    if target == player then return tell(player, "Nie można handlować z samym sobą.") end
    if not canTrade(target) then return tell(player, "Ta osoba teraz nie może handlować.") end
    if not together(player, target) then return tell(player, "Podejdź bliżej.") end
    if request and request.from == target then   -- both asked each other
        requests[player] = nil
        return start(target, player)
    end
    requests[target] = { from = player, seconds = ASK_SECONDS }
    tell(target, playing[player].name .. " proponuje ci handel: /handel tak albo /handel nie")
    tell(player, "Propozycja handlu wysłana (" .. playing[target].name .. ").")
end)

setTimer(function()
    for player, request in pairs(requests) do
        request.seconds = request.seconds - 1
        if request.seconds <= 0 or not isElement(request.from) then requests[player] = nil end
    end
    local going = {}
    for t in pairs(open) do going[#going + 1] = t end
    for _, t in ipairs(going) do
        local a, b = t.sides[1], t.sides[2]
        t.seconds = t.seconds - 1
        if t.executing then
            -- the transaction is on its way: its answer ends the trade
        elseif not (able(a) and able(b) and together(a, b, 1.5)) then
            finish(t, "Handel przerwany: nie stoicie już obok siebie.")
        elseif t.seconds <= 0 then
            finish(t, "Handel przerwany: trwał zbyt długo.")
        else
            refresh(t)
        end
    end
end, 1000, 0)

addEventHandler("onPlayerWasted", function()
    local t = trades[source]
    if t and not t.executing then finish(t, "Handel przerwany.") end
end)

addEventHandler("onPlayerQuit", function()
    requests[source] = nil
    if trades[source] then finish(trades[source], "Handel przerwany: druga osoba wyszła.") end
end)
