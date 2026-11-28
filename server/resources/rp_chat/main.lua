-- The chat is two windows: the log, which takes no input, and the line to type in, which T opens. Only players with a
-- character in the world take part. What players write is shown as text, never as markup (docs/ui.md).
local LOG, INPUT = "ui/chat.rml", "ui/input.rml"
local KEPT = 12            -- lines of the log
local LONGEST = 200        -- characters of a message
local FLOOD_SECONDS = 5    -- the setting floodMessages counts the messages of so many seconds

-- Whoever listens may refuse what a player is about to say (a mute): cancelEvent(why). source: the player.
addEvent("rp:chatMessage")
-- /pomoc: whoever has commands of their own adds their lines with exports.rp_chat:notice (source: the player)
addEvent("rp:help")

local names = {}    -- player -> the character's name, for those who take part
local logs = {}     -- player -> the lines of their log
local sent = {}     -- player -> when the last messages were sent

local function push(player, kind, text)
    local log = logs[player]
    if not log then return end
    log[#log + 1] = { kind = kind, text = text }
    while #log > KEPT do table.remove(log, 1) end
    setUIData(player, LOG, { lines = log })
end

local function everybody(kind, text, but)
    for player in pairs(logs) do
        if player ~= but then push(player, kind, text) end
    end
end

-- to the speaker, and to those within `range` of them
local function around(speaker, range, kind, text)
    local x, y, z = getPlayerPosition(speaker)
    local dimension = getPlayerDimension(speaker)
    for player in pairs(logs) do
        local px, py, pz = getPlayerPosition(player)
        if player == speaker or (x and px and getPlayerDimension(player) == dimension and
            (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2 <= range * range) then
            push(player, kind, text)
        end
    end
end

-- What can be shown: valid UTF-8, no control characters, no spaces around, at most LONGEST characters. nil when nothing.
local function clean(text)
    if type(text) ~= "string" or #text > 4096 or not utf8.len(text) then return nil end
    text = text:gsub("%c", " "):match("^%s*(.-)%s*$")
    if utf8.len(text) > LONGEST then text = text:sub(1, utf8.offset(text, LONGEST + 1) - 1) end
    return text ~= "" and text or nil
end

local function tooFast(player)
    local limit = tonumber(get("floodMessages")) or 0
    if limit <= 0 then return false end
    local now, times, recent = os.time(), sent[player] or {}, {}
    for _, when in ipairs(times) do
        if now - when < FLOOD_SECONDS then recent[#recent + 1] = when end
    end
    sent[player] = recent
    if #recent >= limit then return true end
    recent[#recent + 1] = now
    return false
end

-- whether the player may say something now; says why not
local function allowed(player, kind, text)
    local may, why = triggerEvent("rp:chatMessage", player, kind, text)
    if not may then push(player, "system", why ~= "" and why or "Nie możesz teraz nic powiedzieć.") end
    return may
end

local function handle(player, text)
    text = clean(text)
    if not text or not names[player] then return end
    if tooFast(player) then return push(player, "system", "Zwolnij trochę.") end
    if text:sub(1, 1) == "/" then
        if not executeCommand(player, text) then push(player, "system", "Nie ma takiej komendy. /pomoc") end
    elseif isPlayerDead(player) then
        push(player, "system", "Teraz twoja postać nic nie powie.")
    elseif allowed(player, "say", text) then
        around(player, get("sayRange"), "say", names[player] .. " mówi: " .. text)
    end
end

local KINDS = { system = true, faction = true, admin = true }

-- a line from another part of the gamemode, for those who take part; kind: "system" (default), "faction" or "admin"
function notice(player, text, kind)
    local shown = clean(text)
    if shown and names[player] then push(player, KINDS[kind] and kind or "system", shown) end
end

-- for another resource's way of talking (a faction's chat): false when somebody refuses it, having told the player
function mayTalk(player, kind, text)
    return names[player] ~= nil and allowed(player, kind, text)
end

local function open(player)
    if names[player] then showUI(player, INPUT) end   -- modal: what is typed goes into it
end

local function take(player, name, announce)
    if names[player] then return end
    names[player], logs[player] = name, {}
    showUI(player, LOG, { modal = false, data = { lines = {} } })
    bindKey(player, "t", "down", open)
    push(player, "system", "Witaj, " .. name .. ". T otwiera czat, /pomoc pokazuje komendy.")
    if announce then everybody("system", name .. " wchodzi do świata.", player) end
end

addEventHandler("rp:characterEntered", function(name) take(source, name, true) end)

-- after a restart of this resource: those already in the world
addEventHandler("onPlayerReady", function()
    local name = exports.rp_characters:getCharacterName(source)
    if name then take(source, name, false) end
end)

addEventHandler("onPlayerUIEvent", function(file, action, values)
    if file ~= INPUT then return end
    hideUI(source, INPUT)
    if action == "send" then handle(source, values.text) end
end)

addEventHandler("onPlayerQuit", function()
    local name = names[source]
    names[source], logs[source], sent[source] = nil, nil, nil
    if name then everybody("system", name .. " opuszcza świat.") end
end)

-- ---- commands ----
local HELP = {
    "/me czynność — np. /me poprawia kaptur",
    "/do opis — jak wygląda otoczenie",
    "/k tekst — krzyk, /sz tekst — szept",
    "/b tekst — poza postacią, w pobliżu; /o tekst — poza postacią, do wszystkich",
    "/gracze — kto jest w świecie",
}

-- a command with words after it: runs `with` on them when the player takes part. inCharacter: not while dead
local function command(name, usage, with, inCharacter)
    addCommandHandler(name, function(player, _, ...)
        if not names[player] then return end
        if inCharacter and isPlayerDead(player) then return push(player, "system", "Teraz twoja postać nic nie zrobi.") end
        local text = table.concat({ ... }, " ")
        if text == "" then return push(player, "system", "Użycie: /" .. name .. " " .. usage) end
        if allowed(player, name, text) then with(player, names[player], text) end
    end)
end

command("me", "czynność", function(player, name, text)
    around(player, get("actionRange"), "me", "* " .. name .. " " .. text)
end, true)
command("do", "opis", function(player, name, text)
    around(player, get("actionRange"), "do", "* " .. text .. " (( " .. name .. " ))")
end, true)
command("k", "tekst", function(player, name, text)
    around(player, get("shoutRange"), "shout", name .. " krzyczy: " .. text)
end, true)
command("sz", "tekst", function(player, name, text)
    around(player, get("whisperRange"), "whisper", name .. " szepcze: " .. text)
end, true)
command("b", "tekst", function(player, name, text)
    around(player, get("sayRange"), "ooc", "(( " .. name .. ": " .. text .. " ))")
end)
command("o", "tekst", function(_, name, text)
    everybody("ooc", "(( OOC " .. name .. ": " .. text .. " ))")
end)

addCommandHandler("pomoc", function(player)
    if not names[player] then return end
    for _, line in ipairs(HELP) do push(player, "system", line) end
    triggerEvent("rp:help", player)
end)

addCommandHandler("gracze", function(player)
    if not names[player] then return end
    local list = {}
    for other, name in pairs(names) do list[#list + 1] = name .. " (" .. getPlayerID(other) .. ")" end
    table.sort(list)
    push(player, "system", "W świecie: " .. table.concat(list, ", "))
end)
