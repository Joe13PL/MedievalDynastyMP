# Gamemode Roleplay (`rp`)

Przykład całego trybu gry, domyślny w `server.cfg` (`gamemode rp`). Wszystkie jego zasady są w Lua
([`server/resources/`](../server/resources)); serwer w C++ o nich nie wie. Teraz jest logowanie, postacie,
powrót w to samo miejsce, HUD, czat, potrzeby i śmierć. Ekwipunek (także jedzenie i woda), praca, pieniądze
i administracja to kolejne etapy ([plan](roadmap.md)).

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
4. W świecie widać HUD (postać, liczba graczy), czat i [paski potrzeb](#potrzeby-i-śmierć).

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
**Jedzenia i wody jeszcze nie ma** (przyjdą z ekwipunkiem), więc na razie potrzeby wracają tylko przy odrodzeniu.
Czasy zmienia `setting rp_needs.hungerMinutes 240` itd.; 0 wyłącza.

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
| `rp_chat` | czat i komendy | `sayRange`, `shoutRange`, `whisperRange`, `actionRange`, `floodMessages` |

Ustawienia zmienia się w `server.cfg` (`setting rp_policy.features sprint hud`) albo w konsoli (`set`). Zmiana
`saveSeconds` działa po `restart rp_characters`.

**Dla innych zasobów:** `exports.rp_characters:getCharacterName(gracz)` zwraca nazwisko postaci w świecie albo `false`
(`getCharacterId` jej numer w bazie, a `respawn(gracz)` przenosi ją na start mapy);
zdarzenie `rp:characterEntered` (`source` to gracz, argument to nazwisko) mówi, że postać weszła do świata.

**Restart części w trakcie gry:** `restart rp_chat` (albo `rp_ui`, `rp_characters`) odtwarza okna i klawisze graczom,
którzy są w świecie; postać zostaje ta sama (przy `rp_characters`: ostatnio grana). Czat zaczyna się od nowa.

## Mały przykład: `welcome`

[`welcome`](../server/resources/welcome/main.lua) to najkrótszy gamemode: wpuszcza od razu i pokazuje jedno okno
(`F2`). Uruchom go przez `gamemode welcome` w `server.cfg` albo w konsoli serwera; zmiana w konsoli zatrzymuje też
zasoby, które włączył tylko `rp`. Zasób [`login`](../server/resources/login/main.lua) pokazuje same konta obok niego.
