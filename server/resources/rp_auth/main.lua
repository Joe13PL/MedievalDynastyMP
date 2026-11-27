-- Everybody who has the files and is not logged in gets the login window; it goes when they are. What happens next is
-- the business of whoever listens to onPlayerLogin (rp_characters).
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

-- also after this resource was restarted: those who are logged in are not asked again
addEventHandler("onPlayerReady", function()
    if not getPlayerAccount(source) then show(source) end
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
