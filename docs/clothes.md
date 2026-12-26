# Clothes and armour from Blender

A server can have **its own models of clothes and armour**, made in Blender, without Unreal Engine and without `.pak`
packages. A model is a `.glb` file (glTF 2.0 binary) among a resource's files (`<file>`). The client downloads it like any
other file, and the game draws it on the character: it moves with the body, because it is bound to the bones of its
skeleton. The player sees it (in third person), and so does everyone who sees them.

```xml
<file src="models/kirys.glb" />
```

```lua
setPlayerClothing(player, { "models/kirys.glb" })  -- up to 4 models at once; false: nothing
```

An example in the `rp` gamemode: the item **Kirys** (cuirass) in `rp_inventory` (`look = "models/kirys.glb"` in
`items.lua`). Put on in the inventory it shows the model, taken off it hides it. Every item with a `slot` and a `look`
works this way. The game's clothes (shirt, trousers, shoes and others with `outfit` in `items.lua`) are shown by the game
itself: `setPlayerOutfit` in [Lua](lua.md).

The second example is the **backpack** (`look = "models/plecak.glb"`, place `backpack`), made from someone else's model
(Sketchfab, CC BY 4.0) with [`tools/blender/make_backpack.py`](../tools/blender/make_backpack.py). The script turns and
scales the model onto the template's back, removes its stiff straps and lays new ones: in an arc over the shoulder,
straight down across the chest and under the armpit to the bottom of the backpack. It also reduces the number of
triangles, darkens the picture (the game shows it lighter than Blender) and optionally renders a preview of the character
with the backpack (`preview`):

```
blender --background --python tools/blender/make_backpack.py -- mdmp_skeleton.glb plecak_z_sketchfab.glb plecak.glb preview
```

Someone else's model may be put on a server only when its licence allows it. CC BY requires crediting the author, which
is why a file with the author and licence lies beside the model.

## How to make a model

1. **The character template** `mdmp_skeleton.glb`: the character's skeleton (150 bones in the reference pose) and
   reference meshes `Reference_*` (body, shirts, trousers, shoes) to model on. It is made from the game, from your copy,
   with [`tools/skeleton_template.py`](../tools/skeleton_template.py) from a `skeleton.json` file. For now only the
   research client writes that file (`do model.skeleton 0`). We do not hand out the template, because it contains the
   game's models.
2. **Blender:** File > Import > glTF 2.0, the template. Model on the reference meshes. The mesh needs vertex groups named
   like the bones (`Pelvis`, `spine_01`…`spine_03`, `clavicle_l`, `upperarm_r`…) and an Armature modifier on the
   template's skeleton (simplest: Ctrl+P > With Automatic Weights). One material with a Base Color picture (PNG or JPEG,
   packed in the file).
3. **Export:** delete the `Reference_*` meshes, then File > Export > glTF 2.0, format **glTF Binary (.glb)**, with
   Skinning, without animations.

An example without clicking, from code: [`tools/blender/make_test_armour.py`](../tools/blender/make_test_armour.py). It
makes a cuirass fitted to the template's shirt (2 cm above it) with its own texture:

```
blender --background --python tools/blender/make_test_armour.py -- mdmp_skeleton.glb kirys.glb
```

## What the client accepts

The file comes from a server, so the client checks every number and every offset in it. What it does not know, it rejects
as a whole:

- up to 16 MB, 200 000 vertices, 1 200 000 indices (triangles), 1024 bones in the skin, 255 different bones in one model;
- only meshes of nodes with a skin (`skin`); only triangles; positions, normals (without them computed from the
  triangles), the first UV set, 4 bones and weights per vertex;
- no external files, required extensions (`extensionsRequired`), sparse data (`sparse`) or morphs;
- picture: PNG or JPEG up to 4096 pixels a side, from the first material. A larger or other one is skipped, and the model
  is left without it.

A bone the character does not have hangs on the nearest known parent bone (as a last resort on `Root`), and the client
writes that into its log.

## Limitations (alpha version)

- The model has one material of the game (cloth with the model's picture). Metal therefore looks lighter than in Blender.
- The model does not take off the game's clothes by itself. In `rp` an item with a model takes a place on the body
  (cuirass: torso), so it takes off what was there (the shirt), and the body shows bare there (`setPlayerOutfit`). Without
  that the body and the clothes underneath stay, and the model must lie on them, not inside them.
- The client builds the mesh with the engine's functions at addresses from the game's symbol file, only for the
  [tested game version](game-versions.md). In another version models are not seen (an entry in the client's log), and the
  rest works.
- The template is male. On a female body the model bends with the bones, but may not fit.
