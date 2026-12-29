# Controls

Keyboard, mouse and a gamepad all drive the same PS2 controller and can be mixed. Every
binding can be changed in the settings, in the game (F2) or in the launcher (Game settings): the **Keyboard** and **Gamepad**
pages (`src/settings/controls.h`, `src/game/lcs_input.cpp`).

| PS2 | Keyboard / mouse | Gamepad |
|---|---|---|
| Left stick | W A S D | Left stick |
| Right stick (camera) | I J K L, the mouse | Right stick |
| D-pad | Arrow keys | D-pad |
| Cross | Shift | A |
| Square | Space | X |
| Triangle | F | Y |
| Circle | Ctrl, left mouse button | B |
| L1 / R1 | Q / E, right mouse button | LB / RB |
| L2 / R2 | 1, Z / 3, X | LT / RT |
| L3 / R3 | C / V | stick clicks |
| Start (pause menu) | Escape | Start |
| Select | Backspace | Back |

**Driving**: W accelerates (Cross), S brakes and reverses (Square), Space is the handbrake (R1), keypad 8 / 5 lean. A and D
steer. On foot these keys keep their bindings above.

**Mouse**: turns the camera on foot 1:1, and behind a vehicle, where it stays put for 1.5 s after the mouse stops and then
goes back behind the vehicle. The left button attacks, the right button targets. The wheel changes weapon on foot, the radio
station in a vehicle and the zoom in a scope. Sensitivity, inversion and the return time are on the Keyboard page.

**Free aim** (off by default, one switch for the mouse and one for the gamepad): holding the target button with a gun aims at
the circle in the middle of the screen instead of locking on; shots go through the circle, and Toni can walk as he can when
locked on with that gun.

**Pause menu**: arrow keys and Enter, Escape goes back. With the mouse: click a tab or an item, click or drag a slider, click
a radio station, right button goes back; on the map drag to move it and turn the wheel to zoom.

**Our menus**: F2 or Back + Start held opens the settings, F5 or Back + RB held the [trainer](TRAINER.md), F6 or Back + LB
turns the trainer's [free camera](TRAINER.md#free-camera) on and off. The keys can be changed on the Keyboard page. Back alone
is the PS2's Select once it is let go.

Switches for finding faults (environment): `LCS_INPUT_MAP=0` (plain bindings), `LCS_CARCAM=0`, `LCS_FREEAIM=0`,
`LCS_FOOT_WALL=0`, `LCS_MENU_MOUSE=0`, `LCS_FREECAM=0`.
