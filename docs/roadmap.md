# Plan: od działającej próby do tworzenia serwerów

> This planning document is kept in Polish.

Stan wyjściowy: commit `b97c994` (serwer, launcher, ENet, Lua na serwerze, pobieranie plików UI, widoczni gracze
z płynnym ruchem).

## Cel („można zacząć tworzyć serwery”)

Autor serwera bierze paczkę serwera i dokumentację, pisze tryb w Lua i RmlUi, a gracze wchodzą przez launcher. Przy tym:

1. gra działa w trybie multiplayer: bez zapisu i wczytywania, pauzy, cheatów i systemów dla jednego gracza;
2. postacie należą do serwera: to on przechowuje i zmienia wszystko, co się liczy;
3. jest przykładowy tryb (GM), w którym Cheat Engine nie zmienia niczego, co należy do serwera.

## Co gwarantuje serwer, a czego nie

**Zasada:** klient wysyła tylko prośby („chcę podnieść przedmiot 17”, „uderzam gracza 3”), nigdy wyniki („mam 100 drewna”,
„zadałem 500 obrażeń”). Serwer sprawdza prośbę na własnych danych i odsyła wynik. Wartości w pamięci gry to tylko
obraz stanu serwera. Cały klient, razem z naszą DLL, traktujemy jak wrogi: zabezpieczenia w DLL utrudniają
oszukiwanie, ale nie są granicą bezpieczeństwa.

| Próba w Cheat Engine | Oczekiwany skutek |
|---|---|
| zmiana zdrowia, staminy, głodu | serwer ma swoją wartość; klient jest nadpisywany; o śmierci decyduje serwer |
| zamrożenie wartości | gracz może widzieć u siebie co innego, w grze liczy się stan serwera |
| dopisanie przedmiotów, pieniędzy, umiejętności | nie istnieją na serwerze: nie da się ich użyć, wyrzucić ani sprzedać; klient jest nadpisywany |
| speedhack | prędkość liczona **zegarem serwera**: korekta pozycji, potem wyrzucenie |
| teleport | odrzucony, gracz wraca |
| mnożnik obrażeń, szybsze ataki, zasięg | obrażenia liczy serwer; sprawdza broń w swoim ekwipunku, odstęp między ciosami, odległość i kierunek |
| menu cheatów gry | wyłączone; włączone na siłę działa najwyżej na obraz u oszusta |

**Czego serwer sam nie zablokuje:**

- **Podglądania** (ESP, wallhack): to, co klient dostał, można odczytać. Ograniczenie: wysyłamy tylko to, co blisko
  i w tym samym wymiarze.
- **Aimbota i automatów:** serwer sprawdzi tempo, zasięg i kąt, ale nie to, czy klika człowiek.
- **Przechodzenia przez ściany z normalną prędkością:** serwer nie ma geometrii świata. Wymaga to eksportu danych
  o kolizjach (badanie 0.6). Do tego czasu pilnujemy prędkości, skoków, wysokości i stref.
- **Lokalnych zmian wyglądu gry** (widzenie w nocy, usunięte obiekty).

**Do poprawy w obecnym kodzie:** serwer wierzy w pozycję, prędkość i flagi od klienta, a odtwarzanie ruchu ufa czasowi
nadawcy. Speedhack zmienia zegar klienta, więc serwer musi porównywać czas nadawcy z własnym. Nie ma też
szyfrowania ani kont.

## Co pokazało rozpoznanie gry (2026-11-25, tylko odczyt)

- Logika gracza jest w Blueprintach (`BP_PlayerCharacter_C`, `BP_BaseCharacter_C`, `PC_Player_C`).
- 2674 sprawdzone funkcje Blueprint (postać, kontroler, ekwipunek, statystyki, walka, budowanie; liczone
  z dziedziczeniem) mają ten sam punkt wejścia (`UFunction::Func`).
- Gra ma wiele wywołań oznaczonych „uruchom na serwerze”: postać 261, kontroler 103, ekwipunek 17, statystyki 15,
  budowanie 15 (m.in. dodanie i usunięcie przedmiotu, rzemiosło, zmniejszenie zdrowia, budowa). To naturalne miejsca
  przechwytywania. Nie sprawdzono, czy **wszystkie** zmiany przechodzą przez nie.
- Zapis i wczytywanie: tryb gry `GM_MedievalDynasty_C` (`BPI_QuickSave`, `BPI_QuickLoad`, `BPI_AutoSave`,
  `BPI_SaveGameToSelectedSlot`, `BPI_LoadGameFromSelectedSlot`, `BPI_CreateNewSaveGame`), klasa `SAVE_Game_C`,
  w `GameInstance` m.in. `AutosaveOnQuestEnd`.
- **Gra ma wbudowane cheaty** w `PC_Player_C`: `UI_CheatMenu`, `ExecuteCheat` oraz klawisze teleportu, latania, wagi,
  czasu, zmiany płci i inne. Są też przełączniki nielimitowanej staminy i udźwigu.
- Przedmiot to struktura `ST_ItemInventorys` (ID, liczba, stan, świeżość, wytrzymałość, założony i inne). Znalezione są
  szybkie sloty; **głównego magazynu przedmiotów jeszcze nie ustalono**.
- `BP_CharacterStatsComponent` ma `health`, `Stamina` i wartości maksymalne; wszystkie odczytały się jako `1.0`.
  **Znaczenie tej skali jest do ustalenia.**

## Etap 0. Badania, które mogą zmienić plan

Każde kończy się małą próbą w grze i zapisaną decyzją. Przed próbami: kopia zapisów, osobna gra testowa.

| Nr | Pytanie | Gotowe, gdy |
|---|---|---|
| 0.1 | Czy da się **podejrzeć i zablokować** funkcję gry? Sama podmiana `Func` może nie objąć wywołań Blueprint → Blueprint; możliwy jest hak w maszynie wirtualnej Blueprintów. | DLL blokuje szybki zapis wywołany z klawiatury, z menu i automatycznie |
| 0.2 | Jak wejść do świata **bez zapisu gracza** i nie ruszyć zapisów dla jednego gracza? | launcher doprowadza do czystego świata; pliki w `SaveGames` bez zmian (porównane sumami) |
| 0.3 | Gdzie naprawdę są zdrowie, stamina i przedmioty i jak je **ustawić**? | DLL ustawia zdrowie i dodaje przedmiot; interfejs gry to pokazuje |
| 0.4 | Jak wyeksportować dane gry (przedmioty, wagi, receptury, bronie)? | serwer wczytuje pliki z danymi utworzone przez nasze narzędzie |
| 0.5 | RmlUi w DirectX 12 (gra ma własny łańcuch wyświetlania XeFG) | okno z `welcome.rml` w grze, mysz i klawiatura, zmiana rozdzielczości bez awarii |
| 0.6 | Czy da się uzyskać wysokość terenu i kolizje dla serwera? (może poczekać) | decyzja: co serwer sprawdzi w ruchu |

0.1 i 0.3 decydują o autorytatywności, 0.5 o interfejsie. UE4SS może przyspieszyć 0.3 jako narzędzie u nas
(nie jako część klienta).

### Wyniki (2026-11-25)

| Nr | Stan |
|---|---|
| 0.1 | **zrobione dla zapisu, wczytywania i przycisków menu**; zasady multiplayera są wbudowane w DLL |
| 0.2 | **automatyczne wejście działa, z wyborem mapy i bez filmów** (Valley 21 s, Oxbow 28 s od launchera); otwarte: stan postaci i świata z serwera, mapa Backwood niesprawdzona |
| 0.3 | nierozpoczęte; wskazówka: pełne zdrowie to najpewniej `1.0` (obrażenia broni w `DT_WeaponDamage` to ułamki, np. 0,5) |
| 0.4 | **eksport działa** dla załadowanych tabel; braki niżej |
| 0.5 | nierozpoczęte |
| 0.6 | nierozpoczęte |

**0.1, jak to działa** ([`bp_hooks.cpp`](../client/game/bp_hooks.cpp)): funkcje Blueprint to bajtkod wykonywany przez
tabelę 256 obsług instrukcji (`GNatives`). DLL zajmuje wolny numer instrukcji i wpisuje go w miejsce **pierwszego bajtu**
funkcji. Jej obsługa zapisuje wywołanie i albo wykonuje podmienioną instrukcję (przepuszcza), albo kieruje maszynę do
pustego powrotu (blokuje). Kod exe nie jest zmieniany. Przed użyciem DLL sprawdza własnym wywołaniem układ ramki i
przepuszczanie. Przy wyładowaniu przywraca bajty i tabelę.

Sprawdzone w grze, w świecie `Map_Persistent_Multi`:

- autotest przeszedł; 5 funkcji zapisu i wczytywania objętych blokadą;
- `BPI_QuickSave` i `BPI_AutoSave` wywołane przez DLL: zablokowane, pliki zapisu bez zmian;
- wywołanie `BPI_SaveGameToSelectedSlot` spoza naszego testu zablokowane; według dziennika gry był to zapis z menu pod
  nazwą `xdxd`; taki plik nie powstał.

**Próby gracza (17:31):** szybki zapis zablokowany 8 razy, szybkie wczytanie 5 razy, zapis z menu raz; świat się nie
przeładował, a pliki zapisów były identyczne z kopią sprzed prób. `BPI_LoadGameFromSelectedSlot` **nie zostało wywołane**,
więc blokada wczytywania z menu nie została sprawdzona.

**Drogi zapisu i wczytywania** ([`find_callers.py`](../tools/find_callers.py), przeszukanie bajtkodu załadowanych funkcji):

- szybki zapis, autozapis, nowy zapis i menu zapisu prowadzą do `BPI_SaveGameToSelectedSlot` → `SaveGameToSlot`;
  `SaveGameToSlot` wywołują też ustawienia, lista wyciszonych, naprawa starych zapisów i graf `GameInstance`;
- autozapis uruchamiają `BP_TimeManager`, `BP_QuestManager`, kontroler gracza i `GameInstance`;
- menu wczytywania ma wywołanie `BPI_LoadGameFromSelectedSlot`, ale też `SetFromSave_BPI`, `SetMapToLoad_BPI`
  i `LoadMap_BPI`: **to prawdopodobnie druga droga**, przez przeładowanie mapy;
- menu gry (`UI_GameMenu_C`) wywołuje m.in. `load`, `Save`, `Quicksave`, `HostGameFromSave`, `CheatMenuByGameMenu`,
  `SetGamePaused`, `PhotoMode` i `ExecuteConsoleCommand`.

Dodana druga warstwa: blokada `UI_GameMenu_C.load` / `Save` / `Quicksave` / `HostGameFromSave` / `CheatMenuByGameMenu`
i `UI_LoadMenu_C.ConfirmSelection` (11 z 11 funkcji nałożonych, **kliknięcia jeszcze niesprawdzone**).

**Próba gracza po dodaniu drugiej warstwy:** akcje przycisków zablokowane (`load` 7, `Save` 12, `Quicksave` 12 razy),
pliki zapisów bez zmian.

**Zasady multiplayera** ([`game_rules.cpp`](../client/game/game_rules.cpp), część etapu 1): 13 blokad (zapis,
wczytywanie, hostowanie z zapisu, menu cheatów, tryb foto, ustawienia trudności) i ukryte przyciski menu pod `Esc`:
szybki zapis, zapis, wczytaj, tryb foto, dostosuj, menu debugowania. Zostają: wznów, ukryj HUD, ustawienia,
odblokuj postać (`Unstuck`, do decyzji: przesuwa postać, więc docelowo powinien o tym decydować serwer), menu główne,
wyjście. Kopie menu już istniejące DLL znajduje przy nakładaniu zasad, nowe zgłaszają się same przez `Construct`.
Sprawdzone w pamięci gry: przyciski zwinięte w 4 z 4 kopii, po wyładowaniu DLL wracają, po załadowaniu znów znikają.
**Niesprawdzone:** wygląd i obsługa menu klawiaturą na ekranie, kopia menu utworzona dopiero po nałożeniu zasad.
**Jeszcze nie ma:** rozłączenia klienta, gdy zasada się nie nałoży (dziś tylko wpis w logu); pauzy i klawiszy cheatów
nie ruszano; po rozłączeniu zapis znów działa, a gracz zostaje w świecie.

**Niesprawdzone:** prawdziwy autozapis, menu główne
(blokady działają dziś tylko w świecie gry), ponowne nałożenie po zmianie świata, długie działanie, funkcje wywoływane
co klatkę, to, co widzi gracz po zablokowanym zapisie. Nie wiadomo, czy gra ma inne drogi zapisu niż objęte blokadą.

**Dla etapu 1:** blokadę trzeba nakładać, zanim funkcja może zostać wywołana (dziś około 3 s po wejściu do świata),
a gdy się nie uda, klient ma się rozłączyć.

**0.4** ([`export_data.py`](../tools/export_data.py)): 309 tabel i 13 508 wierszy z gry w świecie, m.in.
`DT_ListOfItems` (619 przedmiotów: waga, cena, statystyki), `DT_CraftingRecipes` (392), `DT_WeaponDamage` (79),
`DT_Armors` (28). W recepturach 1238 odwołań do przedmiotów, brakuje jednej nazwy (`Mushroom`).
**Braki:** pola typu mapa i zbiór nie są eksportowane; nazwy i opisy z tłumaczeń wyszły puste; wyliczenia mają nazwy
wewnętrzne (`NewEnumerator2`); tabele, których gra akurat nie załadowała, nie są w eksporcie. Pliki trafiają do
`gamedata/` (poza gitem): to dane gry, nie publikujemy ich.

**Nawigacja w menu pod `Esc`:** ukrycie przycisków to za mało, bo menu chodzi klawiaturą po własnej tablicy
`Buttons` (pozycja `GameMenuIndex`, każdy przycisk zna swój numer `Index`; kliknięcie bierze przycisk z tablicy i działa
według jego **nazwy**). DLL usuwa ukryte z tablicy i przenumerowuje resztę, a przy wyładowaniu przywraca. Sprawdzone
w pamięci: 6 pozycji numerowanych 0–5 w 5 z 5 kopii. Obsługa na ekranie: **do potwierdzenia przez gracza**.

**UE4SS** (v4.0.0, `zDEV`, suma SHA-256 zgodna z GitHubem) działa z tą grą jako narzędzie u nas: leży poza folderem gry
i repozytorium (`..\MedievalDynastyMP-tools\ue4ss-4.0.0`), ładowany launcherem do działającej gry, bez `dwmapi.dll`.
Własny mod `MdmpDump` zrobił listę obiektów i 2576 nagłówków C++ (to zawartość gry: nie trafia do gita). Nie jest
częścią klienta. W tej sesji gry nie ładowaliśmy go razem z naszą DLL (obie ingerują w maszynę Blueprintów).

**0.2, droga wejścia do świata** (nagłówki z UE4SS i `find_callers.py`; kolejność i wartości parametrów
**niepotwierdzone w działaniu**):

- szybkie wczytanie i menu wczytywania: `GameInstance.SetSkipIntro`, `SetSkipMainMenu`, potem
  `GameMode.SetMapToLoad_BPI(E_Map)` i `LoadMap_BPI(bool Listen)`;
- menu nowej gry: `SetMapToLoad_BPI`, `SetFromSave_BPI`, ustawienia rozgrywki, a dalej `StartGame` albo utworzenie
  sesji (`CreateSessionAndLoadGame_BPI(FName, FName, FString SaveSlotName)`);
- w `GameInstance` są też kroki, które trzeba ominąć: intro, kreator postaci (`ToggleCharacterCreator`), wybór imion.

**Automatyczne dołączanie (w DLL).** Po przyjęciu przez serwer, w menu głównym (6 s), **tylko gdy wszystkie blokady
są założone**, raz na uruchomienie: `GameInstance.SetSkipIntro(1)` → `GameMode.SetMapToLoad_BPI(2)` →
`GameInstance.SetFromSave_BPI(0)` → `GameMode.StartGame()`. Launcher ma `--no-autojoin`.
Próba od zera samym launcherem (2026-11-25): launcher 17:54:27, menu 17:54:45, wejście 17:54:51, postać w świecie
17:56:31; pliki zapisów bez zmian. **Nie wiadomo**, czy po drodze gracz coś kliknął lub co było na ekranie przez
~100 s ładowania (do potwierdzenia). Wartość mapy `3` (w grze: The Oxbow) też załadowała The Valley: wybór mapy tą
drogą nie działa. Filmy z logo przed menu nie są pomijane. Powrót do menu nie dołącza ponownie. To zawsze **nowa gra**:
stan postaci i świata nie jest jeszcze z serwera.

**Awaria z 2026-11-25 (nasza wina) i zasady po niej.** DLL załadowana przy starcie gry uznała `Map_Init` za świat;
autotest blokad wywołał funkcję `GM_MedievalDynasty_C` na obiekcie innej klasy i **wykonał jej treść**, co uszkodziło
pamięć (`FMallocBinned2`, awaria przy sprzątaniu mapy). Zapisy zostały nietknięte. Od tej pory: każde wywołanie
sprawdza, czy klasa obiektu ma tę funkcję; autotest nie wykonuje żadnego kodu gry; „w świecie” = jest prawdziwa postać
(`BP_BaseCharacter_C`); na `Map_Init` nic nie ruszamy.

**Mapa i filmy (2026-11-25, później; zastępuje powyższą sekwencję).** `StartGame` sam wywołuje `SetMapToLoad_BPI`,
więc nadpisywał wybór. DLL woła teraz: `SetSkipIntro(1)`, `SetSkipMainMenu(1)`, `SetFromSave_BPI(0)`,
`SetMapToLoad_BPI(n)`, `LoadMap_BPI(0)`. Mapę wybiera serwer (`server.cfg`: `map valley|oxbow|backwood`, protokół 3).
Intro nowej gry: blokada
`CreateValleyIntro` / `CreateOxbowIntro` i po 0,3 s własne pomijanie gry (`SkipIntroToChange` / `SkipOxbowIntro`);
przerywniki (`CreateCutscene`) i filmy samouczka (`StartTutorialVideo`) zablokowane.
Próby od zera: **Valley** 21 s od launchera do postaci, w logu zablokowane i pominięte intro; **Oxbow** 28 s,
załadowana `GM_MedievalDynasty_Oxbow_C`, `CreateOxbowIntro` **nie zostało wywołane** i nie było odtwarzanego filmu
(`BinkMediaPlayer` bez pliku). Pliki zapisów bez zmian. **Niesprawdzone:** Backwood, przerywniki fabularne, filmy
samouczka, to, co widać na ekranie (m.in. utworzony `UI_CharacterCreator_C`: nie wiadomo, czy jest wyświetlany).

**Loga firm przy starcie** odtwarza wtyczka gry `AsyncLoadingScreen` (`Logo_UE`, `Logo_Toplitz`, `Logo_RenderCube`,
`Loading_Short`; ustawienie silnika `StartupMovies` jest puste). Pierwsza próba, `-nomoviestartup`, **nie działała**
(exe nie zna takiego przełącznika; gracz nadal widział loga). Teraz launcher na czas startu dopisuje w `Game.ini`
użytkownika pustą listę `MoviePaths`, a potem przywraca plik ([`logo_skip.h`](../launcher/logo_skip.h)). Sprawdzone przy
starcie przez Steam: gra wczytała pustą listę, `Game.ini` wrócił co do bajtu, przejście `Map_Init` → menu trwało
0,05 s (przy dwóch poprzednich startach 3 i 10 s), postać w świecie 20 s od launchera. **Potwierdzone przez gracza:**
na ekranie nie pokazało się żadne logo, film ani okno do zamknięcia (start na The Valley).
Gdy launcher zostanie zabity w trakcie startu, wpis zostaje do następnego uruchomienia launchera.

**Klasy menu `Esc` gra ładuje dopiero przy pierwszym otwarciu w świecie.** Do tego czasu działa 5 blokad zapisu
i wczytywania; DLL obserwuje nowe obiekty i dokłada resztę, gdy klasa się pojawi. Sprawdzone: w chwili otwarcia menu
komplet zasad nałożył się, przyciski zniknęły, lista skrócona; gracz potwierdził, że zapisu i wczytywania nie ma.

### M0: ochrona zapisu (2026-11-25)

**Znaleziona luka w poprzedniej wersji.** Gra nie tylko ładuje klasy menu `Esc` przy pierwszym otwarciu, ale też
**usuwa je z pamięci** (przy przejściu do świata i kilkanaście sekund po zamknięciu menu) i ładuje od nowa, już bez
blokad. Poprzedni kod po nałożeniu kompletu zasad nie sprawdzał ich do zmiany mapy, więc przy późniejszym otwarciu menu
zapis mógł być dostępny. Nie próbowaliśmy tego na starej wersji; wynika to z kodu i z zachowania gry widocznego w logu.

**Teraz:**

- zasady dzielą się na rdzeń (zapis, wczytywanie, hostowanie z zapisu: 10 funkcji) i resztę;
- co 250 ms DLL sprawdza w pamięci, czy każda blokada jest na miejscu; nowo załadowaną funkcję blokuje od razu,
  także w trakcie ładowania mapy;
- po wejściu do świata multiplayera zasady zostają do zamknięcia gry (utrata serwera i wyładowanie DLL ich nie zdejmują);
- gdy załadowanej funkcji rdzenia nie da się zablokować przez 2 s, klient się rozłącza i pokazuje okno z ostrzeżeniem;
  przy niepełnych zasadach w ogóle nie wchodzi do świata;
- `hooks.cfg` działa tylko w kompilacji badawczej; wywołania funkcji gry zapisują liczby według typu parametru
  i nie liczą zmiennych lokalnych jako parametrów.

**Sprawdzone w grze** (odczyt pamięci i log klienta; pliki zapisów identyczne z kopią po wszystkich próbach):

| Próba | Wynik |
|---|---|
| serwer zatrzymany, gdy gra była w menu głównym | DLL wyładowana, 10 z 10 funkcji z oryginalnym kodem |
| wejście do świata | 5 funkcji `GameMode` zablokowanych; klasy menu usunięte przez grę i zgłoszone |
| jednej blokadzie przywrócony oryginalny bajt | wykryte i nałożone ponownie w mniej niż 200 ms |
| pierwsze i drugie otwarcie menu `Esc` (drugie bez serwera) | 8 funkcji zablokowanych, gdy tylko się pojawiły; 10 z 10; bez przycisków zapisu |
| serwer zatrzymany w świecie, potem zdarzenie wyładowania | blokady zostały, DLL odmówiła wyładowania; launcher każe zrestartować grę |
| funkcja wczytywania celowo zepsuta (nie da się jej zablokować) | rozłączenie po 2 s i okno z ostrzeżeniem |

**Niesprawdzone:** prawdziwy autozapis; odmowa wejścia, gdy zasad nie da się nałożyć już w menu (sprawdzona tylko droga
„zawodzi w świecie”). Między załadowaniem funkcji przez grę a jej zablokowaniem mija do około 50 ms; w tym czasie jest
otwarta. Czarny ekran i powrót do menu po rozłączeniu to etap S5.

### M1: platforma Lua (2026-11-25)

Kod w [`server/scripting/`](../server/scripting), opis dla twórców w [`lua.md`](lua.md). Jest: piaskownica z kopiami
bibliotek dla każdego zasobu, limit pamięci, strażnik czasu, zasoby z `<include>`, jeden gamemode naraz, eksporty
i zdarzenia przekazujące kopie danych, weta, ustawienia, `refresh`, `async`/`await`, JSON w obie strony, pliki we
własnym folderze zasobu. Poprawione przy okazji: funkcje wołane z korutyny mieszały dwa stosy Lua; serwer po `quit` nie
kończył procesu, gdy wejście konsoli zostawało otwarte.

**Sprawdzone** (bez gry): `test_lua` (ucieczki z piaskownicy, 10 pętli próbujących ominąć strażnika, wypełnianie
pamięci, zasoby, gamemode, zdarzenia, eksporty, `async`, JSON, ścieżki plików, wywołania z korutyn z prawdziwym
klientem) i dotychczasowy `test_platform`.

**Znalezione przez testy:** błąd strażnika jest zgłaszany z haka debugowania, a do przechwycenia go Lua działa bez
haków. Funkcja obsługi `xpcall` zapętlona w tym momencie wieszała serwer na stałe. Tak samo mogłoby zadziałać
`__close` korutyny zakończonej tym błędem. Obie drogi są zamknięte (opis skutków w `lua.md`).

**Czego nie ma:** `fetchRemote` (z planu; nic go jeszcze nie używa), przerywania pętli wewnątrz funkcji wzorców
(`string.find` i podobne). Odmowę wejścia na serwer przez skrypt doda M4.

### M2: szyfrowanie połączeń (2026-11-25)

Cały ruch idzie w DTLS 1.2 pod ENet; serwer ma własny klucz, klient go pamięta. Szczegóły i to, czego to nie daje:
[`security.md`](security.md).

**Zmiana wobec planu:** zamiast Mbed TLS 3.6 LTS jest **4.1.2 LTS** (decyzja po sprawdzeniu, że wsparcie 3.6 kończy się
w marcu 2027; 4.1 trwa do marca 2029).

**Sprawdzone** (bez gry): `test_secure` — nic czytelnego na łączu, tożsamość serwera, inny klucz odrzucony, 20% strat od
pierwszego datagramu, powtórki, 20 000 zepsutych i podrobionych datagramów (kilka ziaren losowości), limit na adres,
zalew przywitań; dotychczasowe testy po szyfrowanym łączu; zbudowany serwer z botem, launcherem (zapytanie) i DLL
w programie-atrapie.

**Znalezione przez testy i poprawione:** dwa sposoby przerwania cudzego połączenia podrobionym datagramem (powtórzone
przywitanie; zbędne bajty za rekordem) oraz za krótki czas na wejście przy stratach pakietów.

**W prawdziwej grze** (ten sam komputer): DLL połączyła się po DTLS, weszła do świata na Valley, bot widział przez
serwer pozycję postaci z gry; po zatrzymaniu serwera blokady zapisu zostały; pliki zapisów bez zmian.

**Niesprawdzone:** połączenie przez internet, większa liczba graczy.

### M3: konta, bany, uprawnienia, baza (2026-11-25)

Rdzeń: [`server/core/`](../server/core) (konta, Argon2id, bany, grupy), [`server/db/`](../server/db) (SQLite na osobnym
wątku, migracje, piaskownica SQL). Dla skryptów: [`lua.md`](lua.md); zasady i ograniczenia:
[`security.md`](security.md). Pobrane: SQLite 3.54.1 i wzorcowy Argon2 20190702 (sumy w `third_party/*/MDMP.md`).

**Sprawdzone** (bez gry): `test_accounts` — piaskownica SQL (21 zakazanych instrukcji, zapytanie bez końca), skróty
haseł, logowanie przez prawdziwy serwer i Lua, hasła nieobecne w Lua, logach i bazie, trwałość po restarcie,
ograniczenie zgadywania, uprawnienia, bany konta i adresu, baza ze skryptów, **trzykrotne zabicie procesu w trakcie
zapisów** (baza cała, żaden potwierdzony zapis nie zginął, żaden przelew w połowie); zbudowany serwer z botem
i konsolą. Zabicie procesu to nie to samo co utrata zasilania: tej nie sprawdzano.

**Poprawione przy przeglądzie:** ban konta był zdradzany każdemu, kto podał jego nazwę; pięć błędnych prób od obcej
osoby blokowało logowanie właścicielowi.

**Jeszcze nie ma:** MySQL/MariaDB (M14), zmiany i odzyskiwania hasła, weta przy wejściu na serwer (M4).

### S3a: okna RmlUi poza grą (2026-11-25)

- RmlUi 6.3 i FreeType 2.14.3 w `third_party/`, renderer DirectX 12 z RmlUi.
- [`client/ui/`](../client/ui/ui_runtime.h): okna serwera z danymi z `showUI`/`setUIData`, akcje `data-action`
  z polami formularza, pliki tylko z listy serwera, podstawowy styl, czcionki z Windows i z serwera, obrazki przez
  Windows. [Opis](ui.md).
- `mdmp_ui_preview`: podgląd zasobu z własnymi danymi albo jako gracz prawdziwego serwera.
- Sprawdzone: `test_ui` (bez ekranu, 220 sprawdzeń) oraz w oknie DirectX 12 ze zrzutami: `welcome` w kilku
  rozmiarach, `login`, okno próbne z PNG z przezroczystością, listą, przewijaniem i polami; minimalizacja, powiększenie
  i seria zmian rozmiaru; z lokalnym serwerem: pobranie plików, kliknięcia do Lua, nowe dane, rejestracja konta.
  Mysz i pisanie w tych próbach wysyłał skrypt jako komunikaty okna, nie człowiek. Przeciągania krawędzi myszą
  i skalowania ekranu innego niż 100% w oknie DirectX 12 **nie sprawdzono**.
- **Dalej:** S3b, czyli rysowanie w grze (swapchain, w tym XeFG) i dzielenie myszy oraz klawiatury z grą.

### S3b: okna w grze (2026-11-26)

**Co pokazała gra** (tylko odczyt, przed rysowaniem): jeden swapchain 1920×1080 w formacie `R10G10B10A2`, 3 bufory,
wyświetlany przez `libxess_fg.dll` (nakładkę XeFG, także przy wyłączonym generowaniu klatek) na kolejce, której ten
wątek używa do pracy. Karta: AMD Radeon RX 9070.

**Jak:** [opis](ui.md#for-client-authors). Najpierw prostokąt (sama zmiana koloru fragmentu bufora), potem RmlUi,
na końcu mysz i klawiatura. Zapasów z planu (XeFG wyłączone na siłę, MinHook, osobne okno) nie trzeba było używać.

**Sprawdzone w grze** (kopia zapisów przed próbami, po nich wszystkie 11 plików bez zmian; mysz i klawiaturę
wysyłało narzędzie do sterowania komputerem, nie człowiek):

- okno `welcome` w menu, na ekranie ładowania i w świecie; 59,9–60 klatek na sekundę przy limicie gry 60;
- kliknięcie → Lua → nowe dane w oknie; wpisane i wklejone polskie znaki dotarły do skryptu;
- przy oknie przytrzymanie W trafiło do pola, a postać stała; po F10 i po zamknięciu okna postać chodziła;
- zmiany buforów robione przez grę (pełny ekran ↔ okno) i 30 minimalizacji z powrotem: warstwa przygotowuje się
  od nowa, bez błędów; pamięć i uchwyty przez ostatnie 20 rund bez zmian;
- **2 godziny 26 minut** ciągłego rysowania okna (523 246 klatek) bez błędu. Postać wtedy stała, a build nie miał
  jeszcze własnego kursora i schowka.

**Próba z XeFG i inną rozdzielczością** (ustawienia zmieniane w menu gry, za zgodą; po próbie zapisy i pliki
ustawień przywrócone do stanu sprzed niej):

- XeSS z generowaniem klatek 2x (gra sama przechodzi wtedy na „pełnoekranowy w oknie”). Klatki zaczął wyświetlać drugi
  wątek, kolejka została ta sama. W minutę 3600 wyświetlonych klatek i okno na 3600; kliknięcie działa. Że
  generowanie rzeczywiście działało, potwierdza log gry (przy wyłączaniu: `Is XeFG enabled with API: true`). Samych
  klatek pośrednich nie liczyliśmy.
- „W oknie” 1600×900: bufory 1600×900, okno przeskalowane, kliknięcie trafia. (W trybie „pełnoekranowy w oknie” sama
  zmiana rozdzielczości zostawia bufory 1920×1080.)
- **30 minut** z oknem na ekranie, XeFG włączonym, w oknie 1600×900, z 12 minimalizacjami: około 105 tysięcy klatek
  z oknem, bez błędów. Pamięć gry: 6911 MB na początku, 7032 po 10 minutach, 7040 od 20. do 30. minuty; uchwyty bez
  przyrostu.
- Wyłączenie XeFG i powrót na pełny ekran 1920×1080 przy działającym kliencie: w minutę 3599 klatek i okno na 3599.

Kryterium etapu z planu (30 minut, rozdzielczość, Alt-Tab, XeFG włączone i wyłączone, bez awarii) jest spełnione.

**Niesprawdzone:** HDR, zmiana rozdzielczości w trybie pełnoekranowym, **kamera przy prawdziwej myszy** (czy stoi przy otwartym oknie i wraca po zamknięciu: narzędzie przesuwa kursor, ale raczej nie
wysyła surowych danych, którymi gra obraca kamerę; test bez gry sprawdza tylko, że klient je zatrzymuje), pad, okno logowania w grze, inne karty graficzne, nakładki innych programów. Próby 30 minut
z używaniem okien na ostatecznej wersji nie było.

### S1: postać bez lokalnej symulacji (2026-11-26)

W świecie multiplayera klient ([`player_control`](../client/game/player_control.h)):

- **wyłącza potrzeby, obrażenia i śmierć** przełącznikami gry `bUnlimitedHP`, `bUnlimitedFood` i `bUnlimitedWater`
  (`AMD_PlayerState`), pilnowanymi co pół sekundy. Z planu wystarczył pierwszy sposób, zapasów nie trzeba było;
- **ukrywa HUD** własną funkcją gry `HideHUD`; menu pod `Esc` przywraca go po zamknięciu (`ShowHUD`), więc `ShowHUD`
  jest zablokowane, dopóki HUD ma być ukryty;
- umie **teleportować** (`K2_TeleportTo`), **zamrozić** postać (wejście ruchu ignorowane, ruch wyłączony) i **zablokować
  sprint** (blokada warunkowa funkcji klawisza). Do M5 te trzy rozkazy daje tylko kompilacja badawcza
  (`hooks.cfg`: `do player.teleport x y z yaw`, `freeze 1`, `sprint 0`, `hud 0`).

**Sprawdzone w grze** (wartości czytane z pamięci narzędziem [`read_stats.py`](../tools/read_stats.py); kopia zapisów
przed próbami, po nich wszystkie 11 plików bez zmian):

| Próba | Wynik |
|---|---|
| bez zmian w grze | jedzenie i woda spadały (w ok. minutę do 0,97 i 0,96) |
| same flagi jedzenia i wody | przez 75 s bez zmian |
| `DecreaseHealth` z całym zdrowiem, **bez** flagi (kontrola) | postać ginie |
| to samo z flagą | zdrowie 1,00 |
| upadek z 25 m (gra wywołała `DecreaseHealth`) | zdrowie 1,00; postać leży bezwładnie, aż gracz naciśnie spację |
| HUD po otwarciu i zamknięciu menu pod `Esc` | zostaje ukryty; rozkaz pokazania i ukrycia działa |
| sprint zablokowany / dozwolony | Shift+W: 380 cm/s (jak chód) / 650 cm/s |
| zamrożenie: Shift+W i skok | postać nie ruszyła się; po odmrożeniu sprint działa |
| **30 minut** w świecie, zwykła kompilacja | zdrowie, jedzenie i woda cały czas 1,00, bez śmierci; potem postać chodzi |

**Co z tego nie wynika:** przełączniki działają w grze gracza, więc oszust może je zmienić. S1 tylko wyłącza lokalną
symulację; liczby będzie trzymał serwer (M9). Wytrzymałość (`Stamina`) zostaje z gry. Powiadomienia o odkryciach to
osobny widżet i nadal się pokazują, a czas świata (w próbie zapadła noc) liczy gra. **Niesprawdzone:** zimno, trucizna,
utonięcie i śmierć ze starości (liczymy na tę samą ochronę zdrowia), zamrożenie w powietrzu, teleport w teren lub
pod ziemię.

### S2: blokady świata gry (2026-11-26)

W świecie multiplayera nie ma ekwipunku gry, podnoszenia, pauzy, NPC, zwierząt, zadań ani cheatów gry. Blokady są
wbudowane ([`game_rules.cpp`](../client/game/game_rules.cpp)) i wszystkie nakładają się już w menu głównym (35 z 35),
więc **klient nie wchodzi do świata, dopóki którejś brakuje**, na przykład po aktualizacji gry. Pauzę i ekwipunek
obsługuje [`player_control`](../client/game/player_control.cpp).

**Sprawdzone w grze** (przed każdym uruchomieniem kopia zapisów, po zamknięciu wszystkie 11 plików bez zmian;
„kompilacja badawcza” = rozkazy i wywołania z `hooks.cfg`):

| Co | Jak | Sprawdzenie |
|---|---|---|
| ekwipunek, mapa, umiejętności, dziennik | zablokowane `PC_Player.EventToggleInventory` (wszystkie wejścia do księgi) | klawisze I, Tab, M i J: zatrzymane, nic się nie otwiera |
| pusty ekwipunek | `ClearArmorSlot(8)` (pochodnia) i `ClearInventory_BPI(tylko lista)`, pilnowane co pół sekundy | 9 pozycji nowej gry → 0, szybkie sloty puste, `F`: „Nie masz przypisanej pochodni” |
| ubranie zostaje | sloty butów, spodni i koszuli bez zmian | bot widziany w koszuli i spodniach (czy ma buty, w ciemnym lesie nie widać) |
| podnoszenie (i każda interakcja pod `E`) | `PressedInput_InteractAction`, dodatkowo `PickUpItem` | nad kapeluszem napis „Weź”; `E` dwa razy zatrzymany, kapelusz leży. `PickUpItem` żadna próba nie wywołała |
| pauza | gra pauzuje funkcją silnika, której nie da się zablokować w skryptach; klient zdejmuje pauzę w następnej klatce (`SetGamePaused`) | gra zapauzowała się 3 razy (m.in. po otwarciu menu pod `Esc`): pauza zdjęta za każdym razem, menu działa dalej |
| NPC | `BP_NPC_Manager.SpawnNPC` | bez blokady 145 postaci, z blokadą żadnej (ok. 150 zatrzymanych wywołań) |
| zwierzęta dzikie i gospodarskie | `SpawnAnimals`, `SpawnAnimalsOnDemand`, `SpawnHusbandryAnimal` | żadnego (bez ostatniej blokady 62 gospodarskie); także po przejściu na teren królików |
| zadania i ich powiadomienia | `StartQuest`, `CreateQuestNotification_BPI` | 0 przyjętych zadań i 0 celów; **same te funkcje nie zostały wywołane** w żadnej próbie z blokadami |
| samouczki | `TryToCreateHUDTutorial_BPI` | wywołana (kompilacja badawcza): zatrzymana |
| cheaty | gra włącza je tylko w trybie debugowania; zablokowane `IsCheatVersion`, `ExecuteCheat`, `ToggleCM`, `CheatMenu` | `IsCheatVersion` gra wywołała sama: zatrzymane; `ToggleCM` i `CheatMenu` wywołane (badawcza): zatrzymane. Klawiszy numerycznych narzędzie nie umie nacisnąć, a ich obsługa wywołana z kodu kończy się przed `ExecuteCheat` |

**Poprawki z prób:** pełne `ClearInventory` rozbierało postać, a że inni gracze są rysowani z kopii siatek lokalnej
postaci, widać ich było w bieliźnie; dlatego czyszczona jest tylko lista i slot pochodni (sama lista zostawiała
pochodnię pod `F`). Gra bez końca ponawia tworzenie dzikich zwierząt (ok. 60 wywołań na sekundę), więc dziennik klienta
po kilku pierwszych liniach o danej blokadzie sumuje je raz na minutę.

**Poza zakresem S2, nadal działa:** menu tworzenia pod `Q` (budowanie; do katalogu funkcji w M5), tryb inspektora,
„Odblokuj postać” i „Menu główne” w menu pod `Esc` (bezpieczny powrót: S5), powiadomienia o odkryciach (np. o
siedlisku królików, choć zwierząt nie ma) i ławice ryb w wodzie. Jak w S1: to wszystko dzieje się w grze gracza i nie
zatrzyma oszusta; o ekwipunku i świecie będzie decydował serwer (M10, M11).

### S5: powrót do menu, rzut świata na ekran, wygląd (2026-11-26)

**Powrót do menu po utracie serwera** (wbudowany w klienta, [`dllmain.cpp`](../client/dll/dllmain.cpp)): od razu pojawia
się własne ciemne okno klienta ([`own_windows.h`](../client/game/own_windows.h)) na cały ekran, które zabiera grze mysz
i klawiaturę, a gra wraca do menu głównego tą samą funkcją, której używa „Menu główne” pod `Esc`
(`GM.ReturnToMainMenu`). W oknie jest przycisk „Zamknij grę”, bo blokady zapisu trwają do zamknięcia gry. Kto sam
wybierze „Menu główne”, ten opuszcza serwer i widzi to samo okno. Gdyby potem wszedł do jakiegokolwiek świata, gra od
razu znów wróci do menu: zapis jest zablokowany, więc rozegrany tam postęp po cichu by przepadł. Gdy zawiedzie sama
ochrona zapisu, klient niczego w grze nie uruchamia (zostaje ostrzeżenie jak dotąd).

| Próba (kopia zapisów przed każdym uruchomieniem, po zamknięciu wszystkie 11 plików bez zmian) | Wynik |
|---|---|
| serwer wyłączony na siłę, gdy gracz stoi w świecie (badawcza i zwykła kompilacja) | rozłączenie po 5–6 s (limit czasu połączenia), okno od razu, menu po kolejnych 2–4 s; gra nie próbowała zapisać, blokady wróciły w menu |
| „Menu główne” pod `Esc` i potwierdzenie pytania gry | serwer: gracz wyszedł; to samo okno |
| okno ukryte `F10`, świat załadowany z kodu (kompilacja badawcza) | po 0,7 s w świecie z powrotem w menu |
| „Zamknij grę” (badawcza i zwykła) | gra zamyka się normalnie, bez awarii |

**Rzut świata na ekran** (`PlayerControl::Project`, funkcja gry `ProjectWorldLocationToScreen`; piksele widoku,
przy 1920×1080 te same co klatki). Sprawdzony pierścieniem z naszego RmlUi, przesuwanym co klatkę (tak mają działać
znaczniki z M11; rozkazy `do player.mark` i `sway` w kompilacji badawczej):

- pierścień leży na środku kapelusza (przedmiot w środku i przy dolnej krawędzi ekranu), na sierpie i na trzonku
  łopaty; punkt za plecami daje „niewidoczny” i pierścień znika;
- przy obrocie kamery do 60°/s w jedynym pomiarze odjechał o ok. 11 pikseli więcej niż w bezruchu (mniej więcej jedna
  klatka opóźnienia). Przy szybkim ruchu myszą będzie to więcej: dla nazw nad głowami do przyjęcia albo do
  poprawienia w M13 przewidywaniem obrotu.

**Niesprawdzone:** inne rozdzielczości, XeFG, kamera pod prawdziwą myszą.

**Wygląd.** Gra opisuje postać liczbami: u gracza `CustomCharacterParams` (ok. 30 numerów: twarz, oczy, fryzura,
broda, kolory) i kolory skóry oraz włosów, a mieszkańców składa z modułów tabeli `DT_NPCMeshesGen` (głowa, tułów,
dłonie, nogi, buty, fryzura i inne). Próba (ówczesna kompilacja badawcza, `do player.npclook`): awatar innego gracza złożony
z męskich modułów o podanych numerach, doczytanych funkcją gry `LoadAsset_Blocking`, rusza się i wygląda inaczej niż
lokalna postać; dwa zestawy numerów dały dwie wyraźnie różne postaci (dłonie są w siatce tułowia, osobny moduł dłoni
nr 0 się nie wczytał). **Zapas do M13 działa już teraz:** awatary kopiują wygląd lokalnego gracza. **Niesprawdzone:**
kobiety, kolory skóry, włosów i tkanin, nakrycia głowy, twarz z kreatora postaci, ubrania jako przedmioty.

**Poprawka przy okazji:** `Call` przechowuje tylko odwołanie do opisu funkcji; pierwsza wersja rzutu dała mu opis
tymczasowy i nic nie rzutowała. Taki zapis już się nie skompiluje.

### M4: przebieg wejścia, protokół 4 (2026-11-26)

O wejściu decyduje gamemode ([protokół](protocol.md), [Lua](lua.md#entering-the-world-and-client-rules)):

- **Bez gamemode'u nikt nie wchodzi**; `onPlayerConnect` może odmówić, zanim serwer cokolwiek o graczu zapamięta.
  Zatrzymanie gamemode'u wyrzuca graczy, restart nie.
- **Zasady klienta** (`Policy`): funkcje gry są wyłączone, dopóki włącza je któryś zasób; na liście są tylko te, które
  klient naprawdę przełącza (w M4 `hud` i `sprint`; pełny katalog w M5). Zatrzymany zasób zabiera swoje.
- **Wejście do świata** (`spawnPlayer` → `EnterWorld` → `Spawned` → `onPlayerSpawn`) z numerem, który niosą pakiety
  ruchu: stare i przedwczesne przepadają. Mapę i miejsce wybiera skrypt, gra dostaje tylko nazwę mapy z listy.
- **Odtwarzanie:** `onPlayerReady` w każdym zasobie, także po jego restarcie.
- **W rdzeniu nie ma czatu**; komendy uruchamia `executeCommand`. `welcome` jest teraz przykładowym gamemode'em.
- Klient w grze liczy i podaje SHA-256 pliku gry (sprawdzanie wersji: M15).

**Sprawdzone bez gry** (kryterium planu): nowy zestaw [`test_join`](../tests/test_join.cpp): program `mdmp_bot`
przechodzi całą drogę z dostarczanym `welcome`; pusty gamemode nie daje funkcji, okien, wejścia ani widoczności
graczy; odmowa i zły skrót gry; zasady należą do zasobów; ruch sprzed wejścia i ze starego wejścia nie jest widoczny;
po restarcie zasobu i ponownym połączeniu serwer wszystko odtwarza. Celowo zepsute dwie reguły serwera dały w nim
9 błędów. Pozostałe testy przepisane na protokół 4.

**W grze** (tymczasowy gamemode, ten sam komputer): klient przyjął zasady, wszedł do świata po `EnterWorld`, postać
stanęła w podanym miejscu (serwer widział te współrzędne), po 45 s nowe zasady i drugie miejsce; po wyłączeniu
serwera okno i powrót do menu. Blokada sprintu z pierwszych zasad nałożyła się; **biegu po jego włączeniu nie
sprawdzono** (na wierzchu było inne okno). Niesprawdzone w grze: okno logowania przed wejściem, `--no-autojoin`.

### M5: katalog funkcji, kolejki klienta, wejście do świata (2026-11-26)

- **Katalog funkcji** ([`features.h`](../client/game/features.h), [opis](lua.md#game-features)): `hud`, `sprint`,
  `inventory`, `interaction`, `building`, `combat`, `pause`, `npcs`, `animals`. Każda domyślnie zablokowana funkcją
  gry (blokady warunkowe) albo pilnowana przez klienta (ekwipunek, pauza). Wszystkie blokady muszą być na miejscu,
  zanim klient wejdzie do świata (40 z 40 już w menu głównym). Brakującą funkcję klient zgłasza, nie wchodzi i zostaje
  wyrzucony.
- **Klient:** wątki sieci i gry rozmawiają ograniczonymi kolejkami ([`commands.h`](../client/game/commands.h));
  gdy gra nie nadąża, klient wychodzi z serwera zamiast gubić polecenia. Kod wątku gry jest w
  [`adapter.cpp`](../client/game/adapter.cpp), decyzje o wejściu w [`entry.cpp`](../client/game/entry.cpp) (bez
  gry), most do okien w [`ui_bridge.h`](../client/dll/ui_bridge.h).
- **Wybór mapy:** `spawnPlayer(g, { map = "oxbow" })`, gdy gracz jest w innym świecie, prowadzi grę przez menu główne
  na tamtą mapę; to nie jest wyjście z serwera.
- „Odblokuj postać” w menu pod `Esc` jest zablokowane i ukryte (przenosiło postać z pominięciem serwera); sama gra
  nadal może tą drogą wyciągnąć postać spoza mapy.

**Sprawdzone bez gry:** [`test_client_game`](../tests/test_client_game.cpp) (wejście, zmiana mapy, odejście,
utrata serwera, katalog, kolejki; 79 sprawdzeń), w `test_join` klient bez funkcji zostaje wyrzucony.

**W grze** (tymczasowy gamemode sterowany z pliku; przed każdym uruchomieniem kopia zapisów, po zamknięciu wszystkie
11 plików bez zmian):

| Próba | Wynik |
|---|---|
| wszystko włączone przed wczytaniem Valley | 147 NPC, zwierzęta gospodarskie i dzikie, 9 przedmiotów nowej gry zostało, HUD, bieg 650 cm/s, `I` otwiera księgę, a ta pauzuje świat |
| wyłączenie wszystkiego **przy otwartej księdze** | pauza zdjęta, ekwipunek opróżniony, HUD ukryty, księga dała się zamknąć `I` |
| potem `I`, `Q`, oba przyciski myszy, `E`, Shift+W, `Esc` | każdy klawisz zatrzymany, Shift+W: 340 cm/s zamiast biegu, menu pod `Esc` nie pauzuje i nie ma „Odblokuj postać” |
| przeniesienie na Oxbow | przez menu główne, postać stanęła, serwer nie uznał tego za wyjście |
| świeży start na Oxbow ze wszystkim wyłączonym | tylko postać gracza, bez ekwipunku |
| włączenie wszystkiego i powrót na Valley | 150 NPC, zwierzęta, ekwipunek nowej gry |
| „Menu główne” pod `Esc` i „Zamknij grę” | jak w S5 |
| dostarczany `welcome` i wyłączenie serwera | włączony tylko sprint; okno i powrót do menu |

**Błąd znaleziony w próbach (był od S2):** na Oxbow mieszkańców tworzy `SpawnMultiNPC`, która nie przechodzi przez
zablokowane `SpawnNPC`, więc mimo blokady było ich 92. Teraz obie funkcje są zablokowane (71 + 21 zatrzymanych, 0 NPC).
S2 sprawdzało tylko Valley. **Niesprawdzone:** mapa Backwood; włączone `interaction`, `building` i `combat` (próby
sprawdziły ich wyłączenie); odmowa wejścia klienta bez funkcji w grze (tylko w testach); wejście na inną mapę z
miejscem `x y z`.

### M6: okna w grze, klawisze i błędy (2026-11-26)

- **Protokół 5:** `Keys` i `Key` ([opis](protocol.md#keys)). Lua ma [`bindKey` i `unbindKey`](lua.md#keys)
  w stylu MTA. Klient tylko słucha komunikatów okna gry ([`keys.h`](../client/game/keys.h)).
- **Enter:** `data-submit` w oknie ([opis](ui.md#clicks-and-forms)).
- **Blokada:** przy oknie modalnym klient włącza w grze `SetIgnoreMoveInput` i `SetIgnoreLookInput` (liczniki silnika),
  a potem je oddaje ([`player_control.cpp`](../client/game/player_control.cpp)).
- **Błędy okien:** funkcja `uierrors` pokazuje [listę](ui.md#window-errors).
- Przykładowy gamemode: `F2` chowa i pokazuje okno, Enter w polu wita, ustawienie `uiErrors`.

**Sprawdzone bez gry:** klawisze z komunikatów okna ([`test_client_game`](../tests/test_client_game.cpp)), cała droga
`bindKey` przez serwer i Lua, w tym zasoby, limit i fałszywe puszczenia ([`test_join`](../tests/test_join.cpp), bot
naciska `F2` w `welcome`), Enter i okno nad innymi ([`test_ui`](../tests/test_ui.cpp)), na klatkach: Enter, kto ma
klawiaturę i lista błędów ([`test_game_ui`](../tests/test_game_ui.cpp)).

**W grze** (tymczasowy gamemode: kopia `welcome` z przypisanym `k` i celowo zepsutym oknem; przed uruchomieniem kopia
zapisów, po zamknięciu wszystkie 11 plików bez zmian):

| Próba | Wynik |
|---|---|
| polski tekst w polu i Enter | serwer dostał „Zażółć gęślą jaźń kkk” (tekst wkleiło narzędzie testowe przez schowek) |
| `k` naciskane przy oknie, potem W przez 3 s | litery w polu, skrypt `k` nie usłyszał; postać stała |
| `F2` przy oknie | okno zniknęło, skrypt usłyszał `F2`, gra znów przyjmuje ruch i obrót (`IsMoveInputIgnored`, `IsLookInputIgnored`: nie) |
| `k` i W bez okna | skrypt usłyszał naciśnięcie i puszczenie; postać przeszła ok. 700 jednostek |
| `F2` jeszcze raz | okno wróciło, ruch i kamera znów trzymane (oba: tak); `F10` je oddał i zabrał z powrotem |
| lista błędów | błąd stylu i brakująca zmienna zepsutego okna na liście; okno pod nią przyjęło kliknięcie, a gdy została sama lista, postać chodziła |
| wyłączenie serwera przy oknie | własne okno klienta, powrót do menu, „Zamknij grę” zamknął grę |

Po próbach z listy usunięte zostały wiersze RmlUi z miejscem błędu (`^`); sprawdzone w testach, w grze już nie.
**Niesprawdzone:** pad (nie ma go na tym komputerze); obrót kamery prawdziwą myszą przy otwartym oknie (blokadę
sprawdza tylko odpowiedź gry); pisanie polskich znaków klawiaturą w grze po tej zmianie (w S3b działało); czy gra sama używa
`F2` (przy naciśnięciach nic się w niej nie otworzyło, ale gry pod tym kątem nie przeszukano).

### M7: Roleplay, część 1 (2026-11-27)

- **Gamemode [`rp`](gamemode.md)**, domyślny w `server.cfg`, z zasobami `rp_policy`, `rp_auth`, `rp_characters`,
  `rp_ui` i `rp_chat`. Wszystkie zasady są w Lua. Planowanego `rp_core` na razie nie ma: nic jeszcze nie jest wspólne
  poza tym, co udostępnia `rp_characters`. `welcome` został małym przykładem i nie startuje sam.
- **Dla niego w platformie:** `getPlayerRotation`, `data-cancel` (Esc) w oknach, do 256 słów w komendzie, a zmiana
  gamemode'u zatrzymuje zasoby dołączane tylko przez stary.
- **W grze:** wyłączony `hud` ukrywa też powiadomienia gry (np. „Odkryto miejsce występowania”), które w M6 były
  widać mimo ukrytego HUD-u.

**Sprawdzone bez gry** (nowy zestaw [`test_rp`](../tests/test_rp.cpp), dostarczane zasoby, prawdziwy serwer):
rejestracja i błędne logowanie, nazwiska (także polskie, odmowy i powtórki), wejście do świata, drugi gracz, czat
i zasięgi wszystkich komend, tekst jako tekst, długość i limit wiadomości, zapis co kilka sekund, wyjście przez menu
gry, **restart serwera na tych samych plikach** i powrót w zapisane miejsce, najwyżej 3 postacie, restart `rp_chat`
i `rp_characters` w trakcie gry, to samo konto drugi raz, zmiana gamemode'u, brak haseł w dzienniku. Celowo zepsute
dwie reguły (zapis przy wyjściu, zasięg szeptu) dały 5 błędów. Okna `rp` w [`test_ui`](../tests/test_ui.cpp).

**W grze** (dostarczany `rp`, osobna baza na próbę; przed każdym uruchomieniem kopia zapisów, po zamknięciu wszystkie
11 plików bez zmian; dane konta testowego z testów projektu):

| Próba | Wynik |
|---|---|
| okno logowania w menu głównym | jest przed wejściem do świata, pole nazwy od razu ma kursor; rejestracja działa |
| nowa postać, „małgorzata” i „ŻAK” zatwierdzone Enterem | „Małgorzata Żak”; po jej wybraniu wejście do świata, HUD i powitanie w czacie |
| `T`, wiadomość z polskimi znakami, `/me`, `/pomoc`, `Esc` | czat działa; przy otwartej linii ruch i kamera trzymane; `Esc` zamknął bez wysłania |
| sprint ok. 76 m i „Menu główne” | w bazie to samo miejsce i kierunek co w dzienniku klienta |
| serwer zabity i uruchomiony od nowa, logowanie (Enterem, nazwa małymi literami) | postać na liście; po wyborze stanęła dokładnie w zapisanym miejscu i przez minutę się nie ruszyła; ten sam widok |
| druga postać i marsz od startu nowej gry | gra pięć razy próbowała pokazać powiadomienie, każde zatrzymane |
| dzienniki serwera i klienta | bez haseł |

Klient przenosi postać na zapisane miejsce ok. 1 s po jej pojawieniu się w świecie; do tej chwili stoi ona na starcie
nowej gry (czy zawsze zakrywa to jeszcze ekran ładowania, nie sprawdzono). HUD i czat zostają na wierzchu menu pauzy gry. **Niesprawdzone:** dwóch graczy naraz w prawdziwej grze
(czat między graczami tylko w testach), miejsca daleko od startu (inne obszary mapy; sprawdzone ok. 76 m), zapis, gdy
postać jedzie wierzchem, Backwood i Oxbow w `rp`, zerwanie połączenia w trakcie wchodzenia. Pozycję mówi klient: do
M8 można ją sfałszować.

### M8: ruch kontrolowany przez serwer (2026-11-27)

- **Sprawdzanie ruchu** ([`movement.h`](../server/core/movement.h), [opis](protocol.md#movement-checking)): limity na
  zegarze serwera z odłożonym zapasem na lagi, korekta `Correct` (protokół 6), inni widzą tylko przyjęty ruch,
  czas nadawcy nie wyprzedza serwera. W `server.cfg` `movement_check enforce|log|off`.
- **Lua:** `setPlayerMovementLimits`, `getPlayerMovementLimits`, `onPlayerMoveViolation`. `rp` daje 800 cm/s z biegiem,
  500 bez i usuwa po 30 korektach w minutę; nowe postacie na Valley zaczynają w podanym miejscu, więc ich pierwsza
  pozycja też jest sprawdzana.
- **Klient:** po korekcie postać staje w podanym miejscu i traci pęd; kamera zostaje.

**Sprawdzone bez gry** (nowy zestaw [`test_movement`](../tests/test_movement.cpp)): na symulowanym zegarze uczciwy ruch
przy siedmiu rodzajach złej sieci (wahania do 400 ms, wstrzymania do 4 s, 30% strat, 3 s ciszy), po 20 losowań, oraz
skoki, schody i upadek — bez korekt; speedhack, lekkie przekroczenie, teleport, latanie i „chciwy” oszust w 200
losowaniach nie wyprzedzają limitu. Przez prawdziwy serwer z Lua i proxy z opóźnieniami: uczciwy gracz bez korekt,
oszuści cofani i niewidoczni dla innych, nieposłuszny klient zgłoszony, tryb `log` niczego nie cofa. Zasady `rp` w
[`test_rp`](../tests/test_rp.cpp).

**Poprawki z testów:** pierwsza wersja korygowałaby uczciwego gracza z lagiem tuż po spawnie, gubiła odłożoną sekundę
po dłuższej ciszy (korekty przy stratach i skokach opóźnienia) i dawała po każdej korekcie nowy zapas, który oszust
mógł sobie zbierać.

**W grze** (kompilacja badawcza daje teleport i przyspieszenie z pliku; po próbach zbudowana zwykła; przed każdym
uruchomieniem kopia zapisów, po zamknięciu wszystkie 11 plików bez zmian):

| Próba | Wynik |
|---|---|
| `movement_check log` z ostrzejszymi limitami (bieg 700, w górę 700, w dół 4500): chód, długi zbieg, skoki, cofanie, ruch w bok | żadnego zgłoszenia |
| upadek z 25 m po podniesieniu postaci teleportem | zgłoszone tylko podniesienie („rise 2514”), sam upadek nie |
| `enforce`, domyślne limity: ok. 70 m biegiem, skoki, cofanie | bez korekt |
| trzykrotne przyspieszenie czasu postaci i bieg 4 s | korekty co ok. 0,3 s; postać przeszła ok. 39 m (potrójny sprint dałby ok. 78) |
| teleport o ok. 40 m | cofnięta po ok. 30 ms dokładnie w poprzednie miejsce |
| przyspieszenie dalej | po 30. korekcie w minucie `rp` usunął gracza; w bazie ostatnie przyjęte miejsce |

**Niesprawdzone:** Cheat Engine (jego instalacja to osobna zgoda), prawdziwy lag przez internet i drugi komputer,
wierzchowce i pływanie w limitach, mapy Oxbow i Backwood. Przy uporczywym speedhacku postać szarpie się co ok. 0,3 s.
Okno po wyrzuceniu nie mówi graczowi, dlaczego go usunięto.

### M9: potrzeby, śmierć, odrodzenie (2026-11-27)

- **Serwer** trzyma statystyki gracza i to, czy postać żyje (protokół 7, `Life`); martwej nie słucha i nie pokazuje.
  [Lua](lua.md#stats-and-death): `setPlayerStat`, `getPlayerStat`, `killPlayer`, `isPlayerDead`, `onPlayerWasted`.
- **`rp_needs`** ([opis](gamemode.md#needs-and-death)): zdrowie, sytość, nawodnienie, śmierć, odrodzenie, zapis
  z postacią. Okno śmierci i paski to RmlUi.
- **Klient** kładzie martwą postać funkcją gry `Ragdoll`, ignoruje jej chodzenie i stawia ją `Un_Ragdoll Event`.

**Sprawdzone bez gry:** wartości i granice, śmierć (brak ruchu i widoczności, „żyje” przed wejściem), cały przebieg
`rp` od pełnych pasków do śmierci i odrodzenia, przyciski naciśnięte za wcześnie, martwy po wyjściu i po restarcie
serwera i zasobu, czat martwego, okna ([`test_join`](../tests/test_join.cpp), [`test_rp`](../tests/test_rp.cpp),
[`test_ui`](../tests/test_ui.cpp)). Zepsute dwie reguły `rp_needs` dały 9 błędów.

**W grze** (przed każdym uruchomieniem kopia zapisów, po zamknięciu wszystkie 11 plików bez zmian; czasy skrócone):

| Próba | Wynik |
|---|---|
| zapis w pamięci gry jak z Cheat Engine (kompilacja badawcza): zdrowie 0, jedzenie i woda pełne, ochrona zdrowia wyłączona | w pamięci gry zdrowie 0,00 i jedzenie 1,00 ([`read_stats.py`](../tools/read_stats.py)); paski serwera bez zmian (zdrowie 100, sytość dalej spada), postać żyje; ochronę klient przywrócił po pół sekundy |
| głód do końca | postać padła (kamera z zewnątrz), okno z przyczyną „głód” i odliczaniem, zdrowie 0 |
| `F10`, spacja i W, gdy nie żyje | gra ignorowała chodzenie; spacja próbowała ją podnieść, klient kładł ją znowu; leżąc, zsunęła się ok. 2 m po zboczu |
| pierwsze odrodzenie | **błąd:** klient wołał `Un_Ragdoll`, a funkcja nazywa się `Un_Ragdoll Event` (sprawdzone w działającej grze); postać przeniosła się na start, ale leżała |
| po poprawce: śmierć i odrodzenie | gra potwierdziła, że nie leży; postać stanęła na starcie i przeszła ok. 11 m, bez zgłoszeń ruchu |

**Niesprawdzone:** sam Cheat Engine (próba pisała w te same miejsca pamięci przez kompilację badawczą), drugi gracz
widzący śmierć w prawdziwej grze, śmierć z pragnienia i powrót martwej postaci po wyjściu w grze (tylko w testach),
śmierć na wierzchowcu, w wodzie i w trakcie wczytywania, mapy Oxbow i Backwood. Nie ma obrażeń od upadku ani
jedzenia i wody (ekwipunek: M10).

### M10: przedmioty, transakcje, ekwipunek (2026-11-27)

- **Rdzeń** ([`items.cpp`](../server/core/items.cpp)): stosy z numerami w pojemnikach, tabele `mdmp_*` w bazie
  skryptów, transakcje razem z instrukcjami SQL skryptu. [Lua](lua.md#items-and-containers): `defineItem`,
  `createContainer`, `getContainerItems`, `inventoryTransaction`. Protokół bez zmian: okno używa zdarzeń z okien.
- **`rp_inventory`** ([opis](gamemode.md#inventory)): okno RmlUi, jedzenie i woda, przekazywanie osobie obok, zestaw
  startowy raz na postać. Posiłek zapisuje się w tej samej transakcji, która zabiera jedzenie.

**Sprawdzone bez gry** ([`test_items`](../tests/test_items.cpp), [`test_rp`](../tests/test_rp.cpp),
[`test_ui`](../tests/test_ui.cpp)):

- operacje, limity, błędy; 3000 losowych próśb (wiele błędnych): zawartość zawsze zgadza się z tym, co dodano
  i zużyto, a odrzucona prośba niczego nie rusza;
- 40 próśb o jeden stos naraz: dostaje go jedna; 5 chlebów dla 40 chętnych: 5; podarunek „raz” dla 10: 1;
- **serwer zabijany w trakcie pracy** (6 razy z rzędu na tej samej bazie, 8 transakcji w drodze): suma przedmiotów
  w pojemnikach zgadza się z księgą zapisywaną w tych samych transakcjach, nic potwierdzonego nie ginie. Gdy
  celowo zapisałem księgę osobno, po transakcji, test wykrył to w 4 z 5 uruchomień;
- w `rp`: okno, jedzenie, przekazywanie, podrobione i spóźnione prośby, złe liczby, za dużo do niesienia, oboje
  dają sobie rzeczy naraz, śmierć, restart zasobu i serwera, posiłek przerwany przed zapisem potrzeb.

**W grze** (jeden komputer, drugim graczem był bot; przed każdym uruchomieniem kopia zapisów, po zamknięciu
wszystkie 11 plików bez zmian):

| Próba | Wynik |
|---|---|
| `I` po wejściu do świata | okno z zestawem startowym (3,1 z 30,0 kg, 4 z 20 miejsc) |
| zaznaczenie chleba, „Użyj” | chleb 3 → 2, sytość 88 → 100, komunikat; **znalezione:** komunikat przesuwał przyciski o 20 px (poprawione, przy drugim uruchomieniu przycisk stał w miejscu) |
| bot wchodzi do świata, gdy okno jest otwarte | przycisk „Daj: ...” pojawił się w ciągu sekundy; po odejściu kilku metrów znów „Nikogo nie ma w pobliżu” |
| 5 monet dla bota | 20 → 15 u postaci, 20 → 25 u bota, wiadomości na czatach obu; w bazie razem nadal 60 |
| `Esc` | okno się zamknęło, menu gry się nie otworzyło |
| wypicie wody i od razu zabicie serwera, restart serwera i gry | ekwipunek taki sam (woda 2, monety 15), potrzeby zapisane, zestaw startowy nie przyszedł drugi raz |

**Po próbach w grze** (sprawdzone testami i w podglądzie okien, już nie w grze): numery stosów liczy tabela platformy
zamiast `AUTOINCREMENT` SQLite, bo ochrona jego tabeli psuła skryptom usuwanie własnych; wiersze listy w oknie
dostały element w środku, bo przy skracaniu listy RmlUi czasem zapisywał ostrzeżenie (test okien powtórzony 60 razy
bez błędu). Starsza luka piaskownicy SQL: skrypt może nadać **własnej** tabeli nazwę zaczynającą się od `mdmp_`
(SQLite nie mówi o nowej nazwie); tabel platformy to nie dotyczy.

**Niesprawdzone:** dwie prawdziwe gry przekazujące sobie rzeczy, sieć z opóźnieniami (jest w testach ruchu, nie
przedmiotów), mapy Oxbow i Backwood, duża liczba przedmiotów i graczy. Rzeczy nie leżą w świecie (M11).

### M11: świat, interakcje, strefy, wymiary, czas (2026-11-27)

- **Serwer** ([`world.h`](../server/core/world.h)): obiekty pokazywane graczom w pobliżu i w ich wymiarze, strefy,
  wymiary i czas doby. Prośbę o użycie sprawdza sam, zanim usłyszy o niej skrypt (protokół 8).
  [Lua](lua.md#world-objects-zones-dimensions-and-time); transakcje przedmiotów dostały operację `destroy`.
- **Klient** rysuje znaczniki nad miejscami (RmlUi pod oknami serwera), słucha `E`, gdy jest czego użyć, i ustawia
  zegar gry na czas serwera.
- **`rp_world`** ([opis](gamemode.md#world)): czas, studnia, „Rozstaje”. `rp_inventory`: rzeczy na ziemi.

**Sprawdzone bez gry** ([`test_world`](../tests/test_world.cpp), [`test_rp`](../tests/test_rp.cpp),
[`test_ui`](../tests/test_ui.cpp), [`test_client_game`](../tests/test_client_game.cpp)):

- **fałszywe i dalekie prośby:** za daleko, tuż za zasięgiem z zapasem, nieistniejący i nieznany graczowi numer,
  inny wymiar, obiekt nie do użycia, martwa postać, gracz bez postaci w świecie, podczas korekty ruchu, zalew 100
  próśb, powtórka w ciągu pół sekundy, obiekt zatrzymanego zasobu: żadna nie dociera do skryptu;
- zasób nie zniszczy obiektów ani stref innego; zdarzenia trafiają tylko do właściciela;
- dwóch graczy sięga naraz po tę samą stertę (7 razy): dostaje ją jeden, nic nie ginie ani się nie mnoży, a każdy
  wpis na ziemi ma swój pojemnik z dokładnie tymi rzeczami;
- rzeczy na ziemi i czas po restarcie zasobu i serwera.

**Znalezione przez testy:** próg najkrótszej doby w `setWorldTime` był źle policzony (24 minuty zamiast 0,4),
a studnia mierzyła przerwę z dokładnością do całej sekundy.

**W grze** (jeden komputer; przed każdym uruchomieniem kopia zapisów, po zamknięciu wszystkie 11 plików bez zmian;
dla prób doba 10 minut i start o północy):

| Próba | Wynik |
|---|---|
| wejście do świata | noc z księżycem (nowa gra zaczyna się rano); zegar w pamięci gry szedł w tempie serwera (3 s: 03:50 → 03:57), potem świt i dzień |
| HUD i znacznik | „Godzina: …”, „Okolica: Rozstaje”, nad ścieżką „Studnia”; po podejściu znacznik podświetlony i „[E] Nabierz wody” |
| `E` przy studni, od razu drugi raz | woda 3 → 4, potem „Studnia: poczekaj chwilę.” |
| „Wyrzuć na ziemię” 5 monet, krok w tył, `E` | monety 20 → 15, znacznik sterty, po podniesieniu z powrotem 20 |
| zabicie serwera z monetą na ziemi, restart serwera i gry | „[E] Podnieś: 1 × Moneta” w tym samym miejscu, czas dalej od zapisanego; po podniesieniu monet 20 |

**Poprawione po pierwszej próbie** (w drugiej sprawdzone): napisy znaczników są nad kropką (przy dole ekranu
wypadały poza kadr), podpowiedź przy stercie mówi, co się podnosi (sterta pod nogami bywa poza kadrem), a przycisk
wyrzucania ma własny wiersz.

**Niesprawdzone:** dwie prawdziwe gry (2PC): jak drugi gracz widzi stertę i czas oraz wyścig o rzecz z prawdziwym
opóźnieniem; pora roku i pogoda (zostają z gry każdego gracza); mapy Oxbow i Backwood; wiele obiektów naraz
(limit 64 na gracza sprawdzony tylko w testach). Znaczniki to nie przedmioty w świecie: widać je przez ściany.

### M12: frakcje, prace, bank, sklepy, handel, administracja (2026-11-28)

- **Platforma:** jedna nowa funkcja, [`countItems`](lua.md#items-and-containers) (ile przedmiotu jest we
  wszystkich pojemnikach). Reszta to Lua.
- **[`rp`](gamemode.md#money):** nowe zasoby `rp_economy` (bank, kupiec, [handel](gamemode.md#trade)),
  `rp_factions`, `rp_jobs` i `rp_admin` (panel `F4`, kary, teleport, punkt startu, dziennik).
- **Księga pieniędzy:** każde stworzenie i zniszczenie monety jest zapisywane w tej samej transakcji, a gotówka
  i bank muszą się z nią zgadzać (`/salda`).

**Sprawdzone bez gry:**

- **scenariusze botów** ([`test_economy`](../tests/test_economy.cpp), klienci bez gry): bank z fałszywymi kwotami,
  przelewy, wypłata z konta, którego jeszcze nie ma, wiele kliknięć naraz, kupiec z fałszywymi nazwami i cudzymi
  stosami, handel (także **podmiana oferty w ostatniej chwili**, zmniejszenie się oferty, brak udźwigu, odejście,
  śmierć, wyjście), frakcje i skarbiec, wszystkie prace (z daleka, po czasie, bez miejsca na zapłatę), cała
  administracja z poziomami, restarty, zastany świat bez księgi;
- **zgodność sald:** po każdym etapie scenariuszy i co 60 z 900 losowych próśb trzech graczy (bank, kupiec,
  wyrzucanie, przekazywanie, podnoszenie, handel) cała gotówka i bank zgadzają się z księgą; także po restarcie;
- **testy wykrywają błędy:** po celowym zepsuciu po kolei czterech zabezpieczeń (wiersz konta przed wypłatą,
  numer oferty w handlu, wpis sprzedaży do księgi, poziom w administracji) `test_economy` nie przechodził;
- **pokrycie API** ([`test_coverage`](../tests/test_coverage.cpp)): z 85 funkcji i 19 zdarzeń platformy `rp`
  używa 80, a pozostałe 24 są na liście z powodem (każdą sprawdza test platformy);
- okna banku, kupca, handlu i panelu w [`test_ui`](../tests/test_ui.cpp).

**W grze** (jeden komputer; drugi gracz to `mdmp_bot`, któremu dodano `--commands`, żeby dało się nim sterować
krok po kroku; przed każdym z dwóch uruchomień kopia zapisów, po zamknięciu wszystkie 11 plików bez zmian):

| Próba | Wynik |
|---|---|
| `/tp` do banku, `E`, wpłata 10 | okno banku, gotówka 20 → 10, konto 10, wpis w historii |
| kupiec: sprzedaż chleba, zakup jabłka | gotówka 10 → 12 → 9 |
| kurier | HUD „Paczka → Stary dąb (2:58)”, u celu „Zapłata: 19 monet” (zgodnie ze wzorem) |
| drwalnia | HUD „Rąbiesz drewno (10 s)”, po 15 s 3 drewna |
| handel z botem, w tym podmiana: bot akceptuje 10 monet, zmieniam na 1, bot klika dalej „Akceptuję” starej oferty | „Oferta się zmieniła…”, nic nie zmienia właściciela; po nowych zgodach wymiana 1 moneta za 1 chleb |
| panel `F4`: wyciszenie bota, bot próbuje mówić, wyrzucenie | „Masz wyciszenie jeszcze 10 min.”, jego słowa nie docierają; bot wyrzucony z powodem; wpisy w dzienniku |
| `/salda` na końcu | „Gotówka 48 + bank 10 = 58, w księdze 58: zgadza się.” |

**Znalezione w grze i poprawione:**

- **gra odmawiała teleportu**, gdy w miejscu coś stało, np. teren leżał wyżej (przy kupcu o ok. 1,4 m), a klient
  mimo to zgłaszał serwerowi, że jest na miejscu; serwer tego nie widział (pierwsza pozycja po przeniesieniu może
  być do 11 m dalej). Klient próbuje teraz do 3 m wyżej, a postać opada na ziemię. Dotyczy też startu i powrotu
  do zapisanego miejsca;
- domyślne wysokości banku, kupca i prac były zgadnięte (6780); teraz są zmierzone w grze (6758–6920);
- w panelu przycisk „Banuj” spadał sam do nowego wiersza (poprawkę sprawdziłem w podglądzie okien).

**Niesprawdzone:** dwie prawdziwe gry (2PC); w grze posłaniec, warta, frakcje, przelew, skarbiec, teleport i
leczenie z panelu, ban i punkt startu (są w testach z botami); mapy Oxbow i Backwood (bez miejsc). Gdy miejsce
jest w czymś także 3 m wyżej (np. w drzewie albo w budynku), gra nadal odmówi, a serwer się o tym nie dowie.

### M13: wygląd innych graczy, nicki, przedmiot w ręce (2026-11-28)

- **Platforma (protokół 9):** [`setPlayerAppearance`, `setPlayerNametag`, `setPlayerHeldItem`](lua.md#appearance-name-tag-and-the-item-in-hand).
  Serwer wysyła wygląd ([`PlayerLook`](protocol.md#other-players-appearance)) tylko temu, kto gracza widzi. Nie podaje
  nazw plików ani funkcji gry: części ciała to numery z tabeli mieszkańców gry (`DT_NPCMeshesGen`), a przedmiot to
  nazwa wiersza z tabeli przedmiotów (`DT_ListOfItems`).
- **Klient** ([`game_data.cpp`](../client/game/game_data.cpp), [`avatars.cpp`](../client/game/avatars.cpp)): składa
  mężczyznę albo kobietę z modułów, z animacjami dla danego ciała; przedmiot wkłada w rękę tak, jak gra trzyma
  to narzędzie (punkt zaczepienia i ustawienie z jego klasy); przedmiot bez takich danych trafia w prawą rękę bez
  poprawek. Nicki rysuje okno znaczników, w zasięgu z serwera, gdy kamera widzi to miejsce (promień gry).
- **[`rp`](gamemode.md#appearance-and-name-tag):** okno wyglądu po stworzeniu postaci i pod `/wyglad`, nick nad głową w kolorze
  frakcji, „Weź do ręki” w [ekwipunku](gamemode.md#inventory), siekiera przy drwalni i pochodnia na warcie, kupiec
  sprzedaje pochodnie i siekiery.

**Sprawdzone bez gry:** wszystkie 15 zestawów, razem 142 295 sprawdzeń; `test_rp`, `test_lua` i `test_economy`
także po trzy razy z rzędu bez błędów.

- [`test_lua`](../tests/test_lua.cpp): błędne argumenty funkcji, nieczytelny `PlayerLook` (numer części, nazwa,
  tekst, kolor, zasięg spoza limitów) odrzucony; wygląd dostaje tylko ten, kto widzi gracza, raz, a zmianę poza
  zasięgiem dopiero po powrocie;
- [`test_rp`](../tests/test_rp.cpp): okno wyglądu z fałszywymi wyborami, rzeczy w ręce (znikają, gdy się je wyrzuci
  lub zje, i po śmierci), restarty zasobów i serwera, popsuty wygląd w bazie;
- `test_economy` (kolor frakcji, narzędzie w pracy), `test_client_game` i `test_ui` (nicki i nowe okna);
- po celowym zepsuciu po kolei pięciu zabezpieczeń testy za każdym razem nie przechodziły;
- [`test_coverage`](../tests/test_coverage.cpp): z 91 funkcji i 19 zdarzeń `rp` używa 84, 26 jest na liście
  z powodem.

**W grze** (jeden komputer, drugi gracz to `mdmp_bot`, któremu dodano w `--commands` polecenia `at` i `key`;
przed każdym uruchomieniem kopia zapisów, po zamknięciu wszystkie 11 plików bez zmian; po ostatnim uruchomieniu
porównane przy jeszcze działającej grze, też bez zmian):

| Próba | Wynik |
|---|---|
| bot z nową postacią | mężczyzna z 5 modułów wskazanych przez serwer, nick nad głową; bot dostał mój wygląd i nick |
| `/wyglad` bota: kobieta | kobieta z kobiecych modułów; stanie, chód i bieg jej animacjami |
| kapelusz | płaski słomkowy kapelusz razem z włosami |
| siekiera („Weź do ręki”) | w prawej ręce, za trzonek |
| pochodnia | w lewej ręce |
| `/ustawfrakcje` botowi: Straż | nick niebieski |

Po własnej próbie w tej grze przyszło potwierdzenie z ekranu: „Wszystko działa”.

**Znalezione w grze i poprawione:**

- **kobieta po powrocie stała w pozie T:** jej animacji nic poza awatarami nie używa, więc gra usuwała je z pamięci,
  gdy awatar znikał. Klient wczytuje usuniętą animację od nowa; powtórzone po ponad minucie przerwy, stała normalnie;
- nick wisiał za wysoko nad głową (obniżony o 10 cm).

**Niesprawdzone:** dwie prawdziwe gry (2PC). Chowania nicku za przeszkodą nie sprawdziłem czystą próbą (kamera
poruszyła się w trakcie porównania), a jego zasięgu 15 m w grze wcale (zasięg jest w `test_client_game`). Nie
oglądałem w grze chodu kobiety tyłem, narzędzi przy drwalni i na warcie ani chleba, jabłka, wody i drewna w ręce:
te cztery nie mają w grze ustawień chwytu, więc mogą leżeć w dłoni krzywo. Nie oglądałem wszystkich połączeń części
ubrań (mogą się przenikać). Nick przy szybkim ruchu kamery zostaje trochę w tyle. Własna postać gracza się nie
zmienia, a kolorów skóry, włosów i tkanin nie ma w wyborze.

### M14: MariaDB (2026-11-28)

- **[MariaDB](database.md)** obok SQLite: `database_server` w `server.cfg`, obie bazy (gry i kont) na serwerze,
  Connector/C 3.4.10 z instalacji MariaDB (nic nie pobierano).
- Ten sam SQL w obu bazach: [tłumacz](../server/db/dialect.cpp) i piaskownica skryptów, która wysyła do MariaDB tylko
  sprawdzone tokeny. Start odmawia, gdy skrypty mogłyby dosięgnąć kont, porównywanie tekstu nie jest binarne albo
  brak TLS.
- SQL platformy i `rp` przepisany na część wspólną (`VARCHAR` w kluczach, nazwy zajęte w apostrofach, klucze obce
  osobno). Istniejące bazy SQLite się nie zmieniają.

**Sprawdzone** (MariaDB 13.0.2 na tym samym komputerze, użytkownicy testowi z dostępem tylko do swoich baz):

- „te same testy bazy i ekonomii na obu”: [`tools\test_mariadb.bat`](../tools/test_mariadb.bat) dwa razy z rzędu
  bez błędów, za każdym razem 19 745 sprawdzeń: `test_database` 264, `test_accounts` 193 (z zabijaniem procesu w
  trakcie zapisu), `test_items` 18 272 (z losowymi żądaniami i zabijanym serwerem), `test_rp` 471, `test_economy` 545
  (z losowymi żądaniami i zgodnością sald);
- na SQLite wszystkie 16 zestawów, razem 142 433 sprawdzenia;
- po celowym zepsuciu po kolei pięciu zabezpieczeń (kontrola dostępu do kont, ochrona tabel `mdmp_*`, usuwanie
  komentarzy, liczenie pasujących wierszy, `INSERT OR IGNORE` tylko dla duplikatu) `test_database` nie przechodził;
- paczka `dist\server` z `database_server`: bot założył konto i postać, po restarcie zalogował się i zobaczył ją; przy
  złych ustawieniach serwer nie wystartował i nie utworzył plików SQLite; w logach nie było haseł.

**Znalezione na prawdziwym serwerze i poprawione:** tłumacz odrzucał własne pytanie serwera z `@@`; przerwane zbyt
długie zapytanie wracało z pustym błędem; `MIN(a, b)` to w MariaDB `LEAST`. W testach: klucze `TEXT`, brak listy kolumn
przy `INSERT OR IGNORE` i testy korzystające z samego SQLite.

**Niesprawdzone:** MySQL od Oracle, serwer bazy na innym komputerze, certyfikat od własnego urzędu (`ca`), obciążenie.
Nie ma przenoszenia danych z SQLite. Do paczki dla innych brakuje tekstu licencji LGPL biblioteki.

### M15: odporność, obciążenie, paczki (2026-11-28)

- **Fuzzing** z kontrolą pamięci: sześć [programów](../tests/fuzz) i [`tools\fuzz.bat`](../tools/fuzz.bat)
  ([co znalazły](security.md#fuzzing)). Fuzzer serwera sprawdzony na błędach wstawionych celowo: znalazł błąd
  w sklepie po ok. 40 s, a w dokończeniu handlu po 129 przypadkach.
- **Obciążenie:** [`mdmp_load`](../tools/load.cpp) i [`load_run.py`](../tools/load_run.py), komenda `status`
  w konsoli serwera; [liczby i granice](capacity.md).
- **Wersja gry:** [launcher i `rp_policy.gameBuilds`](game-versions.md); w logu serwera suma gry przy wejściu.
- **Dla twórców:** [przewodnik](creators.md), [definicje LuaLS](../sdk/README.md) (te same 91 funkcji i 19 zdarzeń,
  co serwer; pilnuje tego `test_coverage`), opcje podglądu okien w [`ui.md`](ui.md#preview-without-the-game),
  [instrukcja dla gracza](players.md).
- **Paczki:** [`tools\package.bat`](../tools/package.bat) (testy, świeża instalacja, kontrola zawartości
  i odnośników, ZIP-y z SHA-256). Do paczki klienta i serwera trafiają licencje, w tym Lua i tekst LGPL 2.1 dla
  biblioteki MariaDB (pobrany z gnu.org za zgodą; SHA-256 w jej [informacji](../third_party/mariadb-connector-NOTICE.txt)).

**Sprawdzone:**

- testy: wszystkie 16 zestawów na SQLite; [`test_mariadb.bat`](../tools/test_mariadb.bat) na MariaDB 13.0.2 19 779
  sprawdzeń bez błędów;
- fuzzing, godzina na raz, po 1 procesie na cel:

  | Cel | Przypadki | Wynik |
  |---|---|---|
  | datagramy i DTLS | 82 tys. | bez znalezisk |
  | ENet | 6,2 mln | bez znalezisk |
  | klient | 2,8 mln | bez znalezisk |
  | serwer z `rp` | 40 tys., po poprawce druga godzina 36 tys. | `/tp`, potem nic |
  | okna | 18 tys., po poprawce druga godzina 467 tys. | UTF-8, potem nic |
  | SQL | 1,47 mln, po poprawkach 2,77 mln | `mysql.5e0`; potem fałszywy alarm sprawdzianu (poprawiony), dalej nic |

- obciążenie botami na jednym komputerze: do 400 graczy ([tabele](capacity.md));
- **czysta paczka:** rozpakowana do pustego folderu, z plikami gamemode'u przepisanymi z przewodnika słowo w słowo i
  jego poleceniami: 15 sprawdzeń bez błędów (start, pierwszy admin, `status`, okno widziane botem). Podgląd z
  paczki pokazał okno z przewodnika, a kliknięcie wysłało akcję;
- launcher z paczki odmówił załadowania klienta do programu o nieznanej sumie;
- **w grze** (paczka serwera i klienta, jeden komputer): launcher rozpoznał 2.7.0.5, `gameBuilds` z tą sumą
  wpuściło, log serwera ją pokazał; konto, postać z polskimi znakami, wygląd, świat, czat i ekwipunek działały;
  zapisy gry po teście identyczne z kopią (11 plików).

**Niesprawdzone:** dwa komputery (2PC), internet, Linux, definicje w samym LuaLS, MariaDB pod obciążeniem, godziny
ciągłej pracy, `--any-game` w innej wersji gry. Przed publicznym rozdaniem paczki z MariaDB udostępnij obok niej
także źródła biblioteki (LGPL).

## Etap 1. Tryb multiplayer w grze (po 0.1 i 0.2)

Wyłączamy:

- zapis, wczytywanie, szybki zapis, autozapis, wybór slotu;
- pauzę i zatrzymywanie czasu (menu i ekwipunek nie mogą zatrzymywać gry; także przerywniki);
- menu i klawisze cheatów, przełączniki nielimitowanej staminy i udźwigu, tryb foto;
- sen przewijający czas, ręczną zmianę czasu, pory roku i ustawień trudności;
- szybką podróż;
- fabułę, zadania i dialogi;
- lokalne NPC, bandytów i zwierzęta (inaczej każdy gracz widzi inne);
- na początek: jazdę konną, budowanie, małżeństwo i dynastię;
- menu wbudowanego co-opu.

Do tego: własna droga z launchera na serwer; **nietykalne zapisy dla jednego gracza**; zasada „wszystko albo nic”
(jeśli po aktualizacji gry choć jedna blokada nie zadziała, klient się nie łączy); sprawdzanie wersji exe; porządne
wyjście do menu po rozłączeniu.

**Gotowe, gdy:** przez godzinę gry nie da się żadną drogą z listy zapisać, wczytać, zapauzować ani użyć cheatu.

## Etap 2. Fundament serwera

- szyfrowanie połączenia ze sprawdzoną biblioteką (bez własnej kryptografii) i sprawdzanie tożsamości serwera;
- konta: rejestracja, logowanie, hasła przechowywane tylko jako wolne, solone skróty; bany;
- baza danych: SQLite wbudowana i opcjonalnie MySQL, zapytania asynchroniczne (wzór: G3MP);
- stan gracza na serwerze zapisywany cyklicznie i przy wyjściu, odporny na awarię; transakcje przy wymianie,
  żeby nie dało się powielić przedmiotu;
- limity na adres i na typ wiadomości, dziennik podejrzanych zdarzeń;
- wymiary, testy ze złośliwymi wiadomościami (fuzzing).

**Gotowe, gdy:** po restarcie i po zabiciu procesu serwera postać wraca z poprawnym stanem.

## Etap 3. Postacie autorytatywne (po 0.3 i 0.4)

Kolejność:

1. **Ruch:** limity prędkości, przyspieszenia, skoku i wysokości według zegara serwera, z tolerancją na lagi;
   wiadomość korygująca; teleport tylko z serwera.
2. **Zdrowie, stamina, głód, pragnienie, śmierć i odrodzenie:** liczy serwer; lokalne obrażenia i regeneracja gry
   wyłączone albo nadpisywane.
3. **Ekwipunek i wyposażenie:** każda operacja to prośba; serwer sprawdza posiadanie, liczbę, wagę i odległość.
4. **Wygląd:** serwer przechowuje wygląd i rozsyła go (dziś postać jest kopią lokalnego gracza), płeć, ubrania,
   przedmiot w ręce.
5. **Uzgadnianie:** klient regularnie nadaje grze stan serwera, także po lokalnej zmianie w pamięci.

**Proponowana decyzja:** ekwipunek i pasek postaci zrobić w **RmlUi**, a ekwipunek gry zablokować. Okno zasilane tylko
przez serwer łatwiej utrzymać autorytatywnym niż przechwytywać każdą ścieżkę oryginalnego (261+ wywołań postaci).
Koszt: trzeba zbudować własny interfejs i przenieść ikony.

**Gotowe, gdy:** wiersze o zdrowiu, przedmiotach, speedhacku i teleporcie z tabeli wyżej przechodzą próbę
w prawdziwym Cheat Engine na lokalnym serwerze testowym.

## Etap 4. Interfejs RmlUi (po 0.5; równolegle z 2 i 3)

- rysowanie w DirectX 12, przechwytywanie myszy i klawiatury, polskie znaki, skalowanie;
- model danych z `setUIData`, zdarzenia `data-action`, pliki z lokalnej pamięci;
- okno błędów dokumentu dla autora serwera i przeładowanie bez restartu gry;
- czat, nicki nad głowami, ukrywanie elementów interfejsu gry;
- `bindKey`, blokada sterowania.

**Gotowe, gdy:** logowanie, czat i ekwipunek przykładowego trybu działają tylko przez RmlUi.

## Etap 5. Świat i interakcje (po 3)

- leżące przedmioty i pojemniki należące do serwera;
- zbieranie: drzewa, kamienie i rośliny jako węzły serwera z odnawianiem;
- rzemiosło według receptur z etapu 0.4, z czasem liczonym przez serwer;
- handel i pieniądze;
- wspólny czas i pogoda z serwera;
- później: budowanie, wierzchowce, NPC i zwierzęta **sterowane przez serwer** (nie przez któregoś z graczy;
  serwer bez gry potrzebuje własnej, prostej AI).

## Etap 6. Walka i animacje (po 3)

- trafienie to prośba; serwer sprawdza broń, tempo, odległość, kierunek, żywotność celu i liczy obrażenia
  oraz pancerz;
- pozycje celu z krótkiej historii, żeby uczciwy gracz z lagiem nie tracił trafień (z limitem);
- blok, atak wręcz, potem łuk (tor strzały sprawdza serwer);
- animacje: płynne przejścia, ruch w bok, kucanie, skok, wyjmowanie, atak, blok, śmierć.

## Etap 7. API Lua dla twórców (rośnie razem z etapami 2–6)

Każda funkcja wchodzi z testem i opisem w dokumentacji.

- gracze: dane, teleport, zamrożenie, wymiar, wygląd, zdrowie i potrzeby;
- ekwipunek: definicje przedmiotów, dawanie, zabieranie, zdarzenia przed i po operacji (z możliwością anulowania);
- świat: leżące przedmioty, pojemniki, obiekty, strefy, 3D teksty, czas i pogoda;
- platforma: eksporty i `include`, ustawienia, baza danych, pliki, `fetchRemote`, `await`, uprawnienia i konsola
  (dużo wzorów w G3MP);
- narzędzia: definicje dla LuaLS, generator nowego zasobu, restart bez wyłączania serwera, błędy i wolne funkcje.

## Etap 8. Przykładowy tryb: „Osada”

Mały, ale kompletny; służy też jako szablon:

logowanie i tworzenie postaci → pojawienie się w świecie → zbieranie → rzemiosło → handel i pieniądze →
walka graczy → śmierć i odrodzenie → czat → administrator (wyrzucenie, ban, teleport) → zapis w bazie.

**Test odbioru:**

1. tabela Cheat Engine, każdy wiersz wykonany i opisany;
2. **złośliwy bot** w testach automatycznych: fałszywe i powtórzone prośby, cudze ID, ujemne liczby, zalew,
   wyścigi przy wymianie i wyrzucaniu (powielanie przedmiotów);
3. dwie prawdziwe gry na dwóch komputerach i kontach, przez internet.

## Etap 9. Otwarcie dla twórców serwerów

- launcher z oknem: lista serwerów, status, aktualizacje klienta z podpisem i sumami kontrolnymi;
- paczka serwera dla Windows i Linuksa;
- dokumentacja: instalacja, konfiguracja, pierwszy zasób, API, interfejs, bezpieczeństwo;
- logi, metryki, raporty awarii;
- testy obciążenia botami i limit graczy podany **z pomiarów**.

**Wersja dla twórców** = etapy 0–4 i 7 (w zakresie ruchu, postaci, ekwipunku i UI), przykładowy tryb w okrojonej
wersji i paczka z dokumentacją. Etapy 5 i 6 można dokładać potem, ale pełne „Osada” wymaga ich w podstawowym zakresie.

## Kolejność

```
0.1 ─┬─ 1 ─┐
0.2 ─┘     │
0.3, 0.4 ──┼─ 3 ─┬─ 5 ─┬─ 8 ─ 9
2 ─────────┘     └─ 6 ─┘
0.5 ─── 4 ─────────────┘
7: razem z 2–6
```

## Zasady na każdym etapie

- Nic od klienta nie jest zaufane. Nowa wiadomość = walidacja, limit i test z fałszywymi danymi.
- Gdy blokada w grze zawodzi, klient się nie łączy.
- „Działa” oznacza sprawdzone: test automatyczny, a dla gry próba w grze. Reszta jest opisana jako niesprawdzona.
- Przed próbami, które mogą zmienić grę, robimy kopię zapisów.

## Największe ryzyka

1. **Przechwytywanie Blueprintów (0.1):** bez niezawodnego blokowania nie da się uczciwie wyłączyć systemów gry.
2. **Zmiany stanu poza znanymi wywołaniami:** zabezpiecza przed tym zasada, że liczy się tylko stan serwera; błąd
   przechwytywania psuje wtedy obraz u gracza, a nie dane serwera.
3. **RmlUi w DirectX 12 z XeFG (0.5).**
4. **Aktualizacje gry:** mogą wymagać poprawek klienta; serwer przypina obsługiwaną wersję.
5. **Brak świata po stronie serwera:** ogranicza sprawdzanie ruchu i widoczności oraz oznacza własną AI dla NPC.
6. **Testy dwóch graczy:** potrzebny drugi komputer, konto i kopia gry.
