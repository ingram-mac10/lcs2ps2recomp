// An animated GIF as whole RGBA frames (straight alpha), the size of its canvas.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace core
{
    struct Gif
    {
        int width = 0, height = 0;
        std::vector<std::vector<uint8_t>> frames;
        std::vector<int> delays; // milliseconds
        int total = 0;           // of all delays

        int frameAt(double seconds) const; // looping
    };

    // false (and no frames) when the data isn't a GIF this reads completely
    bool decodeGif(const uint8_t *data, size_t size, Gif &out);
}
