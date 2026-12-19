# TODO

Każdy brak znaleziony w pracy trafia tu od razu, razem z tym, co znaczy „zrobione”. Punkt znika z listy dopiero wtedy,
gdy jest zrobiony i sprawdzony; to, co dzieje się w grze, sprawdza zrzut ekranu albo log z gry, nie sam test. Decyzje
właściciela projektu (wydanie, VPS, podniesienie wersji) są tak oznaczone i czekają na niego.

## Mapy z własnym terenem ([mapy.md](mapy.md), [plan-v2.md](plan-v2.md))

Etapy 1 i 2 są zrobione (2026-12-19, `3d676bc`, `1712c43`). Zostaje:

1. **Materiał terenu.** Teren jest malowany na materiale ubrań gry (`M_Item_SimpleShoes` przez `Avatars::Fabric`).
   Zrobione: materiał, który w słońcu i w cieniu wygląda jak ziemia (bez połysku tkaniny), sprawdzony zrzutami obok
   widoku 3D edytora w tym samym miejscu.
2. **Pasy tam, gdzie teren jest płaski na poziomie wody.** Na `testymapa8` środek leży dokładnie na 0 m, tak jak woda,
   i oba migoczą w pasy. Zrobione: eksport rozdziela grunt i wodę (żadnego gruntu kilka centymetrów od poziomu wody),
   a zrzut z tego miejsca nie ma pasów.
3. **Powrót na serwer z doliną gry bez restartu gry.** Po serwerze z własnym terenem kolizja doliny nie wraca, dopóki
   świat nie zostanie wczytany od nowa. Zrobione: klient wczytuje świat od nowa, gdy opuszcza schowany świat albo
   serwer chce doliny; sprawdzone w grze (serwer z własnym terenem, potem serwer z doliną, ta sama gra).
4. **Teren włączony przy graczach w świecie** (`/mapa wczytaj`, `setMapTerrain` w czasie gry). Grunt znika im spod
   nóg. Zrobione: po postawieniu terenu stoją na nim (start mapy), sprawdzone w grze; wtedy instrukcja może znów
   mówić o `/mapa wczytaj`.
5. **Czas dużej mapy.** Niezmierzone: ile trwa postawienie 1024 kawałków mapy 8 × 8 km z kolizją i pobranie około
   822 MB. Zrobione: zmierzone w grze, czas wejścia wpisany w [mapy-duze.md](mapy-duze.md), bez przycięcia klatki
   ponad 100 ms.
6. **Morze.** Dno kończy się około 3 km od krawędzi mapy, a w wodzie nie da się pływać. Zrobione: do końca dna nie da
   się dojść (albo go nie widać), a woda działa jak woda (pływanie) albo nie da się w nią wejść.
7. **Etap 3: poszerzanie doliny.** Dolina zostaje, a nowa ziemia dochodzi do jej krawędzi bez uskoku
   ([plan-v2.md](plan-v2.md)).
8. **Etap 4: edytor w grze** (wolna kamera, pędzle na żywo, stawianie obiektów gry, zapis na serwer).
9. **Wydanie protokołu 24** (klient i serwer nowsze niż 0.20.0-alpha). *Decyzja właściciela*: bez niej nic nie jest
   wydawane ani wgrywane na VPS.
