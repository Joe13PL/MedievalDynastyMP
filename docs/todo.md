# TODO

Każdy brak znaleziony w pracy trafia tu od razu, razem z tym, co znaczy „zrobione”. Punkt znika z listy dopiero wtedy,
gdy jest zrobiony i sprawdzony; to, co dzieje się w grze, sprawdza zrzut ekranu albo log z gry, nie sam test. Decyzje
właściciela projektu (wydanie, VPS, podniesienie wersji) są tak oznaczone i czekają na niego.

## Mapy z własnym terenem ([mapy.md](mapy.md), [plan-v2.md](plan-v2.md))

Etapy 1 i 2 są zrobione (2026-12-19, `3d676bc`, `1712c43`). Zostaje:

1. **Ziemia z bliska.** Pod nogami teren to jednolita plama koloru (obraz 256 px na kawałek o boku kilkuset metrów).
   Zrobione: z bliska widać ziarno ziemi (tekstura powtarzana na kawałku albo dokładniejsze obrazy), bez fal i bez
   faktury tkaniny, sprawdzone zrzutem w grze.
2. **Przycięcia przy wejściu na dużą mapę.** Najdłuższy kawałek terenu zatrzymuje klatkę na 140 ms, a ukrywanie
   doliny na 190 ms (mapa 8 × 8 km; reszta czasów w [mapy-duze.md](mapy-duze.md)). Zrobione: żadna klatka przy wejściu
   nie trwa ponad 100 ms (kolizja kawałka gotowana w tle albo mniejsze kawałki; najcięższe obiekty doliny po jednym
   na klatkę). Do spróbowania: `bUseAsyncCooking` komponentu z terenem (postać wchodzi dopiero, gdy kolizja jest).
3. **Pływanie.** W wodzie mapy nie da się pływać: postać, która wejdzie po pierś, wraca na brzeg (`rp_mapa`).
   Zrobione: w wodzie mapy gra włącza swój stan pływania, sprawdzone w grze.
4. **Strażnik wody w grze.** Próg z repozytorium (30 cm pod poziomem wody) i powrót na ostatnie suche miejsce nie
   były sprawdzone w grze. Zrobione: przy (−11100, −24500) mapy `testymapa8` postać wchodzi w głęboką wodę i wraca na
   brzeg, z którego przyszła.
5. **Etap 3: poszerzanie doliny.** Dolina zostaje, a nowa ziemia dochodzi do jej krawędzi bez uskoku
   ([plan-v2.md](plan-v2.md)).
6. **Etap 4: edytor w grze** (wolna kamera, pędzle na żywo, stawianie obiektów gry, zapis na serwer).
7. **VPS i kanał aktualizacji na 0.21.0-alpha.** Protokół 24 jest wydany na GitHubie (`v0.21.0-alpha`, 2026-12-26), ale
   serwer na VPS i kanał aktualizacji mają nadal starszą wersję, więc klient z wydania nie połączy się z serwerem z listy.
   Zrobione: VPS i kanał mają 0.21.0-alpha, a klient z wydania wchodzi na serwer z listy. *Decyzja właściciela.*

## Edytor w grze (etap 4, wybrany przez właściciela: modele i tekstury z silnika)

Kolejność właściciela (2026-12-19): najpierw kształtowanie terenu, potem tekstury, drzewa i jeziora, stawianie modeli
gry na końcu.

1. **Pędzle terenu w grze** (`/teren`) — sprawdzone w grze 2026-12-19: górka, dół poniżej wody (zalewa się),
   wyrównanie, cofanie, wejście na górkę (kolizja), zapis po ponownym wejściu; przebudowa kawałka do 16 ms.
   Zostaje: na stromiznach tekstura ziemi mapy rozciąga się i widać na niej kreski; dwóch graczy naraz w grze.
2. **Więcej pędzli**: wygładzanie, podgląd obrysu pędzla w świecie (teraz działa 2 m + promień przed postacią, bez
   znacznika). Do tego pasy przy wodzie: podnoszenie i obniżanie może zostawić grunt na wysokości tafli (wyrównywanie
   już tego pilnuje); zrobione: żaden punkt po pociągnięciu nie jest bliżej niż 15 cm od poziomu wody.
3. **Tekstury ziemi gry** (Insert / Delete / `/teren wszystko`): napisane, testy z botami przechodzą (23/23), ale
   **NIESPRAWDZONE W GRZE** (jeszcze nigdy nie widziane na ekranie); czeka na próbę w grze (wygląd, powtarzanie co 4 m, czas przebudowy z kolizją). Potem: płynne przejścia między gruntami (badanie:
   czy gra ma materiał mieszający po kolorach wierzchołków), tekstura „pack” gruntu (chropowatość), grunt domyślny
   mapy wybierany w programie na komputerze.
4. **Jeziora**: teraz jezioro powstaje tylko przez wykopanie dołu poniżej jednego poziomu wody mapy (mapa bez wody
   nie ma jezior). Zrobione: ustawianie tafli w grze w wybranym miejscu i na wybranej wysokości.
5. **Drzewa i rośliny gry** pędzlem na terenie mapy. Najpierw badanie w grze: modele drzew i jak je stawiać tak, żeby
   dało się je ścinać.
6. **Stawianie budynków i mebli gry** (`/edytor`): lista z gry, duch z gry, usuwanie, zapis na serwerze.
7. **Wolna kamera i wskazywanie kursorem.** Badanie: czy ślad z `PlayerControl::Sees` oddaje punkt; tryb latania.
8. Program na komputerze nie wczytuje pociągnięć ani obiektów z gry; po ponownym eksporcie terenu pociągnięcia
   z `data/rp_mapa/<mapa>.teren.json` nakładają się na nowy.

## Edytor map (program)

1. **Widok 3D: czego jeszcze nie ma.** Strefy czyszczenia i pomiaru nie da się narysować w 3D (tylko z góry), obiekty
   to proste bryły bez modeli, na mapie 8 km siatka jest rzadsza także z bliska. Zrobione: rysowanie strefy i pomiar w
   3D, własne `.glb` widoczne jako model, z bliska pełna siatka.

## Zrobione

- Edytor map: widok 3D z edycją (F3), przez OpenGL z Windows bez doinstalowywania: pędzle, wstawianie i przesuwanie
  obiektów, kamera; sprawdzone obrazem i sztucznymi kliknięciami na mapie testowej, 8 km i mapie gry.

- 2026-12-19, mapy: **pasy przy wodzie** (eksport odsuwa grunt o 15 cm od poziomu wody; zrzut płaskiego środka
  `testymapa8` bez pasów), **teren włączany przy graczach w świecie** (`rp_mapa` przenosi ich na start mapy; w grze:
  teren w 0,4 s, gracz na terenie), **start z mapy własnej po powrocie do doliny** (`clearStart` i poprawka wyścigu
  odczytu startów w `rp_characters`; w grze nowa postać zaczyna w dolinie), **powrót na serwer z doliną** (bez zmian:
  klient i tak zostaje w świecie do zamknięcia gry, `docs/players.md`).
- 2026-12-19, mapy: **powracająca postać po włączeniu własnego terenu** (`rp_mapa`, `onPlayerSpawn`: postać, która
  nie stoi na terenie mapy, trafia po 0,5 s na start mapy; w grze: Adam Probny z miejsca w dolinie na start mapy).
- 2026-12-19, mapy: **materiał terenu** (płaska mapa normalnych i bez powtarzanej faktury materiału butów; zrzuty w
  grze w południe: bez fal i połysku tkaniny).
- 2026-12-19, mapy: **morze i jeziora** (postać nie zejdzie głęboko, więc nie dojdzie do końca dna; `rp_mapa` odsyła
  ją na ostatnie suche miejsce). W grze sprawdzone tylko z płytszym progiem i od razu po restarcie zasobu (postać
  wróciła na start mapy, nie na ostatnie suche miejsce).
- 2026-12-19, mapy: **czas dużej mapy** zmierzony (mapa 8 × 8 km w grze), po naprawie dwóch błędów, przez które mapy
  z ponad około 960 plikami w ogóle się nie pobierały: serwer nie mógł wysłać listy plików większej niż 64 KB, a
  klient prosił o wszystkie pliki jednym pakietem (test `thousands of files`). Ukrywanie doliny rozłożone na klatki
  (było jedno zatrzymanie na ponad 1 s).
