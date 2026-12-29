// See lcs_aim.h and docs/game-internals.md, "Free aim".
#include "game/lcs_aim.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_control.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace lcs::aim
{
    namespace
    {
        constexpr uint32_t kRamMask = 0x01FFFFFFu;
        constexpr uint32_t kPlayerPed = 0x00408E40u; // CWorld::Players[0].m_pPed
        // the ped
        constexpr uint32_t kPedPos = 0x30u, kPedInVehicle = 0x538u, kPedState = 0x34Cu, kPedSlot = 0x6B8u, kPedWeapons = 0x594u;
        constexpr uint32_t kPedTarget = 0x6BCu;  // what the player is locked on to (the dummy object in free aim)
        constexpr uint32_t kPedFreeAim = 0xCBCu; // non-zero: the game's free aim
        constexpr uint32_t kPedDummy = 0xCC0u;   // his invisible dummy object (made with the player, FUN_00346D20)
        constexpr uint32_t kStateDriving = 0x32u;
        // TheCamera and its CCams (docs/game-internals.md, "Cameras")
        constexpr uint32_t kTheCamera = 0x0043BBF0u;
        constexpr uint32_t kActiveCam = kTheCamera + 0x10Cu;
        constexpr uint32_t kCams = kTheCamera + 0x220u, kCamSize = 0x2B0u;
        constexpr uint32_t kCamMode = 0x40u, kCamTargetPoint = 0x160u, kCamFront = 0x1C0u, kCamSource = 0x1D0u, kCamUp = 0x1F0u,
                           kCamAlpha = 0xE0u, kCamBeta = 0xF0u;
        constexpr uint32_t kCamModeLockOn = 11;
        constexpr uint32_t kTimeStep = 0x003D9B8Cu; // CTimer::ms_fTimeStep (1.0 = 1/50 s)

        // the hooked functions
        constexpr uint32_t kPlayerControl = 0x00347030u; // CPlayerPed::ProcessControl (a0 the ped): he moves, aims and fires
        constexpr uint32_t kCamProcess = 0x0027A380u;    // CCam::Process (a0 the CCam)
        constexpr uint32_t kShotLine = 0x002B0BD0u;      // the weapons' line test (CWorld::ProcessLineOfSight, 8 args)
        constexpr uint32_t kShotLineReturn = 0x002A52F8u; // its call in FireInstantHit (0x2A4BF8) for a locked-on shooter
        // Guest memory for the shot's start point: the EE kernel's area below the game, unused by the recompiled runtime
        // and the game.
        constexpr uint32_t kScratch = 0x00060000u;

        constexpr float kDummyDistance = 12.0f; // metres from Toni: the lock drops past ~30 (the weapons' lock-on range)
        constexpr float kPivotHeight = 0.6f;    // the dummy turns about Toni's shoulders
        constexpr float kPitchLimit = 1.2f;
        constexpr float kStartPitchLimit = 0.35f; // aiming starts about level, not where a steep camera looked
        constexpr uint32_t kCamModeFollowPed = 4;
        constexpr float kStickRate = 2.0f;      // radians a second at full tilt (gamepad)
        PS2Runtime::RecompiledFunction g_origControl = nullptr, g_origCamProcess = nullptr, g_origShotLine = nullptr;
        constexpr uint32_t kPedHeading = 0x4E0u, kPedHeadingWanted = 0x4E4u; // radians, 0 = +y

        uint8_t *g_rdram = nullptr;

        enum class State
        {
            Idle,     // not aiming
            Entering, // R1 + L3 sent: waiting for the game's free-aim lock
            Active,   // the dummy is ours
            Released, // R1 up for a few reports (a lock that went wrong: a ped instead of the dummy, or none), then
                      // Idle again - the game never sees R1 held long enough to lock on to a ped
            Held,     // the gun went (ran dry: the game puts the fists in his hand; or changed) while the button is
                      // held: R1 up until it is let go or a gun is back in hand (then free aim again)
        };
        // game thread
        State g_state = State::Idle;
        int g_wait = 0;               // Entering: frames waited; Released: frames left with R1 up
        constexpr int kRetryFrames = 8;
        uint32_t g_dummy = 0;
        float g_yaw = 0, g_pitch = 0; // the aim from Toni's shoulders: yaw from +x toward +y, pitch up
        int g_handBack = 0;           // frames left to give the follow camera the aim's heading when it is back
        float g_handBeta = 0;
        int g_guard = 0;              // updates left in which a heading written from outside the update is undone
        float g_guardBeta = 0, g_turned = 0; // the heading after the last update, and the mouse's turn since
        std::atomic<bool> g_active{false};
        std::atomic<uint32_t> g_shots{0}; // shots sent down the camera ray ("aimstate")

        uint32_t rd32(uint32_t a)
        {
            uint32_t v;
            std::memcpy(&v, g_rdram + (a & kRamMask), 4);
            return v;
        }
        void wr32(uint32_t a, uint32_t v) { std::memcpy(g_rdram + (a & kRamMask), &v, 4); }
        float rdf(uint32_t a)
        {
            float v;
            std::memcpy(&v, g_rdram + (a & kRamMask), 4);
            return v;
        }
        void wrf(uint32_t a, float v) { std::memcpy(g_rdram + (a & kRamMask), &v, 4); }
        void wrVec(uint32_t a, const float v[3])
        {
            for (int i = 0; i < 3; ++i)
                wrf(a + i * 4, v[i]);
        }

        uint32_t activeCam() { return kCams + g_rdram[kActiveCam] * kCamSize; }
        bool freeAiming(uint32_t ped) { return rd32(ped + kPedFreeAim) != 0; }

        // Weapon types: 0x11..0x1B pistols, shotguns, SMGs, rifles; 0x1F..0x21 flame-thrower, M60, minigun. Not 0x1C..0x1E
        // (the snipers and the rocket launcher aim through their scopes), 0x24 (camera), melee or thrown.
        bool isGun(uint32_t type) { return (type >= 0x11 && type <= 0x1B) || (type >= 0x1F && type <= 0x21); }

        bool onFoot(uint32_t ped) { return ped && !rd32(ped + kPedInVehicle) && rd32(ped + kPedState) != kStateDriving; }

        void placeDummy(uint32_t ped)
        {
            const float cp = std::cos(g_pitch);
            const float at[3] = {rdf(ped + kPedPos) + kDummyDistance * cp * std::cos(g_yaw),
                                 rdf(ped + kPedPos + 4) + kDummyDistance * cp * std::sin(g_yaw),
                                 rdf(ped + kPedPos + 8) + kPivotHeight + kDummyDistance * std::sin(g_pitch)};
            wrVec(g_dummy + kPedPos, at);
        }

        // The aim along where the camera `cam` looks (its Front), about level.
        void aimAlongCamera(uint32_t cam)
        {
            const float fx = rdf(cam + kCamFront), fy = rdf(cam + kCamFront + 4), fz = rdf(cam + kCamFront + 8);
            g_yaw = std::atan2(fy, fx);
            g_pitch = std::clamp(std::asin(std::clamp(fz, -1.0f, 1.0f)), -kStartPitchLimit, kStartPitchLimit);
        }

        void stop(const char *why)
        {
            if (g_state == State::Active)
            {
                std::fprintf(stderr, "[aim] free aim off (%s)\n", why);
                // the follow camera comes back looking where the aim did
                g_handBeta = rdf(activeCam() + kCamBeta);
                g_handBack = 30;
            }
            g_state = State::Idle;
            g_active = false;
        }

        // Turns the follow camera's view about Toni by `delta` radians (about z): its heading, its source points
        // (+0x220 / +0x230), and this frame's Source, Front, Up and target point.
        void turnFollowCamera(uint32_t cam, uint32_t ped, float delta)
        {
            const float px = rdf(ped + kPedPos), py = rdf(ped + kPedPos + 4), c = std::cos(delta), s = std::sin(delta);
            const float beta = std::fmod(rdf(cam + kCamBeta) + delta, 6.2831855f);
            wrf(cam + kCamBeta, beta < 0.0f ? beta + 6.2831855f : beta);
            for (uint32_t at : {cam + 0x220u, cam + 0x230u, cam + kCamSource, cam + kCamTargetPoint})
            {
                const float ox = rdf(at) - px, oy = rdf(at + 4) - py;
                wrf(at, px + ox * c - oy * s);
                wrf(at + 4, py + ox * s + oy * c);
            }
            for (uint32_t at : {cam + kCamFront, cam + kCamUp})
            {
                const float x = rdf(at), y = rdf(at + 4);
                wrf(at, x * c - y * s);
                wrf(at + 4, x * s + y * c);
            }
        }

        // Standing still, the game turns Toni toward the dummy only in its own free aim (it sets both headings at once,
        // FUN_0034AF20), which runs with the flag cleared here (below): the same, at 15 radians a second. The camera looks
        // over his right shoulder, so with his side to the aim he would stand under the circle.
        void faceAim(uint32_t ped)
        {
            const float want = std::remainder(g_yaw - 1.5707964f, 6.2831855f); // heading 0 is +y
            const float have = rdf(ped + kPedHeading), most = 0.3f * std::clamp(rdf(kTimeStep), 0.05f, 3.4f);
            const float turned = have + std::clamp(std::remainder(want - have, 6.2831855f), -most, most);
            wrf(ped + kPedHeading, std::remainder(turned, 6.2831855f));
            wrf(ped + kPedHeadingWanted, std::remainder(turned, 6.2831855f));
        }

        // CPlayerPed::ProcessControl runs with the free-aim flag cleared - to the game a lock-on to an object, so Toni walks /
        // strafes / stands as he does locked on with this weapon, and the left stick moves him (in the game's free aim it
        // moves the dummy, and he stands still). Afterwards the camera and the HUD see free aim again (its camera centres
        // the dummy, its circle is drawn).
        PS2_GUEST_CC void playerControl(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ped = GPR_U32(ctx, 4) & kRamMask;
            const bool ours = g_state == State::Active && ped == (rd32(kPlayerPed) & kRamMask);
            if (ours)
            {
                wr32(ped + kPedFreeAim, 0);
                faceAim(ped);
            }
            g_origControl(rdram, ctx, runtime);
            if (ours && rd32(ped + kPedTarget) == g_dummy)
                wr32(ped + kPedFreeAim, 1);
        }

        PS2_GUEST_CC void camProcess(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t cam = GPR_U32(ctx, 4);
            // The game writes a heading of its own once more a frame or two after the follow camera is back (seen at 60
            // fps, between two updates): turned back as well
            if (g_guard > 0 && cam == activeCam())
            {
                --g_guard;
                const float jump = std::remainder(rdf(cam + kCamBeta) - g_guardBeta - g_turned, 6.2831855f);
                const uint32_t ped = rd32(kPlayerPed);
                if ((rd32(cam + kCamMode) & 0xFFFFu) != kCamModeFollowPed)
                    g_guard = 0;
                else if (ped && std::fabs(jump) > 0.03f)
                    turnFollowCamera(cam, ped, -jump);
            }
            g_turned = 0.0f;
            g_origCamProcess(rdram, ctx, runtime);
            cameraUpdated(cam);
            if (g_guard > 0 && cam == activeCam())
                g_guardBeta = rdf(cam + kCamBeta);
        }

        // The weapons' line test (from a0 to a1; t1 the shooter). For the player's free-aim shot (FireInstantHit's call
        // for a locked-on shooter) the line is the camera's through the circle: from the point on it level with the gun
        // to as far as the gun reaches. The gun's own start (a0) is left for the tracer and the impact's effects; the
        // end (a1, FireInstantHit's) gets the camera line's end, so the tracer goes where the shot went.
        PS2_GUEST_CC void shotLine(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ped = rd32(kPlayerPed);
            if (g_state == State::Active && GPR_U32(ctx, 31) == kShotLineReturn && ped &&
                GPR_U32(ctx, 9) == ped && rd32(ped + kPedTarget) == g_dummy)
            {
                const uint32_t from = GPR_U32(ctx, 4), to = GPR_U32(ctx, 5), cam = activeCam();
                const float src[3] = {rdf(cam + kCamSource), rdf(cam + kCamSource + 4), rdf(cam + kCamSource + 8)};
                const float gun[3] = {rdf(from), rdf(from + 4), rdf(from + 8)};
                const float end[3] = {rdf(to), rdf(to + 4), rdf(to + 8)};
                float dir[3] = {rdf(g_dummy + kPedPos) - src[0], rdf(g_dummy + kPedPos + 4) - src[1],
                                rdf(g_dummy + kPedPos + 8) - src[2]};
                const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                const float range = std::sqrt((end[0] - gun[0]) * (end[0] - gun[0]) + (end[1] - gun[1]) * (end[1] - gun[1]) +
                                              (end[2] - gun[2]) * (end[2] - gun[2]));
                if (len > 0.01f && range > 0.01f)
                {
                    for (float &d : dir)
                        d /= len;
                    const float along = std::max(0.0f, (gun[0] - src[0]) * dir[0] + (gun[1] - src[1]) * dir[1] +
                                                           (gun[2] - src[2]) * dir[2]);
                    const float start[3] = {src[0] + dir[0] * along, src[1] + dir[1] * along, src[2] + dir[2] * along};
                    const float stop[3] = {start[0] + dir[0] * range, start[1] + dir[1] * range, start[2] + dir[2] * range};
                    wrVec(kScratch, start);
                    wr32(kScratch + 12, 0);
                    wrVec(to, stop);
                    SET_GPR_U32(ctx, 4, kScratch);
                    g_shots.fetch_add(1, std::memory_order_relaxed);
                }
            }
            g_origShotLine(rdram, ctx, runtime);
        }
    }

    void install(PS2Runtime &runtime)
    {
        g_rdram = runtime.memory().getRDRAM();
        if (const char *e = std::getenv("LCS_FREEAIM"); e && e[0] == '0')
        {
            std::fprintf(stderr, "[aim] free aim off (LCS_FREEAIM=0)\n");
            return;
        }
        g_origControl = runtime.lookupFunction(kPlayerControl);
        g_origCamProcess = runtime.lookupFunction(kCamProcess);
        g_origShotLine = runtime.lookupFunction(kShotLine);
        if (!g_origControl || !g_origCamProcess || !g_origShotLine)
            return;
        runtime.replaceFunction(kPlayerControl, &playerControl);
        runtime.replaceFunction(kCamProcess, &camProcess);
        runtime.replaceFunction(kShotLine, &shotLine);
        // aimstate -> ok active=<0|1> shots=<shots down the camera ray so far>
        ps2control::addCommand("aimstate", [](const std::string &, ps2control::Reply reply) {
            char text[96];
            std::snprintf(text, sizeof(text), "ok active=%d shots=%u", g_active.load() ? 1 : 0, g_shots.load());
            reply(text);
        });
    }

    bool gunInHand()
    {
        const uint32_t ped = g_rdram ? rd32(kPlayerPed) : 0;
        if (!ped)
            return false;
        const int8_t slot = static_cast<int8_t>(g_rdram[(ped + kPedSlot) & kRamMask]);
        return slot >= 0 && slot < 10 && isGun(rd32(ped + kPedWeapons + slot * 0x1Cu));
    }

    void mouseTurned(float turn) { g_turned += turn; }

    bool aiming() { return g_active.load(std::memory_order_relaxed); }

    // The follow camera's first update after free aim starts it afresh behind Toni (a heading of its own, whatever the
    // aim's), and the view showed that for a frame (a one-frame snap to another angle). Here, after
    // that update and before the frame's camera is built from it, the whole view is turned back to the aim's heading;
    // the follow camera carries on from there.
    void cameraUpdated(uint32_t cam)
    {
        if (g_handBack <= 0 || !g_rdram || cam != activeCam() || (rd32(cam + kCamMode) & 0xFFFFu) != kCamModeFollowPed)
            return;
        g_handBack = 0;
        g_guard = 12;
        if (const uint32_t ped = rd32(kPlayerPed))
            turnFollowCamera(cam, ped, std::remainder(g_handBeta - rdf(cam + kCamBeta), 6.2831855f));
    }

    Output update(const Input &in)
    {
        Output out;
        const uint32_t ped = g_rdram && g_origControl ? rd32(kPlayerPed) : 0;
        if (g_handBack > 0)
            --g_handBack; // the camera hasn't come back to the follow camera in time: leave it
        if (!ped || !in.want || !onFoot(ped))
        {
            stop(!in.want ? "released" : "not on foot");
            return out;
        }
        if (!gunInHand())
        {
            // fists or melee from the start: the PS2's R1 (lock-on). The gun gone during a free aim (it ran dry and
            // the game put the fists in his hand, or the player changed weapon): R1 stays up until the button is let
            // go - no lock-on on whoever is near, and no free aim flicking on and off
            if (g_state == State::Idle)
                return out;
            stop("no gun in hand");
            g_state = State::Held;
            out.own = true;
            return out;
        }
        out.own = true;
        const uint32_t cam = activeCam();
        switch (g_state)
        {
        case State::Released:
            if (--g_wait <= 0)
                g_state = State::Idle; // R1 up until now; the next report enters again
            return out;
        case State::Held: // a gun in hand again, the button still held: free aim again
        case State::Idle:
        {
            aimAlongCamera(cam);
            g_state = State::Entering;
            g_wait = 0;
            g_handBack = 0;
            // The camera is the game's until its free aim is there: the mouse keeps turning it meanwhile. Sprinting the
            // game never enters free aim, and taking the camera from the first R1 froze it for each try (20 frames,
            // then 8 turning) made a choppy turn with the right button held while running.
            out.r1 = out.l3 = true;
            return out;
        }
        case State::Entering:
        {
            const uint32_t target = rd32(ped + kPedTarget);
            if (!(target && target == rd32(ped + kPedDummy) && freeAiming(ped)))
            {
                // not yet (Toni may still be busy: firing, reloading, changing weapon; sprinting he never gets there).
                // The game took R1 without L3 and locked on to a ped, or ~20 frames went by: let go a few frames, then
                // try again. The camera turns as without the button meanwhile; the aim starts where it then looks.
                aimAlongCamera(cam);
                out.r1 = !target && ++g_wait < 20;
                if (!out.r1)
                {
                    g_state = State::Released;
                    g_wait = kRetryFrames;
                }
                return out;
            }
            g_dummy = target;
            g_state = State::Active;
            g_active = true;
            std::fprintf(stderr, "[aim] free aim on (dummy 0x%x, %d frame(s) after R1 + L3)\n", target, g_wait + 1);
            break;
        }
        case State::Active:
            if (rd32(ped + kPedTarget) != g_dummy)
            {
                stop("lock lost");
                g_state = State::Released;
                g_wait = kRetryFrames;
                return out;
            }
            break;
        }
        out.camera = true;

        // turn the aim, and the camera by the same amount before its update (as the mouse turns the follow camera:
        // the camera then has nothing left to catch up)
        const float dt = std::clamp(rdf(kTimeStep), 0.05f, 3.4f) / 50.0f;
        const float turn = in.turn + in.turnRate * kStickRate * dt;
        const float pitch = std::clamp(g_pitch + in.tilt + in.tiltRate * kStickRate * dt, -kPitchLimit, kPitchLimit);
        const float tilt = pitch - g_pitch;
        g_yaw = std::remainder(g_yaw + turn, 6.2831855f);
        g_pitch = pitch;
        if ((rd32(cam + kCamMode) & 0xFFFFu) == kCamModeLockOn && (turn != 0.0f || tilt != 0.0f))
        {
            const float beta = std::fmod(rdf(cam + kCamBeta) + turn, 6.2831855f);
            wrf(cam + kCamBeta, beta < 0.0f ? beta + 6.2831855f : beta);
            wrf(cam + kCamAlpha, rdf(cam + kCamAlpha) + tilt);
        }
        placeDummy(ped);
        out.r1 = true;
        return out;
    }
}
