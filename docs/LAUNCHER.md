# The launcher

From your disc to playing, without a terminal: the AppImage, or `LCSLauncher` in the repository's root.

```bash
python3 tools/build.py --launcher    # makes it; a few seconds, no disc needed
./LCSLauncher
```

Where its code comes from: [THIRD_PARTY.md](../THIRD_PARTY.md).
The scene, colours, icon and billboard are original (`make_icon.py`, `make_home_gif.py`). For another picture on the billboard,
put an animated GIF at `launcher/art/local/home.gif` (git-ignored; about 300 x 106) and build the launcher again.

## What it does

1. **Folder**: shows where things go and the free space (a build needs about 3 GB).
2. **Disc**: finds or takes your `.iso` and checks its program's SHA-1. Only the USA disc (SLUS-21423) is accepted; the European
   one (SLES-54135) has a different program.
3. **Build tools**: checks the processor, clang, the packages and the libraries, and shows the install command for what is missing.
4. **Game**: recompiles and compiles with progress and a log. *Standard* is optimised, *Quick to build* is not.

Then **Play**. Saves can be backed up to `backups/` and restored (the present ones are backed up first). Log files: `build/*.log`,
`build/run/launcher_game.log`.

## Game settings

**Game settings** (title bar, or the card on the first page) has everything the game's F2 menu has: picture, frame rate, sound,
keyboard and mouse, gamepad. Both read one list, `src/settings/definitions.cpp`, and one file, `play/lcs.ini`; a new setting
belongs there and shows up in both. The game may be open: each program writes only what was changed in it, under a lock,
and looks for the other's changes twice a second. Entries marked * apply when the game starts next.

## What a build touches

All work happens in `generated/` and `build/`. Only after success does `play.sh --install` make the result `play/lcs`; the
game there before becomes `play/lcs.previous` (`./play.sh --previous` swaps them). While the game is open nothing is replaced.
Saves (`userdata/`), the game's settings (`play/lcs.ini`) and the disc image are never written by a build.

"Up to date" goes by file times and the recompile stamp, not by commit. Libraries come from `deps/` or `.tools/deps/`; only
what is in neither is downloaded.

## The AppImage

It is read-only, so at the first start the launcher copies the source and the libraries in it to
`$XDG_DATA_HOME/lcs2ps2recomp/install` (`~/.local/share/...`; `LCS_INSTALL_DIR` overrides) and works there as in a clone. Another
version's files replace them at its first start (`tools/install_files.py`): only what changed, so the next build is short. `play/`,
`userdata/`, `backups/`, `build/` and `generated/` are never touched. Made by `tools/release.py`.

## Windows

`lcs2ps2recomp-<version>-windows-x64.zip` holds the launcher, the source, the libraries and python.org's embeddable Python. Everything
stays in the folder it is extracted to. The first build downloads llvm-mingw, CMake and Ninja (pinned, checked by SHA-256) to
`build/build-tools`; Visual Studio is not needed. `tools/build.py` does what `play.sh --install` does on Linux. A newer zip goes over
the older one: `take_release` in `tools/toolchain.py` compares the files with the last build's. The launcher draws with Direct3D 11
and DirectWrite. `play\lcs.exe` started by itself uses `userdata\` beside `play\`, or `%LOCALAPPDATA%\lcs2ps2recomp\userdata` when
there is none.

## Command line

`--check`, `--build [--iso X]`, `--play [--iso X]`, `--self-test`, and `--screenshot F.png --screen S --demo D` (offscreen, no window);
all in `launcher/main.cpp`. `python3 launcher/compile_shaders.py` after a change to `ui.hlsl`; `make_icon.py` draws the icon.

## Left out of the reference's

Updates (nothing is published to update from), copying a disc from a drive, choosing another build folder,
profile-guided builds (there is no training run for this game), macOS parts.
