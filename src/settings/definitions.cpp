// Every player setting: its key in lcs.ini, page, texts, values and default. The F2 menu and the launcher both show this
// list; what a setting does in the game is attached there (handle(), main.cpp and game/).
#include "settings/definitions.h"

#include "settings/controls.h"

#include <algorithm>
#include <string>

namespace settings
{
    namespace
    {
        using namespace controls;

        // The bars are part of the PS2's 4:3 picture: they can only go in a wider one.
        bool barsLocked() { return value("display.aspect") == 43; }

        struct Preset
        {
            const char *key;
            int value;
        };
        constexpr Preset kAuthentic[] = {{"display.aspect", 43}, {"display.hud", 0},   {"display.cutscene_bars", 1}, {"display.scale", 1},
                                         {"display.msaa", 1},    {"display.aniso", 0}, {"display.fps", 30},          {"display.vsync", 0}};
        constexpr Preset kBalanced[] = {{"display.aspect", 0}, {"display.hud", 2}, {"display.scale", 2}, {"display.msaa", 1},
                                        {"display.aniso", 4},  {"display.fps", 60}, {"display.vsync", 0}};
        template <size_t N> void applyPreset(const Preset (&values)[N])
        {
            for (const Preset &p : values)
                set(p.key, p.value);
        }

        // Gamepad sources, labelled for both Xbox and PlayStation pads.
        std::vector<Choice> padChoices()
        {
            return {{"A / Cross", GAMEPAD_SOUTH},
                    {"B / Circle", GAMEPAD_EAST},
                    {"X / Square", GAMEPAD_WEST},
                    {"Y / Triangle", GAMEPAD_NORTH},
                    {"LB / L1", GAMEPAD_LEFT_SHOULDER},
                    {"RB / R1", GAMEPAD_RIGHT_SHOULDER},
                    {"LT / L2", kPadLT},
                    {"RT / R2", kPadRT},
                    {"Left stick click", GAMEPAD_LEFT_STICK},
                    {"Right stick click", GAMEPAD_RIGHT_STICK},
                    {"Start / Options", GAMEPAD_START},
                    {"Back / View / Share", GAMEPAD_BACK},
                    {"D-pad up", GAMEPAD_DPAD_UP},
                    {"D-pad down", GAMEPAD_DPAD_DOWN},
                    {"D-pad left", GAMEPAD_DPAD_LEFT},
                    {"D-pad right", GAMEPAD_DPAD_RIGHT},
                    {"None", kPadNone}};
        }

        void addControls()
        {
            Spec s;
            const std::string kKeys = "Keyboard", kPad = "Gamepad";

            for (const Control &c : kControls)
            {
                if (std::string(c.section) == "Buttons" && std::string(c.id) == "cross")
                {
                    // the mouse settings sit between the camera keys and the buttons
                    s = {};
                    s.key = "mouse.camera";
                    s.page = kKeys;
                    s.section = "Mouse";
                    s.label = "Mouse camera";
                    s.help = "Moving the mouse turns the camera, and the mouse is held in the window while you play (free again "
                             "in the menus and when the window is in the background). On foot it turns the camera itself, as "
                             "in a PC game, and behind a car too (it goes back behind the car after Car camera return); in other "
                             "vehicle cameras and locked on it moves the right stick. Off: the mouse only clicks.";
                    s.type = Type::Toggle;
                    s.defaultValue = 1;
                    add(s);

                    s = {};
                    s.key = "mouse.sensitivity";
                    s.page = kKeys;
                    s.section = "Mouse";
                    s.label = "Mouse sensitivity";
                    s.help = "How far the camera turns for a mouse movement (100%: 400 counts, half an inch at 800 DPI, turn the "
                             "camera on foot a radian). Looking up / down and the cameras the stick turns have a top speed "
                             "(the stick's), so very fast flicks there turn no faster.";
                    s.type = Type::Integer;
                    s.min = 10;
                    s.max = 400;
                    s.format = "%d%%";
                    s.defaultValue = 100;
                    add(s);

                    s = {};
                    s.key = "mouse.car_sensitivity";
                    s.page = kKeys;
                    s.section = "Mouse";
                    s.label = "Car camera sensitivity";
                    s.help = "How far the camera behind a car, bike or boat turns for a mouse movement, on top of Mouse "
                             "sensitivity (100%: as far as on foot).";
                    s.type = Type::Integer;
                    s.min = 10;
                    s.max = 400;
                    s.format = "%d%%";
                    s.defaultValue = 100;
                    add(s);

                    s = {};
                    s.key = "mouse.car_return";
                    s.page = kKeys;
                    s.section = "Mouse";
                    s.label = "Car camera return";
                    s.help = "Behind a car, boat or bike the camera stays where the mouse puts it while the mouse moves; this "
                             "long after the mouse stops it eases back behind the vehicle (not while a fire truck sprays water). "
                             "Never: it stays until the game's own camera turns it (when driving on).";
                    s.type = Type::Choice;
                    s.choices = {{"0.5 s", 5}, {"1 s", 10}, {"1.5 s", 15}, {"2 s", 20}, {"3 s", 30}, {"5 s", 50}, {"Never", -1}};
                    s.defaultValue = 15;
                    add(s);

                    s = {};
                    s.key = "mouse.invert_y";
                    s.page = kKeys;
                    s.section = "Mouse";
                    s.label = "Invert mouse up / down";
                    s.help = "Moving the mouse forward looks down instead of up.";
                    s.type = Type::Toggle;
                    s.defaultValue = 0;
                    add(s);

                    s = {};
                    s.key = "mouse.free_aim";
                    s.page = kKeys;
                    s.section = "Mouse";
                    s.label = "Free aim";
                    s.help = "With a gun, the target button (right mouse button / E) aims where the mouse points, with the "
                             "game's aiming circle, instead of locking on; shots go through the circle. You move while aiming "
                             "as you do locked on with that gun. Fists, melee and scoped weapons lock on as on the PS2.";
                    s.type = Type::Toggle;
                    s.defaultValue = 0;
                    add(s);

                    s = {};
                    s.key = "mouse.wheel";
                    s.page = kKeys;
                    s.section = "Mouse";
                    s.label = "Mouse wheel";
                    s.help = "On foot the wheel changes weapon (down: next, up: previous); in a sniper scope, the camera and "
                             "binoculars it zooms; while you drive it changes the radio station (down: next, up: previous). "
                             "Off, or with the wheel bound to a control, it does only that.";
                    s.type = Type::Toggle;
                    s.defaultValue = 1;
                    add(s);
                }

                s = {};
                s.key = keyId(c, 0);
                s.page = kKeys;
                s.section = c.section;
                s.label = c.label;
                s.help = c.driving ? (c.target == Target::Stick
                                          ? "While you drive: the left stick in this direction (bikes lean, aircraft pitch). "
                                            "While you drive this key does nothing else."
                                          : std::string("While you drive: ") + c.label + ". While you drive this key does nothing "
                                                                                        "else; on foot it does what its on-foot "
                                                                                        "binding says.")
                     : c.target == Target::Walk
                         ? "While held, you walk instead of running (the left stick at a small tilt, as on the PS2)."
                     : c.target == Target::Stick ? "The PS2's analog stick in this direction, all the way."
                                                 : std::string("Presses the PS2's ") + c.label + ".";
                s.type = Type::Key;
                s.optional = true;
                // the driving keys are a group of their own: they may share keys with the on-foot bindings
                s.group = c.driving ? "drive" : "keys";
                s.partner = keyId(c, 1);
                s.defaultValue = c.key1;
                add(s);
                s.key = keyId(c, 1);
                s.partner.clear();
                s.hidden = true;
                s.defaultValue = c.key2;
                add(s);

                if (c.target == Target::Walk)
                {
                    s = {};
                    s.key = "keys.walk_speed";
                    s.page = kKeys;
                    s.section = c.section;
                    s.label = "Walking speed";
                    s.help = "How far the left stick is tilted while Walk is held (the game walks below about half).";
                    s.type = Type::Integer;
                    s.min = 20;
                    s.max = 80;
                    s.format = "%d%%";
                    s.defaultValue = 45;
                    add(s);
                }
            }

            // the menu key, on the same page (its group keeps it apart from the bindings)
            s = {};
            s.key = "controls.menu_key";
            s.page = kKeys;
            s.section = "Menus";
            s.label = "Settings menu";
            s.help = "Opens and closes the settings menu in the game. On a gamepad: press Back + Start together.";
            s.type = Type::Key;
            s.group = "keys";
            s.defaultValue = controls::KEY_F2;
            add(s);

            s = {};
            s.key = "controls.trainer_key";
            s.page = kKeys;
            s.section = "Menus";
            s.label = "Trainer";
            s.help = "Opens and closes the trainer in the game (docs/TRAINER.md). On a gamepad: press Back + RB together.";
            s.type = Type::Key;
            s.group = "keys";
            s.defaultValue = controls::KEY_F5;
            add(s);

            s = {};
            s.key = "controls.freecam_key";
            s.page = kKeys;
            s.section = "Menus";
            s.label = "Free camera";
            s.help = "Turns the trainer's free camera on and off: W / A / S / D, E up, Q down and the mouse fly it, Shift is faster, "
                     "Ctrl slower. On a gamepad: press Back + LB together.";
            s.type = Type::Key;
            s.group = "keys";
            s.defaultValue = controls::KEY_F6;
            add(s);

            // ---- Gamepad ---------------------------------------------------------------------------------------------
            for (const Control &c : kControls)
            {
                if (c.target != Target::Button || c.driving)
                    continue;
                s = {};
                s.key = padId(c);
                s.page = kPad;
                s.section = "Buttons";
                s.label = c.label;
                s.help = std::string("The gamepad button for the PS2's ") + c.label + ". Several PS2 buttons can share one.";
                s.type = Type::Choice;
                s.choices = padChoices();
                s.defaultValue = c.pad;
                add(s);
            }

            struct Percent
            {
                const char *key, *label, *help;
                int min, max, def;
            };
            const Percent sticks[] = {
                {"pad.deadzone_left", "Left stick deadzone", "How far the left stick moves before it counts (worn sticks rest a "
                                                              "little off centre). The rest of its range still reaches full tilt.",
                 0, 40, 12},
                {"pad.deadzone_right", "Right stick deadzone", "The same for the right stick (the camera).", 0, 40, 12},
                {"pad.camera_speed", "Camera speed", "How fast the right stick turns the camera (above 100% full speed comes before "
                                                     "full tilt).",
                 25, 300, 100},
                {"pad.trigger", "Trigger press point", "How far LT / RT go down before they press (L2 / R2 are buttons on the PS2).",
                 5, 95, 30},
            };
            for (const Percent &p : sticks)
            {
                s = {};
                s.key = p.key;
                s.page = kPad;
                s.section = "Sticks and triggers";
                s.label = p.label;
                s.help = p.help;
                s.type = Type::Integer;
                s.min = p.min;
                s.max = p.max;
                s.format = "%d%%";
                s.defaultValue = p.def;
                add(s);
            }
            struct Flag
            {
                const char *key, *label, *help;
            };
            const Flag flags[] = {
                {"pad.swap_sticks", "Swap sticks", "Move with the right stick and turn the camera with the left (left-handed)."},
                {"pad.invert_x", "Invert camera left / right", "The right stick turns the camera the other way."},
                {"pad.invert_y", "Invert camera up / down", "Pushing the right stick up looks down."},
            };
            for (const Flag &f : flags)
            {
                s = {};
                s.key = f.key;
                s.page = kPad;
                s.section = "Sticks and triggers";
                s.label = f.label;
                s.help = f.help;
                s.type = Type::Toggle;
                add(s);
            }

            s = {};
            s.key = "pad.free_aim";
            s.page = kPad;
            s.section = "Sticks and triggers";
            s.label = "Free aim";
            s.help = "With a gun, R1's button (RB unless changed above; give R1 the LT to aim with the trigger) aims where "
                     "the right stick points, with the game's aiming circle, instead of locking on. No aim assist.";
            s.type = Type::Toggle;
            s.defaultValue = 0;
            add(s);

            s = {};
            s.key = "pad.vibration";
            s.page = kPad;
            s.section = "Vibration";
            s.label = "Vibration";
            s.help = "The DualShock 2's rumble on your gamepad when the game asks for it (crashes, gunfire, rough ground): as "
                     "strong as on the PS2 at 100%, weaker or stronger; 0% is off.";
            s.type = Type::Integer;
            s.min = 0;
            s.max = 200;
            s.format = "%d%%";
            s.defaultValue = 100;
            add(s);
        }
    }

    void defineAll(const std::vector<Choice> &gpus)
    {
        Spec s;

        s = {};
        s.key = "presets.authentic";
        s.page = "Display";
        s.section = "Presets";
        s.label = "Authentic (PS2)";
        s.help = "The PS2's picture: 4:3, original resolution, no anti-aliasing, 30 pictures a second. Sound, controls and the window stay.";
        s.type = Type::Action;
        s.button = "Apply";
        s.onChange = [](int) { applyPreset(kAuthentic); };
        add(s);

        s = {};
        s.key = "presets.balanced";
        s.page = "Display";
        s.section = "Presets";
        s.label = "Balanced";
        s.help = "The window's shape with the HUD at the screen's edges, twice the resolution, sharper textures, 60 pictures a second. Texture filtering changes at the next start.";
        s.type = Type::Action;
        s.button = "Apply";
        s.onChange = [](int) { applyPreset(kBalanced); };
        add(s);

        s = {};
        s.key = "display.window";
        s.page = "Display";
        s.section = "Screen";
        s.label = "Window mode";
        s.help = "Full screen covers the monitor the window is on, at the desktop's resolution. Alt+Enter switches too.";
        s.type = Type::Choice;
        s.choices = {{"Windowed", 0}, {"Full screen", 1}};
        s.defaultValue = 0;
        s.env = "LCS_FULLSCREEN";
        add(s);

        s = {};
        s.key = "display.aspect";
        s.page = "Display";
        s.section = "Screen";
        s.label = "Aspect ratio";
        s.help = "Wider shapes show more of the city at the sides.";
        s.type = Type::Choice;
        s.choices = {{"4:3 (original)", 43}, {"16:10", 1610}, {"16:9", 169}, {"21:9", 219}, {"32:9", 329}, {"Match window", 0}};
        s.defaultValue = 43;
        s.env = "LCS_ASPECT";
        add(s);

        s = {};
        s.key = "display.hud";
        s.page = "Display";
        s.section = "Screen";
        s.label = "HUD";
        s.help = "In a wider picture: at 4:3 in the middle, each part at the screen's edge it is near, or stretched with the picture.";
        s.type = Type::Choice;
        s.choices = {{"Keep 4:3", 0}, {"Screen edges", 2}, {"Stretch", 1}};
        s.defaultValue = 0;
        s.env = "LCS_HUD";
        add(s);

        s = {};
        s.key = "display.cutscene_bars";
        s.page = "Display";
        s.section = "Screen";
        s.label = "Cutscene black bars";
        s.help = "The bars above and below cutscenes. Off shows the whole picture.";
        s.type = Type::Toggle;
        s.defaultValue = 1;
        s.env = "LCS_CUTSCENE_BARS";
        s.locked = barsLocked;
        s.lockedValue = 1;
        s.lockedNote = "Always on at 4:3: choose a wider picture to change it.";
        add(s);

        s = {};
        s.key = "display.fps";
        s.page = "Display";
        s.section = "Frame rate";
        s.label = "Frame rate";
        s.help = "The PS2 draws 30 pictures a second. 60 is smoother and needs about twice the computing power; the PC runs hotter.";
        s.type = Type::Choice;
        s.choices = {{"30 (original)", 30}, {"60", 60}};
        s.defaultValue = 30;
        s.env = "LCS_FPS";
        add(s);

        s = {};
        s.key = "display.vsync";
        s.page = "Display";
        s.section = "Frame rate";
        s.label = "Vertical sync";
        s.help = "Off: each frame is shown as soon as it is ready. On: frames wait for the monitor's refresh. Allow tearing: the least delay.";
        s.type = Type::Choice;
        s.choices = {{"Off", 0}, {"On", 1}, {"Off, allow tearing", 2}};
        s.defaultValue = 0;
        s.env = "LCS_VSYNC";
        add(s);

        s = {};
        s.key = "display.fps_counter";
        s.page = "Display";
        s.section = "Frame rate";
        s.label = "Show frame rate";
        s.help = "The game's pictures a second, in a corner of the screen (F3 shows more).";
        s.type = Type::Choice;
        s.choices = {{"Off", 0}, {"Top left", 1}, {"Top right", 2}, {"Bottom left", 3}, {"Bottom right", 4}};
        s.defaultValue = 0;
        add(s);

        s = {};
        s.key = "display.scale";
        s.page = "Graphics";
        s.section = "Image quality";
        s.label = "Internal resolution";
        s.help = "Draws the game at a multiple of the PS2's 640x448, or at the window's own size. More than the window shows only smooths edges. 8x needs a strong graphics card.";
        s.type = Type::Choice;
        s.choices = {{"1x (original)", 1}, {"2x", 2}, {"3x", 3}, {"4x", 4}, {"6x", 6}, {"8x", 8}, {"Match window", 0}};
        s.defaultValue = 1;
        s.env = "PS2X_HW_SCALE";
        add(s);

        s = {};
        s.key = "display.msaa";
        s.page = "Graphics";
        s.section = "Image quality";
        s.label = "Anti-aliasing (MSAA)";
        s.help = "Smooths the edges of buildings, cars and people.";
        s.type = Type::Choice;
        s.choices = {{"Off (original)", 1}, {"2x", 2}, {"4x", 4}, {"8x", 8}};
        s.defaultValue = 1;
        s.apply = Apply::Restart;
        s.env = "PS2X_HW_MSAA";
        add(s);

        s = {};
        s.key = "display.aniso";
        s.page = "Graphics";
        s.section = "Image quality";
        s.label = "Texture filtering";
        s.help = "Keeps roads and walls sharp into the distance.";
        s.type = Type::Choice;
        s.choices = {{"Bilinear (original)", 0}, {"Anisotropic 2x", 2}, {"Anisotropic 4x", 4}, {"Anisotropic 8x", 8}, {"Anisotropic 16x", 16}};
        s.defaultValue = 0;
        s.apply = Apply::Restart;
        s.env = "PS2X_HW_ANISO";
        add(s);

        s = {};
        s.key = "display.direct_drawing";
        s.page = "Graphics";
        s.section = "Renderer";
        s.label = "Direct drawing";
        s.help = "The graphics card draws the city, cars and people itself: less work and heat. Off: the PS2's way, the same picture.";
        s.type = Type::Toggle;
        s.defaultValue = 1;
        s.env = "PS2X_HLE";
        add(s);

        if (!gpus.empty())
        {
            s = {};
            s.key = "display.gpu";
            s.page = "Graphics";
            s.section = "Renderer";
            s.label = "Graphics card";
            s.help = "The graphics card the game draws with. The first is the fastest, and the default.";
            s.type = Type::Choice;
            s.choices = gpus;
            s.defaultValue = gpus[0].value;
            s.apply = Apply::Restart;
            s.env = "LCS_GPU";
            add(s);
        }

        s = {};
        s.key = "audio.volume";
        s.page = "Audio";
        s.section = "Volume";
        s.label = "Master volume";
        s.help = "Everything the game plays, movies included.";
        s.type = Type::Integer;
        s.min = 0;
        s.max = 100;
        s.format = "%d%%";
        s.defaultValue = 100;
        add(s);

        // the game's own levels (game/lcs_volume.cpp); until one is set here, a save's own stands
        const char *levels[2][3] = {
            {"audio.music_volume", "Radio volume",
             "The radio stations and other music. The same as Radio Volume in the game's pause menu: a change in either shows in both."},
            {"audio.sfx_volume", "Sound effects volume",
             "Everything but the music: vehicles, weapons, people. The same as SFX Volume in the game's pause menu: a change in either "
             "shows in both."}};
        for (const auto &l : levels)
        {
            s = {};
            s.key = l[0];
            s.page = "Audio";
            s.section = "Volume";
            s.label = l[1];
            s.help = l[2];
            s.type = Type::Integer;
            s.min = 0;
            s.max = 100;
            s.format = "%d%%";
            s.defaultValue = 63; // 80 of the game's 127, five of its menu's eight bars
            s.setMark = std::string(l[0]) + ".set";
            add(s);
        }

        s = {};
        s.key = "audio.movie_volume";
        s.page = "Audio";
        s.section = "Volume";
        s.label = "Movie volume";
        s.help = "The logos and the intro at start-up, on top of the master volume.";
        s.type = Type::Integer;
        s.min = 0;
        s.max = 100;
        s.format = "%d%%";
        s.defaultValue = 100;
        add(s);

        s = {};
        s.key = "audio.output";
        s.page = "Audio";
        s.section = "Output";
        s.label = "Speakers";
        s.help = "Mono plays left and right together; Swapped exchanges them.";
        s.type = Type::Choice;
        s.choices = {{"Stereo", 0}, {"Mono", 1}, {"Stereo, swapped", 2}};
        s.defaultValue = 0;
        add(s);

        s = {};
        s.key = "game.skip_movies";
        s.page = "Game";
        s.section = "Start-up";
        s.label = "Skip intro movies";
        s.help = "The logos at start-up.";
        s.type = Type::Toggle;
        s.defaultValue = 0;
        s.env = "LCS_SKIP_MOVIES";
        add(s);

        s = {};
        s.key = "game.background";
        s.page = "Game";
        s.section = "Window";
        s.label = "In the background";
        s.help = "What the game does while another window is in front.";
        s.type = Type::Choice;
        s.choices = {{"Keep running", 0}, {"Mute", 1}, {"Pause", 2}};
        s.defaultValue = 0;
        add(s);

        addControls();

        s = {};
        s.key = "advanced.perf_overlay";
        s.page = "Advanced";
        s.section = "Diagnostics";
        s.label = "Performance overlay";
        s.help = "Frame times and counters in the corner (F3 toggles it too).";
        s.type = Type::Toggle;
        s.env = "LCS_PERF_OVERLAY";
        add(s);

        s = {};
        s.key = "advanced.reset_all";
        s.page = "Advanced";
        s.section = "Reset";
        s.label = "Reset all settings";
        s.help = "Every setting on every page back to its default. The disc's path is kept.";
        s.type = Type::Action;
        s.button = "Reset everything";
        s.confirm = true;
        s.onChange = [](int) {
            for (const Spec &each : all())
                if (each.type != Type::Action)
                    set(each.key, each.defaultValue);
        };
        add(s);
    }

    // Keys the menu key may not take: the menu's own (Escape, Enter, arrows, Q / E, Backspace, Space), the modifiers and
    // the mouse.
    static bool menuKeyAllowed(int key)
    {
        static constexpr int kTaken[] = {KEY_ESCAPE, KEY_ENTER, KEY_KP_ENTER, KEY_BACKSPACE, KEY_SPACE, KEY_Q, KEY_E};
        if (std::find(std::begin(kTaken), std::end(kTaken), key) != std::end(kTaken) || (key >= KEY_RIGHT && key <= KEY_UP) ||
            key >= KEY_LEFT_SHIFT)
            return false;
        return std::string(keyName(key)) != "?";
    }

    int bindableKey(const Spec &s, int key)
    {
        if (!s.optional)
            return menuKeyAllowed(key) ? key : 0;
        switch (key)
        {
        case KEY_RIGHT_SHIFT: return KEY_LEFT_SHIFT;
        case KEY_RIGHT_CONTROL: return KEY_LEFT_CONTROL;
        case KEY_RIGHT_ALT: return KEY_LEFT_ALT;
        case KEY_KP_ENTER: return KEY_ENTER;
        default: return key == KEY_ESCAPE || std::string(keyName(key)) == "?" ? 0 : key;
        }
    }

    bool bindKey(const Spec &s, int key, std::string &refusal)
    {
        refusal.clear();
        if (key != 0 && !s.group.empty())
            for (const Spec &o : all())
                if (&o != &s && o.type == Type::Key && !o.group.empty() && (o.group == s.group || !o.optional || !s.optional) &&
                    value(o.key) == key)
                {
                    if (!o.optional || !s.optional) // a menu key never takes a control's key, nor gives its own
                    {
                        refusal = std::string(keyName(key)) + " is already \"" + o.label + "\" (" + o.page + ").";
                        return false;
                    }
                    set(o.key, 0);
                }
        return set(s.key, key);
    }

    std::string helpText(const Spec &s)
    {
        std::string text = s.help;
        if (s.apply == Apply::Restart)
            text += " Applies the next time the game starts.";
        if (overridden(s.key))
            text += " Locked: the environment variable " + s.env + " sets it; start without it to change it here.";
        else if (s.locked && s.locked())
            text += " " + s.lockedNote;
        if (s.type == Type::Key && s.optional)
            text += " Click, then press a key or mouse button or turn the wheel (Esc: cancel). Right-click: clear.";
        return text;
    }

    std::vector<std::string> sections(const std::string &page)
    {
        std::vector<std::string> out;
        for (const Spec &s : all())
            if (s.page == page && !s.hidden && std::find(out.begin(), out.end(), s.section) == out.end())
                out.push_back(s.section);
        return out;
    }

    void resetPage(const std::string &page)
    {
        for (const Spec &s : all())
            if (s.page == page && s.type != Type::Action)
                set(s.key, s.defaultValue);
    }
}
