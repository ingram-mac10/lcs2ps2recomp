// The game's pause menu (Map, Brief, Game, Stats, Controls, Audio, Display and the save / load pages) with the keyboard
// and the mouse, the PC way: Enter selects (Cross), Escape goes back (Triangle; on the tabs that closes the menu), the
// cursor shows, a click opens a tab, selects an item or changes an option, sliders follow the cursor, the wheel changes
// options and zooms the map, the map pans by dragging, the right button goes back. Everything goes through the game's own
// pad, whose buttons are left as they are. Origin: THIRD_PARTY.md.
// (docs/game-internals.md, "The pause menu").
#pragma once

#include <cstdint>

class PS2Runtime;

namespace lcs::frontend
{
    // LCS_MENU_MOUSE=0 leaves the menu to the pad (Enter / Escape still select / go back).
    void install(PS2Runtime &runtime);

    bool open(); // the pause menu is up; any thread

    // Main thread, once per host frame: where the cursor is over the menu's picture (4:3, in the middle of a wide one).
    void onHostFrame();

    // Game thread, at each pad read. `user`: the buttons the bindings and the gamepad press, and whether a stick is moved -
    // the player's own input, which takes over from the mouse. Returns the buttons the menu adds, once per game frame.
    uint16_t padButtons(uint16_t user, bool sticks, bool blocked);

    // Game thread: `key` is the menu's (Escape, Enter, the left / right mouse buttons, the wheel while the menu is up, or
    // still held from then): the bindings leave it out.
    bool ownsKey(int key);
}
