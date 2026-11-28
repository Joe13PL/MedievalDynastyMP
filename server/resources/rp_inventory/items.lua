-- The items of this gamemode: what they are called, what one weighs (grams), how many fit in a stack, what using
-- one gives (hunger and thirst, of 100), and the game's own item whose model others see when it is held in the hand
-- (setPlayerHeldItem). An item with neither hunger nor thirst cannot be used; one without a model cannot be held.
ITEMS = {
    bread = { name = "Chleb", weight = 400, stack = 10, hunger = 25, model = "RyeBread" },
    apple = { name = "Jabłko", weight = 150, stack = 20, hunger = 8, thirst = 7, model = "APPLE" },
    water = { name = "Porcja wody", weight = 500, stack = 5, thirst = 35, model = "Waterskin" },
    wood = { name = "Drewno", weight = 2000, stack = 20, model = "Log" },
    torch = { name = "Pochodnia", weight = 800, stack = 5, model = "SimpleTorch" },
    axe = { name = "Siekiera", weight = 2500, stack = 1, model = "StoneAxe" },
    coin = { name = "Moneta", weight = 5, stack = 1000000 },
}

for name, item in pairs(ITEMS) do
    defineItem(name, { stack = item.stack, weight = item.weight })
end
