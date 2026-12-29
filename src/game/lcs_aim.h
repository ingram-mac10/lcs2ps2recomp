// Free aim (docs/CONTROLS.md, "Free aim"): with Keyboard > Free aim (or Gamepad > Free aim) on, holding the target button
// with a gun aims where the mouse / right stick points instead of locking on to somebody.
//
// It is LCS's own free aim (R1, then L3: a lock-on to an invisible dummy object that the left stick moves, with a circle
// in the middle of the screen), driven by the host: the pad read enters it (R1 + L3 in one report), the mouse turns the
// dummy around Toni and the camera with it, his own update runs with the free-aim flag cleared so he moves as he does
// locked on with that weapon, the camera and the HUD run with it set, and his shots test their line from the camera
// through the circle. LCS_FREEAIM=0 installs none of it. Origin: THIRD_PARTY.md.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace lcs::aim
{
    void install(PS2Runtime &runtime);

    // What the pad read hands over, once per game frame (game thread).
    struct Input
    {
        bool want = false;                // the target button is held (or hip fire) and free aim is on for that device
        float turn = 0, tilt = 0;         // radians this frame: left +, up + (the mouse)
        float turnRate = 0, tiltRate = 0; // -1..1: left +, up + (the right stick)
    };
    // What the pad report gets.
    struct Output
    {
        bool own = false;    // free aim has the target button: R1 is `r1` and L3 `l3`, not the bindings'
        bool camera = false; // and the camera: the right stick centred, the mouse camera left alone
        bool r1 = false, l3 = false;
    };
    Output update(const Input &in);

    // The player's current weapon is one free aim works with (not melee, thrown, scopes, the camera).
    bool gunInHand();
    // Free aim is on, as of the last pad read.
    bool aiming();

    // Game thread: the mouse turned the follow camera by this much before its update.
    void mouseTurned(float turn);

    // Game thread, right after the CCam `cam`'s update and before the frame's camera is built from it: the follow camera,
    // back after free aim, looks where the aim did from its first frame.
    void cameraUpdated(uint32_t cam);
}
