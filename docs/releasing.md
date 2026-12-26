# Własne wydanie: kanał aktualizacji, lista serwerów, launcher

**Oryginalny projekt nie jest już rozwijany i nie prowadzi kanału aktualizacji ani listy serwerów.** Paczki z jego
ostatniego wydania się nie aktualizują i nie znają żadnej listy. Kto chce wydawać swoją wersję z aktualizacjami, musi
postawić to u siebie i przerobić launcher, tak jak niżej. Zasady licencji: [NOTICE](../NOTICE) (kod multiplayera
udostępniasz, gamemode'ów nie musisz, link do oryginalnego repozytorium zostaje).

Bez tych kroków też da się grać: rozdajesz paczkę klienta, a gracze wpisują adres serwera w launcherze (albo wpisujesz
go do `servers.txt` przed rozdaniem).

## Czego potrzeba

- Windows, Visual Studio 2022 Build Tools (C++ x64) z CMake i Ninja, Python 3;
- [Zig](https://ziglang.org/) do serwera dla Linuksa (`tools\build_linux.bat`);
- dla kanału: dowolny hosting plików przez HTTPS albo HTTP; dla listy: komputer z otwartym portem UDP.

## 1. Własny klucz podpisu (obowiązkowe dla aktualizacji)

W [`launcher/update_key.h`](../launcher/update_key.h) jest klucz publiczny autora oryginału. Launcher zbudowany z
niezmienionym plikiem **odrzuci Twoje aktualizacje**, więc najpierw zbuduj projekt (`tools\build.bat`) i zrób swój
klucz:

```
build\mdmp_update_tool.exe keygen C:\Users\TY\mdmp-podpis.key launcher\update_key.h
```

Plik prywatny trzymaj tylko u siebie i zrób jego kopię: kto go ma, może zainstalować Twoim graczom dowolny program,
a bez niego żaden rozdany launcher nie przyjmie następnej aktualizacji. Nowy `update_key.h` zatwierdź w repozytorium i
zbuduj jeszcze raz.

## 2. Ustawienia: `tools/release.local.cfg` (nie trafia do repozytorium)

```
key C:/Users/TY/mdmp-podpis.key
ssh uzytkownik@twoj-serwer                # dokąd wysyła publish_update.py (logowanie kluczem SSH)
remote /var/www/mdmp-update               # folder kanału na tym serwerze
update_url https://twoj-adres/            # skąd launchery biorą aktualizacje: do 4 linii, próbowane po kolei
server twoj-adres:7777 Nazwa serwera      # serwery na liście launchera (można kilka linii)
list twoj-adres:7782                      # opcjonalnie: publiczna lista serwerów (niżej)
```

`update_url`, `server` i `list` trafiają do paczki klienta (`aktualizacje.txt`, `servers.txt`, `lista.txt`), a `list`
także do `server.cfg` paczek serwera. Są częścią wydania, więc adresy można zmienić zwykłą aktualizacją. Bez
`update_url` launcher się nie aktualizuje.

## 3. Wydanie

1. Zatwierdź zmiany commitem (numer wydania to czas commita). Wersję pokazywaną graczom ustawia `kClientVersion` w
   [`shared/protocol.h`](../shared/protocol.h); przy zmianie protokołu aktualizuj razem serwer i klienta.
2. `tools\package.bat public` buduje, testuje i robi paczki w `release\` (bez treści gry).
3. `python tools\publish_update.py` podpisuje paczkę klienta i wysyła przez SSH; `latest.txt` podmienia na końcu. Na
   zwykłym hostingu: `python tools\publish_update.py --no-upload`, a potem skopiuj zawartość `release\feed\`
   (najpierw `files\`, na końcu `latest.txt`).
4. `build\mdmp_update_tool.exe check https://twoj-adres/` sprawdza kanał tak jak launcher.

Launcher nie wraca do starszych numerów: błąd poprawia się nowym wydaniem.

Jeśli wydajesz własną wersję, zmień też nazwę i opis tak, żeby nie udawała oryginału, i zostaw link do
https://github.com/Joe13PL/MedievalDynastyMP ([NOTICE](../NOTICE)).

## Kanał przez HTTPS na własnym serwerze Linux

Wystarczy dowolny serwer plików. Gdy go nie masz, w [`tools/feed/`](../tools/feed/) jest mały serwer jednego folderu
(`mdmp-feed.py`, usługa systemd i odnawianie certyfikatu Let's Encrypt na adres IP):

```
scp tools/feed/* TWOJ_SERWER:/tmp/mdmpfeed/
ssh TWOJ_SERWER "sh /tmp/mdmpfeed/install.sh TWOJ_ADRES_IP FOLDER_NA_PORCIE_80"
```

Folder na porcie 80 musi być już udostępniany z internetu (tam Let's Encrypt sprawdza adres), a port 443 otwarty.
Serwer plików czyta `/opt/mdmp-update` (patrz `mdmp-feed.service`).

## Lista serwerów

`mdmp_list` (w obu paczkach serwera) to osobny program: trzyma w pamięci serwery z `public 1`, sprawdza każdy
własnym zapytaniem i oddaje spis launcherom, szyfrowanym protokołem, na jednym porcie UDP. Pod Linuksem:

```
cp /opt/mdmp-server/linux/mdmp-list.service /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now mdmp-list
journalctl -u mdmp-list -n 5
```

Potem w `server.cfg` serwerów: `public 1` i `list TWOJ_ADRES:7782` z publicznym adresem (nie `127.0.0.1`), a ten sam
adres w `release.local.cfg`, żeby launchery o nim wiedziały. Limity: 8 serwerów z jednego adresu, 500 razem.

## Kopie zapasowe serwera

[`mdmp-backup.py`](../server/linux/mdmp-backup.py) kopiuje bazy SQLite na żywo razem z kluczem serwera i trzyma 14
ostatnich w `/var/backups/mdmp`. Włączenie codziennej kopii:

```
cp /opt/mdmp-server/linux/mdmp-backup.service /opt/mdmp-server/linux/mdmp-backup.timer /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now mdmp-backup.timer
```

Odtworzenie: zatrzymaj serwer i użyj `mdmp-backup.py --restore PLIK --state FOLDER_DANYCH`.
