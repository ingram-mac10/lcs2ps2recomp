// The one supported disc. tools/lcs_disc.py holds the same values for the build.
#pragma once

namespace lcs::disc
{
    constexpr const char *kElfName = "SLUS_214.23";
    constexpr const char *kElfSha1 = "9b021b4c4e42087bb9b374709f26cf67744b75ab";
    constexpr const char *kTitle = "GTA: Liberty City Stories (USA, SLUS-21423)";

    enum ExitCode : int
    {
        kExitOk = 0,
        kExitError = 1, // anything else (an exception, the runtime stopping)
        kExitNoDisc = 2,
        kExitDiscUnreadable = 3,
        kExitWrongDisc = 4, // not SLUS_214.23, or another build of it
        kExitInitFailed = 5, // the runtime (window, renderer, sound) could not start
        kExitDeviceLost = 6,
    };
}
