# Argon2 reference implementation (20190702) in MDMP

- Source: `https://github.com/P-H-C/phc-winner-argon2/archive/refs/tags/20190702.tar.gz`, the release tag at commit
  `62358ba2123abd17fccf2a108a301d4b52c01a7c`. GitHub publishes no checksum for such an archive; every file in it was
  compared with the git blob of that commit (all 64 equal) before these 15 were copied.
- CC0 1.0 or Apache-2.0 (`LICENSE`).
- Unchanged files. Built without threads (one lane). Server only, used by `server/core/passwords.cpp`.
