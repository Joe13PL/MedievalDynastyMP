# FreeType 2.14.3 in MDMP

- Source: `https://github.com/freetype/freetype`, tag `VER-2-14-3`, commit `0a0221a1347e2f1e07c395263540026e9a0aa7c7`.
- Dual licence; MDMP uses it under the **FreeType License (FTL)**, not the GPL. `LICENSE.TXT` explains the choice. The
  FTL's own text, `docs/FTL.TXT`, is **not in this copy yet**: add it before the project or a build of it is given to
  anybody. Builds carry the credit the FTL asks for (`../freetype-NOTICE.txt`).
- No file is changed. The files came from an earlier copy of this release on this computer; every one's git blob
  checksum was compared with the release's commit before it was added here. Three files of that copy that are not in the
  commit (`include/dlg/`, `src/dlg/`) were left out.
- Kept: `CMakeLists.txt`, `LICENSE.TXT`, `README`, `modules.cfg`, `include/`, `src/`, `builds/cmake/`,
  `builds/windows/`, and `builds/unix/configure.raw` (the build reads the version from it).
- Built by its own CMake files, static, without zlib, bzip2, libpng, HarfBuzz and Brotli of its own finding.
- Client only. It reads fonts of Windows and fonts a server sends.
