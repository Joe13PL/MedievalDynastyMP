# MDMP: platforma multiplayer dla Medieval Dynasty

Nieoficjalny projekt: własny serwer dedykowany (bez gry i bez grafiki), launcher i klient w DLL.
Wbudowany co-op gry **nie jest używany**.

## Zasady

- Skrypty Lua (5.5) działają **tylko na serwerze**. Klient nie wykonuje żadnych skryptów.
- Interfejs to RmlUi: pliki (`.rml`, `.rcss`, obrazki, czcionki) gracz **pobiera z serwera**, a serwer decyduje,
  co i kiedy pokazać, i jakie dane dostaje dokument.
- Transport: ENet, zawsze szyfrowany (DTLS 1.2, [opis](docs/security.md)).

**Wersja 0.14.1-alpha.** Co dalej: [roadmapa](docs/roadmap-alpha.md). Dla twórców serwerów:
[przewodnik](docs/creators.md), [spis funkcji Lua](docs/lua-reference.md) i [edytor map](docs/mapy.md). Wydawanie wersji: [releasing.md](docs/releasing.md).

## Stan (2026-11-29)

| Element | Stan |
|---|---|
| Serwer dedykowany (gracze, przekazywanie pozycji) | działa w testach |
| Wejście na serwer (protokół 14) | decyduje gamemode: weto, zasady klienta, pliki, okna, wejście do świata; bez gamemode'u nikt nie wchodzi; czatu w rdzeniu nie ma. Całą drogę przechodzi bot w testach; w grze sprawdzone wejście, teleport i przełączanie HUD ([M4](docs/roadmap.md#m4-przebieg-wejścia-protokół-4-2026-11-26)) |
| Szyfrowanie połączeń, rozpoznawanie serwera po kluczu, limity | działa w testach, także przy 20% strat i z wrogimi datagramami; sprawdzone też w prawdziwej grze na jednym komputerze; **przez internet niesprawdzone** |
| Lua na serwerze | piaskownica z limitami, zasoby z zależnościami, gamemode, eksporty, ustawienia, własne zdarzenia i weta, `async`, JSON, pliki; sprawdzone w testach ([opis](docs/lua.md)). Funkcji dotyczących świata gry jeszcze nie ma |
| Konta, bany, uprawnienia, baza dla skryptów | SQLite albo [MariaDB](docs/database.md) (MySQL niesprawdzony); działają w testach na obu, także po zabiciu procesu w trakcie zapisu ([M14](docs/roadmap.md#m14-mariadb-2026-11-28)); logowanie w grze działa w gamemode'ie `rp` |
| Pobieranie plików UI przez ENet, cache z sumami SHA-256 | działa w testach |
| Sterowanie UI z serwera i zdarzenia od gracza | protokół działa w testach |
| Launcher (konsolowy) | start przez Steam i ładowanie DLL sprawdzone z prawdziwą grą |
| Launcher z oknem i aktualizacje | aktualizuje się sam z kanału, tylko wydaniami podpisanymi przez wydawcę ([releasing.md](docs/releasing.md)) |
| DLL w grze | łączy się, pobiera pliki, czyta struktury gry (UE 4.27), blokuje funkcje potrzebne w multiplayerze i rysuje okna serwera |
| Pozycja, kierunek i prędkość gracza z gry | sprawdzone w świecie gry (`Map_Persistent_Multi`, postać piesza); wierzchowiec **niesprawdzony** |
| Widoczni inni gracze | postać pojawia się, porusza i znika; wygląd, nick i przedmiot w ręce ustala serwer (sprawdzone z botem, [M13](docs/roadmap.md#m13-wygląd-innych-graczy-nicki-przedmiot-w-ręce-2026-11-28)). Bez skryptu, który je poda, wygląd to kopia lokalnego gracza |
| Animacje innych graczy | stanie, chód, bieg, sprint, tył; bez płynnych przejść, bez chodu w bok, kucania, jazdy i walki |
| Płynność ruchu (bot, ten sam komputer, 60 FPS) | nierówność kroku 3% (wcześniej 14–35% w dwóch pomiarach); **przez internet niesprawdzona** |
| Dwie prawdziwe gry naraz | **niesprawdzone** |
| Wpływ postaci innych graczy na zapisy gry | **niesprawdzony** (zapis z postacią w świecie i jego wczytanie) |
| Zapis i wczytywanie w multiplayerze | zablokowane **do zamknięcia gry**, także po utracie serwera; blokady są pilnowane i nakładane ponownie, gdy gra załaduje menu od nowa; przyciski usunięte z menu pod `Esc` (prawdziwy autozapis niesprawdzony) |
| Automatyczne wejście do świata po połączeniu | działa: nowa gra na mapie z `server.cfg` (Valley i Oxbow sprawdzone, Backwood nie), bez filmów z logo i intro (`--no-autojoin` wyłącza) |
| Okna RmlUi w DirectX 12, **poza grą** | działają w programie podglądu `mdmp_ui_preview` (także jako gracz prawdziwego serwera) i w testach: dane z serwera, kliknięcia i formularze (także Enter), polskie znaki, zmiana rozmiaru ([opis](docs/ui.md)) |
| Funkcje gry włączane przez serwer | dziewięć (HUD, bieg, ekwipunek, interakcja, budowanie, walka, pauza, NPC, zwierzęta) i lista błędów okien dla autora (`uierrors`), domyślnie wyłączone; wybór i zmiana mapy ze skryptu; większość sprawdzona w grze ([tabela M5](docs/roadmap.md#m5-katalog-funkcji-kolejki-klienta-wejście-do-świata-2026-11-26)) |
| Postać w świecie multiplayera | lokalne potrzeby, obrażenia i śmierć wyłączone (30 minut bez głodu); HUD gry i sprint włącza serwer, a teleport wykonuje przy wejściu do świata; zamrożenia ze skryptu jeszcze nie ma ([opis](docs/roadmap.md#s1-postać-bez-lokalnej-symulacji-2026-11-26)) |
| Utrata serwera i „Menu główne” | ciemne okno klienta i powrót gry do menu; żeby grać dalej, trzeba uruchomić grę od nowa ([S5](docs/roadmap.md#s5-powrót-do-menu-rzut-świata-na-ekran-wygląd-2026-11-26)) |
| Świat gry w multiplayerze | bez zapisu, zadań, samouczków i cheatów; reszta (ekwipunek, mapa, dziennik, interakcja, pauza, NPC, zwierzęta) wyłączona, dopóki serwer jej nie włączy; część blokad sprawdzona tylko przez wywołanie z kodu lub po skutku ([tabela](docs/roadmap.md#s2-blokady-świata-gry-2026-11-26)) |
| Okna serwera **w grze** | rysują się przy 60 klatkach, mysz i klawiatura (także polskie znaki i wklejanie), F10 chowa okna; sprawdzone na jednym komputerze, z generowaniem klatek XeFG włączonym i wyłączonym, po zmianie rozdzielczości i przez 30 minut ([opis](docs/ui.md#w-grze)) |
| Klawisze ze skryptów, blokada sterowania przy oknie | `bindKey` w Lua, Enter w formularzach, ruch i kamera trzymane przy oknie modalnym; sprawdzone w grze na jednym komputerze, **pad niesprawdzony** ([tabela M6](docs/roadmap.md#m6-okna-w-grze-klawisze-i-błędy-2026-11-26)) |
| Gamemode Roleplay (`rp`) | logowanie i rejestracja, postacie, powrót w zapisane miejsce także po restarcie serwera, HUD, czat z komendami RP; w testach i w grze na jednym komputerze ([opis](docs/gamemode.md), [tabela M7](docs/roadmap.md#m7-roleplay-część-1-2026-11-27)) |
| Ruch kontrolowany przez serwer | zbyt szybka postać jest cofana, limity i reakcja w Lua; w testach (także z opóźnieniami i stratami) i w grze: zwykły ruch bez korekt, speedhack i teleport cofane ([tabela M8](docs/roadmap.md#m8-ruch-kontrolowany-przez-serwer-2026-11-27)). Bez znajomości ścian; Cheat Engine i prawdziwy lag **niesprawdzone** |
| Zdrowie, głód, pragnienie, śmierć | po stronie serwera, w `rp` z paskami, oknem śmierci i odrodzeniem; w testach i w grze, także przy zmianie pamięci gry ([tabela M9](docs/roadmap.md#m9-potrzeby-śmierć-odrodzenie-2026-11-27)) |
| Przedmioty i ekwipunek | stosy w pojemnikach po stronie serwera, transakcje (wszystko albo nic, razem z SQL skryptu); w `rp` okno `I`, jedzenie, woda, przekazywanie; w testach także przy zabijaniu serwera, w grze z botem jako drugim graczem ([tabela M10](docs/roadmap.md#m10-przedmioty-transakcje-ekwipunek-2026-11-27)) |
| Frakcje, pieniądze, prace, administracja | w `rp`: bank, kupiec, handel z podwójnym potwierdzeniem, frakcje z rangami i skarbcem, prace, panel administracji; gotówka i bank zawsze zgodne z księgą (testy z botami, także losowe prośby); patrz [M12](docs/roadmap.md#m12-frakcje-prace-bank-sklepy-handel-administracja-2026-11-28) |
| Świat serwera | obiekty z użyciem pod `E`, strefy, wymiary, wspólny czas doby; o użyciu decyduje serwer (fałszywe i dalekie prośby odrzucane w testach); w `rp` studnia, rzeczy na ziemi, nazwane miejsca; w grze sprawdzone na jednym komputerze ([tabela M11](docs/roadmap.md#m11-świat-interakcje-strefy-wymiary-czas-2026-11-27)) |
| Odporność na złe dane | sześć [programów fuzzujących](tests/fuzz) z kontrolą pamięci; znalazły m.in. ucieczkę z piaskownicy SQL na MariaDB (poprawioną); patrz [M15](docs/roadmap.md#m15-odporność-obciążenie-paczki-2026-11-28) |
| Obciążenie | zmierzone botami na jednym komputerze do 400 graczy ([liczby i granice](docs/capacity.md)); **przez internet niezmierzone** |
| Paczki dla serwera, gracza i twórcy, [przewodnik](docs/creators.md), [definicje LuaLS](sdk/README.md), [kontrola wersji gry](docs/game-versions.md) | `tools\package.bat`; czysta paczka przechodzi kroki przewodnika z botem |
| Meble | w `rp`: łóżka (odradzanie), skrzynie, ogniska i warsztaty (rzemiosło), stoły, ławy i ozdoby z gry, w twoim domu albo na dworze; bez mebli na ścianach; w testach i w grze na jednym komputerze ([opis](docs/gamemode.md#meble)) |
| Zbieranie i budowanie | w `rp`: zebrane drzewa, kamienie i rośliny znikają u wszystkich; budynki gry stawiane jej duchem, budowane po części za materiały, widoczne u wszystkich; teren ocenia gra stawiającego; w testach i w grze na jednym komputerze ([plan](docs/plan-v2.md#budowanie-w-grze-gotowe)) |
| Synchronizacja czynności (praca, walka, siadanie), drzwi i reszty świata gry | brak |

Serwer alpha działa na Linuksie (Ubuntu 26.04) i bot połączył się z nim przez internet. Nie sprawdzono: gry prawdziwych
graczy przez internet, gry na dwóch komputerach i dużej liczby prawdziwych gier naraz.

## Budowanie

Potrzebne: Visual Studio 2022 Build Tools (C++ x64) z CMake i Ninja.

```
tools\build.bat
```

Skrypt kompiluje, uruchamia testy (na SQLite) i składa paczki. Gdy znajdzie MariaDB Connector/C (np. w instalacji
MariaDB), serwer umie też [MariaDB](docs/database.md):

- `dist\server\`: `mdmp_server.exe`, `server.cfg`, `resources\`; przy pierwszym starcie powstaje `identity\` (klucz serwera:
  zachowaj przy aktualizacji i nikomu nie udostępniaj `server.key`)
- `dist\client\`: `mdmp_launcher_gui.exe` (okno z listą serwerów, w stylu `kit`), `mdmp_launcher.exe` (w konsoli,
  uruchamia go też okno), `mdmp_client.dll`, `launcher_ui\`, `servers.txt`
- `dist\tools\`: `mdmp_ui_preview.exe`, podgląd okien serwera bez gry ([jak](docs/ui.md#podgląd-bez-gry)), i
  `mdmp_bot.exe`, gracz bez gry

**Paczki do rozdania** robi [`tools\package.bat`](tools/package.bat): buduje, testuje, instaluje do pustego folderu,
buduje też [serwer dla Linuksa](docs/linux.md) (Zig, [`tools\build_linux.bat`](tools/build_linux.bat)) i pakuje do
`release\` (`.zip` dla Windows, `.tar.gz` dla Linuksa) z sumami SHA-256. Z `dist\` niczego nie bierze, bo uruchamiane tam serwery i klienty
zostawiają klucze, dane i ustawienia.

**Fuzzing i obciążenie** (osobno od testów): `tools\fuzz.bat 3600` uruchamia wszystkie programy z
[`tests\fuzz`](tests/fuzz) naraz na godzinę (wyniki w `build-fuzz\`), a `python tools\load_run.py` mierzy serwer
z wieloma botami.

## Uruchamianie

Serwer (w folderze `dist\server`):

```
mdmp_server.exe
```

Konsola: `help`, `status`, `players`, `resources`, `start`, `stop`, `restart <zasób>`, `refresh`, `gamemode <nazwa>`,
`set <zasób.nazwa> <wartość>`, `kick`, `bans`, `ban`, `unban`, `group`, `grant`, `revoke`, `quit`.

Domyślny gamemode to [`rp` (Roleplay)](docs/gamemode.md): logowanie, postacie, HUD i czat. Mały przykład `welcome`:
`gamemode welcome` w `server.cfg` albo w konsoli. Pierwszy administrator (po zarejestrowaniu konta):
`grant admin admin.*`, potem `group <konto> add admin`. Dane serwera są w `data\` (kopiuj je przed aktualizacją).

Klient (w folderze `dist\client`):

```
mdmp_launcher.exe --server 127.0.0.1:7777 --name Gracz
```

Launcher pyta serwer o status, zapisuje `session.cfg` obok DLL, uruchamia grę przez Steam
(albo używa już działającej) i ładuje DLL. Nie zmienia plików w folderze gry. Żeby pominąć loga firm, na czas startu
dopisuje jedno ustawienie w `%LOCALAPPDATA%\Medieval_Dynasty\Saved\Config\WindowsNoEditor\Game.ini` i potem je usuwa. Log klienta: `%LOCALAPPDATA%\MDMP\client.log`.

Bot bez gry, do testów:

```
build\mdmp_bot.exe --server 127.0.0.1:7777 --name Bot --press hello
```

## Odczyt gry

[`client/game/unreal.cpp`](client/game/unreal.cpp) nie używa stałych adresów: tablicę nazw i obiektów rozpoznaje po zawartości,
a przesunięcia pól bierze z refleksji silnika. Droga do pozycji:
`GameEngine → GameViewport → World → OwningGameInstance → LocalPlayers[0] → PlayerController → Pawn → RootComponent`.

## Pokazywanie innych graczy

Wszystko, co dotyka gry, działa na jej wątku: [`game_thread.cpp`](client/game/game_thread.cpp) podstawia procedurę okna
`UnrealWindow` i wysyła do niej własny komunikat (kod gry nie jest modyfikowany). [`avatars.cpp`](client/game/avatars.cpp)
wywołuje funkcje gry przez `UObject::ProcessEvent` (pozycja 68 w tablicy wirtualnej, sprawdzana przed pierwszym
wywołaniem). Rozmiary parametrów są porównywane z refleksją gry; po wyjątku w wywołaniu dalsze są wyłączone.

Gracz to zwykłe `SkeletalMeshActor` (po jednym na część ciała), bez logiki, AI i kolizji, a rzecz w ręce to
`StaticMeshActor` przypięty do dłoni. Części ubrania i modele przedmiotów klient bierze z tabel samej gry
([`game_data.cpp`](client/game/game_data.cpp)). Animacje to pliki `ALS_N_*` z gry, osobne dla mężczyzn i kobiet
([`gait.h`](client/core/gait.h) wybiera je po prędkości i kierunku).

Bot do oglądania w grze (serwer testowy musi mieć duże `view_distance`, bo bot zaczyna w punkcie 0,0,0):

```
build\mdmp_bot.exe --server 127.0.0.1:7777 --name Bot --follow 1 --gaits 1 --radius 300 --seconds 600
```

## Narzędzia

Narzędzie deweloperskie, które robi to samo co odczyt w DLL, ale z zewnątrz (bez ładowania DLL, tylko odczyt):

```
python -I tools\ue_probe.py --watch 20
```

Potrzeby postaci i przełączniki wokół nich, czytane z działającej gry (tylko odczyt):

```
python -I tools\read_stats.py --watch 60 5
```

Dane przedmiotów i receptur z własnej kopii gry (do `gamedata/`, poza gitem):

```
python -I tools\export_data.py gamedata
```

Zasady multiplayera (blokady i ukryte przyciski) są wbudowane w DLL. Dopóki gra nie weszła do świata multiplayera,
wyładowanie DLL (także po utracie serwera) przywraca grze jej funkcje. Po wejściu do świata DLL **zostaje i pilnuje
blokad do zamknięcia gry**, żeby nic z tego świata nie trafiło do Twoich zapisów; żeby połączyć się ponownie, trzeba
uruchomić grę od nowa. Po utracie serwera gra sama wraca do menu głównego, a klient pokazuje okno z przyciskiem
zamknięcia gry. Jeśli blokady zapisu nie da się utrzymać, klient rozłącza się, a w świecie multiplayera pokazuje okno
z ostrzeżeniem.

Do badań służy osobna kompilacja `tools\build.bat research`: czyta plik `hooks.cfg` obok DLL (`watch`, `block`,
`hide`, `invoke`, `call`, `set`, `do` (rozkazy dla postaci, znacznik na ekranie); opis w [`game_rules.h`](client/game/game_rules.h)). **Nie dawaj jej graczom.**

DLL można wyładować bez zamykania gry zdarzeniem `Local\MDMP_Unload_<pid>`, tylko zanim gra wejdzie do świata.

## Dokumentacja

- [Przewodnik twórcy serwera](docs/creators.md) i [definicje LuaLS](sdk/README.md)
- [Instrukcja dla gracza](docs/players.md)
- [Ile serwer udźwignie](docs/capacity.md)
- [Wersje gry](docs/game-versions.md)
- [Plan prac](docs/roadmap.md)
- [Lua i interfejs](docs/lua.md)
- [Gamemode Roleplay](docs/gamemode.md)
- [Okna serwera (RmlUi) i podgląd](docs/ui.md)
- [Protokół](docs/protocol.md)
- [Bezpieczeństwo](docs/security.md)
- [Bazy danych: SQLite i MariaDB](docs/database.md)

## Biblioteki

W `third_party/`: ENet (zpl-c/enet 2.7.0, MIT, z jedną zmianą dla szyfrowania), Lua 5.5.1 (MIT), Mbed TLS 4.1.2 LTS
(Apache-2.0), SQLite 3.54.1 (domena publiczna), Argon2 20190702 (CC0 / Apache-2.0), RmlUi 6.3 (MIT) i FreeType 2.14.3
([licencja FreeType, FTL](third_party/freetype/docs/FTL.TXT)).

Wygląd okien `rp` to zasób [`rp_theme`](server/resources/rp_theme/meta.xml): zestaw „Kuźnia UI” oraz fonty
[Cinzel](server/resources/rp_theme/fonts/cinzel-OFL.txt) i [Alegreya](server/resources/rp_theme/fonts/alegreya-OFL.txt)
(SIL OFL 1.1, z github.com/google/fonts).

This software is based in part on the work of the FreeType Team (https://freetype.org).
Portions of this software are copyright © 2026 The FreeType Project (https://freetype.org). All rights reserved.
