-- How a character can look: what a player chooses from in the creator. Only what is listed here can be chosen, so a
-- forged choice does nothing.
--
-- The face and body are those of the game's own character creator (setPlayerCreator shows them as the game's renderer
-- draws them). Each of its choices is a number from 0; how many each body has was measured in the game (2.7.0.5),
-- without the hair and the beard that need one of the game's paid extensions.
--
-- The clothes are the game's own (items of rp_inventory), with our names.

-- the creator's tabs: where the camera looks, and the rows; "barber": what may still be changed in the world, as at the
-- game's barber (a face and a body are chosen once, when the character is made)
CREATOR_TABS = {
    { id = "general", label = "Ogólne", camera = "body", rows = { "body", "age", "skinColor", "skinType", "voice" } },
    { id = "shape", label = "Kształt", camera = "head", rows = { "face", "eyes", "nose", "mouth", "ears" } },
    { id = "hair", label = "Włosy", camera = "head", barber = true,
        rows = { "hair", "hairColor", "eyebrows", "eyebrowsColor", "beard", "beardColor" } },
    { id = "eyes", label = "Oczy", camera = "head",
        rows = { "iris", "secondIris", "eyeMakeup", "eyeMakeupColor", "eyeMakeupIntensity" } },
    { id = "skin", label = "Skóra", camera = "head", rows = { "scars", "scarsIntensity", "scarsFlipped", "moles",
        "molesIntensity", "freckles", "frecklesIntensity", "lipsMakeup", "lipsMakeupColor", "lipsMakeupIntensity" } },
    { id = "clothes", label = "Ubranie", camera = "body",
        rows = { "torso", "legs", "feet", "hat", "neck" } },
}

CREATOR_LABELS = {
    body = "Płeć", age = "Wiek", skinColor = "Karnacja", skinType = "Cera", voice = "Głos",
    face = "Twarz", eyes = "Oczy", nose = "Nos", mouth = "Usta", ears = "Uszy",
    hair = "Fryzura", hairColor = "Kolor włosów", eyebrows = "Brwi", eyebrowsColor = "Kolor brwi",
    beard = "Zarost", beardColor = "Kolor zarostu",
    iris = "Tęczówki", secondIris = "Druga tęczówka", eyeMakeup = "Makijaż oczu",
    eyeMakeupColor = "Kolor makijażu", eyeMakeupIntensity = "Siła makijażu",
    scars = "Blizny", scarsIntensity = "Widoczność blizn", scarsFlipped = "Blizny z drugiej strony",
    moles = "Pieprzyki", molesIntensity = "Widoczność pieprzyków", freckles = "Piegi",
    frecklesIntensity = "Widoczność piegów", lipsMakeup = "Barwienie ust", lipsMakeupColor = "Kolor ust",
    lipsMakeupIntensity = "Siła barwy ust",
}

-- how many choices each has (0 to one less); age is from 18 to 60
local COUNTS = {
    skinColor = 8, skinType = 3, voice = 3, face = 6, eyes = 3, nose = 3, mouth = 3, ears = 3,
    hair = 6, hairColor = 16, eyebrows = 7, eyebrowsColor = 16, beard = 9, beardColor = 16,
    iris = 8, secondIris = 8, eyeMakeup = 6, eyeMakeupColor = 5, eyeMakeupIntensity = 11,
    scars = 7, scarsIntensity = 11, scarsFlipped = 2, moles = 5, molesIntensity = 11,
    freckles = 5, frecklesIntensity = 11, lipsMakeup = 5, lipsMakeupColor = 6, lipsMakeupIntensity = 11,
}
local BODY_COUNTS = { male = {}, female = { hair = 8, beard = 1, beardColor = 1 } }
AGE_YOUNGEST, AGE_OLDEST = 18, 60

function creatorCount(body, name)
    return BODY_COUNTS[body][name] or COUNTS[name]
end

-- these say how strong something is, in tenths
CREATOR_TENTHS = { eyeMakeupIntensity = true, scarsIntensity = true, molesIntensity = true, frecklesIntensity = true,
    lipsMakeupIntensity = true }
-- kinds with a "none" as their number 0
CREATOR_NONE = { beard = true, eyeMakeup = true, scars = true, moles = true, freckles = true, lipsMakeup = true }

-- what a new character of each body starts with
local FRESH = {
    age = 25, skinColor = 1, skinType = 0, voice = 0, face = 0, eyes = 0, nose = 0, mouth = 0, ears = 0,
    hair = 1, hairColor = 9, eyebrows = 0, eyebrowsColor = 9, beard = 0, beardColor = 9, iris = 3, secondIris = 3,
    eyeMakeup = 0, eyeMakeupColor = 0, eyeMakeupIntensity = 10, scars = 0, scarsIntensity = 10, scarsFlipped = 0,
    moles = 0, molesIntensity = 10, freckles = 0, frecklesIntensity = 10, lipsMakeup = 0, lipsMakeupColor = 0,
    lipsMakeupIntensity = 10,
}

function freshCreator(body)
    local out = {}
    for name, value in pairs(FRESH) do
        local count = name ~= "age" and creatorCount(body, name)
        out[name] = count and value >= count and 0 or value
    end
    return out
end

-- ---- clothes ----
-- What a new character starts in: clothes of the game, given as items of rp_inventory (its items.lua) and worn. They
-- are chosen once, when the character is made; later they are changed in the inventory, as any other clothes.
CLOTHES_ORDER = { "torso", "legs", "feet", "hat", "neck" }
CLOTHES_NAMES = { torso = "Góra", legs = "Nogawice", feet = "Obuwie", hat = "Nakrycie głowy", neck = "Kaptur" }

-- { the item (false: nothing there), our name, the villagers' clothes that look most like it (setPlayerAppearance,
-- for a server without rp_inventory) }
LOOKS = {
    male = {
        torso = { { "shirt", "zwykła koszula", 1 }, { "tunic", "prosta tunika", 5 } },
        legs = { { "trousers", "zwykłe spodnie", 0 }, { "wraps", "proste spodnie", 2 } },
        feet = { { "shoes", "zwykłe buty", 0 }, { "plainshoes", "proste buty", 5 } },
        hat = { { false, "brak", false } },
        neck = { { false, "brak", false } },
    },
    female = {
        torso = { { "dress", "prosta sukienka", 0 }, { "shirt", "zwykła koszula", 1 } },
        legs = { { "trousers", "zwykłe spodnie", 0 }, { "wraps", "proste spodnie", 0 } },
        feet = { { "shoes", "zwykłe buty", 0 }, { "plainshoes", "proste buty", 0 } },
        hat = { { false, "brak", false } },
        neck = { { false, "brak", false } },
    },
}

-- what a new character has on
DEFAULT_CLOTHES = {
    male = { torso = "shirt", legs = "trousers", feet = "shoes", hat = false, neck = false },
    female = { torso = "dress", legs = "trousers", feet = "shoes", hat = false, neck = false },
}

-- the villagers' head and hair, for a viewer whose game cannot show the creator's
function villagerHead(body, creator)
    return creator.face, creator.hair % 3 + (body == "male" and 1 or 0)
end
