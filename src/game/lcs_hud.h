// The HUD, text and menus as the game hands them to RenderWare: drawn sharp over the picture at the window's size, and in
// widescreen placed as Display > HUD asks. Origin: THIRD_PARTY.md (docs/game-internals.md, "The 2D pass").
#pragma once

class PS2Runtime;

namespace lcs
{
    // LCS_HUD_NATIVE=0: into the game's own picture as before (then only "Keep 4:3" and "Stretch" work).
    void installHudHooks(PS2Runtime &runtime);

    void setHudEdges(bool on);         // each element at the screen edge it is near; off: all in the middle. Any thread
    void setHudSqueeze(float factor);  // (4:3) / the picture's shape, 1 for none. Any thread
    void setCutsceneBars(bool on);     // the black bars above and below cutscenes. Any thread

    // Game thread, once a frame, before its display list goes out.
    void hudFrameEnd();
}
