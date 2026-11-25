# FreeType 2.14.3 in MDMP

- Source: `https://github.com/freetype/freetype`, tag `VER-2-14-3`, commit `0a0221a1347e2f1e07c395263540026e9a0aa7c7`.
- Dual licence; MDMP uses it under the **FreeType License (FTL)**, `docs/FTL.TXT`, not the GPL (`LICENSE.TXT` explains
  the choice; the GPL's text, `docs/GPLv2.TXT`, which it names, is not here). A build carries the FTL and the credit it
  asks for (`../freetype-NOTICE.txt`).
- No file is changed. The files came from an earlier copy of this release on this computer; every one's git blob
  checksum was compared with the release's commit before it was added here. Three files of that copy that are not in the
  commit (`include/dlg/`, `src/dlg/`) were left out. `docs/FTL.TXT` was downloaded from the commit (6 743 B, blob
  `b9e8cbd66ffff526113350953f4a2f4252a92f49`).
- Kept: `CMakeLists.txt`, `LICENSE.TXT`, `README`, `modules.cfg`, `include/`, `src/`, `builds/cmake/`,
  `builds/windows/`, `builds/unix/configure.raw` (the build reads the version from it) and, of `docs/`, only `FTL.TXT`.
  The rest of the release is left out.
- Built by its own CMake files, static, without zlib, bzip2, libpng, HarfBuzz and Brotli of its own finding.
- Client only. It reads fonts of Windows and fonts a server sends.
