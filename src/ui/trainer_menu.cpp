// See trainer_menu.h. Drawn straight into Dear ImGui's foreground list; a page's rows are made anew every frame, so they
// always show what is true now.
#include "ui/trainer_menu.h"

#include "game/lcs_input.h"
#include "game/lcs_trainer.h"
#include "platform/platform.h"
#include "runtime/ps2_control.h"
#include "settings/settings.h"
#include "ui/settings_menu.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace ui
{
    namespace
    {
        namespace tr = lcs::trainer;

        enum Page
        {
            Main,
            Player,
            Weapons,
            WeaponList,
            Vehicles,
            VehicleList,
            Teleport,
            Camera,
            World,
            Missions,
            StoryList,
            JobList,
        };
        const char *const kTitles[] = {"Trainer", "Player", "Weapons", "Give weapon", "Vehicles", "Spawn vehicle",
                                       "Teleport", "Camera", "World", "Missions", "Story", "Side jobs"};

        enum class Kind
        {
            Action,
            On,
            Off,
            Choice,
            Page,
        };
        struct Row
        {
            std::string label;
            Kind kind = Kind::Action;
            std::string value{}; // Choice
            std::string help{};
            std::function<void()> select{};
            std::function<void(int)> change{}; // -1 / +1
            bool enabled = true;
        };
        struct Level
        {
            Page page;
            int selected = 0, top = 0;
        };

        bool g_open = false, g_releaseWait = false, g_chordWasDown = false, g_cameraChordWasDown = false;
        std::vector<Level> g_levels{{Main}};
        int g_wanted = 3, g_moneyIndex = 1, g_loadout = 0, g_hour = 12, g_weather = 0;
        constexpr int kMoney[] = {1000, 10000, 100000, 1000000};

        struct Area // where the last frame drew the panel, for the mouse
        {
            float x = 0, w = 0, y = 0, rowH = 0, headTop = 0, headBottom = 0, bottom = 0;
            int top = 0, count = 0;
        } g_area;

        int wrap(int v, int n) { return ((v % n) + n) % n; }

        // ---- Pages ----------------------------------------------------------------------------------------------------
        Row pageRow(const char *label, Page page, const char *help)
        {
            return {label, Kind::Page, {}, help, [page] { g_levels.push_back({page}); }};
        }
        Row toggleRow(const char *label, tr::Toggle t, const char *help)
        {
            const auto flip = [t] { tr::setToggle(t, !tr::toggle(t)); };
            return {label, tr::toggle(t) ? Kind::On : Kind::Off, {}, help, flip, [flip](int) { flip(); }};
        }
        Row actionRow(const std::string &label, std::function<void()> run, const std::string &help, bool enabled = true)
        {
            return {label, Kind::Action, {}, help, std::move(run), {}, enabled};
        }
        Row choiceRow(const char *label, std::string value, std::function<void(int)> change, std::function<void()> apply, const char *help)
        {
            return {label, Kind::Choice, std::move(value), help, std::move(apply), std::move(change)};
        }
        std::string money(int v)
        {
            std::string s = std::to_string(v);
            for (int k = static_cast<int>(s.size()) - 3; k > 0; k -= 3)
                s.insert(static_cast<size_t>(k), ",");
            return "$" + s;
        }

        std::vector<Row> buildPage(Page page)
        {
            const char *const saved = "It stays in a save made afterwards.";
            std::vector<Row> rows;
            switch (page)
            {
            case Main:
                rows.push_back(pageRow("Player", Player, "God mode, health, wanted level, money."));
                rows.push_back(pageRow("Weapons", Weapons, "Every weapon, sets of them, unlimited ammunition."));
                rows.push_back(pageRow("Vehicles", Vehicles, "Spawn one; repair, turn over, paint or boost yours."));
                rows.push_back(pageRow("Teleport", Teleport, "The city's districts, and a position of your own."));
                rows.push_back(pageRow("Missions", Missions, "Start a story mission or a side job."));
                rows.push_back(pageRow("Camera", Camera, "Fly around freely, and at what speed."));
                rows.push_back(pageRow("World", World, "Time of day, weather, game speed, HUD."));
                break;
            case Player:
                rows.push_back(toggleRow("God mode", tr::GodMode, "No damage, no drowning; health stays full."));
                rows.push_back(actionRow("Heal", tr::heal, "Health and armour to full."));
                rows.push_back(toggleRow("Never wanted", tr::NeverWanted, "The police forget you as soon as they notice you."));
                rows.push_back(choiceRow("Wanted level", g_wanted ? std::string(g_wanted, '*') : "none",
                                         [](int d) { g_wanted = std::clamp(g_wanted + d, 0, 6); }, [] { tr::setWanted(g_wanted); },
                                         "Left / Right: how many stars. Enter: set it."));
                rows.push_back(choiceRow("Add money", money(kMoney[g_moneyIndex]),
                                         [](int d) { g_moneyIndex = wrap(g_moneyIndex + d, static_cast<int>(std::size(kMoney))); },
                                         [] { tr::addMoney(kMoney[g_moneyIndex]); },
                                         "Left / Right: how much. Enter: add it. It stays in a save made afterwards."));
                rows.push_back(toggleRow("Infinite sprint", tr::InfiniteSprint, "Run as long as you like."));
                rows.push_back(toggleRow("Police ignore you", tr::PoliceIgnore, "The police leave you alone, whatever you do."));
                rows.push_back(toggleRow("Everyone ignores you", tr::EveryoneIgnores, "Nobody reacts to you."));
                rows.push_back(toggleRow("Cockroach-man", tr::CockroachMan, "Toni wakes up as something else. Only the looks change; a save knows nothing of it."));
                break;
            case Weapons:
            {
                rows.push_back(pageRow("Give weapon", WeaponList, "With ammunition. Weapons stay in a save made afterwards."));
                const std::vector<tr::Entry> sets = tr::loadouts();
                g_loadout = std::clamp(g_loadout, 0, static_cast<int>(sets.size()) - 1);
                rows.push_back(choiceRow("Give a set", sets[static_cast<size_t>(g_loadout)].name,
                                         [n = static_cast<int>(sets.size())](int d) { g_loadout = wrap(g_loadout + d, n); },
                                         [] { tr::giveLoadout(g_loadout); },
                                         "Street: bat, molotovs, pistol, shotgun, Micro SMG. Military: machete, grenades, Python, combat "
                                         "shotgun, MP5, M4, sniper rifle, rocket launcher. Heavy: chainsaw, grenades, Python, stubby "
                                         "shotgun, MP5, AK, laser sniper rifle, minigun."));
                rows.push_back(toggleRow("Unlimited ammo", tr::UnlimitedAmmo,
                                         "What you carry never runs out. The ammunition stays in a save made afterwards."));
                rows.push_back(toggleRow("No reload", tr::NoReload, "Fire without stopping to reload."));
                rows.push_back(toggleRow("Fast reload", tr::FastReload, "The game's own quick reload."));
                rows.push_back(actionRow("Remove all weapons", tr::removeWeapons, "Empty hands. " + std::string(saved)));
                break;
            }
            case WeaponList:
                for (const tr::Entry &e : tr::weapons())
                    rows.push_back(actionRow(e.name, [id = e.id] { tr::giveWeapon(id); }, "Enter: take it, with ammunition."));
                break;
            case Vehicles:
            {
                const bool in = tr::inVehicle();
                const auto mine = [in](const char *help) { return std::string(in ? help : "Get in a vehicle first."); };
                rows.push_back(pageRow("Spawn vehicle", VehicleList, "Cars, bikes, boats and aircraft."));
                rows.push_back(toggleRow("Get in spawned vehicles", tr::WarpIntoSpawned, "Off: it appears ahead of you."));
                rows.push_back(toggleRow("Vehicle invincible", tr::VehicleInvincible, "The one you drive takes no damage."));
                rows.push_back(actionRow("Repair", tr::repairVehicle, mine("The engine to full, a fire out. Dents stay."), in));
                rows.push_back(actionRow("Turn upright", tr::flipVehicle, mine("Back on its wheels, facing the same way."), in));
                rows.push_back(actionRow("Boost", tr::boostVehicle, mine("A push forward."), in));
                rows.push_back(actionRow("Random paint", tr::paintVehicle, mine("New colours."), in));
                break;
            }
            case VehicleList:
                for (const tr::Entry &e : tr::vehicles())
                    rows.push_back(actionRow(e.name, [id = e.id] { tr::spawnVehicle(id); },
                                             tr::indoors()                     ? "Go outdoors first."
                                             : tr::toggle(tr::WarpIntoSpawned) ? "Enter: spawn it and get in."
                                                                               : "Enter: spawn it ahead of you.",
                                             !tr::indoors()));
                break;
            case Teleport:
                rows.push_back(actionRow("Save position", tr::savePosition, "Remembers where you are until you close the game.", !tr::indoors()));
                rows.push_back(actionRow("Return to saved position", tr::returnToSaved,
                                         tr::hasSavedPosition() ? "Back to the position you saved." : "Save a position first.",
                                         tr::hasSavedPosition()));
                for (const tr::Entry &e : tr::places())
                    rows.push_back(actionRow(e.name, [id = e.id] { tr::teleport(id); }, "Enter: go there, with the vehicle you drive."));
                break;
            case Missions:
                rows.push_back(pageRow("Story missions", StoryList, "All of them, in the story's order."));
                rows.push_back(pageRow("Side jobs", JobList, "Taxi, ambulance, races and more, with the vehicle they need."));
                break;
            case StoryList:
            case JobList:
            {
                const bool running = tr::missionRunning();
                for (const tr::Entry &e : tr::missions(page == StoryList))
                    rows.push_back(actionRow(e.name, [id = e.id] { tr::launchMission(id); g_open = false; g_releaseWait = true; },
                                             running ? "A mission is running: finish or fail it first."
                                                     : "Enter: start it at its marker. Played out of order it can upset the story: "
                                                       "save to another slot, or not at all.",
                                             !running));
                break;
            }
            case Camera:
            {
                static constexpr int kSpeeds[] = {5, 10, 20, 40, 80};
                const bool on = tr::toggle(tr::FreeCamera);
                const std::string key = platform::keyName(settings::value("controls.freecam_key"));
                rows.push_back(toggleRow("Free camera", tr::FreeCamera, ""));
                rows.back().help = key + " or Back + LB turns it on and off at any time. Toni stands still.\n"
                                         "W A S D fly, E / Q up / down, mouse looks, Shift fast, Ctrl slow, X / Z zoom.\n"
                                         "Gamepad: sticks fly and look, RT / LT up / down, A fast, B slow, D-pad up / down zoom.";
                if (!on) // and the menu out of the way
                    rows.back().select = [] { tr::setToggle(tr::FreeCamera, true); g_open = false; g_releaseWait = true; };
                int at = 0;
                while (at + 1 < static_cast<int>(std::size(kSpeeds)) && kSpeeds[at] < tr::freeCameraSpeed())
                    ++at;
                rows.push_back(choiceRow("Flying speed", std::to_string(kSpeeds[at]) + " m/s",
                                         [at](int d) { tr::setFreeCameraSpeed(kSpeeds[std::clamp(at + d, 0, static_cast<int>(std::size(kSpeeds)) - 1)]); },
                                         [] { tr::setFreeCameraSpeed(20); }, "Left / Right: slower or faster. Enter: 20 m/s."));
                rows.push_back(actionRow("Bring Toni here", tr::teleportToCamera,
                                         !on              ? "Turn the free camera on first."
                                         : tr::indoors() ? "Go outdoors first."
                                                         : "To the ground below the camera, with the vehicle he drives (over water: into it). The free camera ends.",
                                         on && !tr::indoors()));
                rows.push_back(toggleRow("Hide HUD", tr::HideHud, "No radar, money, weapon or stars: for clean pictures."));
                break;
            }
            case World:
            {
                char hour[16], speed[16];
                std::snprintf(hour, sizeof(hour), "%02d:00", g_hour);
                std::snprintf(speed, sizeof(speed), "%d%%", tr::gameSpeed());
                rows.push_back(choiceRow("Time of day", hour, [](int d) { g_hour = wrap(g_hour + d, 24); tr::setTime(g_hour); },
                                         [] { tr::setTime(g_hour); }, "Left / Right: an hour back or on."));
                rows.push_back(toggleRow("Freeze time", tr::FreezeTime, "The clock stands still."));
                const std::vector<tr::Entry> weathers = tr::weathers();
                const auto set = [] { tr::setWeather(tr::weathers()[static_cast<size_t>(g_weather)].id); };
                rows.push_back(choiceRow("Weather", weathers[static_cast<size_t>(g_weather)].name,
                                         [set, n = static_cast<int>(weathers.size())](int d) { g_weather = wrap(g_weather + d, n); set(); },
                                         set, "Left / Right: change it now."));
                rows.push_back(choiceRow("Game speed", speed,
                                         [](int d) { tr::setGameSpeed(std::clamp(tr::gameSpeed() + d * 25, 25, 200)); },
                                         [] { tr::setGameSpeed(100); }, "Left / Right: slower or faster. Enter: normal."));
                rows.push_back(toggleRow("Hide HUD", tr::HideHud, "No radar, money, weapon or stars."));
                break;
            }
            }
            if (rows.empty())
                rows.push_back(actionRow("(not loaded yet)", {}, "", false));
            if (!tr::ready())
                for (Row &r : rows)
                    if (r.kind != Kind::Page)
                        r.enabled = false, r.help = "Available once you are in the game.";
            return rows;
        }

        // ---- Input ------------------------------------------------------------------------------------------------------
        bool pressed(std::initializer_list<ImGuiKey> keys, bool repeat)
        {
            return std::any_of(keys.begin(), keys.end(), [repeat](ImGuiKey k) { return ImGui::IsKeyPressed(k, repeat); });
        }
        bool anythingHeld()
        {
            for (int k = 1; k < platform::KEY_COUNT; ++k)
                if (platform::keyDown(k))
                    return true;
            for (int b = 0; b < platform::GAMEPAD_BUTTON_COUNT; ++b)
                if (lcs::input::gamepadDown(b))
                    return true;
            return ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right);
        }
        void close()
        {
            g_open = false;
            g_releaseWait = true; // or the game would see the keys that closed it
        }

        void handleInput()
        {
            Level &level = g_levels.back();
            std::vector<Row> rows = buildPage(level.page);
            const int n = static_cast<int>(rows.size());
            level.selected = std::clamp(level.selected, 0, n - 1);
            const ImGuiIO &io = ImGui::GetIO();
            bool select = !io.KeyAlt && pressed({ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Keypad5, ImGuiKey_GamepadFaceDown}, false);
            bool back = pressed({ImGuiKey_Backspace, ImGuiKey_Escape, ImGuiKey_Keypad0, ImGuiKey_GamepadFaceRight}, false);
            int change = pressed({ImGuiKey_RightArrow, ImGuiKey_Keypad6, ImGuiKey_GamepadDpadRight}, true) -
                         pressed({ImGuiKey_LeftArrow, ImGuiKey_Keypad4, ImGuiKey_GamepadDpadLeft}, true);
            if (pressed({ImGuiKey_UpArrow, ImGuiKey_Keypad8, ImGuiKey_GamepadDpadUp}, true))
                level.selected = wrap(level.selected - 1, n);
            if (pressed({ImGuiKey_DownArrow, ImGuiKey_Keypad2, ImGuiKey_GamepadDpadDown}, true))
                level.selected = wrap(level.selected + 1, n);

            // the mouse: over a row selects it, a click is Enter (on a value's halves: Left / Right), the wheel scrolls, the
            // right button or the path line goes back
            const Area &a = g_area;
            const ImVec2 m = io.MousePos;
            const bool over = a.count > 0 && m.x >= a.x && m.x < a.x + a.w;
            const bool click = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            if (over && m.y >= a.y && m.y < a.y + a.rowH * static_cast<float>(a.count))
            {
                const int row = std::min(a.top + static_cast<int>((m.y - a.y) / a.rowH), n - 1);
                if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f || io.MouseWheel != 0.0f || click)
                    level.selected = row;
                if (click && rows[static_cast<size_t>(row)].kind == Kind::Choice && m.x > a.x + a.w * 0.5f)
                    change = m.x > a.x + a.w * 0.8f ? 1 : -1;
                else if (click)
                    select = true;
            }
            else if (over && click && m.y >= a.headTop && m.y < a.headBottom)
                back = true;
            if (over && io.MouseWheel != 0.0f && m.y < a.bottom)
            {
                const int step = io.MouseWheel > 0.0f ? -1 : 1;
                level.top = std::clamp(level.top + step, 0, std::max(0, n - a.count));
                level.selected = std::clamp(level.selected + step, level.top, level.top + std::max(0, a.count - 1));
                level.selected = std::min(level.selected, n - 1);
            }
            back = back || ImGui::IsMouseClicked(ImGuiMouseButton_Right);

            const Row &r = rows[static_cast<size_t>(level.selected)]; // `level` is not used after an action: it may add one
            if (back)
                g_levels.size() > 1 ? g_levels.pop_back() : close();
            else if (r.enabled && r.change && change)
                r.change(change);
            else if (r.enabled && r.select && select)
                r.select();
        }

        // ---- Drawing ----------------------------------------------------------------------------------------------------
        ImU32 rgba(int r, int g, int b, float a = 1.0f) { return IM_COL32(r, g, b, static_cast<int>(a * 255.0f)); }
        ImVec2 sizeOf(float size, const std::string &s, float width = 0.0f)
        {
            return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, width, s.c_str());
        }
        void text(ImDrawList *dl, float size, float x, float y, ImU32 colour, const std::string &s)
        {
            dl->AddText(ImGui::GetFont(), size, ImVec2(x, y), colour, s.c_str());
        }

        void drawNotices(const ImGuiViewport *vp, float s)
        {
            const std::vector<tr::Notice> list = tr::notices(4.0);
            const double now = tr::now();
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            const float size = 17.0f * s, pad = 8.0f * s;
            float y = vp->Pos.y + vp->Size.y * 0.68f; // above the game's own district and vehicle names
            for (size_t k = list.size(), shown = 0; k-- > 0 && shown < 4; ++shown)
            {
                const float age = static_cast<float>(now - list[k].time);
                const float a = std::clamp((4.0f - age) * 2.0f, 0.0f, 1.0f);
                const float maxW = vp->Size.x * 0.45f;
                const ImVec2 t = sizeOf(size, list[k].text, maxW);
                const float w = t.x + pad * 2.0f, h = t.y + pad * 1.5f, x = vp->Pos.x + vp->Size.x - 24.0f * s - w;
                dl->AddRectFilled(ImVec2(x, y - h), ImVec2(x + w, y), rgba(12, 14, 18, 0.85f * a));
                dl->AddRectFilled(ImVec2(x - 4.0f * s, y - h), ImVec2(x, y), rgba(232, 160, 48, a));
                dl->AddText(ImGui::GetFont(), size, ImVec2(x + pad, y - h + pad * 0.75f), rgba(255, 255, 255, a), list[k].text.c_str(), nullptr, maxW);
                y -= h + 6.0f * s;
            }
        }

        void drawPanel(const ImGuiViewport *vp, float s, const std::vector<Row> &rows, Level &level)
        {
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            const float w = 390.0f * s, x = vp->Pos.x + 30.0f * s, pad = 14.0f * s;
            float y = vp->Pos.y + 30.0f * s;
            const ImU32 amber = rgba(232, 160, 48), dark = rgba(12, 14, 18, 0.92f);
            const int n = static_cast<int>(rows.size());

            // the page's name with a mark to go back, and the place in the list
            const float headH = 50.0f * s, titleSize = 26.0f * s, small = 15.0f * s;
            dl->AddRectFilledMultiColor(ImVec2(x, y), ImVec2(x + w, y + headH), rgba(38, 52, 66), rgba(20, 26, 34), rgba(20, 26, 34), rgba(38, 52, 66));
            dl->AddRectFilled(ImVec2(x, y + headH - 3.0f * s), ImVec2(x + w, y + headH), amber);
            text(dl, titleSize, x + pad, y + (headH - titleSize) * 0.5f - s, rgba(255, 255, 255),
                 (g_levels.size() > 1 ? "<  " : "") + std::string(kTitles[level.page]));
            char count[32];
            std::snprintf(count, sizeof(count), "%d / %d", level.selected + 1, n);
            text(dl, small, x + w - pad - sizeOf(small, count).x, y + (headH - small) * 0.5f, rgba(200, 205, 210), count);
            g_area.headTop = y;
            y += headH;
            g_area.headBottom = y;

            const float rowH = 31.0f * s, rowSize = 18.0f * s, wrapW = w - 2.0f * pad;
            const std::string &help = rows[static_cast<size_t>(level.selected)].help;
            const std::string keys = "Arrows, Enter, Backspace  |  Mouse  |  D-pad, A, B";
            const float helpH = (help.empty() ? 0.0f : sizeOf(small, help, wrapW).y + 8.0f * s) + 13.0f * s + 14.0f * s;
            const int visible = std::clamp(static_cast<int>((vp->Pos.y + vp->Size.y - y - std::max(helpH, 90.0f * s) - 20.0f * s) / rowH), 4, 14);
            level.top = std::clamp(level.top, std::max(0, level.selected - visible + 1), level.selected);
            level.top = std::clamp(level.top, 0, std::max(0, n - visible));
            const int end = std::min(n, level.top + visible);
            g_area.x = x, g_area.w = w, g_area.y = y, g_area.rowH = rowH, g_area.top = level.top, g_area.count = end - level.top;
            for (int i = level.top; i < end; ++i, y += rowH)
            {
                const Row &r = rows[static_cast<size_t>(i)];
                const bool sel = i == level.selected;
                dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + rowH), sel ? rgba(232, 160, 48, 0.95f) : rgba(12, 14, 18, 0.8f));
                const ImU32 colour = !r.enabled ? (sel ? rgba(95, 70, 30) : rgba(120, 124, 130)) : sel ? rgba(15, 15, 15) : rgba(240, 240, 240);
                const float ty = y + (rowH - rowSize) * 0.5f;
                text(dl, rowSize, x + pad, ty, colour, r.label);
                std::string value;
                ImU32 vc = colour;
                switch (r.kind)
                {
                case Kind::On: value = "ON", vc = sel ? rgba(0, 85, 30) : rgba(90, 210, 120); break;
                case Kind::Off: value = "OFF", vc = sel ? rgba(110, 30, 10) : rgba(160, 165, 170); break;
                case Kind::Choice: value = "<  " + r.value + "  >"; break;
                case Kind::Page: value = ">"; break;
                case Kind::Action: break;
                }
                if (!value.empty())
                    text(dl, rowSize, x + w - pad - sizeOf(rowSize, value).x, ty, vc, value);
            }
            if (n > visible) // where in the list
            {
                const float h = rowH * static_cast<float>(end - level.top), at = g_area.y;
                dl->AddRectFilled(ImVec2(x + w, at), ImVec2(x + w + 5.0f * s, at + h), rgba(12, 14, 18, 0.8f));
                dl->AddRectFilled(ImVec2(x + w, at + h * static_cast<float>(level.top) / static_cast<float>(n)),
                                  ImVec2(x + w + 5.0f * s, at + h * static_cast<float>(end) / static_cast<float>(n)), amber);
            }
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + helpH), dark);
            if (!help.empty())
                dl->AddText(ImGui::GetFont(), small, ImVec2(x + pad, y + 7.0f * s), rgba(225, 225, 225), help.c_str(), nullptr, wrapW);
            text(dl, 12.0f * s, x + pad, y + helpH - 12.0f * s - 5.0f * s, rgba(150, 155, 160), keys);
            g_area.bottom = y + helpH;
        }
    }

    bool trainerMenuOpen() { return g_open; }
    bool trainerMenuBlocksInput() { return g_open || g_releaseWait; }

    void drawTrainerMenu()
    {
        const bool backHeld = lcs::input::gamepadDown(platform::GAMEPAD_BACK);
        const bool chord = backHeld && lcs::input::gamepadDown(platform::GAMEPAD_RIGHT_SHOULDER);
        const bool chordPressed = chord && !g_chordWasDown;
        g_chordWasDown = chord;
        const int key = settings::value("controls.trainer_key"), cameraKey = settings::value("controls.freecam_key");
        const bool cameraChord = backHeld && lcs::input::gamepadDown(platform::GAMEPAD_LEFT_SHOULDER);
        if (!settingsMenuOpen() && tr::ready() &&
            (platform::keyPressed(cameraKey) || ps2control::keyPressed(cameraKey) || (cameraChord && !g_cameraChordWasDown)))
        {
            tr::setToggle(tr::FreeCamera, !tr::toggle(tr::FreeCamera));
            g_releaseWait = true; // the keys that flew are not Toni's when it ends
        }
        g_cameraChordWasDown = cameraChord;
        if (settingsMenuOpen()) // one menu at a time
        {
            if (g_open)
                close();
        }
        else if (platform::keyPressed(key) || ps2control::keyPressed(key) || chordPressed)
        {
            if (g_open)
                close();
            else
                g_open = true, g_area = {}, g_hour = tr::clockHour();
        }
        else if (g_open)
            handleInput();
        if (g_releaseWait && !anythingHeld())
            g_releaseWait = false;

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        const float s = std::clamp(vp->Size.y / 720.0f, 0.7f, 4.0f);
        drawNotices(vp, s);
        if (!g_open)
            return;
        Level &level = g_levels.back();
        const std::vector<Row> rows = buildPage(level.page);
        level.selected = std::clamp(level.selected, 0, static_cast<int>(rows.size()) - 1);
        drawPanel(vp, s, rows, level);
    }
}
