# Przewodnik twórcy serwera

Od rozpakowanej paczki do własnego gamemode'u. **Wszystkie funkcje i zdarzenia:** [spis funkcji](lua-reference.md)
(z tym, co dają zasoby gamemode'u `rp`). Jak to działa: [dokumentacja Lua](lua.md), o oknach: [RmlUi](ui.md).

## Czego potrzeba

- Windows 10 albo 11, 64-bitowy, albo Linux x86-64 ([paczka `server-linux`](linux.md), uruchomiona na Ubuntu 26.04).
  Serwer nie potrzebuje gry ani karty graficznej.
- Do grania i oglądania w grze: Medieval Dynasty ze Steama w [sprawdzonej wersji](game-versions.md).
- Do pisania skryptów: dowolny edytor. Z [definicjami LuaLS](../sdk/README.md) podpowiada funkcje serwera.

Paczki: `server-windows` i `server-linux` (ten przewodnik), `client-windows` (dla graczy, z launcherem) i
`tools-windows` (bot i podgląd okien). Zanim rozdasz paczkę klienta, możesz wpisać swój serwer do jej `servers.txt`.

## 1. Uruchom serwer

W folderze paczki serwera:

```
mdmp_server.exe
```

(albo `start_server.bat`; pod Linuksem `./start.sh`, [szczegóły](linux.md))

Pierwszy start tworzy `identity\` (klucz serwera) i `data\` (konta i dane gry). **Przy aktualizacji zachowaj oba
foldery, a `server.key` trzymaj tylko u siebie:** po nim gracze rozpoznają Twój serwer. Konsola przyjmuje `help`,
a `status` pokazuje, czy serwer nadąża.

Domyślnie działa gamemode [`rp`](gamemode.md) (Roleplay). Ustawienia są w `server.cfg`, najważniejsze:

| Linia | Znaczenie |
|---|---|
| `name Mój serwer` | nazwa widoczna dla graczy |
| `port 7777` | port **UDP**; żeby grać przez internet, otwórz go w zaporze i na routerze (**przez internet niesprawdzone**) |
| `map valley` | `valley`, `oxbow` albo `backwood` |
| `max_players 100` | zanim podniesiesz, zobacz [ile serwer udźwignie](capacity.md) |
| `gamemode rp` | który gamemode działa; **bez gamemode'u nikt nie wchodzi** |
| `accounts data/core.db` | konta, hasła (tylko skróty), bany; `off` wyłącza |
| `setting zasób.nazwa wartość` | ustawienie zasobu zamiast tego z jego `meta.xml` |
| `public 1` | serwer widać na publicznej liście w launcherach (niżej); tak jest domyślnie, `public 0` go ukrywa |

**Publiczna lista serwerów.** Domyślnie (`public 1`) serwer co minutę mówi liście (linia `list adres:port`, w paczce wydawcy już
wpisana), że działa. Lista sama pyta go wtedy przez internet o nazwę i graczy i dopiero potem pokazuje go w zakładce
„Serwery” każdego launchera tej wersji. Widać więc Twój publiczny adres IP, port, nazwę i liczbę graczy. Port UDP
musi być otwarty z internetu, inaczej konsola pisze `[list] NOT listed: the list could not reach this server…`; gdy
się uda: `[list] on the public list as '…'`. Serwer, który przestanie się zgłaszać, znika z listy po ok. 3 minutach.
Adresy z sieci domowej (192.168…, 10…) nie trafiają na listę, a serwer z `bind 127.0.0.1` w ogóle się nie zgłasza.
Kto nie chce być na liście, wpisuje `public 0`: wtedy serwer znajdą tylko ci, którzy znają jego adres.

Pierwszy administrator w `rp`: po zarejestrowaniu konta w grze wpisz w konsoli serwera `grant admin admin.*`, a potem
`group <konto> add admin`.

Zamiast SQLite można użyć [MariaDB](database.md).

## 2. Dołącz

Gracz (paczka `client-windows`, [instrukcja dla gracza](#instrukcja-dla-gracza)) w `mdmp_launcher_gui.exe`
wpisuje adres w zakładce „Po adresie”, albo w konsoli:

```
mdmp_launcher.exe --server 127.0.0.1:7777 --name Ania
```

Bez gry możesz dołączyć **botem** z paczki `tools`: bierze pliki okien, wypisuje wszystko, co serwer mu pokazuje,
i potrafi klikać.

```
mdmp_bot.exe --server 127.0.0.1:7777 --name Bot --seconds 30
```

## 3. Własny gamemode

Zrób folder `resources\moj_tryb\` z czterema plikami. (Nazwa zasobu: `a-z 0-9 _ -`.)

`resources\moj_tryb\meta.xml`:

```xml
<meta type="gamemode" autostart="false">
    <script src="main.lua" />
    <file src="ui/powitanie.rml" />
    <file src="ui/powitanie.rcss" />
</meta>
```

`resources\moj_tryb\main.lua`:

```lua
local WINDOW = "ui/powitanie.rml"
local greetings = 0

-- gracz ma pliki okien: wpuszczamy go do świata
addEventHandler("onPlayerReady", function()
    setPlayerFeature(source, "sprint", true)      -- wszystko z gry jest wyłączone, dopóki tego nie włączysz
    if not isPlayerSpawned(source) then spawnPlayer(source) end
end)

addEventHandler("onPlayerSpawn", function()
    showUI(source, WINDOW, { data = { name = getPlayerName(source), greetings = greetings } })
end)

-- to, co przyjdzie z okna, jest zawsze niezaufane: sprawdzaj każdą wartość
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if file ~= WINDOW then return end
    if action == "hello" then
        greetings = greetings + 1
        local message = tostring(values.message or ""):sub(1, 100)
        outputServerLog(getPlayerName(source) .. " wita: " .. message)
        setUIData(source, WINDOW, { greetings = greetings })
    elseif action == "close" then
        hideUI(source, WINDOW)
    end
end)
```

`resources\moj_tryb\ui\powitanie.rml`:

```html
<rml>
<head>
    <title>Powitanie</title>
    <link type="text/rcss" href="powitanie.rcss" />
</head>
<body data-model="server">
    <div class="okno">
        <h1>Witaj, {{ name }}!</h1>
        <p>Pozdrowień na serwerze: {{ greetings }}</p>
        <input type="text" name="message" data-submit="hello" />
        <button data-action="hello">Przywitaj się</button>
        <button data-action="close">Zamknij</button>
    </div>
</body>
</rml>
```

`resources\moj_tryb\ui\powitanie.rcss`:

```css
body { font-size: 18dp; color: #e8dcc0; }
div, h1, p { display: block; }
.okno { width: 420dp; margin: 120dp auto; padding: 20dp; background-color: #1e1812ee; border: 2dp #8a6d3b; }
h1 { font-size: 26dp; margin-bottom: 12dp; }
input.text { display: block; width: 100%; padding: 6dp; margin-bottom: 10dp; background-color: #0f0c09; }
button { display: inline-block; padding: 8dp 16dp; margin-right: 8dp; background-color: #6b4f24; }
button:hover { background-color: #8a6d3b; }
```

W `server.cfg` zmień `gamemode rp` na `gamemode moj_tryb` i uruchom serwer ponownie (albo w konsoli: `refresh`,
a potem `gamemode moj_tryb`). Sprawdź botem, który „kliknie” `hello` w oknie:

```
mdmp_bot.exe --server 127.0.0.1:7777 --name Bot --press hello --seconds 10
```

Bot wypisze `UI show moj_tryb:ui/powitanie.rml`, a w konsoli serwera zobaczysz `Bot wita: hej z bota`.

## 4. Praca nad zasobem

- Po zmianie pliku: `restart moj_tryb` w konsoli. Gracze online pobiorą tylko zmienione pliki.
- Błędy skryptów są w konsoli serwera jako `[lua] ERROR zasób (...)`.
- **Okna bez gry:** `mdmp_ui_preview.exe` z paczki `tools` ([jak](ui.md#podgląd-bez-gry)).
- Błędy okien na ekranie: włącz graczowi funkcję `uierrors` ([błędy okien](ui.md#błędy-okien)).
- Podpowiedzi w edytorze: [`sdk\`](../sdk/README.md).

## 5. Zasady bezpieczeństwa dla skryptów

Serwer sprawdza to, co techniczne: szyfrowanie, hasła, limity, ruch. **Czy graczowi wolno, sprawdza Twój skrypt.**
Zmieniony klient może przysłać dowolną akcję z dowolnymi wartościami z okna, które mu pokazałeś, i dowolne naciśnięcie
klawisza.

- Każdą wartość z `onPlayerUIEvent` sprawdź: czy to liczba, w jakim zakresie, czy gracz ma do tego prawo.
- Przedmiot gracza wskazuj przez numer stosu **i** pojemnik, który należy do niego według Twojego skryptu
  ([przedmioty](lua.md#przedmioty-i-pojemniki)). Nigdy nie bierz nazwy pojemnika z okna.
- Do bazy tylko przez parametry `?` ([baza danych](lua.md#baza-danych)).
- Pieniądze i przedmioty zmieniaj jedną transakcją (`inventoryTransaction`, `dbBatch`).
- Tekst od gracza nie może być wzorcem w `string.find`, `match` ani `gsub`, ani trafić do `data-rml`.
- Instaluj tylko zasoby, którym ufasz: mogą banować, wyrzucać i zmieniać grupy.

Przykład, jak to wygląda w całym trybie: [`resources\rp_*`](../server/resources/rp_economy/main.lua). Więcej:
[bezpieczeństwo](security.md).

## 6. Kopie i aktualizacje

- Kopiuj `data\` i `identity\` przy **zatrzymanym** serwerze (albo bazę MariaDB jej narzędziami).
- Przy aktualizacji podmień `mdmp_server.exe` i pozostałe pliki paczki, zostaw `server.cfg`, `data\`, `identity\`
  i własne zasoby. Zmiany w tabelach zasobów robi `dbMigrate` (nowe kroki dopisuj na końcu).
- Klient i serwer muszą mówić tą samą wersją protokołu: inaczej gracz dostaje „this server uses protocol N”.

## Instrukcja dla gracza

Jest w paczce klienta jako `CZYTAJ.md`.

## Gdy coś nie działa

| Objaw | Sprawdź |
|---|---|
| „No answer from ...” w launcherze | czy serwer działa, adres, port UDP w zaporze i na routerze |
| „this server has no gamemode running” | linia `gamemode` w `server.cfg` i błędy przy starcie w konsoli |
| gracz nie widzi okna | czy plik jest w `meta.xml` jako `<file>`; błędy `[lua] ERROR` w konsoli |
| „This build of the game was not tested” | [wersje gry](game-versions.md) |
| „this is not the server this client knows” | serwer ma nowy klucz (inny `identity\`); gracz usuwa linię z `known_servers.txt` |
| postać jest cofana | limity ruchu: `rp_policy` (`walkSpeed`, `sprintSpeed`), [sprawdzanie ruchu](lua.md#sprawdzanie-ruchu) |
| serwer się wyłączył sam | raport awarii w `crashes\` obok baz (folder roboczy serwera): `crash-<czas>.txt`, na Windows też `.dmp` |

**Awarie serwera.** Gdy serwer się wysypie, zapisuje raport w folderze `crashes` w swoim folderze roboczym: tam, gdzie
`data\` (na Linuksie jako usługa: `/var/lib/mdmp/crashes`). Na Windows to `crash-<czas>.txt` (wyjątek i moduł) oraz
`crash-<czas>.dmp` (zrzut pamięci samego serwera, do otwarcia w Visual Studio z `mdmp_server.pdb` z tej samej
wersji). Na Linuksie to `crash-<czas>.txt` ze stosem wywołań; ten sam stos trafia do dziennika (`journalctl -u
mdmp-server`). Po ponownym starcie serwer mówi w konsoli, ile raportów leży w folderze. W zrzucie jest pamięć serwera,
w tym dane graczy, więc wysyłaj go tylko komuś zaufanemu.
