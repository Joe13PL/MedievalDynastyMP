# MDMP: platforma multiplayer dla Medieval Dynasty

Nieoficjalny projekt: własny serwer dedykowany (bez gry i bez grafiki), launcher i klient w DLL.
Wbudowany co-op gry **nie jest używany**.

## Zasady

- Skrypty Lua (5.5) działają **tylko na serwerze**. Klient nie wykonuje żadnych skryptów.
- Interfejs to RmlUi: pliki (`.rml`, `.rcss`, obrazki, czcionki) gracz **pobiera z serwera**, a serwer decyduje,
  co i kiedy pokazać, i jakie dane dostaje dokument.
- Transport: ENet, zawsze szyfrowany (DTLS 1.2, [opis](docs/security.md)).

> **Projekt nie jest już rozwijany i jest otwarty (open source).** Każdy może go używać, zmieniać i wydawać własne
> wersje na zasadach [AGPL-3.0](LICENSE) z dopiskami z [NOTICE](NOTICE): zmiany w kodzie multiplayera trzeba
> udostępniać, gamemode'ów nie, a w każdej wersji musi zostać link do tego repozytorium:
> https://github.com/Joe13PL/MedievalDynastyMP. Kanału aktualizacji i listy serwerów nikt tu nie prowadzi: kto chce
> je mieć, stawia własne i przerabia launcher ([jak](docs/releasing.md)).

**Wersja 0.21.1-alpha** (protokół 24). Projekt jest w fazie alpha i nie jest związany z twórcami ani wydawcą gry.
Do grania potrzebna jest własna kopia Medieval Dynasty na Steamie w [sprawdzonej wersji](docs/game-versions.md);
repozytorium i paczki nie zawierają plików gry.

**Zacznij tutaj: [funkcje i jak z nich korzystać](docs/funkcje.md).**

## Pobieranie

Skompilowane paczki (klient i serwer dla Windows, serwer dla Linuksa, narzędzia) są na stronie **Releases**.
Instalacja: [gracz](docs/players.md), [serwer](docs/creators.md), [Linux](docs/linux.md).

## Co jest

- własny serwer dedykowany bez gry i grafiki, szyfrowane połączenia (DTLS 1.2), konta, bany, uprawnienia;
- SQLite albo MariaDB; skrypty Lua 5.5 wyłącznie po stronie serwera, okna RmlUi pobierane z serwera;
- gamemode Roleplay: postacie, potrzeby, walka (także z konia), ekwipunek, gospodarka, frakcje, prace,
  zbieranie, rzemiosło, budowanie, rolnictwo, polowanie, administracja;
- edytor map (obiekty na mapie gry albo własny teren) i kształtowanie własnego terenu w grze;
- launcher z listą serwerów; obsługuje podpisane aktualizacje i publiczną listę, gdy wydawca je postawi.

## Stan (2026-12-26)

- Testy automatyczne (23 zestawy, serwer i klient bez gry) przechodzą na Windows.
- W grze sprawdzane na jednym komputerze, z botem jako drugim graczem.
- **Niesprawdzone:** gra prawdziwych graczy przez internet, dwie prawdziwe gry naraz, rozgrywka na serwerze
  linuksowym, malowanie terenu gruntami gry.
- Braki i plany: [todo.md](docs/todo.md), [roadmapa](docs/roadmap-alpha.md).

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
