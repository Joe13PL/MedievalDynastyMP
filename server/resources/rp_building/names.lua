-- What the game's buildings are called here and how the window groups them (the rows of the game's table of buildings;
-- a row not named here is shown by its row, under "Inne").
NAMES = {
    House1 = "Dom prosty", House2 = "Dom średni", House3 = "Dom duży",
    Woodshed1 = "Drewutnia", ExcavationShed1 = "Szopa wydobywcza", HerbalistsHut1 = "Chata zielarza",
    Workshop = "Warsztat", Smithy1 = "Kuźnia", Sewing1 = "Szwalnia", Kitchen1 = "Kuchnia", Tavern1 = "Karczma",
    BuildersHut = "Chata budowniczych", MarketStall = "Kram",
    Well = "Studnia", HuntingLodge1 = "Chata myśliwska", FishingHut1 = "Chata rybacka",
    ResourceStorage1 = "Magazyn surowców", FoodStorage1 = "Spiżarnia",
    Barn = "Stodoła", FarmShed = "Szopa rolna", Windmill = "Wiatrak", HenHouse = "Kurnik", GooseHouse = "Gęsiarnia",
    Pigsty = "Chlew", Fold = "Owczarnia", Cowshed = "Obora", DonkeyStable = "Stajnia dla osłów",
    Stable1 = "Stajnia", Apiary = "Pasieka",
}

GROUPS = {
    { id = "houses", name = "Domy", rows = { "House1", "House2", "House3" } },
    { id = "work", name = "Warsztaty", rows = { "Woodshed1", "ExcavationShed1", "Workshop", "Smithy1", "Sewing1",
        "Kitchen1", "HerbalistsHut1", "BuildersHut", "MarketStall", "Tavern1" } },
    { id = "wild", name = "Przetrwanie", rows = { "Well", "HuntingLodge1", "FishingHut1" } },
    { id = "stores", name = "Magazyny", rows = { "ResourceStorage1", "FoodStorage1" } },
    { id = "farm", name = "Rolnictwo i zwierzęta", rows = { "Barn", "FarmShed", "Windmill", "HenHouse", "GooseHouse",
        "Pigsty", "Fold", "Cowshed", "DonkeyStable", "Stable1", "Apiary" } },
}

-- A finished building is the workshops that make what its craftsman makes in the game, but for these: the smith's ash
-- is made at a campfire, and a smithy is no kitchen.
WITHOUT = { Smithy1 = { campfire = true } }

-- the parts of a building by their kind in the catalog
PART_NAMES = { wall = "Ściana", door = "Ściana z drzwiami", window = "Ściana z oknem", gable = "Szczyt",
    attic = "Strych", roof = "Dach", other = "Element" }
SKELETON_NAME = "Fundament i szkielet"
