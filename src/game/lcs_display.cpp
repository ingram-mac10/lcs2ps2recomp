// Widescreen and 60 fps (docs/game-internals.md, "Camera and timing"). The method is imported
// (THIRD_PARTY.md); the functions and offsets are LCS's own.
//
// Widescreen widens the view to the sides and keeps its height. FUN_00113478 sets the camera's view window (x = tan(FOV
// / 2), y = x / aspect): both arguments times the ratio. RenderWare derives the frustum, the VU matrices and the matrix
// that places coronas from it. The renderer keeps the HUD at 4:3 (gsHwSetHudSqueeze).
// CCamera::IsSphereVisible (FUN_00298D28) tests side planes that FUN_00291E90 builds from the FOV alone, so these are
// widened as well: without it people, cars and buildings vanish near the picture's edges.
//
// 60 fps: FUN_002B5400 ends a frame when FUN_002B5528, called at each vblank, has counted two. Counting by two lets one
// vblank through. CTimer::Update (FUN_002B4CF8) measures each frame with a kernel timer, so the game's speed stays.
// CTimer adds each frame's whole milliseconds to the game's clock and drops the rest: 16.7 ms counted as 16, the clock ran
// 4% slow. The tick count it reads (FUN_00368ED8, no other caller) is cut to whole milliseconds, the rest left for the next
// frame.
// CVehicle::ProcessWheel (FUN_00327C40 cars, FUN_003285A8 bikes) brakes a wheel with neither gas nor brake by an amount
// per frame, not per second: at 60 fps a coasting car would stop twice as fast. All its variants start from one tuning
// value, which is scaled by the frame's length around the call.
// CHud::Draw (FUN_0023F438) flashes things by bits of the frame counter: it sees one that runs 30 times a second.
// The game measures how long a picture took (3.0 steps = 60 ms at most) and moves the world by that, on the emulated EE's
// clock. That one falls behind when the PC needs longer than a vblank, and the game ran in slow motion. So the frame's end
// also waits until every vblank that real time has seen went by: they are counted, but handed over with the last of them.
// The follow cameras' share is patched in game/lcs/overrides.toml.
#include "game/lcs_display.h"
#include "game/lcs_hud.h"
#include "game/lcs_input.h"
#include "game/lcs_trainer.h"
#include "game/lcs_volume.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_perf.h"
#include <ps2_recompiled_functions.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace lcs
{
    namespace
    {
        constexpr uint32_t kRamMask = 0x01FFFFFFu;
        constexpr uint32_t kRightPlane = 0x1C20u, kLeftPlane = 0x1C30u; // CCamera: x right, y forward
        constexpr uint32_t kWidescreenOption = 0x003D8B8Au;             // the pause menu's own 16:9 option (byte)

        constexpr uint32_t kTuning = 0x003D0238u;    // -> tuning values, +4: the rolling brake; ProcessWheel reads only that
        constexpr uint32_t kTimeStep = 0x003D9B8Cu;  // CTimer::ms_fTimeStep, 1.0 = 1/50 s
        constexpr uint32_t kFrameCounter = 0x003D9B6Cu, kTimeMs = 0x003D9B70u; // CTimer
        constexpr float kStep30 = 50.0f / 30.0f;

        std::atomic<float> g_widening{1.0f};
        std::atomic<bool> g_sixty{false};
        std::atomic<uint64_t> g_pictures{0};

        float loadF(const uint8_t *rdram, uint32_t a)
        {
            float v;
            std::memcpy(&v, rdram + (a & kRamMask), 4);
            return v;
        }
        void storeF(uint8_t *rdram, uint32_t a, float v) { std::memcpy(rdram + (a & kRamMask), &v, 4); }

        // FUN_00113478(camera a0, rectangle a1, tan(FOV / 2) f12, aspect f13)
        PS2_GUEST_CC void setViewWindow(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const float r = g_widening.load(std::memory_order_relaxed);
            if (r > 1.0001f)
            {
                ctx->f[12] *= r;
                ctx->f[13] *= r;
            }
            FUN_00113478_0x113478(rdram, ctx, runtime);
        }

        // (+-cos h, -sin h) has its edge at x / y = tan h; the wide view's is at r tan h: (a, r b), normalised because
        // the test compares the distance with the sphere's radius
        void widenPlane(uint8_t *rdram, uint32_t at, float r)
        {
            const float a = loadF(rdram, at), b = loadF(rdram, at + 4u) * r, length = std::sqrt(a * a + b * b);
            if (!(length > 0.0f))
                return;
            storeF(rdram, at, a / length);
            storeF(rdram, at + 4u, b / length);
        }

        // FUN_00291E90(camera a0): builds the planes anew each time
        PS2_GUEST_CC void buildSidePlanes(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t camera = GPR_U32(ctx, 4);
            FUN_00291e90_0x291e90(rdram, ctx, runtime);
            const float r = g_widening.load(std::memory_order_relaxed);
            if (r <= 1.0001f)
                return;
            widenPlane(rdram, camera + kRightPlane, r);
            widenPlane(rdram, camera + kLeftPlane, r);
        }

        // FUN_002083A8 picks the aspect, 16:9 with the game's own option: that one cuts the top and bottom off for a TV
        // that stretches the picture, so it stays 4:3 here while the view is widened.
        PS2_GUEST_CC void calculateAspect(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            uint8_t &option = rdram[kWidescreenOption & kRamMask];
            if (g_widening.load(std::memory_order_relaxed) > 1.0001f)
                option = 0;
            FUN_002083a8_0x2083a8(rdram, ctx, runtime);
        }

        // FUN_002B5528(graphics object a0): +4 += 1, a leaf
        PS2_GUEST_CC void countVBlank(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            static const char *const set = std::getenv("LCS_REAL_TIME"); // 0: slow motion on a slow PC, for comparing
            static const bool realTime = !set || set[0] != '0';
            static uint32_t held = 0;
            if (realTime)
            {
                EeScheduler &ee = runtime->eeScheduler();
                ee.setMaxLag(std::chrono::milliseconds(60)); // the longest picture the game accounts for
                held += g_sixty.load(std::memory_order_relaxed) ? 2u : 1u;
                ctx->pc = GPR_U32(ctx, 31);
                if (ee.vblankOverdue())
                    return;
            }
            const uint32_t at = (GPR_U32(ctx, 4) + 4u) & kRamMask;
            uint32_t count;
            std::memcpy(&count, rdram + at, 4);
            count += realTime ? held : g_sixty.load(std::memory_order_relaxed) ? 2u : 1u;
            held = 0;
            std::memcpy(rdram + at, &count, 4);
            ctx->pc = GPR_U32(ctx, 31);
        }

        // FUN_002D9640 shows the finished picture: the speed display counts them
        PS2_GUEST_CC void flip(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            ps2perf::countPicture();
            g_pictures.fetch_add(1, std::memory_order_relaxed);
            FUN_002d9640_0x2d9640(rdram, ctx, runtime);
            lcs::input::holdInBackground(runtime); // paused while another window is in front (Game > In the background)
        }

        // FUN_001F4C88 sends the finished frame's display list: nothing is drawn after it
        PS2_GUEST_CC void endFrame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            hudFrameEnd();
            volume::onGameFrame(rdram, ctx, runtime);
            FUN_001f4c88_0x1f4c88(rdram, ctx, runtime);
        }

        PS2_GUEST_CC void timerTicks(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr uint64_t kTicksPerMs = 147456u;
            FUN_00368ed8_0x368ed8(rdram, ctx, runtime);
            if (g_sixty.load(std::memory_order_relaxed))
                SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) / kTicksPerMs * kTicksPerMs);
        }

        template <PS2Runtime::RecompiledFunction Original>
        PS2_GUEST_CC void processWheel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            uint32_t tuning;
            std::memcpy(&tuning, rdram + (kTuning & kRamMask), 4);
            const float step = loadF(rdram, kTimeStep);
            if (!g_sixty.load(std::memory_order_relaxed) || !tuning || !(step < kStep30))
            {
                Original(rdram, ctx, runtime);
                return;
            }
            const float brake = loadF(rdram, tuning + 4u);
            storeF(rdram, tuning + 4u, brake * step / kStep30);
            Original(rdram, ctx, runtime);
            storeF(rdram, tuning + 4u, brake);
        }

        PS2_GUEST_CC void drawHud(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (trainer::toggle(trainer::HideHud))
            {
                ctx->pc = GPR_U32(ctx, 31);
                return;
            }
            if (!g_sixty.load(std::memory_order_relaxed))
            {
                FUN_0023f438_0x23f438(rdram, ctx, runtime);
                return;
            }
            uint32_t counter, ms;
            std::memcpy(&counter, rdram + (kFrameCounter & kRamMask), 4);
            std::memcpy(&ms, rdram + (kTimeMs & kRamMask), 4);
            const uint32_t at30 = (counter & ~0x3Fu) | (static_cast<uint32_t>(uint64_t{ms} * 3u / 100u) & 0x3Fu);
            std::memcpy(rdram + (kFrameCounter & kRamMask), &at30, 4);
            FUN_0023f438_0x23f438(rdram, ctx, runtime);
            std::memcpy(rdram + (kFrameCounter & kRamMask), &counter, 4);
        }
    }

    void setAspectWidening(float ratio) { g_widening.store(ratio, std::memory_order_relaxed); }

    void setSixtyFps(bool on) { g_sixty.store(on, std::memory_order_relaxed); }

    uint64_t pictures() { return g_pictures.load(std::memory_order_relaxed); }

    bool sixtyFps() { return g_sixty.load(std::memory_order_relaxed); }

    void installDisplayHooks(PS2Runtime &runtime)
    {
        runtime.replaceFunction(0x00113478u, &setViewWindow);
        runtime.replaceFunction(0x00291E90u, &buildSidePlanes);
        runtime.replaceFunction(0x002083A8u, &calculateAspect);
        runtime.replaceFunction(0x002B5528u, &countVBlank);
        runtime.replaceFunction(0x002D9640u, &flip);
        runtime.replaceFunction(0x001F4C88u, &endFrame);
        // LCS_FPS_FIXES=<bits>: which corrections run at 60 (1 clock, 2 HUD, 4 rolling brake), for finding faults
        const char *fixes = std::getenv("LCS_FPS_FIXES");
        const int bits = fixes && *fixes ? std::atoi(fixes) : 7;
        if (bits & 1)
            runtime.replaceFunction(0x00368ED8u, &timerTicks);
        if (bits & 2)
            runtime.replaceFunction(0x0023F438u, &drawHud);
        if (bits & 4)
        {
            runtime.replaceFunction(0x00327C40u, &processWheel<&FUN_00327c40_0x327c40>);
            runtime.replaceFunction(0x003285A8u, &processWheel<&FUN_003285a8_0x3285a8>);
        }
    }
}
