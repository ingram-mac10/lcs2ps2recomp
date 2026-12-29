// The game's settings: the very list the game's F2 menu shows (src/settings/definitions.cpp), read from and written to
// the same play/lcs.ini. The game may be running meanwhile: each side writes only what it changed and picks up the
// other's changes (settings::poll).
#include "shell.h"

#include "platform/keys.h" // src/platform: the game's key codes
#include "platform/platform.h"
#include "render/renderer.h"
#include "settings/definitions.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace screens
{
    using namespace render;
    using core::mix;
    using core::withAlpha;
    using settings::Spec;
    using settings::Type;
    using ui::ButtonStyle;

    namespace
    {
        bool g_loaded = false, g_test = false;
        std::string g_testFile;
        double g_nextPoll = 0;
        int g_page = 0;
        std::string g_expanded;  // the Choice whose list is open
        std::string g_capturing; // the Key waiting for a press
        std::string g_refusal;
        std::string g_helpKey;
        std::string g_confirming; // the Action waiting for its second click
        double g_confirmUntil = 0;
        std::string g_dragging;  // the Integer being dragged and its value so far: saved when let go
        int g_dragValue = 0;

        const Spec *find(const std::string &key)
        {
            for (const Spec &s : settings::all())
                if (s.key == key)
                    return &s;
            return nullptr;
        }

        void load(App &app)
        {
            if (!g_loaded)
            {
                g_loaded = true;
                std::vector<settings::Choice> gpus;
                for (const GameGpu &g : gameGpus())
                    gpus.push_back({g.name, g.id});
                settings::defineAll(gpus);
                std::error_code ec;
                std::filesystem::create_directories(app.playFolder(), ec); // before the first build there is none
                settings::load(g_testFile.empty() ? app.playFolder() / "lcs.ini" : std::filesystem::path(g_testFile));
                if (g_test && g_testFile.empty())
                    settings::keepFile();
            }
            if (ui::state.wall >= g_nextPoll)
            {
                g_nextPoll = ui::state.wall + 0.5;
                settings::poll();
            }
            ui::wakeAt(g_nextPoll);
        }

        std::string pageName()
        {
            const std::vector<std::string> pages = settings::pages();
            g_page = std::clamp(g_page, 0, int(pages.size()) - 1);
            return pages[size_t(g_page)];
        }

        // The game's code of a key or mouse button by its Linux input event code (positions, as the game's SDL scancodes)
        int gameKey(int code)
        {
            using namespace gamekeys;
            static const std::map<int, int> keys = {
                {1, KEY_ESCAPE}, {2, KEY_ONE}, {3, KEY_TWO}, {4, KEY_THREE}, {5, KEY_FOUR}, {6, KEY_FIVE}, {7, KEY_SIX},
                {8, KEY_SEVEN}, {9, KEY_EIGHT}, {10, KEY_NINE}, {11, KEY_ZERO}, {12, KEY_MINUS}, {13, KEY_EQUAL},
                {14, KEY_BACKSPACE}, {15, KEY_TAB}, {16, KEY_Q}, {17, KEY_W}, {18, KEY_E}, {19, KEY_R}, {20, KEY_T},
                {21, KEY_Y}, {22, KEY_U}, {23, KEY_I}, {24, KEY_O}, {25, KEY_P}, {26, KEY_LEFT_BRACKET},
                {27, KEY_RIGHT_BRACKET}, {28, KEY_ENTER}, {29, KEY_LEFT_CONTROL}, {30, KEY_A}, {31, KEY_S}, {32, KEY_D},
                {33, KEY_F}, {34, KEY_G}, {35, KEY_H}, {36, KEY_J}, {37, KEY_K}, {38, KEY_L}, {39, KEY_SEMICOLON},
                {40, KEY_APOSTROPHE}, {41, KEY_GRAVE}, {42, KEY_LEFT_SHIFT}, {43, KEY_BACKSLASH}, {44, KEY_Z}, {45, KEY_X},
                {46, KEY_C}, {47, KEY_V}, {48, KEY_B}, {49, KEY_N}, {50, KEY_M}, {51, KEY_COMMA}, {52, KEY_PERIOD},
                {53, KEY_SLASH}, {54, KEY_RIGHT_SHIFT}, {55, KEY_KP_MULTIPLY}, {56, KEY_LEFT_ALT}, {57, KEY_SPACE},
                {58, KEY_CAPS_LOCK}, {59, KEY_F1}, {60, KEY_F2}, {61, KEY_F3}, {62, KEY_F4}, {63, KEY_F5}, {64, KEY_F6},
                {65, KEY_F7}, {66, KEY_F8}, {67, KEY_F9}, {68, KEY_F10}, {71, KEY_KP_7}, {72, KEY_KP_8}, {73, KEY_KP_9},
                {74, KEY_KP_SUBTRACT}, {75, KEY_KP_4}, {76, KEY_KP_5}, {77, KEY_KP_6}, {78, KEY_KP_ADD}, {79, KEY_KP_1},
                {80, KEY_KP_2}, {81, KEY_KP_3}, {82, KEY_KP_0}, {83, KEY_KP_DECIMAL}, {87, KEY_F11}, {88, KEY_F12},
                {96, KEY_KP_ENTER}, {97, KEY_RIGHT_CONTROL}, {98, KEY_KP_DIVIDE}, {100, KEY_RIGHT_ALT}, {102, KEY_HOME},
                {103, KEY_UP}, {104, KEY_PAGE_UP}, {105, KEY_LEFT}, {106, KEY_RIGHT}, {107, KEY_END}, {108, KEY_DOWN},
                {109, KEY_PAGE_DOWN}, {110, KEY_INSERT}, {111, KEY_DELETE}, {0x110, KEY_MOUSE_LEFT}, {0x111, KEY_MOUSE_RIGHT},
                {0x112, KEY_MOUSE_MIDDLE}, {0x113, KEY_MOUSE_X1}, {0x114, KEY_MOUSE_X2}};
            const auto it = keys.find(code);
            return it != keys.end() ? it->second : 0;
        }

        // A control drawn as a well with text in it; the interaction is the caller's
        ui::Interaction field(std::string_view idLabel, Rect r, std::string_view text, bool enabled, bool lit, bool chevron, float turn = 0)
        {
            const ui::Interaction in = ui::interact(ui::id(idLabel), r, true, enabled);
            const float radius = px(theme::kRadiusSmall);
            rectEx(r, mix(theme::kSurfaceHi, theme::kSurfaceTop, in.w->hover), mix(theme::kSurfaceHi, theme::kSurfaceTop, in.w->hover), radius,
                   lit ? withAlpha(theme::kAccent, 0.9f) : theme::ink(0.07f + 0.06f * in.w->hover), lit ? px(1.5f) : ui::hairline());
            Rect t = r.inset(px(12), 0);
            if (chevron)
            {
                t.w -= px(18);
                drawIcon(kFontIcons, px(10), r.right() - px(16), r.cy(), theme::kDim, turn > 0.5f ? theme::icon::kChevronDown : theme::icon::kChevronRight);
            }
            ui::label(kFontBody, px(theme::kSmall + 0.5f), t, enabled ? theme::kText : theme::kFaint, text, chevron ? ui::Align::Left : ui::Align::Centre);
            if (in.w->focus > 0.01f)
                outline(r.inset(-px(2)), withAlpha(theme::kAccent, in.w->focus * 0.85f), px(2), radius + px(2));
            return in;
        }

        void choice(const Spec &s, Rect r, int v, bool enabled)
        {
            const auto now = std::find_if(s.choices.begin(), s.choices.end(), [&](const settings::Choice &c) { return c.value == v; });
            const bool open = g_expanded == s.key;
            if (field("#v", r, now != s.choices.end() ? now->label : "?", enabled, open, true, open ? 1.0f : 0.0f).clicked)
                g_expanded = open ? "" : s.key;
        }

        void integer(const Spec &s, Rect r, int v, bool enabled)
        {
            const ui::Interaction in = ui::interact(ui::id("#v"), r, true, enabled);
            const platform::Input &input = platform::input;
            Rect track = r;
            const Rect number = core::cutRight(track, px(54));
            const float knob = px(8), x0 = track.x + knob, span = std::max(1.0f, track.w - 2 * knob);
            if (in.pressed)
                g_dragging = s.key;
            if (g_dragging == s.key)
            {
                const float t = core::clamp01((input.mouseX - x0) / span);
                g_dragValue = s.min + int(std::lround(t * float(s.max - s.min)));
                v = g_dragValue;
                if (!input.down[platform::kMouseLeft])
                {
                    g_dragging.clear();
                    settings::set(s.key, v);
                }
            }
            else if (in.focused && ui::state.focusVisible && (input.key(platform::kKeyLeft) || input.key(platform::kKeyRight)))
            {
                const int step = std::max(1, (s.max - s.min) / 20);
                v = std::clamp(v + (input.key(platform::kKeyRight) ? step : -step), s.min, s.max);
                settings::set(s.key, v);
            }
            const float t = s.max > s.min ? float(v - s.min) / float(s.max - s.min) : 0.0f, cy = r.cy(), kx = x0 + t * span;
            rect({x0, cy - px(2), span, px(4)}, theme::kSurfaceTop, px(2));
            rect({x0, cy - px(2), kx - x0, px(4)}, enabled ? theme::kAccent : theme::kFaint, px(2));
            circle(kx, cy, knob * (1.0f + 0.15f * in.w->press), enabled ? theme::kAccentHi : theme::kFaint);
            if (in.w->focus > 0.01f)
                outline({kx - knob - px(2), cy - knob - px(2), 2 * knob + px(4), 2 * knob + px(4)}, withAlpha(theme::kAccent, in.w->focus * 0.85f), px(2), knob + px(2));
            char text[32];
            std::snprintf(text, sizeof(text), s.format.c_str(), v); // from definitions.cpp only
            ui::label(kFontBody, px(theme::kSmall + 0.5f), number, enabled ? theme::kText : theme::kFaint, text, ui::Align::Right);
        }

        void keySlot(const Spec &s, Rect r, bool enabled)
        {
            ui::pushId(s.key);
            const bool waiting = g_capturing == s.key;
            const int v = settings::value(s.key);
            const ui::Interaction in = field("#k", r, waiting ? "Press a key..." : v == 0 ? "-" : gamekeys::keyName(v), enabled, waiting, false);
            if (in.clicked && !waiting)
            {
                g_capturing = s.key;
                g_refusal.clear();
            }
            if (in.rightClicked && s.optional && enabled)
                settings::set(s.key, 0);
            ui::popId();
        }

        void action(const Spec &s, Rect r)
        {
            const bool confirming = g_confirming == s.key && ui::state.wall < g_confirmUntil;
            const std::string text = confirming ? "Click again to confirm" : s.button.empty() ? s.label : s.button;
            if (!ui::button(text + "##v", r, confirming ? ButtonStyle::Danger : ButtonStyle::Secondary, 0, true, px(theme::kSmall + 0.5f)))
                return;
            if (s.confirm && !confirming)
            {
                g_confirming = s.key;
                g_confirmUntil = ui::state.wall + 3;
                ui::wakeAt(g_confirmUntil);
                return;
            }
            g_confirming.clear();
            s.onChange(0);
        }
    }

    void gameSettingsFile(const std::string &file)
    {
        g_test = true;
        g_testFile = file;
    }

    void gameSettingsScreen(const std::string &page)
    {
        load(*shell.app);
        const std::vector<std::string> pages = settings::pages();
        for (size_t i = 0; i < pages.size(); ++i)
        {
            std::string lower = pages[i];
            for (char &c : lower)
                c = char(std::tolower(static_cast<unsigned char>(c)));
            if (lower == page)
                g_page = int(i);
        }
    }

    void takeBindingInput()
    {
        if (shell.sheet != Sheet::Game)
        {
            g_capturing.clear();
            return;
        }
        const Spec *s = g_capturing.empty() ? nullptr : find(g_capturing);
        if (!s)
            return;
        platform::Input &in = platform::input;
        int key = 0;
        bool cancelled = false;
        for (int code : in.codes)
        {
            const int k = gameKey(code);
            cancelled = cancelled || k == gamekeys::KEY_ESCAPE;
            if (!key && k)
                key = settings::bindableKey(*s, k);
        }
        if (!key && in.wheel != 0)
            key = settings::bindableKey(*s, in.wheel > 0 ? gamekeys::KEY_WHEEL_UP : gamekeys::KEY_WHEEL_DOWN);
        if (cancelled)
            g_capturing.clear();
        else if (key)
        {
            settings::bindKey(*s, key, g_refusal);
            g_capturing.clear();
        }
        // all of it is the binding's: no widget, shortcut or scrolling sees it
        std::fill(std::begin(in.keyPressed), std::end(in.keyPressed), false);
        std::fill(std::begin(in.pressed), std::end(in.pressed), false);
        in.wheel = 0;
    }

    float gameSettingsHeader(Rect r)
    {
        load(*shell.app);
        const int before = g_page;
        pageName();
        ui::segmented("#pages", {r.x, r.y, r.w, px(36)}, settings::pages(), g_page);
        if (g_page != before)
        {
            g_expanded.clear();
            g_capturing.clear();
            g_refusal.clear();
            g_helpKey.clear();
        }
        return px(36);
    }

    float gameSettings(App &, Rect r)
    {
        const std::string page = pageName();
        const float rowH = px(44), controlW = std::min(px(270), r.w * 0.5f);
        float y = r.y;
        ui::pushId(page);
        for (const std::string &section : settings::sections(page))
        {
            y += px(8);
            ui::eyebrow(r.x, y, theme::kFaint, section);
            y += px(22);
            for (const Spec &s : settings::all())
            {
                if (s.page != page || s.section != section || s.hidden)
                    continue;
                ui::pushId(s.key);
                const bool byEnv = settings::overridden(s.key), bySetting = !byEnv && s.locked && s.locked(), enabled = !byEnv && !bySetting;
                const int v = bySetting ? s.lockedValue : settings::value(s.key);
                const Rect line{r.x - px(10), y, r.w + px(20), rowH};
                const bool over = ui::mouseOver(line);
                if (over && platform::input.mouseMoved)
                    g_helpKey = s.key;
                rect(line, theme::ink(g_helpKey == s.key ? 0.05f : over ? 0.03f : 0.0f), px(8));
                ui::label(kFontBody, px(theme::kBody), {r.x, y, r.w - controlW - px(12), rowH}, enabled ? theme::kText : theme::kFaint,
                          s.label + (s.apply == settings::Apply::Restart ? " *" : ""));
                const Rect control{r.right() - controlW, y + px(5), controlW, rowH - px(10)};
                switch (s.type)
                {
                case Type::Toggle:
                {
                    bool on = v != 0;
                    if (ui::toggle("#v", {control.right() - px(44), control.y, px(44), control.h}, on, enabled))
                        settings::set(s.key, on ? 1 : 0);
                    break;
                }
                case Type::Choice: choice(s, control, v, enabled); break;
                case Type::Integer: integer(s, control, v, enabled); break;
                case Type::Key:
                    if (const Spec *second = s.partner.empty() ? nullptr : find(s.partner))
                    {
                        const float half = (control.w - px(8)) * 0.5f;
                        keySlot(s, {control.x, control.y, half, control.h}, enabled);
                        keySlot(*second, {control.x + half + px(8), control.y, half, control.h}, enabled);
                    }
                    else
                        keySlot(s, control, enabled);
                    break;
                case Type::Action: action(s, control); break;
                }
                y += rowH + px(2);
                if (s.type == Type::Choice && g_expanded == s.key && enabled)
                    for (const settings::Choice &c : s.choicesNow ? s.choicesNow() : s.choices)
                    {
                        const Rect option{r.right() - controlW, y, controlW, px(34)};
                        if (ui::choiceRow(c.label, option, c.label, "", c.value == v))
                        {
                            settings::set(s.key, c.value);
                            g_expanded.clear();
                        }
                        y += px(36);
                    }
                ui::popId();
            }
        }
        y += px(14);
        const std::string reset = "Reset " + page + " to defaults";
        if (ui::button(reset, {r.x, y, ui::buttonWidth(reset, theme::icon::kUndo), px(36)}, ButtonStyle::Ghost, theme::icon::kUndo))
            settings::resetPage(page);
        ui::popId();
        return y + px(40);
    }

    void gameSettingsFooter(App &app, Rect r)
    {
        rect({r.x, r.y, r.w, 1}, theme::ink(0.07f));
        const Rect t = r.inset(px(32), px(12));
        const Spec *s = find(g_helpKey);
        if (!g_refusal.empty())
            ui::paragraph(kFontBody, px(theme::kSmall), t, theme::kAmber, "Not changed: " + g_refusal, 1.35f);
        else if (s)
        {
            const std::string text = settings::helpText(*s);
            float size = px(theme::kSmall);
            while (size > px(10) && ui::paragraphHeight(kFontBody, size, t.w, text, 1.35f) > t.h)
                size -= px(0.5f);
            ui::paragraph(kFontBody, size, t, theme::kDim, text, 1.35f);
        }
        else
            ui::paragraph(kFontBody, px(theme::kSmall), t, theme::kFaint,
                          app.gameRunning ? "The game is open: changes show in it at once, those marked * at its next start."
                                          : "The same settings as in the game's F2 menu. Those marked * need a new start when the game is open.",
                          1.35f);
    }
}
