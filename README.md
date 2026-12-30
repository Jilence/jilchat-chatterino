# JilChat Desktop

[![Download](https://img.shields.io/badge/Download-JilChat-6366f1?style=flat-square)](https://jiltv.app/)
[![Rust](https://img.shields.io/badge/Rust-Native_Engine-black?style=flat-square&logo=rust)](https://www.rust-lang.org/)
[![JilTV](https://img.shields.io/badge/JilTV-Integration-8b5cf6?style=flat-square)](https://jiltv.app/)

JilChat Desktop is a Twitch chat client based on Chatterino, featuring a native Rust engine, GPU-accelerated chat rendering, and integrated support for JilTV.

The project extends Chatterino with its own features, performance improvements, and selected functionality from other community-maintained forks.

## Features

- Native Rust engine for chat processing
- GPU-accelerated chat rendering using wgpu
- JilTV emotes, paints, and badges
- JilChat badges
- 7TV name paints and personal emotes
- Animated profile avatars
- High-resolution emotes (4x)
- Additional features from community-maintained Chatterino forks

## Architecture

JilChat Desktop extends the existing C++ and Qt codebase with two native Rust components.

### jiltv-core

The core engine handles chat message parsing and emote indexing.

- Zero-copy IRC parsing
- SIMD-accelerated parsing
- Optimized emote lookup
- Integrated into the chat message processing pipeline

### jiltv-render

The rendering engine is built on [wgpu](https://github.com/gfx-rs/wgpu) and provides hardware-accelerated chat rendering.

Supported graphics backends:

- DirectX 12
- Vulkan
- Metal

Both Rust components are integrated into the CMake build system and compiled automatically when Cargo is available.

## Downloads

The latest JilChat Desktop builds are available at [jiltv.app](https://jiltv.app/).

Navigate to the **Get JilTV** section and select your operating system.

### Windows

Download and run the `.exe` installer.

If required, install the [Microsoft Visual C++ Redistributable](https://aka.ms/vs/17/release/vc_redist.x64.exe).

## Building

In addition to the existing Chatterino build dependencies, building the native engine requires the [Rust toolchain](https://rustup.rs/).

Clone the repository with its required submodules:

```sh
git clone --recurse-submodules <repository-url>
```

For existing clones, initialize and update the submodules:

```sh
git submodule update --init --recursive
```

Platform-specific build instructions:

- [Windows](BUILDING_ON_WINDOWS.md)
- [Windows with vcpkg](BUILDING_ON_WINDOWS_WITH_VCPKG.md)
- [Linux](BUILDING_ON_LINUX.md)
- [macOS](BUILDING_ON_MAC.md)
- [FreeBSD](BUILDING_ON_FREEBSD.md)

### AVIF Support

If a static build of `libavif` is unavailable, the bundled AVIF plugin can be disabled by defining `CHATTERINO_NO_AVIF_PLUGIN` in CMake.

Alternatively, an installed `qavif.so` plugin from [KDE kimageformats](https://invent.kde.org/frameworks/kimageformats) can provide AVIF support.

## Development

### Code Style

The C++ codebase uses [clang-format](https://clang.llvm.org/docs/ClangFormat.html). The configuration is available in [`.clang-format`](.clang-format).

### Git Blame

To exclude large formatting commits from Git blame:

```sh
git config blame.ignoreRevsFile .git-blame-ignore-revs
```

### Documentation

Additional documentation for the underlying Chatterino codebase is available through the following resources:

- [Chatterino Wiki](https://wiki.chatterino.com)
- [Contribution Guidelines](https://wiki.chatterino.com/Contributing%20for%20Developers/)
- [Doxygen Documentation](https://doxygen.chatterino.com)

## Related Projects

| Project                      | Description                            |
| ---------------------------- | -------------------------------------- |
| [JilTV](https://jiltv.app/)  | Emote and chat customization platform  |
| [JilChat](https://jil.chat/) | Mobile chat client for iOS and Android |

## Issues

Please report bugs, crashes, and feature requests through the issue tracker of this repository.

## Acknowledgements

JilChat Desktop is based on [Chatterino 2](https://github.com/Chatterino/chatterino2) and [Chatterino7](https://github.com/SevenTV/chatterino7), with additional contributions and features originating from the following projects:

- [Technorino](https://github.com/2547techno/technorino)
- [chatterino7 by itzAlex](https://github.com/itzAlex/chatterino7)
- [Moltorino7](https://github.com/EEVA-inc/Moltorino7)
- [Leafyrino](https://leafyrino.leafyzito.dev/)

JilChat Desktop is independently maintained and is not affiliated with Chatterino or 7TV.

## License

The original Chatterino codebase and third-party contributions remain subject to their respective licenses.

`jiltv-core` and `jiltv-render` are Copyright © 2026 [JilTV](https://jiltv.app/) and licensed under the Apache License 2.0.
