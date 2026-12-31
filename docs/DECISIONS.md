# Decisions

## 2026-12-27 - Target: the USA (NTSC) release, SLUS_214.23 v1.01
Boot ELF 2,994,708 bytes, SHA-1 `9b021b4c4e42087bb9b374709f26cf67744b75ab`. The function map and every address fit this
executable only. It replaces the PAL target set earlier the same day, before any PAL analysis was done: the reference
port is of a USA release too, so its NTSC timing work is closer. The PAL disc (`SLES_541.35`, SHA-1
`88fa33fd6841ce3dad14c6526ed9376c2b7cb513`) stays recognised but unsupported. Its nine files in `MODULES/` are the same
bytes as the USA disc's. Discs are picked by boot ELF and SHA-1, never by file name.

## 2026-12-27 - No addresses, stubs or patches of another game in `game/lcs`
`game/lcs` starts empty and is filled from this executable's own analysis.

## 2026-12-27 - VU1 microcode is compiled ahead of time
`game/lcs/vu1_uploads.txt` lists the uploads of the running game (`PS2X_LOG_MPG_SOURCES=1`, up to the first mission).
Programs it does not list yet are interpreted.

## 2026-12-27 - Portable tools in `.tools/`
JDK 21 and Ghidra 12.1.4 (the reference's version) go in the git-ignored `.tools/`; Ghidra's settings stay there too.

## 2026-12-27 - VU microcode in `.text` stays out of the function map
It is not EE code. `tools/find_missing_functions.py` lists it in `game/lcs/vu_microcode.csv` instead.

## 2026-12-27 - Generated code is compiled on its own until the game target is ported
`tools/compile_generated.py` builds `generated/ee` as objects with the release flags. The game target needs `src/main.cpp`
ported and third-party downloads; this check needs neither.

## 2026-12-27 - A headless build for boot tests
`-DLCS_HEADLESS=ON` leaves out the window, sound and Vulkan and draws with the software renderer. It needs none of the
third-party libraries, and `tools/boot_test.py` runs it for a set time, with a log and screenshots in `build/run/`.

## 2026-12-27 - Disc reads take time
3 ms plus 0.1 ms per sector, faster than a real drive. With reads that ended at once LCS never got past its first model
(`docs/game-internals.md`, streaming).

## 2026-12-27 - The IOP catches up with real time at double speed at most
It could jump 50 ms before, inside a 1 ms wait of the game. The price: sound may stutter when the game runs at under half
speed.

## 2026-12-27 - Libraries and graphics cards
SDL 3.4.18, Dear ImGui 1.92.7-docking, Vulkan-Headers and volk vulkan-sdk-1.4.350.1, VulkanMemoryAllocator 3.3.0: the
versions the reference uses, in the git-ignored `.tools/deps/`. The renderer needs
Vulkan 1.3; tried on an integrated and a discrete graphics card.

## 2026-12-28 - The imported native VU0 programs are used for LCS
`src/game/lcs_vu0_native.cpp`. Not an address taken over from another game: each is matched by a hash of the code in VU0 memory,
and `PS2X_VU0_VERIFY=1` compared all of them with the interpreter (no difference). `0x0C00` is new.

## 2026-12-28 - Memory cards stay the runtime's own
The real MCMAN does not fit the emulated IOP's module area after LCS's double loading. The game's card calls are answered
on the EE side anyway, with a folder as the card.

## 2026-12-28 Speed: what remains is heat

Seven-minute drives fall from 45-55 to 11-12 vblanks/s for about 25 s at a time and recover on their own, with the same
picture and the same number of draws. The test PC gets as hot as it may and cuts its clock to about a
sixth; the old "12% to 2-3%" run fits the same ratio. `tools/bench.py`
logs clock, temperature and throttled time beside the frame rate, so runs can be compared fairly. The growth of the
resident memory while driving is the mapped disc image; the program's own memory stays near 400 MB.

## 2026-12-28 Scenery drawn without the VU1, opt-in

`PS2X_HLE=1`: each scenery packet becomes one draw whose vertices stay on the graphics card (`src/game/lcs_hle_world.cpp`,
from the imported code). The same drive four times (on, off, off, on; from 61 s on, a minute's pause before each):

| | drawing threads | four main threads | slowed by heat | vblanks/s |
|---|---|---|---|---|
| VU1 | 77 / 79%, 77 / 79% | 251%, 253% | 27.9 s, 30.4 s | 56.7-60 |
| native | 64 / 66%, 62 / 65% | 215%, 210% | 1.4 s, 2.0 s | 59.5-60 |

It stays opt-in until more of the game has been compared. The lit, skinned, reflection, re-draw and setup stages are in the
file but separately off: with LCS's own code hashes a few lit packets in a thousand still take another clip decision.

## 2026-12-28 Scenery drawn directly by default

After a 24-minute walk through eight Portland districts (indoors, day, night, rain, storm, fog): 59.8-60 vblanks/s, which
is 30 pictures a second as the game draws every second vblank, no faults; and twelve clean fresh starts.
`PS2X_HLE=0` or the setting "Direct scenery drawing" gives the VU1 back.

The differences left in cars and people came from the floating-point mode: the VU1 core also flushes tiny results to zero.
Leftover bone numbers read as weights (1e-44) otherwise moved a sum's last bit. Now 2,369,794 packets are exact.

## 2026-12-28 Widescreen and 60 pictures a second, off by default

`src/game/lcs_display.cpp`. Widescreen widens the view to the sides; the game's own 16:9 option cuts
the top and bottom off and stays off meanwhile. At 60 the game's own frame limiter lets every vblank through. The game
measures its frames, so its speed stays; what counted frames instead (rolling brake, follow cameras, HUD flashing, the
clock's dropped milliseconds) is corrected in that file and in `overrides.toml`.

## 2026-12-28 Cars and people drawn directly by default too

The same 150 s drive, everything direct against scenery only, in the order A B B A: the four main threads 201 / 204%
against 220 / 213%, slowed by heat 0 s against 4.9 / 4.7 s, 59.9 vblanks/s each. Then a 12-minute walk: at least 59.8
vblanks/s, 30 pictures a second, no VU1 programs. One switch for all stages: `PS2X_HLE=0`
or the setting "Direct drawing".

60 pictures a second stays off by default: twice the drawing. The car speeds up and rolls to a stop as at 30, measured on
the game's clock. Driving first gave 50-57: the GS stage looked for a block's newest queued upload from the front of a long
list and cleaned long lists at every upload. From the back, and cleaned when doubled: that thread 83% -> 68%, the same
150 s drive 59.8-60, 1.6 s slowed by heat. `PS2X_HW_DECODE_VERIFY`, `_CLUT_VERIFY` and `_KEY_VERIFY`: 8.4 million checks, none
differ.

## 2026-12-28 What the game counts per picture runs at the PS2's rate at 60

`src/game/lcs_step_timing.cpp`. Whole updates that mix time and picture counts (explosions, weather, clouds, water jets) are
called once per PS2 frame with that frame's step: they look as on the PS2, at 30 a second. Particles still move at 60; only
their per-picture rates are scaled. Script places are recognised by position and a hash, so no game data is in the source.

Measured on the game's clock, 30 / 60: exhaust 7.8 / 7.9 puffs alive, 7986 / 7998 ms each; rain 1094 / 1080 drops a second;
a car's explosion 4119 / 4096 ms; a gate 3.03 / 3.00 m/s (5.99 before). Mission 1 played to its end at 60. The mission
corrections themselves were not played: their places and variables were checked in memory only. A 10-minute walk at 60: 60.0 vblanks/s throughout, 59.6
pictures/s, slowed by heat 3.1 s. An earlier one, with other programs running, fell to 28-47 for
half a minute once the PC was hot and recovered in the same district: most likely the PC, not the game.

## 2026-12-28 Controls: the imported bindings, on LCS's own cameras and menu

The bindings, mouse camera, car camera, wheel and free aim follow the reference; every address was found in LCS's code. The pause
menu is LCS's own and its mouse support is new: it plays the pad, so the game's own rules hold.
Start moved from Enter to Escape, as in the reference. Free camera, trainer and screenshot key were left out.

## 2026-12-28 The settings menu has only the options that work here

Each option was changed alone in a hidden run and its picture, value or rate compared. Left out: rates above 60 and the timing
switch (LCS's timing is corrected for 30 and 60 only); PC button prompts, traffic and draw distance, drive-by rate, reduced
effects, trainer and free camera (hooks into another game's code, no LCS counterpart found yet); the choice of
graphics interface (Vulkan only on Linux). A preset for strong PCs too: there was none to try it on.

The HUD is drawn in the window's resolution and grouped by screen side, so 16:9 to 32:9 can move it to the edges. A sound level
belongs to the player once set in either menu; until then the saved game's applies.

Heat, standing in Portland: 60 pictures a second warm a PC much more than 30; the resolution, 1x to 4x, matters less than the
fan's lag. 8x at 60 reached only 19.6 on an entry-level card.

## 2026-12-28 The launcher is for Linux only, and installs only finished builds

The build goes on in `build/` and `generated/`; `play/` changes only at the end, through `play.sh --install`, so a failed or cancelled
build leaves the game as it was. The launcher plays `play/lcs`, the same file as `play.sh`. The build state is judged by file
times: comparing commits, as the reference does, asked for a rebuild after every change of a document.

Home draws at 30 pictures a second when focused, 10 when not, none while the game runs. Hidden and unfocused: 155-186 ms of CPU in 8 s.

## 2026-12-28 60 pictures a second and heat

The report: at 60, entering or leaving a place drops to 25-30. The game never leaves 60: its time step stayed at 0.80-0.85 (30 has
1.67) and nothing writes the option. After about 90 s at 60 the test PC's firmware cuts the processor's clock to about a quarter
for about a minute, against heat; 18 pictures/s are left. The same at 1x resolution and, later, at 30. Area
changes only add load. Making the GS stage sleep instead of spin (PS2X_GS_WAKE_KB) did not prevent it.

What was wrong here was the slow motion that came with it. The game measures each picture (60 ms at most) and moves the world by
that, but on the emulated clock, which stood still when the PC needed longer than a vblank. Now the frame's end waits until the
vblanks that really passed went by (`countVBlank`, `EeScheduler::setMaxLag`, `vblankOverdue`). 170 s with 16 area changes, game
speed in the slowed minute: 0.29-0.53 before, 0.78-0.97 after; pictures the same. Below 17 pictures/s it still slows, as on the
PS2. `LCS_REAL_TIME=0` is the old behaviour.

Tried and dropped: switching to 30 while 60 does not fit (speed only 0.6, and pictures lost when 45 would fit); jumping the clock
ahead (`syncToRealTime`): the game's timer counts overflow interrupts, one per 0.44 ms, and a jump loses them (speed 0.77).

## The free camera loads the island below it (2026-12-28)

The game keeps one island in memory, Toni's; from the air the other two were holes with lamps. Keeping the flight to his island
was the simple way out. Instead the island below the camera is loaded, with a stop of one or two seconds, and Toni keeps his
own ground (docs/game-internals.md, "The free camera"). Checked on foot and in a car: neither moved in 20 s.

A gamepad's Back reaches the game as Select only once it is let go, and only alone: with Back + LB the game's camera changed too.

## The AppImage brings its libraries and an old glibc's launcher (2026-12-30)

The libraries are inside, so a first build needs the internet only for the distribution's packages. The launcher links the C++ runtime
in and replaces seven functions that are new in glibc or have a new version (`launcher/platform/linux/old_glibc.c`): it needs glibc 2.35 instead of 2.38, without an
old system to build it on. The game itself is built on the player's PC and has no such limit. Saves stay in the install folder, next
to the game, so that `play.sh` and the tools there work as in a clone.

## Windows (2026-12-31)

The reference's Windows parts were left out at first and are back: Direct3D 11 for the game and the launcher, DirectWrite, crash
log, llvm-mingw as the compiler. The game's own drawing code speaks to `src/rhi/rhi.h` only, so the trainer, free camera, widescreen
HUD, direct drawing and the F2 menu needed nothing for Direct3D 11. New work: the billboard's picture in the launcher, the list
of graphics cards, key positions instead of key names, the lock on `lcs.ini` (a named mutex), the update over an older zip.

The launcher is made on Linux with the same llvm-mingw version that builds the game on the player's PC. The compiler is not in the
zip: it is 190 MB, and only the first build needs it.
