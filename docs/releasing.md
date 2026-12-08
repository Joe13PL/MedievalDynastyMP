# Wydawanie wersji (dla wydawcy)

Gracze dostają paczkę klienta raz; potem launcher aktualizuje się sam z **kanału aktualizacji** (zwykłe pliki po HTTPS
albo HTTP).
Każde wydanie jest **podpisane** (ECDSA P-256); launcher ma wbudowany klucz publiczny
([`launcher/update_key.h`](../launcher/update_key.h)) i przyjmuje tylko wydania nim podpisane i nie starsze niż
zainstalowane. Dzięki temu przejęty serwer plików albo ktoś w sieci po drodze nie podsunie graczom własnego programu.

## Klucz do podpisywania

Powstaje raz (`mdmp_update_tool keygen PLIK launcher/update_key.h`). Prywatny plik:

- **zrób jego kopię w bezpiecznym miejscu** (np. pendrive). Bez niego żaden zainstalowany launcher nie przyjmie już
  aktualizacji i gracze musieliby pobrać paczkę od nowa;
- **nikomu go nie dawaj** i nie wrzucaj na VPS ani do repozytorium: kto go ma, może zainstalować graczom dowolny
  program.

## Ustawienia: `tools/release.local.cfg` (nie trafia do repozytorium)

```
key C:/Users/TY/.mdmp/update-signing.key
ssh g3mp                                  # alias z ~/.ssh/config (logowanie kluczem)
remote /opt/mdmp-update                   # folder kanału na serwerze plików
update_url https://ADRES/                 # skąd launchery biorą aktualizacje: do 4 linii, próbowane po kolei
update_url http://ADRES:PORT/mdmp/        # (najpierw HTTPS, potem zwykłe HTTP jako zapas)
server ADRES:PORT Nazwa                   # serwery na liście launchera (można kilka linii)
list ADRES:PORT                           # publiczna lista serwerów (mdmp_list, niżej)
```

`update_url`, `server` i `list` trafiają do paczki klienta (`aktualizacje.txt`, `servers.txt`, `lista.txt`). Są też
częścią wydania, więc adres kanału i listy można zmienić zwykłą aktualizacją. `list` trafia też do `server.cfg` paczek
serwera. Serwer jest na liście domyślnie (`public 1`); właściciel może go z niej zdjąć linią `public 0`.

## Nowa wersja

1. Zmiany zatwierdź commitem (numer wydania to czas commita, rośnie sam). Przy zmianie protokołu zaktualizuj razem
   serwer i klienta; wersję pokazywaną graczom ustawia `kClientVersion` w `shared/protocol.h`.
2. `tools\package.bat` — buduje, testuje i robi paczki w `release\`.
3. Serwer na VPS (jeśli się zmienił): wgraj nową paczkę `server-linux` i zrestartuj usługę ([niżej](#vps)).
4. `python tools\publish_update.py` — podpisuje paczkę klienta i wysyła na kanał; `latest.txt` podmienia na końcu, więc
   gracz nigdy nie dostanie pół wydania.
5. `build\mdmp_update_tool.exe check https://ADRES/ http://ADRES:PORT/mdmp/` — pyta każdy adres kanału tak jak
   launcher (WinHTTP, certyfikat sprawdza Windows) i sprawdza podpis wydania.

**Cofnięcie błędnego wydania:** launcher nie wraca do starszych numerów, więc cofnij zmianę nowym commitem
(`git revert`) i wydaj go jak zwykle.

## VPS

| Co | Gdzie |
|---|---|
| serwer gry | program i ustawienia w `/opt/mdmp-server` (`server.cfg`), usługa `mdmp-server` (UDP 7778), log `journalctl -u mdmp-server -f` |
| bazy, klucz serwera, katalogi | `/var/lib/mdmp` (`data/`, `identity/`; usługa ma własnego, tymczasowego użytkownika) |
| kanał aktualizacji | `/opt/mdmp-update`: **HTTPS** na TCP 443 (usługa `mdmp-feed`, [niżej](#kanał-przez-https)) i zwykłe HTTP jako `/mdmp/` przez istniejący serwer plików na TCP 7780 (dowiązanie w jego folderze) |
| publiczna lista serwerów | `/opt/mdmp-server/mdmp_list`, usługa `mdmp-list` (UDP 7782), klucz w `/var/lib/mdmp-list`, log `journalctl -u mdmp-list -f` |

Polecenie w konsoli serwera (odpowiedź widać w logu):

```
ssh g3mp "echo status > /run/mdmp-server.console"
```

**Pierwszy administrator:** zarejestruj konto w grze, a potem `group <konto> add admin` w konsoli serwera.

**Aktualizacja serwera:** wgraj paczkę `server-linux-z-danymi-gry`, `systemctl stop mdmp-server`, rozpakuj ją na
`/opt/mdmp-server` (zachowaj swój `server.cfg`), `systemctl start mdmp-server`. Katalogi z paczki kopiują się do
`/var/lib/mdmp/data/` przy starcie; bazy zostają.

### Lista serwerów

`mdmp_list` (w obu paczkach serwera) to osobny program: trzyma w pamięci serwery z `public 1`, sprawdza każdy
własnym zapytaniem i oddaje spis launcherom. Wszystko idzie tym samym szyfrowanym protokołem co gra, na jednym porcie
UDP. Restart nic nie psuje: serwery zgłaszają się co minutę, więc lista sama się odbudowuje. Włączenie na VPS (po
wgraniu paczki na `/opt/mdmp-server`):

```
cp /opt/mdmp-server/linux/mdmp-list.service /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now mdmp-list
journalctl -u mdmp-list -n 5
```

W `server.cfg` serwera alpha: `public 1` i `list ADRES:7782` z publicznym adresem VPS, nie `127.0.0.1` (lista nie
pokazuje adresów lokalnych). Limity: 8 serwerów z jednego adresu, 500 razem.

### Kanał przez HTTPS

Wydania są podpisane, więc HTTPS nie chroni instalacji, tylko prywatność (kto i kiedy się aktualizuje) i pomaga w
sieciach, które przepuszczają tylko HTTPS. Pliki z [`tools/feed/`](../tools/feed/):

- `mdmp-feed.py`: serwer plików jednego folderu, tylko do odczytu (bez spisów folderów, bez adresów w logu, najwyżej 64
  połączenia naraz); odnowiony certyfikat bierze przy następnym połączeniu, bez restartu;
- `mdmp-feed.service` (TCP 443, osobny użytkownik `mdmp-feed`), `mdmp-feed-renew.timer` (dwa razy dziennie
  `acme.sh --cron`);
- `install.sh ADRES FOLDER_NA_PORCIE_80`: instaluje `acme.sh`, bierze certyfikat **Let's Encrypt na sam adres IP**
  (VPS nie ma domeny; taki certyfikat jest krótki, ok. 6 dni, i odnawia się po 3 dniach) i włącza usługi. Let's
  Encrypt sprawdza adres przez port 80, więc podaje się folder, który na nim już jest udostępniany (na VPS
  `/opt/g3mp-update`; `acme.sh` kładzie tam na chwilę `.well-known/acme-challenge/`).

```
scp tools/feed/* g3mp:/tmp/mdmpfeed/
ssh g3mp "sh /tmp/mdmpfeed/install.sh 31.220.91.214 /opt/g3mp-update"
```

Stan na 2026-12-08: usługa działa na VPS, a certyfikat jest wydany (Windows mu ufa: Let's Encrypt YE1, ISRG Root
X1/X2). **Port TCP 443 trzeba jeszcze otworzyć w panelu dostawcy**; do tego czasu `update_url https://...` w
`release.local.cfg` tylko opóźniałby sprawdzanie aktualizacji (launcher czekałby na HTTPS ok. 9 s i wtedy brał HTTP).
Odnowienie sprawdza `acme.sh --home /var/lib/mdmp-feed/acme --list`, a jego log `journalctl -u mdmp-feed-renew`.
Gdyby certyfikat wygasł, launchery z drugą linią `http://...` dalej się aktualizują.

### Kopie zapasowe

[`mdmp-backup.py`](../server/linux/mdmp-backup.py) (w paczce `server-linux` w `linux/`) kopiuje bazy SQLite mechanizmem
kopii „na żywo” (serwer działa dalej) razem z kluczem serwera, sprawdza każdą kopię i trzyma 14 ostatnich w
`/var/backups/mdmp` (dostęp tylko dla roota, bo w środku jest klucz). Włączenie codziennej kopii (ok. 4:15):

```
cp /opt/mdmp-server/linux/mdmp-backup.service /opt/mdmp-server/linux/mdmp-backup.timer /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now mdmp-backup.timer && systemctl start mdmp-backup.service
journalctl -u mdmp-backup -n 3
```

Sprawdzenie najnowszej: `python3 /opt/mdmp-server/linux/mdmp-backup.py --to /var/backups/mdmp --check`.

Odtworzenie: `systemctl stop mdmp-server`, przenieś `/var/lib/private/mdmp` na bok, potem
`python3 /opt/mdmp-server/linux/mdmp-backup.py --to /var/backups/mdmp --restore PLIK --state /var/lib/private/mdmp` i
`systemctl start mdmp-server` (katalogi z gry usługa skopiuje przy starcie). Kopie leżą na tym samym VPS: przy jego
awarii przepadają razem z nim, więc co jakiś czas pobierz jedną na swój komputer.
