// The number a graphics card has in lcs.ini (display.gpu), the same in the game and the launcher.
#pragma once

#include <cstdint>
#include <initializer_list>

namespace rhi
{
    // ordinal: 0, or n for the n+1th identical card. FNV-1a over the three numbers: stable across starts and builds;
    // positive (a settings choice value)
    inline int gpuId(uint32_t vendorId, uint32_t deviceId, int ordinal)
    {
        uint32_t h = 2166136261u;
        for (uint32_t v : {vendorId, deviceId, static_cast<uint32_t>(ordinal)})
            for (int i = 0; i < 4; ++i)
                h = (h ^ ((v >> (8 * i)) & 0xffu)) * 16777619u;
        const int id = static_cast<int>(h & 0x7fffffffu);
        return id ? id : 1;
    }
}
