# Wydawanie wersji (dla wydawcy)

Gracze dostają paczkę klienta raz; potem launcher aktualizuje się sam z **kanału aktualizacji** (zwykłe pliki po HTTP).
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
update_url http://ADRES:PORT/mdmp/        # skąd launchery biorą aktualizacje
server ADRES:PORT Nazwa                   # serwery na liście launchera (można kilka linii)
```

`update_url` i `server` trafiają do paczki klienta (`aktualizacje.txt`, `servers.txt`). Są też częścią wydania, więc
adres kanału i listę serwerów można zmienić zwykłą aktualizacją.

## Nowa wersja

1. Zmiany zatwierdź commitem (numer wydania to czas commita, rośnie sam). Przy zmianie protokołu zaktualizuj razem
   serwer i klienta; wersję pokazywaną graczom ustawia `kClientVersion` w `shared/protocol.h`.
2. `tools\package.bat` — buduje, testuje i robi paczki w `release\`.
3. Serwer na VPS (jeśli się zmienił): wgraj nową paczkę `server-linux` i zrestartuj usługę ([niżej](#vps)).
4. `python tools\publish_update.py` — podpisuje paczkę klienta i wysyła na kanał; `latest.txt` podmienia na końcu, więc
   gracz nigdy nie dostanie pół wydania.

**Cofnięcie błędnego wydania:** launcher nie wraca do starszych numerów, więc cofnij zmianę nowym commitem
(`git revert`) i wydaj go jak zwykle.

## VPS

| Co | Gdzie |
|---|---|
| serwer gry | `/opt/mdmp-server`, usługa `mdmp-server`, konsola przez plik `/opt/mdmp-server/commands.fifo`; log `journalctl -u mdmp-server -f` |
| kanał aktualizacji | `/opt/mdmp-update` (udostępniany jako `/mdmp/` przez istniejący serwer plików na TCP 7780) |

Polecenie w konsoli serwera:

```
ssh g3mp "echo status > /opt/mdmp-server/commands.fifo"
```

Aktualizacja serwera: wgraj paczkę `server-linux`, zatrzymaj usługę, rozpakuj ją **na** `/opt/mdmp-server` (foldery
`identity/` i `data/*.db` zostają, katalogi w `data/` się podmienią), uruchom usługę.
