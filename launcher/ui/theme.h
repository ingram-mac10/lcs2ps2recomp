// The look: Liberty City in late autumn. Rust orange for the thing to do, on wet slate (dark) or on overcast white
// (light); green for done, amber and red for attention, and nothing else. Which of the two follows the desktop unless
// the player picks one (Settings). Every colour the UI draws comes from here; sizes are logical units.
#pragma once

#include "core/math.h"

namespace theme
{
    using core::Color;
    using core::rgb;

    struct Palette
    {
        // surfaces, back to front
        Color night;      // behind everything
        Color base;       // sheets, drawers
        Color surface;    // cards
        Color surfaceHi;  // hovered cards, controls
        Color surfaceTop; // what sits on controls
        // text
        Color text, dim, faint;
        // signal colours
        Color accent;   // the primary: the thing to do, the selection
        Color accentHi; // its gradients' lighter end
        Color onAccent; // text and marks on it
        Color teal, amber, red;
        // what is laid over surfaces at an alpha: hover tints, hairlines, dividers (its own alpha scales them)
        Color ink;
        Color shadow; // its alpha scales every shadow
        Color scrim;  // behind dialogs and sheets
        // particular fills
        Color errorFill, doneFill;                     // a failure's card, a finished task's card
        Color dangerFill, dangerFillHi, dangerText;    // the danger button
        Color logFill;                                 // the log's well
        Color well, wellBottom, wellGlow, wellGlowBottom; // the disc drop zone, idle and with a file over it
        Color sky, sea;                                // the backdrop's top and its river
        Color horizon;                                 // the sky's glow at the horizon
        Color skyline, cloud, lights;                  // silhouettes, clouds and smoke, lit windows
        Color contrail;                                // rain
    };

    inline constexpr Palette kDarkPalette{
        .night = rgb(0x0C1115),
        .base = rgb(0x11171C),
        .surface = rgb(0x182027),
        .surfaceHi = rgb(0x202A33),
        .surfaceTop = rgb(0x2C3843),
        .text = rgb(0xF2F4F4),
        .dim = rgb(0xA9B4BB),
        .faint = rgb(0x74818B),
        .accent = rgb(0xDE7C2E),
        .accentHi = rgb(0xF2A552),
        .onAccent = rgb(0x1B1108),
        .teal = rgb(0x62BFA8),
        .amber = rgb(0xEBC04C),
        .red = rgb(0xE8705F),
        .ink = rgb(0xFFFFFF),
        .shadow = rgb(0x000000),
        .scrim = rgb(0x05080A, 180),
        .errorFill = rgb(0x2A1A18),
        .doneFill = rgb(0x15241F),
        .dangerFill = rgb(0x3B211D),
        .dangerFillHi = rgb(0x4C2A24),
        .dangerText = rgb(0xFFD0C6),
        .logFill = rgb(0x0D1216),
        .well = rgb(0x141B21),
        .wellBottom = rgb(0x0F151A),
        .wellGlow = rgb(0x2F2114),
        .wellGlowBottom = rgb(0x24190F),
        .sky = rgb(0x232F39),
        .sea = rgb(0x18222A),
        .horizon = rgb(0x77736A),
        .skyline = rgb(0x10171D),
        .cloud = rgb(0x3A4853),
        .lights = rgb(0xF4C680),
        .contrail = rgb(0x8B979E),
    };

    inline constexpr Palette kLightPalette{
        .night = rgb(0xEEF1F2),
        .base = rgb(0xFFFFFF),
        .surface = rgb(0xFFFFFF),
        .surfaceHi = rgb(0xF1F4F5),
        .surfaceTop = rgb(0xE2E8EB),
        .text = rgb(0x161D22),
        .dim = rgb(0x55626B),
        .faint = rgb(0x84919A),
        .accent = rgb(0xC4601A),
        .accentHi = rgb(0xDF8434),
        .onAccent = rgb(0xFFFFFF),
        .teal = rgb(0x1F8F77),
        .amber = rgb(0xA87400),
        .red = rgb(0xC8402F),
        .ink = rgb(0x1D2B35, 200),
        .shadow = rgb(0x31444F, 85),
        .scrim = rgb(0xEEF1F2, 170), // light: the content behind washes out
        .errorFill = rgb(0xFCEFEC),
        .doneFill = rgb(0xEDF7F3),
        .dangerFill = rgb(0xFBE3DE),
        .dangerFillHi = rgb(0xF6D3CB),
        .dangerText = rgb(0x9C2F20),
        .logFill = rgb(0xF8FAFA),
        .well = rgb(0xFFFFFF),
        .wellBottom = rgb(0xF6F8F9),
        .wellGlow = rgb(0xFCEEDF),
        .wellGlowBottom = rgb(0xF8E2CB),
        .sky = rgb(0xB9C6CE),
        .sea = rgb(0xA9B8C1),
        .horizon = rgb(0xE9E1D2),
        .skyline = rgb(0x6B7C88),
        .cloud = rgb(0xD9E1E5),
        .lights = rgb(0xFFE9C4),
        .contrail = rgb(0xF3F6F7),
    };

    // the palette in use: between the two while it changes (apply)
    inline Palette current = kDarkPalette;
    inline float darkness = 1; // 1 dark, 0 light

    // every colour, blended: 0 is light, 1 is dark
    inline void apply(float dark)
    {
        static_assert(sizeof(Palette) % sizeof(Color) == 0);
        constexpr int n = int(sizeof(Palette) / sizeof(Color));
        const Color *a = reinterpret_cast<const Color *>(&kLightPalette);
        const Color *b = reinterpret_cast<const Color *>(&kDarkPalette);
        Color *out = reinterpret_cast<Color *>(&current);
        for (int i = 0; i < n; ++i)
            out[i] = core::mix(a[i], b[i], dark);
        darkness = dark;
    }

    // the names the UI draws with
    inline Color &kNight = current.night;
    inline Color &kBase = current.base;
    inline Color &kSurface = current.surface;
    inline Color &kSurfaceHi = current.surfaceHi;
    inline Color &kSurfaceTop = current.surfaceTop;
    inline Color &kText = current.text;
    inline Color &kDim = current.dim;
    inline Color &kFaint = current.faint;
    inline Color &kAccent = current.accent;
    inline Color &kAccentHi = current.accentHi;
    inline Color &kOnAccent = current.onAccent;
    inline Color &kTeal = current.teal;
    inline Color &kAmber = current.amber;
    inline Color &kRed = current.red;
    inline Color &kScrim = current.scrim;
    inline Color &kErrorFill = current.errorFill;
    inline Color &kDoneFill = current.doneFill;
    inline Color &kDangerFill = current.dangerFill;
    inline Color &kDangerFillHi = current.dangerFillHi;
    inline Color &kDangerText = current.dangerText;
    inline Color &kLogFill = current.logFill;
    inline Color &kWell = current.well;
    inline Color &kWellBottom = current.wellBottom;
    inline Color &kWellGlow = current.wellGlow;
    inline Color &kWellGlowBottom = current.wellGlowBottom;
    inline Color &kSky = current.sky;
    inline Color &kSea = current.sea;
    inline Color &kHorizon = current.horizon;
    inline Color &kSkyline = current.skyline;
    inline Color &kCloud = current.cloud;
    inline Color &kLights = current.lights;
    inline Color &kContrail = current.contrail;

    // a tint over a surface (white on dark, slate on light)
    inline Color ink(float a) { return core::withAlpha(current.ink, a * core::alphaOf(current.ink)); }
    // a shadow's colour at strength a (light mode's are softer and pinker)
    inline Color shade(float a) { return core::withAlpha(current.shadow, a * core::alphaOf(current.shadow)); }

    // type sizes
    constexpr float kWordmark = 46;
    constexpr float kTitle = 30;
    constexpr float kHeading = 19;
    constexpr float kBody = 14.5f;
    constexpr float kSmall = 13;
    constexpr float kEyebrow = 11.5f;

    // shape
    constexpr float kRadius = 12;      // cards
    constexpr float kRadiusSmall = 8;  // buttons, controls
    constexpr float kTitleBar = 44;

    // the icons render/icons.cpp draws (their Segoe Fluent Icons code points, kept as identifiers)
    namespace icon
    {
        constexpr char32_t kPlay = 0xE768;
        constexpr char32_t kSettings = 0xE713;
        constexpr char32_t kHelp = 0xE897;
        constexpr char32_t kSave = 0xE74E;
        constexpr char32_t kFolder = 0xED25;   // an open folder
        constexpr char32_t kOpenFile = 0xE8E5; // a page with an arrow: choosing a file
        constexpr char32_t kDisc = 0xE958;
        constexpr char32_t kDownload = 0xE896;
        constexpr char32_t kRefresh = 0xE72C;
        constexpr char32_t kMinimize = 0xE921;
        constexpr char32_t kMaximize = 0xE922;
        constexpr char32_t kRestore = 0xE923;
        constexpr char32_t kClose = 0xE8BB;
        constexpr char32_t kCheck = 0xE73E;
        constexpr char32_t kCancel = 0xE711;
        constexpr char32_t kWarning = 0xE7BA;
        constexpr char32_t kInfo = 0xE946;
        constexpr char32_t kBack = 0xE72B;
        constexpr char32_t kChevronRight = 0xE76C;
        constexpr char32_t kChevronDown = 0xE70D;
        constexpr char32_t kDocument = 0xE8A5;
        constexpr char32_t kRepair = 0xE90F;
        constexpr char32_t kCode = 0xE943;
        constexpr char32_t kChip = 0xE950;
        constexpr char32_t kClock = 0xE823;
        constexpr char32_t kSync = 0xE895;
        constexpr char32_t kLink = 0xE71B;
        constexpr char32_t kUndo = 0xE7A7;
        constexpr char32_t kBug = 0xEBE8;
        constexpr char32_t kDrive = 0xEDA2;
        constexpr char32_t kOpen = 0xE8A7; // open in new window
        constexpr char32_t kList = 0xEA37;
        constexpr char32_t kGame = 0xE7FC;
        constexpr char32_t kStop = 0xE71A;
    }
}
