// Behind everything: the sky, and on Home a city like Liberty City on a wet autumn evening, original artwork drawn with
// the renderer's own primitives: a hazy low sun behind a skyline of blocks, water towers and factory chimneys, a
// suspension bridge over the river and an elevated railway in front. Alive while Home shows and the game isn't
// running: smoke drifts, a train crosses, cars pass on the bridge, windows go on and off, rain and leaves fall. It
// stands still with reduce motion on. Every other screen draws once and sleeps.
// Origin of the structure (scene clock, traits, windows): THIRD_PARTY.md.
#include "shell.h"

#include "platform/platform.h"

#include <cmath>
#include <cstdint>

namespace screens
{
    using namespace render;
    using core::mix;
    using core::withAlpha;

    namespace
    {
        // the same "random" numbers every frame: a hash of an index into [0, 1)
        float hash(uint32_t n)
        {
            n ^= n >> 16;
            n *= 0x7FEB352Du;
            n ^= n >> 15;
            n *= 0x846CA68Bu;
            n ^= n >> 16;
            return float(n & 0xFFFFFF) / 16777216.0f;
        }

        float trait(int number, uint32_t which)
        {
            return hash(uint32_t(number) * 0x9E3779B9u ^ (which * 0x85EBCA6Bu + 0x27D4EB2Fu));
        }

        float smooth(float a, float b, float x)
        {
            const float t = core::clamp01((x - a) / (b - a));
            return t * t * (3 - 2 * t);
        }

        struct Scene
        {
            float w = 0, h = 0, s = 0; // size, and the smaller side (what the scene scales with)
            float water = 0;           // the river's far bank
            float t = 0;               // the ambient clock, seconds
        };

        void sky(const Scene &S, float hero)
        {
            gradient({0, 0, S.w, S.h}, theme::kSky, theme::kNight);
            if (hero <= 0.01f)
                return;
            gradient({0, 0, S.w, S.water}, theme::kSky, mix(theme::kSky, theme::kHorizon, 0.75f * hero));
            // the sun, a pale spot in the haze
            const float cx = S.w * 0.47f, cy = S.water - S.s * 0.17f, r = S.s * 0.055f;
            shadow({cx - r * 4, cy - r * 2.6f, r * 8, r * 5.2f}, withAlpha(theme::kAccentHi, 0.22f * hero), r * 2.2f, r * 2);
            circle(cx, cy, r, withAlpha(mix(theme::kAccentHi, theme::kHorizon, 0.25f), 0.55f * hero));
        }

        // long flat clouds, crossing in several minutes
        void clouds(const Scene &S)
        {
            for (uint32_t i = 0; i < 9; ++i)
            {
                const float len = S.s * (0.35f + 0.45f * hash(i * 7 + 1)), thick = S.s * (0.018f + 0.03f * hash(i * 7 + 2));
                const float span = S.w + len * 2;
                const float x = std::fmod(hash(i * 7 + 3) * span + S.t * px(1.5f + 3.0f * hash(i * 7 + 4)), span) - len;
                const float y = S.h * (0.09f + 0.40f * hash(i * 7 + 5));
                shadow({x, y, len, thick}, withAlpha(theme::kCloud, 0.55f), thick * 0.9f, thick * 0.5f);
            }
        }

        // a building's windows: each goes on or off now and then, on its own schedule
        void windows(const Scene &S, Rect body, uint32_t building, float scale, float strength)
        {
            const float ww = px(2.4f) * scale, wh = px(3) * scale, gx = px(6) * scale, gy = px(8) * scale;
            const float top = px(7) * scale;
            const int cols = int((body.w - px(6) * scale) / gx), rows = int((body.h - top - px(4) * scale) / gy);
            if (cols <= 0 || rows <= 0)
                return;
            const float x0 = body.x + (body.w - float(cols - 1) * gx - ww) * 0.5f;
            for (int r = 0; r < rows; ++r)
                for (int c = 0; c < cols; ++c)
                {
                    const uint32_t id = building * 977 + uint32_t(r) * 31 + uint32_t(c);
                    const float epoch = std::floor(S.t / 50.0f + hash(id * 3) * 50.0f);
                    if (hash(id * 5 + uint32_t(epoch) * 7919) > 0.26f)
                        continue;
                    rect({x0 + float(c) * gx, body.y + top + float(r) * gy, ww, wh},
                         withAlpha(theme::kLights, strength * (0.6f + 0.4f * hash(id * 9))));
                }
        }

        // a wooden tank on legs with a pointed roof
        void waterTower(float cx, float ground, float size, Color c)
        {
            const float w = size * 0.62f, tankTop = ground - size, tankBottom = ground - size * 0.45f;
            rect({cx - w * 0.5f, tankTop, w, tankBottom - tankTop}, c);
            const float roof[8] = {cx - w * 0.58f, tankTop, cx, tankTop - size * 0.24f, cx, tankTop - size * 0.24f, cx + w * 0.58f, tankTop};
            quad(roof, c);
            for (float leg : {-0.42f, 0.0f, 0.42f})
                line(cx + w * leg, tankBottom, cx + w * leg * 1.15f, ground, px(1.3f), c);
            line(cx - w * 0.45f, tankBottom, cx + w * 0.45f, ground, px(0.8f), c);
            line(cx + w * 0.45f, tankBottom, cx - w * 0.45f, ground, px(0.8f), c);
        }

        void chimney(const Scene &S, float cx, float base, float height, int number, Color c)
        {
            const float w0 = height * 0.13f, w1 = height * 0.085f, top = base - height;
            const float body[8] = {cx - w1 * 0.5f, top, cx + w1 * 0.5f, top, cx + w0 * 0.5f, base, cx - w0 * 0.5f, base};
            quad(body, c);
            rect({cx - w1 * 0.65f, top - px(1), w1 * 1.3f, px(3)}, c);
            // smoke: puffs that rise, lean with the wind and thin out
            constexpr int kPuffs = 14;
            for (int i = 0; i < kPuffs; ++i)
            {
                float age = S.t * 0.055f + float(i) / kPuffs;
                const float turn = std::floor(age);
                age -= turn;
                const float wobble = trait(int(turn) * kPuffs + i, uint32_t(number));
                const float r = height * (0.05f + 0.24f * age);
                const float x = cx + height * (1.5f * age * age + 0.25f * age) + (wobble - 0.5f) * r;
                const float y = top - height * (0.62f * age) + (wobble - 0.5f) * r * 0.6f;
                shadow({x - r, y - r * 0.7f, r * 2, r * 1.4f}, withAlpha(theme::kCloud, 0.42f * (1 - age) * smooth(0.0f, 0.06f, age)), r * 0.5f, r * 0.7f);
            }
        }

        void skyline(const Scene &S)
        {
            const Color haze = mix(theme::kSky, theme::kHorizon, 0.75f);
            for (int layer = 0; layer < 2; ++layer)
            {
                const Color c = mix(theme::kSkyline, haze, layer ? 0.30f : 0.62f);
                float x = -S.s * 0.02f;
                for (uint32_t i = 0; x < S.w; ++i)
                {
                    const uint32_t id = i * 13 + uint32_t(layer) * 4001;
                    const float bw = S.s * (layer ? 0.05f + 0.05f * hash(id + 1) : 0.03f + 0.045f * hash(id + 1));
                    // tall downtown on the right, warehouses under the words on the left and by the bridge
                    const float middle = smooth(0.42f, 0.56f, x / S.w) * (1 - smooth(0.80f, 0.97f, x / S.w));
                    const float bh = S.s * (layer ? 0.035f + (0.05f + 0.09f * middle) * hash(id + 2)
                                                  : 0.06f + (0.07f + 0.20f * middle) * hash(id + 2));
                    const Rect body{x, S.water - bh, bw + px(1), bh + px(1)};
                    rect(body, c);
                    if (!layer && hash(id + 3) > 0.72f && bh > S.s * 0.14f) // a setback and a mast
                    {
                        rect({body.x + bw * 0.2f, body.y - bh * 0.10f, bw * 0.6f, bh * 0.10f + px(1)}, c);
                        rect({body.cx() - px(0.7f), body.y - bh * 0.26f, px(1.4f), bh * 0.18f}, c);
                    }
                    if (layer && hash(id + 3) > 0.70f)
                        waterTower(body.x + bw * (0.3f + 0.4f * hash(id + 4)), body.y + px(1), S.s * 0.045f, c);
                    windows(S, body, id, layer ? 1.0f : 0.75f, (layer ? 0.75f : 0.35f) * (0.45f + 0.55f * theme::darkness));
                    x += bw;
                }
                if (!layer)
                {
                    const Color stack = mix(theme::kSkyline, haze, 0.45f);
                    chimney(S, S.w * 0.075f, S.water, S.s * 0.20f, 1, stack);
                    chimney(S, S.w * 0.115f, S.water, S.s * 0.16f, 2, stack);
                    chimney(S, S.w * 0.405f, S.water, S.s * 0.15f, 3, stack);
                }
            }
        }

        // the bridge: across the middle of the picture (the right belongs to Home's billboard)
        void bridge(const Scene &S)
        {
            const Color steel = mix(theme::kSkyline, theme::kAccent, 0.16f * theme::darkness + 0.10f);
            const float deck = S.water - S.s * 0.052f, top = S.water - S.s * 0.25f;
            const float a = S.w * 0.375f, b = S.w * 0.565f;     // the towers
            const float from = S.w * 0.24f, to = S.w * 0.70f;   // where the cables come down
            const float cable = std::max(1.0f, px(2.2f));
            auto hang = [&](float x0, float y0, float x1, float y1, float sag) {
                constexpr int kSteps = 26;
                float px0 = x0, py0 = y0;
                for (int i = 1; i <= kSteps; ++i)
                {
                    const float u = float(i) / kSteps;
                    const float x = x0 + (x1 - x0) * u, y = y0 + (y1 - y0) * u + sag * 4 * u * (1 - u);
                    line(px0, py0, x, y, cable, steel);
                    if (y < deck)
                        line(x, y, x, deck, std::max(0.8f, px(0.8f)), withAlpha(steel, 0.75f));
                    px0 = x;
                    py0 = y;
                }
            };
            hang(a, top, b, top, deck - top - S.s * 0.02f);
            hang(from, deck, a, top, S.s * 0.045f);
            hang(b, top, to, deck, S.s * 0.045f);
            // the deck and its truss
            rect({from, deck, to - from, px(5)}, steel);
            rect({from, deck + px(12), to - from, px(2)}, steel);
            const float bay = px(14);
            int n = 0;
            for (float x = from; x < to; x += bay, ++n)
                line(x, deck + (n & 1 ? px(12) : px(4)), x + bay, deck + (n & 1 ? px(4) : px(12)), px(1.2f), steel);
            for (float tower : {a, b})
            {
                const float w = S.s * 0.034f, leg = S.s * 0.008f;
                rect({tower - w * 0.5f, top - px(5), leg, S.water + S.s * 0.02f - top}, steel);
                rect({tower + w * 0.5f - leg, top - px(5), leg, S.water + S.s * 0.02f - top}, steel);
                for (float at : {0.0f, 0.26f, 0.52f})
                    rect({tower - w * 0.5f, top + (deck - top) * at, w, px(4)}, steel);
                line(tower - w * 0.4f, top + px(4), tower + w * 0.4f, top + (deck - top) * 0.26f, px(1.2f), steel);
                line(tower + w * 0.4f, top + px(4), tower - w * 0.4f, top + (deck - top) * 0.26f, px(1.2f), steel);
                rect({tower - w * 0.8f, S.water - px(3), w * 1.6f, S.s * 0.03f}, steel, px(2));
                // a warning light
                if (std::fmod(S.t + tower, 2.2f) < 1.1f)
                {
                    shadow({tower - px(4), top - px(13), px(8), px(8)}, withAlpha(theme::kRed, 0.6f), px(3), px(4));
                    circle(tower, top - px(9), px(1.7f), theme::kRed);
                }
            }
            // cars, by their lamps: white one way, red the other
            for (int i = 0; i < 12; ++i)
            {
                const bool right = i & 1;
                const float span = to - from, speed = S.w * (0.022f + 0.012f * trait(i, 1));
                float x = std::fmod(trait(i, 2) * span + S.t * speed, span);
                x = right ? from + x : to - x;
                const Color lamp = right ? theme::kRed : theme::kLights;
                rect({x, deck - px(3.2f), px(6), px(2.4f)}, mix(steel, theme::kSkyline, 0.6f), px(1));
                circle(right ? x : x, deck - px(2), px(1.2f), lamp);
            }
        }

        void river(const Scene &S)
        {
            const float depth = S.h - S.water;
            gradient({0, S.water, S.w, depth}, mix(theme::kSea, theme::kHorizon, 0.28f), theme::kNight);
            pushClip({0, S.water, S.w, depth});
            // the sun's light on it, broken by the waves
            const float cx = S.w * 0.47f;
            for (int i = 0; i < 12; ++i)
            {
                const float fi = float(i), y = S.water + px(4) + fi * px(7) * (1 + fi * 0.12f);
                const float w = S.s * (0.13f - 0.006f * fi) * (0.8f + 0.2f * std::sin(S.t * 1.0f + fi * 1.9f));
                rect({cx - w * 0.5f + std::sin(S.t * 0.6f + fi * 2.1f) * px(5), y, w, px(2)},
                     withAlpha(theme::kAccentHi, 0.26f - 0.019f * fi), px(1));
            }
            for (uint32_t i = 0; i < 70; ++i)
            {
                const float u = hash(i * 5 + 1), y = S.water + depth * u * u * 0.8f + px(2);
                const float len = px(14 + 60 * u) * (0.6f + 0.8f * hash(i * 5 + 2));
                const float x = std::fmod(hash(i * 5 + 3) * (S.w + len) + S.t * px(2 + 5 * u), S.w + len) - len;
                rect({x, y, len, std::max(1.0f, px(1))}, withAlpha(theme::kHorizon, (0.10f + 0.08f * std::sin(S.t * 0.8f + float(i))) * (1 - 0.6f * u)));
            }
            popClip();
            rect({0, S.water, S.w, std::max(1.0f, px(1.5f))}, theme::kSkyline);
        }

        // A cockroach sprayed on a car's side: overspray, a dark outline, the fill, a highlight, drips. From above, its head
        // toward `ahead` (+1 right, -1 left); the same colours by day and night, as paint has.
        void graffiti(Rect car, float ahead, Color paint, Color shade, uint32_t seed)
        {
            const float H = car.h, cx = car.cx(), cy = car.y + H * 0.50f;
            const Color outline = core::rgb(0x17101c), shine = core::rgb(0xfff4ea);
            const auto X = [&](float x) { return cx + ahead * x * H; };
            const auto Y = [&](float y) { return cy + y * H; };
            pushClip(car.inset(px(1), px(1)));
            // overspray
            shadow({cx - H * 1.05f, cy - H * 0.30f, H * 2.1f, H * 0.60f}, withAlpha(paint, 0.55f), H * 0.16f, H * 0.3f);
            for (uint32_t i = 0; i < 16; ++i)
                circle(cx + (hash(seed + i * 3) - 0.5f) * H * 3.4f, cy + (hash(seed + i * 3 + 1) - 0.5f) * H * 0.95f,
                       H * (0.010f + 0.018f * hash(seed + i * 3 + 2)), withAlpha(paint, 0.75f));
            struct Stroke
            {
                float x0, y0, x1, y1, w;
            };
            // legs in two parts, antennae in three, and the body's three capsules (wings, shield, head), in car heights
            static constexpr Stroke kLimbs[] = {
                {0.42f, 0.14f, 0.62f, 0.34f, 0.075f}, {0.62f, 0.34f, 0.86f, 0.37f, 0.06f}, {0.42f, -0.14f, 0.62f, -0.34f, 0.075f},
                {0.62f, -0.34f, 0.86f, -0.37f, 0.06f}, {0.08f, 0.16f, 0.02f, 0.37f, 0.075f}, {0.02f, 0.37f, -0.20f, 0.43f, 0.06f},
                {0.08f, -0.16f, 0.02f, -0.37f, 0.075f}, {0.02f, -0.37f, -0.20f, -0.43f, 0.06f}, {-0.30f, 0.16f, -0.62f, 0.35f, 0.075f},
                {-0.62f, 0.35f, -1.02f, 0.37f, 0.06f}, {-0.30f, -0.16f, -0.62f, -0.35f, 0.075f}, {-0.62f, -0.35f, -1.02f, -0.37f, 0.06f},
                {0.80f, 0.06f, 1.05f, 0.20f, 0.05f}, {1.05f, 0.20f, 1.34f, 0.24f, 0.045f}, {1.34f, 0.24f, 1.60f, 0.16f, 0.04f},
                {0.80f, -0.06f, 1.02f, -0.22f, 0.05f}, {1.02f, -0.22f, 1.30f, -0.31f, 0.045f}, {1.30f, -0.31f, 1.58f, -0.29f, 0.04f}};
            static constexpr Stroke kBody[] = {{-0.58f, 0, 0.30f, 0, 0.44f}, {0.46f, 0, 0.54f, 0, 0.38f}, {0.78f, 0, 0.80f, 0, 0.22f}};
            const float edge = std::max(px(1.2f), H * 0.05f);
            const auto stroke = [&](const Stroke &s, float more, Color c) { line(X(s.x0), Y(s.y0), X(s.x1), Y(s.y1), s.w * H + more, c); };
            for (const Stroke &s : kLimbs)
                stroke(s, edge * 1.4f, outline);
            for (const Stroke &s : kBody)
                stroke(s, edge * 2, outline);
            for (const Stroke &s : kLimbs)
                stroke(s, 0, paint);
            stroke(kBody[0], 0, paint);
            stroke(kBody[1], 0, shine);
            stroke(kBody[2], 0, paint);
            // the wing cases' lower half in the second colour, their seam, the highlight
            line(X(-0.56f), Y(0.12f), X(0.28f), Y(0.12f), H * 0.17f, shade);
            line(X(-0.76f), Y(0), X(0.34f), Y(0), std::max(px(1), H * 0.035f), outline);
            line(X(-0.42f), Y(-0.125f), X(0.14f), Y(-0.125f), H * 0.05f, withAlpha(shine, 0.9f));
            // paint that ran
            for (uint32_t i = 0; i < 4; ++i)
            {
                const float x = X(-0.55f + 0.29f * float(i) + 0.1f * hash(seed + 90 + i)), length = H * (0.10f + 0.16f * hash(seed + 80 + i));
                line(x, Y(0.20f), x, Y(0.20f) + length, std::max(px(1), H * 0.035f), shade);
                circle(x, Y(0.20f) + length, std::max(px(0.8f), H * 0.03f), shade);
            }
            popClip();
        }

        // the elevated railway across the front, a train on it every 40 s
        void railway(const Scene &S)
        {
            const Color iron = theme::darkness > 0.5f ? mix(theme::kSkyline, theme::kNight, 0.35f) : theme::kSkyline;
            const float rail = S.water + S.s * 0.075f, girder = S.s * 0.034f;

            constexpr float kEvery = 40, kCross = 15;
            const int run = int(std::floor(S.t / kEvery));
            const float since = S.t - float(run) * kEvery - 4;
            if (since > 0 && since < kCross)
            {
                const float carW = S.s * 0.19f, carH = S.s * 0.052f, gap = px(5), length = 5 * (carW + gap);
                const bool right = trait(run, 1) < 0.5f;
                const float along = (S.w + length) * since / kCross - length;
                const float x0 = right ? along : S.w - along - length;
                for (int car = 0; car < 5; ++car)
                {
                    const Rect body{x0 + float(car) * (carW + gap), rail - carH - px(3), carW, carH};
                    rect(body, mix(iron, theme::kSurfaceTop, 0.55f), Corners(px(4), px(4), px(1), px(1)));
                    rect({body.x, body.y + carH * 0.68f, carW, px(2)}, withAlpha(theme::kAccent, 0.8f));
                    for (int k = 0; k < 7; ++k)
                        rect({body.x + carW * (0.05f + 0.133f * float(k)), body.y + carH * 0.20f, carW * 0.095f, carH * 0.36f},
                             withAlpha(theme::kLights, 0.85f), px(1));
                    for (float bogie : {0.2f, 0.8f})
                        rect({body.x + carW * bogie - px(7), rail - px(4), px(14), px(4)}, iron, px(1));
                    if (car == 1)
                        graffiti(body, right ? 1.0f : -1.0f, core::rgb(0xff2f6d), core::rgb(0xa5154f), 11);
                    else if (car == 3)
                        graffiti(body, right ? 1.0f : -1.0f, core::rgb(0x27e0d8), core::rgb(0x0f8f9c), 47);
                }
                const float nose = right ? x0 + length - gap : x0;
                shadow({nose - px(9), rail - carH * 0.55f, px(18), px(10)}, withAlpha(theme::kLights, 0.7f), px(7), px(5));
            }

            rect({0, rail, S.w, px(3)}, iron);
            rect({0, rail + girder, S.w, px(4)}, iron);
            const float bay = girder * 1.05f;
            int n = 0;
            for (float x = 0; x < S.w + bay; x += bay, ++n)
            {
                line(x, rail + (n & 1 ? girder : 0) + px(1.5f), x + bay, rail + (n & 1 ? 0 : girder) + px(1.5f), px(2), iron);
                rect({x - px(1), rail, px(2), girder}, iron);
            }
            // columns in pairs, braced
            const float step = S.s * 0.36f, w = S.s * 0.014f, spread = S.s * 0.055f, foot = S.h;
            for (float x = step * 0.35f; x < S.w; x += step)
            {
                const float y0 = rail + girder;
                rect({x, y0, w, foot - y0}, iron);
                rect({x + spread, y0, w, foot - y0}, iron);
                line(x + w * 0.5f, y0 + S.s * 0.01f, x + spread + w * 0.5f, y0 + S.s * 0.075f, px(2), iron);
                line(x + spread + w * 0.5f, y0 + S.s * 0.01f, x + w * 0.5f, y0 + S.s * 0.075f, px(2), iron);
                rect({x, y0 + S.s * 0.075f, spread + w, px(3)}, iron);
            }
        }

        void weather(const Scene &S)
        {
            for (uint32_t i = 0; i < 110; ++i) // thin rain, leaning
            {
                const float speed = S.h * (0.9f + 0.5f * hash(i * 3 + 1)), len = px(9 + 8 * hash(i * 3 + 2));
                const float y = std::fmod(hash(i * 3) * S.h * 1.1f + S.t * speed, S.h * 1.1f) - len;
                const float x = std::fmod(hash(i * 11) * S.w * 1.1f - y * 0.16f + S.w, S.w * 1.1f);
                line(x, y, x - len * 0.16f, y + len, std::max(0.8f, px(0.8f)), withAlpha(theme::kContrail, 0.16f));
            }
            for (int i = 0; i < 16; ++i) // leaves
            {
                const float fall = px(16 + 14 * trait(i, 1)), span = S.h * 1.1f;
                const float y = std::fmod(trait(i, 2) * span + S.t * fall, span) - px(10);
                const float x = std::fmod(trait(i, 3) * S.w + S.t * px(9 + 12 * trait(i, 4)) + std::sin(S.t * 0.9f + float(i) * 2) * px(22), S.w + px(20)) - px(10);
                const float turn = S.t * (0.8f + trait(i, 5)) + float(i), size = px(3.2f + 2.2f * trait(i, 6));
                const float c = std::cos(turn), s = std::sin(turn), flat = 0.35f + 0.3f * std::sin(turn * 1.7f);
                const float leaf[8] = {x + c * size, y + s * size, x - s * size * flat, y + c * size * flat,
                                       x - c * size, y - s * size, x + s * size * flat, y - c * size * flat};
                quad(leaf, withAlpha(mix(theme::kAccent, theme::kAccentHi, trait(i, 7)), 0.75f));
            }
        }
    }

    void drawBackdrop(Rect r, float hero, bool alive)
    {
        Scene S;
        S.w = r.w;
        S.h = r.h;
        S.s = std::min(r.w, r.h);
        S.water = std::round(r.h * 0.70f);
        // the ambient clock: real time (a still picture with reduce motion on)
        S.t = ui::state.motion > 0 ? float(std::fmod(ui::state.wall + shell.options.clock, 3600.0)) : 9.0f;

        sky(S, hero);
        if (hero <= 0.01f)
            return;
        pushOpacity(hero);
        clouds(S);
        skyline(S);
        river(S);
        bridge(S);
        // the words on the left stay easy to read
        gradient({0, 0, S.w * 0.62f, S.h}, withAlpha(theme::kNight, 0.55f), withAlpha(theme::kNight, 0), {}, Gradient::Horizontal);
        railway(S);
        weather(S);
        popOpacity();

        // the next frame of the scene; never while the game runs (it wants the GPU) or with reduce motion on
        if (alive && ui::state.motion > 0)
            ui::wakeAt(ui::state.wall + (platform::window.focused ? 1.0 / 30.0 : 1.0 / 10.0));
    }
}
