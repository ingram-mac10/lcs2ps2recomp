# lcs-recomp

An early-stage, Linux-only static recompilation of the PS2 version of GTA: Liberty City Stories. **Early
and incomplete**: the first mission can be finished, saved and loaded again; nothing after it is tested.

The launcher does everything from your disc on: `python3 tools/build.py --launcher`, then `./LCSLauncher`
([docs/LAUNCHER.md](docs/LAUNCHER.md)). Without it: [Build by hand](#build-by-hand). F2 (or Back + Start
held on a gamepad) opens the settings: window, resolution (1x to 8x), aspect ratio (4:3 to 32:9), HUD
placement, anti-aliasing, texture filtering, 30 or 60 pictures a second, volumes, controls. Alt+Enter is full screen.
F5 (or Back + RB) opens the trainer, F6 (or Back + LB) its free camera ([docs/TRAINER.md](docs/TRAINER.md)); nothing in it is on when the game starts.
The city, cars and people are drawn without the VU1; `PS2X_HLE=0` or the settings switch back (docs/game-internals.md). The mouse
turns the camera, WASD move and drive, Escape is the pause menu, F3 shows the speed; a gamepad works as a DualShock 2. All
defaults: [docs/CONTROLS.md](docs/CONTROLS.md).

You need your own disc. This repository holds no game code or data, and `.gitignore` blocks ISOs, executables, IOP
modules, generated C++, disassembly and extracted assets. Never commit any of them.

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
| `third_party/PS2Recomp` | The recompiler and PS2 runtime, with local changes (`docs/PS2RECOMP_PATCHES.md`) |
| `src/` | Host side: Vulkan and null render backends, SDL3 platform layer, movies, sound, settings, debugging |
| `launcher/` | The launcher, a program of its own (`docs/LAUNCHER.md`) |
| `tools/` | Python tools. `lcs_disc.py` reads the disc; the analysis and recompile scripts target LCS |
| `game/lcs/` | Function map and recompiler config for LCS (addresses only); `overrides.toml` is the hand-made part |
| `docs/game-internals.md` | What is known about the executable, and how it was found |

## Build by hand

Needs Linux on x86-64 with AVX2, Python 3, CMake, Ninja and clang / lld 19 or newer; `tools/build.py` names what is missing. SDL,
Dear ImGui and the Vulkan headers are fetched by CMake. A build takes about 3 GB of disk.

```bash
python3 tools/build.py --recompile "/path/to/your.iso" --opt lto --install   # disc -> C++ -> play/lcs
./play.sh "/path/to/your.iso"
```

`--opt none` instead of `--opt lto` builds faster and plays slower. After a change to the source the same without
`--recompile ...` is enough. The build before is kept: `./play.sh --previous` switches to it, and again to return. Saves go to
`userdata/`.

The same with CMake alone:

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

A new function map also needs Ghidra and the analyzer: see `docs/TOOLS.md`.

## Left over from the imported build scripts

- `tools/build.py` still has Windows, macOS and `--opt pgo` paths; what they call is not here.
- The Metal shader text (`src/render/shaders/compiled/msl`) and `tools/hlsl_msl.py` stay: the shader check hashes them.
- Environment variables that began with `VCS_` begin with `LCS_`; the old names still work.

## Credits and licence

Based on [gta-vcs-recomp](https://github.com/gothamor/gta-vcs-recomp) by gothamor and contributors, commit
`826fa832596f946563b9fd7c8beee5d32df2a5c4`, copied and modified from 2026-12-27 on. It is built on PS2Recomp
(`third_party/PS2Recomp`, with its own README and LICENSE).

GPL-3.0, like the original: see [LICENSE](LICENSE); all notices are in [THIRD_PARTY.md](THIRD_PARTY.md). Not affiliated with Rockstar Games, Take-Two or Sony.
