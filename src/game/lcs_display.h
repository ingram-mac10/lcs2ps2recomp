// The game's picture: widescreen and the 60 fps option.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace lcs
{
    void installDisplayHooks(PS2Runtime &runtime);
    // Display aspect / (4:3), 1 = the PS2's picture: the camera sees that much more to the sides. Any thread.
    void setAspectWidening(float ratio);
    // A picture every vblank instead of every second one. Any thread.
    void setSixtyFps(bool on);
    bool sixtyFps();
    uint64_t pictures(); // finished so far. Any thread
}
