#include "gif.h"

#include <cmath>

namespace core
{
    namespace
    {
        struct Reader
        {
            const uint8_t *data;
            size_t size, at = 0;
            bool bad = false;

            int byte()
            {
                if (at >= size)
                {
                    bad = true;
                    return 0;
                }
                return data[at++];
            }
            int word()
            {
                const int low = byte();
                return low | byte() << 8;
            }
            void skip(size_t n)
            {
                if (n > size - at)
                    bad = true;
                else
                    at += n;
            }
            std::vector<uint8_t> blocks() // data sub-blocks, joined
            {
                std::vector<uint8_t> out;
                while (const int n = byte())
                {
                    const size_t from = at;
                    skip(size_t(n));
                    if (bad)
                        break;
                    out.insert(out.end(), data + from, data + at);
                }
                return out;
            }
        };

        bool lzw(const std::vector<uint8_t> &in, int minBits, std::vector<uint8_t> &out, size_t want)
        {
            if (minBits < 2 || minBits > 8)
                return false;
            const int clear = 1 << minBits, end = clear + 1;
            struct Entry
            {
                int16_t prefix;
                uint8_t first, last;
            };
            std::vector<Entry> table(4096);
            for (int i = 0; i < clear; ++i)
                table[size_t(i)] = {-1, uint8_t(i), uint8_t(i)};
            int bits = minBits + 1, next = end + 1, previous = -1;
            uint32_t buffer = 0;
            int have = 0;
            std::vector<uint8_t> run;
            for (size_t at = 0; out.size() < want;)
            {
                while (have < bits)
                {
                    if (at >= in.size())
                        return false;
                    buffer |= uint32_t(in[at++]) << have;
                    have += 8;
                }
                const int code = int(buffer & ((1u << bits) - 1));
                buffer >>= bits;
                have -= bits;
                if (code == clear)
                {
                    bits = minBits + 1;
                    next = end + 1;
                    previous = -1;
                    continue;
                }
                if (code == end)
                    break;
                if (code > next || (previous < 0 && code >= clear) || (code == next && previous < 0))
                    return false;
                run.clear();
                const bool fresh = code == next; // the string being made now: the previous one and its own first
                for (int c = fresh ? previous : code; c >= 0; c = table[size_t(c)].prefix)
                    run.push_back(table[size_t(c)].last);
                const uint8_t first = run.back();
                out.insert(out.end(), run.rbegin(), run.rend());
                if (fresh)
                    out.push_back(first);
                if (previous >= 0 && next < 4096)
                {
                    table[size_t(next)] = {int16_t(previous), table[size_t(previous)].first, first};
                    if (++next == 1 << bits && bits < 12)
                        ++bits;
                }
                previous = code;
            }
            return out.size() >= want;
        }
    }

    int Gif::frameAt(double seconds) const
    {
        if (frames.empty() || total <= 0)
            return 0;
        int ms = int(std::fmod(seconds * 1000.0, double(total)));
        for (size_t i = 0; i < delays.size(); ++i)
            if ((ms -= delays[i]) < 0)
                return int(i);
        return int(frames.size()) - 1;
    }

    bool decodeGif(const uint8_t *data, size_t size, Gif &out)
    {
        out = Gif();
        Reader r{data, size};
        if (size < 13 || data[0] != 'G' || data[1] != 'I' || data[2] != 'F')
            return false;
        r.skip(6);
        Gif gif;
        gif.width = r.word();
        gif.height = r.word();
        const int flags = r.byte();
        r.skip(2);
        if (gif.width <= 0 || gif.height <= 0 || gif.width > 2048 || gif.height > 2048)
            return false;
        const uint8_t *global = nullptr;
        if (flags & 0x80)
        {
            global = data + r.at;
            r.skip(size_t(3) << ((flags & 7) + 1));
        }
        std::vector<uint8_t> canvas(size_t(gif.width) * size_t(gif.height) * 4, 0);
        int transparent = -1, delay = 100, disposal = 0;
        while (!r.bad)
        {
            const int kind = r.byte();
            if (kind == 0x3B)
                break;
            if (kind == 0x21)
            {
                const int label = r.byte();
                const std::vector<uint8_t> body = r.blocks();
                if (label == 0xF9 && body.size() >= 4)
                {
                    disposal = body[0] >> 2 & 7;
                    delay = (body[1] | body[2] << 8) * 10;
                    if (delay < 20) // as browsers do
                        delay = 100;
                    transparent = body[0] & 1 ? body[3] : -1;
                }
                continue;
            }
            if (kind != 0x2C)
                return false;
            const int x0 = r.word(), y0 = r.word(), w = r.word(), h = r.word();
            const int local = r.byte();
            const uint8_t *colors = global;
            int count = global ? 2 << (flags & 7) : 0;
            if (local & 0x80)
            {
                colors = data + r.at;
                count = 2 << (local & 7);
                r.skip(size_t(count) * 3);
            }
            const int minBits = r.byte();
            std::vector<uint8_t> pixels;
            if (r.bad || !colors || w <= 0 || h <= 0 || x0 + w > gif.width || y0 + h > gif.height)
                return false;
            const std::vector<uint8_t> packed = r.blocks();
            if (r.bad || !lzw(packed, minBits, pixels, size_t(w) * size_t(h)))
                return false;
            const std::vector<uint8_t> before = canvas;
            int row = 0, step = local & 0x40 ? 8 : 1, pass = 0;
            for (int line = 0; line < h; ++line)
            {
                for (int x = 0; x < w; ++x)
                {
                    const int c = pixels[size_t(line) * size_t(w) + size_t(x)];
                    if (c == transparent || c >= count)
                        continue;
                    uint8_t *p = &canvas[(size_t(y0 + row) * size_t(gif.width) + size_t(x0 + x)) * 4];
                    p[0] = colors[c * 3];
                    p[1] = colors[c * 3 + 1];
                    p[2] = colors[c * 3 + 2];
                    p[3] = 255;
                }
                row += step;
                while (row >= h && step > 1) // interlaced: rows 0, 8.. then 4, 12.. then 2, 6.. then the odd ones
                {
                    ++pass;
                    row = 8 >> pass;
                    step = pass == 1 ? 8 : 16 >> pass;
                }
            }
            gif.frames.push_back(canvas);
            gif.delays.push_back(delay);
            gif.total += delay;
            if (disposal == 2)
                for (int y = y0; y < y0 + h; ++y)
                    for (int x = x0; x < x0 + w; ++x)
                        canvas[(size_t(y) * size_t(gif.width) + size_t(x)) * 4 + 3] = 0;
            else if (disposal == 3)
                canvas = before;
            transparent = -1;
            delay = 100;
            disposal = 0;
        }
        if (r.bad || gif.frames.empty())
            return false;
        out = std::move(gif);
        return true;
    }
}
