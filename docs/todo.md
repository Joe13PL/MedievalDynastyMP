# TODO

Każdy brak znaleziony w pracy trafia tu od razu, razem z tym, co znaczy „zrobione”. Punkt znika z listy dopiero wtedy,
gdy jest zrobiony i sprawdzony; to, co dzieje się w grze, sprawdza zrzut ekranu albo log z gry, nie sam test. Decyzje
właściciela projektu (wydanie, VPS, podniesienie wersji) są tak oznaczone i czekają na niego.

## Mapy z własnym terenem ([mapy.md](mapy.md), [plan-v2.md](plan-v2.md))

Etapy 1 i 2 są zrobione (2026-12-19, `3d676bc`, `1712c43`). Zostaje:

1. **Materiał terenu.** Teren jest malowany na materiale ubrań gry (`M_Item_SimpleShoes` przez `Avatars::Fabric`).
   Zrobione: materiał, który w słońcu i w cieniu wygląda jak ziemia (bez połysku tkaniny), sprawdzony zrzutami obok
   widoku 3D edytora w tym samym miejscu. Stan (2026-12-19): `do model.materials 0` w kliencie badawczym zna tylko
   47 instancji, które same nadpisują teksturę (interfejs, efekty, rośliny, `MI_LegendaryPike`); materiały skał
   i ziemi mają tekstury w rodzicu, więc trzeba szukać ich parametrów inaczej (np. nadać `Diffuse`/`BaseColor`
   dynamicznej instancji materiału skały i porównać zrzut). Próba `MI_LegendaryPike` przerwana o zmierzchu w grze.
2. **Czas dużej mapy.** Niezmierzone: ile trwa postawienie 1024 kawałków mapy 8 × 8 km z kolizją i pobranie około
   822 MB. Zrobione: zmierzone w grze, czas wejścia wpisany w [mapy-duze.md](mapy-duze.md), bez przycięcia klatki
   ponad 100 ms.
3. **Morze.** Dno kończy się około 3 km od krawędzi mapy, a w wodzie nie da się pływać. Zrobione: do końca dna nie da
   się dojść (albo go nie widać), a woda działa jak woda (pływanie) albo nie da się w nią wejść.
4. **Etap 3: poszerzanie doliny.** Dolina zostaje, a nowa ziemia dochodzi do jej krawędzi bez uskoku
   ([plan-v2.md](plan-v2.md)).
5. **Etap 4: edytor w grze** (wolna kamera, pędzle na żywo, stawianie obiektów gry, zapis na serwer).
6. **Wydanie protokołu 24** (klient i serwer nowsze niż 0.20.0-alpha). *Decyzja właściciela*: bez niej nic nie jest
   wydawane ani wgrywane na VPS.

## Zrobione

- 2026-12-19, mapy: **pasy przy wodzie** (eksport odsuwa grunt o 15 cm od poziomu wody; zrzut płaskiego środka
  `testymapa8` bez pasów), **teren włączany przy graczach w świecie** (`rp_mapa` przenosi ich na start mapy; w grze:
  teren w 0,4 s, gracz na terenie), **start z mapy własnej po powrocie do doliny** (`clearStart` i poprawka wyścigu
  odczytu startów w `rp_characters`; w grze nowa postać zaczyna w dolinie), **powrót na serwer z doliną** (bez zmian:
  klient i tak zostaje w świecie do zamknięcia gry, `docs/players.md`).
- 2026-12-19, mapy: **powracająca postać po włączeniu własnego terenu** (`rp_mapa`, `onPlayerSpawn`: postać, która
  nie stoi na terenie mapy, trafia po 0,5 s na start mapy; w grze: Adam Probny z miejsca w dolinie na start mapy).
