-- The items of this gamemode: what they are called, what one weighs (grams), how many fit in a stack, and what using
-- one gives (hunger and thirst, of 100). An item with neither cannot be used.
ITEMS = {
    bread = { name = "Chleb", weight = 400, stack = 10, hunger = 25 },
    apple = { name = "Jabłko", weight = 150, stack = 20, hunger = 8, thirst = 7 },
    water = { name = "Porcja wody", weight = 500, stack = 5, thirst = 35 },
    wood = { name = "Drewno", weight = 2000, stack = 20 },
    coin = { name = "Moneta", weight = 5, stack = 1000000 },
}

for name, item in pairs(ITEMS) do
    defineItem(name, { stack = item.stack, weight = item.weight })
end
