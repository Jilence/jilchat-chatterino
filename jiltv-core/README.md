# jiltv-core

JilTV's native core, written in Rust. Copyright 2026 JilTV
(<https://jiltv.app>), licensed under Apache-2.0 (`LICENSE`).

Anyone who uses jiltv-core or code derived from it must keep `NOTICE` and show
its attribution, including the link to <https://jiltv.app>, in their
documentation and about/credits screen.

## Contents

| Module   | What it does                                                                                                           | Used by JilChat                                                |
| -------- | ---------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------- |
| `irc`    | Zero-copy IRC line scanner (SIMD delimiter search via `memchr`). Same results as libcommuni's parser, quirks included. | every IRC line (`cmake/LibCommuni.cmake`)                      |
| `emotes` | Immutable UTF-16 emote-name index (one arena + open addressing).                                                       | JilTV global, channel and personal emotes (`JiltvEmoteLookup`) |
| `ffi`    | C ABI, `include/jiltv_core.h`                                                                                          |                                                                |

No Qt dependency, no threads, no global state, one dependency (`memchr`), so
the same code can back the mobile clients.

## FFI rules

- Pointers are borrowed for one call. Only `JiltvEmoteIndex` handles are owned
  by the caller and released with `jiltv_emote_index_free`; memory is never
  freed by the other language.
- Release builds use `panic = "abort"`: nothing unwinds into C++.
- `unsafe` is limited to `src/ffi.rs` (slice construction from C pointers).

## Building

CMake builds it automatically (`cmake/JiltvCore.cmake`, option `JILTV_CORE`,
default on when cargo is found). Standalone:

    cargo test --release
    cargo build --release          # target/release/jiltv_core.lib / libjiltv_core.a
    cargo build --profile max      # fat LTO

## Runtime switches (for A/B comparisons)

- `JILTV_CORE_IRC=cpp` uses the C++ scanner twin (`cmake/libcommuni/irc_scan_cpp.hpp`).
- `JILTV_CORE_EMOTES=cpp` looks JilTV emotes up in the C++ map.
