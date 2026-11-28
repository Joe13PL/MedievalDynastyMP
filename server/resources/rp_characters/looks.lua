-- How a character can look: what a player chooses from in the creator. Only what is listed here can be chosen, so a
-- forged choice does nothing.
--
-- The face and body are those of the game's own character creator (setPlayerCreator shows them as the game's renderer
-- draws them). Each of its choices is a number from 0; how many each body has was measured in the game (2.7.0.5),
-- without the hair and the beard that need one of the game's paid extensions.
--
-- The clothes are those of the game's villagers (setPlayerAppearance): their numbers per body, with our names.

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
    { id = "clothes", label = "Ubranie", camera = "body", barber = true,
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
CLOTHES_ORDER = { "torso", "legs", "feet", "hat", "neck" }
CLOTHES_NAMES = { torso = "Góra", legs = "Nogawice", feet = "Obuwie", hat = "Nakrycie głowy", neck = "Kaptur" }

-- false: nothing there
LOOKS = {
    male = {
        torso = { { 1, "koszula" }, { 2, "koszula, ciemna" }, { 3, "druga koszula" }, { 4, "druga koszula, ciemna" },
            { 5, "tunika" }, { 6, "tunika, druga" }, { 7, "tunika, trzecia" }, { 8, "długa tunika" },
            { 9, "tunika z kamizelką" }, { 10, "tunika z kamizelką, druga" }, { 11, "tunika z kamizelką, trzecia" },
            { 12, "sznurowana koszula" }, { 13, "sznurowana koszula, druga" }, { 0, "fartuch" } },
        legs = { { 0, "spodnie" }, { 1, "spodnie, drugie" }, { 2, "nogawice" }, { 3, "nogawice, drugie" },
            { 4, "nogawice, trzecie" }, { 5, "luźne spodnie" } },
        feet = { { 0, "buty" }, { 5, "buty, drugie" }, { 1, "sandały" }, { 2, "buty myśliwskie" }, { 3, "wysokie buty" } },
        hat = { { false, "brak" }, { 5, "czepiec" }, { 6, "czapka" }, { 7, "czapka, druga" }, { 8, "kołpak" },
            { 9, "kołpak, drugi" }, { 10, "czapa futrzana" }, { 1, "kapelusz" }, { 2, "filcowy kapelusz" },
            { 3, "czapka z workiem" }, { 4, "słomkowy kapelusz" }, { 0, "płaski słomkowy kapelusz" } },
        neck = { { false, "brak" }, { 2, "kaptur" }, { 3, "kaptur, drugi" }, { 1, "długi kaptur" },
            { 0, "długi kaptur z futrem" }, { 4, "pelerynka" } },
    },
    female = {
        torso = { { 0, "suknia" }, { 1, "suknia, druga" }, { 2, "suknia, trzecia" }, { 3, "suknia, czwarta" },
            { 4, "suknia, piąta" } },
        legs = { { 0, "spodnie" } },
        feet = { { 0, "buty" } },
        hat = { { false, "brak" }, { 1, "czepek" } },
        neck = { { false, "brak" } },
    },
}

-- what a new character has on
DEFAULT_CLOTHES = {
    male = { torso = 1, legs = 0, feet = 0, hat = false, neck = false },
    female = { torso = 0, legs = 0, feet = 0, hat = false, neck = false },
}

-- the villagers' head and hair, for a viewer whose game cannot show the creator's
function villagerHead(body, creator)
    return creator.face, creator.hair % 3 + (body == "male" and 1 or 0)
end
