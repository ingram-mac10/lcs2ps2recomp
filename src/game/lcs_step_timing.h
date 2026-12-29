// What the game does once per picture, kept at the PS2's 30 a second when the 60 fps option draws 60.
#pragma once

class PS2Runtime;

namespace lcs
{
    void installStepTimingHooks(PS2Runtime &runtime);
}
