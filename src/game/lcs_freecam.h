// The trainer's free camera (docs/TRAINER.md, "Free camera"): fly anywhere while the game goes on and Toni stands still.
//
// CCamera::Process (0x28FAC8) runs the active camera's update, then its height routines (0x287020), and builds the
// picture's camera - matrix, planes for culling, streaming - from what that camera holds: source, front, up, FOV. Flying,
// the height routines are left out and those fields are ours; before the next update the game finds its own in them
// again, so its camera goes on as if nothing had happened and is simply there when the flight ends. The island below the camera is loaded, with the ground of Toni's kept. A cutscene ends only
// when its camera has played its path, so the game's update always runs. LCS_FREECAM=0 installs none of it.
// Origin: THIRD_PARTY.md; the addresses are LCS's.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace lcs::freecam
{
    void install(PS2Runtime &runtime); // after the other camera hooks
    bool available();

    // Any thread: it is on and the game is in play. The pad then gives the game nothing but Start, and the keyboard, the
    // mouse and the gamepad fly (game/lcs_input.h).
    bool flying();

    // Game thread, round the writing of a save: it keeps the camera's place and the island, and gets the game's own.
    void beforeSave(uint8_t *ram);
    void afterSave(uint8_t *ram);

    struct Pose
    {
        bool active = false; // updated since it was turned on
        float x = 0, y = 0, z = 0;
        float yaw = 0, pitch = 0; // radians: yaw from +x toward +y, pitch up (+)
        float fov = 70;           // degrees
    };
    Pose pose(); // any thread: as of the last picture
}
