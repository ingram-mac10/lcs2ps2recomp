// What the game does once per picture (docs/game-internals.md, "Counted per picture"). The kinds of fault, and the
// scaling of particles, are imported findings (THIRD_PARTY.md); the functions, offsets and the 30 Hz calls are LCS's own.
//
// The game measures most things in time, so at 60 pictures a second they keep their speed. These counted pictures:
// 1. Explosions, weather (lightning, sun glare, rain, steam), clouds and the fire engine's water jet: their updates run once
//    per PS2 frame, with that frame's time step and a frame counter that counts PS2 frames - as on the PS2.
// 2. Particles: CParticle::Update moves them by the step but fades, grows, turns and animates each once a picture. Its
//    rates are set to the frame's share of a PS2 frame before each call, whole numbers with the fraction carried on.
// 3. Smoke, sparks, spray: added once a picture. Calls from the functions below pass at the PS2's rate.
// 4. A bike's wobble when braking: a push per picture, scaled. 5. Rotor blades touching something: damage per picture,
//    counted once per PS2 frame.
// 6. Mission scripts (MAIN.SCM): the commands that slide and turn an object (garage doors, gates) move it by an amount per
//    call, once a picture; some scripts add a fixed amount to a value once a picture (a meter, a wait, a speed).
// Only with the 60 fps option on and a frame shorter than the PS2's. LCS_STEP_FIXES=<bits>: which run (1 updates,
// 2 particles, 4 emitters, 8 wobble, 16 rotor, 32 scripts; default 63). LCS_STEP_LOG=1: what becomes of the particles.
#include "game/lcs_step_timing.h"

#include "game/lcs_display.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include <ps2_recompiled_functions.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <unordered_map>

namespace lcs
{
    namespace
    {
        constexpr uint32_t kRamMask = 0x01FFFFFFu;
        constexpr uint32_t kTimeStep = 0x003D9B8Cu, kFrameCounter = 0x003D9B6Cu, kTimeMs = 0x003D9B70u; // CTimer
        constexpr uint32_t kPause1 = 0x003D9CB4u, kPause2 = 0x003D9C68u; // CTimer: paused when either is set
        constexpr float kPs2Step = 50.0f / 30.0f;

        template <typename T> T rd(const uint8_t *rdram, uint32_t a)
        {
            T v;
            std::memcpy(&v, rdram + (a & kRamMask), sizeof(T));
            return v;
        }
        template <typename T> void wr(uint8_t *rdram, uint32_t a, T v) { std::memcpy(rdram + (a & kRamMask), &v, sizeof(T)); }

        int fixes()
        {
            static const int bits = [] {
                const char *e = std::getenv("LCS_STEP_FIXES");
                return e && *e ? std::atoi(e) : 63;
            }();
            return bits;
        }

        // the PS2's frames: set when CTimer::Update has measured a frame
        float g_scale = 1.0f;     // this frame's share of a PS2 frame, 1 = leave everything alone
        float g_steps = 0.0f;     // steps since the last PS2 frame
        float g_tickStep = 0.0f;  // the steps that PS2 frame covers
        bool g_tick = true;       // a PS2 frame ends with this frame
        uint32_t g_ps2Frames = 0u;

        PS2_GUEST_CC void timerUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            FUN_002b4cf8_0x2b4cf8(rdram, ctx, runtime);
            const float step = rd<float>(rdram, kTimeStep);
            const bool paused = rd<uint32_t>(rdram, kPause1) != 0u || rd<uint32_t>(rdram, kPause2) != 0u;
            if (!sixtyFps() || paused || !(step > 0.0f) || step >= kPs2Step * 0.9f)
            {
                g_scale = 1.0f;
                g_steps = 0.0f;
                g_tick = true;
                g_tickStep = step;
                g_ps2Frames = rd<uint32_t>(rdram, kFrameCounter);
                return;
            }
            g_scale = step / kPs2Step;
            g_steps += step;
            g_tick = g_steps >= kPs2Step * 0.9f; // 16 / 17 ms: two frames are 33 or 34
            if (g_tick)
            {
                g_tickStep = g_steps;
                g_steps = 0.0f;
                ++g_ps2Frames;
            }
        }

        void storeScaled(uint8_t *rdram, uint32_t a) { wr(rdram, a, rd<float>(rdram, a) * g_scale); }

        // 1.
        template <PS2Runtime::RecompiledFunction Original>
        PS2_GUEST_CC void perPs2Frame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_scale >= 1.0f)
            {
                Original(rdram, ctx, runtime);
                return;
            }
            if (!g_tick)
            {
                ctx->pc = GPR_U32(ctx, 31);
                return;
            }
            const float step = rd<float>(rdram, kTimeStep);
            const uint32_t counter = rd<uint32_t>(rdram, kFrameCounter);
            wr(rdram, kTimeStep, g_tickStep);
            wr(rdram, kFrameCounter, g_ps2Frames);
            Original(rdram, ctx, runtime);
            wr(rdram, kTimeStep, step);
            wr(rdram, kFrameCounter, counter);
        }

        // 2. The particle systems: pointer, 82 of 0x94 bytes (+0 type, +0x42 animation period, +0x90 first particle); the
        // pool: 750 of 0x50 bytes (+0x10 velocity, +0x20 destroy time, +0x30 size, +0x34 its rate, +0x38 fade to black,
        // +0x3A fade out, +0x3E rotation, +0x48 next)
        constexpr uint32_t kSystems = 0x003D9AF8u, kSystemCount = 82u, kSystemSize = 0x94u;
        constexpr uint32_t kPool = 0x004182B0u, kPoolSize = 750u, kParticleSize = 0x50u;
        constexpr uint32_t kRates[3] = {0x38u, 0x3Au, 0x3Eu};

        struct Slot
        {
            bool valid = false;
            uint32_t destroy = 0u, seen = 0u;
            int16_t orig[3] = {}, wrote[3] = {};
            float carry[3] = {}, origGrowth = 0.0f, wroteGrowth = 0.0f;
        };
        Slot g_slots[kPoolSize];
        struct Period
        {
            bool valid = false;
            uint16_t orig = 0u, wrote = 0u;
        };
        Period g_periods[kSystemCount];
        uint32_t g_walk = 0u;

        void scaleParticle(uint8_t *rdram, uint32_t p, int type, float scale, float step)
        {
            const uint32_t i = (p - kPool) / kParticleSize;
            if (p < kPool || i >= kPoolSize || (p - kPool) % kParticleSize)
                return;
            Slot &s = g_slots[i];
            const uint32_t destroy = rd<uint32_t>(rdram, p + 0x20u);
            const float growth = rd<float>(rdram, p + 0x34u);
            // a new particle in this place, or one the game changed: its numbers are the game's own
            bool fresh = !s.valid || s.destroy != destroy || growth != s.wroteGrowth;
            for (int k = 0; k < 3; ++k)
                fresh |= rd<int16_t>(rdram, p + kRates[k]) != s.wrote[k];
            if (fresh)
            {
                s = {};
                s.valid = true;
                s.destroy = destroy;
                s.origGrowth = growth;
                for (int k = 0; k < 3; ++k)
                    s.orig[k] = rd<int16_t>(rdram, p + kRates[k]);
            }
            s.seen = g_walk;
            for (int k = 0; k < 3; ++k)
            {
                const float want = static_cast<float>(s.orig[k]) * scale + s.carry[k], whole = std::trunc(want);
                s.wrote[k] = static_cast<int16_t>(whole);
                s.carry[k] = want - whole;
                wr(rdram, p + kRates[k], s.wrote[k]);
            }
            // size += rate * (speed * step + 1) (speed twice for types 0x21 and 0x41); shrinking: += rate
            float now = s.origGrowth * scale;
            if (scale < 1.0f && s.origGrowth > 0.0f)
            {
                const float x = rd<float>(rdram, p + 0x10u), y = rd<float>(rdram, p + 0x14u), z = rd<float>(rdram, p + 0x18u);
                const float speed = std::sqrt(x * x + y * y + z * z) * (type == 0x21 || type == 0x41 ? 2.0f : 1.0f);
                now *= (speed * kPs2Step + 1.0f) / (speed * step + 1.0f);
                // splashes over size 1.2 lose 0.15 of their upward speed a picture
                if ((type == 0x2C || type == 0x2D) && rd<float>(rdram, p + 0x30u) > 1.2f)
                    wr(rdram, p + 0x18u, z + 0.15f * (1.0f - scale));
            }
            s.wroteGrowth = now;
            wr(rdram, p + 0x34u, now);
        }

        bool logging()
        {
            static const bool log = std::getenv("LCS_STEP_LOG") != nullptr;
            return log;
        }

        // LCS_STEP_LOG: by kind of particle, how many live, how long, and size and opacity at the end
        void logParticles(const uint8_t *rdram, uint32_t systems)
        {
            struct Kind
            {
                double live = 0, ms = 0, size = 0, alpha = 0;
                uint32_t ended = 0;
            };
            struct Seen
            {
                uint32_t destroy = 0, since = 0, update = 0;
                int type = -1;
                float size = 0;
                uint8_t alpha = 0;
            };
            static std::map<int, Kind> kinds;
            static Seen seen[kPoolSize];
            static uint32_t updates = 0, from = 0, count = 0;
            const uint32_t ms = rd<uint32_t>(rdram, kTimeMs);
            const auto end = [&](Seen &s) {
                Kind &k = kinds[s.type];
                ++k.ended, k.ms += ms - s.since, k.size += s.size, k.alpha += s.alpha;
                s.type = -1;
            };
            ++updates, ++count;
            for (uint32_t t = 0; t < kSystemCount; ++t)
            {
                const int type = rd<int32_t>(rdram, systems + t * kSystemSize);
                uint32_t p = rd<uint32_t>(rdram, systems + t * kSystemSize + 0x90u);
                for (uint32_t n = 0; p && n < kPoolSize; ++n, p = rd<uint32_t>(rdram, p + 0x48u))
                {
                    Seen &s = seen[std::min((p - kPool) / kParticleSize, kPoolSize - 1u)];
                    const uint32_t destroy = rd<uint32_t>(rdram, p + 0x20u);
                    if (s.type >= 0 && (s.type != type || s.destroy != destroy))
                        end(s);
                    if (s.type < 0)
                        s.since = ms;
                    s.type = type, s.destroy = destroy, s.update = updates;
                    s.size = rd<float>(rdram, p + 0x30u), s.alpha = rd<uint8_t>(rdram, p + 0x2Du);
                    kinds[type].live += 1;
                }
            }
            for (Seen &s : seen)
                if (s.type >= 0 && s.update != updates)
                    end(s);
            static uint32_t blast[48] = {}; // CExplosion: 48 of 0x50 bytes, +0x34 = pictures so far, 0 = free
            for (uint32_t i = 0; i < 48u; ++i)
            {
                const uint32_t record = 0x004074B0u + i * 0x50u, at = rd<uint8_t>(rdram, record + 0x34u);
                if (at && !blast[i])
                    blast[i] = ms;
                else if (!at && blast[i])
                {
                    std::fprintf(stderr, "[explosion] kind %u lasted %u ms\n", rd<uint32_t>(rdram, record), ms - blast[i]);
                    blast[i] = 0u;
                }
            }
            if (ms - from < 10000u)
                return;
            std::fprintf(stderr, "[particles] %.1f s, %.1f updates a second; kind: live, ended, their ms, size, opacity:", (ms - from) / 1000.0, count * 1000.0 / (ms - from));
            for (const auto &[type, k] : kinds)
                if (const double n = std::max(k.ended, 1u); k.live / count >= 0.05)
                    std::fprintf(stderr, " %x: %.1f %u %.0f %.2f %.0f;", type, k.live / count, k.ended, k.ms / n, k.size / n, k.alpha / n);
            std::fprintf(stderr, "\n");
            kinds.clear();
            from = ms, count = 0;
        }

        PS2_GUEST_CC void updateParticles(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            static bool scaled = false;
            const uint32_t systems = rd<uint32_t>(rdram, kSystems);
            if (systems && (fixes() & 2) && (g_scale < 1.0f || scaled)) // once more at 1: the game's own numbers back
            {
                scaled = g_scale < 1.0f;
                ++g_walk;
                const float step = rd<float>(rdram, kTimeStep);
                for (uint32_t t = 0; t < kSystemCount; ++t)
                {
                    const uint32_t system = systems + t * kSystemSize;
                    // an animation picture lasts period + 2 updates
                    Period &period = g_periods[t];
                    const uint16_t cur = rd<uint16_t>(rdram, system + 0x42u);
                    if (!period.valid || cur != period.wrote)
                        period = {true, cur, cur};
                    if (period.orig)
                    {
                        const long updates = std::lround((period.orig + 2.0f) / g_scale - 2.0f);
                        period.wrote = static_cast<uint16_t>(std::clamp(updates, 1l, 0xFFFFl));
                        wr(rdram, system + 0x42u, period.wrote);
                    }
                    uint32_t p = rd<uint32_t>(rdram, system + 0x90u);
                    for (uint32_t n = 0; p && n < kPoolSize; ++n)
                    {
                        scaleParticle(rdram, p, rd<int32_t>(rdram, system), g_scale, step);
                        p = rd<uint32_t>(rdram, p + 0x48u);
                    }
                }
                for (Slot &s : g_slots)
                    s.valid &= s.seen == g_walk;
            }
            FUN_001ce1b0_0x1ce1b0(rdram, ctx, runtime);
            if (logging() && systems)
                logParticles(rdram, systems);
        }

        // 3. Functions that add particles once a picture while something lasts
        struct Range
        {
            uint32_t start, end;
        };
        constexpr Range kEmitters[] = {
            {0x00127458u, 0x00128404u}, // car in water
            {0x00128408u, 0x0012E5C0u}, // car fire and steam (CAutomobile::ProcessControl)
            {0x0012EB50u, 0x0012F734u}, // car engine smoke and sparks
            {0x0012F738u, 0x0012FD54u}, // car wheels' dirt and spray
            {0x0012FD58u, 0x00136E98u}, // car PreRender: exhaust, tyre smoke, rain on the body
            {0x00152898u, 0x00152F48u}, // tear gas
            {0x00157990u, 0x0015D16Cu}, // bike fire (CBike::ProcessControl)
            {0x0015D2C0u, 0x0015D938u}, // bike engine smoke
            {0x0015D938u, 0x0015DEB8u}, // bike wheels' dirt and spray
            {0x0015DEB8u, 0x00160868u}, // bike PreRender
            {0x0017F330u, 0x00182B30u}, // boat: bow and propeller, fire
            {0x001D65E0u, 0x001D6F2Cu}, // ped in water
            {0x001DBDE0u, 0x001DBF5Cu}, // rain on a ped
            {0x001DBF60u, 0x001DC0F8u}, // ped in water
            {0x001DC188u, 0x001DD2D4u}, // ped in water
            {0x001F9450u, 0x001FBCA0u}, // particle objects: fountains, steam, fires
            {0x0032D5E8u, 0x0032E168u}, // rotor sparks
            {0x0032E6D8u, 0x0032ED68u}, // rotor's dust and spray
            {0x001CE1B0u, 0x001CE388u}, // CParticle::Update: the fountain on the quarter hours
        };
        constexpr uint32_t kUsesResult[] = {0x0015D720u, 0x001F9B28u}; // return addresses that need the particle

        struct Emitter
        {
            float sum = 1.0f; // the first call passes
            uint32_t frame = 0u;
        };
        std::unordered_map<uint64_t, Emitter> g_emitters;
        std::unordered_map<uint64_t, uint32_t> g_calls; // calls in this frame, by place and thing
        uint32_t g_callsFrame = ~0u;

        bool emitterPasses(const uint8_t *rdram, uint32_t from, uint32_t entity)
        {
            if (g_scale >= 1.0f || from == kUsesResult[0] || from == kUsesResult[1] ||
                std::none_of(std::begin(kEmitters), std::end(kEmitters), [&](const Range &r) { return from >= r.start && from < r.end; }))
                return true;
            const uint32_t frame = rd<uint32_t>(rdram, kFrameCounter);
            if (frame != g_callsFrame)
            {
                g_callsFrame = frame;
                g_calls.clear();
                if ((frame & 0x3FFu) == 0u)
                    std::erase_if(g_emitters, [&](const auto &e) { return frame - e.second.frame > 600u; });
            }
            const uint64_t place = static_cast<uint64_t>(from) << 32 | entity;
            const uint32_t n = g_calls[place]++;
            Emitter &e = g_emitters[place ^ (n * 0x9E3779B97F4A7C15ull)];
            if (frame - e.frame > 30u)
                e.sum = 1.0f;
            e.frame = frame;
            e.sum += g_scale;
            if (e.sum < 1.0f + 1e-4f)
                return false;
            e.sum = std::min(e.sum - 1.0f, 1.0f);
            return true;
        }

        void logAdded(const uint8_t *rdram, uint32_t from, bool passed)
        {
            if (!logging())
                return;
            static std::map<uint32_t, std::pair<uint32_t, uint32_t>> places;
            static uint32_t since = 0u;
            const uint32_t ms = rd<uint32_t>(rdram, kTimeMs);
            ++places[from].first;
            places[from].second += passed;
            if (ms - since < 10000u)
                return;
            std::fprintf(stderr, "[step] %.1f s: particles a second by return address, asked / added:", (ms - since) / 1000.0);
            for (const auto &[at, n] : places)
                std::fprintf(stderr, " %x:%.1f/%.1f", at, n.first * 1000.0 / (ms - since), n.second * 1000.0 / (ms - since));
            std::fprintf(stderr, "\n");
            places.clear();
            since = ms;
        }

        // FUN_001CD5B8 = CParticle::AddParticle(type a0, position a1, direction a2, thing a3, ..), FUN_001CD580 without a
        // colour; 0 when the pool is full
        template <PS2Runtime::RecompiledFunction Original>
        PS2_GUEST_CC void addParticle(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t from = GPR_U32(ctx, 31);
            const bool passes = !(fixes() & 4) || emitterPasses(rdram, from, GPR_U32(ctx, 7));
            logAdded(rdram, from, passes);
            if (passes)
            {
                Original(rdram, ctx, runtime);
                return;
            }
            SET_GPR_U64(ctx, 2, 0u);
            ctx->pc = from;
        }

        // 4. CPhysical::ApplyTurnForce(force f12-f14, point f15-f17, a0), from CBike::ProcessControl while it brakes hard
        PS2_GUEST_CC void applyTurnForce(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_scale < 1.0f && GPR_U32(ctx, 31) == 0x0015BF0Cu)
                for (int f = 12; f <= 14; ++f)
                    ctx->f[f] *= g_scale;
            FUN_002bc980_0x2bc980(rdram, ctx, runtime);
        }

        // 5. A blade against the world: f12 is only the damage's factor
        PS2_GUEST_CC void testBlade(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!g_tick)
                ctx->f[12] = 0.0f;
            FUN_0032d5e8_0x32d5e8(rdram, ctx, runtime);
        }

        // 6. FUN_00112030 = CObjectPool::GetAt. SLIDE_OBJECT (0353) and ROTATE_OBJECT (0352) call it when they have read
        // their values, which lie at 0x3DF320: the object, then the target and the step(s).
        PS2_GUEST_CC void objectAt(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr uint32_t kValues = 0x003DF320u;
            const uint32_t from = GPR_U32(ctx, 31);
            if (g_scale < 1.0f && from == 0x00226A2Cu)
                for (uint32_t a = kValues + 16u; a <= kValues + 24u; a += 4u)
                    storeScaled(rdram, a);
            else if (g_scale < 1.0f && from == 0x002265F4u)
                storeScaled(rdram, kValues + 8u);
            FUN_00112030_0x112030(rdram, ctx, runtime);
        }

        // Additions made once a picture: place in the script (a mission's from its start), FNV-1a of the 16 bytes there
        struct Addition
        {
            bool mission;
            uint32_t at, hash;
        };
        constexpr Addition kAdditions[] = {
            {false, 0x17E14u, 0xCB0540DBu}, // main: a wait of 50, 90 or 120 pictures
            {false, 0x395D6u, 0xF4389385u}, // main: a side mission's car slows down for 20 pictures
            {false, 0x395FAu, 0x88B43345u},
            {false, 0x3D125u, 0x8B3FE81Bu}, // main: views turned with the stick or buttons
            {false, 0x3D16Du, 0x4A23A70Au},
            {false, 0x3F55Cu, 0xD2609EEAu},
            {false, 0x3F5A4u, 0xE802D111u},
            {false, 0x3F5F3u, 0x5614D975u},
            {false, 0x3F642u, 0xE9C97C6Cu},
            {false, 0x4212Fu, 0x96163BF2u},
            {false, 0x42152u, 0xD4C0F434u},
            {true , 0x00C8Au, 0x4FE6B7C9u}, // mission 57: the on-screen meter that wants a fast drive, two waits
            {true , 0x00CBCu, 0xBD9B7F04u},
            {true , 0x01BD8u, 0x82D67666u},
            {true , 0x01BF1u, 0x8C7B0245u},
            {true , 0x01C80u, 0x95EB20C0u},
            {true , 0x01D74u, 0xBCCDE074u},
            {true , 0x000E0u, 0x2AD7A2C4u}, // mission 60: something bobs up and down
            {true , 0x00110u, 0x3FF3A4B5u},
            {true , 0x0011Cu, 0x80AEF6DAu},
            {true , 0x011FDu, 0xA249FE51u}, // mission 61: a wait of 150 pictures
            {true , 0x00161u, 0x1D58B55Cu}, // mission 65: a wait of 30 pictures
            {true , 0x03C0Du, 0x9A84E346u}, // mission 68: a door's speed
            {true , 0x02A15u, 0xCEF2B055u}, // mission 71: close to someone for 100 pictures
            {true , 0x02A36u, 0x8A4A1334u},
            {true , 0x03AF7u, 0xC847033Bu}, // mission 74: something spins down
            {true , 0x03AFFu, 0x267AEA22u},
            {true , 0x01BF4u, 0x7DA02A32u}, // mission 86: a car's speed adapts to the player's
            {true , 0x01C15u, 0x6FB6407Bu},
            {true , 0x02C51u, 0x60246A43u}, // mission 106: two cars' speeds adapt, a wait of 100 pictures
            {true , 0x02C6Fu, 0xEF46B175u},
            {true , 0x02C8Cu, 0xF7B01B72u},
            {true , 0x02CB5u, 0x96F81EECu},
            {true , 0x02CD3u, 0xB4EE7672u},
            {true , 0x0429Eu, 0xBE0506A3u}, // mission 107: a car brakes, a helicopter turns
            {true , 0x05437u, 0x5C328541u},
            {true , 0x0548Du, 0xC97CBDA5u},
            {true , 0x055E7u, 0x8E871021u},
            {true , 0x0560Au, 0xC97CBDA5u},
            {true , 0x03C6Fu, 0x89B323BDu}, // mission 112: doors' speed
            {true , 0x01B4Au, 0x8E52B406u}, // mission 113: a fall in a cutscene of 145 pictures
            {true , 0x01B6Au, 0x6549C2B2u},
            {true , 0x01B85u, 0xA6843F7Eu},
            {true , 0x01B8Du, 0xF3655657u},
            {true , 0x01BAFu, 0xC1E718A7u},
        };
        constexpr uint32_t kScripts = 0x003CF0F4u;     // -> the scripts in memory: main, then the running mission
        constexpr uint32_t kMissionStart = 0x00042946u; // the main script's size

        // the variable that the command at `ip` changes: 0 = not a plain one
        uint32_t variableAt(const uint8_t *rdram, uint32_t scripts, uint32_t script, uint32_t ip)
        {
            const uint32_t kind = rdram[(scripts + ip) & kRamMask];
            if (kind >= 0x0Cu && kind < 0x6Cu)
                return script + 0x60u + 4u * (kind - 0x0Cu + rd<uint32_t>(rdram, script + 0x208u));
            if (kind >= 0xCCu && kind < 0xE6u)
                return scripts + 4u * ((kind - 0xCCu) << 8 | rdram[(scripts + ip + 1u) & kRamMask]);
            return 0u;
        }

        // FUN_0010A9A0(script a0, command a1): commands 0 - 99, +0x18 = the place behind the command's number
        PS2_GUEST_CC void scriptCommand(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t op = GPR_U32(ctx, 5);
            const bool adds = (op >= 0x08u && op <= 0x0Fu) || op == 0x5Bu || op == 0x63u;
            if (g_scale < 1.0f && adds)
            {
                const uint32_t scripts = rd<uint32_t>(rdram, kScripts), script = GPR_U32(ctx, 4);
                const uint32_t ip = rd<uint32_t>(rdram, script + 0x18u), at = ip - 2u;
                for (const Addition &a : kAdditions)
                {
                    if (at != (a.mission ? kMissionStart + a.at : a.at))
                        continue;
                    uint32_t hash = 0x811C9DC5u;
                    for (uint32_t i = 0; i < 16u; ++i)
                        hash = (hash ^ rdram[(scripts + at + i) & kRamMask]) * 0x01000193u;
                    const uint32_t variable = hash == a.hash ? variableAt(rdram, scripts, script, ip) : 0u;
                    if (!variable)
                        continue;
                    const uint32_t before = rd<uint32_t>(rdram, variable);
                    FUN_0010a9a0_0x10a9a0(rdram, ctx, runtime);
                    if (op & 1u) // a float: its share; a whole number: once per PS2 frame
                    {
                        const float old = std::bit_cast<float>(before);
                        wr(rdram, variable, old + (rd<float>(rdram, variable) - old) * g_scale);
                    }
                    else if (!g_tick)
                        wr(rdram, variable, before);
                    return;
                }
            }
            if (!adds || !logging())
            {
                FUN_0010a9a0_0x10a9a0(rdram, ctx, runtime);
                return;
            }
            // LCS_STEP_LOG: is variableAt right? The scripts' other additions show it
            static uint32_t right = 0u, wrong = 0u;
            const uint32_t script = GPR_U32(ctx, 4), ip = rd<uint32_t>(rdram, script + 0x18u);
            const uint32_t variable = variableAt(rdram, rd<uint32_t>(rdram, kScripts), script, ip);
            const uint32_t before = variable ? rd<uint32_t>(rdram, variable) : 0u;
            FUN_0010a9a0_0x10a9a0(rdram, ctx, runtime);
            if (variable)
                ++(rd<uint32_t>(rdram, variable) != before ? right : wrong);
            if (variable && ((right + wrong) & 0xFFFu) == 0u)
                std::fprintf(stderr, "[step] script additions seen at their variable: %u, not seen: %u\n", right, wrong);
        }
    }

    void installStepTimingHooks(PS2Runtime &runtime)
    {
        runtime.replaceFunction(0x002B4CF8u, &timerUpdate);
        if (fixes() & 1)
        {
            runtime.replaceFunction(0x00163788u, &perPs2Frame<&FUN_00163788_0x163788>); // CExplosion::Update
            runtime.replaceFunction(0x00324C50u, &perPs2Frame<&FUN_00324c50_0x324c50>); // CWeather::Update
            runtime.replaceFunction(0x0016B080u, &perPs2Frame<&FUN_0016b080_0x16b080>); // CClouds::Update
            runtime.replaceFunction(0x002CE178u, &perPs2Frame<&FUN_002ce178_0x2ce178>); // CWaterCannons::Update
        }
        if ((fixes() & 2) || logging())
            runtime.replaceFunction(0x001CE1B0u, &updateParticles);
        runtime.replaceFunction(0x001CD580u, &addParticle<&FUN_001cd580_0x1cd580>);
        runtime.replaceFunction(0x001CD5B8u, &addParticle<&FUN_001cd5b8_0x1cd5b8>);
        if (fixes() & 8)
            runtime.replaceFunction(0x002BC980u, &applyTurnForce);
        if (fixes() & 16)
            runtime.replaceFunction(0x0032D5E8u, &testBlade);
        if (fixes() & 32)
        {
            runtime.replaceFunction(0x00112030u, &objectAt);
            runtime.replaceFunction(0x0010A9A0u, &scriptCommand);
        }
    }
}
