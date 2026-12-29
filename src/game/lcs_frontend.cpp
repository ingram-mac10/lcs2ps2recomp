// See lcs_frontend.h. LCS's menu is a CMenuManager (docs/game-internals.md, "The pause menu"): a table of pages with
// up to 15 items each and their places on a 480x272 screen, the page and item shown, and whether the page or the tabs under
// it have the focus. The mouse is played as the pad: a step toward the item under the cursor, Cross on it, left / right on
// options and sliders, Triangle for back, L1 / R1 on the map. Only the map's place is written directly while it is dragged.
#include "game/lcs_frontend.h"

#include "platform/platform.h"
#include "ps2_runtime.h"
#include "render/presenter.h"
#include "runtime/ps2_control.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace lcs::frontend
{
    namespace
    {
        constexpr uint32_t kRamMask = 0x01FFFFFFu;
        constexpr uint32_t kManager = 0x00634610u; // FrontEndMenuManager
        constexpr uint32_t kTab = 0x0u, kPositioning = 0x148u, kPage = 0x588u, kItem = 0x58Cu, kPageFocus = 0x5B4u;
        constexpr uint32_t kMapZoom = 0x488u, kMapX = 0x48Cu, kMapY = 0x490u; // floats
        constexpr uint32_t kMapMiddle = 0x003D8ECCu;                          // the map's middle on the screen, x (y: 114)
        constexpr uint32_t kWideOption = 0x003D8B8Au;                         // the menu's "Wide screen" (byte)
        constexpr uint32_t kUserPause = 0x003D9CB4u, kFrameCounter = 0x003D9B6Cu;
        // the pages: 0x116 bytes each, a title (8), then 15 items of 18 bytes: action, name (8), slot, target page, x, y, align
        constexpr uint32_t kPages = 0x00393A30u, kPageSize = 0x116u, kItemSize = 18u;
        constexpr int kItems = 15, kPageCount = 64;
        // which tab the D-pad reaches from each one (up, down, left, right; -1 none): 0x18 bytes a tab, tabs 1..7
        constexpr uint32_t kTabLinks = 0x003CA750u;
        constexpr uint32_t kBrightness = 0x003D8B84u, kRadioVolume = 0x003D8B7Cu, kSfxVolume = 0x003D8B78u, kStation = 0x003D8B80u;

        constexpr int kPageStats = 0, kPageBrief = 2, kPageAudio = 4, kPageMap = 7;
        // an item's action
        constexpr int kText = 1, kActBrightness = 0xD, kActRadio = 0xE, kActSfx = 0xF, kActStation = 0x11, kActSlot = 0x19;

        // the pad word as game/lcs_input.cpp builds it (pressed = 1)
        constexpr uint16_t kUp = 0x0010, kRight = 0x0020, kDown = 0x0040, kLeft = 0x0080, kL1 = 0x0400, kR1 = 0x0800,
                           kTriangle = 0x1000, kCross = 0x4000;

        // the tabs under a page, in the menu's 480x272 units (measured on the USA disc's menu)
        struct Rect
        {
            float x0, y0, x1, y1;
            bool has(float x, float y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
        };
        constexpr Rect kTabs[8] = {{},
                                   {152, 229, 186, 246},  // map
                                   {187, 229, 227, 246},  // brief
                                   {228, 229, 269, 246},  // game
                                   {270, 229, 316, 246},  // stats
                                   {154, 247, 218, 263},  // controls
                                   {219, 247, 260, 263},  // audio
                                   {261, 247, 314, 263}}; // display
        constexpr float kSliderLeft = 251.0f, kSliderRight = 322.0f;

        uint8_t *g_rdram = nullptr;
        bool g_mouseOn = true; // LCS_MENU_MOUSE

        uint32_t rd32(uint32_t a)
        {
            uint32_t v;
            std::memcpy(&v, g_rdram + (a & kRamMask), 4);
            return v;
        }
        uint16_t rd16(uint32_t a)
        {
            uint16_t v;
            std::memcpy(&v, g_rdram + (a & kRamMask), 2);
            return v;
        }
        float rdf(uint32_t a)
        {
            float v;
            std::memcpy(&v, g_rdram + (a & kRamMask), 4);
            return v;
        }
        void wrf(uint32_t a, float v) { std::memcpy(g_rdram + (a & kRamMask), &v, 4); }

        int page() { return static_cast<int>(rd32(kManager + kPage)); }
        bool pageFocus() { return g_rdram[kManager + kPageFocus] != 0; }
        uint32_t itemAt(int p, int i) { return kPages + static_cast<uint32_t>(p) * kPageSize + 8u + static_cast<uint32_t>(i) * kItemSize; }
        int action(int p, int i) { return rd16(itemAt(p, i)); }

        // The item under (x, y), -1 none. An item at 0, 0 is drawn 30 below the one before it.
        int itemUnder(int p, float x, float y)
        {
            if (p < 0 || p >= kPageCount || p == kPageMap || x < 60.0f || x > 430.0f)
                return -1;
            if (p == kPageAudio && y >= 128.0f && y < 222.0f && x >= 128.0f && x < 348.0f)
                y = 105.0f; // the stations' pictures belong to their line
            float ix = 0.0f, iy = 0.0f;
            for (int i = 0; i < kItems; ++i)
            {
                const int a = action(p, i);
                if (a == 0 || a == kActSlot)
                    break;
                const uint32_t at = itemAt(p, i);
                const float ex = rd16(at + 12), ey = rd16(at + 14);
                if (a == kText)
                    continue;
                if (ex == 0.0f && ey == 0.0f)
                    iy += 30.0f;
                else
                    ix = ex, iy = ey;
                if (ix > 0.0f && y >= iy - 2.0f && y < iy + 14.0f)
                    return i;
            }
            return -1;
        }

        // ---- the cursor ------------------------------------------------------------------------------------------------
        std::atomic<float> g_cursorX{0.0f}, g_cursorY{0.0f}; // menu units
        std::atomic<bool> g_cursorValid{false};
        std::atomic<bool> g_injected{false}; // "menumouse <x> <y>" (tests): in menu units

        // ---- the menu's keys (game thread) -----------------------------------------------------------------------------
        using namespace platform;
        constexpr int kMenuKeys[] = {KEY_ESCAPE, KEY_ENTER, KEY_KP_ENTER, KEY_MOUSE_LEFT, KEY_MOUSE_RIGHT, KEY_WHEEL_UP, KEY_WHEEL_DOWN};
        enum KeyIndex
        {
            kEscape,
            kEnter,
            kKpEnter,
            kLeftButton,
            kRightButton,
            kWheelUp,
            kWheelDown,
            kKeyCount
        };

        struct State
        {
            uint32_t frame = 0;
            bool open = false;
            bool owned[kKeyCount] = {};   // pressed in the menu and still held: not the bindings' yet
            bool foreign[kKeyCount] = {}; // held from before the menu came up: the bindings' until let go
            bool was[kKeyCount] = {};
            uint16_t out = 0;
            bool rest = false; // a frame up between two presses
            // what a click still has to do
            enum Goal
            {
                None,
                Tab,    // open tab `target`
                Item,   // go to item `target` of page `goalPage`, then `press` (0: only go there)
                Level,  // ... then bring its slider to `level`
                Station // ... then the radio station `level`
            } goal = None;
            int target = 0, goalPage = 0, level = 0;
            uint16_t press = 0;
            int patience = 0; // frames left before a goal is given up
            float lastX = -1.0f, lastY = -1.0f;
            bool dragging = false;
            int zoomFrames = 0;
            uint16_t zoomButton = 0;
        } g;

        void aim(State::Goal goal, int target, uint16_t press = 0, int level = 0)
        {
            g.goal = goal;
            g.target = target;
            g.press = press;
            g.level = level;
            g.goalPage = page();
            g.patience = 90;
        }

        // The slider's level in steps of the D-pad (0..8), and the one under x
        int levelOf(int act)
        {
            if (act == kActBrightness)
                return (static_cast<int>(rd32(kBrightness)) - 0x80) / 0x20;
            const int v = static_cast<int>(rd32(act == kActSfx ? kSfxVolume : kRadioVolume));
            return (v + 1) / 0x10;
        }
        int levelAt(float x) { return static_cast<int>(std::lround(std::clamp((x - kSliderLeft) / (kSliderRight - kSliderLeft), 0.0f, 1.0f) * 8.0f)); }

        // The D-pad's next press on the shortest way from one tab to another
        uint16_t stepToTab(int from, int to)
        {
            constexpr uint16_t kButtons[4] = {kUp, kDown, kLeft, kRight};
            int queue[8] = {from}, count = 1, first[8];
            std::fill(std::begin(first), std::end(first), -1);
            for (int i = 0; i < count; ++i)
                for (int d = 0; d < 4; ++d)
                {
                    const int next = static_cast<int>(rd32(kTabLinks + static_cast<uint32_t>(queue[i]) * 0x18u + static_cast<uint32_t>(d) * 4u));
                    if (next < 1 || next > 7 || next == from || first[next] >= 0)
                        continue;
                    first[next] = queue[i] == from ? d : first[queue[i]];
                    if (next == to)
                        return kButtons[first[next]];
                    queue[count++] = next;
                }
            return 0;
        }

        // The next press toward the goal; 0 when it is reached (the goal is then cleared).
        uint16_t pursue()
        {
            if (g.goal == State::None || --g.patience <= 0)
            {
                g.goal = State::None;
                return 0;
            }
            if (g.goal == State::Tab)
            {
                const int tab = static_cast<int>(rd32(kManager + kTab));
                const uint16_t step = pageFocus() || tab < 1 || tab > 7 || tab == g.target ? uint16_t{0} : stepToTab(tab, g.target);
                if (!step)
                    g.goal = State::None;
                return step;
            }
            const int p = page();
            if (p != g.goalPage)
            {
                g.goal = State::None;
                return 0;
            }
            if (!pageFocus())
                return kCross; // into the page
            const int item = static_cast<int>(rd32(kManager + kItem));
            if (item != g.target)
                return item < g.target ? kDown : kUp;
            if (g.goal == State::Level)
            {
                const int at = levelOf(action(p, item));
                if (at != g.level)
                    return at < g.level ? kRight : kLeft;
            }
            else if (g.goal == State::Station)
            {
                const int at = g_rdram[kStation];
                if (at != g.level)
                    return at < g.level ? kRight : kLeft;
            }
            else if (g.press)
            {
                const uint16_t press = g.press;
                g.goal = State::None;
                return press;
            }
            g.goal = State::None;
            return 0;
        }

        // What a click on item i does: sliders go to the cursor, options take the next value, the rest is selected.
        void clickItem(int p, int i, float x, float y)
        {
            const int act = action(p, i);
            if (act == kActBrightness || act == kActSfx || act == kActRadio)
                aim(State::Level, i, 0, x >= kSliderLeft - 6.0f ? levelAt(x) : levelOf(act));
            else if (act == kActStation && y >= 128.0f)
                aim(State::Station, i, 0, std::clamp(static_cast<int>((x - 128.0f) / 44.0f), 0, 4) + (y >= 175.0f ? 5 : 0));
            else if (act == kActStation || (act >= 5 && act <= 12) || act == 0x28 || act == 0x29)
                aim(State::Item, i, kRight);
            else
                aim(State::Item, i, kCross);
        }

        void dragMap(float dx, float dy)
        {
            const float zoom = rdf(kManager + kMapZoom), middle = static_cast<float>(static_cast<int32_t>(rd32(kMapMiddle)));
            if (!(zoom > 130.0f && zoom < 5000.0f) || !(middle > 0.0f && middle < 480.0f))
                return;
            // the game's own limits: the map is shorter than wide unless its widescreen option is on
            const float reach = zoom - 130.0f, reachY = std::max(0.0f, zoom * (g_rdram[kWideOption] ? 1.0f : 0.75f) - 130.0f);
            wrf(kManager + kMapX, std::clamp(rdf(kManager + kMapX) + dx, middle - reach, middle + reach));
            wrf(kManager + kMapY, std::clamp(rdf(kManager + kMapY) + dy, 114.0f - reachY, 114.0f + reachY));
        }

        void step(uint16_t user, bool sticks, bool blocked)
        {
            g.out = 0;
            const bool wasOpen = g.open;
            g.open = open();
            bool down[kKeyCount], pressed[kKeyCount];
            for (int i = 0; i < kKeyCount; ++i)
            {
                down[i] = !blocked && ps2control::keyDown(kMenuKeys[i]);
                if ((i == kEnter || i == kKpEnter) && (ps2control::keyDown(KEY_LEFT_ALT) || ps2control::keyDown(KEY_RIGHT_ALT)))
                    down[i] = false; // Alt+Enter: full screen
                pressed[i] = down[i] && !g.was[i];
                g.was[i] = down[i];
                if (!down[i])
                    g.owned[i] = g.foreign[i] = false;
                else if (!g.open && !g.owned[i])
                    g.foreign[i] = true;
                else if (g.open && !g.foreign[i] && (g_mouseOn || kMenuKeys[i] < KEY_MOUSE_LEFT))
                    g.owned[i] = true;
            }
            if (!g.open || !wasOpen || blocked)
            {
                g.goal = State::None;
                g.dragging = false;
                g.zoomFrames = 0;
                g.lastX = g.lastY = -1.0f;
                return;
            }
            // Enter is Cross and Escape Triangle (but not the press that opened the menu)
            if (g.owned[kEnter] || g.owned[kKpEnter])
                g.out |= kCross;
            if (g.owned[kEscape])
                g.out |= kTriangle;
            if (user || sticks || g.out)
            {
                g.goal = State::None; // the player's own input takes over
                g.dragging = false;
                return;
            }
            if (!g_mouseOn)
                return;

            const float x = g_cursorX.load(std::memory_order_relaxed), y = g_cursorY.load(std::memory_order_relaxed);
            const bool valid = g_cursorValid.load(std::memory_order_relaxed) || g_injected.load(std::memory_order_relaxed);
            const bool moved = valid && g.lastX >= 0.0f && std::fabs(x - g.lastX) + std::fabs(y - g.lastY) > 0.5f;
            const int p = page();
            const bool focus = pageFocus(), positioning = g_rdram[kManager + kPositioning] != 0;
            const int wheel = (pressed[kWheelDown] ? 1 : 0) - (pressed[kWheelUp] ? 1 : 0);

            if (pressed[kRightButton])
            {
                g.goal = State::None;
                g.out = kTriangle;
                g.rest = true;
                g.lastX = x, g.lastY = y;
                return;
            }
            if (focus && p == kPageMap)
            {
                g.goal = State::None;
                if (valid && down[kLeftButton])
                {
                    if (g.dragging)
                        dragMap(x - g.lastX, y - g.lastY);
                    g.dragging = true;
                }
                else
                    g.dragging = false;
                if (wheel)
                {
                    g.zoomFrames = 4;
                    g.zoomButton = wheel < 0 ? kR1 : kL1;
                }
                if (g.zoomFrames > 0)
                {
                    --g.zoomFrames;
                    g.out = g.zoomButton;
                }
                g.lastX = x, g.lastY = y;
                return;
            }
            g.dragging = false;
            if (valid && !positioning)
            {
                const int item = itemUnder(p, x, y);
                const int act = item >= 0 ? action(p, item) : 0;
                const bool slider = act == kActBrightness || act == kActSfx || act == kActRadio;
                if (pressed[kLeftButton])
                {
                    int tab = 0;
                    for (int t = 1; !focus && t <= 7; ++t)
                        if (kTabs[t].has(x, y))
                            tab = t;
                    if (tab)
                        aim(State::Tab, tab);
                    else if (item >= 0)
                        clickItem(p, item, x, y);
                    else if (!focus && y < 225.0f && (p == kPageMap || p == kPageBrief || p == kPageStats))
                        g.goal = State::Item, g.target = static_cast<int>(rd32(kManager + kItem)), g.press = 0, g.goalPage = p, g.patience = 30;
                }
                else if (down[kLeftButton] && focus && slider && moved && x >= kSliderLeft - 6.0f)
                    aim(State::Level, item, 0, levelAt(x));
                else if (moved && focus && item >= 0 && !down[kLeftButton] && (g.goal == State::None || (g.goal == State::Item && !g.press)))
                    aim(State::Item, item);
                else if (wheel && focus)
                {
                    if (slider || act == kActStation || (act >= 5 && act <= 12) || act == 0x28 || act == 0x29)
                        aim(State::Item, item, wheel < 0 ? kRight : kLeft);
                    else if (g.goal == State::None)
                        g.out = wheel < 0 ? kUp : kDown;
                }
            }
            g.lastX = x, g.lastY = y;
            if (g.rest)
            {
                g.rest = false; // let go for a frame: the menu acts on presses
                g.out = 0;
                return;
            }
            if (!g.out)
                g.out = pursue();
            g.rest = g.out != 0;
        }
    }

    bool open() { return g_rdram && g_rdram[kUserPause] != 0; }

    void onHostFrame()
    {
        int w = 0, h = 0;
        windowSize(w, h);
        float mx = 0.0f, my = 0.0f;
        if (g_mouseOn && w > 0 && h > 0 && ps2control::physicalInputOn() && mousePosition(mx, my))
        {
            float x0 = 0.0f, y0 = 0.0f, fw = 0.0f, fh = 0.0f;
            present::fitRect(4.0f / 3.0f, present::displayAspect(true), static_cast<float>(w), static_cast<float>(h), x0, y0, fw, fh);
            if (fw > 0.0f && fh > 0.0f)
            {
                g_cursorX.store((mx - x0) / fw * 480.0f, std::memory_order_relaxed);
                g_cursorY.store((my - y0) / fh * 272.0f, std::memory_order_relaxed);
                g_cursorValid.store(true, std::memory_order_relaxed);
                return;
            }
        }
        g_cursorValid.store(false, std::memory_order_relaxed);
    }

    uint16_t padButtons(uint16_t user, bool sticks, bool blocked)
    {
        if (!g_rdram)
            return 0;
        const uint32_t frame = rd32(kFrameCounter);
        if (frame != g.frame) // the game reads the pad several times a frame: one step per frame
        {
            g.frame = frame;
            step(user, sticks, blocked);
        }
        return g.out;
    }

    bool ownsKey(int key)
    {
        for (int i = 0; i < kKeyCount; ++i)
            if (kMenuKeys[i] == key)
                return g.owned[i] || (open() && !g.foreign[i] && (g_mouseOn || key < KEY_MOUSE_LEFT));
        return false;
    }

    void install(PS2Runtime &runtime)
    {
        g_rdram = runtime.memory().getRDRAM();
        const char *env = std::getenv("LCS_MENU_MOUSE");
        g_mouseOn = !(env && env[0] == '0');
        // menumouse <x> <y> | off -> ok: the cursor over the pause menu, in its 480x272 units (tests); the buttons are the
        // MouseLeft / MouseRight / WheelUp / WheelDown keys
        ps2control::addCommand("menumouse", [](const std::string &args, ps2control::Reply reply) {
            float x = 0.0f, y = 0.0f;
            if (args == "off")
                g_injected.store(false);
            else if (std::sscanf(args.c_str(), "%f %f", &x, &y) == 2)
            {
                g_cursorX.store(x);
                g_cursorY.store(y);
                g_injected.store(true);
            }
            else
                return reply("error usage: menumouse <x> <y> | off");
            reply("ok");
        });
        // menustate -> ok open= tab= page= item= focus= zoom= map=
        ps2control::addCommand("menustate", [](const std::string &, ps2control::Reply reply) {
            char text[160];
            std::snprintf(text, sizeof(text), "ok open=%d tab=%u page=%d item=%u focus=%d zoom=%.1f map=%.1f,%.1f", open() ? 1 : 0,
                          rd32(kManager + kTab), page(), rd32(kManager + kItem), pageFocus() ? 1 : 0, rdf(kManager + kMapZoom),
                          rdf(kManager + kMapX), rdf(kManager + kMapY));
            reply(text);
        });
    }
}
