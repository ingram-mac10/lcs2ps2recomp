// See lcs_freecam.h and docs/game-internals.md, "The free camera".
#include "game/lcs_freecam.h"

#include "game/lcs_input.h"
#include "game/lcs_trainer.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_host_std.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>

namespace lcs::freecam
{
    namespace
    {
        constexpr uint32_t kRamMask = 0x01FFFFFFu;
        constexpr uint32_t kCameraProcess = 0x0028FAC8u; // CCamera::Process
        constexpr uint32_t kCamHeight = 0x00287020u;     // the active camera's height routines, right after its update
        constexpr uint32_t kLoadWorld = 0x002F6358u;     // a save's clock, weather and camera into the game
        constexpr uint32_t kTheCamera = 0x0043BBF0u, kPosition = kTheCamera + 0x30u;
        constexpr uint32_t kActiveCam = kTheCamera + 0x10Cu, kCams = kTheCamera + 0x220u, kCamSize = 0x2B0u;
        constexpr uint32_t kBlending = kTheCamera + 0x121u; // from one camera to the next
        constexpr uint32_t kWideScreen = 0x0043BCD4u;       // the bars of a cutscene or a scene in a mission
        constexpr uint32_t kArea = 0x003D8430u;
        constexpr uint32_t kPlayerPed = 0x00408E40u, kPedState = 0x34Cu;
        // The game keeps one island in memory: 0x18B768 loads another when the zones say that Toni is on it, and what he
        // stands on goes by the island his place is on (0x113968).
        constexpr uint32_t kIslandUpdate = 0x0018B768u, kIslandForCollision = 0x00113968u, kIslandAt = 0x002D3A60u;
        constexpr uint32_t kZones = 0x003D7750u;   // -> the zones, the first word Toni's island
        constexpr uint32_t kIsland = 0x003D9C54u;  // the one in memory
        constexpr float kIslandWait = 0.5f;        // seconds above another one before it is loaded
        // of a camera
        constexpr uint32_t kFov = 0xE8u, kTarget = 0x160u, kFront = 0x1C0u, kSource = 0x1D0u, kUp = 0x1F0u;
        constexpr uint32_t kFields[] = {kFov, kTarget, kTarget + 4, kTarget + 8, kFront, kFront + 4, kFront + 8,
                                        kSource, kSource + 4, kSource + 8, kUp, kUp + 4, kUp + 8};
        constexpr int kFieldCount = static_cast<int>(std::size(kFields));

        constexpr float kTurnRate = 2.5f;  // radians a second, the stick at full tilt
        constexpr float kZoomRate = 40.0f; // degrees a second
        constexpr float kPitchLimit = 1.55f;
        constexpr float kEdge = 1990.0f, kLowest = -50.0f, kHighest = 800.0f; // the game's map ends at 2000

        PS2Runtime::RecompiledFunction g_process = nullptr, g_height = nullptr, g_loadWorld = nullptr;
        PS2Runtime::RecompiledFunction g_islandUpdate = nullptr, g_islandForCollision = nullptr, g_islandAt = nullptr;
        std::atomic<bool> g_installed{false};

        // game thread
        bool g_flying = false, g_wide = false;
        uint32_t g_area = 0;
        float g_x = 0, g_y = 0, g_z = 0, g_yaw = 0, g_pitch = 0, g_fov = 70;
        std::chrono::steady_clock::time_point g_last{};
        uint32_t g_cam = 0;            // the camera that holds our values, 0 none
        uint32_t g_own[kFieldCount]{}; // the game's
        uint32_t g_ours[kFieldCount]{};
        std::chrono::steady_clock::time_point g_sameIsland{}; // the camera last above the island in memory
        uint32_t g_savedIsland = 0;

        std::mutex g_poseMutex;
        Pose g_pose;

        uint32_t rd32(const uint8_t *ram, uint32_t a)
        {
            uint32_t v;
            std::memcpy(&v, ram + (a & kRamMask), 4);
            return v;
        }
        float rdf(const uint8_t *ram, uint32_t a)
        {
            float v;
            std::memcpy(&v, ram + (a & kRamMask), 4);
            return v;
        }
        void wr32(uint8_t *ram, uint32_t a, uint32_t v) { std::memcpy(ram + (a & kRamMask), &v, 4); }
        void wrf(uint8_t *ram, uint32_t a, float v) { std::memcpy(ram + (a & kRamMask), &v, 4); }
        void wrVec(uint8_t *ram, uint32_t a, float x, float y, float z)
        {
            wrf(ram, a, x);
            wrf(ram, a + 4, y);
            wrf(ram, a + 8, z);
        }

        // The game's values back in its camera, except where it has written since.
        void giveBack(uint8_t *ram)
        {
            for (int i = 0; g_cam && i < kFieldCount; ++i)
                if (rd32(ram, g_cam + kFields[i]) == g_ours[i])
                    wr32(ram, g_cam + kFields[i], g_own[i]);
            g_cam = 0;
        }

        void end()
        {
            if (!g_flying)
                return;
            g_flying = false;
            std::lock_guard<std::mutex> lock(g_poseMutex);
            g_pose.active = false;
        }
        void stop(const char *why)
        {
            end();
            trainer::endFreeCamera(why);
        }

        // It starts where the game's camera is.
        void begin(const uint8_t *ram, uint32_t cam)
        {
            g_x = rdf(ram, cam + kSource);
            g_y = rdf(ram, cam + kSource + 4);
            g_z = rdf(ram, cam + kSource + 8);
            const float fx = rdf(ram, cam + kFront), fy = rdf(ram, cam + kFront + 4), fz = rdf(ram, cam + kFront + 8);
            g_yaw = std::atan2(fy, fx);
            g_pitch = std::clamp(std::atan2(fz, std::sqrt(fx * fx + fy * fy)), -kPitchLimit, kPitchLimit);
            const float fov = rdf(ram, cam + kFov);
            g_fov = fov >= 10.0f && fov <= 130.0f ? fov : 70.0f;
            g_last = ps2x::hostNow();
            g_wide = ram[kWideScreen & kRamMask] != 0;
            g_area = rd32(ram, kArea);
            input::takeFreeCameraInput(); // what the mouse did before
            g_flying = true;
        }

        // In real time: neither the frame rate nor the game speed changes how fast it flies.
        void fly()
        {
            const auto now = ps2x::hostNow();
            const float dt = std::clamp(std::chrono::duration<float>(now - g_last).count(), 0.0f, 0.1f);
            g_last = now;
            const input::FreeCameraInput in = input::takeFreeCameraInput();
            g_yaw = std::remainder(g_yaw + in.turn * g_fov / 70.0f + in.turnRate * kTurnRate * dt, 6.2831855f);
            g_pitch = std::clamp(g_pitch + in.tilt * g_fov / 70.0f + in.tiltRate * kTurnRate * dt, -kPitchLimit, kPitchLimit);
            g_fov = std::clamp(g_fov - in.zoom * kZoomRate * dt, 20.0f, 110.0f);
            const float cy = std::cos(g_yaw), sy = std::sin(g_yaw), cp = std::cos(g_pitch), sp = std::sin(g_pitch);
            const float step = static_cast<float>(trainer::freeCameraSpeed()) * (in.fast ? 4.0f : 1.0f) * (in.slow ? 0.25f : 1.0f) * dt;
            g_x = std::clamp(g_x + (cp * cy * in.forward + sy * in.strafe) * step, -kEdge, kEdge);
            g_y = std::clamp(g_y + (cp * sy * in.forward - cy * in.strafe) * step, -kEdge, kEdge);
            g_z = std::clamp(g_z + (sp * in.forward + in.rise) * step, kLowest, kHighest);
        }

        void write(uint8_t *ram, uint32_t cam)
        {
            for (int i = 0; i < kFieldCount; ++i)
                g_own[i] = rd32(ram, cam + kFields[i]);
            const float cy = std::cos(g_yaw), sy = std::sin(g_yaw), cp = std::cos(g_pitch), sp = std::sin(g_pitch);
            wrVec(ram, cam + kSource, g_x, g_y, g_z);
            wrVec(ram, cam + kFront, cp * cy, cp * sy, sp);
            wrVec(ram, cam + kUp, -cy * sp, -sy * sp, cp);
            wrVec(ram, cam + kTarget, g_x + cp * cy, g_y + cp * sy, g_z + sp);
            wrf(ram, cam + kFov, g_fov);
            for (int i = 0; i < kFieldCount; ++i)
                g_ours[i] = rd32(ram, cam + kFields[i]);
            g_cam = cam;
            std::lock_guard<std::mutex> lock(g_poseMutex);
            g_pose = {true, g_x, g_y, g_z, g_yaw, g_pitch, g_fov};
        }

        // What ends a flight: things that are to be seen, or that leave the camera behind somewhere else.
        const char *reasonToStop(const uint8_t *ram)
        {
            const uint32_t ped = rd32(ram, kPlayerPed), state = ped ? rd32(ram, ped + kPedState) : 0u;
            if (state == 0x36u || state == 0x37u)
                return "Toni is down";
            if (state == 0x3Eu)
                return "Toni is arrested";
            if (rd32(ram, kArea) != g_area)
                return "Toni is somewhere else";
            const bool wide = ram[kWideScreen & kRamMask] != 0;
            if (wide && !g_wide)
                return "a scene starts";
            g_wide = wide;
            return nullptr;
        }

        PS2_GUEST_CC void cameraProcess(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime)
        {
            giveBack(ram);
            g_process(ram, ctx, runtime);
        }

        PS2_GUEST_CC void camHeight(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t cam = GPR_U32(ctx, 4);
            if (!flying() || cam != kCams + ram[kActiveCam & kRamMask] * kCamSize)
            {
                if (!flying())
                    end();
                return g_height(ram, ctx, runtime);
            }
            if (!g_flying)
                begin(ram, cam);
            if (const char *why = reasonToStop(ram))
            {
                stop(why);
                return g_height(ram, ctx, runtime);
            }
            fly();
            ram[kBlending & kRamMask] = 0; // the blend would mix the camera before into ours
            write(ram, cam);
            ctx->pc = GPR_U32(ctx, 31);
        }

        bool isIsland(uint32_t i) { return i >= 1u && i <= 3u; }
        uint32_t tonisIsland(const uint8_t *ram)
        {
            const uint32_t zones = rd32(ram, kZones);
            return zones ? rd32(ram, zones) : 0u;
        }

        // The game's own function, on its stack below what is in use
        uint32_t islandAt(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime, float x, float y)
        {
            const R5900Context before = *ctx;
            const uint32_t sp = GPR_U32(ctx, 29) - 0x80u;
            wrVec(ram, sp + 0x40u, x, y, 10.0f);
            wrf(ram, sp + 0x4Cu, 0.0f);
            SET_GPR_U32(ctx, 29, sp);
            SET_GPR_U32(ctx, 4, rd32(ram, kZones));
            SET_GPR_U32(ctx, 5, sp + 0x40u);
            g_islandAt(ram, ctx, runtime);
            const uint32_t island = GPR_U32(ctx, 2);
            *ctx = before;
            return island;
        }

        // Flying, the island below the camera is the one to load; Toni's again afterwards. Above open water it stays.
        PS2_GUEST_CC void islandUpdate(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t zones = rd32(ram, kZones), loaded = rd32(ram, kIsland);
            if (!g_flying || !flying() || !zones || rd32(ram, kArea) != 0u || !isIsland(loaded))
                return g_islandUpdate(ram, ctx, runtime);
            const auto now = ps2x::hostNow();
            uint32_t want = islandAt(ram, ctx, runtime, g_x, g_y);
            if (!isIsland(want) || want == loaded)
                g_sameIsland = now;
            if (std::chrono::duration<float>(now - g_sameIsland).count() < kIslandWait)
                want = loaded;
            const uint32_t own = rd32(ram, zones);
            wr32(ram, zones, want);
            g_islandUpdate(ram, ctx, runtime);
            wr32(ram, zones, own);
        }

        // The game takes the island in memory for a place next to Toni.
        PS2_GUEST_CC void islandForCollision(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t own = tonisIsland(ram);
            if (isIsland(own) && own != rd32(ram, kIsland) && flying())
            {
                SET_GPR_U32(ctx, 2, own);
                ctx->pc = GPR_U32(ctx, 31);
                return;
            }
            g_islandForCollision(ram, ctx, runtime);
        }

        PS2_GUEST_CC void loadWorld(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime)
        {
            g_cam = 0;
            if (trainer::toggle(trainer::FreeCamera))
                stop("a game is loaded");
            g_loadWorld(ram, ctx, runtime);
        }
    }

    void install(PS2Runtime &runtime)
    {
        if (const char *e = std::getenv("LCS_FREECAM"); e && e[0] == '0')
            return;
        g_process = runtime.lookupFunction(kCameraProcess);
        g_height = runtime.lookupFunction(kCamHeight);
        g_loadWorld = runtime.lookupFunction(kLoadWorld);
        g_islandUpdate = runtime.lookupFunction(kIslandUpdate);
        g_islandForCollision = runtime.lookupFunction(kIslandForCollision);
        g_islandAt = runtime.lookupFunction(kIslandAt);
        if (!g_process || !g_height || !g_loadWorld || !g_islandUpdate || !g_islandForCollision || !g_islandAt)
            return;
        runtime.replaceFunction(kIslandUpdate, &islandUpdate);
        runtime.replaceFunction(kIslandForCollision, &islandForCollision);
        runtime.replaceFunction(kCameraProcess, &cameraProcess);
        runtime.replaceFunction(kCamHeight, &camHeight);
        runtime.replaceFunction(kLoadWorld, &loadWorld);
        g_installed = true;
    }

    bool available() { return g_installed.load(std::memory_order_relaxed); }
    bool flying() { return available() && trainer::toggle(trainer::FreeCamera) && trainer::ready(); }

    void beforeSave(uint8_t *ram)
    {
        for (int i = 0; g_cam && i < kFieldCount; ++i)
            if (kFields[i] >= kSource && kFields[i] <= kSource + 8)
                wr32(ram, kPosition + (kFields[i] - kSource), g_own[i]);
        const uint32_t own = tonisIsland(ram);
        g_savedIsland = g_cam && isIsland(own) && own != rd32(ram, kIsland) ? rd32(ram, kIsland) : 0u;
        if (g_savedIsland)
            wr32(ram, kIsland, own);
    }
    void afterSave(uint8_t *ram)
    {
        if (g_savedIsland)
            wr32(ram, kIsland, g_savedIsland);
        g_savedIsland = 0;
    }

    Pose pose()
    {
        std::lock_guard<std::mutex> lock(g_poseMutex);
        return g_pose;
    }
}
