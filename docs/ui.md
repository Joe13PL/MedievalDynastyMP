# Server windows (RmlUi)

**State:** windows are drawn **in the game** and react to mouse and keyboard; they also work in the preview program
`mdmp_ui_preview` and in tests. Checked in the game on one computer
([windows](roadmap.md#s3b-okna-w-grze-2026-11-26), [keys, Enter, blocking and errors](roadmap.md#m6-okna-w-grze-klawisze-i-błędy-2026-11-26);
the roadmap is in Polish).

Windows are [RmlUi 6.3](https://mikke89.github.io/RmlUiDoc/) documents (`.rml` with `.rcss` sheets, similar to HTML and
CSS). There are no scripts in them: what is seen and when is decided by Lua on the server.

## In the game

- When the server shows a **modal** window, mouse and keyboard belong to the windows: the game gets no presses, mouse
  movement or camera turning. It always gets **releases** of keys and buttons, so that nothing stays pressed in it.
  Alt+Tab, Alt+F4 and other system shortcuts work as usual.
- For the time of a modal window the character in the world **does not walk and the camera does not turn** also when the
  movement would come another way than the window (e.g. from a gamepad): the client switches on `SetIgnoreMoveInput` and
  `SetIgnoreLookInput` in the game, and gives them back once the window is gone (also after `F10`).
- **F10** is the player's emergency exit: it hides the windows and gives control to the game; a second F10 brings them
  back. It works regardless of the server's scripts.
- The game hides the Windows cursor, so with modal windows the client **draws its own**.
- After losing the server the client shows **its own** window (`client/game/own_windows.h`), which the server does not send
  and cannot replace; it appears also after the windows were hidden with `F10`.
- The size of windows depends on the height of the picture: `1dp` is 1 pixel at 1080 lines, 2 pixels at 2160 (the preview
  without the game takes the scaling from the Windows settings).
- Ctrl+C, Ctrl+X and Ctrl+V in fields use the Windows clipboard.
- **Gamepad:** windows cannot be used with it. With a modal window movement and camera are blocked, but the game may still
  get **gamepad buttons** (e.g. jump or the game menu). **Not checked** with a gamepad.
- Scripts can [listen to keys](lua.md#klawisze) (`bindKey`), e.g. to open a window.

## Files

- A window and everything it uses has to be listed in `meta.xml` as `<file>`. A player downloads only these files.
- Types: `.rml .rcss .png .jpg .jpeg .webp .tga .ttf .otf`, and `.glb` for clothing models ([clothes](clothes.md)). Names:
  lower case letters, digits, `_ - .`.
- Paths in a window are relative (`style.rcss`, `../img/icon.png`). A window cannot reach the player's disk or the
  internet: nothing exists outside the files of the server's list.
- Pictures: PNG and JPEG; WebP only when Windows has its decoder; TGA only uncompressed 24 or 32 bit. At most 4096 × 4096.
- The default font is Windows' `Segoe UI`. Your own `.ttf`/`.otf` from a `<file>` are available in the style under their
  family name.

## Showing

```lua
showUI(player, "ui/shop.rml", { modal = true, data = { title = "Shop", goods = {} } })
setUIData(player, "ui/shop.rml", { goods = list })
hideUI(player, "ui/shop.rml")
```

- **`modal = true`** (default): the window gets mouse and keyboard. When there are several modal windows, only the newest
  one.
- **`modal = false`** (e.g. a status bar): lies under the modal windows and **gets no mouse or keyboard**.
- A repeated `showUI` of the same file replaces the window and puts it on top. At most 32 windows at once.

## Data

`<body data-model="server">` connects a window to the server's data:

```html
<h1>{{ title }}</h1>
<div data-for="item : goods">{{ item.name }}: {{ item.price }}</div>
<p data-if="goods.size == 0">Empty.</p>
```

- The data is a Lua table with names (JSON, limit 256 KB). Top level names should be ordinary identifiers.
- **`setUIData` replaces only the given names**, the rest stays. `nil` cannot be sent: to clear something send `""`,
  `false` or an empty table.
- **Give in `showUI` all the names the window uses.** A name that appears only later causes the window to be loaded again
  (typed text stays, scrolling and selection do not).
- Data is always text: a nick `<button ...>` is only displayed.

> **Do not use `data-rml` with text that comes from players** (nicks, chat, descriptions). This attribute makes RmlUi treat
> the value as window code. Another player could put in a button that, when clicked, sends an action **as you**.

## Clicks and forms

Clicking an element with `data-action="x"` (or anything inside it) calls `onPlayerUIEvent(file, "x", values)` on the
server. `values` are the `input`, `select` and `textarea` fields **of this window** that have a `name`:

- checkboxes and radio buttons only when checked (`value` or `on`), `disabled` fields not at all;
- an element with `disabled` does nothing;
- limits: 64 fields, name 64 bytes, value 2048 bytes (a longer one is cut), action name 64 bytes;
- a script never gets fields whose name starts with `password` ([login window](lua.md#konta-uprawnienia-bany)).

**Enter** in a single-line field (`text`, `password`) sends the action of the nearest `data-submit`: from the field itself
or from the element it lies in (e.g. `<div data-submit="sign_in">`). In a `textarea` Enter is a new line. Without
`data-submit` Enter sends nothing, and held down it sends once.

**Esc** in a modal window sends the action of `data-cancel` (from the focused element or one above it). For it to work also
after a click outside a field, put it on `<body>`. The game menu does not open then: the window has the keyboard.
**`autofocus`** on a field gives it focus as soon as the window is shown.

```html
<div data-submit="sign_in">
  <input type="text" name="name" /> <input type="password" name="password" />
  <button data-action="sign_in">Enter</button>
</div>
```

**A button in a list row** carries the number in the action's name: `data-attr-data-action="'pick_' + thing.id"` (send the
numbers from Lua as text), and the script reads it with `action:match("^pick_(%d+)$")`. Example:
[the `rp` inventory](../server/resources/rp_inventory/ui/inventory.rml).

Put row-dependent `data-attr-...` and `data-class-...` on an element **inside** the one with `data-for`: otherwise, when
the list gets shorter, RmlUi may ask about a removed position and write a warning into the window errors.

From one player the server accepts at most **20 window events per second** (40 at once); the excess is ignored.

The server accepts events only from windows it showed itself. **The values are untrusted**: a modified client can send
anything, also from a button that is not in the window. Check in Lua whether the player is allowed.

## Looks

RmlUi has no built-in style, so the client adds a small basic one under your sheet: `div`, `p`, headings, lists and tables
are laid out as in HTML, and fields, buttons, drop-down lists and scroll bars are visible. Your rules win if they are at
least as specific (for text fields `input.text`, not just `input`).

- Give sizes in `dp`, so that the window scales with the screen.
- This is not a browser: not all CSS properties exist. RCSS is described in the RmlUi documentation.

## Window errors

Window errors (what RmlUi cannot read in `.rml` and `.rcss`, missing variables in the data, a refusal to show a window or
accept data, a bad file list) are always written by the client into `client.log`. A server's author can also see them on
the screen: `setPlayerFeature(player, "uierrors", true)` (in the `welcome` example the setting `uiErrors`, e.g.
`setting welcome.uiErrors true` in `server.cfg`).

- The list lies in the top left corner, above all windows, and **gets no mouse or keyboard**.
- It shows the last 8 different errors (repeated ones with a count) and their number. Lines with a place in an expression
  (`^`) are only in `client.log`.
- A new file list (e.g. after restarting a resource with a changed window) clears the errors.
- There are no server Lua errors here: they are in the server's console.

## Preview without the game

`mdmp_ui_preview` (in the `tools` package; after building from source in `dist\tools\`) shows windows in DirectX 12.
Resizing, mouse and keyboard work.

A resource by itself, with your data (nothing goes to a server; actions are printed in the console):

In the folder with the `tools` package beside the server package (from source: `dist\tools\` and `dist\server\`):

```powershell
.\mdmp_ui_preview.exe --resource ..\MDMP-server\resources\welcome --data-file data.json
```

When the resource has several windows, pick one: `--window ui/shop.rml`. `data.json` is what you would give in `data`, e.g.
`{"name":"Jagna","online":3,"clicks":0}`.

With a running server, as a player who has only the interface (data and actions are real, scripts react):

```powershell
.\mdmp_ui_preview.exe --server 127.0.0.1:7777 --name Preview
```

The preview remembers server keys separately (`%TEMP%\mdmp_ui_preview\known_servers.txt`).

| Option | Meaning |
|---|---|
| `--size 1280x720` | size of the window's inside in pixels |
| `--scale 1.5` | how many pixels `1dp` has (by default what Windows says about the screen) |
| `--script "..."` | runs commands one after another and ends, for checking without hands. Separated by `;`: `wait:MS`, `size:WIDTHxHEIGHT`, `minimize`, `maximize`, `restore`, `click:SELECTOR`, `type:TEXT`, `key:enter\|tab\|backspace\|delete\|end`, `text:SELECTOR`, `window:RESOURCE:FILE` (waits until the window shows), `shot:FILE.png`, `quit` |

The value of a field whose name starts with `password` is printed as `***`. Exit code: 0, 1 (bad arguments or no start), 2
(the server ended the connection), 3 (a script command failed).

What the preview will not show: the game underneath, or how mouse and keyboard will be shared with the game.

## For client authors

[`client/ui/ui_runtime.h`](../client/ui/ui_runtime.h) does not depend on graphics (it gets an RmlUi renderer from
outside), [`ui_dx12.h`](../client/ui/ui_dx12.h) is the DirectX 12 renderer from RmlUi plus pictures through Windows (WIC).
Tests: [`test_ui.cpp`](../tests/test_ui.cpp).

**How windows get onto the game's picture:**

1. [`present_hook`](../client/game/present_hook.h) replaces entries in the method tables of DXGI and Direct3D (`Present`,
   `ResizeBuffers`, `ExecuteCommandLists`). It does not change code. It reads the swapchain's command queue from its
   memory, at the place where its own trial swapchain keeps it, and trusts it only when it has seen it at work. DXGI gives
   no other way, and the swapchain's buffer may be written only from that queue.
2. [`overlay`](../client/game/overlay.h) records its own command list for every frame of the game's window and keeps
   nothing of the game between frames.
3. [`game_ui`](../client/game/game_ui.h): RmlUi runs only on the thread that presents the frames. The RmlUi renderer in
   "host mode" (our change, [`third_party/rmlui`](../third_party/rmlui/MDMP.md)) draws the windows into its own texture,
   and a small compositor puts it onto the frame in its format and draws the cursor.

Tests without the game: [`test_present_hook.cpp`](../tests/test_present_hook.cpp) and
[`test_game_ui.cpp`](../tests/test_game_ui.cpp) (a fake game with its own swapchain, reading the frame's pixels).
