-- Everybody who is in the world and not logged in gets the login window; it goes when they are. rp_characters brings
-- them into the world, to a waiting room, as soon as they have the files, so the window is not over the game's menu.
-- What happens next is the business of whoever listens to onPlayerLogin (rp_characters).
local WINDOW = "ui/login.rml"

local MESSAGES = {
    ["wrong-credentials"] = "Zła nazwa konta albo hasło.",
    ["name-taken"] = "Ta nazwa konta jest zajęta.",
    ["bad-name"] = "Nazwa konta: 3–24 znaki, litery bez polskich znaków, cyfry, _ i -.",
    ["bad-password"] = "Hasło jest za krótkie albo za długie.",
    ["banned"] = "To konto jest zbanowane.",
    ["already-logged-in"] = "Ktoś jest już na tym koncie.",
    ["too-many-attempts"] = "Za dużo prób. Poczekaj chwilę.",
    ["busy"] = "Serwer jest zajęty, spróbuj za chwilę.",
}

local open = {}   -- who has the window

local function show(player)
    open[player] = true
    showUI(player, WINDOW, { auth = true, data = { message = "" } })
end

addEventHandler("onPlayerSpawn", function()
    if not getPlayerAccount(source) and not open[source] then show(source) end
end)

-- after this resource was restarted: who waits in the world is asked again, who is logged in is not
addEventHandler("onPlayerReady", function()
    if not getPlayerAccount(source) and isPlayerSpawned(source) then show(source) end
end)

addEventHandler("onPlayerLogin", function(account)
    if open[source] then
        open[source] = nil
        hideUI(source, WINDOW)
    end
    print(getPlayerName(source) .. " logged in to the account " .. account)
end)

addEventHandler("onPlayerAuthFailed", function(action, code, account, reason)
    if not open[source] then return end
    local message = MESSAGES[code] or "Nie udało się."
    if reason ~= "" then message = message .. " " .. reason end
    setUIData(source, WINDOW, { message = message })   -- what was typed stays
end)

addEventHandler("onPlayerQuit", function() open[source] = nil end)
