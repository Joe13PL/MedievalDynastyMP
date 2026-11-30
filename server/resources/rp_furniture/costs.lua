-- What the gamemode asks for the pieces the game gives no materials: in a game of one they come with their building
-- (an anvil with a smithy). Here they are made like any other piece, of what a character can get: the game's names of
-- the items. A row not named here and without materials in the catalog is not offered.
-- outdoors: it may stand under the open sky too. name: what it is called here instead of the game's name.
COSTS = {
    WorkshopWorkbench = { needs = { { "log", 4 }, { "stick", 6 } } },
    -- the game calls these workbenches alike: each is named here after what is made at it
    BarnWorkbench = { needs = { { "log", 2 }, { "plank", 4 } }, name = "Stół w stodole" },
    HuntingLodgeWorkbench = { needs = { { "log", 2 }, { "plank", 4 } }, name = "Stół myśliwski" },
    FishingHutWorkbench = { needs = { { "log", 2 }, { "plank", 4 } }, name = "Stół rybacki" },
    WoodworkingTable = { needs = { { "log", 2 }, { "plank", 4 } } },
    CarpentersTable = { needs = { { "log", 4 }, { "stick", 4 } } },
    Anvil = { needs = { { "rock", 10 }, { "log", 2 } } },
    Forge = { needs = { { "rock", 20 }, { "log", 2 } } },
    Cauldron = { needs = { { "rock", 8 }, { "stick", 6 } } },
    Stove = { needs = { { "rock", 20 } } },
    SaltingBarrel = { needs = { { "plank", 6 } } },
    DryingRack = { needs = { { "stick", 10 } } },
    Quern = { needs = { { "rock", 8 } } },
    Millstone = { needs = { { "rock", 25 }, { "log", 2 } } },
    ThreshingFloor = { needs = { { "plank", 6 } } },
    SpinningWheels = { needs = { { "plank", 4 }, { "stick", 4 } } },
    Loom = { needs = { { "log", 2 }, { "plank", 4 } } },
    TailoringTable = { needs = { { "log", 2 }, { "plank", 4 } } },
    PotteryWheel = { needs = { { "plank", 4 }, { "rock", 4 } } },
    HerbalistTable = { needs = { { "plank", 4 }, { "stick", 4 } } },
    BrewingStation = { needs = { { "plank", 8 }, { "rock", 4 } } },
    JuicePress = { needs = { { "plank", 6 }, { "log", 2 } } },
    WineBarrel = { needs = { { "plank", 8 } } },
    WellShaft = { needs = { { "rock", 20 }, { "log", 4 } }, outdoors = true },
}

GROUPS = {
    { id = "bed", name = "Łóżka" },
    { id = "chest", name = "Skrzynie" },
    { id = "fire", name = "Ogniska i paleniska" },
    { id = "workshop", name = "Warsztaty" },
    { id = "seats", name = "Stoły i siedzenia" },
    { id = "light", name = "Światło" },
    { id = "decor", name = "Ozdoby i gospodarstwo" },
}
