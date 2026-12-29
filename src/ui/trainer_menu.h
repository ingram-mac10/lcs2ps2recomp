// The trainer's menu (docs/TRAINER.md): a list at the left of the screen, over the running game, and short notices of what
// was done at the bottom right. The trainer key (controls.trainer_key, F5) or Back + RB on a gamepad opens and closes it;
// keyboard, numpad, mouse and gamepad work in it. While it is open the game gets no input. What it does: game/lcs_trainer.h.
// Imported from the project named in THIRD_PARTY.md; the mouse and the look are ours.
#pragma once

namespace ui
{
    void drawTrainerMenu(); // main thread, once per host frame inside the Dear ImGui frame, after the settings menu
    bool trainerMenuOpen();
    bool trainerMenuBlocksInput(); // open, or the keys that closed it still held
}
