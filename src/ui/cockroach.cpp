// See cockroach.h. Drawn as rectangles of whole screen pixels, so it is crisp at every size.
#include "ui/cockroach.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace ui
{
    namespace
    {
        // Facing right. o outline, b wing case, d its dark seam, h shine, c the pale shield behind the head, e eye
        const char *const kBody[] = {
            ".......oooooooo..........",
            "....ooobhhhhhhbooooo.....",
            "..oobbhhhbbbbbbbbocco....",
            ".obbbbbbbbbbbbbbbocccoo..",
            "obbdddddddddddbbbocccoeo.",
            "oobbbbbbbbbbbbbbbocccooo.",
            "..oooooooooooooooooooo...",
        };
        constexpr int kWidth = 25, kBodyHeight = 7, kLegHeight = 4, kAntennaHeight = 7;
        constexpr int kHeight = kBodyHeight + kLegHeight + kAntennaHeight;
        // its three legs on this side, and the far side's a step apart: two frames that swap while it walks
        const char *const kLegs[2][kLegHeight] = {
            {
                "....oo....oo.....oo......",
                "...o.....o.........o.....",
                "..o......o..........o....",
                ".oo.....oo..........oo...",
            },
            {
                ".....oo..oo.......oo.....",
                "....o......o.....o.......",
                "...o........o....o.......",
                "..oo........oo...oo......",
            },
        };

        ImU32 colour(char c)
        {
            switch (c)
            {
            case 'o': return IM_COL32(58, 26, 14, 255);
            case 'b': return IM_COL32(146, 72, 32, 255);
            case 'd': return IM_COL32(104, 48, 22, 255);
            case 'h': return IM_COL32(214, 132, 70, 255);
            case 'c': return IM_COL32(252, 238, 230, 255);
            case 'e': return IM_COL32(252, 238, 230, 255);
            default: return 0;
            }
        }

        struct Pose
        {
            float at = 0;        // 0..1 along the edge
            bool right = true;
            bool walking = false;
        };

        // There and back with rests on the way, by the clock alone
        Pose poseAt(double seconds)
        {
            struct Leg
            {
                double length;
                float from, to;
            };
            static constexpr Leg kPath[] = {{4.0, 0.12f, 0.46f}, {2.5, 0.46f, 0.46f}, {5.0, 0.46f, 0.92f}, {1.8, 0.92f, 0.92f},
                                            {3.0, 0.92f, 0.70f}, {3.2, 0.70f, 0.70f}, {6.5, 0.70f, 0.12f}, {2.0, 0.12f, 0.12f}};
            double total = 0;
            for (const Leg &l : kPath)
                total += l.length;
            double t = std::fmod(std::max(0.0, seconds), total);
            Pose p;
            for (const Leg &l : kPath)
            {
                if (l.to != l.from)
                    p.right = l.to > l.from;
                if (t < l.length)
                {
                    p.at = l.from + (l.to - l.from) * static_cast<float>(t / l.length);
                    p.walking = l.to != l.from;
                    return p;
                }
                t -= l.length;
            }
            return p;
        }
    }

    void drawCockroach(ImDrawList *draw, float left, float right, float edge, float room, double seconds)
    {
        const int fits = static_cast<int>(room) / (kHeight + 1);
        const int pixel = std::min(fits, std::max(1, static_cast<int>((right - left) / 190.0f)));
        const float walk = right - left - static_cast<float>((kWidth + 12) * pixel); // 12: the antennae reach ahead
        if (pixel < 1 || walk <= 0.0f)
            return;
        const Pose pose = poseAt(seconds);
        // whole art pixels along the way: it steps instead of sliding between screen pixels
        const float x0 = std::floor(left) + static_cast<float>(6 * pixel) + std::floor(walk * pose.at / pixel) * pixel;
        const float y0 = std::floor(edge) - static_cast<float>(kHeight * pixel);
        const auto dot = [&](int x, int y, ImU32 c, int shift = 0) {
            const int column = pose.right ? x : kWidth - 1 - x;
            const float px = x0 + static_cast<float>((column + shift) * pixel), py = y0 + static_cast<float>(y * pixel);
            draw->AddRectFilled(ImVec2(px, py), ImVec2(px + pixel, py + pixel), c);
        };
        const auto art = [&](const char *const *rows, int count, int top, int shift, ImU32 all) {
            for (int y = 0; y < count; ++y)
                for (int x = 0; x < kWidth; ++x)
                    if (const ImU32 c = colour(rows[y][x]))
                        dot(x, top + y, all ? all : c, shift);
        };
        const int step = pose.walking ? static_cast<int>(seconds * 9.0) & 1 : 0;
        // now and then its edges split into cyan and red for a moment
        const double glitch = std::fmod(seconds, 5.3);
        if (glitch < 0.12 || (glitch > 0.2 && glitch < 0.27))
            for (int side : {-1, 1})
            {
                const ImU32 c = side < 0 ? IM_COL32(0, 240, 240, 255) : IM_COL32(255, 24, 80, 255);
                art(kBody, kBodyHeight, kAntennaHeight, side, c);
                art(kLegs[step], kLegHeight, kAntennaHeight + kBodyHeight, side, c);
            }
        art(kLegs[step], kLegHeight, kAntennaHeight + kBodyHeight, 0, 0);
        art(kBody, kBodyHeight, kAntennaHeight, 0, 0);
        // two long antennae, curved forward, that feel about: quicker while it rests
        for (int a = 0; a < 2; ++a)
        {
            const double sway = std::sin(seconds * (pose.walking ? 5.0 : 3.1) + a * 1.9) * (pose.walking ? 0.8 : 1.6);
            const int reach = a ? 11 : 8, rise = a ? 6 : 10;
            int lastY = -1;
            for (int i = 0; i <= reach; ++i)
            {
                const float t = static_cast<float>(i) / static_cast<float>(reach);
                const int y = std::clamp(kAntennaHeight + 3 - static_cast<int>(std::lround(rise * std::sqrt(t) + sway * t * t)), 0, kAntennaHeight + 3);
                const int from = lastY < 0 ? y : std::min(y, lastY > y ? lastY - 1 : lastY), to = lastY < 0 ? y : std::max(y, lastY - 1);
                for (int k = from; k <= to; ++k)
                    dot(21 + i, k, colour(k < kAntennaHeight - 1 ? 'c' : 'o'));
                lastY = y;
            }
        }
    }
}
