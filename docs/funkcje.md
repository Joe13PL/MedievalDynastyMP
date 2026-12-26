# MDMP: funkcje i jak z nich korzystać

**Projekt nie jest już rozwijany; kod jest otwarty** ([NOTICE](../NOTICE), [własne wydanie](releasing.md)).

Przegląd całości: od instalacji po pisanie własnych gamemode'ów. Szczegóły są w dokumentach, do których prowadzą linki.

## Co pobrać

Paczki są na stronie **Releases** repozytorium. Przy pobieraniu porównaj sumę SHA-256 z plikiem `SHA256SUMS.txt`.

| Paczka | Dla kogo | Co w środku |
|---|---|---|
| `…-client-windows.zip` | gracz | launcher z oknem i konsolowy, klient (`mdmp_client.dll`) |
| `…-server-windows.zip` | właściciel serwera | serwer, gamemode Roleplay, program listy serwerów, dokumentacja |
| `…-server-linux.tar.gz` | właściciel serwera | to samo dla Linuksa x86-64 (glibc 2.29 lub nowszy) |
| `…-tools-windows.zip` | twórca | edytor map, bot bez gry, podgląd okien |

Paczki serwera z GitHuba **nie zawierają treści gry** (katalogów przedmiotów, receptur, budynków, świata do
zbierania). Robi się je z własnej kopii gry: [gamemode.md](gamemode.md#wszystkie-przedmioty-z-gry). Bez nich serwer
działa, ale zna tylko kilka przedmiotów wpisanych w gamemode (chleb, jabłko, woda, drewno, pochodnia, siekiera,
monety), bez receptur, budynków i świata do zbierania z gry.

## Gracz

Potrzebna jest własna kopia **Medieval Dynasty na Steamie** w [sprawdzonej wersji](game-versions.md), Windows 10/11.

1. Zrób kopię zapisów (`%LOCALAPPDATA%\Medieval_Dynasty\Saved\SaveGames`).
2. Rozpakuj `client-windows` do zwykłego folderu (nie `Program Files`).
3. Zamknij grę i uruchom `mdmp_launcher_gui.exe`.
4. Wybierz serwer z listy albo wpisz adres w zakładce **Po adresie**, podaj nick, naciśnij **Graj**.
5. Załóż konto i postać w oknach serwera. Komendy pokazuje `/pomoc` na czacie.

Launcher nie zmienia plików gry. Windows może ostrzec przed niepodpisanym programem, a antywirus przed ładowaniem
DLL do gry. Pełna instrukcja, klawisze i zgłaszanie błędów: [players.md](players.md).

### Klawisze w gamemode'ie Roleplay

| Klawisz | Co robi |
|---|---|
| **T** | czat |
| **E** | użycie: zbieranie, warsztaty, skrzynie, łóżka, kupiec, bank, studnia |
| **I** | ekwipunek |
| **1–8** | szybkie sloty |
| **C** | rzemiosło pod ręką |
| **K** | umiejętności i technologie |
| **B** | budowanie, meble, pole |
| **Backspace** | przerwanie pracy |
| **LPM / PPM** | cios / blok (z łukiem: LPM napina) |
| **P** | pierwsza i trzecia osoba na koniu |
| **F4** | panel administracji (moderator i admin) |
| **F10** | awaryjne schowanie okien serwera |

### Komendy czatu

| Komenda | Co robi |
|---|---|
| `/me`, `/do` | czynność i opis otoczenia |
| `/k`, `/sz` | krzyk i szept |
| `/b`, `/o` | poza postacią: w pobliżu i do wszystkich |
| `/gracze` | kto jest w świecie, z numerami |
| `/wyglad` | zmiana wyglądu |
| `/siad`, `/gest nazwa` | siadanie i gesty |
| `/kon`, `/zsiadz` | przywołanie i dosiadanie konia, zsiadanie |
| `/pomoc` | wszystkie komendy, także frakcji, handlu i prac |

## Co jest w gamemode'ie Roleplay

| Obszar | Funkcje | Opis |
|---|---|---|
| Postacie | konta, do 3 postaci, kreator wyglądu, ubrania, zapis miejsca | [droga gracza](gamemode.md#droga-gracza) |
| Życie | zdrowie, głód, pragnienie, temperatura, śmierć i odrodzenie | [potrzeby](gamemode.md#potrzeby-i-śmierć) |
| Walka | broń biała w czterech kierunkach, blok, pancerz, łuk, walka z konia | [walka](gamemode.md#walka) |
| Konie | przywołanie, jazda z gry, miecz i łuk z siodła | [koń](gamemode.md#koń) |
| Przedmioty | ekwipunek, udźwig, plecak, szybkie sloty, handel z potwierdzeniem | [ekwipunek](gamemode.md#ekwipunek) |
| Gospodarka | gotówka, bank, kupiec, frakcje ze skarbcem, prace | [pieniądze](gamemode.md#pieniądze) |
| Praca | zbieranie, ścinanie, rzemiosło, umiejętności, rolnictwo, polowanie | [zbieranie](gamemode.md#zbieranie) |
| Budowanie | domy i warsztaty z gry, meble, domownicy | [budowanie](gamemode.md#budowanie) |
| Świat | wspólny czas i pory roku, strefy, wymiary, postacie serwera (NPC) | [świat](gamemode.md#świat) |
| Mapy | obiekty na mapie gry albo własny teren z edytora | [mapy](mapy.md) |
| Administracja | grupy, uprawnienia, bany, wyciszenia, teleport, dziennik | [administracja](gamemode.md#administracja) |

## Właściciel serwera

### Windows

Rozpakuj `server-windows` i uruchom `mdmp_server.exe` (albo `start_server.bat`). Gra ani karta graficzna nie są
potrzebne.

### Linux

```
tar xzf MDMP-*-server-linux.tar.gz
cd MDMP-server-linux
./start.sh
```

Usługa systemd i szczegóły: [linux.md](linux.md).

### Pierwsze ustawienia

- Pierwszy start tworzy `identity/` (klucz serwera) i `data/` (konta i świat). Zachowaj je przy aktualizacji.
- Ustawienia są w `server.cfg`: nazwa, port (**UDP**, domyślnie 7777), mapa, gamemode, liczba graczy.
- Publicznej listy serwerów oryginalny projekt nie prowadzi; własną stawia się według [releasing.md](releasing.md).
  Gracze mogą zawsze wpisać adres w launcherze.
- Pierwszy administrator: po rejestracji konta w grze wpisz w konsoli serwera `grant admin admin.*`, a potem
  `group <konto> add admin`.

### Konsola serwera

`help`, `status`, `players`, `resources`, `start` / `stop` / `restart <zasób>`, `refresh`, `gamemode <nazwa>`,
`set <zasób.nazwa> <wartość>`, `kick`, `ban`, `unban`, `bans`, `group`, `grant`, `revoke`, `quit`.

Więcej: [przewodnik twórcy serwera](creators.md), [bazy danych](database.md), [obciążenie](capacity.md),
[bezpieczeństwo](security.md).

## Mapy

Edytor map jest w paczce `tools-windows` (`edytor_map.bat`, potrzebny Python 3.9+ z `tkinter`).

- **Mapa gry:** obiekty, start, nazwane miejsca i zakazy budowy na Valley, Oxbow albo Backwood.
- **Mapa własna:** nowy teren z pędzlami, malowanym podłożem i wodą; widok 3D pod **F3**.
- **F5** eksportuje na serwer, a `/mapa wczytaj` w grze czyta eksport od nowa (nowy teren najlepiej włączyć
  restartem serwera).
- **W grze:** administrator kształtuje własny teren komendą `/teren` (strzałki: podnieś, obniż, wyrównaj, cofnij;
  PgUp/PgDn: promień; Home/End: siła). Malowanie gruntami gry (Insert, Delete) jest nowe i **niesprawdzone w grze**.

Opis: [mapy.md](mapy.md) i [mapy-duze.md](mapy-duze.md).

## Twórca gamemode'ów

- Skrypty **Lua 5.5 działają tylko na serwerze**. Klient nie wykonuje żadnych skryptów.
- Okna to [RmlUi](ui.md) (`.rml`, `.rcss`); gracz pobiera je z serwera.
- Zaczynasz od czterech plików w `resources/moj_tryb/`: [przewodnik](creators.md#3-własny-gamemode).
- Wszystkie funkcje i zdarzenia: [spis funkcji Lua](lua-reference.md), a jak działają: [lua.md](lua.md).
- Podpowiadanie w edytorze: [definicje LuaLS](../sdk/README.md).
- Bot bez gry (`mdmp_bot.exe`) i podgląd okien (`mdmp_ui_preview.exe`) pozwalają testować bez uruchamiania gry.

## Czego jeszcze nie ma

- gry przez internet z prawdziwymi graczami nie sprawdzono; dwóch prawdziwych gier naraz też nie;
- walki pięściami, wilków, łosi, żubrów i niedźwiedzi, rozmów z NPC, zadań, sadów i mebli na ścianach;
- pływania w wodzie własnej mapy;
- pełna lista braków: [todo.md](todo.md).
