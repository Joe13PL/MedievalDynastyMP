# Bezpieczeństwo połączenia

## Co jest

- **Szyfrowane jest wszystko.** Każdy datagram między klientem a serwerem to DTLS 1.2
  ([Mbed TLS 4.1.2 LTS](../third_party/mbedtls)), także pytanie launchera o stan serwera. Wersji bez szyfrowania nie
  ma: klient bez DTLS nie dostaje żadnej odpowiedzi. Własnej kryptografii nie piszemy.
- Zestawy szyfrów tylko z wymianą ECDHE i szyfrowaniem uwierzytelnionym (AES-GCM, ChaCha20-Poly1305). DTLS odrzuca
  powtórzone datagramy.
- **Tożsamość serwera:** klucz ECDSA P-256 w certyfikacie podpisanym przez siebie, tworzony przy pierwszym starcie
  w folderze `identity` (`server.cfg`). Serwer wypisuje jego odcisk (SHA-256 certyfikatu), launcher też go pokazuje.
- **Klient pamięta klucz** (`%LOCALAPPDATA%\MDMP\known_servers.txt`, linia `adres:port odcisk`). Serwer z innym
  kluczem pod tym samym adresem jest odrzucany, zanim dostanie cokolwiek od klienta. Gdy właściciel naprawdę postawił
  serwer od nowa, trzeba usunąć jego linię.
- Uszkodzona lub niepełna tożsamość serwera zatrzymuje start. Nie jest po cichu tworzona od nowa.

## Dla właściciela serwera

- Przy aktualizacji **zachowaj folder `identity`**. Bez niego gracze będą musieli usunąć wpis o serwerze.
- **`server.key` nie wolno nikomu udostępniać.** Kto go ma, może podszyć się pod serwer.

## Ochrona przed zalewaniem

| Limit | Wartość |
|---|---|
| nowe połączenie | zanim adres odeśle ciasteczko, serwer nic dla niego nie przechowuje |
| przywitania z jednego adresu IP / ze wszystkich | 30 / 400 na sekundę |
| połączenia z jednego adresu IP | `connections_per_address`, domyślnie 16 |
| połączenia w trakcie zestawiania | 128 |
| czas na zestawienie | 12 s; ponowienia po 0,3 s, potem coraz rzadziej |
| wiadomości od gracza | 200 na sekundę; kto stale przekracza, **jest rozłączany** |

## Dwie luki znalezione przez testy

Obie pozwalały przerwać cudze połączenie datagramem, który dało się wysłać z podrobionym adresem. Zamyka je filtr przed
biblioteką ([`secure_transport.cpp`](../shared/secure_transport.cpp)); testy w
[`test_secure.cpp`](../tests/test_secure.cpp) zawodzą, gdy filtr jest wyłączony.

1. **Powtórzone przywitanie.** Kto podsłuchał przywitanie gracza, mógł wysłać je ponownie, razem z ciasteczkiem.
   Biblioteka uznawała to za ponowne łączenie z tego samego portu i kasowała działające połączenie. Teraz przywitanie
   nie dociera do działającego połączenia. Skutek uboczny: gracz, który naprawdę łączy się ponownie z tego samego portu,
   musi poczekać, aż serwer porzuci stare połączenie (zwykle kilka do kilkunastu sekund).
2. **Dwa zbędne bajty.** Poprawny rekord z dodatkowymi bajtami za nim kończył się „błędem wewnętrznym” biblioteki
   i połączenia nie dało się dalej używać. Teraz przechodzą tylko datagramy złożone z całych rekordów, a nieszyfrowane
   dane i alarmy w działającym połączeniu są odrzucane.

## Czego to nie daje

- **Pierwsze połączenie jest przyjmowane na wiarę.** Kto przechwyci właśnie je, może podstawić swój serwer. Można to
  sprawdzić, porównując odcisk z konsoli serwera z tym, który pokazuje launcher. Launcher nie ma jeszcze opcji
  wymagającej konkretnego odcisku.
- W DTLS 1.2 certyfikat serwera i przebieg zestawiania połączenia są jawne. Treść, nicki i pliki nie są.
- Widać, kto z kim się łączy, ile i kiedy wysyła.
- Szyfrowanie **nie powstrzymuje oszustw gracza**: zmodyfikowany klient mówi po tym samym łączu. Od tego jest
  autorytatywność serwera (kolejne etapy).
- Silny atak zalewający z wielu prawdziwych adresów może zapełnić limity i utrudnić wejście innym.
- Nie było niezależnego przeglądu tego kodu. Testy sprawdzają to, co opisują, na jednym komputerze.
- **Jeszcze nie ma** kont i haseł (M3).

## Zmiany w cudzym kodzie

- [`third_party/enet/enet.h`](../third_party/enet/enet.h): dodany `ENetTransport`, przez który przechodzą wszystkie
  datagramy hosta (oznaczone komentarzem `MDMP:`).
- `third_party/mbedtls`: bez zmian w kodzie; usunięte części niepotrzebne do budowy
  ([opis](../third_party/mbedtls/MDMP.md)). Wsparcie linii 4.1 LTS trwa do marca 2029. Poprawki bezpieczeństwa trzeba
  samemu przenosić z nowych wydań.
