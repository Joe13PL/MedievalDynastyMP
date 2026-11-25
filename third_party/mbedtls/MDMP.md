# Mbed TLS 4.1.2 LTS in MDMP

- Source: the official release archive
  `https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-4.1.2/mbedtls-4.1.2.tar.bz2`
  (6 552 353 bytes, SHA-256 `392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126`, checked before unpacking).
- License: Apache-2.0 OR GPL-2.0-or-later (`LICENSE`); MDMP uses it under Apache-2.0.
- No file's content is changed. The configuration is the library's default.
- Kept: `CMakeLists.txt`, `LICENSE`, `cmake`, `doxygen`, `include`, `library`, `pkgconfig`, `scripts`, the (empty)
  `framework/CMakeLists.txt`, and of `tf-psa-crypto` the same kinds of folders plus `core`, `dispatch`, `drivers`,
  `extras`, `platform`, `utilities`. Left out: tests, programs, documents, the test framework.
- Built from our `CMakeLists.txt` (libraries only, no generated files, no tests). Used by `shared/secure_transport.cpp`.
- To update: take a newer 4.1.x release archive, check its SHA-256, replace these folders, build and run all tests.
