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
7. **Wydanie protokołu 24** (klient i serwer nowsze niż 0.20.0-alpha). *Decyzja właściciela*: bez niej nic nie jest
   wydawane ani wgrywane na VPS.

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
