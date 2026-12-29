# Liberty City Stories (PS2, USA) internals

Everything here was read from `SLUS_214.23` v1.01 (SHA-1 `9b021b4c4e42087bb9b374709f26cf67744b75ab`) by static
analysis, and since then checked in the running game where a section says so. Addresses do not apply to any other
release or game.

## Executable
| Range | What |
|---|---|
| `0x100000`-`0x3865E4` | `.text`: game code, then Sony's libraries, with VU microcode between functions |
| `0x3865F0`, `0x12D0` bytes | `.vutext` |
| `0x39EE50`, `0x6F90` bytes | `.vudata` |
| `0x3D9400`-`0x673168` | BSS |

Entry point `0x1C6A60`. There are no symbols, so functions carry Ghidra's `FUN_<address>`, or `fn_<address>` when
`tools/find_missing_functions.py` found them.

## Function map
`game/lcs/functions.csv` holds function starts and ends only, not branch labels: 5,537 functions from Ghidra plus 309 it
missed. How the 309 were found: words in the data sections, and `lui`+`addiu`/`ori` pairs in code, that point into a gap
between functions; then direct calls into a gap (only `0x1833C0`). Some of them are switch cases, not whole functions.

Checks on the map:
- `0x20CE98` (a callback built from a `lui` and an `addiu` six instructions apart) was missing until the game ended there.
  The finder now follows register writes instead of a fixed distance. Of all code no function covers, nothing else that
  returns is referred to.
- Every target of a direct call starts a function, and no functions overlap.
- No start splits a branch from its delay slot (the finder stops if one does).
- What the map leaves out: VU microcode, padding, dead `addiu sp` fragments, and functions nothing refers to. The latter
  include `0x1D1398`, `0x212420`, `0x22CC28`, `0x22EEB8`, `0x2DBDCC`, `0x2E3530`, `0x31ED48`, `0x320798`, `0x338538`
  and many system call wrappers at `0x37D248`-`0x37DAB8`. If the game ever reaches one through a computed address,
  add it to the map.

Eight data words look like code addresses but are numbers or text. They are listed, with the reason, under
`not_functions` in `game/lcs/overrides.toml`. Taking `0x180008` as a function had cut a branch from its delay slot.

## VU microcode inside `.text`
62 blocks, 24,840 bytes, in `game/lcs/vu_microcode.csv`. Each instruction is a pair, lower word first. The VU's NOPs
(upper `0x000002FF`, lower `0x8000033C`) tell a block from EE code; none of the blocks holds a `jr ra`. Read as EE code,
they gave all 586 "unhandled instructions" of the first recompile.

Regions: `0x11B820`, `0x146690`-`0x146D20`, `0x153110`-`0x153AF0`, `0x2074C0`, `0x22F3B0`-`0x22FC70`,
`0x24B5A0`-`0x24DCA0` (the largest, 27 blocks), `0x272740`-`0x273080`, `0x2D4790`-`0x2D5110`, `0x2D9BC0`,
`0x2E2AA0`-`0x2E3150`, `0x2FA800`-`0x2FABB0`, `0x352300`. Block ends are the next known start, so they may include
padding. Which blocks run on VU0 and which on VU1 is not known yet.

## Sony libraries
`ps2_analyzer` matched them against its signature database (output: `build/analyzer/analyzer.toml`). 141 matches have a
handler in the runtime. 264 have none: they are recompiled like game code, with their entry points listed.
`game/lcs/lcs.toml` ends up with 174 stubs and 273 entry points. A stub replaces the function by host code; that each
match is right has not been checked in a running game.

Stubs added by hand, each from reading the function (`game/lcs/overrides.toml`):
| Address | Function | Why |
|---|---|---|
| `0x382CA8` | `_lf_bind` | Waits for a loader server in the IOP's ROM, which does not exist here |
| `0x365758` | `sceCdSearchFile` | Calls the next one with layer 0 |
| `0x365458` | `sceCdLayerSearchFile` | Calls the ROM's disc server, also absent; the layer is ignored |
| `0x366280` | `sceCdGetDiskType2` | Same server |
| `0x365E20` | `sceCdDiskReady_old` | Same server |

## Disc
238 files. The nine in `MODULES/` are the same bytes as on the European disc. Movies: `DM`, `RSLEEDS`, `RSNORTH` and
`RSNY` (`.PSS`).

## Startup, as run
Found by following calls from the entry point, by the text each function prints or loads, and by logs of the running
game (`LCS_GAME_LOG=1`, `LCS_FILE_LOG=1`, `LCS_HEAP_LOG=1`). "Read" means read in the code only.

| Address | What | How found |
|---|---|---|
| `0x1C6A60` -> `0x1F3628` -> `0x1F3518` | Entry, main, first init | Calls from the entry point |
| `0x1F3190`, `0x1F3270`, `0x1F3318` | Out-of-memory handlers | Set by the init; read |
| `0x14F600`, `0x14F2B8` | Make a heap; make the main heap (from the program's end, `0x673168`) | Prints "MakeHeap at" |
| `0x150478` / `0x150530`, `0x1505D8` / `0x150660`, `0x150740` | Allocate, allocate aligned, free | Callers and heap log |
| `0x1F3728`, `0x359F40`, `0x35A020`, `0x35A0C8`, `0x35A000` | Logo movies; movie init, play, loop, shutdown | `.PSS` names |
| `0x1F37B0`, `0x1F5FA8` | Splash list, game loop | Prints "Into TheGame!!!" |
| `0x1045A8`, `0x338B08` | Load `GAME.DTZ`, inflate it | File name, `GTAG` magic |
| `0x2E5EB8`, `0x2E5D18`, `0x2E5DA0`, `0x2E6458` | Disc index, open, blocking read, stream read | File log |
| `0x3326A8` | Load the text | File name |
| `0x112E60`, `0x113078` | Load an IOP module, unless `0x382E70` (search by name) finds it | `.IRX` names |
| `0x16EA68`, `0x237F38` | Pad and audio manager init | Their prints |
| `0x1147D0`, `0x1151A8` | Sound servers `0x65686578`, `0x65686579` | RPC log |
| `0x104530`, `0x104BA0` | Debug prints, empty in this release | Their callers' text |

## Streaming from disc
CDSTREAM.IRX answers RPC `0x65686577` (read from the module's code, then checked in the RPC log). Each channel has a
status, the sectors left and flags.

| Request | Does |
|---|---|
| 1 (`0x1F6CA0`) | Starts a read. 1 = accepted, **0 = refused, the channel is busy** |
| 2 (`0x1F6D78`) | Status: 250 or 255 while reading, 0 when done, else an error |
| 3 (`0x1F6EA0`) | Waits for the read, then gives the status |
| 4 (`0x1F6DE8`) | Position of the drive |

The loader `0x18F648` sends request 1, waits 1 ms, and repeats *until it is refused*: it takes "busy" as proof that the
read is under way. So a read must take more than 1 ms of the IOP's time and the wait must not take much longer than 1 ms.

`DelayThread` (`0x37E2B0`) is a semaphore plus EE timer 2 (interrupt handler `0x383F18`, at least 0.2 ms).

`StreamingCallback: Error 8000 expected 16000`, once per start, is the game's own: `0x2E6458` keeps only the last requested
size (`0x3D9AC0`); a cutscene's read replaces it while a map read is pending, the callback `0x204190` sees the wrong size
and reads again.

## Module loading, as run
`0x2D2528` loads SIO2MAN, LIBSD, CDSTREAM, SDRDRV, CDVDSTM and PADMAN, twice; `0x2D20E8` then SIO2MAN, MCMAN and MCSERV. The
search `0x382E70` compares the file's name in lower case with the module's own name (in `.iopmod`): `sio2man` and `padman`
match and are not loaded again. `libsd`, `sdrdrv` and `cdvdstm` have other names inside; their second copy is refused
because its library is registered already. CDSTREAM has no library and stays twice.

## VU0 programs
Uploaded to the same addresses with the code the imported native programs were written for: collision (`0x0020`, `0x03A0`), clipping
(`0x0C00`, `0x0C10`, `0x0CF8`) and a matrix product (`0x0EB8`). Interpreted, they were half of the game thread's time.

## World state (found by comparing memory while playing, 2026-12-28)

| Address | What |
|---|---|
| `0x43BF70` | x, y, z of what the camera follows: the player, or the car they are in |
| `0x43BC20` | the camera's position (the last row of its matrix) |
| `0x3DC0B0`, `0x3F636C` | the current mission's target position (map marker / 3D marker) |
| `0x415E20`, `0x416BA0` | the first safehouse's save and clothes pickups |

A car or person keeps a 4x4 matrix in the heap: right, forward and up rows, then the position; it moves when the heap is
compacted. North is +y.

The road network (heap; `0x14B4954` in every run so far) is the engine's usual one: 5519 nodes of 20 bytes, cars' first (2143), then
people's: x, y, z as int16 / 8, `0x7FFE`, the index of the first link (uint16), and at +12 the number of links in the low
4 bits. The links (`0x14D6464`) are uint16 node numbers, `& 0x3FFF`; all 11510 exist in both directions.

## VU1 drawing programs (2026-12-28, `PS2X_HLE_SURVEY=1`)

LCS draws with the engine the imported renderer was written for, and part of the microcode is the same byte for byte (hashes of VU1 code
memory, not addresses). Program `0x0030` is a dispatcher: stage
table in VU qwords 38-41, position scale / offset 42 / 43, input offsets 47.

| Drawn with | Share of the points in the city | Code against the imported renderer |
|---|---|---|
| scenery (entry `0x19`, stages `0xda` `0x4e0` `0x2b6`; V3-16 positions at 1, V2-8 UVs at `0x48`, V4-5 colours at `0x8f`) | ~82% | same, clipper included |
| rigid lit models (`0x19` / `0x13`, `0x4ff`; UVs at `0x8d`, normals at `0x47`) | ~10% | the transform and clipper are the same, the stage at `0x2700` differs |
| skinned models (`0x16`, `0x5a5`) | ~6% | transform, clip test and `0x2700` differ |
| re-draws and setup (`0x02c0`, `0x01e0`, `0x03a8`, `0x0250` ...) | <1% | the ones the hashes accept are the same |

`src/game/lcs_hle_world.cpp` draws the city, cars and people without the VU1 (`PS2X_HLE=0`: with it). `PS2X_HLE_VERIFY=1` on the
walk from the first safehouse to the street: 2,119,642 scenery packets (6,884 culled, 26,151 clipped), 89.2 M points,
281,167 setup programs and 95,787 re-draws, no difference.


## Camera and timing (read in the code, 2026-12-28; hooks in `src/game/lcs_display.cpp`)

| Address | What |
|---|---|
| `0x113478` | set the camera's view window: tan(FOV / 2), aspect |
| `0x2083A8`, `0x3D8B8A` | choose the aspect: 4:3, or 16:9 with the game's own option (byte) |
| `0x3D5408` | field of view, degrees |
| `0x291E90`, `0x298D28` | build the camera's side planes from the FOV (camera +0x1C20, +0x1C30); the sphere test that uses them |
| `0x43BBF0` | the camera; the matrix for coronas at +0x1BD0 |
| `0x2B5400`, `0x2B5528` | end of a frame: waits until two vblanks are counted; the count |
| `0x2B4CF8`, `0x368ED8` | CTimer::Update; the tick count it reads (147456 a millisecond) |
| `0x3D9B8C`, `0x3D9B70`, `0x3D9B6C` | time step (1.0 = 1/50 s), game time in ms, frame counter |
| `0x23F438` | CHud::Draw |
| `0x327C40`, `0x3285A8`, `*0x3D0238 + 4` | ProcessWheel for cars and bikes; the rolling brake |

## Counted per picture (read in the code and the scripts, 2026-12-28; `src/game/lcs_step_timing.cpp`)

What LCS does once a picture and not by time, so twice as fast at 60. The kinds were known from the imported code, the places
LCS's own. Step 1.667 = a PS2 frame.

| Address | What |
|---|---|
| `0x163788` | CExplosion::Update: 48 of 0x50 bytes at `0x4074B0`, +0x34 pictures so far |
| `0x324C50` | CWeather::Update: lightning, sun glare, rain and steam (`0x325CA8`, `0x326EB0`); `0x3D9CAA`, `0x3D9CAC` old and new weather, `0x3DA190` forced (-1 = none) |
| `0x16B080`, `0x2CE178` | clouds; the three water jets at `0x60CFB0` |
| `0x1CD5B8`, `0x1CD580`, `0x1CE1B0` | CParticle: add (kind, position, direction, thing), add without a colour, update |
| `*0x3D9AF8`, `0x4182B0` | 82 kinds of 0x94 bytes (+0x42 animation period, +0x90 first particle); 750 particles of 0x50 bytes |
| `0x2BC980` called at `0x15BF04` | a bike's wobble while braking |
| `0x32D5E8` | rotor blade against the world, f12 = damage |
| `0x2265C8`, `0x2269FC` | script commands 0352 ROTATE_OBJECT, 0353 SLIDE_OBJECT: gates, 0.1 m a call |

MAIN.SCM (`DATA/`): main script 0x42946 bytes from file offset 8, table of 118 missions at file 0x648A, a mission is loaded
at 0x42946. Values: 0x0A / 0x0B timers, 0x0C-0x6B local, 0x6C-0xCB local array,
0xCC-0xE5 global, from 0xE6 global array. `CRunningScript`: +0x18 place, +0x60 locals, +0x208 their frame. Commands
0-99 `0x10A9A0`; handlers take them in 17 groups (`0x10A7A8`). Numbers are VC's up to about 0x100, later ones are 5 higher.
Additions once a picture were found by following each script's flow from an addition back to itself through `WAIT 0`; 45 in
the main script and 12 missions are corrected, among them mission 57's meter. Not changed: chances rolled once a picture.

## The player, the pad and the cameras (read in the code and checked in play, 2026-12-28)

Used by `src/game/lcs_input.cpp`, `lcs_carcam.cpp`, `lcs_aim.cpp`. gp is 0x3D6EF0.

- Player ped `*(0x408E40)`: +0x34C state (0x32 driving, 0x16 aiming, 0x10 firing), +0x4E0 / +0x4E4 heading and wanted heading
  (0 = +y), +0x534 vehicle, +0x538 in a vehicle, +0x594 weapons (0x1C each), +0x6B8 slot, +0x6BC target, +0x760 attached to,
  +0xCBC free aim, +0xCC0 the free aim's dummy object. Control 0x347030, target and aim 0x34AF20.
- TheCamera 0x43BBF0: active camera +0x10C, cameras +0x220 (0x2B0 each). In a camera: +0x40 mode (4 follow, 18 / 22 vehicle, 7
  sniper, 8 / 34 / 45 / 46 scopes, 11 lock-on), +0xE0 pitch, +0xE8 FOV, +0xF0 heading, +0x1C0 front, +0x1D0 source.
- The lock-on camera (0x280E28) turns about a point 0.55 to Toni's right (0x27BD68). In free aim the game turns him to the dummy
  itself; with the free-aim flag hidden from his control (so that he can walk) nothing does, and `faceAim` turns him.
- After free aim the game writes the follow camera's heading twice, the second time (at 60 fps) between two updates.
- Vehicle radio: +0x2A0, 0-9 stations, 10 off. L1 presses are counted at 0x3D0790 and added to it modulo 11 (0x16A1A8).
- FireInstantHit 0x2A4BF8, its line test for a locked-on shooter returns to 0x2A52F8.

## The pause menu (2026-12-28; `src/game/lcs_frontend.cpp`)

- Manager 0x634610: +0 tab (1 map, 2 brief, 3 game, 4 stats, 5 controls, 6 audio, 7 display), +0x588 page, +0x58C item, +0x5B4 the
  page has the focus (else the tabs), +0x488 map zoom, +0x48C / +0x490 its middle. Open while 0x3D9CB4 (user pause) is set.
- Pages 0x393A30, 0x116 bytes: name (8), 15 items of 18 bytes: action, name, slot, target page, x, y, align, on a 480x272 screen.
  D-pad links between tabs: 0x3CA750, 0x18 bytes a tab.
- Values: brightness 0x3D8B84 (0x80-0x180), radio and effects volume 0x3D8B7C / 0x3D8B78 (0-0x7F), station 0x3D8B80.

## The 2D pass (2026-12-28; `src/game/lcs_hud.cpp`, `src/game/lcs_volume.cpp`)
Read in the code, then checked in pictures at 4:3, 16:9, 21:9 and 32:9.

- Each picture: 2D pass 0x1F6338, menus 0x1F65C8, fade 0x1F4280, last text flush 0x1F66D0; 0x1F4C88 sends the display list
  (the end-of-frame hook). `CHud::Draw` 0x23F438, menu 0x339200, loading screens 0x1F5270 / 0x1F57B0.
- `RwIm2D` 0x2B1A70 (primitive, vertices, count), indexed 0x2B1AD0. A vertex is 16 bytes: u, v (u16), RGBA, x, y (s16,
  640x448), z (u32). Text is batched at 0x6239E0, four vertices a glyph, sent from 0x320CB0. State: 0x144B58 (6 = depth test).
- `DrawRect` 0x3219C0 takes 480x272 coordinates (left, bottom, right, top). Radar map 0x115AE0, blips 0x117C08. The scope's side
  bars return to 0x23FB7C / 0x23FBC8; the cutscene bars are drawn at 0x28CF08 (flag 0x43BCD4, share 0x43BDC4).
- Volumes, 0-127: radio 0x3D8B7C (setter 0x2A1F08), effects 0x3D8B78 (setter 0x2A1EC8). A saved game writes both (0x2F6358).

## Scripts of our own (2026-12-28; `src/game/lcs_script.cpp`, `lcs_trainer.cpp`)

Read in the code and in the disc's scripts, then checked in play.

- `0x10A288` runs all scripts, once per unpaused frame. A script of ours is run right after it: its bytecode lies in its own
  record at +0x120..+0x200, local variables 0-47 are free. Models are asked for first and waited for.
- Text table `*(0x3D89B8)`: entries of a pointer (UTF-16) and an 8-character key, 2481 of them.
- Clock: hour `0x3D9B74`, minute `0x3D9B80`. Time scale `0x3D9CE4` (float). Current area `0x3D8430`: 0 outdoors, 1 the
  safehouses, 2 and 3 mission rooms. Model number: entity +0x58 (u16).
- Weather: forced `0x3DA190` (s16, -1 none), old `0x3D9CAA`, new `0x3D9CAC`. 0 sunny, 1 cloudy, 2 rain, 3 fog, 4 extra sunny,
  5 hurricane, 6 extra colours, 7 snow.
- Player record `0x408E40`: +0x16C never tired, +0x170 fast reload. Both and the forced weather go into a save, which
  `0x2F6A28` writes: the trainer gives the game's own values back there.
- Missions: command 0x41C starts one by number. `$G230` is 1 while one runs, a mission's text is loaded with 0x3A9.
  Leaving a safehouse as the game does: 0x4FF 0; 0x3B2 1; 0x1F0 1.0; 0x60D; 0x613 0; 0x4C0 0; `$G45C` = 0.

## Skinned models (2026-12-28; `src/game/lcs_roach.cpp`)

- `0x23AC48` puts a model's bone matrices into the display list once for each time it is drawn: a header (bones, mask 0xFF, 0xA8;
  the fourth word is never written) for VU data 0xA8, then four rows a bone from 0xA9 on. s4 is the mesh, 0x20 into its geometry.
- An entity's model is at +0x50; the link at its +8 stands 8 bytes after the pointer to the geometry. Model records:
  `*(0x3D8720)`, one pointer a model; +8 the name's hash (CRC-32 of the capitals, not inverted at the end), +0x24 the model.
- People in play have 24 bones, in cutscenes 53. At rest: X forwards (stored four times too large), Y left, Z up, in metres.
- Toni in play is model 0 (`plr`, `plr2`..`plr16` by outfit), in cutscenes `csplr`.. in the special models' places from 120 on.

## The free camera (2026-12-28; `src/game/lcs_freecam.cpp`)

- `0x28FAC8` CCamera::Process: chooses the mode, runs the active camera's update `0x27A380`, then its height routines
  `0x287020`, and builds the picture's matrix, planes and streaming from that camera: +0xE8 FOV, +0x160 target, +0x1C0 front,
  +0x1D0 source, +0x1F0 up. +0x121 is set while it blends from one camera to the next.
- One island is in memory (`0x3D9C54`: 1 Portland, 2 Staunton, 3 Shoreside). `0x18B768`, once a picture, loads another when the
  first word of the zones, `*(0x3D7750)`, says so: that is the island Toni is on. `0x2D3A60` (zones, place) gives a place's.
- Collision is loaded for places (`0x113A88`), by the island `0x113968` gives: for a place within 5 m of Toni the one in memory.
  With another island loaded for the camera he would lose the ground under him, so it is told his own.
- A save keeps the camera's position (`0x43BC20`), +0x15C and +0x1E4 of the camera, and the island in memory (`0x2F60A8`; read back
  by `0x2F6358`).
- `0x43BCD4` is set while the bars of a cutscene or a mission's scene are up. A person's state 0x36 dying, 0x37 dead, 0x3E arrested.
