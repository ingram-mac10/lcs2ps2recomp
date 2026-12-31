# lcs2ps2recomp

Play the PS2 version of **GTA: Liberty City Stories** as a native program for Linux and Windows. It reads your own disc image, turns the
game's code into a program for your PC, and builds it there.

**Early version.** The game starts, plays, saves and loads, but only the first mission has been tested to its end.

**You need your own disc.** This project holds no game code, music or pictures, and nobody here can give you the game.

- [What you need](#what-you-need)
- [Linux, easiest: the AppImage](#easiest-the-appimage)
- [Windows](#windows)
- [Linux: build from source](#build-from-source)
- [Where your game and saves are](#where-your-game-and-saves-are)
- [Update](#update)
- [Controls](#controls)
- [If something goes wrong](#if-something-goes-wrong)

## What you need

| | |
|---|---|
| **Linux** | 64-bit: Debian 12, Ubuntu 22.04, Linux Mint 21, Fedora or Arch, or newer. Only Debian 13 has been tested. |
| **Windows** | 64-bit Windows 10 (version 1903 or newer) or Windows 11. **New and not yet tested on a real Windows PC.** |
| **Processor** | Intel or AMD with AVX2 (Intel since 2013, AMD Ryzen) |
| **Graphics** | Linux: a card with a Vulkan 1.3 driver. Windows: a card with Direct3D 11 |
| **Free space** | About 3 GB, besides the disc image |
| **The game** | The **USA** disc, `SLUS_214.23`, version 1.01, as an `.iso` file. The European disc (`SLES_541.35`) does not work. |

The launcher checks your disc image before it does anything with it, and tells you if it is the wrong one.

## Easiest: the AppImage

An AppImage is one file that holds the whole launcher. There is nothing to install for the launcher itself.

1. Download the file that ends in `.AppImage` from the
   [releases page](https://github.com/ingram-mac10/lcs2ps2recomp/releases).
2. Allow it to run: right-click the file, **Properties**, then allow it to run as a program. Or in a terminal, in the
   folder with the file:

   ```bash
   chmod +x lcs2ps2recomp-*.AppImage
   ```
3. Double-click it, or:

   ```bash
   ./lcs2ps2recomp-*.AppImage
   ```
4. The launcher leads you through four steps:
   - **Folder**: shows where the game will be built.
   - **Disc**: choose your `.iso`. It finds the file itself if it is next to the AppImage or in Downloads.
   - **Build tools**: your PC needs a compiler and some packages to build the game. The launcher lists what is missing, and can
     install it or show you the command.
   - **Game**: builds the game. About 6 minutes on a fast 8-core PC, longer on others.
5. Press **Play**.

You build only once. After that, start the AppImage and press **Play**.

## Windows

**Test version.** It has been built, but never run on a Windows PC before its release: it may not work. Please
[tell what happened](https://github.com/ingram-mac10/lcs2ps2recomp/issues), also when it works. `WINDOWS-TEST-LIST.txt`, beside the
zip on the releases page, says what to try.

1. Download the file that ends in `windows-x64.zip` from the
   [releases page](https://github.com/ingram-mac10/lcs2ps2recomp/releases) (the newest version is at the top).
2. Right-click it, **Extract All**, and choose a folder of your own with a short path, such as `C:\Games`. Not `Program Files`:
   the game is built and saved in this folder. It needs no administrator rights.
3. Open the folder `lcs2ps2recomp` and start `LCSLauncher.exe`. Windows may say that it does not know the program, because it is
   not signed: **More info**, then **Run anyway**.
4. The launcher leads you through the same four steps as on Linux. You have nothing to install: the first build downloads a
   compiler, CMake and Ninja (about 270 MB, once) into the same folder.
5. Press **Play**.

| In the folder `lcs2ps2recomp` | |
|---|---|
| `play\` | the game and its settings; `lcs.previous.exe` is the build before |
| `userdata\` | **your saves** |
| `backups\` | copies of saves made in the launcher |
| `build\` | log files (`build\run\launcher_game.log` is the game's) |

**To update**, close the game and the launcher, extract the new zip to the same place and replace the files. Then start the
launcher and choose **Update the build**. **To remove it**, copy `userdata\` somewhere else first, then delete the folder.

## Build from source

For people who would rather use a terminal, or want to change something. Every line can be copied as it is.

### 1. Install the packages

**Debian 12 or 13, Ubuntu 24.04 or newer, Linux Mint 22**

```bash
sudo apt install git python3 cmake ninja-build pkg-config g++ clang-19 lld-19 llvm-19 \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev \
  libwayland-dev wayland-protocols libxkbcommon-dev libdecor-0-dev \
  libpipewire-0.3-dev libpulse-dev libasound2-dev libudev-dev libdbus-1-dev \
  libvulkan-dev libfreetype-dev libfontconfig-dev mesa-vulkan-drivers
```

On Debian 12, use the AppImage for the launcher or [build without it](#4-or-build-without-the-launcher): its
`wayland-protocols` is too old to build the launcher. Ubuntu 22.04 and Mint 21 have no new enough clang: use the AppImage, which
can add the compiler's own package source for you.

**Fedora**

```bash
sudo dnf install git python3 cmake ninja-build pkgconf-pkg-config gcc-c++ clang lld llvm \
  libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXi-devel libXfixes-devel libXScrnSaver-devel \
  wayland-devel wayland-protocols-devel libxkbcommon-devel libdecor-devel \
  pipewire-devel pulseaudio-libs-devel alsa-lib-devel systemd-devel dbus-devel \
  vulkan-headers vulkan-loader-devel freetype-devel fontconfig-devel mesa-vulkan-drivers
```

**Arch**

```bash
sudo pacman -S --needed git python cmake ninja pkgconf gcc clang lld llvm \
  libx11 libxext libxrandr libxcursor libxi libxfixes libxss \
  wayland wayland-protocols libxkbcommon libdecor \
  pipewire libpulse alsa-lib systemd-libs dbus \
  vulkan-headers vulkan-icd-loader freetype2 fontconfig
```

On Arch, also install your card's Vulkan driver: `vulkan-radeon` (AMD), `vulkan-intel` (Intel) or `nvidia-utils` (NVIDIA). On the
other systems, NVIDIA cards need NVIDIA's own driver.

The package names were checked against each distribution's package list. The build itself was only tested on Debian 13, with
clang 20.

### 2. Download the source

```bash
git clone https://github.com/ingram-mac10/lcs2ps2recomp.git
```

```bash
cd lcs2ps2recomp
```

All commands below are for this folder. To see whether a package is still missing:

```bash
python3 tools/build.py --check-deps
```

Two lines that say `all build dependencies found` mean that you have everything.

### 3. Build and start the launcher

This takes less than a minute:

```bash
python3 tools/build.py --launcher
```

```bash
./LCSLauncher
```

Then go on with [step 4 of the AppImage](#easiest-the-appimage): the launcher is the same.

### 4. Or build without the launcher

Put the path of your own disc image in place of `/path/to/your.iso`, and keep the quotes.

Check the disc:

```bash
python3 tools/lcs_disc.py check "/path/to/your.iso"
```

The right one gives `ok: GTA: Liberty City Stories - SLUS-21423 (USA, NTSC) v1.01`. Then build the game:

```bash
python3 tools/build.py --recompile "/path/to/your.iso" --opt lto --install
```

This also downloads five open-source libraries (SDL3, Dear ImGui, Vulkan headers, volk, VulkanMemoryAllocator). It takes about 6
minutes on a fast 8-core PC. The last step, "linking", is the longest and can stand still for minutes: that is normal. Use
`--opt none` instead of `--opt lto` for a quicker build and a slower game.

Play:

```bash
./play.sh "/path/to/your.iso"
```

## Where your game and saves are

On Linux; for Windows see [above](#windows).

| | AppImage | Built from source |
|---|---|---|
| Everything | `~/.local/share/lcs2ps2recomp/install/` | the folder you cloned |
| The game and its settings | `play/` in it | `play/` in it |
| **Your saves** | `userdata/` in it | `userdata/` in it |
| Copies of saves made in the launcher | `backups/` in it | `backups/` in it |

Deleting that folder removes the game **and your saves**: copy `userdata/` somewhere else first. Your disc image is only read, and
must stay where it is, because the game plays from it.

## Update

Your saves and settings stay in both cases. The game before is kept as `play/lcs.previous`.

- **AppImage**: download the new one and start it instead of the old one. Then choose **Update the build**.
- **From source**, in the folder you cloned:

  ```bash
  git pull
  ```

  ```bash
  python3 tools/build.py --launcher
  ```

  Then start `./LCSLauncher` and choose **Update the build**. Without the launcher:

  ```bash
  python3 tools/build.py --recompile-if-needed --install
  ```

## Controls

| | Keyboard and mouse | Gamepad (Xbox names) |
|---|---|---|
| Walk, steer | W A S D | Left stick |
| Look around | Mouse | Right stick |
| Run, accelerate | Shift (W in a car) | A |
| Jump, brake | Space (S brakes in a car) | X |
| Get in or out | F | Y |
| Attack | Left mouse button | B |
| Target | Right mouse button | RB |
| Pause menu | Escape | Start |
| Settings: picture, sound, controls | F2 | Back + Start |
| Trainer | F5 | Back + RB |
| Free camera | F6 | Back + LB |
| Full screen | Alt + Enter | |

Everything can be changed in the settings. All keys: [docs/CONTROLS.md](docs/CONTROLS.md). The trainer:
[docs/TRAINER.md](docs/TRAINER.md).

## If something goes wrong

| What you see | What to do |
|---|---|
| Nothing happens when you double-click the AppImage | Allow it to run (step 2 above), then start it in a terminal: it says there what is wrong. |
| Windows says that it protected your PC | The program is not signed: **More info**, then **Run anyway**. |
| Windows: the launcher does not start, or says that Python wasn't found | Extract the whole zip, not only `LCSLauncher.exe`. |
| Windows: the first build stops at a download | It needs the internet once. Check the connection and build again. |
| Windows: a file is locked, or the build stops at another place each time | Often the virus scanner or OneDrive: move the folder to a short path such as `C:\Games` and build again. |
| `Cannot mount AppImage, please check your FUSE setup.` | Install your system's `fuse3` package, or start it with `--appimage-extract-and-run` at the end of the command. |
| `Python 3.8 or newer wasn't found` | Install `python3` (Arch: `python`). |
| `clang 19 or newer not found` | Install the packages from [step 1](#1-install-the-packages). On Ubuntu 22.04 and Mint 21 let the AppImage install them. |
| `missing packages for the launcher (above)` | The lines above it name them and the command to install them. |
| `... has no ... (wayland-protocols 1.32 or newer needed)` | Your system is too old to build the launcher: use the AppImage. |
| `this is the European disc` or `this disc is SLES-54135 (Europe, PAL)` | That is the European disc. Only the USA disc works. |
| `not a readable ISO image` | The file is damaged or no `.iso`. A `.chd` or `.cso` has to be turned back into an `.iso` first. |
| `no disc image: pass your Liberty City Stories .iso` | Give the path of your `.iso`, in quotes. |
| `The game is open: close it first.` | Close the game and build again: a game in use is never replaced. |
| `Vulkan isn't installed (libvulkan.so.1 not found)` or `no GPU with Vulkan 1.3` | Install your card's Vulkan driver. Very old cards have none. |
| The PC runs out of memory while building | Close other programs and build again: it goes on where it stopped. If it still fails, choose **Quick to build** in the launcher (`--opt none`). |
| The game gets slow after a few minutes at 60 pictures a second | Often a laptop that got too hot. Go back to 30 in the settings (F2). |

Still stuck? In the launcher, **Help** has the last logs, and a failed build offers **Make a report**: a zip with the logs, without
game files or saves. Your user name is taken out of the paths in it, but look through it before you share it. The log files themselves
(in `build/`) do hold full folder names, and so often your user name. Say which system and graphics card you have. Then open an
[issue](https://github.com/ingram-mac10/lcs2ps2recomp/issues).

## Developers

How it works, how to test and how to make a release: [docs/DEVELOPING.md](docs/DEVELOPING.md). Never commit an ISO, a game file or
generated code.

## Credits and licence

Based on [gta-vcs-recomp](https://github.com/gothamor/gta-vcs-recomp) by gothamor and contributors, commit
`826fa832596f946563b9fd7c8beee5d32df2a5c4`, copied and modified from 2026-12-27 on. It is built on PS2Recomp
(`third_party/PS2Recomp`, with its own README and LICENSE).

GPL-3.0, like the original: see [LICENSE](LICENSE); all notices are in [THIRD_PARTY.md](THIRD_PARTY.md). Not affiliated with Rockstar Games, Take-Two or Sony.
