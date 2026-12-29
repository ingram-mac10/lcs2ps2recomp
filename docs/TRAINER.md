# The trainer

F5, or Back + RB held on a gamepad, opens it. Nothing in it is on when the game starts. Arrow keys, the
mouse or the D-pad choose, Enter / click / A does it, Escape / right button / B goes back. The game goes on while it is open.

| Page | What |
|---|---|
| Player | God mode, heal and armour, never wanted, wanted level, money, infinite sprint, ignored by the police or by everyone, Cockroach-man |
| Weapons | All 33 that Toni can hold, three loadouts, unlimited ammunition, no reloading, fast reload, remove all |
| Vehicles | Cars, bikes, boats and four helicopters; indestructible, repair, flip, boost, paint |
| Teleport | 23 districts, and one position of your own until the game is closed |
| Camera | Free camera, its speed, bring Toni to it, hide the HUD |
| World | Time, stop the clock, weather, game speed, hide the HUD |
| Missions | The story missions and the side jobs, each from the place where it begins |

## What a save keeps

The switches themselves are never saved, and the game writes its own values into a save while they are on (never tired, fast
reload and the weather are the three it would have kept). What you were **given** is saved as if you had earned it: money,
weapons, ammunition, and the progress of a mission you finish. The menu says so where it applies. To be safe, save to
another slot after using it.

## Not offered

- The Dodo (does not move), the aeroplanes and two helicopters of the background (no controls, or they fall through the
  ground), the ferry and the train.
- The RC toys: Toni sits on top of them.

Missions out of order can behave in ways the game never planned: people, cars or doors of an earlier one may be missing.

## Cockroach-man

Toni drawn as a cockroach on two legs: a model of our own (`src/game/lcs_roach.cpp`) on Toni's skeleton, on foot, in vehicles
and in cutscenes. Only the drawing changes. Off at every start, and a save made with it on is an ordinary save. It needs the
models drawn without the VU1 (the default). Clothes from the wardrobe are worn, but not seen.

## Free camera

F5 > Camera > Free camera, or at any time F6 (Keyboard page: "Free camera"), or Back + LB on a gamepad. The same turns it off.
The game goes on; Toni stands still, and a vehicle he drives rolls out: land a
helicopter first, it comes down on its own and can kill him. Escape or Start still pauses, F2 and F5 still open: the
camera waits meanwhile.

| | Keyboard / mouse | Gamepad |
|---|---|---|
| Fly along the view, sideways | W / S, A / D | Left stick |
| Up, down | E or Space, Q | RT, LT |
| Look | Mouse | Right stick |
| Four times faster, four times slower | Shift, Ctrl | A, B |
| Closer, wider | X, Z | D-pad up, down |

- Speed 5, 10, 20, 40 or 80 m/s, the same at 30 and 60 pictures and at any game speed. It goes through walls.
- It reaches the edges of the map (1990 m from its middle each way), from 50 m below to 800 m above the sea. The game keeps one
  island in memory: above another one it stops for one or two seconds to load it, and again on the way back to Toni. Traffic and
  people are only where Toni is.
- **Bring Toni here** puts him, and the vehicle he drives, on the ground below the camera; over water he lands in it.
- It ends by itself when Toni dies or is arrested, when a mission or a cutscene starts, when he goes in or out of a building and
  when a game is loaded. Turned on during a cutscene it ends with it at the latest; turn it off to skip the cutscene.
- The game's own camera goes on underneath and is where it was afterwards. A save gets that one's place, not ours.

## How it works

`src/game/lcs_trainer.cpp` writes short scripts in the game's own script language (`lcs_script.h`) and has the game run them, so
spawning, weapons and missions go the way its missions do them. Details: [game-internals.md](game-internals.md), "Scripts of
our own". Tests use the control channel: `trainer state`, `trainer list vehicles`, `trainer spawn 137` and so on.
