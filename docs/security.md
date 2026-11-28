# Bezpieczeństwo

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
| z tego zdarzenia z okien / naciśnięcia klawiszy | 20 / 30 na sekundę (40 / 60 naraz); nadmiar jest pomijany |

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

## Fuzzing

Sześć [programów](../tests/fuzz) (MSVC, libFuzzer i AddressSanitizer, także z kodem bibliotek) podaje losowo
zmieniane dane wszędzie tam, gdzie przychodzi coś od kogoś innego: datagramy przed i w trakcie DTLS, odczyt ENet po
obu stronach, wiadomości gracza do serwera z całym gamemode'em `rp`, wiadomości serwera do klienta, okna serwera
(RML, style, dane, kliknięcia) i SQL skryptów dla MariaDB. Uruchamia je [`tools\fuzz.bat`](../tools/fuzz.bat).
Znalazły (wszystko poprawione):

- **ucieczkę z piaskownicy SQL na MariaDB** (od M14): czytnik brał `1e-` za liczbę, a MariaDB widzi nazwę `1e`
  i komentarz `-- `, więc reszta napisu wykonywała się jako SQL. Na serwerze testowym skrypt odczytał tak tabelę
  platformy. Baza kont była poza zasięgiem dzięki uprawnieniom użytkownika bazy; SQLite tego nie dotyczy;
- `mysql.5e0`, które czytnik brał za nazwę i liczbę, a MariaDB za tabelę schematu `mysql` (sprawdzone na serwerze;
  odmówiły uprawnienia);
- **czytanie przed początkiem tekstu w RmlUi** przy bajtach, które nie są UTF-8. Klient zamienia je teraz na znak
  zastępczy, zanim cokolwiek trafi do okna;
- błąd skryptu `/tp` przy liczbie spoza zakresu.

Długie przebiegi i liczby: [plan prac, M15](roadmap.md#m15-odporność-obciążenie-paczki-2026-11-28). Fuzzing nie jest
dowodem braku błędów. **Nie były fuzzowane** czytnik czcionek FreeType i dekodery obrazków Windows.

## Czego to nie daje

- **Pierwsze połączenie jest przyjmowane na wiarę.** Kto przechwyci właśnie je, może podstawić swój serwer. Można to
  sprawdzić, porównując odcisk z konsoli serwera z tym, który pokazuje launcher. Launcher nie ma jeszcze opcji
  wymagającej konkretnego odcisku.
- W DTLS 1.2 certyfikat serwera i przebieg zestawiania połączenia są jawne. Treść, nicki i pliki nie są.
- Widać, kto z kim się łączy, ile i kiedy wysyła.
- Szyfrowanie **nie powstrzymuje oszustw gracza**: zmodyfikowany klient mówi po tym samym łączu. Od tego jest
  autorytatywność serwera. Ruch ma [limity](protocol.md#sprawdzanie-ruchu) (bez znajomości ścian i terenu),
  a [statystyki, śmierć](lua.md#statystyki-i-śmierć), [przedmioty](lua.md#przedmioty-i-pojemniki) i
  [świat](lua.md#świat-obiekty-strefy-wymiary-i-czas) są po stronie serwera: o użyciu miejsca decyduje serwer, nie
  to, co widzi gra. Klient widzi jednak wszystko, o czym serwer mu powie (np. obiekty w zasięgu pokazywania).
  Świata samej gry (drzew, budynków) serwer nie zna.
- **Wygląd i nicki:** serwer mówi o wyglądzie tylko temu, komu pokazuje gracza (`view_distance`, wymiar). Zasięg
  nicku i chowanie go za przeszkodą robi już **gra widza**: zmodyfikowany klient pokaże nick z całej tej
  odległości i przez ściany. Czego gracz nie powinien wiedzieć, tego serwer nie może mu wysłać (np.
  `setPlayerNametag(gracz, false)`). W wiadomości są tylko numery części i nazwa przedmiotu; gra wczytuje
  wyłącznie to, co wskazują jej własne tabele, i animacje z listy klienta.
- Silny atak zalewający z wielu prawdziwych adresów może zapełnić limity i utrudnić wejście innym.
- Nie było niezależnego przeglądu tego kodu. Testy sprawdzają to, co opisują, na jednym komputerze.

## Okna serwera po stronie klienta

Dotyczy gry i podglądu `mdmp_ui_preview`.

- Okno modalne przejmuje mysz i klawiaturę gry. Gracz zawsze może je schować klawiszem **F10**; serwer nie ma na to
  wpływu. Okno wrogiego serwera może mimo to **udawać cokolwiek**, np. okno logowania innej usługi. Haseł z innych
  miejsc nie wpisuj na żadnym serwerze.
- Serwer może [słuchać klawiszy](lua.md#klawisze), o które poprosi, także wszystkich liter naraz: dowie się wtedy,
  co naciskasz **w oknie gry**, gdy żadne okno serwera nie przyjmuje pisania (wtedy słyszy tylko `F1`–`F12`).
  Klawiszy z innych programów klient nie widzi i nigdy nie wysyła.
- Schowek Windows okno dostaje tylko wtedy, gdy gracz sam wklei albo skopiuje tekst w polu. To, co wkleisz, serwer
  może dostać.
- Żeby rysować w grze, klient podmienia wpisy w tablicach metod DXGI i Direct3D
  ([jak](ui.md#dla-autorów-klienta)).

- Okno czyta wyłącznie pliki z listy serwera. Nie otworzy pliku z dysku gracza ani adresu w internecie i nie wykonuje
  żadnych skryptów. Dane z serwera są pokazywane jako tekst, nie jako kod okna (wyjątek, którego trzeba unikać:
  [`data-rml`](ui.md#dane)).
- Serwer może jednak przysłać **dowolny plik** o dozwolonym typie. Czcionki czyta FreeType, obrazki dekodery Windows,
  a okna RmlUi. Błąd w którejś z tych bibliotek wrogi serwer mógłby wykorzystać przeciwko graczowi, więc
  **łącz się z serwerami, którym ufasz**, i trzymaj biblioteki w aktualnych wersjach. [Fuzzowane](#fuzzing) były okna
  w RmlUi (godzina po poprawce bez znalezisk), a FreeType i dekodery obrazków nie.
- Wrogie okno może też zawiesić albo wyłączyć klienta samym rozmiarem lub zagnieżdżeniem; limity są tylko na pliki,
  dane i liczbę okien.

## Konta i hasła

- Hasła są przechowywane tylko jako **Argon2id** (19 MiB, 2 przebiegi, osobna losowa sól). Liczy je osobny wątek.
- Hasło idzie szyfrowanym łączem z okna logowania do rdzenia. **Nie trafia do Lua ani do logów.** Nazwa konta jest
  zapisywana w logu tylko wtedy, gdy należy do prawdziwego konta, bo ktoś mógł wpisać w nią hasło.
- Kopie hasła w pamięci serwera są nadpisywane po użyciu na tyle, na ile się da; to nie jest gwarancja (np. bufory sieci).
- O banie konta dowiaduje się tylko ten, kto zna hasło. Nieznane konto i złe hasło dają tę samą odpowiedź i podobny czas.
  Rejestracja zdradza, że nazwa jest zajęta.
- **Zgadywanie:** z jednego adresu 20 prób naraz, potem 6 na minutę. Na jedno konto: 5 błędów z jednego adresu, potem
  1 na minutę; ze wszystkich adresów razem 50, potem 10 na minutę. Kto ma wiele adresów, może nadal na chwilę zablokować
  logowanie na cudze konto. Liczniki zerują się po restarcie serwera.
- Na jedno konto może być zalogowany jeden gracz.
- Baza kont (`data/core.db`) jest osobna; SQL skryptów nie może jej otworzyć, a pliki zasobów nie wychodzą poza ich
  foldery. Zatwierdzone zapisy są na dysku (`synchronous=FULL`). **Rób jej kopie** i chroń ją: skróty haseł można
  próbować zgadywać po wycieku pliku.
- **Czego nie ma:** zmiany i odzyskiwania hasła, drugiego składnika, usuwania kont, wymuszania silnych haseł poza długością.

- Na [MariaDB](database.md) zamiast plików są dwie bazy i dwóch użytkowników. Serwer nie startuje, gdy użytkownik
  skryptów widzi bazę kont. Połączenie domyślnie wymaga TLS ze sprawdzonym certyfikatem. SQL skryptów jest
  [sprawdzany i składany od nowa](database.md#piaskownica-sql-na-serwerze); to własna kontrola platformy, bez
  niezależnego przeglądu, więc **użytkownikowi bazy daj prawa tylko do jego bazy**. Hasła do bazy są jawnie w pliku
  ustawień.

## Pieniądze, handel i administracja w `rp`

To zasady przykładowego [gamemode'u](gamemode.md), nie rdzenia: inny tryb musi zadbać o to sam.

- **Pieniądze** zmieniają się tylko w transakcjach, razem z wpisem do księgi. Gotówka i bank muszą się zgadzać
  z księgą; `/salda` i sprawdzanie co kilka minut wykryją monetę znikąd (np. przez błąd w nowym zasobie). To
  **wykrywanie**, nie cofanie: kto i kiedy, trzeba odczytać z `rp_ledger`, `rp_bank_log` i `rp_trades`.
- **Handel:** „Akceptuję” liczy się tylko dla oferty, którą okno gracza pokazywało (numer wersji), a wymiana to
  jedna transakcja. Nie chroni to przed oszustwem w rozmowie (np. obietnicą czegoś „później”).
- **Administracja:** uprawnienia i poziom są sprawdzane przy każdym działaniu, nie tylko przy otwarciu panelu.
  Poziom (kto może działać na kim) wynika z grup `moderator` i `admin`. **Konto admina to pełna władza**: chroń jego
  hasło. Komendy w konsoli serwera nie przechodzą przez te zasady i nie trafiają do `rp_admin_log`.
- Przelew i skarbiec przyjmują nazwiska i kwoty od gracza; serwer sprawdza je i pyta bazę, kim jest odbiorca.

## Zmiany w cudzym kodzie

- [`third_party/enet/enet.h`](../third_party/enet/enet.h): dodany `ENetTransport`, przez który przechodzą wszystkie
  datagramy hosta (oznaczone komentarzem `MDMP:`).
- `third_party/mbedtls`: bez zmian w kodzie; usunięte części niepotrzebne do budowy
  ([opis](../third_party/mbedtls/MDMP.md)). Wsparcie linii 4.1 LTS trwa do marca 2029. Poprawki bezpieczeństwa trzeba
  samemu przenosić z nowych wydań.
- [`third_party/rmlui`](../third_party/rmlui/MDMP.md) i [`third_party/freetype`](../third_party/freetype/MDMP.md):
  bez zmian w kodzie, skopiowane tylko potrzebne części.
