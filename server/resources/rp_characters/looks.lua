-- How a character can look: what a player chooses from. The numbers are those of the game's villager modules, per body
-- (setPlayerAppearance); the names are ours. Only what is listed here can be chosen, so a forged choice does nothing.
-- false: nothing there.
PART_ORDER = { "head", "hair", "torso", "legs", "feet", "hat", "neck" }
PART_NAMES = { head = "Twarz", hair = "Włosy", torso = "Góra", legs = "Nogawice", feet = "Obuwie", hat = "Nakrycie głowy",
    neck = "Kaptur" }

LOOKS = {
    male = {
        head = { { 0, "pierwsza" }, { 1, "druga" }, { 2, "trzecia" }, { 3, "czwarta" }, { 4, "piąta" }, { 5, "szósta" } },
        hair = { { 1, "pierwsze" }, { 2, "drugie" }, { 3, "trzecie" }, { false, "brak" } },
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
        head = { { 0, "pierwsza" }, { 1, "druga" }, { 2, "trzecia" }, { 3, "czwarta" }, { 4, "piąta" }, { 5, "szósta" } },
        hair = { { 0, "pierwsze" }, { 1, "drugie" }, { 2, "trzecie" } },
        torso = { { 0, "suknia" }, { 1, "suknia, druga" }, { 2, "suknia, trzecia" }, { 3, "suknia, czwarta" },
            { 4, "suknia, piąta" } },
        legs = { { 0, "spodnie" } },
        feet = { { 0, "buty" } },
        hat = { { false, "brak" }, { 1, "czepek" } },
        neck = { { false, "brak" } },
    },
}

-- what a new character has on
DEFAULT_LOOKS = {
    male = { body = "male", head = 0, hair = 1, torso = 1, legs = 0, feet = 0, hat = false, neck = false },
    female = { body = "female", head = 0, hair = 0, torso = 0, legs = 0, feet = 0, hat = false, neck = false },
}
