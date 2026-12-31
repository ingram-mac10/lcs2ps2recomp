# Third-party code and notices

lcs2ps2recomp is licensed under the GNU General Public License, version 3 ([LICENSE](LICENSE)). It is a modified work: it
contains the code below, changed as stated. Each project's own copyright and licence notices stay where they are.

## gta-vcs-recomp (GPL-3.0)

<https://github.com/gothamor/gta-vcs-recomp>, by gothamor and contributors. Copied at commit
`826fa832596f946563b9fd7c8beee5d32df2a5c4` and **modified from 2026-12-27 on** for this game:

- 2026-12-27: the parts that only serve the other game, Windows or macOS left out; disc check, analysis and recompile scripts
  for this disc; every address, offset and code hash found anew
- 2026-12-28: direct drawing, controls, settings, 60 pictures a second, trainer and launcher fitted to this game; names that
  began with `vcs` begin with `lcs` (version 0.1.0)
- 2026-12-29: another picture on the launcher's billboard
- 2026-12-30: AppImage, with its files installed and its tools fitted to this project (version 0.1.1)
- 2026-12-31: its Windows parts brought back and fitted to this game and launcher (version 0.1.2)

The reasons are in [docs/DECISIONS.md](docs/DECISIONS.md).

What comes from it, in whole or in part:

- `src/`: the renderer, Vulkan and Direct3D 11 backends, SDL3 platform layer, settings and their menu, movies, sound, disc reader, crash
  handler, profiler, `main.cpp`
- `src/game/`: `lcs_aim`, `lcs_carcam`, `lcs_display`, `lcs_freecam`, `lcs_frontend`, `lcs_hle_world`, `lcs_hud`, `lcs_input`,
  `lcs_movie`, `lcs_script`, `lcs_trainer`, `lcs_volume`, `lcs_vu0_native`, `lcs_vu_clipper`, `lcs_vu_math`; the kinds of fault and the scaling in
  `lcs_step_timing`. Functions, addresses and offsets were found anew in this game
- `src/ui/trainer_menu`: the look and the way it is used; the entries are for this game
- `src/debug/memory_commands.cpp`: after its `src/debug/rig.cpp`
- `launcher/`: its launcher, for Linux and Windows
- `tools/`: most scripts, `release.py` and `install_files.py` (its `update.py`) among them; `tools/iso9660.py` is the reader from its `tools/vcs_disc.py`
- `CMakeLists.txt` files, `docs/PS2RECOMP_PATCHES.md`, the default controls in `docs/CONTROLS.md`
- the changes to PS2Recomp marked `[gta-recomp]` (below)

Not from it: `src/game/lcs_hooks.cpp`, `src/game/lcs_roach.*`, `src/debug/host_watch.*`, `src/headless/`, `launcher/core/gif.*`,
`launcher/embed.py`, `launcher/compile_shaders.py`, `launcher/make_home_gif.py`, `tools/boot_test.py`, `tools/compile_generated.py`,
`tools/profile_symbols.py`, `game/lcs/`, `docs/game-internals.md`.

Comments that say "the sister game" speak of the game that project is for: the finding was made there and holds here only
where it says so.

## PS2Recomp (GPL-3.0)

<https://github.com/ran-j/PS2Recomp>, in `third_party/PS2Recomp` with its own [LICENSE](third_party/PS2Recomp/LICENSE) and
README, at commit `eb8688b2fd191129f103a39543002c005b33409c` (`UPSTREAM_COMMIT`). **Modified** by gta-vcs-recomp up to its commit
above, then here from 2026-12-27 on: changes are marked `[gta-recomp]` in the source and listed in
[docs/PS2RECOMP_PATCHES.md](docs/PS2RECOMP_PATCHES.md). Its prebuilt PS Vita libraries (`ps2xRuntime/vita`) are left out.

- The VU1 subsystem (`ps2xRuntime/src/lib/vu`) is from BigDaddyJRich/PS2Recomp, hctp branch (GPL-3.0).
- `ps2xRecomp/src/lib/r5900_tables.inc`: Copyright (c) 2022 Decompollaborate, MIT; the notice is in the file.
- Two fonts for its Studio, unchanged and not used by this project, in `ps2xStudio/external/Font`; each file holds its notice:
  - `Font_1.ttf`: Inter 4.001, Copyright 2016 The Inter Project Authors (<https://github.com/rsms/inter>), SIL Open Font License
    1.1 (<https://openfontlicense.org>)
  - `Font_2.ttf`: DejaVu Sans Mono 2.34, under the Bitstream Vera licence: Copyright (c) 2003 by Bitstream, Inc. All Rights
    Reserved. Bitstream Vera is a trademark of Bitstream, Inc. DejaVu changes are in public domain

## hctp-recomp (GPL-3.0)

<https://github.com/BigDaddyJRich/hctp-recomp>: `tools/vu1_recomp.py`, **modified**; the notice and the list of changes are
at the top of the file.

## Libraries fetched for the build, not in this repository

SDL (zlib), Dear ImGui (MIT), volk (MIT), Vulkan-Headers (Apache-2.0 / MIT), Vulkan Memory Allocator (MIT). Their licence
files come with them, in `.tools/deps`. The AppImage carries them, and its own runtime (MIT): `THIRD_PARTY_LICENSES.txt` in it.
The Windows zip carries SDL and Dear ImGui, Python (PSF licence) and, inside the launcher, llvm-mingw's runtime libraries: the same
file in it.
