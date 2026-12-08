# Roadmapa po wydaniu alpha (od 0.14.0-alpha)

Co dalej, w kolejności. Priorytet wynika z tego, co najbardziej przeszkodzi ludziom grającym w alphę. Terminów nie ma;
rzeczy z „najpierw próba” mogą się okazać niemożliwe albo droższe, niż wyglądają. Historia dotychczasowych etapów:
[plan-v2.md](plan-v2.md), pierwszy plan: [roadmap.md](roadmap.md).

## Teraz, czyli stan alphy

Jest: serwer dedykowany bez gry (Windows i Linux), launcher z automatycznymi podpisanymi aktualizacjami, konta,
postacie, HUD, potrzeby, temperatura i pory roku, ekwipunek, rzemiosło, zbieranie, budowanie, meble (od 0.15.0:
skrzynie, łóżka, warsztaty; bez wieszanych na ścianach), rolnictwo (od 0.16.0), drzwi u wszystkich i kłody na barku
(od 0.17.0), mieszkańcy prowadzeni przez serwer (od 0.18.0), walka bronią białą z pancerzami i ubrania gry jako
przedmioty (od 0.19.0), umiejętności, ekonomia, frakcje, prace, administracja, Lua i RmlUi dla twórców
([spis funkcji](lua-reference.md)).

Nie ma: łuku i walki pięściami, sadów, zwierząt, zadań. Animacje innych graczy są proste (chodzenie i bieganie).

## P0 — pierwsze dni alphy (to może zepsuć granie)

| # | Zadanie | Dlaczego | Jak sprawdzić |
|---|---|---|---|
| 1 | **Dwie i więcej prawdziwych gier naraz przez internet** | nigdy niesprawdzone; wszystko dotąd na jednym komputerze i z botami | 2–5 testerów na serwerze alpha: wchodzenie, widoczność, ruch przy opóźnieniach, handel, budowanie na oczach innych |
| 2 | **Zgłaszanie błędów** | bez logów od graczy nie da się naprawiać | **jest** przycisk „Zbierz logi” w launcherze (z datami awarii gry, bez ich treści); jeszcze: kanał na zgłoszenia |
| 3 | **Kopie zapasowe bazy na VPS** | postacie i budynki graczy | **działają** na VPS codziennie (`mdmp-backup.timer`, [releasing.md](releasing.md#kopie-zapasowe)); jeszcze: kopie poza VPS |
| 4 | **Antywirusy i SmartScreen** | launcher ładuje DLL do gry, co antywirusy lubią blokować; niepodpisany exe | Windows Defender nie zgłosił nic w plikach 0.14.0-alpha (skan lokalny, 2026-11-29); opisane w instrukcji gracza. Jeszcze: czysty komputer i SmartScreen; certyfikat podpisywania kodu |
| 5 | **Stabilność serwera** | jeden proces dla wszystkich | automatyczny restart (jest w usłudze); **raport awarii** jest (`crashes/`, [opis](creators.md#gdy-coś-nie-działa)); **próba obciążenia na VPS** zrobiona (boty na tym samym VPS, [wyniki](capacity.md#pomiar-na-vps-2026-12-08)): 200 graczy w tłumie to granica, nikt nie odpadł; jeszcze: wyjaśnić długie przebiegi pętli (próba z botami przez internet) |
| 6 | ~~Drzwi w budynkach u wszystkich~~ | otwierały się tylko u tego, kto wchodzi | **wydane** w 0.17.0-alpha: niewidzialne ciało przy postaci innego gracza popycha drzwi ([sprawdzone w grze z botem](plan-v2.md#drzwi-u-wszystkich-wbudowane)). Do sprawdzenia: dwie prawdziwe gry, opóźnienia, inne rodzaje drzwi |
| 7 | ~~Nowe wersje gry~~ | aktualizacja gry w Steam zablokuje klienta (sprawdzane są tylko znane wersje) | **procedura opisana** w [game-versions.md](game-versions.md): sprawdzić nową wersję, dopisać sumę, wydać aktualizację launcherem |

## P1 — to, czego gracze będą chcieli od razu

| # | Zadanie | Uwagi |
|---|---|---|
| 8 | **Meble na ścianach i animacje mebli** | meble na podłodze i na dworze są od 0.15.0 ([opis](gamemode.md#meble)); do zrobienia: półki, lampy i trofea na ścianach (gra odrzuca je jako przeszkodę), siadanie i spanie |
| 9 | ~~Warsztaty z postawionych budynków~~ | **zrobione** (po 0.15.1, [opis](gamemode.md#budowanie)): gotowy budynek jest warsztatem tego, co wytwarza w nim rzemieślnik gry; w grze sprawdzona kuźnia (opis w menu, **E**, trzy warsztaty, nóż wykuty na kowadle), pozostałe budynki tylko na liście serwera z danych gry |
| 10 | ~~Rolnictwo~~ (N9) | **zrobione** w kodzie ([opis](gamemode.md#rolnictwo), [sprawdzone w grze](plan-v2.md#rolnictwo-gotowe-sprawdzone-w-grze)), wydane w 0.16.0-alpha (2026-12-05: serwer alpha i aktualizacja launcherem). Do sprawdzenia: dwóch graczy, nawóz, inne rośliny, duże pole; sadów nie ma |
| 11 | **Animacje czynności** | ścinanie, budowanie, siadanie widoczne u innych; bez tego świat wygląda martwo |
| 12 | ~~Uprawnienia do budynków~~ | **zrobione** (po 0.19.0, [opis](gamemode.md#budowanie)): domownicy (meble w budynku, skrzynie), „Zamknij dla obcych” (budują i pracują tylko domownicy), rozbiera tylko właściciel; test `rp` (furniture). Ulepszeń i napraw nie ma, bo budynki się nie zużywają; jeszcze: sprawdzić w grze |
| 13 | **Oxbow i Backwood** | katalogi zbierania i miejsca gamemode'u na pozostałych mapach |
| 14 | ~~Lista serwerów~~ | **zrobiona** (po 0.19.0): `mdmp_list` na VPS, serwer z `public 1` zgłasza się sam, lista sprawdza go zapytaniem i launcher pokazuje go w „Serwerach” ([opis](creators.md#1-uruchom-serwer), [VPS](releasing.md#lista-serwerów)); test `list`. Jeszcze: włączyć usługę na VPS przy najbliższym wydaniu |

## P2 — pełniejsza rozgrywka

| # | Zadanie | Ryzyko |
|---|---|---|
| 15 | ~~Walka między graczami~~ (N10) | **wydana** w 0.19.0-alpha: broń biała i pancerze z gry, trafienia rozstrzyga serwer ([opis](gamemode.md#walka)); jeszcze: łuk i pięści, dwie prawdziwe gry |
| 16 | **Konie i wozy** | pozycja na wierzchowcu niesprawdzona |
| 17 | **Kupcy, zadania, podatki, wieś i dynastia** (N11) | dużo pracy, mało ryzyka technicznego |
| 18 | **Mocniejsza kontrola ruchu** | serwer nie wykrywa przechodzenia przez ściany; częściowo: budynki graczy jako przeszkody |
| 19 | ~~HTTPS i osobny port kanału aktualizacji~~ | **zrobione** (po 0.19.0, [opis](releasing.md#kanał-przez-https)): usługa `mdmp-feed` na VPS (TCP 443, certyfikat Let's Encrypt na adres IP, odnawiany sam), launcher bierze kilka adresów kanału po kolei (HTTPS, potem HTTP), `mdmp_update_tool check`. Jeszcze: otworzyć TCP 443 w panelu dostawcy i dopisać `update_url https://...` przy najbliższym wydaniu |
| 20 | ~~MariaDB na Linuksie~~ | **zrobione** (po 0.19.0, [opis](database.md#budowanie)): serwer Linux wczytuje systemową `libmariadb.so.3`, gdy ma `database_server`; `test_database` i 20 botów na VPS z MariaDB 11.8. Jeszcze: czy przełączyć serwer alpha (dane z SQLite nie przechodzą same) |

## P3 — największe niewiadome

| # | Zadanie | Dlaczego trudne |
|---|---|---|
| 21 | **Zwierzęta dzikie i NPC** (N12) | ktoś musi liczyć ich sztuczną inteligencję; serwer nie ma gry. „Jedna z gier liczy NPC” łamie zasadę serwera |
| 22 | **Polowanie, łowienie** | zależą od 15 i 21 |

## Zasady na każdym etapie

1. O wszystkim, co się liczy, decyduje serwer; wyjątki (jak teren przy stawianiu budynku) są zapisane i uzgodnione.
2. **Wszystko ma działać od razu po rozpakowaniu**: nowe funkcje nie wymagają ręcznych kroków ani komend
   administratora, a test sprawdza je z prawdziwymi danymi gry (testy ze sztucznymi katalogami nie wykryły, że
   części budynków były za ciężkie do uniesienia).
3. Przy niepewnych rzeczach najpierw próba techniczna z odpowiedzią „da się / nie da się”.
4. Każde wydanie: testy, próba w grze, podpisana aktualizacja; zapisy gry dla jednego gracza zawsze bez zmian.
