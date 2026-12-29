// The title bar the launcher draws itself (the window has no frame of the desktop's): the name, the sheets (Saves,
// Settings, Help) and the window's buttons. It tells the platform where the caption is, so dragging and double-click
// stay the window manager's own.
#include "shell.h"

#include "platform/platform.h"

namespace screens
{
    using namespace render;
    using core::mix;
    using core::withAlpha;
    using core::rgb;
    using ui::label;

    namespace
    {
        void logo(float cx, float cy, float r)
        {
            // the icon, small: the bridge's two towers, cables and deck before the sun
            circle(cx, cy - r * 0.15f, r * 0.62f, theme::kAccent);
            const Color steel = theme::kText;
            const float deck = cy + r * 0.45f, top = cy - r * 0.75f;
            for (float side : {-1.0f, 1.0f})
            {
                rect({cx + side * r * 0.62f - px(0.8f), top, px(1.6f), r * 1.55f}, steel);
                line(cx + side * r * 0.62f, top, cx + side * r * 1.35f, deck, px(1), steel);
                line(cx + side * r * 0.62f, top, cx, deck - r * 0.25f, px(1), steel);
            }
            rect({cx - r * 1.35f, deck, r * 2.7f, px(1.8f)}, steel);
        }

        bool windowButton(std::string_view idLabel, char32_t icon, Rect r, bool close)
        {
            const ui::Interaction in = ui::interact(ui::id(idLabel), r, false);
            const float hover = in.w->hover;
            if (close)
                rect(r, withAlpha(rgb(0xC42B1C), hover * (1.0f - 0.25f * in.w->press)));
            else
                rect(r, theme::ink(0.07f * hover + 0.05f * in.w->press));
            const Color c = close ? mix(theme::kDim, rgb(0xFFFFFF), hover) : mix(theme::kDim, theme::kText, hover);
            drawIcon(kFontIcons, px(10), r.cx(), r.cy(), platform::window.focused ? c : theme::kFaint, icon);
            return in.clicked;
        }

        bool navButton(std::string_view text, char32_t icon, Rect r, bool active, std::vector<Rect> &hits)
        {
            hits.push_back(r);
            const ui::Interaction in = ui::interact(ui::id(text), r, true);
            ui::Widget &w = *in.w;
            if (w.fresh)
                w.t = active ? 1.0f : 0.0f;
            ui::animate(w.t, active ? 1.0f : 0.0f, 16);
            const Rect pillRect = r.inset(0, px(7));
            rect(pillRect, theme::ink(0.06f * w.hover + 0.09f * w.t), px(8));
            const Color c = mix(mix(theme::kDim, theme::kText, w.hover), theme::kText, w.t);
            drawIcon(kFontIcons, px(13), r.x + px(19), r.cy(), c, icon);
            label(kFontBody, px(theme::kSmall), {r.x + px(32), r.y, r.w - px(38), r.h}, c, text);
            if (w.focus > 0.01f)
                outline(pillRect.inset(-px(2)), withAlpha(theme::kAccent, w.focus * 0.85f), px(2), px(9));
            return in.clicked;
        }
    }

    float drawTitleBar(Rect window)
    {
        App &app = *shell.app;
        const float h = px(theme::kTitleBar);
        Rect bar{window.x, window.y, window.w, h};
        ui::beginLayer(kLayerSheet, false); // usable under a sheet, not under a dialog
        struct EndLayer
        {
            ~EndLayer() { ui::endLayer(); }
        } endLayer;
        // a hairline under it once something scrolls or a sheet covers the content
        rect({bar.x, bar.bottom() - 1, bar.w, 1}, theme::ink(0.04f));

        const bool focused = platform::window.focused;
        Rect left = bar;
        core::cutLeft(left, px(16));
        logo(left.x + px(9), bar.cy(), px(8));
        core::cutLeft(left, px(28));
        const float nameW = measure(kFontSemibold, px(12.5f), "Liberty City Stories");
        label(kFontSemibold, px(12.5f), {left.x, bar.y, nameW + px(2), h}, focused ? theme::kText : theme::kDim, "Liberty City Stories");
        label(kFontBody, px(12.5f), {left.x + nameW + px(8), bar.y, px(200), h}, theme::kFaint,
              "PC port  \xC2\xB7  " + app.sourceVersion);

        std::vector<Rect> hits;
        Rect right = bar;
        const float bw = px(46);
        const Rect closeR = core::cutRight(right, bw), maxR = core::cutRight(right, bw), minR = core::cutRight(right, bw);
        hits.push_back(closeR);
        hits.push_back(minR);
        if (windowButton("#close", theme::icon::kClose, closeR, true))
            requestQuit(app);
        if (windowButton("#max", platform::window.maximized ? theme::icon::kRestore : theme::icon::kMaximize, maxR, false))
            platform::toggleMaximize();
        if (windowButton("#min", theme::icon::kMinimize, minR, false))
            platform::minimize();
        core::cutRight(right, px(10));
        rect({right.right(), bar.y + px(14), 1, h - px(28)}, theme::ink(0.08f));
        core::cutRight(right, px(10));

        struct Nav
        {
            const char *text;
            char32_t icon;
            Sheet sheet;
        };
        const Nav navs[] = {{"Help", theme::icon::kHelp, Sheet::Help},
                            {"Launcher", theme::icon::kSettings, Sheet::Settings},
                            {"Game settings", theme::icon::kGame, Sheet::Game},
                            {"Saves", theme::icon::kSave, Sheet::Saves}};
        for (const Nav &n : navs)
        {
            const float w = measure(kFontBody, px(theme::kSmall), n.text) + px(46);
            const Rect r = core::cutRight(right, w);
            if (navButton(n.text, n.icon, r, shell.sheet == n.sheet, hits))
                openSheet(shell.sheet == n.sheet ? Sheet::None : n.sheet);
            core::cutRight(right, px(4));
        }

        platform::Chrome chrome;
        chrome.caption = bar;
        chrome.maximizeButton = maxR;
        chrome.buttons = hits;
        platform::setChrome(chrome);
        return h;
    }
}
