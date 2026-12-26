# MDMP: instrukcja dla gracza

Nieoficjalny multiplayer dla Medieval Dynasty. **Launcher niczego nie zmienia w folderze gry**: uruchamia ją przez
Steam i ładuje do niej klienta (`mdmp_client.dll`). Na czas startu dopisuje jedno ustawienie w `Game.ini`, żeby
pominąć loga firm, i potem je usuwa.

## Przed pierwszą grą

- Zrób kopię zapisów z gry dla jednego gracza (`%LOCALAPPDATA%\Medieval_Dynasty\Saved\SaveGames`). W multiplayerze
  klient blokuje zapis i wczytywanie, ale kopia nie zaszkodzi.
- Rozpakuj całą paczkę klienta do jednego folderu.
- Program nie ma płatnego certyfikatu wydawcy, więc przy pierwszym uruchomieniu Windows może pokazać „System Windows
  ochronił ten komputer” (SmartScreen): „Więcej informacji” → „Uruchom mimo to”. Rób tak tylko z paczką ze źródła,
  któremu ufasz.
- Antywirus może zgłosić ładowanie DLL do gry: tak właśnie działa ten klient. Uruchamiaj tylko paczki z miejsca,
  któremu ufasz, i porównaj sumę SHA-256 paczki z podaną przy pobieraniu.

## Granie

Zamknij grę, jeśli działa, a potem uruchom **`mdmp_launcher_gui.exe`**:

**Aktualizacje:** launcher aktualizuje się sam tylko wtedy, gdy wydawca Twojej wersji prowadzi kanał (obok launchera
jest wtedy `aktualizacje.txt`). Oryginalny projekt nie jest już rozwijany i kanału nie prowadzi: nowsze wersje, jeśli
powstaną, pobiera się od ich wydawców. Rozpakuj paczkę do zwykłego folderu (nie do `Program Files`).

1. Wybierz serwer. Zakładka **Serwery** pokazuje serwery z paczki (`servers.txt`), te z publicznej listy (gdy wydawca
   ją prowadzi), ulubione i ostatnio grane,
   z liczbą graczy i pingiem. Zielony znacznik: działa; czerwony: nie odpowiada; żółty: inna wersja albo
   inny klucz. Nowy adres wpisuje się w zakładce **Po adresie**.
2. Wpisz **nick** i naciśnij **Graj**. Gra uruchomi się przez Steam, a w ramce na dole widać, co robi launcher.

Zakładka **Dane** pokazuje i usuwa pliki okien pobrane z serwerów. Nick, ulubione i ostatnie serwery launcher
zapisuje obok siebie w `launcher.ini`.

Gra sama wejdzie na serwer, z pominięciem filmów. Logowanie i postać pokaże serwer.

**Bez okna** (albo gdy okno nie działa) jest launcher w konsoli:

```
mdmp_launcher.exe --server ADRES:PORT --name TwojNick
```

Można też zapisać to w `launcher.cfg` obok launchera (`server=...` i `name=...`) i uruchamiać dwuklikiem.

- **F10** chowa i przywraca okna serwera (awaryjne wyjście).
- Po wejściu do świata multiplayera klient **zostaje w grze do jej zamknięcia**. Żeby grać solo albo połączyć się
  ponownie, zamknij grę i uruchom ją od nowa.
- Pierwsze połączenie zapamiętuje klucz serwera (launcher z oknem mówi, czy klucz się zgadza). Jeśli klient później mówi, że to nie ten serwer, nie łącz się, dopóki
  właściciel nie potwierdzi, że go zmienił.
- Log klienta: `%LOCALAPPDATA%\MDMP\client.log`.

## Co można robić na serwerze Roleplay

Konto i postać zakładasz w oknach serwera. `/pomoc` w czacie pokazuje komendy.

| Klawisz | Co |
|---|---|
| **T** | czat (`/me`, `/do`, krzyk i szept: `/pomoc`) |
| **E** | użycie: zbieranie (patyki, kamienie, rośliny; drzewa siekierą, skały kilofem), oprawianie upolowanej zwierzyny (nożem), warsztaty, skrzynie, łóżka, kupiec, bank, studnia |
| **I** | ekwipunek: jedzenie i picie, ubrania, branie do ręki, szybkie sloty, dawanie i wyrzucanie rzeczy |
| **1–8** | szybkie sloty (pasek u dołu): zjada, zakłada albo wyjmuje do ręki; sloty przypinasz w ekwipunku |
| **Backspace** | przerywa pracę (zbieranie, ścinanie, budowanie, pole); w czasie pracy postać stoi |
| **C** | rzemiosło pod ręką (kamienna siekiera i drewniany młotek na początek) |
| **K** | umiejętności i technologie |
| **lewy przycisk myszy** | z bronią w ręce: cios (miecz, siekiera, włócznia, nóż i inne bronie białe z gry) |
| **prawy przycisk myszy** | z bronią w ręce: blok, przodem do ciosu |
| **B** | budowanie domów i warsztatów z gry; przycisk **Meble**: łóżka, skrzynie, ogniska, warsztaty, stoły i ozdoby; przycisk **Pole**: wytyczanie pola |

- **Budowanie:** miejsce wybierasz duchem budynku (**R** obraca, **Enter** stawia, **Backspace** anuluje). Potem przy
  placu (**E**) donosisz materiały, po trochu. Potrzebny młotek. Gotowa kuźnia, kuchnia, szwalnia i inne budynki
  rzemieślnicze działają jak warsztaty: **E** przy budynku i **Pracuj**.
- **Meble** stawiasz duchem, patrząc tam, gdzie mają stanąć. Łóżka, skrzynie i większość warsztatów tylko w twoim
  gotowym domu; ogniska, stoły i ławy też na dworze. Przy łóżku możesz wybrać, że po śmierci wracasz tam. Meble
  można zabrać z powrotem (materiały wracają).
- **Domownicy:** właściciel budynku (już od placu budowy) zaprasza w oknie budynku (**E** przy znaku, **Domownicy**) postacie stojące obok (do 10 m) i może je usunąć.
  Domownicy stawiają meble w budynku i otwierają jego skrzynie. **Zamknij dla obcych** zostawia budowę i warsztat
  budynku tylko właścicielowi i domownikom.
- **Skórzany plecak** (u kupca) nosi się na plecach i daje 20 kg więcej udźwigu.
- **Rolnictwo:** **B**, **Pole**, potem **Enter** na pierwszym i drugim rogu (pole od 4 × 4 m; drugi róg wskazujesz
  kilka metrów od siebie, przy większym polu podejdź w trakcie). Na kwadracie pola **E**: orka (motyka),
  z nawozem w ręce nawożenie, siew (worek i nasiona, w odpowiedniej porze roku), zbiór (sierp albo kosa). Praca idzie
  sama na sąsiednie kwadraty; odejście ją przerywa. Co i kiedy rośnie, pokazuje okno pola (**E** przy tabliczce w jego
  rogu). Dojrzałe zbierz w tej samej porze roku, bo przepadnie. Motykę, worek i sierp na początek zrobisz pod ręką
  (**C**) albo kupisz worek u kupca, tam też są ziarno i nasiona.
- **Walka:** weź broń do ręki (**I** albo szybki slot). Trafienie i obrażenia liczy serwer, liczbami z gry; pancerz
  chroni tam, gdzie go nosisz, a blok bronią zabiera większość ciosu. Przy zerze zdrowia postać umiera.
- **Polowanie:** w lasach wokół Rozstajów są sarny, jelenie, zające i dziki. Sarny i zające uciekają, gdy podejdziesz;
  dzik atakuje, gdy podejdziesz za blisko albo go zranisz. Ubite zwierzę oprawiasz **E** z nożem w ekwipunku (kamienny
  nóż jest u kupca): mięso, skóra albo futro, z jelenia i sarny czaszka.
- **Siadanie i gesty:** `/siad` siada na ziemi (wstajesz Backspace albo znowu `/siad`). `/gest czesc` macha ręką;
  samo `/gest` pokazuje wszystkie gesty (pa, dzieki, brawo, tak, nie, taniec i inne).
- **Co widzą inni:** twoją pracę (rękami, narzędziem, przy kowadle, krośnie, piecu i innych warsztatach), siedzenie
  i gesty, animacjami z gry. Sam tych animacji na swojej postaci nie widzisz.
- **Czego jeszcze nie ma:** łuku i walki pięściami, wilków i innych zwierząt z gry (łosie, żubry, niedźwiedzie),
  rozmów z NPC, sadów, zadań, mebli wieszanych na ścianach.

## Zgłaszanie błędów

Po błędzie, **zanim uruchomisz grę ponownie** (nowy start nadpisuje log), otwórz launcher, zakładkę **Dane** i naciśnij
**Zbierz logi**. Na pulpicie powstanie `MDMP-zgloszenie-….zip` z logiem klienta, dziennikiem launchera, wersjami
i datami ostatnich awarii gry. Nie ma w nim haseł, wpisanego tekstu ani zapisów gry, a nazwa użytkownika Windows
w ścieżkach jest zamaskowana. Dołącz go do zgłoszenia i napisz, co się stało.

## Wersja gry

Klient jest sprawdzony tylko w wybranych wersjach gry. W innej launcher go nie załaduje i wypisze sumę pliku gry.
Zwykle trzeba poczekać na nową wersję MDMP. Można spróbować mimo to (`--any-game`), ale gra może się wysypać.

## Kod źródłowy i licencja

MDMP jest otwarty (AGPL-3.0 z dopiskami z pliku `NOTICE` obok programów). Kod źródłowy i oryginalny projekt:
https://github.com/Joe13PL/MedievalDynastyMP
