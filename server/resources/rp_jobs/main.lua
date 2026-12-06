-- Jobs. The server knows where the job is and what it pays; a client only asks to use a place, and the platform has
-- checked that it is near enough before this script hears of it. Pay is written into the books (rp_economy checks
-- them) in the transaction that makes the coins.
local jobs = {}      -- player -> { kind, left = seconds, stops = { numbers }, at, pay, spot, zone }
local cooling = {}   -- "character kind" -> seconds until that job can be taken again
local objects = {}   -- the world's object -> "board" | "herald" | "woodyard" | "watch" | a stop's number
local stops = {}     -- number -> { x, y, z, name }
local spots = {}     -- "board" ... -> { x, y, z, zone }

local function number(name, least, most, otherwise)
    return math.max(least, math.min(most, math.tointeger(tonumber(get(name))) or otherwise))
end

local function tell(player, text)
    if isElement(player) then exports.rp_chat:notice(player, text) end
end

local function able(player)
    return isElement(player) and isPlayerSpawned(player) and not isPlayerDead(player)
end

local function clockText(seconds)
    return string.format("%d:%02d", seconds // 60, seconds % 60)
end

local function described(job)
    if job.kind == "courier" then
        return "Paczka → " .. stops[job.stops[1]].name .. " (" .. clockText(job.left) .. ")"
    elseif job.kind == "messenger" then
        return "Poselstwo " .. job.at .. "/" .. #job.stops .. " → " .. stops[job.stops[job.at]].name .. " (" ..
            clockText(job.left) .. ")"
    elseif job.kind == "wood" then
        return "Rąbiesz drewno (" .. job.left .. " s)"
    end
    return "Warta (" .. job.left .. " s)"
end

-- what somebody at work holds, as the game's own items
local TOOLS = { wood = "StoneAxe", watch = "SimpleTorch" }

-- nil: the work is over, and so is its bar, if it had one
local function show(player, job)
    exports.rp_ui:setTask(player, job and described(job) or "")
    exports.rp_inventory:showInHand(player, job and TOOLS[job.kind] or false)
    if not job then exports.rp_ui:endWork(player, "job") end
end

local function cool(player, kind)
    local id = exports.rp_characters:getCharacterId(player)
    local seconds = number("cooldownSeconds", 0, 3600, 30)
    if id and seconds > 0 then cooling[id .. " " .. kind] = seconds end
end

local function finish(player, why)
    local job = jobs[player]
    if not job then return end
    jobs[player] = nil
    if isElement(player) then show(player, nil) end
    if why then tell(player, why) end
end

-- whether the character may start a job of this kind now; says why not
local function mayStart(player, kind)
    local id = exports.rp_characters:getCharacterId(player)
    if not id or not able(player) then return false end
    if jobs[player] then
        tell(player, "Masz już zadanie (/praca). /praca stop je porzuca.")
        return false
    end
    local wait = cooling[id .. " " .. kind]
    if wait then
        tell(player, "Na tę pracę poczekaj jeszcze " .. wait .. " s.")
        return false
    end
    return true
end

local function begin(player, job)
    jobs[player] = job
    show(player, job)
end

local function distance(a, b)
    return math.sqrt((a.x - b.x) ^ 2 + (a.y - b.y) ^ 2 + (a.z - b.z) ^ 2)
end

-- ---- pay ----
-- The job is over before the pay is on its way, so it cannot be paid twice. A courier's or a messenger's that cannot
-- be paid (no room) is back, to be handed in again; work that cannot be paid is lost.
local function pay(player, job, operations, statements, said)
    jobs[player] = nil
    show(player, nil)
    local id = exports.rp_characters:getCharacterId(player)
    cool(player, job.kind)
    inventoryTransaction(operations, statements, function(ok, why)
        if not isElement(player) then return end
        if ok then
            tell(player, said)
            exports.rp_inventory:changed(player)
            return
        end
        if why ~= "full" and why ~= "too-heavy" then print("cannot pay a job: " .. why) end
        if not job.stops or jobs[player] or exports.rp_characters:getCharacterId(player) ~= id then
            return tell(player, "Nie zmieścisz zapłaty: przepada.")
        end
        cooling[id .. " " .. job.kind] = nil
        job.left, job.at = math.max(job.left, 60), #job.stops
        tell(player, "Nie zmieścisz zapłaty. Zrób miejsce i oddaj jeszcze raz.")
        begin(player, job)
    end)
end

local function payCoins(player, job, coins, what)
    local id = exports.rp_characters:getCharacterId(player)
    pay(player, job, { { "add", "rp:character:" .. id, "coin", coins } },
        { exports.rp_inventory:ledgerStatement("job", coins, id, what) }, "Zapłata: " .. coins .. " monet.")
end

-- ---- the places ----
local function courier(player)
    if #stops == 0 or not mayStart(player, "courier") then return end
    local target = math.random(#stops)
    local far = distance(spots.board, stops[target])
    begin(player, { kind = "courier", stops = { target }, at = 1, left = number("courierSeconds", 10, 3600, 180),
        pay = number("courierPay", 0, 10000, 8) + math.floor(far / 200) })
    tell(player, "Paczka dla miejsca: " .. stops[target].name .. ". Zapłata na miejscu: " .. jobs[player].pay ..
        " monet.")
end

local function messenger(player)
    if #stops < 2 or not mayStart(player, "messenger") then return end
    local route = {}
    for i = 1, #stops do route[i] = i end
    for i = #route, 2, -1 do
        local j = math.random(i)
        route[i], route[j] = route[j], route[i]
    end
    local far, from = 0, spots.herald
    for _, stop in ipairs(route) do
        far = far + distance(from, stops[stop])
        from = stops[stop]
    end
    begin(player, { kind = "messenger", stops = route, at = 1, left = number("messengerSeconds", 10, 3600, 300),
        pay = number("messengerPay", 0, 10000, 20) + math.floor(far / 300) })
    tell(player, "Zanieś wieści po kolei, najpierw: " .. stops[route[1]].name .. ".")
end

local function atStop(player, stop)
    local job = jobs[player]
    if not job or not job.stops then return tell(player, "Nic tu teraz nie masz do oddania.") end
    if job.stops[job.at] ~= stop then return tell(player, "To nie tutaj: " .. stops[job.stops[job.at]].name .. ".") end
    if job.at < #job.stops then
        job.at = job.at + 1
        tell(player, "Dalej: " .. stops[job.stops[job.at]].name .. ".")
        return show(player, job)
    end
    payCoins(player, job, job.pay, job.kind)
end

local function work(player, kind, spot, seconds)
    if not mayStart(player, kind) then return end
    begin(player, { kind = kind, left = seconds, spot = spot })
    -- chopping wood is a work of the hands: it has its bar and the character stands; a watch is walked about
    if kind == "wood" and not exports.rp_ui:startWork(player, "job", "Rąbiesz drewno", seconds, true) then
        return finish(player, "Najpierw skończ to, co robisz.")
    end
    tell(player, "Praca trwa " .. seconds .. " s. Nie odchodź.")
end

local function watch(player)
    local faction = tostring(get("watchFaction"))
    local mine = exports.rp_factions:getFaction(player)
    if faction ~= "" and (not mine or mine.key ~= faction) then
        return tell(player, "Wartę pełni tylko Straż.")
    end
    work(player, "watch", "watch", number("watchSeconds", 5, 3600, 60))
end

addEventHandler("onPlayerInteract", function(object)
    local what = objects[object]
    if not what or not able(source) then return end
    if what == "board" then
        courier(source)
    elseif what == "herald" then
        messenger(source)
    elseif what == "woodyard" then
        work(source, "wood", "woodyard", number("woodSeconds", 5, 3600, 15))
    elseif what == "watch" then
        watch(source)
    else
        atStop(source, what)
    end
end)

-- who walks away from their work gives it up
addEventHandler("onPlayerLeaveZone", function(zone)
    local job = jobs[source]
    if job and job.spot and spots[job.spot].zone == zone then finish(source, "Odchodzisz: praca przerwana.") end
end)

local function completeWork(player, job)
    if not isPlayerInZone(player, spots[job.spot].zone) then return finish(player, "Za daleko: praca przerwana.") end
    local id = exports.rp_characters:getCharacterId(player)
    -- the work wears the tool, when the character has one of its own (else a lent one is used)
    if job.kind == "watch" then
        exports.rp_inventory:wearTool(player, "torch", number("watchWear", 0, 1000, 5))
        return payCoins(player, job, number("watchPay", 0, 10000, 12), "watch")
    end
    exports.rp_inventory:wearTool(player, "axe", number("woodWear", 0, 1000, 5))
    local yield = number("woodYield", 1, 100, 3)
    pay(player, job, { { "add", "rp:character:" .. id, "wood", yield } }, nil, "Masz drewno: " .. yield .. " szt.")
end

addEventHandler("rp:workCancelled", function(kind)
    local job = jobs[source]
    if kind ~= "job" or not job then return end
    cool(source, job.kind)
    finish(source, "Zadanie porzucone.")
end)

-- once a second: the work goes on, the clocks of the jobs count down, those who cannot do them give them up
setTimer(function()
    for key, seconds in pairs(cooling) do
        cooling[key] = seconds > 1 and seconds - 1 or nil
    end
    local going = {}
    for player, job in pairs(jobs) do going[#going + 1] = { player, job } end
    for _, one in ipairs(going) do
        local player, job = one[1], one[2]
        if jobs[player] == job then
            if not able(player) then
                finish(player, "Zadanie przerwane.")
            else
                job.left = job.left - 1
                if job.left > 0 then
                    show(player, job)
                elseif job.spot then
                    completeWork(player, job)
                else
                    cool(player, job.kind)
                    finish(player, "Czas minął: zadanie przepadło.")
                end
            end
        end
    end
end, 1000, 0)

-- ---- the way in and out ----
addEventHandler("onPlayerWasted", function() finish(source, "Zadanie przerwane.") end)
addEventHandler("onPlayerQuit", function() finish(source) end)

-- the jobs end with this resource, and so does what the HUD says about them
addEventHandler("onResourceStop", function()
    for player in pairs(jobs) do show(player, nil) end
end)

addCommandHandler("praca", function(player, _, word)
    local job = jobs[player]
    if word == "stop" then
        if not job then return tell(player, "Nie masz teraz zadania.") end
        cool(player, job.kind)
        return finish(player, "Zadanie porzucone.")
    end
    tell(player, job and described(job) or "Nie masz teraz zadania. Szukaj tablicy kurierskiej, herolda, drwalni.")
end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "/praca — twoje zadanie, /praca stop — porzuć je")
end)

-- ---- the places of the server's map ----
local function ofMap(what)
    local map = getServerMap()
    return tostring(get(what .. map:sub(1, 1):upper() .. map:sub(2)) or "")
end

local function point(text)
    local x, y, z, rest = text:match("^%s*(%S+)%s+(%S+)%s+(%S+)%s*(.-)%s*$")
    x, y, z = tonumber(x), tonumber(y), tonumber(z)
    if x and y and z then return { x = x, y = y, z = z, name = rest } end
end

local function place(what, label, prompt, zone)
    local spot = point(ofMap(what))
    if not spot then return end
    spots[what] = spot
    objects[createWorldObject(spot.x, spot.y, spot.z, { label = label, prompt = prompt, showRange = 5000 })] = what
    if zone then spot.zone = createZone(spot.x, spot.y, spot.z, zone) end
end

place("board", "Tablica kurierska", "Weź paczkę")
place("herald", "Herold", "Zostań posłańcem")
place("woodyard", "Drwalnia", "Rąb drewno", 600)
place("watch", "Posterunek", "Pełnij wartę", 800)
for part in ofMap("stops"):gmatch("[^;]+") do
    local stop = point(part)
    if stop and stop.name ~= "" then
        stops[#stops + 1] = stop
        objects[createWorldObject(stop.x, stop.y, stop.z, { label = stop.name, prompt = "Dostarcz", showRange = 20000 })] =
            #stops
    end
end
