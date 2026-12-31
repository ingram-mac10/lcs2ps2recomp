# Developing

Building and playing: [README](../README.md). How things were found and decided: [game-internals.md](game-internals.md),
[DECISIONS.md](DECISIONS.md).

## Target disc

| | |
|---|---|
| Release | USA (NTSC), `SLUS_214.23`, version 1.01 |
| Boot ELF | 2,994,708 bytes, SHA-1 `9b021b4c4e42087bb9b374709f26cf67744b75ab` |
| Entry point | `0x001C6A60` |
| Load segment | one, at `0x00100000`: `0x2D93C4` bytes in the file, `0x573168` in memory |
| Symbols | none (section headers are present) |

Check a disc with `python3 tools/lcs_disc.py check <iso>`. Other releases (Europe is `SLES_541.35`)
have a different executable and are not supported.

## Layout

| Path | What |
|---|---|
| `third_party/PS2Recomp` | The recompiler and PS2 runtime, with local changes (`PS2RECOMP_PATCHES.md`) |
| `src/` | Host side: Vulkan and null render backends, SDL3 platform layer, movies, sound, settings, debugging |
| `launcher/` | The launcher, a program of its own (`LAUNCHER.md`) |
| `tools/` | Python tools. `lcs_disc.py` reads the disc; the analysis and recompile scripts target LCS |
| `game/lcs/` | Function map and recompiler config for LCS (addresses only); `overrides.toml` is the hand-made part |
| `game-internals.md` | What is known about the executable, and how it was found |

## Build with CMake alone

```bash
python3 tools/recompile.py "/path/to/your.iso"
cmake -S . -B build/lto -G Ninja -DCMAKE_BUILD_TYPE=Release -DPS2X_LTO=THIN \
  -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20
cmake --build build/lto --target ps2EntryRunner
./play.sh --update                  # build/lto -> play/lcs
```

## Recompile

```bash
python3 tools/recompile.py ISO      # disc -> generated/ee
python3 tools/compile_generated.py  # compiles it to objects, as a check; no program comes out
```

## Boot test

```bash
cmake -S . -B build/headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DLCS_HEADLESS=ON -DLCS_BUILD_TOOLS=OFF -DPS2X_LTO=OFF \
  -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20
cmake --build build/headless --target ps2EntryRunner
python3 tools/boot_test.py 60 --shots 30,55 --iso <your disc>  # log and pictures in build/run/
```

No window, sound or movies; the logo movies are skipped.

## Speed test

```bash
python3 tools/bench.py NAME --iso <your disc>   # hidden and silent; needs the build in build/windowed
```

A new function map also needs Ghidra and the analyzer: see [TOOLS.md](TOOLS.md).

## Left over from the imported build scripts

- `tools/build.py` still has macOS and `--opt pgo` paths; what they call is not here.
- The Metal shader text (`src/render/shaders/compiled/msl`) and `tools/hlsl_msl.py` stay: the shader check hashes them.
- Environment variables that began with `VCS_` begin with `LCS_`; the old names still work.

## Release

```bash
python3 tools/release.py --out <folder>   # the AppImage, the archive, the Windows zip and their SHA-256
```

From a clean clone. It downloads appimagetool, the AppImage runtime and the libraries once, to `.tools/appimage`. The launcher in it is
built with `LCS_PORTABLE` and must not need a glibc newer than 2.35; `launcher/platform/linux/old_glibc.c` says how. Nothing is
uploaded.

The Windows zip needs llvm-mingw for Linux (20261020, ucrt, x86_64) unpacked in `.tools/windows/linux`, or `LCS_LLVM_MINGW_LINUX` with its
folder. `--only linux` or `--only windows` makes one of them.

## Compile the game for Windows on Linux

```bash
cmake -S . -B build/win-game -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=$PWD/tools/windows_cross.cmake \
  -DPS2X_LTO=OFF
cmake --build build/win-game --target ps2EntryRunner
```

A compile check only: Direct3D's shaders are compiled by Windows' own compiler during the build (`tools/hlsl_dxbc.py`), and here
placeholders take their place, so that program can't draw.
