// See lcs_roach.h. Toni at rest (read from the vertices the game sends): metres, X forwards, Y to the left, Z up, the middle
// of the pelvis at 0, arms held out along Y. X is stored at four times its size, which the bones' first row takes back.
// Bones: 1 pelvis, 2 waist, 3 chest, 4 neck, 5 head; left 6 collar, 7 upper arm, 8 forearm, 9 hand, 16 thigh, 17 shin,
// 18 foot; right 11..14, 20..22. kJaw is the head but in cutscenes, where the jaw moves.
#include "game/lcs_roach.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>

namespace lcs::roach
{
    namespace
    {
        std::atomic<bool> g_on{false}, g_used{false};

        constexpr int kJaw = 23;
        constexpr int kPlayBones[24] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 5};
        constexpr int kCutsceneBones[24] = {0, 1, 2, 3, 4, 5, 29, 30, 31, 32, 32, 36, 37, 38, 39, 39, 43, 44, 45, 45, 48, 49, 50, 8};

        struct V3
        {
            float x, y, z;
        };
        V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
        V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
        V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
        float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
        V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
        V3 unit(V3 a)
        {
            const float l = std::sqrt(dot(a, a));
            return l > 1e-9f ? a * (1.0f / l) : V3{0, 0, 1};
        }
        V3 mirror(V3 a, float side) { return {a.x, a.y * side, a.z}; }

        struct Bones
        {
            int a, b;
            float second; // b's share
        };
        struct Point
        {
            V3 pos, normal;
            Bones bones;
            float sway, phase; // metres the tip may move, and when
        };
        struct Part
        {
            float rgb[3];
            std::vector<Point> strip;
        };
        enum Paint
        {
            Shell,
            ShellLight,
            Streak,
            Rim,
            Belly,
            BellyDark,
            Limb,
            Spine,
            Eye,
            Glint,
            Paints
        };
        constexpr float kPaint[Paints][3] = {{.21f, .080f, .035f}, {.31f, .125f, .050f}, {.52f, .270f, .110f}, {.60f, .370f, .150f},
                                             {.49f, .285f, .120f}, {.26f, .125f, .055f}, {.30f, .135f, .055f}, {.13f, .060f, .030f},
                                             {.035f, .025f, .030f}, {.70f, .72f, .80f}};

        struct Ring // one cross-section: centre, two half axes
        {
            V3 at, u, v;
            Bones bones;
            float sway = 0.0f;
        };

        class Builder
        {
        public:
            std::vector<Part> parts{Paints};
            Builder()
            {
                for (int k = 0; k < Paints; ++k)
                    std::copy(kPaint[k], kPaint[k] + 3, parts[k].rgb);
            }

            // Rings joined to a skin, from angle to angle (0 is u, a quarter turn is v)
            void loft(Paint paint, const std::vector<Ring> &rings, int sides, float from = 0.0f, float to = 6.2831853f, float phase = 0.0f)
            {
                const int rows = static_cast<int>(rings.size()), n = sides + 1;
                std::vector<Point> grid(size_t(rows) * n);
                for (int r = 0; r < rows; ++r)
                    for (int s = 0; s < n; ++s)
                    {
                        const float a = from + (to - from) * s / sides;
                        const Ring &q = rings[r];
                        grid[r * n + s] = {q.at + q.u * std::cos(a) + q.v * std::sin(a), {}, q.bones, q.sway, phase};
                    }
                const bool closed = to - from > 6.28f;
                for (int r = 0; r < rows; ++r)
                    for (int s = 0; s < n; ++s)
                    {
                        const auto at = [&](int i, int j) {
                            i = std::clamp(i, 0, rows - 1);
                            j = closed ? (j + sides) % sides : std::clamp(j, 0, sides);
                            return grid[i * n + j].pos;
                        };
                        V3 along = at(r + 1, s) - at(r - 1, s), around = at(r, s + 1) - at(r, s - 1);
                        const V3 out = grid[r * n + s].pos - rings[r].at;
                        V3 normal = cross(around, along);
                        if (dot(normal, normal) < 1e-14f) // a tip
                            normal = r == 0 ? rings[0].at - rings[1].at : rings[r].at - rings[r - 1].at;
                        else if (dot(normal, out) < 0.0f)
                            normal = normal * -1.0f;
                        grid[r * n + s].normal = unit(normal);
                    }
                std::vector<Point> &strip = parts[paint].strip;
                for (int r = 0; r + 1 < rows; ++r)
                    for (int s = 0; s < n; ++s)
                    {
                        const Point &p = grid[r * n + s], &q = grid[(r + 1) * n + s];
                        if (s == 0)
                        {
                            if (!strip.empty())
                                strip.push_back(Point(strip.back()));
                            strip.push_back(p);
                        }
                        strip.push_back(p);
                        strip.push_back(q);
                    }
            }

            struct Step
            {
                V3 at;
                float radius;
                Bones bones;
                float sway = 0.0f;
            };
            // A round limb through the steps
            void tube(Paint paint, const std::vector<Step> &steps, int sides, float side = 1.0f, float phase = 0.0f, float flat = 1.0f)
            {
                std::vector<Ring> rings;
                for (size_t k = 0; k < steps.size(); ++k)
                {
                    const V3 before = steps[k ? k - 1 : 0].at, after = steps[std::min(k + 1, steps.size() - 1)].at;
                    const V3 t = unit(after - before), u = unit(cross(t, std::fabs(t.x) < .8f ? V3{1, 0, 0} : V3{0, 0, 1}));
                    const V3 v = cross(t, u);
                    rings.push_back({mirror(steps[k].at, side), mirror(u * steps[k].radius, side), mirror(v * (steps[k].radius * flat), side),
                                     steps[k].bones, steps[k].sway});
                }
                loft(paint, rings, sides, 0.0f, 6.2831853f, phase);
            }
            void ball(Paint paint, V3 at, V3 r, Bones bones, int rows, int sides)
            {
                std::vector<Ring> rings;
                for (int k = 0; k <= rows; ++k)
                {
                    const float a = 3.14159265f * k / rows, s = std::max(std::sin(a), 1e-4f);
                    rings.push_back({at + V3{0, 0, r.z * std::cos(a)}, {r.x * s, 0, 0}, {0, r.y * s, 0}, bones});
                }
                loft(paint, rings, sides);
            }
            void spine(V3 at, V3 tip, float radius, Bones bones)
            {
                tube(Spine, {{at, radius, bones}, {tip, radius * .12f, bones}}, 3);
            }
        };

        // Which bones carry the trunk at a height
        Bones trunk(float z)
        {
            if (z > .36f)
                return {3, 3, 0.0f};
            if (z > .22f)
                return {2, 3, (z - .22f) / .14f};
            if (z > .12f)
                return {2, 2, 0.0f};
            return z > -.02f ? Bones{1, 2, (z + .02f) / .14f} : Bones{1, 1, 0.0f};
        }

        std::vector<Part> build()
        {
            Builder b;
            // the trunk: rings of the belly, drawn in at each seam
            struct Size
            {
                float z, x, y;
            };
            constexpr Size kTrunk[] = {{-.17f, .055f, .085f}, {-.10f, .115f, .15f}, {.02f, .135f, .168f}, {.16f, .137f, .168f},
                                       {.32f, .142f, .178f},  {.46f, .142f, .186f}, {.56f, .118f, .165f}, {.63f, .075f, .095f},
                                       {.69f, .052f, .056f}};
            const auto trunkSize = [&](float z) {
                size_t k = 0;
                while (k + 2 < std::size(kTrunk) && z > kTrunk[k + 1].z)
                    ++k;
                const float t = std::clamp((z - kTrunk[k].z) / (kTrunk[k + 1].z - kTrunk[k].z), 0.0f, 1.0f);
                return Size{z, kTrunk[k].x + (kTrunk[k + 1].x - kTrunk[k].x) * t, kTrunk[k].y + (kTrunk[k + 1].y - kTrunk[k].y) * t};
            };
            const auto trunkRing = [&](float z, float scale) {
                const Size s = trunkSize(z);
                return Ring{{-.012f, 0, z}, {s.x * scale, 0, 0}, {0, s.y * scale, 0}, trunk(z)};
            };
            constexpr int kSegments = 9;
            for (int k = 0; k < kSegments; ++k)
            {
                const float z0 = -.17f + .74f * k / kSegments, z1 = -.17f + .74f * (k + 1) / kSegments, h = z1 - z0;
                b.loft(Belly, {trunkRing(z0 + h * .10f, .965f), trunkRing(z0 + h * .45f, 1.02f), trunkRing(z0 + h * .88f, 1.0f)}, 14);
                b.loft(BellyDark, {trunkRing(z0 + h * .88f, 1.0f), trunkRing(z1, .925f), trunkRing(z1 + h * .10f, .965f)}, 14);
            }
            b.loft(BellyDark, {trunkRing(.57f, .96f), trunkRing(.63f, 1.0f), {{.0f, 0, .69f}, {.05f, 0, 0}, {0, .054f, 0}, {4, 4, 0}},
                               {{.02f, 0, .74f}, {.045f, 0, 0}, {0, .05f, 0}, {5, 5, 0}}}, 10);
            b.loft(BellyDark, {trunkRing(-.17f, .01f), trunkRing(-.17f + .74f / kSegments * .10f, .965f)}, 14);

            // the wing cases on the back, the left over the right
            struct Case
            {
                float z, wide, off;
            };
            constexpr Case kCase[] = {{.60f, .72f, .000f}, {.52f, .95f, .010f}, {.40f, 1.06f, .014f}, {.26f, 1.08f, .016f}, {.12f, 1.05f, .018f},
                                      {-.02f, 1.0f, .024f}, {-.15f, .90f, .034f}, {-.27f, .74f, .046f}, {-.37f, .50f, .056f}, {-.43f, .16f, .060f}};
            for (const float side : {1.0f, -1.0f})
            {
                const auto rings = [&](float lift) {
                    std::vector<Ring> out;
                    for (const Case &c : kCase)
                    {
                        const Size s = trunkSize(std::max(c.z, .02f));
                        const float x = s.x + .028f + lift + (side > 0 ? .006f : 0.0f), y = (s.y + .022f + lift) * c.wide;
                        out.push_back({{-.012f - c.off, 0, c.z}, {-x, 0, 0}, {0, y * side, 0}, trunk(c.z)});
                    }
                    return out;
                };
                b.loft(side > 0 ? ShellLight : Shell, rings(0.0f), 7, -.10f, 1.75f);
                b.loft(Shell, rings(.004f), 1, .0f, .09f);          // the seam
                b.loft(Streak, rings(.005f), 2, .52f, .70f);        // where the light lies on it
                b.loft(side > 0 ? Shell : ShellLight, rings(.004f), 1, 1.02f, 1.12f); // a vein
                b.loft(Rim, rings(.004f), 1, 1.62f, 1.77f);
            }

            // the shield over the shoulders
            {
                const V3 axis = unit({-.50f, 0, .86f}), front = unit(V3{axis.z, 0, -axis.x}), at{-.050f, 0, .565f};
                const auto ring = [&](float r) {
                    return Ring{at + axis * (.105f * std::sqrt(std::max(0.0f, 1.0f - r * r))), front * (.165f * r), V3{0, .232f * r, 0}, {3, 3, 0}};
                };
                b.loft(Rim, {ring(1.0f), ring(.96f), ring(.86f), ring(.74f)}, 20);
                b.loft(Shell, {ring(.74f), ring(.55f), ring(.30f), ring(.005f)}, 20);
                for (const float side : {1.0f, -1.0f}) // the two dark marks
                    b.loft(Spine, {{at + axis * .095f + front * .02f + V3{0, .085f * side, 0}, front * .075f, V3{0, .036f, 0}, {3, 3, 0}},
                                   {at + axis * .104f + front * .02f + V3{0, .080f * side, 0}, front * .045f, V3{0, .020f, 0}, {3, 3, 0}},
                                   {at + axis * .106f + front * .02f + V3{0, .080f * side, 0}, front * .002f, V3{0, .001f, 0}, {3, 3, 0}}}, 8);
            }

            // the head: broad above, narrow at the mouth
            constexpr Bones kHead{5, 5, 0.0f}, kMouth{kJaw, kJaw, 0.0f};
            {
                std::vector<Ring> rings;
                constexpr Size kSkull[] = {{.675f, .030f, .030f}, {.700f, .060f, .055f}, {.745f, .088f, .078f}, {.800f, .104f, .098f},
                                           {.855f, .104f, .104f}, {.900f, .084f, .088f}, {.930f, .050f, .054f}, {.942f, .002f, .002f}};
                for (const Size &s : kSkull)
                    rings.push_back({{.060f - (s.z - .675f) * .10f, 0, s.z}, {s.x, 0, 0}, {0, s.y, 0}, kHead});
                b.loft(ShellLight, rings, 14);
            }
            b.ball(Rim, {.128f, 0, .752f}, {.026f, .042f, .052f}, kHead, 6, 10);    // the face plate
            b.ball(Belly, {.128f, 0, .866f}, {.020f, .036f, .024f}, kHead, 5, 8);   // the brow
            for (const float side : {1.0f, -1.0f})
            {
                b.ball(Eye, {.080f, .083f * side, .838f}, {.052f, .037f, .062f}, kHead, 8, 12);
                b.ball(Glint, {.116f, .100f * side, .866f}, {.010f, .012f, .013f}, kHead, 4, 6);
                // jaws, feelers of the mouth
                b.tube(Spine, {{{.105f, .048f, .705f}, .020f, kMouth}, {{.140f, .044f, .680f}, .017f, kMouth}, {{.158f, .022f, .662f}, .011f, kMouth},
                               {{.160f, .004f, .655f}, .002f, kMouth}}, 6, side);
                b.tube(Limb, {{{.100f, .058f, .708f}, .009f, kMouth}, {{.140f, .078f, .690f}, .009f, kMouth}, {{.168f, .072f, .640f}, .008f, kMouth, .004f},
                              {{.172f, .060f, .600f}, .004f, kMouth, .010f}}, 5, side, side * 1.3f);
                // the antenna: up, forwards, then back over the shoulder
                std::vector<Builder::Step> steps;
                b.ball(Limb, {.105f, .040f * side, .905f}, {.020f, .018f, .020f}, kHead, 5, 8);
                constexpr V3 kPath[4] = {{.105f, .040f, .905f}, {.330f, .110f, 1.130f}, {.140f, .330f, 1.420f}, {-.230f, .400f, 1.330f}};
                constexpr int kSteps = 15;
                for (int k = 0; k <= kSteps; ++k)
                {
                    const float t = float(k) / kSteps, i = 1.0f - t;
                    const V3 p = kPath[0] * (i * i * i) + kPath[1] * (3 * i * i * t) + kPath[2] * (3 * i * t * t) + kPath[3] * (t * t * t);
                    steps.push_back({p, (.0115f - .0080f * t) * (k & 1 ? .80f : 1.12f), kHead, .070f * t * t});
                }
                b.tube(Limb, steps, 5, side, side * .9f);
            }

            for (const float side : {1.0f, -1.0f})
            {
                const bool left = side > 0;
                const int collar = left ? 6 : 11, upper = collar + 1, fore = collar + 2, hand = collar + 3;
                const int thigh = left ? 16 : 20, shin = thigh + 1, foot = thigh + 2;
                const auto at = [side](V3 p) { return mirror(p, side); };
                // arm
                b.ball(Shell, at({-.030f, .205f, .588f}), {.078f, .070f, .072f}, {collar, upper, .6f}, 7, 10);
                b.tube(Limb, {{{-.032f, .215f, .588f}, .050f, {collar, upper, .5f}}, {{-.034f, .270f, .590f}, .062f, {upper, upper, 0}},
                              {{-.036f, .360f, .588f}, .056f, {upper, upper, 0}}, {{-.036f, .450f, .585f}, .040f, {upper, upper, 0}},
                              {{-.036f, .490f, .585f}, .035f, {upper, fore, .5f}}}, 8, side);
                b.ball(Shell, at({-.036f, .490f, .585f}), {.043f, .040f, .043f}, {upper, fore, .5f}, 6, 8);
                b.tube(Limb, {{{-.034f, .495f, .585f}, .034f, {upper, fore, .6f}}, {{-.032f, .560f, .584f}, .050f, {fore, fore, 0}},
                              {{-.026f, .660f, .580f}, .040f, {fore, fore, 0}}, {{-.020f, .745f, .572f}, .026f, {fore, hand, .4f}}}, 8, side);
                for (int k = 0; k < 4; ++k)
                {
                    const float y = .545f + .050f * k;
                    b.spine(at({-.060f, y, .592f}), at({-.128f + .008f * k, y + .034f, .606f}), .011f, {fore, fore, 0});
                    if (k < 3)
                        b.spine(at({-.030f, y + .02f, .620f}), at({-.036f, y + .055f, .672f - .006f * k}), .010f, {fore, fore, 0});
                }
                b.ball(Shell, at({.004f, .785f, .566f}), {.036f, .046f, .027f}, {hand, hand, 0}, 6, 8);
                constexpr float kFinger[3] = {-.018f, .008f, .032f};
                for (const float x : kFinger)
                    b.tube(Limb, {{{x, .812f, .566f}, .014f, {hand, hand, 0}}, {{x + .003f, .855f, .562f}, .013f, {hand, hand, 0}},
                                  {{x + .004f, .888f, .545f}, .010f, {hand, hand, 0}}, {{x + .004f, .900f, .522f}, .002f, {hand, hand, 0}}}, 5, side);
                b.tube(Limb, {{{.030f, .775f, .560f}, .015f, {hand, hand, 0}}, {{.066f, .800f, .550f}, .012f, {hand, hand, 0}},
                              {{.084f, .835f, .540f}, .002f, {hand, hand, 0}}}, 5, side);
                // leg
                b.tube(Limb, {{{-.008f, .090f, .000f}, .070f, {1, thigh, .5f}}, {{-.006f, .098f, -.080f}, .090f, {thigh, thigh, 0}},
                              {{-.006f, .102f, -.200f}, .084f, {thigh, thigh, 0}}, {{-.010f, .104f, -.330f}, .058f, {thigh, thigh, 0}},
                              {{-.014f, .104f, -.410f}, .042f, {thigh, shin, .5f}}}, 9, side);
                b.ball(Shell, at({-.006f, .104f, -.410f}), {.054f, .050f, .056f}, {thigh, shin, .5f}, 6, 8);
                b.tube(Limb, {{{-.018f, .104f, -.415f}, .040f, {thigh, shin, .6f}}, {{-.036f, .106f, -.510f}, .056f, {shin, shin, 0}},
                              {{-.046f, .108f, -.660f}, .040f, {shin, shin, 0}}, {{-.054f, .110f, -.800f}, .029f, {shin, foot, .3f}},
                              {{-.054f, .110f, -.850f}, .030f, {foot, foot, 0}}}, 8, side);
                for (int k = 0; k < 5; ++k)
                {
                    const float z = -.480f - .066f * k, x = -.040f - .003f * k;
                    b.spine(at({x - .035f, .108f, z}), at({x - .108f + .008f * k, .116f, z - .040f}), .012f, {shin, shin, 0});
                    if (k < 4)
                        b.spine(at({x, .145f, z - .03f}), at({x - .012f, .200f - .008f * k, z - .074f}), .011f, {shin, shin, 0});
                }
                for (int k = 0; k < 3; ++k)
                    b.spine(at({-.080f, .104f, -.170f - .07f * k}), at({-.138f, .110f, -.215f - .07f * k}), .012f, {thigh, thigh, 0});
                b.tube(Limb, {{{-.110f, .110f, -.890f}, .012f, {foot, foot, 0}}, {{-.070f, .110f, -.880f}, .038f, {foot, foot, 0}},
                              {{.020f, .110f, -.888f}, .036f, {foot, foot, 0}}, {{.105f, .110f, -.900f}, .026f, {foot, foot, 0}},
                              {{.125f, .110f, -.905f}, .012f, {foot, foot, 0}}}, 8, side, 0.0f, 1.15f);
                for (const float y : {.088f, .134f})
                    b.tube(Spine, {{{.100f, y, -.900f}, .017f, {foot, foot, 0}}, {{.150f, y + (y > .11f ? .016f : -.016f), -.896f}, .012f, {foot, foot, 0}},
                                   {{.182f, y + (y > .11f ? .018f : -.018f), -.922f}, .002f, {foot, foot, 0}}}, 5, side);
                // the middle legs, folded at the ribs
                constexpr Bones kRib{2, 3, .5f};
                b.ball(Shell, at({.050f, .150f, .245f}), {.042f, .036f, .042f}, kRib, 5, 8);
                b.tube(Limb, {{{.050f, .150f, .245f}, .026f, kRib}, {{.105f, .225f, .275f}, .032f, kRib, .004f}, {{.150f, .285f, .270f}, .022f, kRib, .008f},
                              {{.176f, .290f, .235f}, .020f, kRib, .010f}, {{.200f, .245f, .140f}, .018f, kRib, .014f},
                              {{.215f, .200f, .060f}, .010f, kRib, .020f}, {{.235f, .185f, .030f}, .002f, kRib, .024f}}, 6, side, side * 2.1f);
                b.spine(at({.190f, .275f, .200f}), at({.232f, .305f, .165f}), .009f, kRib);
                b.spine(at({.202f, .245f, .145f}), at({.246f, .268f, .108f}), .009f, kRib);
            }
            return std::move(b.parts);
        }

        PS2Runtime::RecompiledFunction g_sendPalette;
        constexpr uint32_t kPedPointer = 0x00408E40u, kDrawList = 0x0043EA70u + 0x18u;

        // Cutscenes bring their own Toni for each outfit: model names csplr, csplr2..16 and cstoni_a as the game keeps them
        // (CRC-32 of the name in capitals, not inverted at the end), in the special models' places.
        constexpr uint32_t kModelInfos = 0x003D8720u, kFirstSpecial = 110u, kLastSpecial = 169u;
        constexpr uint32_t kCutsceneToni[] = {0x4A239456u, 0x4A9586D5u, 0x3D92B643u, 0xA3F623E0u, 0xD4F11376u, 0x4DF842CCu, 0x3AFF725Au, 0xAA406FCBu, 0xDD475F5Du, 0xFB07D0B2u, 0x8C00E024u, 0x1509B19Eu, 0x620E8108u, 0xFC6A14ABu, 0x8B6D243Du, 0x12647587u, 0x5A363A17u};

        // Writes a skinned model's bones into the display list. s4: the mesh, 0x20 into its geometry. The player's model is the
        // clump at ped +0x50; its only part's geometry stands 8 before the link at clump +8.
        PS2_GUEST_CC void sendPalette(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_used.load(std::memory_order_relaxed)) // the word is never written by the game: it has to be cleared, too
            {
                const auto word = [ram](uint32_t at) {
                    uint32_t v = 0;
                    std::memcpy(&v, ram + (at & 0x01FFFFFCu), 4);
                    return v;
                };
                const uint32_t mesh = GPR_U32(ctx, 20);
                const auto drawn = [&](uint32_t clump) {
                    const uint32_t link = clump ? word(clump + 8u) : 0u;
                    return link && mesh == word(link - 8u) + 0x20u;
                };
                bool toni = false;
                if (g_on.load(std::memory_order_relaxed))
                {
                    const uint32_t ped = word(kPedPointer), infos = word(kModelInfos);
                    toni = ped && drawn(word(ped + 0x50u));
                    for (uint32_t m = kFirstSpecial; infos && !toni && m <= kLastSpecial; ++m)
                        if (const uint32_t info = word(infos + 4u * m); info)
                            toni = std::count(std::begin(kCutsceneToni), std::end(kCutsceneToni), word(info + 8u)) && drawn(word(info + 0x24u));
                }
                const int32_t mark = toni ? kOurs : 0;
                std::memcpy(ram + ((word(kDrawList) + 0x1Cu) & 0x01FFFFFCu), &mark, 4);
            }
            g_sendPalette(ram, ctx, runtime);
        }
    }

    void enable(bool on)
    {
        if (on)
            g_used.store(true, std::memory_order_relaxed);
        g_on.store(on, std::memory_order_relaxed);
    }
    bool enabled() { return g_on.load(std::memory_order_relaxed); }

    void install(PS2Runtime &runtime)
    {
        constexpr uint32_t kSendPalette = 0x0023AC48u;
        g_sendPalette = runtime.lookupFunction(kSendPalette);
        if (g_sendPalette)
            runtime.replaceFunction(kSendPalette, &sendPalette);
    }

    const std::vector<Colour> &pose(const float *palette, uint32_t bones)
    {
        const int *const place = bones == kMostBones ? kCutsceneBones : kPlayBones;
        static const std::vector<Part> model = build();
        static std::vector<Colour> out(model.size());
        const float now = std::chrono::duration<float>(std::chrono::steady_clock::now().time_since_epoch() % std::chrono::hours(1)).count();
        for (size_t k = 0; k < model.size(); ++k)
        {
            std::copy(model[k].rgb, model[k].rgb + 3, out[k].rgb);
            out[k].strip.resize(model[k].strip.size());
            for (size_t i = 0; i < model[k].strip.size(); ++i)
            {
                const Point &p = model[k].strip[i];
                V3 at = p.pos;
                if (p.sway > 0.0f)
                    at = at + V3{std::sin(now * 2.6f + p.phase), std::sin(now * 1.9f + p.phase * 2.0f), .6f * std::sin(now * 3.7f + p.phase)} * p.sway;
                Vertex &v = out[k].strip[i];
                v = {};
                const auto add = [&](int bone, float share) {
                    const float *m = palette + place[bone] * 16;
                    for (int c = 0; c < 3; ++c)
                    {
                        v.pos[c] += share * (m[c] * at.x * 4.0f + m[4 + c] * at.y + m[8 + c] * at.z + m[12 + c]);
                        v.normal[c] += share * (m[c] * p.normal.x * 4.0f + m[4 + c] * p.normal.y + m[8 + c] * p.normal.z);
                    }
                };
                add(p.bones.a, 1.0f - p.bones.second);
                if (p.bones.second > 0.0f)
                    add(p.bones.b, p.bones.second);
            }
        }
        return out;
    }
}
