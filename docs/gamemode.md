# Gamemode Roleplay (`rp`)

Przykład całego trybu gry, domyślny w `server.cfg` (`gamemode rp`). Wszystkie jego zasady są w Lua
([`server/resources/`](../server/resources)); serwer w C++ o nich nie wie. Teraz jest logowanie, postacie,
powrót w to samo miejsce, HUD, czat, potrzeby i śmierć, ekwipunek, rzeczy na ziemi, studnia, nazwane miejsca,
wspólny czas, [rzemiosło](#rzemiosło), [zbieranie](#zbieranie), [budowanie](#budowanie), frakcje, [pieniądze](#pieniądze) (bank, kupiec, [handel](#handel) między graczami), [prace](#prace)
i [administracja](#administracja) ([plan](roadmap.md)).

**Wymaga kont** (`accounts` w `server.cfg` nie może być `off`). Postacie są w bazie skryptów (`data/game.db`),
konta w osobnej bazie serwera (`data/core.db`). Obie warto kopiować.

## Droga gracza

1. Gracz łączy się, a gra **od razu wczytuje świat** i trafia do **poczekalni**: własnego wymiaru, w którym nikt go
   nie widzi, on nikogo nie widzi i niczego ze świata nie dosięgnie (o tym pilnuje serwer). Poczekalnia jest w miejscu
   startu mapy albo tam, gdzie mówi `lobbyValley` (`lobbyOxbow`, `lobbyBackwood`). Tam dostaje okno logowania (pojawia
   się, gdy gra kończy wczytywanie). **Enter** loguje, „Załóż konto” rejestruje (nazwa 3–24 znaki bez polskich liter,
   hasło co najmniej `password_min_length`).
2. Po zalogowaniu wybiera jedną ze swoich postaci (najwyżej 3, ostatnio grana na górze) albo tworzy nową: imię
   i nazwisko po 2–16 liter, także polskich. Wielkość liter jest poprawiana, a nazwiska różniące się tylko nią to to samo
   nazwisko. Po stworzeniu otwiera się okno [wyglądu](#wygląd-i-nick).
3. Postać wychodzi z poczekalni tam, gdzie była ostatnio, a nowa (albo ostatnio widziana na innej mapie niż mapa serwera)
   w miejscu startu mapy (`startValley`, `startOxbow`, `startBackwood`; dla Valley to start nowej gry, dla pozostałych
   puste, więc decyduje gra).
4. W świecie widać HUD (postać, liczba graczy, godzina, okolica), czat, [paski potrzeb](#potrzeby-i-śmierć)
   i znaczniki [miejsc](#świat).

Pozycja jest zapisywana co `saveSeconds` sekund, gdy gracz wychodzi (także przez „Menu główne” w grze) i gdy serwer
się zatrzymuje. Po awarii serwera ginie najwyżej ostatnie kilkanaście sekund drogi. Zapisywane jest tylko to, co
serwer przyjął.

## Wygląd i nick

Nową postać tworzy się w kreatorze jak w singlu: po prawej okno w stylu `kit`, po lewej postać rysowana przez
kreator samej gry, która zmienia się od razu (przeciągnięcie myszą obraca ją). Zakładki: **Ogólne** (płeć, wiek,
karnacja, cera, głos), **Kształt** (twarz, oczy, nos, usta, uszy), **Włosy** (fryzura, brwi, zarost i ich kolory),
**Oczy** (tęczówki, makijaż), **Skóra** (blizny, pieprzyki, piegi, usta) i **Ubranie**. Kamera pokazuje twarz albo
całą postać, zależnie od zakładki. „Losuj” wybiera naraz, „Gotowe” albo `Esc` zapisuje.

Jak w singlu, **twarz i ciało wybiera się raz**. W świecie `/wyglad` działa jak balwierz: tylko włosy, brwi i zarost,
a inni widzą zmianę po „Gotowe”. Kto wyjdzie z kreatora, zanim skończy (albo ma postać sprzed tego
kreatora), przejdzie przez niego przy wyborze postaci, zanim wejdzie do świata. Wybory są w
[`looks.lua`](../server/resources/rp_characters/looks.lua) i tylko je da się wybrać; zakresy twarzy zmierzono w grze.
**Ubranie** to strój, w którym postać zaczyna, jak w singlu: ubrania z gry (koszula albo tunika, spodnie, buty;
kobieta także sukienka). Nowa postać dostaje je raz, jako przedmioty w [ekwipunku](#ekwipunek), i ma je od razu na
sobie. Potem zmienia się je w ekwipunku, jak każde ubranie. Inni widzą twarz, fryzurę i zarost z kreatora
([czego nie widzą](lua.md#kreator-postaci)).

Nad głową stoi imię i nazwisko postaci, widoczne z `nametagRange` (15 m; 0 wyłącza). Członek [frakcji](#frakcje)
ma je w jej kolorze: Straż niebieski, Gildia Kupiecka złoty, Bractwo Drwali zielony.

## Ruch

`rp_policy` ustawia [limity ruchu](lua.md#sprawdzanie-ruchu): z funkcją `sprint` 800 cm/s, bez niej 500, w górę 1000,
w dół 6000. Za szybką postać serwer cofa, a kto zbierze `kickAfter` (30) korekt w ciągu minuty, jest wyrzucany.
`setting rp_policy.movement log` tylko zapisuje (np. przy dobieraniu limitów po włączeniu wierzchowców).

## Potrzeby i śmierć

W prawym dolnym rogu są trzy paski: **Zdrowie**, **Sytość** i **Nawodnienie** (0–100). W świecie sytość i nawodnienie
spadają (domyślnie przez 120 i 90 minut od pełnych do zera). Gdy któryś jest pusty, ubywa zdrowia (od pełnego w 20
minut, przy obu pustych dwa razy szybciej); gdy oba są powyżej połowy, zdrowie wraca. Przy zerze postać **umiera**:
pada tam, gdzie stała, a okno podaje przyczynę. Po `respawnSeconds` (10 s) przycisk „Odródź postać” przenosi ją na
miejsce startu mapy ze zdrowiem 100 i sytością oraz nawodnieniem co najmniej 50. Postać, która umarła i wyszła
z serwera, po powrocie dalej nie żyje.

Martwa postać nie mówi i nie wykonuje `/me`, `/do`, `/k`, `/sz`; poza postacią (`/b`, `/o`) można pisać.
Sytość i nawodnienie wracają z jedzeniem i wodą z [ekwipunku](#ekwipunek). Jedzenie i wodę daje zestaw startowy,
inni gracze, [kupiec](#pieniądze) i (wodę) [studnia](#świat). Czasy zmienia `setting rp_needs.hungerMinutes 240`
itd.; 0 wyłącza.

## Walka

Broń z gry w ręce (szybki slot albo „Weź do ręki” w ekwipunku) uzbraja postać (`rp_combat`). Walka idzie w **czterech
kierunkach**: trzymany **lewy przycisk myszy** bierze zamach w stronę, w którą idzie mysz (w prawo: cios z prawej,
w lewo: z lewej, w górę: z góry, w dół: pchnięcie), puszczony zadaje cios. **Prawy** podnosi broń do bloku po stronie,
w którą poszła mysz: zamach przeciwnika widać, więc blok trzeba ustawić pod jego cios (na cios z jego prawej – blok po
swojej lewej). Prawy przycisk w trakcie własnego zamachu to zwód. Kogo cios trafia, ustala serwer, tam gdzie atakujący
widział innych ([walka w Lua](lua.md#walka)). Ile zabiera, liczy `rp_combat` liczbami z gry:

- obrażenia broni (`DT_WeaponDamage`, od 0 do 1; żelazny miecz 0,8) × `damage` (40): miecz zabiera 32 zdrowia z 100;
- kolejni trafieni jednym ciosem dostają część poprzedniego (`next` broni z gry, zwykle 0,5); najwyżej `targets` (3);
- pancerz (`DT_Armors`) chroni przed rodzajem ciosu (sieczny, kłuty, obuchowy) tam, gdzie go nosi: głowa (lepszy
  z hełmu i kaptura) 15%, tułów 45%, nogi 25%, stopy 10%, dłonie 5%; kirys (0,6 przed siecznym) zabiera z ciosu
  miecza 27%;
- cios z góry zabiera 1,2 raza więcej (`overhead`), pchnięcie 1,1 raza (`thrust`);
- blok po właściwej stronie, przodem do ciosu, zabiera tyle, ile mówi gra o broni trafionego (`BlockDamageReduction`,
  miecz 0,95); cios przyjęty bez bloku przerywa zamach i cios trafionego;
- trafienie zużywa broń (`weaponWear`, 1); przy zdrowiu 0 postać umiera („zabity przez: …”).
- tak samo trafia [zwierzęta](#zwierzyna-i-polowanie) (bez pancerza i bloku).

Bez [katalogu z gry](#wszystkie-przedmioty-z-gry) bronią są tylko siekiera i miecz tego gamemode'u, a chroni tylko
kirys. Katalog zrobiony przed tą wersją nie ma broni ani pancerzy: zrób go od nowa (krok 4).

**To reguła tego gamemode'u.** Liczby są z gry, ale jak singiel je sumuje, nie wiemy. `setting rp_combat.enabled false`
wyłącza walkę, `swingMs` (900) to najkrótszy odstęp ciosów, `windupMs` (350) najkrótszy zamach, a `strikeMs` (250) czas
od puszczenia przycisku do trafienia.

### Łuk

Łuk z gry (`Bow`; krótki, długi i refleksyjny wpisuje katalog) w ręce uzbraja postać do strzelania: **trzymany lewy
przycisk napina łuk**, puszczony wypuszcza strzałę w kierunku, w którym patrzy kamera (także w górę i w dół).
Strzałę bierze z ekwipunku (kamienna i żelazna są w katalogu gamemode'u, spiżowa i miedziana w [katalogu z gry](#wszystkie-przedmioty-z-gry);
zatrutych jeszcze nie liczy, bo trucizny gry nie rozpracowano; `/daj` je daje, żaden kupiec ich nie sprzedaje); bez
strzał strzelić nie można: „Nie masz strzał.”. Strzała leci po łuku (grawitacja 980 cm/s²), tor
liczy **serwer**, a inni widzą ją jako model strzały z gry, która wbija się w to, w co trafiła, i po 10 sekundach znika.
Prawy przycisk przy łuku nic nie robi (blokować łukiem się nie da).

- Siła zależy od napięcia: poniżej `drawMinMs` (350) strzała nie wychodzi, pełne napięcie to `drawMs` (1200). Prędkość
  to `arrowSpeed` (4500 cm/s) × siła, więc słabo napięty łuk bije bliżej i słabiej.
- Obrażenia: obrażenia łuku z gry (`DT_WeaponDamage`: 0,2 / 0,4 / 0,3) × `arrowDamage` (150) × siła × mnożnik strzały
  (kamienna 1, żelazna 1,4, spiżowa 1,25, miedziana 1,15); pancerz chroni jak przed ciosem kłutym, strzała
  przyjęta na blok (broń w bloku, przodem do strzelca) zabiera tylko `arrowBlock` (0,5) tego, co by zabrała.
- Odstęp strzałów to `shotMs` (1200). Strzała trafia graczy, [zwierzęta](#zwierzyna-i-polowanie) i konie.

### Koń

Zasób `rp_riding`: `/kon` przywołuje konia gracza (stoi tam, gdzie go zostawiono, a gdy jest dalej niż `callRange`,
zjawia się obok) i **wsiada** na niego, gdy stoi w zasięgu 4 m; `/kon` albo `/zsiadz` zsiada. Jeździec **siedzi na
koniu w grze innych graczy** (animacje jeźdźca z gry, tak szybkie jak koń: stoi, stęp, kłus, galop), a koń idzie tam,
gdzie jeździec (`mountPlayer`, `getPlayerMount`, [Lua](lua.md#konie-i-strzały)).

- **Koń z gry pod własnym jeźdźcem:** klient jeźdźca robi konia z gry (`SpawnHusbandryAnimal` przy najbliższym
  budynku świata), dosiada go natywnym torem wtyczki jazdy (`BeginMountingActor` kontrolera) i jedzie nim z klawiatury
  (W, A, S, D, mysz, galop z gry): kamera i ręce zostają jeźdźca, a pozycja wysyłana serwerowi jest pozycją konia.
  Koń serwera (widziany przez innych) idzie tam, gdzie jeździec; dla samego jeźdźca nie jest rysowany. Z siodła
  walczy się mieczem i łukiem: w pierwszej osobie łuk naciąga się tą samą animacją gry co pieszo, w trzeciej tułów
  obraca się za kamerą, a strzała leci z cięciwy w stronę celownika. Zsiadanie
  (`/kon`, `/zsiadz` albo klawisz zsiadania z gry, X) zabiera konia z gry. Rozpisane w [plan-v2](plan-v2.md#jazda-z-gry-badania-2026-12-11-i-12).
  Jeździec jest sprawdzany serwerem z limitem `ridingSpeed` (domyślnie 1300 cm/s; koń z gry galopuje 1076), po zsiadzie
  wracają zwykłe limity.
- **Kamera na koniu:** jak na piechotę: mysz rozgląda się, **P** przełącza pierwszą i trzecią osobę. Konia obraca się A i D, a W
  prowadzi go prosto, niezależnie od tego, gdzie patrzy jeździec.
- **Miecz z konia (pierwsza i trzecia osoba):** zamach po wciśnięciu, cios przy puszczeniu, blok pod prawym przyciskiem;
  kierunek z ruchu myszy: z lewej, z prawej albo pchnięcie (bez ciosu z góry), a wskaźnik kierunku na ekranie podświetla
  wybrany. Cięcia idą po skosie: z prawej od góry po prawej w dół na lewo, z lewej lustrzanie; widziany z zewnątrz tułów
  skręca i pochyla się razem z cięciem. Między ciosami miecz wisi nisko przy boku. Inni gracze widzą te same cięcia,
  pchnięcie i blok u jadącego. Własne ciosy i strzały jeźdźca omijają
  jego konia. Po zsiadzie klient włącza z powrotem ruch i
  kamerę postaci (inaczej postać stoi, a P nie przechodzi do trzeciej osoby).
- **Cios z konia:** zamach i cios działają jak na piechotę. Siła rośnie z prędkością, z jaką jeździec i trafiony mijają
  się albo pędzą na siebie: przy galopie (`GALLOP` 700 cm/s) o `rideBonus` (0,5), najwyżej o półtora raza tyle; jadący
  obok w tym samym tempie nie dostaje nic więcej. Ostrze sięga poza bok konia: cios z prawej o 45° dalej w prawo, z lewej
  w lewo, a każdy o 40 cm dalej niż z ziemi (serwer).
- **Strzał z konia:** tak samo jak z ziemi, strzała wychodzi z wysokości siedzącego. Naciąg widać samymi rękami: z ziemi
  łuk unosi poza celowania z gry (`StartAiming`), z konia (gdzie animacja jeźdźca nie ma póz broni) w pierwszej osobie
  rysują go własne ręce jeźdźca.
- Koń ma zdrowie (3 × `healthScale`), da się go zabić ciosem i strzałą; zabity zrzuca jeźdźca, leży `carcassMinutes`
  i znika. Koń znika, gdy właściciel wychodzi z gry.

**Czego jeszcze nie ma:** walki pięściami, postawy bloku i drgnięcia u innych (widać tylko cios), ciosu kobiecych
postaci ze szkieletem mieszkanki, zużycia pancerza i combo z gry; animacji napinania łuku z gry u innych graczy (strzelec
robi ruch pchnięcia). Wyglądu naciągu z siodła i pchnięcia mieczem u innego
gracza nie sprawdzono w grze.

## Temperatura i ubrania

Nad paskami widać **temperaturę powietrza** i, gdy trzeba, ostrzeżenie. Temperatura jest z gry: krzywa dla pory roku
i rodzaju dnia, według godziny świata (latem ok. 22–35°C, wiosną 13–23°C, jesienią 10–20°C, zimą od −5 do 0°C).
Potrzebne są [pory roku z gry](#wszystkie-przedmioty-z-gry) (`seasons.json`); bez nich pogoda nic nie robi.

**Ubrania** zakłada się w [ekwipunku](#ekwipunek) („Załóż”, „Zdejmij”). Jest sześć miejsc: głowa, kaptur
z kołnierzem, tułów, rękawice, nogi i buty; nowa rzecz zastępuje starą w tym samym miejscu. Ubrania z gry ciało
pokazuje tak jak w singlu, u siebie (także w pierwszej osobie) i u innych; gdzie nic nie ma, ciało jest gołe (zdjęta
koszula odsłania tors). Postać zaczyna w ubraniach wybranych w [kreatorze](#wygląd-i-nick) (`starterClothes`: gdy kreator
nic nie wybrał; puste wyłącza ubrania startowe). Szczegóły rzeczy pokazują,
jak chroni **przed zimnem i przed upałem** (liczby gry razy 100). Założone zostaje w ekwipunku (zajmuje miejsce i waży),
a oddane, wyrzucone albo sprzedane przestaje być założone. Serwer pamięta ubiór po wyjściu i restarcie.
**Kirys** (`cuirass`, własny przedmiot gamemode'u, np. `/daj <gracz> cuirass`) ma własny model zrobiony w Blenderze:
założony widać na postaci, u siebie i u innych ([ubrania i zbroje z Blendera](clothes.md)). Zajmuje tułów, więc zdejmuje
koszulę: pod nim jest gołe ciało.
**Skórzany plecak** (`backpack`, u kupca za 60 monet albo `/daj <gracz> backpack`) nosi się na plecach (miejsce
**Plecy**): widać go na postaci, z szelkami przez barki, i póki jest założony, postać uniesie o 20 kg więcej (`holds` w
`items.lua`). Zdjęty nie zabiera tego, co już jest w ekwipunku, ale nic więcej się nie zmieści. Model: „Vintage Leather
Adventurer's Backpack”, Mobashir Tahsin, CC BY 4.0 (`rp_inventory/models/plecak-CREDITS.txt`). Plecaki z gry też
zakłada się na plecy, ale na razie bez modelu i bez dodatkowego udźwigu.

| Stan | Kiedy (bez ubrań) | Skutek |
|---|---|---|
| dobrze | 15–28°C | nic |
| zimno | poniżej 15°C | sytość spada dwa razy szybciej |
| marzniesz | ponad 10° poniżej granicy | do tego ubywa zdrowia (od pełnego w 30 minut); zdrowie nie wraca |
| gorąco | powyżej 28°C | nawodnienie spada dwa razy szybciej |
| upał | ponad 10° powyżej granicy | do tego ubywa zdrowia; zdrowie nie wraca |

Ubranie przesuwa obie granice: dolna to 15 − 32 × ochrona przed zimnem, górna 28 + 5 × ochrona przed upałem (ciepłe
rzeczy i zbroje mają ją ujemną). Po zsumowaniu najcieplejszych rzeczy z kategorii gry:

| Komplet | Dolna granica | Górna granica |
|---|---|---|
| ubrania podstawowe (0,18 / 0,18) | ok. 9°C | ok. 29°C |
| ubrania proste (0,42 / 0,05) | ok. 2°C | 28°C |
| ubrania zimowe (0,63 / −0,20) | ok. −5°C: wystarczają na całą zimę | 27°C |
| ubrania ciepłe (1,03 / −0,29) | ok. −18°C | ok. 27°C |
| zbroja żelazna (0,11 / −0,92) | ok. 11°C | ok. 23°C: w letnie południe upał |

**To reguła tego gamemode'u.** Wartości ochrony i temperatury są z gry, ale wzoru, którym singiel liczy odczuwanie
i jego skutki, nie znamy. Wszystkie liczby są ustawieniami `rp_needs` (`comfortLow`, `comfortHigh`,
`coldPerProtection`, `heatPerProtection`, `severeDegrees`, `exposureMinutes`); `temperature` = `false` wyłącza pogodę.

**Czego jeszcze nie ma:** rozgrzewających i chłodzących potraw, deszczu moczącego ubranie, ogniska, które grzeje, i dachu nad głową.

## Ekwipunek

`I` otwiera okno z tym, co postać niesie, jego wagą i liczbą miejsc (domyślnie 100 miejsc i 30 kg); **Esc** zamyka.
Kategorie (Jedzenie, Narzędzia, Ubrania, Surowce, Różne) są takie jak w grze. Po lewej są **miejsca na ciele**
(głowa, kaptur, tułów, rękawice, nogi, stopy, plecy): klik zdejmuje to, co tam jest, albo zakłada zaznaczone ubranie. Pod
listą jest **osiem szybkich slotów**, jak w grze: zaznacz rzecz (jedzenie, ubranie, narzędzie i wszystko, co da się
trzymać) i kliknij slot; klik bez zaznaczenia go opróżnia. Slot pamięta rodzaj rzeczy (zapisany w bazie, jeden slot
na rodzaj) i widać go stale na pasku u dołu ekranu, z liczbą sztuk; wyszarzony, gdy postać nic z niego nie ma. Klawisze
**1–8** używają slotu: jedzenie i picie się zjada, ubranie zakłada albo zdejmuje, narzędzie wyjmuje albo chowa.
W czasie [pracy](#praca) klawisze slotów nic nie robią.

Po zaznaczeniu rzeczy:

- **Użyj** (jedzenie i woda): znika jedna sztuka, a rosną sytość lub nawodnienie. Bez
  [katalogu z gry](#wszystkie-przedmioty-z-gry): chleb +25 sytości, jabłko +8 i +7 nawodnienia, porcja wody +35
  nawodnienia.
- **Daj:** komuś, kto stoi w odległości do 3 m, wybraną liczbę sztuk. Oboje dostają wiadomość na czacie. Odbiorca
  musi mieć miejsce i udźwignąć rzeczy.
- **Wyrzuć na ziemię:** wybrana liczba sztuk leży tam, gdzie stoi postać, ze znacznikiem. Każdy, kto podejdzie,
  podnosi je klawiszem `E` (całą stertę naraz). Gdy po jedno sięgnie dwóch jednocześnie, dostaje je jeden.
- **Weź do ręki / Schowaj:** postać wyciąga tę rzecz animacją gry, a inni widzą ją w jej ręce (wszystko poza
  monetami). Gdy postać przestanie ją mieć (zje, wyrzuci, odda, sprzeda, wymieni) albo umrze, ręka jest pusta. Po
  ponownym wejściu na serwer też. To tylko obraz: lewym przyciskiem nic nie uderzysz.

Każda nowa postać dostaje raz zestaw startowy: 3 chleby, 2 jabłka, 3 porcje wody i 20 monet. Rzeczy zostają przy
postaci po śmierci i po restarcie serwera, a rzeczy na ziemi leżą dalej po restarcie. Martwa postać nic z nimi nie
robi i nic nie dostaje.

### Wszystkie przedmioty z gry

Sam gamemode zna tylko kilka przedmiotów (chleb, jabłko, woda, drewno, pochodnia, siekiera, monety). **Wszystkie
przedmioty gry**, receptury, budynki, świat do zbierania i pory roku dostaje z **katalogów** zrobionych z kopii gry.

**Serwer z paczki ma je od razu:** `tools\package.bat` robi katalogi z folderu `gamedata\` (kroki 1–3 niżej, raz) i
dodaje do paczek serwera (nazwy z `-z-danymi-gry`); po rozpakowaniu wszystko działa, bez żadnych kroków. Katalogi to
**treść gry**: nie ma ich w repozytorium, a takie paczki są dla Twoich serwerów, nie do publicznego udostępniania
(`tools\package.bat public` robi paczki bez nich).

Samemu (np. po aktualizacji gry albo dla innej mapy):

1. Uruchom grę i wczytaj dowolny świat (nazwy będą w języku gry).
2. `python -I tools\export_data.py gamedata` czyta tabele i krzywe temperatury (`_curves.json`) z pamięci działającej
   gry (tylko czyta).
3. Do [zbierania](#zbieranie): wejdź w grze do świata mapy, którą ma serwer, i uruchom
   `python -I tools\export_world.py gamedata valley` (albo `oxbow`, `backwood`).
4. `python -I tools\make_items.py gamedata server` zapisuje `server\data\rp_inventory\items.json` (przedmioty),
   `server\data\rp_crafting\recipes.json` ([receptury](#rzemiosło)), `server\data\rp_gathering\<mapa>\`
   (świat do [zbierania](#zbieranie)), `server\data\rp_building\buildings.json` ([budynki](#budowanie)),
   `server\data\rp_furniture\furniture.json` ([meble](#meble)), `server\data\rp_farming\crops.json` ([uprawy](#rolnictwo))
   i `server\data\rp_world\seasons.json` ([pory roku i pogoda](#świat)). Zapisuje też
   `server\data\rp_skills\skills.json` ([umiejętności](#umiejętności-i-technologie)). Po aktualizacji
   MDMP z wersji bez doświadczenia i pogody zrób od nowa kroki 2–4: stare katalogi niczego nie uczą i niczego nie
   blokują, a ubrania z nich przed niczym nie chronią.
5. Uruchom serwer (albo `restart rp_inventory`, `restart rp_skills`, `restart rp_crafting`, `restart rp_gathering`,
   `restart rp_building`, `restart rp_furniture`, `restart rp_farming`, `restart rp_world`). W logu: `the game's item catalog: ... items`, `the game's recipes: ...`,
   `the world's catalog of valley: ... layers`, `the game's buildings: ...`, `the game's field plants: 9`,
   `the game's skills: 6`
   i `the game's seasons: ... kinds of days`.

Z katalogiem każdy przedmiot ma wagę, nazwę, opis i cenę z gry, a do tego, jak w singlu:

- **Jedzenie i picie** daje sytość, nawodnienie i zdrowie według gry (słone jedzenie zwiększa pragnienie). Rzeczy
  trujących (np. zgnilizny) nie da się zjeść: trucizny jeszcze nie ma.
- **Porcje:** bukłak z wodą ma 4 łyki, wiadra 10; po ostatnim zostaje pusty. Studnia napełnia (albo dopełnia)
  bukłak lub wiadro, a bez nich daje porcję wody.
- **Psucie się:** jedzenie traci w sezonie część świeżości podaną przez grę (sezon to `daysPerSeason` dni świata,
  domyślnie 3); zepsute zamienia się w to, co mówi gra (np. zgniliznę), także w kieszeni. Dni liczy serwer, kiedy
  działa (`dayMinutes`).
- **Zużycie narzędzi:** narzędzia mają trwałość z gry. Praca drwala zużywa siekierę, warta pochodnię (`woodWear`,
  `watchWear`, po 5), najpierw tę w ręce; zepsute znikają. Ile zużywa pojedyncze uderzenie w singlu, nie jest
  ustalone: te liczby to zasady gamemode'u.
- **Noszenie na barku:** drewno (kłody) można wziąć na ramię, jedną (okno ekwipunku: „Weź na ramię”,
  „Odłóż z barku”), jak w The Forest. Inni widzą kłodę na ramieniu i postać przytrzymującą ją ręką, w trakcie marszu.
  Ładunek zostaje w ekwipunku (waży tyle samo), ale zajmuje ręce: nic nie można wziąć do ręki, nie da się pracować
  (`rp_ui`: zbierać, siać, rąbać) ani biegać (`rp_policy`). **Budować można**: kłoda na barku to drewno z ekwipunku,
  więc „Dołóż” i „Buduj” biorą je na plac. Zniknięcie drewna z ekwipunku (wyrzucenie, oddanie, sprzedaż, dołożenie
  na plac budowy), śmierć i zatrzymanie zasobu zdejmują je z barku. Przedmiot ma to w katalogu jako `carry = true`.
- Chleb, jabłko, drewno, pochodnia i siekiera gamemode'u zachowują swoje nazwy, a resztę biorą z gry. Okna pokazują
  stan, porcje i świeżość, a kupiec płaci za zużyte i nieświeże odpowiednio mniej.
- Gdy gra ma przedmiot o nazwie zajętej przez gamemode (jej `torch` obok naszego `torch`, który jest jej prostą
  pochodnią), nazywa się on tu `game.torch`.

[Ubrania](#temperatura-i-ubrania) się zakłada. Czego jeszcze nie ma: efektów mikstur i alkoholu, trucizny, trwałości samego bukłaka
z wodą i wiadra (liczą się porcje).

O wszystkim decyduje serwer ([przedmioty](lua.md#przedmioty-i-pojemniki)): okno tylko prosi. Posiłek zapisuje się
w tej samej transakcji, która zabiera jedzenie, więc zabicie serwera w złej chwili nie zje chleba bez sytości.
Sterta to osobny pojemnik zapisany w tej samej transakcji, która zabiera rzeczy z postaci.

## Rzemiosło

`C` otwiera **rzemiosło pod ręką** (w grze: Przetrwanie i Rękodzieło, np. kamienna siekiera). Resztę robi się
w **warsztatach**: przy znaczniku „[E] Pracuj: *nazwa*”. Okno pokazuje kategorie, receptury (kropka: masz wszystko),
składniki (ile masz i ile trzeba), narzędzie i czas. Podaje się liczbę sztuk (do `maxBatch`, 20).

**Receptury są z gry** (z [katalogiem](#wszystkie-przedmioty-z-gry); bez niego nie ma czego wytwarzać): składniki,
wynik, czas na sztukę, rodzaj narzędzia i ile jego trwałości zabiera sztuka. Które kategorie ma który warsztat, też
jest z gry (odczytane z ustawień jej warsztatów, wersja 2.7.0.5; `workshops` w `recipes.lua`).

**Wszystko liczy serwer.** Klient tylko prosi o recepturę i liczbę sztuk. Serwer sprawdza, czy to receptura tego
miejsca, czy postać żyje i jest przy warsztacie, i czy ma to, czego trzeba. Potem odmierza czas. Każda sztuka to
osobna **transakcja** po upływie jej czasu: składniki znikają, narzędzie się zużywa i powstaje wynik, albo nic się
nie dzieje (np. gdy się nie mieści). Czas następnej sztuki rusza tylko wtedy, gdy jest na nią wszystko.

- Zepsute składniki i narzędzia się nie liczą. Zwykle idą najpierw najstarsze.
- Składnik z porcjami (woda w wiadrze) schodzi porcjami, najpierw z napoczętego. Po ostatniej zostaje puste naczynie.
  **Założenie:** „1” w recepturze gry to tu jedna porcja; jak liczy to singiel, nie jest potwierdzone.
- Narzędzie: najpierw to w ręce, potem najbardziej zużyte. Zepsute zostawia to, co mówi gra.
- Pracę przerywa „Przerwij”, zamknięcie okna, śmierć i odejście: od warsztatu dalej niż `workshopRange` (4 m), a przy
  pracy pod ręką dalej niż `handRange` (3 m) od miejsca, gdzie się zaczęła (sprawdzane, gdy mija czas sztuki).

**Warsztaty stawia właściciel serwera** w ustawieniu `workshopsValley` (`workshopsOxbow`, `workshopsBackwood`):
`rodzaj x y z; ...`, gdzie `x y z` pokazuje `/pozycja`. W Valley domyślnie stoją cztery przy starcie: stół
warsztatowy, ognisko, piec chlebowy i stół krawiecki. Rodzaje: `smithy` (stół warsztatowy), `anvil`, `forge`,
`campfire`, `cauldron`, `stove`, `salting`, `drying`, `quern`, `millstone`, `threshing`, `barn`, `spinning`, `loom`,
`tailoring`, `carpenter`, `woodworking`, `pottery`, `hunting`, `fishing`, `herbalist`, `brewing`, `juice`, `wine`,
`well`.

**Zablokowane receptury** to te, które gra blokuje technologią (np. większość ubrań). Są na liście z dopiskiem
„(schemat)”. Żeby je wytwarzać, trzeba mieć tyle [punktów technologii](#umiejętności-i-technologie), ile mówi gra,
i **kupić schemat** za jej cenę w monetach („Kup schemat”). Monety znikają i trafiają do księgi w tej samej
transakcji, która zapisuje schemat. Kupiony zostaje przy postaci. Ustawienie `locks` = `false` wyłącza blokady.

**Inaczej niż w singlu:** warsztat to znacznik w świecie, a nie mebel zbudowany przez gracza (budowanie to N8).
Nie ma animacji pracy.

## Umiejętności i technologie

`K` pokazuje sześć **umiejętności** (Wydobycie, Łowiectwo, Rolnictwo, Dyplomacja, Przetrwanie, Produkcja) z poziomem
i doświadczeniem oraz **punkty technologii** czterech rodzajów (Budownictwo, Przetrwanie, Rolnictwo, Produkcja).

- **Za co:** za każdą wykonaną sztukę przy [rzemiośle](#rzemiosło) i za [zbieranie](#zbieranie), tyle, ile podaje gra
  dla danej receptury i warstwy świata. Zbieranie ręką uczy Przetrwania (2), wydobycie i ścinanie Wydobycia (złoże 2,
  drzewo 6–10 za całość: ścięcie, obrobienie i pocięcie naraz).
- Nagroda zapisuje się **w tej samej transakcji** co to, co praca daje: bez przedmiotu nie ma doświadczenia.
- **Poziomy:** progi i nazwy są z gry (`skills.json`; bez niego własne, po 100 więcej na poziom). Przyjęte założenie:
  liczba z gry to doświadczenie potrzebne na ten jeden poziom, liczone od zera po poprzednim; w singlu nie zostało to
  sprawdzone. O nowym poziomie mówi czat.
- Ustawienie `rate` mnoży doświadczenie i punkty (np. 5 dla serwera, na którym ma iść szybciej).
- **Poziomy na razie nic nie dają:** drzewek umiejętności z singla jeszcze nie ma. Łowiectwo, Rolnictwo
  i Dyplomacja rosną tylko z nielicznych receptur, bo polowania i rozmów jeszcze nie ma; Rolnictwo rośnie
  z [pracy na polu](#rolnictwo). Prace gamemode'u
  (kurier, drwal, warta) nie uczą.

## Praca

Każda praca, która trwa (zbieranie, ścinanie i wydobywanie, budowanie, pole, drewno u drwala), pokazuje **pasek
na środku u dołu** z napisem, co postać robi, i ile jeszcze sekund. Na ten czas postać **stoi**: nie chodzi i nie
skacze, ale się rozgląda. **Backspace** przerywa. Przy ścinaniu, wydobywaniu i drewnie u drwala postać ma w ręce
narzędzie i **macha nim jak w grze** (ten sam cios i dźwięk). Kto robi pracę, pilnuje po swojej stronie czasu i zasad
(serwer); `rp_ui` daje tylko pasek i unieruchomienie: `exports.rp_ui:startWork(gracz, rodzaj, napis, sekundy [,
macha [, z_ciężarem [, czynność]]])` (`false`, gdy trwa praca innego rodzaju albo postać ma coś na barku, a `z_ciężarem`
nie jest `true`; budowanie podaje `true`), `endWork(gracz, rodzaj)`, a Backspace to zdarzenie
`rp:workCancelled` (`source` gracz, argument rodzaj). `czynność` to to, co [widzą inni](#czynności-widziane-przez-innych):
bez niej zamach narzędziem przy `macha`, inaczej praca rękami; `false` nic. Zatrzymanie `rp_ui` puszcza wszystkich.

## Czynności widziane przez innych

Inni widzą, co postać robi, animacją z samej gry (trzecia osoba). Serwer wysyła tylko nazwę czynności
([`setPlayerActivity`](lua-reference.md#wygląd-nick-przedmiot-w-ręce-kreator)); jakie to animacje, wie klient
([`shared/activities.h`](../shared/activities.h)).

- **Praca:** zbieranie rękami to praca rękami (`craft`), ścinanie i wydobywanie to zamach narzędziem z ręki (`swing`).
  Przy budowaniu postać z młotkiem w ręce macha nim, bez niego pracuje rękami. W [rzemiośle](#rzemiosło) każdy warsztat
  ma swoją animację: kowadło, palenisko z miechem, kocioł, ognisko, piec, krosno, kołowrotek, stół krawiecki, żarna,
  młocka, stolarnia, wiklina, garncarstwo, zielarnia, warzelnia, studnia (reszta: praca rękami).
- **`/siad`** sadza postać na ziemi; Backspace albo znowu `/siad` ją podnosi. Nie da się usiąść martwym, w trakcie pracy
  ani z ciężarem na barku. Nowa praca sama podnosi siedzącą postać.
- **`/gest słowo`** pokazuje gest z gry na 5 sekund (najwyżej jeden na sekundę): `czesc`, `pa`, `dzieki`, `brawo`,
  `dobrze`, `tak`, `nie`, `przepraszam`, `pomocy`, `tutaj`, `zamna`, `chron`, `czekaj`, `zejdz`, `atak`, `walcz`, `ranny`,
  `glodny`, `pic`, `ladnie`, `kocham`, `kamien`, `papier`, `nozyce`, `psiakrew`, `taniec`, `szal`, `kura`, `akuku`
  (polskie litery i wielkość liter są bez znaczenia). Samo `/gest` podaje listę.
- **`/czynnosc nazwa`** (uprawnienie `rp.activity`, ma je admin) pokazuje na własnej postaci dowolną czynność z listy,
  żeby zobaczyć, jak wygląda u innych; samo `/czynnosc` ją zdejmuje.

Czynność trwająca (praca, siedzenie, sen, taniec) gra w kółko, póki postać stoi. Kiedy postać idzie, widać chód, a po
zatrzymaniu czynność wraca. Sen najpierw się kładzie, potem leży. Gest i trafienie (`hurt`) grają raz. Sprawdzone
w grze na postaci bota: praca rękami, kowadło, sen, drwal, trafienie, taniec, siedzenie, machanie ręką i zamach
siekierą. **Własnej postaci gracz tych animacji nie widzi** (ani z pierwszej, ani z trzeciej osoby): pokazują je tylko
cudze postacie.

Klucze: `swing` (narzędzie z ręki), `craft`, `cook`, `campfire`, `stove`, `forge`, `anvil`, `tailor`, `loom`, `spin`,
`thresh`, `quern`, `carpenter`, `wicker`, `pottery`, `brew`, `herbs`, `well`, `lumberjack`, `sit_ground` (na ziemi), `sit`
(na stołku), `sleep`, `hurt`, oraz gesty `emote_thanks`, `emote_goodjob`, `emote_bravo`, `emote_lovely`, `emote_love`,
`emote_sorry`, `emote_hello`, `emote_goodbye`, `emote_help`, `emote_here`, `emote_follow`, `emote_protect`, `emote_stay`,
`emote_aside`, `emote_attack`, `emote_fight`, `emote_yes`, `emote_no`, `emote_hurt`, `emote_hungry`, `emote_thirsty`,
`emote_rock`, `emote_paper`, `emote_scissors`, `emote_damn`, `emote_party`, `emote_partyhard`, `emote_chicken`,
`emote_peekaboo`. Nowe klucze wymagają nowego klienta (protokół 19).

## Zbieranie

Gdy gracz patrzy na patyk, kamień, grzyb, zioło, krzak jagód, sadzonkę, drzewo albo skałę z bliska (do `reach`, 3 m),
widzi „[E] Zbierz: *nazwa*”, „[E] Zetnij: *drzewo*” albo „[E] Wydobywaj: Skała”. Z
[katalogiem świata z gry](#wszystkie-przedmioty-z-gry); bez niego nie ma czego zbierać.

- **Ręką** (patyki, kamienie, grzyby, zioła, jagody, sadzonki): `pickSeconds` (2 s). Co i ile daje, według gry, dla
  [pory roku świata](#świat); czego w tej porze nie ma, tego nie da się zebrać. Ustawienie `season` (`auto`) pozwala
  to przypiąć do jednej pory (`spring`, `summer`, `autumn`, `winter`).
- **Drzewo:** trzeba **siekiery** (najpierw ta w ręce), `fellSeconds` (12 s); zużywa ją o `fellWear` (10). Postać
  bierze ją do ręki i rąbie, a ścięte drzewo **przewraca się** (widzą to wszyscy w pobliżu) i po chwili znika. Gałęzie,
  pióra, korę i sadzonki dostaje się od razu, a **kłody leżą obok pnia**, każda osobno (są ciężkie), do podniesienia
  `E`.
- **Skała (złoże):** **kilofem**, `mineSeconds` (6 s), kamień i wapień; złoże się nie kończy, kilof się zużywa
  (`mineWear`).
- Przez całą pracę postać [stoi](#praca); przerywa ją **Backspace**, śmierć i (gdyby gra gracza pozwoliła odejść)
  odejście dalej niż `moveAway` (1,5 m). Wynik, zużycie narzędzia i zapis „zebrane” to **jedna transakcja**; gdy po
  to samo sięgnie dwóch, dostaje jeden.
- **Zebrane znika u wszystkich** (także po ponownym wejściu i restarcie serwera) i **odrasta** po tylu sezonach, ile
  mówi gra (sezon = `daysPerSeason` dni świata z `rp_inventory`): patyki i kamienie po 3, jagody i zioła po 1,
  grzyby po 4, drzewa po 7.

**O tym, co gdzie stoi, wie serwer** (katalog świata): klient wskazuje cel i tylko prosi. Prośby o coś, czego tam nie
ma, serwer nic nie robi. Ilości kłód i gałęzi są z gry; czasy i zużycie narzędzi to zasady gamemode'u.

**Inaczej niż w singlu:** drzewo pada po czasie, nie po liczbie i miejscu ciosów; nie ma pniaka (więc i kopania go
łopatą), obróbki leżącego pnia ani noszenia kłody na ramieniu; zbieranie ręką jest bez animacji, a inni gracze nie
widzą machania.

## Zwierzyna i polowanie

W lasach wokół Rozstajów żyją **sarny, jelenie, dziki i zające** (`rp_hunting`). To zwierzęta z gry, ale nie jej
własna sztuczna inteligencja: każde jest postacią serwera ([`createNpc`](lua.md#postacie-serwera-npc)), którą wszyscy
widzą jako zwierzę z gry ([`setNpcCreature`](lua-reference.md#setnpccreature)). Co robi, postanawia skrypt dwa razy na
sekundę, a idzie po [terenie mapy](lua.md#teren-mapy) (`walkNpcTo`):

- **pasie się** (5–20 s) i **chodzi** po swoim miejscu (do 18 m od niego);
- **sarna, jeleń i zając uciekają** biegiem 40–60 m od każdego, kto podejdzie bliżej niż mówi gra
  (`FirstReactionDistance`: 25 m, zając 15 m; ustawienie `fear` w procentach); zranione uciekają zawsze;
- **dzik nie znosi nikogo bliżej niż 5 m** ani tego, kto go zranił: biegnie do niego i **gryzie** co `biteMs` (2 s);
  ugryzienie zabiera obrażenia z gry × `bite` (dzik 0,35 × 40 = 14 zdrowia). Odpuszcza, gdy cel jest dalej niż 40 m,
  nie żyje albo minęło 20 s;
- **wilki** polują na ludzi z 15 m (0,25 × 40); domyślnie ich nie ma (`wolves` 0).

**Polowanie.** [Broń](#walka) w ręce trafia zwierzę tak jak człowieka, w miarę jego wielkości (bez pancerza i bloku).
Zdrowie to liczba z gry × `healthScale` (50): sarna 65, jeleń 80, dzik 70, zając 1, czyli miecz (32) zabija sarnę
trzema ciosami. Martwe zwierzę **leży na boku** tam, gdzie padło; kto je zabił, uczy się łowiectwa (12, jak w grze).

**Oprawianie.** `E` przy martwym („[E] Oprawić”) z **nożem** w ekwipunku (najpierw ten w ręce): `skinSeconds` (6 s)
[pracy](#praca), nóż zużywa się o `skinWear` (2). Daje to, co mówi gra (`DT_ListOfAnimals`): sarna 10 mięsa, 4 skóry
i czaszkę jelenia, jeleń 12, 6 i czaszkę, dzik 21 mięsa i 5 skór, zając 2 mięsa i 2 futra, wilk 10 mięsa i 4 futra;
do tego łowiectwo (3). Wynik, zużycie noża i nauka to **jedna transakcja**; oprawia jedna osoba naraz. Mięso, skóra,
futro i kamienny nóż są w gamemodzie także bez [katalogu z gry](#wszystkie-przedmioty-z-gry) (czaszka tylko z nim);
kupiec sprzedaje nóż i kupuje to, co daje polowanie.

**Ile ich jest i gdzie.** Każde ma swoje miejsce w pierścieniu `near`–`far` (60–250 m) wokół `centre` (pusty: dla
doliny Rozstaje; dla innych map trzeba go podać). Liczby: `does` (6), `bucks` (3), `boars` (3), `hares` (6),
`wolves` (0). Nieoprawione leży `carcassMinutes` (15 min), a po `respawnMinutes` (10 min) od zniknięcia przychodzi
nowe, co najmniej 50 m od ludzi. Zmiana ustawień (poza tymi od oprawiania, ugryzień i strachu) zaczyna stada od nowa.

**Bez terenu mapy nie ma zwierząt**: nie wiedziałyby, gdzie da się chodzić (serwer pisze to w logu). Teren to plik
`data/terrain/<mapa>.bin`, zrobiony jak [katalog z gry](#wszystkie-przedmioty-z-gry) z kopii gry właściciela
(`tools/make_items.py`); paczka serwera doliny go ma.

**Inaczej niż w singlu:** zwierzęta nie mają animacji śmierci ani ataku (dzik gryzie biegając), nie omijają się
nawzajem, nie chodzą stadami za przewodnikiem i nie słyszą ani nie węszą: widzą ludzi na odległość. Strzała trafia
zwierzę jak człowieka ([łuk](#łuk)), a ciała nie da się nieść.

## Budowanie

**B** otwiera listę budynków gry w grupach (domy, warsztaty, przetrwanie, magazyny, rolnictwo i zwierzęta), z tym, czego
trzeba: technologii z gry (same punkty, bez schematu), materiałów razem i ile miejsca zajmuje. Z
[katalogiem budynków z gry](#wszystkie-przedmioty-z-gry); bez niego nie ma czego budować.

- **Miejsce** wybiera się **duchem budynku z samej gry**: pokazuje na zielono lub czerwono, czy teren pozwala (z powodem:
  przeszkoda, zbyt nierówny teren, woda ...). **R** obraca, **Enter** stawia, **Backspace** anuluje (tak samo
  ponowne **B**). Postawienie nic nie kosztuje: powstaje **plac budowy** (sam fundament).
- **Serwer sprawdza** to, co wie: technologię, limit budynków postaci (`maxPerPlayer`, 5) i serwera, odstęp od innych
  budynków (`spacing`, 1 m) i [chronione miejsca](#zasoby) (`protectValley`: start, bank, kupiec, studnia, warsztaty).
  **Teren i przeszkody świata ocenia gra gracza**, bo serwer nie ma mapy ([dlaczego](protocol.md#budynki-i-meble)).
- **Drzewa, kamienie i rośliny** pod budynkiem znikają u wszystkich i nie da się ich zbierać, dopóki budynek stoi.
- **Budowanie** po kawałku: **E** przy placu otwiera okno z częściami. Najpierw **fundament i szkielet**, potem ściany,
  drzwi, okna, szczyty i dach, każda część z materiałami z gry, **młotkiem** i czasem (`partSeconds`, 3 s). Trzeba
  stać przy budynku; odejście i śmierć przerywają.
- **Materiały można donosić po trochu** (jak w grze): szkielet większych budynków waży więcej, niż postać udźwignie
  (do 38 kg przy udźwigu 30 kg). „Dołóż” zostawia na placu to, co masz z potrzebnych rzeczy; gdy jest komplet,
  „Buduj” stawia część. Włożone zostaje (także po restarcie serwera), przy rozbiórce przepada. Każde dołożenie i
  zbudowanie to **jedna transakcja** (przy zbudowaniu także zużycie młotka o `hammerWear` i punkty technologii,
  `techPerPart`, 2 za część).
- **Od zera:** patyki i kamienie zbiera się ręką (`E`), z nich pod ręką (`C`) **kamienną siekierę**, siekierą ścina
  się drzewa (drewno), a z drewna i patyków robi **drewniany młotek** (`C`). **Deski** robi się siekierą przy stole
  warsztatowym. **Tkaninę lnianą** (stragan) sprzedaje kupiec: bez rolnictwa nie da się jej zrobić.
- **Technologia:** jak w grze, droższe budynki wymagają punktów (budownictwo z budowania i zbierania, produkcja z
  rzemiosła, przetrwanie ze zbierania, rolnictwo z [pracy na polu](#rolnictwo)). `farmingTechnology` mówi, o jakie
  punkty proszą **budynki rolnicze** (domyślnie rolnictwa; bez pól, np. bez ich katalogu, budownictwa).
  `technology false` otwiera wszystko od razu.
- **Budować może każdy** (także pomagać innym), **rozebrać** tylko właściciel albo administracja (przycisk w oknie,
  z potwierdzeniem, albo `/rozbierz`). Materiały z rozebranego przepadają.
- **Domownicy**: właściciel w oknie budynku (**E** przy znaku, „Domownicy”) zaprasza postacie stojące obok
  (`inviteReach`, 10 m; najwyżej `maxMembers`, 8) i je usuwa; zaproszony dostaje wiadomość. Domownik stawia meble
  w budynku i otwiera jego skrzynie; nie rozbiera budynku, nie zabiera cudzych mebli i nie zmienia domowników.
- **„Zamknij dla obcych”**: w zamkniętym budynku budują i pracują (warsztat budynku) tylko właściciel, domownicy
  i administracja; „Otwórz dla wszystkich” wraca do zwykłego. Domownicy i zamknięcie przetrwają restart serwera.
- Gotowe domy mają **drzwi z gry** (otwierają się po wejściu w nie, także gdy wchodzi inny gracz).
- **Gotowy budynek jest warsztatem** tego, co w nim w grze wytwarza jego rzemieślnik: **E**, potem przycisk w
  „Pracuj w tym budynku”. Każdy może w nim pracować. Menu budowania mówi to przy wyborze. Z danymi gry 2.7.0.5:

  | Budynek | Działa jak |
  |---|---|
  | Kuźnia | kowadło, stół warsztatowy, piec hutniczy |
  | Kuchnia | piec chlebowy, kocioł, ognisko |
  | Szwalnia | stół krawiecki, krosno, kołowrotek |
  | Warsztat | stół stolarski |
  | Drewutnia | stół ciesielski |
  | Stodoła | stół w stodole, klepisko, żarna |
  | Wiatrak | kamień młyński |
  | Karczma | stanowisko piwowara, prasa do soków, beczka na wino |
  | Studnia | żuraw studzienny |
  | Chata zielarza | stół zielarza |
  | Chata rybacka | chata rybacka, suszarnia |
  | Chata myśliwska | suszarnia |

  Przypisanie liczy się samo z katalogu (tabele produkcji gry: co wytwarza rzemieślnik budynku, i w których warsztatach
  gamemode'u powstają te rzeczy; wybiera się ich jak najmniej). Wyjątki są w `rp_building/names.lua` (`WITHOUT`:
  popiół kowala powstaje na ognisku, ale kuźnia nie jest kuchnią). Rzemiosło działa w całym budynku i do
  `buildReach` od niego.

**Inaczej niż w singlu:** nie ma animacji uderzania młotkiem ani wnoszenia kłód; nie ma jeszcze ulepszeń (wyższych
poziomów), zmiany ścian, napraw ani niszczenia (budynki się nie zużywają), a własność to właściciel i domownicy,
nie mieszkańcy z gry. Kowadła, pieca czy krosna nie widać w środku, dopóki
nie postawisz ich jako [mebli](#meble).

## Meble

**B**, potem przycisk **Meble**: łóżka, skrzynie, ogniska i paleniska, warsztaty, stoły i siedzenia, światło, ozdoby.
Z [katalogiem mebli z gry](#wszystkie-przedmioty-z-gry); w menu są tylko meble, na które da się zdobyć materiały
(zbieranie, kupiec i receptury). Skórę i nić lnianą, tak jak tkaninę, sprzedaje kupiec: bez polowania i rolnictwa nie
da się ich zdobyć. Warsztaty, które w grze przychodzą razem z budynkiem (kowadło, piec, krosno ...), mają koszt
gamemode'u (`rp_furniture/costs.lua`).

- **Miejsce** wybiera **duch mebla z samej gry**: idzie za wzrokiem po ziemi i podłodze, na zielono lub czerwono.
  **R** obraca, **Enter** stawia, **Backspace** anuluje.
- Mebel „na podłodze” (łóżko, skrzynia, większość warsztatów) stoi tylko **w twoim gotowym budynku**; ogniska, stoły
  i ławy także na dworze; to, co w grze stoi tylko na ziemi, tylko na dworze (nie w [chronionych miejscach](#zasoby)).
- **Serwer sprawdza** materiały, technologię, limit (`maxPerPlayer`, 60), zasięg (`reach`, 7 m), czyj to budynek i
  czy jest gotowy. Postawienie zabiera materiały w jednej transakcji.
- **Skrzynia** (**E**): okno z twoimi rzeczami i zawartością; wkładasz i wyjmujesz po tyle sztuk, ile chcesz. Otwiera
  ją właściciel, w budynku także jego [domownicy](#budowanie), i obsługa serwera. `chestCapacity` (150 kg) i miejsca z katalogu.
- **Łóżko** (**E**, „Tu się odradzam”): po śmierci wracasz tam, gdzie wtedy stałeś, zamiast na start mapy.
- **Warsztaty** (ognisko, stół warsztatowy, kowadło, piec, krosno ...): **E**, „Pracuj”: okno rzemiosła tego
  warsztatu. Pracować może każdy, zabrać mebel tylko właściciel.
- **Zabranie** (**E**, „Zabierz”, z potwierdzeniem) oddaje materiały (`refund`). Skrzynię można zabrać tylko pustą.
- **Budynku z meblami w środku nie da się rozebrać** (także `/rozbierz`): najpierw meble. Obsługa: `/usunmebel`
  usuwa najbliższy mebel (rzeczy ze skrzyni zostają w bazie).

**Inaczej niż w singlu:** meble nie są jeszcze animowane (nie siada się, nie śpi, ogień nie grzeje i nie daje
światła z gry), **nie ma mebli wieszanych na ścianach**
(półek, lamp wiszących, ozdób na ścianę), skrzyni nie widać otwartej, a w menu nie ma
ozdób z rzeczy, których na serwerze nie da się zdobyć (futra, trofea, żelazo, miedź).

## Rolnictwo

Na polach samej gry: kwadraty 2 × 2 m, orka, nawóz, siew, rośliny rosnące z porami roku i zbiór. Z
[katalogiem upraw z gry](#wszystkie-przedmioty-z-gry) (`rp_farming/crops.json`); bez niego rolnictwa nie ma.

- **Wytyczanie:** **B**, potem przycisk **Pole**. Duch pola z gry: **Enter** zaznacza pierwszy róg, potem drugi,
  **Backspace** anuluje. Drugi róg gra pozwala wskazać kilka metrów od postaci; przy większym polu podejdź w trakcie.
  Bok od 2 (4 m) do `maxSide` kwadratów (8, czyli 16 m), razem do `maxSquares` (36). Pole leży wzdłuż osi
  świata. Czy teren się nadaje, ocenia gra gracza (zielony lub czerwony duch); serwer pilnuje rozmiaru, limitów
  (`maxPerPlayer` 2, `maxPerServer` 100), odstępu od innych pól, budynków i chronionych miejsc. Na polu nie da się
  budować. Rośliny i kamienie pod polem znikają, jak pod budynkiem.
- **Praca:** stań przy kwadracie i naciśnij **E**. Co zrobi, zależy od kwadratu:

  | Kwadrat | Praca | Potrzeba | Czas |
  |---|---|---|---|
  | niezaorany | orka | motyka | `ploughSeconds` (3 s) |
  | niezaorany, nawóz w ręce | nawożenie | worek i nawóz | `fertilizeSeconds` (1 s) |
  | nawieziony | orka | motyka | 3 s |
  | zaorany | siew | worek i nasiona | `sowSeconds` (1 s) |
  | dojrzały | zbiór | sierp albo kosa | `harvestSeconds` (2 s) |

  Po jednym kwadracie praca **idzie sama dalej** na następne w zasięgu (`workReach`, 3 m), które proszą o to samo
  (przy siewie tym samym nasionem). Przerywa ją odejście i śmierć. Narzędzie zużywa się o `workWear`.
- **Co siać:** to, co trzymasz w ręce; inaczej to, co wybrane w oknie pola; inaczej jedyne nasiono, jakie masz na tę
  porę. Gdy masz kilka, okno samo prosi o wybór. Nasiona na kwadrat: `seedsPerSquare` (1).
- **Okno pola** (**E** przy tabliczce w rogu pola): gospodarz, rozmiar, co w ilu kwadratach, twoje nasiona z porą siewu
  i zbioru oraz **Usuń pole** (właściciel albo administracja, z potwierdzeniem; to, co rośnie, przepada).
- **Rośnięcie:** z każdą porą roku [świata](#świat) o jeden etap, według planu z gry. Dojrzałe trzeba zebrać w tej porze:
  porę później przekwita i kwadrat wraca do niezaoranego. Zbiór: ilości z gry, z nawozem o `fertilizerBonus` (50%)
  więcej.

  | Uprawa | Sieje się | Zbiór |
  |---|---|---|
  | Pszenica | wiosną; jesienią | jesienią; latem |
  | Owies | wiosną | jesienią |
  | Żyto | jesienią | wiosną |
  | Len, cebula | wiosną | latem |
  | Burak, mak | wiosną | jesienią |
  | Kapusta | wiosną; latem | latem; jesienią |
  | Marchew | wiosną; zimą | jesienią; latem |

- **Nasiona i narzędzia:** kupiec sprzedaje prosty worek, nawóz, ziarno i nasiona i skupuje plony. Drewnianą motykę,
  prosty worek i kamienny sierp robi się też pod ręką. Warzywa oddają przy zbiorze czasem nasiono; ziarno robi się
  z plonów na klepisku (Stodoła).
- **Pracuje tylko właściciel** (`anyoneWorks true` pozwala każdemu). Każdy kwadrat uczy Rolnictwa (`skillPerWork`,
  1 doświadczenia; `techPerWork`, 0,5 punktu technologii).
- Pola i to, co w nich, serwer trzyma w bazie; wszyscy widzą to samo, także po restarcie. Praca, nasiona, zużycie
  narzędzia i nowy stan kwadratu to **jedna transakcja**.

**Inaczej niż w singlu:** nie ma animacji ani pracy „na pokaz” (kwadrat zmienia się po czasie), nie ma sadów i chmielu,
ziemia nie traci żyzności i nie ma płodozmianu, narzędzi gry (motyka, worek) nie używa się myszą, tylko klawiszem **E**.

## Świat

- **Czas** jest jeden dla wszystkich i płynie: domyślnie doba trwa 48 prawdziwych minut (`dayMinutes`), nowy świat
  zaczyna o 8:00. Godzinę widać na HUD, a niebo w grze jej odpowiada. Serwer zapisuje czas co minutę i przy
  zatrzymaniu.
- **Studnia** (w Valley kilka kroków od startu): „[E] Nabierz wody” napełnia bukłak albo wiadro (z
  [katalogiem z gry](#wszystkie-przedmioty-z-gry)), a bez nich daje porcję wody, co `wellSeconds` sekund.
- **Dni:** serwer liczy dni świata, kiedy działa; od nich zależy świeżość jedzenia, odrastanie i kalendarz.
- **Pory roku:** wiosna, lato, jesień i zima, każda po `daysPerSeason` dni (ustawienie `rp_inventory`, domyślnie 3),
  potem następny rok. Gra każdego gracza pokazuje porę świata (śnieg, jesienne liście, grzyby), a HUD np.
  „Jesień, dzień 2 · rok 1 · deszcz”. Pora roku zmienia też to, co daje [zbieranie](#zbieranie). Administracja
  przestawia ją komendą `/pora` (do pierwszego dnia najbliższej takiej pory).
- **Pogoda:** co dzień serwer losuje rodzaj dnia z tych, które gra ma dla tej pory (10 na porę), z jej
  prawdopodobieństwami i od tego roku, od którego gra je dopuszcza. Wynik jest zapisany, więc restart go nie zmienia,
  i taki sam u wszystkich. Bez `seasons.json` ([katalog z gry](#wszystkie-przedmioty-z-gry)) pory roku się zmieniają,
  ale każdy dzień jest tym pierwszym, bez deszczu.
- **Temperatura:** zależy od pory, rodzaju dnia i godziny; działa na postacie ([ubrania](#temperatura-i-ubrania)).
- **Nazwane miejsca:** na HUD widać „Okolica: …” (w Valley „Rozstaje” wokół startu).
- Miejsca są w ustawieniach `rp_world` dla każdej mapy osobno; Oxbow i Backwood nie mają jeszcze żadnych.

## Pieniądze

Gotówka to **monety w ekwipunku** (przedmiot `coin`): można je wyrzucić, dać albo wymienić jak wszystko inne.
Miejsca w Valley (kilka–kilkanaście metrów od startu, `E`):

- **Bank:** wpłata i wypłata, przelew na imię i nazwisko (także do kogoś, kogo nie ma na serwerze), ostatnie
  operacje, a dla członka frakcji **skarbiec**: wpłaca każdy, wypłaca tylko przywódca.
- **Kupiec** sprzedaje chleb (6), jabłka (3), porcje wody (2), drewno (8), pochodnie (4) i siekiery (15),
  a skupuje drewno (4), chleb (2), jabłka (1), pochodnie (1) i siekiery (6). Skupuje taniej, niż sprzedaje, więc
  obrotem z nim nie da się zarobić.

Okno zamyka się, gdy postać odejdzie (ponad 4,5 m) albo umrze. Serwer sprawdza to przy każdej prośbie.

**Księga pieniędzy.** Każda moneta, która powstaje (zestaw startowy, zapłata za pracę, sprzedaż kupcowi, `/daj`)
albo znika (zakup u kupca), trafia do tabeli `rp_ledger` **w tej samej transakcji**. Dlatego zawsze:

> gotówka we wszystkich pojemnikach (także na ziemi) + wszystkie konta w banku = suma księgi.

`/salda` sprawdza to na żywo, a co `auditMinutes` serwer sprawdza sam i zapisuje w logu różnicę, gdyby powstała.
Zasób, który tworzy albo niszczy monety, **musi** dopisać do transakcji
`exports.rp_inventory:ledgerStatement(rodzaj, ile, postać, opis)`, inaczej `/salda` to pokaże. Na świecie sprzed
tego etapu pierwsze uruchomienie wpisuje zastane monety jako „opening” (tylko raz).

## Handel

Dwie postacie stojące obok (do 4 m): `/handel numer` (numery pokazuje `/gracze`), druga `/handel tak` albo
`/handel nie`. Każda strona dodaje rzeczy ze swojego ekwipunku (także monety), potem obie klikają **Gotowe**,
a na końcu **Akceptuję wymianę**.

- **Każda zmiana oferty cofa zgody obu stron.** Przyciski liczą się tylko dla oferty, którą okno właśnie
  pokazywało, więc nie da się podmienić jej w ostatniej chwili.
- Wymiana to **jedna transakcja**: dzieje się cała albo wcale (np. gdy komuś zabrakłoby miejsca albo udźwigu,
  albo coś zostało w międzyczasie zjedzone).
- Gdy coś z oferty zniknie z ekwipunku, oferta się zmniejsza i trzeba potwierdzić od nowa.
- Odejście, śmierć, wyjście z serwera, `Esc` i `tradeSeconds` (5 min) kończą handel bez wymiany.
- Udane wymiany zapisuje tabela `rp_trades`.

## Frakcje

Straż (`straz`), Gildia Kupiecka (`kupcy`) i Bractwo Drwali (`drwale`), każda z trzema rangami
([`factions.lua`](../server/resources/rp_factions/factions.lua)). Postać należy najwyżej do jednej; najwyższa
ranga przewodzi. Pierwszego przywódcę ustawia administracja (`/ustawfrakcje numer straz`).

| Komenda | Kto | Co robi |
|---|---|---|
| `/frakcje`, `/frakcja` | każdy | lista frakcji; twoja ranga i członkowie w świecie |
| `/f tekst` | członek | czat frakcji (żywa postać, bez wyciszenia) |
| `/zapros numer` | przywódca | zaproszenie; ważne `inviteSeconds` (60 s) |
| `/dolacz`, `/opusc` | zaproszony, członek | |
| `/awansuj numer`, `/zdegraduj numer` | przywódca | tylko niższych od siebie, najwyżej do rangi pod swoją |
| `/wydal numer` | przywódca | usunięcie z frakcji |

Nick członka nad głową ma [kolor frakcji](#wygląd-i-nick). Członkostwo zostaje po restarcie. Zarządza się tylko postaciami, które są w świecie.

## Prace

Jedno zadanie naraz; pokazuje je HUD i `/praca`, a `/praca stop` porzuca. Po zadaniu tej samej pracy trzeba
poczekać `cooldownSeconds` (30 s), także po ponownym wejściu na serwer.

| Praca | Gdzie | Co trzeba zrobić | Zapłata |
|---|---|---|---|
| kurier | „Tablica kurierska” | zanieść paczkę do wskazanego miejsca w 3 minuty (`E` na miejscu) | 8 monet + 1 za każde 2 m od tablicy |
| posłaniec | „Herold” | obejść wszystkie miejsca w podanej kolejności w 5 minut | 20 monet + 1 za każde 3 m trasy |
| drwal | „Drwalnia” | zostać przy drwalni 15 s (w ręce siekiera) | 3 drewna (kupiec je skupuje) |
| warta (tylko Straż) | „Posterunek” | zostać przy posterunku 60 s (w ręce pochodnia) | 12 monet |

Odejście od pracy na czas ją przerywa, a śmierć przerywa każde zadanie. Czy gracz jest dość blisko miejsca,
sprawdza serwer. Gdy zapłata za paczkę się nie mieści, zadanie czeka na ponowne oddanie.

## Administracja

Administracja to konta w grupach **`moderator`** i **`admin`**. Pierwszego admina nadaje się w konsoli serwera:
`group Konto add admin`. Grupy dostają swoje [uprawnienia](lua.md#konta-uprawnienia-bany) przy pierwszym
uruchomieniu (potem zmienia je konsola albo `/uprawnienie`):

- **moderator:** panel, wyrzucanie, wyciszanie, bany do `modBanMinutes` (tydzień), teleport, leczenie, ogłoszenia,
  dziennik i salda;
- **admin:** wszystko (`rp.*`), także dłuższe i wieczne bany, bany kont spoza serwera, zdejmowanie banów, bany IP,
  przedmioty i pieniądze, frakcje, grupy i uprawnienia, punkt startu i czas.

**Nikt nie działa na kimś równym ani wyższym** (moderator nie ruszy moderatora ani admina). `F4` albo `/admin`
otwiera panel: lista graczy, teleport, leczenie, wyciszenie, wyrzucenie, ban i ostatnie wpisy dziennika. Panel
i komendy sprawdzają uprawnienia przy każdym użyciu. Każde działanie trafia do `rp_admin_log` i do logu serwera.

| Komenda | Robi |
|---|---|
| `/kick numer powód`, `/ban numer\|konto minuty powód` (0 = na zawsze), `/banip numer minuty powód` | wyrzuca, banuje |
| `/unban konto\|adres`, `/bany` | zdejmuje ban, pokazuje bany |
| `/mute numer minuty [powód]`, `/unmute numer` | wyciszenie (czat, `/me`, `/f` i reszta); zostaje po restarcie |
| `/tp numer`, `/tp x y z`, `/tphere numer`, `/pozycja` | teleport (tylko żywych) i twoje położenie |
| `/heal [numer]`, `/ozyw numer` | pełne zdrowie i potrzeby; przywrócenie martwej postaci |
| `/daj numer przedmiot ile`, `/ustawfrakcje numer frakcja\|brak [ranga]` | rzeczy i monety (w księdze); frakcja |
| `/przedmiot część nazwy` | nazwy przedmiotów dla `/daj` (z katalogiem jest ich ponad 600) |
| `/grupa konto dodaj\|usun grupa`, `/uprawnienie grupa [nazwa dodaj\|usun]` | grupy i uprawnienia |
| `/punktstartu` | nowe i odradzane postacie zaczynają tam, gdzie stoisz (na tej mapie, także po restarcie) |
| `/czas godzina [minuta]`, `/ogloszenie tekst` | czas świata; wiadomość do wszystkich |
| `/pora wiosna\|lato\|jesien\|zima` | przesuwa świat do pierwszego dnia tej pory roku (uprawnienie `admin.world`) |
| `/rozbierz` | usuwa najbliższy budynek w promieniu 20 m (uprawnienie `admin.buildings`) |
| `/dziennik`, `/salda` | ostatnie wpisy dziennika; sprawdzenie pieniędzy |

## Czat

`T` otwiera linię do pisania, **Enter** wysyła, **Esc** zamyka. Gdy linia jest otwarta, gra nie dostaje klawiszy ani
myszy.

| Komenda | Widzą | Jak wygląda |
|---|---|---|
| (zwykły tekst) | w promieniu `sayRange` (20 m) | `Jan Kowalski mówi: …` |
| `/k tekst` | `shoutRange` (60 m) | `Jan Kowalski krzyczy: …` |
| `/sz tekst` | `whisperRange` (3 m) | `Jan Kowalski szepcze: …` |
| `/me czynność` | `actionRange` (20 m) | `* Jan Kowalski …` |
| `/do opis` | `actionRange` | `* … (( Jan Kowalski ))` |
| `/b tekst` | `sayRange` | `(( Jan Kowalski: … ))` (poza postacią) |
| `/o tekst` | wszyscy | `(( OOC Jan Kowalski: … ))` |
| `/gracze` | tylko pytający | postacie w świecie i ich numery |
| `/wyglad` | tylko pytający | [balwierz](#wygląd-i-nick) |
| `/pomoc` | tylko pytający | lista komend |

Komendy frakcji, handlu, prac i administracji opisują ich rozdziały; `/pomoc` pokazuje też je. Czat jest tylko
dla graczy z postacią w świecie. Wiadomość ma najwyżej 200 znaków; więcej niż `floodMessages` (5)
w 5 sekund serwer nie przepuszcza.

**Własne komendy:** dowolny zasób woła `addCommandHandler("nazwa", funkcja)`. Czat przekazuje wszystko, co zaczyna się
od `/`, do [`executeCommand`](lua.md#wejście-do-świata-i-zasady-klienta), więc nowa komenda działa od razu.

## Zasoby

| Zasób | Robi | Ustawienia (`meta.xml`) |
|---|---|---|
| `rp` | gamemode: włącza pozostałe przez `<include>` | |
| `rp_policy` | [funkcje gry](lua.md#funkcje-gry) graczy i [ruch](#ruch) | `features` (domyślnie `sprint`), `movement`, `walkSpeed`, `sprintSpeed`, `riseSpeed`, `fallSpeed`, `kickAfter` |
| `rp_auth` | okno logowania i rejestracji; haseł skrypt nie widzi | |
| `rp_characters` | postacie, ich wygląd i nick, wejście do świata, zapis pozycji | `maxCharacters` (1–3), `saveSeconds` (5–600), `nametagRange` (cm), `startValley`, `startOxbow`, `startBackwood`; wygląd w `looks.lua` |
| `rp_ui` | HUD i [pasek pracy](#praca) | `title` |
| `rp_needs` | zdrowie, sytość, nawodnienie, [pogoda](#temperatura-i-ubrania), śmierć i odrodzenie | `hungerMinutes`, `thirstMinutes`, `starveMinutes`, `regenMinutes`, `respawnSeconds`, `saveSeconds`, `temperature`, `comfortLow`, `comfortHigh`, `coldPerProtection`, `heatPerProtection`, `severeDegrees`, `exposureMinutes` |
| `rp_inventory` | ekwipunek: miejsca na ciele, szybkie sloty, jedzenie, picie, porcje, psucie się, narzędzia, przekazywanie, rzeczy na ziemi i w ręce; [katalog z gry](#wszystkie-przedmioty-z-gry) | `slots`, `capacity` (kg), `giveRange` (cm), `maxPiles`, `daysPerSeason`, `spoilSeconds`, `starterKit` (`przedmiot:ile ...`), `starterClothes` (`przedmiot ...`) |
| `rp_combat` | [walka](#walka): cztery kierunki, [łuk](#łuk), broń w ręce, pancerz, blok, śmierć | `enabled`, `damage`, `swingMs`, `windupMs`, `strikeMs`, `overhead`, `thrust`, `targets`, `weaponWear`, `rideBonus`, `arrowSpeed`, `drawMs`, `drawMinMs`, `shotMs`, `arrowDamage`, `arrowBlock` |
| `rp_skills` | [umiejętności i technologie](#umiejętności-i-technologie), okno `K`, kupione schematy | `rate` |
| `rp_crafting` | [rzemiosło](#rzemiosło): receptury z gry, pod ręką i w warsztatach | `workshopsValley` (`rodzaj x y z; ...`, tak samo dla `Oxbow`, `Backwood`), `workshopRange`, `handRange` (cm), `maxBatch`, `locks` |
| `rp_gathering` | [zbieranie](#zbieranie) tego, co rośnie i leży w świecie gry | `season`, `pickSeconds`, `fellSeconds`, `mineSeconds`, `fellWear`, `mineWear`, `reach`, `moveAway` (cm) |
| `rp_hunting` | [zwierzyna i polowanie](#zwierzyna-i-polowanie): sarny, jelenie, dziki, zające, oprawianie nożem | `enabled`, `centre` (`x y`), `near`, `far` (cm), `does`, `bucks`, `boars`, `hares`, `wolves`, `healthScale`, `bite`, `biteMs`, `fear` (%), `respawnMinutes`, `carcassMinutes`, `skinSeconds`, `skinWear`, `reach`, `moveAway` (cm) |
| `rp_riding` | [koń](#koń): `/kon`, `/zsiadz`, jeździec na koniu, koń ginie od ciosu i strzały | `enabled`, `callRange` (cm), `healthScale`, `carcassMinutes`, `ridingSpeed` (cm/s) |
| `rp_building` | [budowanie](#budowanie): budynki gry, okno `B`, place budowy; nazwy i grupy w `names.lua` | `technology`, `farmingTechnology`, `maxPerPlayer`, `maxPerServer`, `partSeconds`, `hammerWear`, `techPerPart`, `spacing` (cm), `buildReach` (cm, 500), `inviteReach` (cm, 1000), `maxMembers` (8), `protectValley` (`x y promień; ...`, tak samo dla `Oxbow`, `Backwood`) |
| `rp_furniture` | [meble](#meble) gry: stawianie, skrzynie, łóżka, warsztaty; koszty w `costs.lua` | `technology`, `farmingTechnology`, `maxPerPlayer`, `maxPerServer`, `reach`, `spacing` (cm), `refund`, `chestCapacity` (kg) |
| `rp_farming` | [rolnictwo](#rolnictwo): pola gry, orka, siew, wzrost, zbiór | `maxSide`, `maxSquares`, `maxPerPlayer`, `maxPerServer`, `anyoneWorks`, `ploughSeconds`, `fertilizeSeconds`, `sowSeconds`, `harvestSeconds`, `workWear`, `seedsPerSquare`, `fertilizerPerSquare`, `fertilizerBonus`, `skillPerWork`, `techPerWork`, `workReach` (cm) |
| `rp_mapa` | [mapa serwera](mapy.md) z edytora map: budynki i meble gry, wycinka, start, miejsca, zakazy budowy, znaczniki; `/mapa` | `file`, `setStart` |
| `rp_world` | czas, [pory roku i pogoda](#świat), nazwane miejsca, studnia | `dayMinutes`, `startHour`, `wellSeconds`, `wellValley` (`x y z`), `placeValley` (`x y z promień nazwa`) i tak samo dla `Oxbow`, `Backwood` |
| `rp_factions` | frakcje i rangi | `inviteSeconds`; frakcje w `factions.lua` |
| `rp_economy` | bank, kupiec, handel, księga | `bankValley`, `shopValley` (`x y z`, tak samo dla `Oxbow`, `Backwood`), `tradeRange` (cm), `tradeSeconds`, `auditMinutes`; ceny w `shop.lua` |
| `rp_jobs` | prace (zużywają narzędzia: `woodWear`, `watchWear`) | `boardValley`, `heraldValley`, `woodyardValley`, `watchValley` (`x y z`), `stopsValley` (`x y z nazwa; ...`), `courierPay`, `courierSeconds`, `messengerPay`, `messengerSeconds`, `woodSeconds`, `woodYield`, `watchSeconds`, `watchPay`, `watchFaction`, `cooldownSeconds` |
| `rp_admin` | panel, kary, teleport, punkt startu, dziennik | `modBanMinutes` |
| `rp_chat` | czat i komendy | `sayRange`, `shoutRange`, `whisperRange`, `actionRange`, `floodMessages` |

Ustawienia zmienia się w `server.cfg` (`setting rp_policy.features sprint hud`) albo w konsoli (`set`). Zmiana
`saveSeconds` działa po `restart rp_characters`.

Domyślne miejsca banku, kupca i prac w Valley to punkty kilka–kilkanaście metrów od startu.

**Dla innych zasobów:** `exports.rp_characters:getCharacterName(gracz)` zwraca nazwisko postaci w świecie albo `false`
(`getCharacterId` jej numer w bazie, `findPlayer(numer)` gracza po numerze z `/gracze`, `keyOfName(nazwisko)`
nazwisko tak, jak porównuje je baza, `respawn(gracz)` przenosi postać na start mapy, `setStart(mapa, miejsce)`
zmienia start, `setNametagColor(gracz, "#rrggbb" | nil)` kolor nicku);
zdarzenie `rp:characterEntered` (`source` to gracz, argument to nazwisko) mówi, że postać weszła do świata.
`exports.rp_chat:notice(gracz, tekst [, "faction"|"admin"])` dopisuje linię na jego czacie, a
`exports.rp_chat:mayTalk(gracz, rodzaj, tekst)` pyta przed własnym czatem, czy wolno. Zdarzenie
`rp:chatMessage` (`source` gracz; rodzaj, tekst) można zawetować `cancelEvent(powód)`, tak działa wyciszenie,
a w `rp:help` zasób dopisuje swoje komendy do `/pomoc`. `exports.rp_ui:setPlace(gracz, nazwa)` ustawia
„Okolica: …” na HUD, `setTask(gracz, tekst)` zadanie pod nią, `startWork`/`endWork` [pasek pracy](#praca). `exports.rp_factions:getFaction(gracz)` daje
`{ key, name, rank, rankName, leader }` albo `false`. `exports.rp_economy:audit(gracz)` sprawdza pieniądze,
`exports.rp_economy:grant(gracz, ile, kto, opis)` dodaje monety (z wpisem do księgi). `exports.rp_inventory`:
`describeItems()`, `ledgerStatement(...)`, `changed(gracz)` (odśwież po zmianie rzeczy: okno i rękę),
`heldItem(gracz)` (przedmiot wzięty do ręki albo `false`),
`newPile(x, y, z, wymiar, przedmiot, ile)` i `pileDone(numer, ok)` (rzecz na ziemi robiona we własnej transakcji), `stackState(stos)`, `stackWorth(stos)` (0 = zepsute),
`showInHand(gracz, przedmiot_gry | false)` (na chwilę coś w ręce, np. narzędzie pracy).
`exports.rp_needs:heal(gracz)`, `revive(gracz)`; `exports.rp_world:setTime(godzina, minuta)`,
`getCalendar()` (`{ season, seasonName, day, year, worldDay, weather, rain }`), `setSeason("winter")`. Ekwipunek postaci to pojemnik
`rp:character:<numer z getCharacterId>`: inne zasoby dają i zabierają rzeczy przez `inventoryTransaction`.
`exports.rp_gathering:cover(nazwa, x, y, połowaX, połowaY, obrót)` chowa wszystko ze świata gry na tym prostokącie
(i nie da się tego zbierać), `uncover(nazwa)` przywraca to, czego nikt nie zebrał;
`exports.rp_building:demolishNear(gracz)` rozbiera najbliższy budynek, a `reserve(właściciel, obszary)` zakazuje budowy na kołach `{ x, y, radius }` i
prostokątach `{ x, y, hx, hy, yaw }` (zastępuje obszary tego właściciela).
`exports.rp_needs:mealStatement(gracz, { hunger, thirst })` daje instrukcję do tej transakcji, a po niej
`exports.rp_needs:ate(gracz, numer, posiłek)` nakarmi postać.

**Restart części w trakcie gry:** `restart rp_chat` (albo `rp_ui`, `rp_characters`) odtwarza okna i klawisze graczom,
którzy są w świecie; postać zostaje ta sama (przy `rp_characters`: ostatnio grana). Czat zaczyna się od nowa.

## Mały przykład: `welcome`

[`welcome`](../server/resources/welcome/main.lua) to najkrótszy gamemode: wpuszcza od razu i pokazuje jedno okno
(`F2`). Uruchom go przez `gamemode welcome` w `server.cfg` albo w konsoli serwera; zmiana w konsoli zatrzymuje też
zasoby, które włączył tylko `rp`. Zasób [`login`](../server/resources/login/main.lua) pokazuje same konta obok niego.
