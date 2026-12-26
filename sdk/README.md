# Editor definitions (LuaLS)

[`library\mdmp.lua`](library/mdmp.lua) describes all the server's functions and events for the
[Lua Language Server](https://luals.github.io/) (in VS Code: the "Lua" extension by sumneko). The editor then completes
names, arguments and results. The file is not run.

1. Install the "Lua" extension (on your own; MDMP does not ship it).
2. Copy [`.luarc.json`](.luarc.json) into the folder you open in the editor (e.g. the server's folder), and set
   `workspace.library` in it to the path of `sdk/library`, e.g. `["sdk/library"]`.

`.luarc.json` also switches off what the server's sandbox does not have (`io`, `package`, `debug`).

That it matches the server (the same functions and events, nothing more) is checked by the `test_coverage` test. The
test does not check argument types, and the definitions **have not yet been tried** in LuaLS itself.
