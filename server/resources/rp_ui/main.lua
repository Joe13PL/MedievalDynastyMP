-- Shows the HUD to whoever has a character in the world, and keeps its numbers: the players, the world's time, and as
-- other resources say, the place they are in (setPlace) and what they are doing (setTask).
local WINDOW = "ui/hud.rml"
local shown = {}
local places = {}   -- player -> the name of the place they are in
local tasks = {}    -- player -> what they are doing (a job)
local clock = ""    -- the time as it was last shown
local calendar = ""  -- the season and the day, as the world says them (setCalendar)

local function time()
    local hour, minute = getWorldTime()
    return hour and string.format("%02d:%02d", hour, minute) or ""
end

local function show(player, name)
    shown[player] = true
    showUI(player, WINDOW, { modal = false, data = { title = tostring(get("title")), name = name, online = #getPlayers(),
        time = time(), place = places[player] or "", task = tasks[player] or "", calendar = calendar } })
end

-- for a resource that names places: "" where there is no name
function setPlace(player, name)
    places[player] = name ~= "" and name or nil
    if shown[player] then setUIData(player, WINDOW, { place = places[player] or "" }) end
end

-- a line under the place: what the character is doing; "" for nothing
function setTask(player, text)
    text = text ~= "" and text or nil
    if tasks[player] == text then return end
    tasks[player] = text
    if shown[player] then setUIData(player, WINDOW, { task = text or "" }) end
end

-- ---- a work that takes its time ----
-- The bar at the bottom of the screen says what is being done and how far it is; the character stands until it is over.
-- Whoever does the work keeps its own time and rules: this is only the picture and the standing still. Backspace asks
-- to give it up (the event rp:workCancelled with the work's kind).
local WORK, STEP = "ui/work.rml", 0.2
local works = {}   -- player -> { kind, label, seconds, passed }
local burdened = {}   -- player -> true: carrying on the shoulder, the hands are not free (rp_inventory)

addEvent("rp:workCancelled")

local function progress(work)
    return { label = work.label, done = string.format("%.3f", math.min(1, work.passed / work.seconds)),
        left = math.max(1, math.ceil(work.seconds - work.passed)) }
end

local function giveUp(player)
    local work = works[player]
    if work then triggerEvent("rp:workCancelled", player, work.kind) end
end

-- kind: who works ("gathering", ...): only it ends the work. A new one of the same kind takes the old one's place.
-- swing: the character swings the tool in its hand meanwhile, as in the game. loaded: the work may be done with a log on
-- the shoulder (building: the log is the wood that goes into it). false: another work is going on, or a burden.
function startWork(player, kind, label, seconds, swing, loaded)
    seconds = tonumber(seconds)
    if not isElement(player) or type(kind) ~= "string" or not seconds or seconds <= 0 then return false end
    if burdened[player] and loaded ~= true then
        pcall(function() exports.rp_chat:notice(player, "Z ciężarem na ramieniu nic nie zrobisz. Odłóż go (I).") end)
        return false
    end
    local old = works[player]
    if old and old.kind ~= kind then return false end
    local work = { kind = kind, label = tostring(label), seconds = seconds, passed = 0 }
    works[player] = work
    setPlayerFrozen(player, true, swing == true)
    if old then
        setUIData(player, WORK, progress(work))
    else
        bindKey(player, "backspace", "down", giveUp)
        showUI(player, WORK, { modal = false, data = progress(work) })
    end
    return true
end

-- whether the character carries something on the shoulder: then no work can begin
function setBurden(player, on)
    if not isElement(player) then return false end
    burdened[player] = on == true or nil
    return true
end

-- the work of this kind is over, or given up
function endWork(player, kind)
    local work = works[player]
    if not work or work.kind ~= kind then return false end
    works[player] = nil
    if not isElement(player) then return true end
    unbindKey(player, "backspace", "down", giveUp)
    setPlayerFrozen(player, false)
    hideUI(player, WORK)
    return true
end

setTimer(function()
    for player, work in pairs(works) do
        if work.passed < work.seconds then
            work.passed = work.passed + STEP
            setUIData(player, WORK, progress(work))
        end
    end
end, math.floor(STEP * 1000), 0)

-- for the world: the season and the day, for everybody; "" for nothing
function setCalendar(text)
    text = tostring(text or "")
    if calendar == text then return end
    calendar = text
    for player in pairs(shown) do setUIData(player, WINDOW, { calendar = text }) end
end

setTimer(function()
    local now = time()
    if now == clock then return end
    clock = now
    for player in pairs(shown) do setUIData(player, WINDOW, { time = now }) end
end, 500, 0)

local function refresh()
    local online = #getPlayers()
    for player in pairs(shown) do setUIData(player, WINDOW, { online = online }) end
end

addEventHandler("rp:characterEntered", function(name) show(source, name) end)

-- after a restart of this resource: those already in the world
addEventHandler("onPlayerReady", function()
    local name = exports.rp_characters:getCharacterName(source)
    if name then show(source, name) end
end)

addEventHandler("onPlayerJoin", refresh)
addEventHandler("onPlayerQuit", function()
    shown[source], places[source], tasks[source], works[source], burdened[source] = nil, nil, nil, nil, nil
    setTimer(refresh, 100, 1)   -- while this runs, the leaver is still counted
end)
