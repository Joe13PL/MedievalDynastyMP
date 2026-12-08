# Ubrania i zbroje z Blendera

Serwer może mieć **własne modele ubrań i zbroi**, zrobione w Blenderze, bez Unreal Engine i bez paczek `.pak`. Model
to plik `.glb` (glTF 2.0 binarny) wśród plików zasobu (`<file>`). Klient pobiera go jak każdy inny plik, a gra rysuje go
na postaci: porusza się z ciałem, bo jest przypisany do kości jej szkieletu. Widzi go sam gracz (w trzeciej osobie)
i każdy, kto go widzi.

```xml
<file src="models/kirys.glb" />
```

```lua
setPlayerClothing(gracz, { "models/kirys.glb" })  -- do 4 modeli naraz; false: nic
```

Przykład w gamemodzie `rp`: przedmiot **Kirys** w `rp_inventory` (`look = "models/kirys.glb"` w `items.lua`). Założony
w ekwipunku pokazuje model, zdjęty go chowa. Każdy przedmiot z `slot` i `look` działa tak samo. Ubrania z gry (koszula,
spodnie, buty i inne z `outfit` w `items.lua`) pokazuje sama gra: `setPlayerOutfit` w [Lua](lua.md).

Drugi przykład to **plecak** (`look = "models/plecak.glb"`, miejsce `backpack`), zrobiony z cudzego modelu
(Sketchfab, CC BY 4.0) narzędziem [`tools/blender/make_backpack.py`](../tools/blender/make_backpack.py). Skrypt obraca
i skaluje model na plecy szablonu, zdejmuje jego sztywne szelki i kładzie nowe: łukiem przez bark, prosto w dół przez
pierś i pod pachą do dołu plecaka. Do tego zmniejsza liczbę trójkątów, przyciemnia obraz (gra pokazuje go jaśniej niż
Blender) i opcjonalnie robi podgląd postaci z plecakiem (`preview`):

```
blender --background --python tools/blender/make_backpack.py -- mdmp_skeleton.glb plecak_z_sketchfab.glb plecak.glb preview
```

Cudzy model wolno dać na serwer tylko wtedy, gdy licencja na to pozwala. CC BY wymaga podpisu autora, dlatego obok
modelu leży plik z autorem i licencją.

## Jak zrobić model

1. **Szablon postaci** `mdmp_skeleton.glb`: szkielet postaci (150 kości w pozie odniesienia) i siatki odniesienia
   `Reference_*` (ciało, koszule, spodnie, buty), na których się modeluje. Powstaje z gry, z Twojej kopii, narzędziem
   [`tools/skeleton_template.py`](../tools/skeleton_template.py) z pliku `skeleton.json`. Ten plik zapisuje na razie
   tylko klient badawczy (`do model.skeleton 0`). Szablonu nie rozdajemy, bo zawiera modele z gry.
2. **Blender:** File > Import > glTF 2.0, szablon. Modeluj na siatkach odniesienia. Siatka potrzebuje grup wierzchołków
   nazwanych jak kości (`Pelvis`, `spine_01`…`spine_03`, `clavicle_l`, `upperarm_r`…) i modyfikatora Armature na
   szkielecie szablonu (najprościej: Ctrl+P > With Automatic Weights). Jeden materiał z obrazkiem Base Color (PNG albo
   JPEG, spakowany w pliku).
3. **Eksport:** usuń siatki `Reference_*`, potem File > Export > glTF 2.0, format **glTF Binary (.glb)**, z Skinning,
   bez animacji.

Przykład bez klikania, z kodu: [`tools/blender/make_test_armour.py`](../tools/blender/make_test_armour.py). Robi kirys
dopasowany do koszuli z szablonu (2 cm nad nią) z własną teksturą:

```
blender --background --python tools/blender/make_test_armour.py -- mdmp_skeleton.glb kirys.glb
```

## Co klient przyjmie

Plik przychodzi z serwera, więc klient sprawdza w nim każdą liczbę i każde przesunięcie. Czego nie zna, odrzuca w
całości:

- do 16 MB, 200 000 wierzchołków, 1 200 000 indeksów (trójkąty), 1024 kości w skórze, 255 różnych kości w jednym modelu;
- tylko siatki węzłów ze skórą (`skin`); tylko trójkąty; pozycje, normalne (bez nich liczone z trójkątów), pierwszy
  zestaw UV, 4 kości i wagi na wierzchołek;
- bez zewnętrznych plików, rozszerzeń wymaganych (`extensionsRequired`), danych rzadkich (`sparse`) i morfów;
- obrazek: PNG albo JPEG do 4096 pikseli na bok, z pierwszego materiału. Większy albo inny jest pomijany, a model
  zostaje bez niego.

Kość, której postać nie ma, wisi na najbliższej znanej kości rodzica (w ostateczności na `Root`), a klient zapisuje
to w swoim dzienniku.

## Ograniczenia (wersja alfa)

- Model ma jeden materiał gry (tkanina z obrazkiem modelu). Metal wygląda przez to jaśniej niż w Blenderze.
- Model nie zdejmuje sam ubrania z gry. W `rp` przedmiot z modelem zajmuje miejsce na ciele (kirys: tułów), więc
  zdejmuje to, co tam było (koszulę), a ciało pokazuje się tam gołe (`setPlayerOutfit`). Bez tego ciało i ubranie
  pod spodem zostają, a model musi leżeć na nich, a nie w nich.
- Klient buduje siatkę funkcjami silnika pod adresami z pliku symboli gry, tylko dla [sprawdzonej wersji
  gry](game-versions.md). W innej wersji modeli nie widać (wpis w dzienniku klienta), a reszta działa.
- Szablon jest męski. Na ciele kobiecym model wygina się za kośćmi, ale może nie pasować.
