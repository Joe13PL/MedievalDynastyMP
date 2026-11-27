# Gamemode Roleplay (`rp`)

Przykład całego trybu gry, domyślny w `server.cfg` (`gamemode rp`). Wszystkie jego zasady są w Lua
([`server/resources/`](../server/resources)); serwer w C++ o nich nie wie. Teraz jest logowanie, postacie,
powrót w to samo miejsce, HUD, czat, potrzeby i śmierć, ekwipunek, rzeczy na ziemi, studnia, nazwane miejsca
i wspólny czas. Praca, bank, sklepy i administracja to kolejne etapy ([plan](roadmap.md)).

**Wymaga kont** (`accounts` w `server.cfg` nie może być `off`). Postacie są w bazie skryptów (`data/game.db`),
konta w osobnej bazie serwera (`data/core.db`). Obie warto kopiować.

## Droga gracza

1. Gracz łączy się i, jeszcze w menu głównym gry, dostaje okno logowania. **Enter** loguje, „Załóż konto” rejestruje
   (nazwa 3–24 znaki bez polskich liter, hasło co najmniej `password_min_length`).
2. Po zalogowaniu wybiera jedną ze swoich postaci (najwyżej 3, ostatnio grana na górze) albo tworzy nową: imię
   i nazwisko po 2–16 liter, także polskich. Wielkość liter jest poprawiana, a nazwiska różniące się tylko nią to to samo
   nazwisko.
3. Postać wchodzi do świata tam, gdzie była ostatnio, a nowa (albo ostatnio widziana na innej mapie niż mapa serwera)
   w miejscu startu mapy (`startValley`, `startOxbow`, `startBackwood`; dla Valley to start nowej gry, dla pozostałych
   puste, więc decyduje gra).
4. W świecie widać HUD (postać, liczba graczy, godzina, okolica), czat, [paski potrzeb](#potrzeby-i-śmierć)
   i znaczniki [miejsc](#świat).

Pozycja jest zapisywana co `saveSeconds` sekund, gdy gracz wychodzi (także przez „Menu główne” w grze) i gdy serwer
się zatrzymuje. Po awarii serwera ginie najwyżej ostatnie kilkanaście sekund drogi. Zapisywane jest tylko to, co
serwer przyjął.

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
Sytość i nawodnienie wracają z jedzeniem i wodą z [ekwipunku](#ekwipunek). Na razie jedzenie i wodę dostaje się
tylko w zestawie startowym (i od innych graczy); studnie, sklepy i prace to M11–M12. Czasy zmienia `setting rp_needs.hungerMinutes 240` itd.; 0 wyłącza.

## Ekwipunek

`I` otwiera okno z tym, co postać niesie, jego wagą i liczbą miejsc (domyślnie 20 miejsc i 30 kg); **Esc** zamyka.
Po zaznaczeniu rzeczy:

- **Użyj** (jedzenie i woda): znika jedna sztuka, a rosną sytość lub nawodnienie. Chleb +25 sytości, jabłko +8
  i +7 nawodnienia, porcja wody +35 nawodnienia.
- **Daj:** komuś, kto stoi w odległości do 3 m, wybraną liczbę sztuk. Oboje dostają wiadomość na czacie. Odbiorca
  musi mieć miejsce i udźwignąć rzeczy.
- **Wyrzuć na ziemię:** wybrana liczba sztuk leży tam, gdzie stoi postać, ze znacznikiem. Każdy, kto podejdzie,
  podnosi je klawiszem `E` (całą stertę naraz). Gdy po jedno sięgnie dwóch jednocześnie, dostaje je jeden.

Każda nowa postać dostaje raz zestaw startowy: 3 chleby, 2 jabłka, 3 porcje wody i 20 monet. Rzeczy zostają przy
postaci po śmierci i po restarcie serwera, a rzeczy na ziemi leżą dalej po restarcie. Martwa postać nic z nimi nie
robi i nic nie dostaje.

O wszystkim decyduje serwer ([przedmioty](lua.md#przedmioty-i-pojemniki)): okno tylko prosi. Posiłek zapisuje się
w tej samej transakcji, która zabiera jedzenie, więc zabicie serwera w złej chwili nie zje chleba bez sytości.
Sterta to osobny pojemnik zapisany w tej samej transakcji, która zabiera rzeczy z postaci.

## Świat

- **Czas** jest jeden dla wszystkich i płynie: domyślnie doba trwa 48 prawdziwych minut (`dayMinutes`), nowy świat
  zaczyna o 8:00. Godzinę widać na HUD, a niebo w grze jej odpowiada. Serwer zapisuje czas co minutę i przy
  zatrzymaniu.
- **Studnia** (w Valley kilka kroków od startu): „[E] Nabierz wody” daje porcję wody, co `wellSeconds` sekund, jeśli
  postać ma miejsce i ją udźwignie.
- **Nazwane miejsca:** na HUD widać „Okolica: …” (w Valley „Rozstaje” wokół startu).
- Miejsca są w ustawieniach `rp_world` dla każdej mapy osobno; Oxbow i Backwood nie mają jeszcze żadnych.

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
| `/pomoc` | tylko pytający | lista komend |

Czat jest tylko dla graczy z postacią w świecie. Wiadomość ma najwyżej 200 znaków; więcej niż `floodMessages` (5)
w 5 sekund serwer nie przepuszcza.

**Własne komendy:** dowolny zasób woła `addCommandHandler("nazwa", funkcja)`. Czat przekazuje wszystko, co zaczyna się
od `/`, do [`executeCommand`](lua.md#wejście-do-świata-i-zasady-klienta), więc nowa komenda działa od razu.

## Zasoby

| Zasób | Robi | Ustawienia (`meta.xml`) |
|---|---|---|
| `rp` | gamemode: włącza pozostałe przez `<include>` | |
| `rp_policy` | [funkcje gry](lua.md#funkcje-gry) graczy i [ruch](#ruch) | `features` (domyślnie `sprint`), `movement`, `walkSpeed`, `sprintSpeed`, `riseSpeed`, `fallSpeed`, `kickAfter` |
| `rp_auth` | okno logowania i rejestracji; haseł skrypt nie widzi | |
| `rp_characters` | postacie, wejście do świata, zapis pozycji | `maxCharacters` (1–3), `saveSeconds` (5–600), `startValley`, `startOxbow`, `startBackwood` |
| `rp_ui` | HUD | `title` |
| `rp_needs` | zdrowie, sytość, nawodnienie, śmierć i odrodzenie | `hungerMinutes`, `thirstMinutes`, `starveMinutes`, `regenMinutes`, `respawnSeconds`, `saveSeconds` |
| `rp_inventory` | ekwipunek: jedzenie, woda, przekazywanie, rzeczy na ziemi | `slots`, `capacity` (kg), `giveRange` (cm), `maxPiles`, `starterKit` (`przedmiot:ile ...`) |
| `rp_world` | czas, nazwane miejsca, studnia | `dayMinutes`, `startHour`, `wellSeconds`, `wellValley` (`x y z`), `placeValley` (`x y z promień nazwa`) i tak samo dla `Oxbow`, `Backwood` |
| `rp_chat` | czat i komendy | `sayRange`, `shoutRange`, `whisperRange`, `actionRange`, `floodMessages` |

Ustawienia zmienia się w `server.cfg` (`setting rp_policy.features sprint hud`) albo w konsoli (`set`). Zmiana
`saveSeconds` działa po `restart rp_characters`.

**Dla innych zasobów:** `exports.rp_characters:getCharacterName(gracz)` zwraca nazwisko postaci w świecie albo `false`
(`getCharacterId` jej numer w bazie, a `respawn(gracz)` przenosi ją na start mapy);
zdarzenie `rp:characterEntered` (`source` to gracz, argument to nazwisko) mówi, że postać weszła do świata.
`exports.rp_chat:notice(gracz, tekst)` dopisuje linię na jego czacie, a `exports.rp_ui:setPlace(gracz, nazwa)`
ustawia „Okolica: …” na HUD. Ekwipunek postaci to pojemnik
`rp:character:<numer z getCharacterId>`: inne zasoby dają i zabierają rzeczy przez `inventoryTransaction`.
`exports.rp_needs:mealStatement(gracz, { hunger, thirst })` daje instrukcję do tej transakcji, a po niej
`exports.rp_needs:ate(gracz, numer, posiłek)` nakarmi postać.

**Restart części w trakcie gry:** `restart rp_chat` (albo `rp_ui`, `rp_characters`) odtwarza okna i klawisze graczom,
którzy są w świecie; postać zostaje ta sama (przy `rp_characters`: ostatnio grana). Czat zaczyna się od nowa.

## Mały przykład: `welcome`

[`welcome`](../server/resources/welcome/main.lua) to najkrótszy gamemode: wpuszcza od razu i pokazuje jedno okno
(`F2`). Uruchom go przez `gamemode welcome` w `server.cfg` albo w konsoli serwera; zmiana w konsoli zatrzymuje też
zasoby, które włączył tylko `rp`. Zasób [`login`](../server/resources/login/main.lua) pokazuje same konta obok niego.
