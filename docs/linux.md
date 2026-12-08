# Serwer pod Linuksem

Paczka `server-linux` to ten sam serwer i te same skrypty co na Windows, zbudowane na Windows kompilatorem Zig
(`tools\build_linux.bat`) dla **x86-64** i **glibc 2.29 lub nowszej** (np. Ubuntu 20.04, Debian 11 i nowsze). Poza
podstawowymi bibliotekami systemu niczego nie potrzebuje.

> **Stan:** uruchomiony na Ubuntu 26.04 (VPS, 2026-11-29): wystartował z całym gamemode'em, bot połączył się przez
> internet, pobrał pliki i dostał okno logowania. Testy automatyczne działają na Windows (na Linuksie tylko `test_database`, [z MariaDB](database.md#testy-na-mariadb)), a rozgrywki prawdziwych
> graczy na serwerze linuksowym jeszcze nie sprawdzono.

**Bazy:** domyślnie SQLite, jak na Windows. [MariaDB](database.md) działa także tutaj: serwer używa wtedy systemowej
biblioteki `libmariadb.so.3` (Debian, Ubuntu: `sudo apt install libmariadb3`; jest razem z pakietem `mariadb-server`).
Paczka jej nie zawiera, a bez niej serwer startuje normalnie z SQLite; dopiero `database_server` jej wymaga i bez niej
serwer nie wystartuje, mówiąc, co doinstalować.

## Uruchomienie

```
tar xzf MDMP-*-server-linux.tar.gz
cd MDMP-server-linux
./start.sh
```

Pierwszy start tworzy `identity/` (klucz serwera) i `data/` (konta i dane gry): zachowaj je przy aktualizacji,
a `identity/server.key` trzymaj tylko u siebie. Ustawienia są w `server.cfg` ([przewodnik](creators.md)). Gracze
łączą się po **UDP** na port z `server.cfg` (domyślnie 7777), więc otwórz go w zaporze, np. `sudo ufw allow 7777/udp`.

## Jako usługa (systemd)

Bez konsoli serwer uruchamia się z `--no-console`. Przykład `/etc/systemd/system/mdmp.service` (użytkownik `mdmp`,
folder `/opt/mdmp`):

```
[Unit]
Description=Medieval Dynasty Multiplayer
After=network-online.target

[Service]
User=mdmp
WorkingDirectory=/opt/mdmp
ExecStart=/opt/mdmp/mdmp_server --config server.cfg --no-console
Restart=on-failure

[Install]
WantedBy=multi-user.target
```

Potem `sudo systemctl enable --now mdmp`, a log: `journalctl -u mdmp -f`.

## Przedmioty i receptury z gry

**Paczka `-z-danymi-gry` ma je już w `data/`**: nic nie trzeba robić. Bez nich (paczka publiczna): katalogi
(przedmioty, receptury, świat, umiejętności, budynki i pory roku) robi się z danych czytanych z **działającej gry**,
więc pierwszy krok jest na Windows ([jak](gamemode.md#wszystkie-przedmioty-z-gry)). Potem albo skopiuj na serwer
foldery `data/rp_inventory/`, `data/rp_crafting/`, `data/rp_gathering/`, `data/rp_skills/`, `data/rp_building/` i plik
`data/rp_world/seasons.json`, albo skopiuj `gamedata/` i uruchom na Linuksie:

```
python3 -I tools/make_items.py gamedata .
```
