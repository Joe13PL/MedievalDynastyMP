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
local acting = {}     -- player -> what this resource made the others see it doing: "work", "sit" or "gesture"
local sitting = {}    -- player -> true: sits on the ground (/siad)

-- what the others see the character doing (setPlayerActivity); why: what it is for, so that only that one ends it
local function act(player, key, why)
    if not isElement(player) then return end
    setPlayerActivity(player, key or false)   -- a key not on the platform's list stops here
    acting[player] = key and why or nil
end
local function stopActing(player, why)
    if acting[player] == why then act(player, nil) end
end

local standUp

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
-- the shoulder (building: the log is the wood that goes into it). activity: what the others see it doing (a key of
-- setPlayerActivity; nil: "swing" with a swing, else "craft"; false: nothing). false: another work is going on, or a
-- burden.
function startWork(player, kind, label, seconds, swing, loaded, activity)
    seconds = tonumber(seconds)
    if not isElement(player) or type(kind) ~= "string" or not seconds or seconds <= 0 then return false end
    if burdened[player] and loaded ~= true then
        pcall(function() exports.rp_chat:notice(player, "Z ciężarem na ramieniu nic nie zrobisz. Odłóż go (I).") end)
        return false
    end
    local old = works[player]
    if old and old.kind ~= kind then return false end
    if sitting[player] then standUp(player, true) end
    local work = { kind = kind, label = tostring(label), seconds = seconds, passed = 0 }
    works[player] = work
    setPlayerFrozen(player, true, swing == true)
    if activity == nil then activity = swing == true and "swing" or "craft" end
    if activity then
        if not pcall(act, player, activity, "work") then act(player, "craft", "work") end
    else
        stopActing(player, "work")
    end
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
    stopActing(player, "work")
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

-- ---- sitting on the ground and gestures: what the others see (setPlayerActivity) ----
local function notice(player, text)
    pcall(function() exports.rp_chat:notice(player, text) end)
end

local function getUp(player) standUp(player) end

-- quietly: another work takes its place, with nothing said
standUp = function(player, quietly)
    if not sitting[player] then return end
    sitting[player] = nil
    unbindKey(player, "backspace", "down", getUp)
    setPlayerFrozen(player, false)
    stopActing(player, "sit")
    if not quietly then notice(player, "Wstajesz.") end
end

addCommandHandler("siad", function(player)
    if not shown[player] then return end
    if sitting[player] then return standUp(player) end
    if isPlayerDead(player) then return notice(player, "Teraz twoja postać nic nie zrobi.") end
    if works[player] then return notice(player, "Najpierw skończ to, co robisz.") end
    if burdened[player] then return notice(player, "Z ciężarem na ramieniu nie usiądziesz. Odłóż go (I).") end
    sitting[player] = true
    setPlayerFrozen(player, true)
    act(player, "sit_ground", "sit")
    bindKey(player, "backspace", "down", getUp)
    notice(player, "Siadasz na ziemi. Backspace albo /siad — wstajesz.")
end)

-- the words after /gest, without Polish letters, and the game's gesture each one plays
local GESTURES = {
    { "czesc", "emote_hello" }, { "pa", "emote_goodbye" }, { "dzieki", "emote_thanks" }, { "brawo", "emote_bravo" },
    { "dobrze", "emote_goodjob" }, { "tak", "emote_yes" }, { "nie", "emote_no" }, { "przepraszam", "emote_sorry" },
    { "pomocy", "emote_help" }, { "tutaj", "emote_here" }, { "zamna", "emote_follow" }, { "chron", "emote_protect" },
    { "czekaj", "emote_stay" }, { "zejdz", "emote_aside" }, { "atak", "emote_attack" }, { "walcz", "emote_fight" },
    { "ranny", "emote_hurt" }, { "glodny", "emote_hungry" }, { "pic", "emote_thirsty" }, { "ladnie", "emote_lovely" },
    { "kocham", "emote_love" }, { "kamien", "emote_rock" }, { "papier", "emote_paper" }, { "nozyce", "emote_scissors" },
    { "psiakrew", "emote_damn" }, { "taniec", "emote_party" }, { "szal", "emote_partyhard" }, { "kura", "emote_chicken" },
    { "akuku", "emote_peekaboo" },
}
local GESTURE_SECONDS = 5
local gestured = {}   -- player -> its last gesture: { at = os.time() }

local function plain(text)
    text = string.lower(text)
    for from, to in pairs({ ["ą"] = "a", ["ć"] = "c", ["ę"] = "e", ["ł"] = "l", ["ń"] = "n", ["ó"] = "o", ["ś"] = "s",
        ["ź"] = "z", ["ż"] = "z", ["Ą"] = "a", ["Ć"] = "c", ["Ę"] = "e", ["Ł"] = "l", ["Ń"] = "n", ["Ó"] = "o",
        ["Ś"] = "s", ["Ź"] = "z", ["Ż"] = "z", [" "] = "" }) do
        text = string.gsub(text, from, to)
    end
    return text
end

addCommandHandler("gest", function(player, _, ...)
    if not shown[player] then return end
    local word = plain(table.concat({ ... }, " "))
    local key
    for _, gesture in ipairs(GESTURES) do
        if gesture[1] == word then key = gesture[2] end
    end
    if not key then
        local names = {}
        for _, gesture in ipairs(GESTURES) do names[#names + 1] = gesture[1] end
        return notice(player, "Gesty: /gest " .. table.concat(names, ", "))
    end
    if isPlayerDead(player) then return notice(player, "Teraz twoja postać nic nie zrobi.") end
    if works[player] or sitting[player] then return notice(player, "Najpierw skończ to, co robisz.") end
    local last = gestured[player]
    if last and last.at == os.time() then return end   -- one a second
    local this = { at = os.time() }
    gestured[player] = this
    act(player, nil)       -- the same gesture again plays again
    act(player, key, "gesture")
    setTimer(function()
        if gestured[player] == this then stopActing(player, "gesture") end
    end, GESTURE_SECONDS * 1000, 1)
end)

-- for the staff (rp.activity, an admin has it): any animation of the platform's list on the own character, to see how it
-- looks to the others; /czynnosc alone ends it
addCommandHandler("czynnosc", function(player, _, key)
    if not shown[player] or not hasPermission(player, "rp.activity") then return end
    if not key or key == "" then
        act(player, nil)
        return notice(player, "Czynność zdjęta.")
    end
    act(player, nil)
    if not pcall(act, player, key, "preview") then return notice(player, "Nie ma czynności „" .. key .. "”.") end
    notice(player, "Inni widzą: " .. key .. ". /czynnosc — koniec.")
end)

addEventHandler("rp:help", function()
    notice(source, "/siad — siadasz na ziemi; /gest — gesty (np. /gest czesc).")
end)

-- the dead neither sit nor wave
addEventHandler("onPlayerWasted", function()
    standUp(source, true)
    stopActing(source, "gesture")
end)

-- what this resource made the others see goes with it
addEventHandler("onResourceStop", function()
    for player in pairs(acting) do
        if isElement(player) then setPlayerActivity(player, false) end
    end
end)

addEventHandler("onPlayerJoin", refresh)
addEventHandler("onPlayerQuit", function()
    shown[source], places[source], tasks[source], works[source], burdened[source] = nil, nil, nil, nil, nil
    acting[source], sitting[source], gestured[source] = nil, nil, nil
    setTimer(refresh, 100, 1)   -- while this runs, the leaver is still counted
end)
