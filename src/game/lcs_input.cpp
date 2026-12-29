// See lcs_input.h.
//
// The game reads the pad once per game frame (scePadRead, game thread). The bindings live in the settings registry
// (main thread); every change rebuilds one Map, which the game thread copies under a mutex at each read. The read also
// looks at the game (docs/game-internals.md, "Cameras"): whether the player drives (the Driving keys) and which camera is active
// (the mouse turns the on-foot camera itself).
#include "game/lcs_input.h"

#include "game/lcs_aim.h"
#include "game/lcs_carcam.h"
#include "game/lcs_freecam.h"
#include "game/lcs_frontend.h"
#include "platform/platform.h"
#include "ps2_runtime.h"
#include "runtime/ps2_audio_out.h"
#include "runtime/ps2_control.h"
#include "runtime/ps2_pad.h"
#include "settings/controls.h"
#include "settings/definitions.h"
#include "settings/settings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "runtime/ps2_host_std.h"

namespace lcs::input
{
    namespace
    {
        using namespace platform;
        using namespace controls;

        // ---- The game (docs/game-internals.md, "Cameras" and "The player and the pad") --------------------------------
        constexpr uint32_t kRamMask = 0x01FFFFFFu;
        constexpr uint32_t kPlayerPed = 0x00408E40u;   // CWorld::Players[0].m_pPed
        constexpr uint32_t kPedInVehicle = 0x538u, kPedVehicle = 0x534u;
        constexpr uint32_t kPedState = 0x34Cu;         // 0x32 driving
        constexpr uint32_t kPedAttached = 0x760u;      // the vehicle a script attached him to (a gun on it)
        constexpr uint32_t kVehicleRadio = 0x2A0u;     // the vehicle's radio station (u8)
        constexpr uint32_t kRadioPositions = 11u;      // L1 steps through them and round
        constexpr int kRadioRetuneFrames = 40;         // the game adds its L1 presses to the station some frames after the
                                                       // last one; by now it has
        constexpr uint32_t kTheCamera = 0x0043BBF0u;
        constexpr uint32_t kActiveCam = kTheCamera + 0x10Cu, kCams = kTheCamera + 0x220u, kCamSize = 0x2B0u;
        // a CCam: +0x40 mode, +0x5C 3 while the player may turn it, +0xE0 alpha (pitch), +0xF0 beta (heading), +0xE8 FOV,
        // +0x160 the point looked at, +0x220 / +0x230 where it stands
        constexpr uint32_t kCamMode = 0x40u, kCamControl = 0x5Cu, kCamAlpha = 0xE0u, kCamBeta = 0xF0u, kCamFov = 0xE8u,
                           kCamTarget = 0x160u;
        constexpr uint32_t kCamPoints[2] = {0x220u, 0x230u};
        constexpr uint32_t kCamModeFollowPed = 4;      // on foot (11 locked on, 18 in a vehicle)
        // the first-person weapon cameras (FUN_0027D440): sniper 7, rocket launcher 8, 34, 45, camera 46; 7 and 46 zoom
        bool scopeMode(uint32_t mode) { return mode == 7 || mode == 8 || mode == 34 || mode == 45 || mode == 46; }
        bool zoomMode(uint32_t mode) { return mode == 7 || mode == 46; }
        constexpr uint32_t kScopeZoom = 0x003D6DE4u;   // the FOV a zooming scope eases toward
        constexpr uint32_t kPad0 = 0x00408C60u;        // CPad 0: +0x82 DisablePlayerControls (s16)
        constexpr uint32_t kCamStickLocked = 0x003D6C98u; // the follow camera ignores the stick's turn while set
        constexpr uint32_t kCamTable = 0x003936D0u;    // the follow camera's tuning, outdoors (+0x3C indoors): +0x34 / +0x38
                                                       // the pitch limits up / down
        constexpr uint32_t kCamIndoors = 0x003D8430u;
        constexpr uint32_t kFrameCounter = 0x003D9B6Cu; // CTimer::m_FrameCounter
        constexpr uint32_t kUserPause = 0x003D9CB4u, kCodePause = 0x003D9C68u; // CTimer's pauses: bytes
        uint8_t *g_rdram = nullptr;

        uint32_t rd32(uint32_t a)
        {
            uint32_t v;
            std::memcpy(&v, g_rdram + (a & kRamMask), 4);
            return v;
        }
        float rdf(uint32_t a)
        {
            float v;
            std::memcpy(&v, g_rdram + (a & kRamMask), 4);
            return v;
        }
        void wrf(uint32_t a, float v) { std::memcpy(g_rdram + (a & kRamMask), &v, 4); }
        void wr32(uint32_t a, uint32_t v) { std::memcpy(g_rdram + (a & kRamMask), &v, 4); }
        // Walls: the on-foot camera's update pulls the camera in toward the player at a wall
        // only for a turned stick, or while this is > 0 (it sets it to 2 after a pull-in and counts it down).
        constexpr uint32_t kCamWallSkip = 0x003D6EA8u;
        constexpr uint32_t kGameClock = 0x003D9B70u; // CTimer::m_snTimeInMilliseconds
        constexpr uint32_t kWallTailMs = 300;        // ... kept so this long after the mouse's last turn

        uint32_t activeCam() { return kCams + g_rdram[kActiveCam] * kCamSize; }

        struct GameState
        {
            bool driving = false;
            bool footCamera = false; // the on-foot follow camera, turned by the player (no script camera, controls on)
            bool paused = false;     // the pause menu or the game's own pause
        };

        GameState gameState()
        {
            GameState s;
            if (!g_rdram)
                return s;
            const uint32_t ped = rd32(kPlayerPed);
            s.driving = ped && rd32(ped + kPedInVehicle) && rd32(ped + kPedVehicle) && rd32(ped + kPedState) == 0x32;
            int16_t disabled;
            std::memcpy(&disabled, g_rdram + kPad0 + 0x82, 2);
            const bool paused = g_rdram[kUserPause] || g_rdram[kCodePause];
            s.paused = paused;
            const uint32_t cam = activeCam();
            s.footCamera = ped && !s.driving && !paused && (rd32(cam + kCamMode) & 0xFFFFu) == kCamModeFollowPed &&
                           rd32(cam + kCamControl) == 3 && disabled == 0 && rd32(kCamStickLocked) == 0;
            return s;
        }

        // Everything a pad read needs, rebuilt from the settings on every change.
        struct Map
        {
            std::array<std::array<int, 2>, kControlCount> keys{};
            std::array<int, kControlCount> pad{};
            bool mouseCamera = true;
            float mouseScale = 1.0f; // stick deflection per mouse count per second (the cameras the stick turns)
            float mouseLook = 0.0025f; // radians per mouse count (the on-foot camera, turned directly)
            float carLook = 0.0025f;   // ... the camera behind a vehicle (Car camera sensitivity on top)
            bool mouseInvertY = false;
            bool freeAimMouse = false, freeAimPad = false; // free aim (game/lcs_aim.h) on the keyboard / mouse, the gamepad
            bool mouseWheel = true;                        // the wheel changes weapons on foot and zooms scopes
            bool swapSticks = false, invertX = false, invertY = false;
            float deadzoneLeft = 0.12f, deadzoneRight = 0.12f, cameraScale = 1.0f, trigger = 0.3f;
            float vibration = 1.0f;
            float walk = 0.45f;
        };

        std::mutex g_mapMutex;
        Map g_map;
        bool g_enabled = true; // LCS_INPUT_MAP
        std::atomic<bool> g_backgroundPause{false}; // game.background = Pause and the window is behind others
        std::atomic<uint64_t> g_lastReport{0};       // buttons | rx << 16 | ry << 24 | lx << 32 | ly << 40 ("padstate")
        std::atomic<uint32_t> g_reads{0};            // pad reads so far ("padstate")
        std::atomic<int> g_lastDevice{static_cast<int>(Device::Keyboard)}; // lastDevice()


        void rebuild()
        {
            Map m;
            for (size_t i = 0; i < kControlCount; ++i)
            {
                m.keys[i][0] = settings::value(keyId(kControls[i], 0));
                m.keys[i][1] = settings::value(keyId(kControls[i], 1));
                m.pad[i] = kControls[i].target == Target::Button && !kControls[i].driving ? settings::value(padId(kControls[i])) : kPadNone;
            }
            m.mouseCamera = settings::value("mouse.camera") != 0;
            // 100%: a mouse moving 1,500 counts a second (a steady turn at 800 DPI) is a full stick; on foot 400 counts
            // (half an inch at 800 DPI) turn a radian, as the PC GTAs' default
            m.mouseScale = settings::value("mouse.sensitivity") / 100.0f / 1500.0f;
            m.mouseLook = settings::value("mouse.sensitivity") / 100.0f * 0.0025f;
            m.carLook = m.mouseLook * settings::value("mouse.car_sensitivity") / 100.0f;
            m.mouseInvertY = settings::value("mouse.invert_y") != 0;
            m.freeAimMouse = settings::value("mouse.free_aim") != 0;
            m.freeAimPad = settings::value("pad.free_aim") != 0;
            m.mouseWheel = settings::value("mouse.wheel") != 0;
            m.swapSticks = settings::value("pad.swap_sticks") != 0;
            m.invertX = settings::value("pad.invert_x") != 0;
            m.invertY = settings::value("pad.invert_y") != 0;
            m.deadzoneLeft = settings::value("pad.deadzone_left") / 100.0f;
            m.deadzoneRight = settings::value("pad.deadzone_right") / 100.0f;
            m.cameraScale = settings::value("pad.camera_speed") / 100.0f;
            m.trigger = settings::value("pad.trigger") / 100.0f;
            m.vibration = settings::value("pad.vibration") / 100.0f;
            m.walk = settings::value("keys.walk_speed") / 100.0f;
            std::lock_guard<std::mutex> lock(g_mapMutex);
            g_map = m;
        }

        // A bound key is down: the key itself (physical or injected over the control channel), the other side's
        // Shift / Ctrl / Alt, Keypad Enter for Enter. Enter with Alt held is Alt+Enter (full screen), not a binding.
        // The pause menu's own keys (Enter, Escape, the mouse buttons and wheel while it is up: game/lcs_frontend.h)
        // are not bindings then.
        bool bound(int key, bool alt)
        {
            if (key <= 0)
                return false;
            auto down = [](int k) { return ps2control::keyDown(k) && !frontend::ownsKey(k); };
            switch (key)
            {
            case KEY_LEFT_SHIFT: return down(KEY_LEFT_SHIFT) || down(KEY_RIGHT_SHIFT);
            case KEY_LEFT_CONTROL: return down(KEY_LEFT_CONTROL) || down(KEY_RIGHT_CONTROL);
            case KEY_LEFT_ALT: return down(KEY_LEFT_ALT) || down(KEY_RIGHT_ALT);
            case KEY_ENTER: return !alt && (down(KEY_ENTER) || down(KEY_KP_ENTER));
            default: return down(key);
            }
        }

        // "gamepad ..." (tests): a gamepad of buttons and axes set over the control channel, in place of the real one
        // while on, physical input or not
        struct InjectedPad
        {
            bool on = false;
            std::array<bool, GAMEPAD_BUTTON_COUNT> buttons{};
            std::array<float, AXIS_COUNT> axes{};
        };
        std::mutex g_injectedPadMutex;
        InjectedPad g_injectedPad;

        InjectedPad injectedPad()
        {
            std::lock_guard<std::mutex> lock(g_injectedPadMutex);
            return g_injectedPad;
        }
        bool padConnected(bool physical) { return injectedPad().on || (physical && gamepadConnected()); }
        bool padButton(GamepadButton b)
        {
            const InjectedPad p = injectedPad();
            return p.on ? p.buttons[b] : gamepadButton(b);
        }
        float padAxis(GamepadAxis a)
        {
            const InjectedPad p = injectedPad();
            return p.on ? p.axes[a] : gamepadAxis(a);
        }

        bool padSource(int source, float trigger)
        {
            if (source >= 0 && source < GAMEPAD_BUTTON_COUNT)
                return padButton(static_cast<GamepadButton>(source));
            if (source == kPadLT)
                return padAxis(AXIS_LEFT_TRIGGER) > trigger;
            if (source == kPadRT)
                return padAxis(AXIS_RIGHT_TRIGGER) > trigger;
            return false;
        }

        // Radial deadzone, the rest of the range stretched to 0..1 so a small tilt past it still counts.
        void deadzone(float &x, float &y, float dz)
        {
            const float m = std::sqrt(x * x + y * y);
            if (m <= dz || dz >= 0.99f)
            {
                x = y = 0.0f;
                return;
            }
            const float k = std::min(1.0f, (m - dz) / (1.0f - dz)) / m;
            x *= k;
            y *= k;
        }

        uint8_t toByte(float v)
        {
            v = std::clamp(v, -1.0f, 1.0f);
            return static_cast<uint8_t>(v < 0.0f ? 128.0f + v * 128.0f : 128.0f + v * 127.0f);
        }

        // The mouse camera. On foot the mouse turns the follow camera itself: its heading and pitch are written in the
        // game, with the points the camera stands at turned to match. Every other camera (vehicles, aiming) gets the
        // mouse's speed (counts per second) as the right stick, so it turns as far for the same hand movement at any
        // frame rate.
        struct MouseCamera
        {
            std::chrono::steady_clock::time_point last{};
            uint32_t frame = 0;        // the game frame (m_FrameCounter) it was worked out for
            float x = 0.0f, y = 0.0f;  // the right stick's deflection from the mouse
            aim::Output aim;           // free aim's say over R1 / L3 / the right stick, for the frame's reads
            std::chrono::steady_clock::time_point hipUntil{}; // free aim held this long after the last shot from the hip
            bool aimHeld = false;      // the target button was held at the last game frame
            bool wheelWas[2] = {};     // a wheel notch (up, down) was down at the last game frame
            int wheelSteps = 0;        // weapon changes still to press (+ next / R2, - previous / L2), one a frame;
                                       // driving: radio stations (+ next, - previous: L1 either way)
            uint16_t wheelButton = 0;  // the button the wheel presses for this frame
            uint32_t radioVehicle = 0; // steps back on the radio the game has not added yet: the vehicle (0: none), ...
            uint8_t radioWas = 0, radioSet = 0; // ... its station before them, and where it was put for the L1s
            int radioFrames = 0;       // ... and the game frames since the last press
            bool footTurn = false;     // the mouse is turning the on-foot camera (walls: the stick's path, below)
            uint32_t footTurned = 0;   // ... last at this game time, ms
        } g_mouse;

        std::mutex g_injectedMutex;
        float g_injectedX = 0.0f, g_injectedY = 0.0f; // "mouse <dx> <dy>" (tests): counts, as from the mouse

        // The game's stick curve (FUN_0016F7E8): v = byte - 128; |v| <= 42 is 0, past that
        // (|v| - 42) 127 / 85, truncated - the first third of the travel does nothing. The smallest deflection the game
        // reads as `g` (-127..127) or a little more, and that deflection as the float toByte turns back into exactly
        // that byte.
        int rawFor(int g)
        {
            if (g == 0)
                return 0;
            const int a = std::min(42 + (std::abs(g) * 85 + 126) / 127, g < 0 ? 128 : 127);
            return g < 0 ? -a : a;
        }
        float stickFloat(int raw) { return raw == 0 ? 0.0f : (raw + 0.5f) / (raw > 0 ? 127.0f : 128.0f); }

        // Back opens our menus together with another button, so the game gets it when it is let go, and only when it was
        // pressed alone: its Select changes the camera.
        bool selectFromBack(bool physical, uint32_t frame)
        {
            static bool down = false, chord = false;
            static uint32_t until = 0;
            const bool back = padConnected(physical) && padButton(GAMEPAD_BACK);
            if (back)
                chord = (down && chord) || ps2control::gameInputBlocked() || padButton(GAMEPAD_START) || padButton(GAMEPAD_LEFT_SHOULDER) ||
                        padButton(GAMEPAD_RIGHT_SHOULDER);
            else if (down && !chord)
                until = frame + 3u;
            down = back;
            return until - frame - 1u < 3u;
        }

        bool readPad(uint8_t *data)
        {
            Map m;
            {
                std::lock_guard<std::mutex> lock(g_mapMutex);
                m = g_map;
            }
            uint16_t buttons = 0;
            float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
            const bool physical = ps2control::physicalInputOn();
            const GameState game = gameState();
            // the free camera has the controls and the mouse (takeFreeCameraInput): the game gets a pad left alone, but for Start
            const bool freeCamera = freecam::flying() && !game.paused;
            const uint32_t frame = g_rdram ? rd32(kFrameCounter) : 0;
            const bool backAlone = selectFromBack(physical, frame) && !freeCamera;

            bool padR1 = false, keyR1 = false, keyCircle = false; // the target / fire buttons, by device (free aim)
            float padRx = 0.0f, padRy = 0.0f;
            bool padUsed = false, keysUsed = false; // the player's device this read (lastDevice)
            if (padConnected(physical) && !freeCamera)
            {
                // a button, or a stick / trigger past half way: the gamepad is in use (a resting stick's drift is not)
                for (int b = 0; b < GAMEPAD_BUTTON_COUNT && !padUsed; ++b)
                    padUsed = padButton(static_cast<GamepadButton>(b));
                for (int a = 0; a < AXIS_COUNT && !padUsed; ++a)
                    padUsed = std::fabs(padAxis(static_cast<GamepadAxis>(a))) > 0.5f;
                for (size_t i = 0; i < kControlCount; ++i)
                    if (kControls[i].target == Target::Button && (m.pad[i] == GAMEPAD_BACK ? backAlone : padSource(m.pad[i], m.trigger)))
                    {
                        buttons |= kControls[i].mask;
                        padR1 = padR1 || kControls[i].mask == kR1;
                    }
                lx = padAxis(AXIS_LEFT_X);
                ly = padAxis(AXIS_LEFT_Y);
                rx = padAxis(AXIS_RIGHT_X);
                ry = padAxis(AXIS_RIGHT_Y);
                if (m.swapSticks)
                {
                    std::swap(lx, rx);
                    std::swap(ly, ry);
                }
                deadzone(lx, ly, m.deadzoneLeft);
                deadzone(rx, ry, m.deadzoneRight);
                rx *= (m.invertX ? -1.0f : 1.0f) * m.cameraScale;
                ry *= (m.invertY ? -1.0f : 1.0f) * m.cameraScale;
                padRx = rx;
                padRy = ry;
            }

            // keyboard and mouse buttons (blocked while a menu has the input, injected keys included). While the player
            // drives the Driving keys apply, and other bindings of the same keys do not (W accelerates, not also the
            // stick).
            const bool blocked = ps2control::gameInputBlocked() || freeCamera;
            const bool alt = !blocked && (ps2control::keyDown(KEY_LEFT_ALT) || ps2control::keyDown(KEY_RIGHT_ALT));
            auto drivingKey = [&](int key) {
                for (size_t i = 0; i < kControlCount; ++i)
                    if (kControls[i].driving && key > 0 && (m.keys[i][0] == key || m.keys[i][1] == key))
                        return true;
                return false;
            };
            std::array<int, 4> neg{}, pos{}; // per axis: a bound key toward each side is down
            bool walk = false;
            for (size_t i = 0; i < kControlCount && !blocked; ++i)
            {
                const Control &c = kControls[i];
                if (c.driving && !game.driving)
                    continue;
                auto active = [&](int key) { return bound(key, alt) && !(game.driving && !c.driving && drivingKey(key)); };
                if (!active(m.keys[i][0]) && !active(m.keys[i][1]))
                    continue;
                keysUsed = true;
                if (c.target == Target::Button)
                {
                    buttons |= c.mask;
                    keyR1 = keyR1 || (c.mask == kR1 && !c.driving);
                    keyCircle = keyCircle || c.mask == kCircle;
                }
                else if (c.target == Target::Stick)
                    (c.sign < 0 ? neg : pos)[c.axis] = 1;
                else
                    walk = true;
            }
            float *axes[4] = {&lx, &ly, &rx, &ry};
            for (int a = 0; a < 4; ++a)
                if (neg[a] != pos[a])
                    *axes[a] = neg[a] ? -1.0f : 1.0f;
            if (walk)
            {
                const float mag = std::sqrt(lx * lx + ly * ly);
                if (mag > m.walk)
                {
                    lx *= m.walk / mag;
                    ly *= m.walk / mag;
                }
            }
            // the pause menu: Enter / Escape as Cross / Triangle, the mouse's steps and clicks (game/lcs_frontend.h);
            // what the player presses meanwhile takes over
            buttons |= frontend::padButtons(buttons, lx != 0.0f || ly != 0.0f || rx != 0.0f || ry != 0.0f, blocked);

            if (freeCamera && !ps2control::gameInputBlocked())
                for (size_t i = 0; i < kControlCount; ++i)
                    if (kControls[i].target == Target::Button && kControls[i].mask == kStart &&
                        (bound(m.keys[i][0], false) || bound(m.keys[i][1], false) ||
                         (padConnected(physical) && padSource(m.pad[i], m.trigger) && !padButton(GAMEPAD_BACK))))
                        buttons |= kStart;

            // the mouse camera, on top of the right stick: worked out once per game frame (the game reads the pad three
            // times a frame; the frame's other reads repeat the deflection)
            const auto now = ps2x::hostNow();
            const float dt = g_mouse.last.time_since_epoch().count() ? std::chrono::duration<float>(now - g_mouse.last).count() : 0.0f;
            if (frame != g_mouse.frame || dt >= 0.25f || dt == 0.0f)
            {
                g_mouse.last = now;
                g_mouse.frame = frame;
                float dx = 0.0f, dy = 0.0f;
                if (!freeCamera)
                    takeMouseMotion(dx, dy);
                if (!physical)
                    dx = dy = 0.0f;
                if (!freeCamera)
                {
                    std::lock_guard<std::mutex> lock(g_injectedMutex);
                    dx += g_injectedX;
                    dy += g_injectedY;
                    g_injectedX = g_injectedY = 0.0f;
                }
                // a hand on the mouse moves it more than a nudge of the desk does
                keysUsed = keysUsed || std::fabs(dx) + std::fabs(dy) > 12.0f;
                const bool on = m.mouseCamera && !blocked;
                // up (+) for a mouse moved forward (SDL: y grows downwards); the game looks up for a stick pulled
                // back (y > 0)
                const float up = -dy * (m.mouseInvertY ? -1.0f : 1.0f);
                g_mouse.x = g_mouse.y = 0.0f;
                const uint32_t cam = activeCam();
                const uint32_t mode = rd32(cam + kCamMode) & 0xFFFFu;
                float fov = rdf(cam + kCamFov);
                fov = fov >= 1.0f && fov <= 130.0f ? fov : 70.0f;

                // free aim (game/lcs_aim.h): the target button with a gun - R1 (its keys or mouse button) when Keyboard >
                // Free aim is on, the gamepad's R1 when Gamepad > Free aim is; with the keyboard / mouse also a shot
                // from the hip (Circle), held a moment after it so a burst stays one aim
                g_mouse.aim = {};
                if (m.freeAimMouse || m.freeAimPad || aim::aiming())
                {
                    // the hold is for shots from the hip only: letting go of the target button ends the aim at once
                    if (keyR1 || g_mouse.aimHeld)
                        g_mouse.hipUntil = {};
                    else if (m.freeAimMouse && keyCircle && aim::gunInHand())
                        g_mouse.hipUntil = now + std::chrono::milliseconds(600);
                    g_mouse.aimHeld = keyR1;
                    const bool mouseWant = m.freeAimMouse && (keyR1 || now < g_mouse.hipUntil);
                    const bool padWant = m.freeAimPad && padR1;
                    aim::Input in;
                    in.want = !blocked && (mouseWant || padWant);
                    if (!blocked)
                    {
                        // zoomed views turn slower for the same hand movement
                        const float look = m.mouseLook * fov / 70.0f;
                        in.turn = -dx * look;
                        in.tilt = up * look;
                        // the stick on a curve (fine aim near the centre), left / up +
                        in.turnRate = -padRx * std::fabs(padRx);
                        in.tiltRate = -padRy * std::fabs(padRy);
                    }
                    g_mouse.aim = aim::update(in);
                }

                if (g_mouse.aim.camera)
                {
                    // free aim turns the camera itself (aim::update)
                }
                else if (on && scopeMode(mode) && !game.driving)
                {
                    // the scopes and first-person weapon views turn by the mouse itself, as the follow camera's heading:
                    // their update adds the stick's speed to the angles and keeps them in its limits
                    // (FUN_0027D440); zoomed in they turn slower. Attached to a vehicle (a gun on it) the heading is the turn from the side he faces, signed and kept within the attachment's
                    // limit: wrapped into 0..2 pi, a turn right of the middle became the limit on the left
                    const float look = m.mouseLook * fov / 70.0f;
                    const float turn = -dx * look;
                    float beta = std::fmod(rdf(cam + kCamBeta) + turn, 6.2831855f);
                    if (rd32(rd32(kPlayerPed) + kPedAttached))
                        beta = std::remainder(rdf(cam + kCamBeta) + turn, 6.2831855f);
                    else if (beta < 0.0f)
                        beta += 6.2831855f;
                    wrf(cam + kCamBeta, beta);
                    wrf(cam + kCamAlpha, rdf(cam + kCamAlpha) + up * look);
                }
                else if (on && game.footCamera)
                {
                    // heading: right turns clockwise (the angle falls), kept in 0..2 pi as the game keeps it. The camera
                    // eases its heading back toward where it stands (its source points, placed around
                    // the player from the heading at the end of each update), so those turn with it.
                    const float turn = -dx * m.mouseLook;
                    if (turn != 0.0f)
                    {
                        aim::mouseTurned(turn);
                        float beta = std::fmod(rdf(cam + kCamBeta) + turn, 6.2831855f);
                        wrf(cam + kCamBeta, beta < 0.0f ? beta + 6.2831855f : beta);
                        const uint32_t ped = rd32(kPlayerPed);
                        const float px = rdf(ped + 0x30), py = rdf(ped + 0x34), c = std::cos(turn), s = std::sin(turn);
                        for (uint32_t at : {cam + kCamPoints[0], cam + kCamPoints[1]})
                        {
                            const float ox = rdf(at) - px, oy = rdf(at + 4) - py;
                            wrf(at, px + ox * c - oy * s);
                            wrf(at + 4, py + ox * s + oy * c);
                        }
                    }
                    // pitch (up +), as the heading: the camera eases it toward the pitch its source points stand at, seen
                    // from the target point (which it placed them around), so those turn up / down about it by
                    // the same angle. Through the stick it was capped at the stick's top speed (0.03 a step) and then
                    // eased (20% of the gap a step), slower than the heading. Kept in the game's limits.
                    const uint32_t table = kCamTable + (rd32(kCamIndoors) != 0 ? 0x3Cu : 0u);
                    const float alpha = rdf(cam + kCamAlpha);
                    const float tilt = std::clamp(alpha + up * m.mouseLook, -rdf(table + 0x38), rdf(table + 0x34)) - alpha;
                    if (tilt != 0.0f)
                    {
                        wrf(cam + kCamAlpha, alpha + tilt);
                        const float tx = rdf(cam + kCamTarget), ty = rdf(cam + kCamTarget + 4), tz = rdf(cam + kCamTarget + 8);
                        for (uint32_t at : {cam + kCamPoints[0], cam + kCamPoints[1]})
                        {
                            const float ox = rdf(at) - tx, oy = rdf(at + 4) - ty, oz = rdf(at + 8) - tz;
                            const float h = std::sqrt(ox * ox + oy * oy), d = std::sqrt(h * h + oz * oz);
                            if (h < 1e-4f)
                                continue;
                            // looking up is a source point below the target
                            const float e = std::clamp(std::atan2(-oz, h) + tilt, -1.55f, 1.55f);
                            const float k = d * std::cos(e) / h;
                            wrf(at, tx + ox * k);
                            wrf(at + 4, ty + oy * k);
                            wrf(at + 8, tz - d * std::sin(e));
                        }
                    }
                    // Walls. The camera's update pulls the camera in toward the player at a wall only while its stick
                    // turns the camera; with the stick at rest it puts the camera at its full distance, inside the
                    // wall, and then keeps the last place that fitted. So a mouse's turn toward a building left the
                    // camera standing at the wall's edge while its heading turned on behind the wall. While the mouse turns it, and a moment after (so a slow hand's frames without a count
                    // are not the game's own turn away from a wall), the update is told to take the stick's path.
                    // LCS_FOOT_WALL=0: as before.
                    static const bool wallFix = [] {
                        const char *e = std::getenv("LCS_FOOT_WALL");
                        return !(e && e[0] == '0');
                    }();
                    const uint32_t clock = rd32(kGameClock);
                    if (turn != 0.0f || tilt != 0.0f)
                    {
                        g_mouse.footTurn = true;
                        g_mouse.footTurned = clock;
                    }
                    else if (clock - g_mouse.footTurned > kWallTailMs)
                        g_mouse.footTurn = false;
                    if (wallFix && g_mouse.footTurn && rd32(kCamWallSkip) == 0)
                        wr32(kCamWallSkip, 1);
                }
                else if (on && game.driving && carcam::turns(mode))
                {
                    // the camera behind a vehicle turns by the mouse itself and stays where it is put while the mouse
                    // moves, then goes back behind the car (game/lcs_carcam.h)
                    if (!game.paused)
                        carcam::mouse(-dx * m.carLook, up * m.carLook);
                }
                else
                {
                    if (on && dt > 0.0f && dt < 0.25f)
                    {
                        // the mouse's speed as the game's stick value, past its dead third
                        auto tilt = [](float t) { return stickFloat(rawFor(static_cast<int>(std::lround(std::clamp(t, -1.0f, 1.0f) * 127.0f)))); };
                        g_mouse.x = tilt(dx / dt * m.mouseScale);
                        g_mouse.y = tilt(up / dt * m.mouseScale);
                    }
                }

                // the wheel (Keyboard > Mouse wheel): a notch is one weapon change on foot (R2 next, L2 previous: one
                // press a frame, so the game sees each), or a zoom step in a scope that zooms. Not while a binding uses
                // the wheel, nor while aiming (L2 / R2 change the lock-on's target there).
                const uint16_t pressedLast = g_mouse.wheelButton;
                g_mouse.wheelButton = 0;
                bool notch[2] = {};
                for (int w = 0; w < 2; ++w)
                {
                    const int key = w ? KEY_WHEEL_DOWN : KEY_WHEEL_UP;
                    const bool down = !blocked && ps2control::keyDown(key) && !frontend::ownsKey(key);
                    notch[w] = down && !g_mouse.wheelWas[w];
                    g_mouse.wheelWas[w] = down;
                }
                bool wheelBound = false;
                for (size_t i = 0; i < kControlCount; ++i)
                    for (int k : m.keys[i])
                        wheelBound = wheelBound || k == KEY_WHEEL_UP || k == KEY_WHEEL_DOWN;
                // Steps back on the radio waiting for the game (below): it counts the L1 presses and adds them to the
                // vehicle's station 30 frames after the last one. Past that, a station still where it was put means the
                // presses were not taken (an announcement is on, the vehicle has no radio): it goes back to what it
                // was, so a notch then does nothing, as L1 itself.
                if (g_mouse.radioVehicle)
                {
                    const uint32_t ped = rd32(kPlayerPed);
                    const uint32_t at = (g_mouse.radioVehicle + kVehicleRadio) & kRamMask;
                    if (!ped || rd32(ped + kPedVehicle) != g_mouse.radioVehicle)
                        g_mouse.radioVehicle = 0;
                    else if (++g_mouse.radioFrames >= kRadioRetuneFrames)
                    {
                        if (g_rdram[at] == g_mouse.radioSet)
                            g_rdram[at] = g_mouse.radioWas;
                        g_mouse.radioVehicle = 0;
                    }
                }
                if (!m.mouseWheel || wheelBound || g_mouse.aim.camera || aim::aiming())
                    g_mouse.wheelSteps = 0;
                else if (game.driving)
                {
                    // the radio: a notch down is the next station - the game's own L1 - and a notch up
                    // the one before. The game only steps forwards: each L1 clicks and counts, and 30 frames after the
                    // last one the count is added to the vehicle's station (ten stations, off, then the first again) and the radio retunes - the name, the stream. So a step back puts the station two back
                    // and presses L1: one forward from there. One press, a frame up, then the next.
                    g_mouse.wheelSteps = game.paused ? 0 : std::clamp(g_mouse.wheelSteps + (notch[1] ? 1 : 0) - (notch[0] ? 1 : 0), -3, 3);
                    if (g_mouse.wheelSteps && !pressedLast)
                    {
                        const uint32_t vehicle = rd32(rd32(kPlayerPed) + kPedVehicle);
                        const uint32_t at = (vehicle + kVehicleRadio) & kRamMask;
                        // (a vehicle whose station is none of these has no radio to step back: the plain L1)
                        if (g_mouse.wheelSteps < 0 && g_rdram[at] < kRadioPositions)
                        {
                            if (g_mouse.radioVehicle != vehicle || g_rdram[at] != g_mouse.radioSet)
                                g_mouse.radioWas = g_rdram[at]; // the first step back since the game last retuned
                            g_mouse.radioVehicle = vehicle;
                            g_mouse.radioSet = static_cast<uint8_t>((g_rdram[at] + kRadioPositions - 2u) % kRadioPositions);
                            g_rdram[at] = g_mouse.radioSet;
                        }
                        g_mouse.radioFrames = 0; // any press starts the game's 30 frames again
                        g_mouse.wheelButton = kL1;
                        g_mouse.wheelSteps += g_mouse.wheelSteps > 0 ? -1 : 1;
                    }
                }
                else if (zoomMode(mode))
                {
                    // the zoom the scope eases its FOV toward (FUN_0027D440), in the game's own limits: 70
                    // down to 15 (3 for the camera)
                    const float zoomed = rdf(kScopeZoom) * (notch[0] ? 0.8f : 1.0f) * (notch[1] ? 1.25f : 1.0f);
                    wrf(kScopeZoom, std::clamp(zoomed, mode == 46 ? 3.0f : 15.0f, 70.0f));
                    g_mouse.wheelSteps = 0;
                }
                else if (mode == kCamModeFollowPed)
                {
                    g_mouse.wheelSteps = std::clamp(g_mouse.wheelSteps + (notch[1] ? 1 : 0) - (notch[0] ? 1 : 0), -3, 3);
                    // a press, then a frame up before the next one
                    if (g_mouse.wheelSteps && !pressedLast)
                    {
                        g_mouse.wheelButton = g_mouse.wheelSteps > 0 ? kR2 : kL2;
                        g_mouse.wheelSteps += g_mouse.wheelSteps > 0 ? -1 : 1;
                    }
                }
                else
                    g_mouse.wheelSteps = 0;
            }
            // the right stick (the gamepad's, or the camera keys) on the camera behind a vehicle hands it back to the
            // game at once, should the mouse have held it a moment before (game/lcs_carcam.h)
            if ((rx != 0.0f || ry != 0.0f) && game.driving)
                carcam::stickMoved();
            rx += g_mouse.x;
            ry += g_mouse.y;
            buttons |= g_mouse.wheelButton;
            if (g_mouse.aim.own)
            {
                // free aim has the target button (R1 + L3 to enter the game's free aim, then R1 held; R1 up while the
                // button is held after the gun ran dry) and, aiming, the camera
                buttons = static_cast<uint16_t>((buttons & ~(kR1 | kL3)) | (g_mouse.aim.r1 ? kR1 : 0) | (g_mouse.aim.l3 ? kL3 : 0));
                if (g_mouse.aim.camera)
                    rx = ry = 0.0f;
            }
            // the menu's keys and mouse buttons count too (Enter, Escape, clicks)
            if (!blocked)
                for (int k : {KEY_ENTER, KEY_KP_ENTER, KEY_ESCAPE, KEY_MOUSE_LEFT, KEY_MOUSE_RIGHT})
                    keysUsed = keysUsed || ps2control::keyDown(k);
            if (padUsed != keysUsed) // both at once: as it was
                g_lastDevice.store(static_cast<int>(padUsed ? Device::Gamepad : Device::Keyboard), std::memory_order_relaxed);

            const uint16_t word = static_cast<uint16_t>(~buttons);
            data[2] = static_cast<uint8_t>(word & 0xFF);
            data[3] = static_cast<uint8_t>(word >> 8);
            data[4] = toByte(rx);
            data[5] = toByte(ry);
            data[6] = toByte(lx);
            data[7] = toByte(ly);
            g_reads.fetch_add(1, std::memory_order_relaxed);
            g_lastReport.store(static_cast<uint64_t>(word) | static_cast<uint64_t>(data[4]) << 16 | static_cast<uint64_t>(data[5]) << 24 |
                                   static_cast<uint64_t>(data[6]) << 32 | static_cast<uint64_t>(data[7]) << 40,
                               std::memory_order_relaxed);
            return true;
        }

        // The game's motors: the small one is on / off (the fast, high-frequency motor of a modern gamepad), the large
        // one 0..255 (the slow one).
        void actuators(uint8_t small, uint8_t large)
        {
            float strength = 1.0f;
            {
                std::lock_guard<std::mutex> lock(g_mapMutex);
                strength = g_map.vibration;
            }
            static bool logged = false;
            if ((small || large) && !logged)
            {
                logged = true;
                std::fprintf(stderr, "[input] the game vibrates the pad (small %u, large %u)\n", small, large);
            }
            if (!ps2control::physicalInputOn())
                strength = 0.0f;
            gamepadRumble(std::min(1.0f, large / 255.0f * strength), small ? std::min(1.0f, strength) : 0.0f);
        }

    }

    void attachSettings()
    {
        for (const settings::Spec &s : settings::all())
            if (s.page == "Keyboard" || s.page == "Gamepad")
                settings::handle(s.key, [](int) { rebuild(); });
        settings::handle("mouse.car_return", [](int v) { carcam::setReturnDelay(v < 0 ? -1.0f : v / 10.0f); });
    }

    void install(PS2Runtime &runtime)
    {
        g_rdram = runtime.memory().getRDRAM();
        const char *env = std::getenv("LCS_INPUT_MAP");
        g_enabled = !(env && env[0] == '0');
        rebuild();
        if (g_enabled)
            PSPadBackend::setReader(&readPad);
        PSPadBackend::setActuatorSink(&actuators);
        std::fprintf(stderr, "[input] %s\n", g_enabled ? "player bindings" : "built-in mapping (LCS_INPUT_MAP=0)");
        // padstate -> ok buttons=<pressed, hex> rx= ry= lx= ly= reads= (the last report the bindings made, the reads so
        // far)
        ps2control::addCommand("padstate", [](const std::string &, ps2control::Reply reply) {
            const uint64_t r = g_lastReport.load(std::memory_order_relaxed);
            char text[128];
            std::snprintf(text, sizeof(text), "ok buttons=%04x rx=%u ry=%u lx=%u ly=%u reads=%u", static_cast<unsigned>(~r & 0xFFFF),
                          static_cast<unsigned>(r >> 16 & 0xFF), static_cast<unsigned>(r >> 24 & 0xFF),
                          static_cast<unsigned>(r >> 32 & 0xFF), static_cast<unsigned>(r >> 40 & 0xFF),
                          g_reads.load(std::memory_order_relaxed));
            reply(text);
        });
        // mouse <dx> <dy> -> ok: mouse motion (counts; y grows downwards) for the next pad read, physical input or not
        ps2control::addCommand("mouse", [](const std::string &args, ps2control::Reply reply) {
            float dx = 0.0f, dy = 0.0f;
            if (std::sscanf(args.c_str(), "%f %f", &dx, &dy) != 2)
                return reply("error usage: mouse <dx> <dy>");
            std::lock_guard<std::mutex> lock(g_injectedMutex);
            g_injectedX += dx;
            g_injectedY += dy;
            reply("ok");
        });
        // gamepad on|off | gamepad <a b x y lb rb back start ls rs up down left right> <0|1> | gamepad <lx ly rx ry lt rt>
        // <value> -> ok: a gamepad set from here in place of the real one while on (sticks -1..1, down / right +)
        ps2control::addCommand("gamepad", [](const std::string &args, ps2control::Reply reply) {
            static const char *const kButtons[GAMEPAD_BUTTON_COUNT] = {"a",  "b",  "x",  "y",  "back", "start", "ls",
                                                                       "rs", "lb", "rb", "up", "down", "left",  "right"};
            static const char *const kAxes[AXIS_COUNT] = {"lx", "ly", "rx", "ry", "lt", "rt"};
            char name[16] = {};
            float value = 0.0f;
            const int n = std::sscanf(args.c_str(), "%15s %f", name, &value);
            std::lock_guard<std::mutex> lock(g_injectedPadMutex);
            if (n == 1 && (std::strcmp(name, "on") == 0 || std::strcmp(name, "off") == 0))
            {
                g_injectedPad = {};
                g_injectedPad.on = name[1] == 'n';
                return reply("ok");
            }
            for (int b = 0; n == 2 && b < GAMEPAD_BUTTON_COUNT; ++b)
                if (std::strcmp(name, kButtons[b]) == 0)
                {
                    g_injectedPad.buttons[b] = value != 0.0f;
                    return reply("ok");
                }
            for (int a = 0; n == 2 && a < AXIS_COUNT; ++a)
                if (std::strcmp(name, kAxes[a]) == 0)
                {
                    g_injectedPad.axes[a] = std::clamp(value, -1.0f, 1.0f);
                    return reply("ok");
                }
            reply("error usage: gamepad on|off | gamepad <button> <0|1> | gamepad <lx|ly|rx|ry|lt|rt> <value>");
        });
    }

    void onHostFrame(bool menuOpen)
    {
        bool camera = false;
        {
            std::lock_guard<std::mutex> lock(g_mapMutex);
            camera = g_map.mouseCamera || g_map.freeAimMouse;
        }
        // the cursor shows over the game's pause menu (game/lcs_frontend.h), as over ours
        setMouseCaptured(((g_enabled && camera) || freecam::flying()) && !menuOpen && !frontend::open() && ps2control::physicalInputOn());
        frontend::onHostFrame();

        // the window in the background (Game > In the background): a hidden test run never is
        const bool behind = !ps2control::hiddenMode() && !windowFocused();
        const int mode = settings::value("game.background");
        ps2AudioSetMuted(behind && mode >= 1);
        const bool pause = behind && mode == 2;
        if (pause != g_backgroundPause.exchange(pause))
        {
            if (pause)
                stopVibration();
            std::fprintf(stderr, "[input] window %s\n", pause ? "in the background: game paused" : "in front: game runs");
        }
    }

    void holdInBackground(PS2Runtime *runtime)
    {
        while (g_backgroundPause.load(std::memory_order_relaxed) && !runtime->isStopRequested())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    void stopVibration() { gamepadRumble(0.0f, 0.0f); }

    Device lastDevice() { return static_cast<Device>(g_lastDevice.load(std::memory_order_relaxed)); }

    bool gamepadDown(int button) { return padConnected(true) && padButton(static_cast<GamepadButton>(button)); }

    FreeCameraInput takeFreeCameraInput()
    {
        Map m;
        {
            std::lock_guard<std::mutex> lock(g_mapMutex);
            m = g_map;
        }
        FreeCameraInput in;
        const bool physical = ps2control::physicalInputOn();
        float dx = 0.0f, dy = 0.0f;
        takeMouseMotion(dx, dy);
        if (!physical)
            dx = dy = 0.0f;
        {
            std::lock_guard<std::mutex> lock(g_injectedMutex);
            dx += g_injectedX;
            dy += g_injectedY;
            g_injectedX = g_injectedY = 0.0f;
        }
        if (ps2control::gameInputBlocked()) // a menu has the input: it holds still
            return in;

        const auto key = [](int k) { return ps2control::keyDown(k) ? 1.0f : 0.0f; };
        in.forward = key(KEY_W) - key(KEY_S);
        in.strafe = key(KEY_D) - key(KEY_A);
        in.rise = std::max(key(KEY_E), key(KEY_SPACE)) - key(KEY_Q);
        in.zoom = key(KEY_X) - key(KEY_Z);
        in.fast = bound(KEY_LEFT_SHIFT, false);
        in.slow = bound(KEY_LEFT_CONTROL, false);
        in.turn = -dx * m.mouseLook;
        in.tilt = -dy * m.mouseLook * (m.mouseInvertY ? -1.0f : 1.0f);

        if (padConnected(physical))
        {
            float lx = padAxis(AXIS_LEFT_X), ly = padAxis(AXIS_LEFT_Y), rx = padAxis(AXIS_RIGHT_X), ry = padAxis(AXIS_RIGHT_Y);
            if (m.swapSticks)
            {
                std::swap(lx, rx);
                std::swap(ly, ry);
            }
            deadzone(lx, ly, m.deadzoneLeft);
            deadzone(rx, ry, m.deadzoneRight);
            const auto button = [](GamepadButton b) { return padButton(b) ? 1.0f : 0.0f; };
            in.strafe = std::clamp(in.strafe + lx, -1.0f, 1.0f);
            in.forward = std::clamp(in.forward - ly, -1.0f, 1.0f);
            in.turnRate = -rx * (m.invertX ? -1.0f : 1.0f) * m.cameraScale;
            in.tiltRate = -ry * (m.invertY ? -1.0f : 1.0f) * m.cameraScale;
            in.rise = std::clamp(in.rise + padAxis(AXIS_RIGHT_TRIGGER) - padAxis(AXIS_LEFT_TRIGGER), -1.0f, 1.0f);
            in.zoom = std::clamp(in.zoom + button(GAMEPAD_DPAD_UP) - button(GAMEPAD_DPAD_DOWN), -1.0f, 1.0f);
            in.fast = in.fast || padButton(GAMEPAD_SOUTH);
            in.slow = in.slow || padButton(GAMEPAD_EAST);
        }
        return in;
    }
}
