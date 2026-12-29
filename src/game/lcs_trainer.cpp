// See lcs_trainer.h and docs/TRAINER.md.
#include "game/lcs_trainer.h"
#include "game/lcs_freecam.h"
#include "game/lcs_roach.h"

#include "game/lcs_script.h"
#include "ps2_recompiled_functions.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_control.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <unordered_map>

namespace lcs::trainer
{
    namespace
    {
        using script::Code;
        constexpr uint32_t kRamMask = 0x01FFFFFFu;

        // ---- Addresses (docs/game-internals.md, "The trainer") ----------------------------------------------------
        constexpr uint32_t kScripts = 0x0010A288u;       // runs all scripts, once per game frame (not while paused)
        constexpr uint32_t kWriteSave = 0x002F6A28u;     // collects a save's data in memory and writes it
        constexpr uint32_t kPlayerPed = 0x00408E40u;
        constexpr uint32_t kHours = 0x003D9B74u, kMinutes = 0x003D9B80u;
        constexpr uint32_t kArea = 0x003D8430u;          // 0 outdoors, 1 a safehouse, 2 / 3 rooms of missions
        constexpr uint32_t kTimeScale = 0x003D9CE4u;
        constexpr uint32_t kMissionRunning = 0x003D9C29u;
        constexpr uint32_t kText = 0x003D89B8u;          // -> {entries, count}; an entry: -> UTF-16 text, char key[8]
        constexpr uint32_t kModelInfos = 0x003D8720u;    // -> one pointer per model
        constexpr uint32_t kStreaming = 0x003D0CC8u;     // -> 20 bytes per model, +0xC state (1 = loaded)
        constexpr uint32_t kWeaponInfos = 0x003D9B48u;   // -> +4 -> 0x70 bytes per type, +0x10 clip size
        constexpr uint32_t kInfoNameKey = 0x2Eu;
        // Three things a saved game keeps, held apart from the game's own (Kept): the player's record +0x16C never tired and
        // +0x170 fast reload, the forced weather (int16, -1 none).
        constexpr uint32_t kNeverTired = kPlayerPed + 0x16Cu, kFastReload = kPlayerPed + 0x170u, kForcedWeather = 0x003DA190u;
        constexpr uint32_t kOldWeather = 0x003D9CAAu, kNewWeather = 0x003D9CACu;
        constexpr int kVehicleFirst = 130, kVehicleLast = 216;
        // the player's ped
        constexpr uint32_t kPosition = 0x30u, kState = 0x34Cu, kHealth = 0x4B8u, kVehicle = 0x534u, kInVehicle = 0x538u;
        constexpr uint32_t kWeapons = 0x594u, kWeaponSize = 0x1Cu, kWeaponSlots = 10u; // +0 type, +8 in the clip, +0xC in all
        constexpr uint32_t kDriving = 0x32u, kDying = 0x36u, kDead = 0x37u;
        constexpr uint32_t kCarHealth = 0x268u;
        constexpr uint32_t kModel = 0x58u; // of a ped or vehicle, uint16

        // ---- Script commands ------------------------------------------------------------------------------------------
        enum : uint16_t
        {
            SET_GLOBAL_INT = 0x004,
            SET_CHAR_COORDINATES = 0x0A1,
            CREATE_CAR = 0x0A5,
            GET_CAR_COORDINATES = 0x0AA,
            SET_CAR_COORDINATES = 0x0AB,
            SET_TIME_OF_DAY = 0x0C0,
            ADD_SCORE = 0x10E,
            ALTER_WANTED_LEVEL_NO_DROP = 0x113,
            CLEAR_WANTED_LEVEL = 0x115,
            SET_TIME_SCALE = 0x162,
            DO_FADE = 0x16F,
            GET_CHAR_HEADING = 0x177,
            SET_CHAR_HEADING = 0x178,
            GET_CAR_HEADING = 0x179,
            SET_CAR_HEADING = 0x17A,
            GIVE_WEAPON_TO_CHAR = 0x1B7,
            SET_PLAYER_CONTROL = 0x1B9,
            SET_CURRENT_CHAR_WEAPON = 0x1BE,
            MARK_CAR_AS_NO_LONGER_NEEDED = 0x1C8,
            SET_CAR_DENSITY_MULTIPLIER = 0x1F0,
            SET_POLICE_IGNORE_PLAYER = 0x1FC,
            SET_CHAR_HEALTH = 0x228,
            SET_CAR_HEALTH = 0x229,
            CHANGE_CAR_COLOUR = 0x22E,
            REQUEST_MODEL = 0x24C,
            MARK_MODEL_AS_NO_LONGER_NEEDED = 0x24E,
            SET_CHAR_PROOFS = 0x2B0,
            SET_CAR_PROOFS = 0x2B1,
            RESTORE_CAMERA_JUMPCUT = 0x2F0,
            ADD_ARMOUR_TO_CHAR = 0x364,
            WARP_CHAR_FROM_CAR_TO_COORD = 0x367,
            WARP_CHAR_INTO_CAR = 0x36F,
            OUTDOORS_3B2 = 0x3B2, // the four the game's own way out of a safehouse uses, meaning not known
            OUTDOORS_4FF = 0x4FF,
            OUTDOORS_60D = 0x60D,
            OUTDOORS_613 = 0x613,
            SET_EVERYONE_IGNORE_PLAYER = 0x3C4,
            STORE_CAR_CHAR_IS_IN_NO_SAVE = 0x3C5,
            LOAD_SCENE = 0x3D0,
            SET_UPSIDEDOWN_CAR_NOT_DAMAGED = 0x3F2,
            SET_CAR_CAN_BE_DAMAGED = 0x3FA,
            GET_OFFSET_FROM_CAR_IN_WORLD_COORDS = 0x40C,
            LOAD_AND_LAUNCH_MISSION_INTERNAL = 0x41C,
            REMOVE_ALL_CHAR_WEAPONS = 0x494,
            SET_CAR_FORWARD_SPEED = 0x4BF,
            SET_AREA_VISIBLE = 0x4C0,
            GET_OFFSET_FROM_CHAR_IN_WORLD_COORDS = 0x4C9,
            SET_CHAR_DROWNS_IN_WATER = 0x4DD,
        };
        // the main script's variables
        constexpr int kOnMission = 0x230, kInSafehouse = 0x45C, kOutdoors60D = 0x204, kJobOffer = 0x7DB;

        // locals of our scripts: 0 a new vehicle, 1-3 a position, 4 a heading, 9 the vehicle the player is in
        constexpr int kNew = 0, kX = 1, kY = 2, kZ = 3, kHeading = 4, kCar = 9;
        Code &playersCar(Code &c) { return c.op(STORE_CAR_CHAR_IS_IN_NO_SAVE).toni().local(kCar); }

        // ---- Tables ---------------------------------------------------------------------------------------------------
        struct WeaponDef
        {
            int type, model;
            const char *name; // the game has texts only for those in its shops
            int ammo;
            int model2 = 0;
        };
        constexpr WeaponDef kWeaponDefs[] = {
            {1, 259, "Brass knuckles", 1},      {2, 260, "Screwdriver", 1},       {3, 261, "Golf club", 1},
            {4, 262, "Nightstick", 1},          {5, 263, "Knife", 1},             {6, 264, "Baseball bat", 1},
            {7, 265, "Hammer", 1},              {8, 266, "Meat cleaver", 1},      {9, 267, "Machete", 1},
            {10, 268, "Katana", 1},             {11, 269, "Chainsaw", 1},         {12, 270, "Grenades", 25},
            {13, 270, "Remote grenades", 25, 291}, {14, 271, "Tear gas", 25},     {15, 272, "Molotovs", 25},
            {17, 274, "Pistol", 200},           {18, 275, "Python", 100},         {19, 277, "Shotgun", 100},
            {20, 278, "Combat shotgun", 100},   {21, 279, "Stubby shotgun", 100}, {22, 281, "Tec-9", 500},
            {23, 282, "Micro SMG", 500},        {24, 283, "Mac-10", 500},         {25, 284, "MP5", 500},
            {26, 280, "M4", 500},               {27, 276, "AK", 500},             {28, 285, "Sniper rifle", 50},
            {29, 286, "Laser sniper rifle", 50}, {30, 287, "Rocket launcher", 25}, {31, 288, "Flamethrower", 500},
            {32, 289, "M60", 500},              {33, 290, "Minigun", 1000, 294},  {36, 292, "Camera", 50},
        };
        const WeaponDef *weaponDef(int type)
        {
            for (const WeaponDef &w : kWeaponDefs)
                if (w.type == type)
                    return &w;
            return nullptr;
        }

        struct LoadoutDef
        {
            const char *name;
            std::array<int, 8> types; // 0 ends it
        };
        constexpr LoadoutDef kLoadouts[] = {
            {"Street", {6, 15, 17, 19, 23, 0}},
            {"Military", {9, 12, 18, 20, 25, 26, 28, 30}},
            {"Heavy", {11, 12, 18, 21, 25, 27, 29, 33}},
        };

        struct PlaceDef
        {
            const char *key; // the district's name in the text
            const char *name;
            float x, y, z;   // on a street of it (the game's own path points)
        };
        constexpr PlaceDef kPlaces[] = {
            {"LITTLEI", "Saint Mark's", 1230.8f, -291.5f, 26.5f},      {"CHINA", "Chinatown", 908.3f, -686.3f, 13.9f},
            {"REDLIGH", "Red Light District", 903.3f, -381.3f, 13.9f}, {"TOWERS", "Hepburn Heights", 903.3f, -183.8f, 3.9f},
            {"HARWOOD", "Harwood", 1040.6f, 108.6f, 7.3f},             {"S_VIEW", "Portland View", 1219.6f, -624.6f, 19.3f},
            {"PORT_I", "Trenton", 1203.0f, -884.4f, 13.9f},            {"PORT_W", "Callahan Point", 949.8f, -1080.8f, 12.1f},
            {"PORT_S", "Atlantic Quays", 1256.0f, -1105.6f, 10.8f},    {"PORT_E", "Portland Harbor", 1535.5f, -844.1f, 10.8f},
            {"YAKUSA", "Torrington", 399.5f, -1376.4f, 24.9f},         {"SHOPING", "Bedford Point", -3.1f, -1353.9f, 25.0f},
            {"COM_EAS", "Newport", 412.4f, -736.4f, 25.0f},            {"PARK", "Belleville Park", -20.6f, -698.8f, 25.1f},
            {"UNIVERS", "Liberty Campus", 179.5f, -214.5f, 16.9f},     {"CONSTRU", "Fort Staunton", 441.8f, -232.4f, 20.3f},
            {"STADIUM", "Aspatria", -134.3f, 8.6f, 15.0f},             {"HOSPI_2", "Rockford", 366.6f, 90.4f, 14.4f},
            {"AIRPORT", "Francis Intl. Airport", -697.9f, -332.9f, 17.9f}, {"PROJECT", "Wichita Gardens", -581.1f, -89.1f, 2.8f},
            {"SWANKS", "Cedar Grove", -573.0f, 359.4f, 77.0f},         {"SUB_IND", "Pike Creek", -1104.6f, -92.5f, 45.4f},
            {"BIG_DAM", "Cochrane Dam", -1149.3f, 406.1f, 22.5f},
        };

        constexpr const char *kWeatherNames[] = {"Sunny", "Cloudy", "Rainy", "Foggy", "Extra sunny", "Hurricane", "Extra colours",
                                                 "Snow"};

        // The story's missions, first to last, and where their marker stands (the main script's)
        struct StoryDef
        {
            int first, last;
            float x, y, z;
        };
        constexpr StoryDef kStory[] = {
            {9, 9, 0, 0, 0}, // plays from the bridge, wherever it starts
            {48, 53, 1142.0f, -1103.0f, 10.7f},   {54, 61, 1379.0f, -301.0f, 48.5f},   {63, 70, 908.0f, -414.0f, 14.0f},
            {71, 75, 1199.0f, -344.0f, 24.0f},    {76, 80, 1128.75f, -475.7f, 19.8f},  {81, 81, 262.1f, -486.7f, 26.2f},
            {82, 82, 50.3f, -973.3f, 25.0f},      {83, 83, 309.5f, 93.0f, 14.9f},      {84, 84, 195.3f, -1406.4f, 26.5f},
            {85, 85, 241.7f, -123.4f, 21.2f},     {86, 86, -93.2f, -510.4f, 16.0f},    {87, 91, -111.0f, -330.0f, 15.0f},
            {92, 98, 200.0f, -1517.0f, 25.0f},    {99, 102, 34.0f, -1140.0f, 25.0f},   {103, 103, 1379.0f, -301.0f, 48.5f},
            {104, 106, -1242.5f, -54.5f, 56.5f},  {107, 107, 1379.0f, -301.0f, 48.5f}, {108, 111, -972.0f, -187.0f, 33.0f},
            {112, 112, -1124.0f, 15.0f, 58.0f},   {113, 113, -349.0f, 235.0f, 59.0f},  {114, 117, 310.0f, -1373.0f, 25.0f},
        };

        // Side jobs: the vehicle the main script asks for (0 none), and the place where there is one
        struct JobDef
        {
            int mission;
            const char *key;
            const char *name;
            int vehicle;
            float x = 0, y = 0, z = 0;
        };
        constexpr JobDef kJobs[] = {
            {10, "TAXI_M", "Taxi Driver", 151},
            {11, "AMBUL_M", "Paramedic", 147},
            {12, "COP_M", "Vigilante", 157},
            {14, "FIRE_M", "Firefighter", 138},
            {15, "TRASH1", "Trash Dash", 139},
            {13, "NEDS3", "Karmageddon", 138, -83.9f, -431.8f, 15.3f},
            {21, "NDL1_A", "Noodle Punk", 204, 1038.1f, -665.9f, 15.0f},
            {22, "PIZ1_A", "Well Snacked Pizza", 203},
            {20, "PCJTIT", "GO GO Faggio", 206, 448.6f, -735.4f, 16.2f},
            {23, "TRTIT", "Wong Side Of The Tracks", 210, 1328.6f, -531.2f, 42.7f},
            {42, "TKR2", "Scooter Shooter", 206, 875.7f, -805.6f, 14.9f},
            {43, "TUSHTK", "AWOL Angel", 202, -666.8f, 54.1f, 17.7f},
            {44, "TKR1", "9mm Mayhem", 207, 946.2f, -418.6f, 15.3f},
            {45, "K_TKT", "Scrapyard Challenge", 210, 1162.4f, 0.0f, 1.0f},
            {34, "CARS", "Car Salesman", 0, 1218.6f, -121.7f, 14.0f},
            {35, "BIKE", "Bike Salesman", 0, -89.4f, -477.1f, 15.1f},
            {36, "RAC1", "Low-Rider Rumble", 132, 1225.0f, -840.0f, 15.0f},
            {37, "RAC2", "Deimos Dash", 130, -6.6f, -335.5f, 15.1f},
            {38, "RAC3", "Wi-Cheetah Run", 146, -443.4f, -5.6f, 3.9f},
            {39, "BIK1", "Red Light Racing", 205, 844.0f, -641.7f, 15.0f},
            {40, "BIK2", "Torrington TT", 205, 55.4f, -1593.0f, 25.1f},
            {41, "BIK3", "Gangsta GP", 205, -997.3f, -40.6f, 39.6f},
            {16, "RCBOMB1", "RC Triad Take-Down", 182},
            {17, "BNDRAC0", "Thrashin' RC", 182, 952.7f, -177.1f, 4.5f},
            {18, "BNDRAC1", "Ragin' RC", 182, 83.8f, -598.8f, 25.9f},
            {19, "BNDRAC2", "Chasin' RC", 182, -836.7f, -757.3f, 11.7f},
            {46, "TOUR", "See the Sight Before your Flight", 0, -643.5f, -749.8f, 18.0f},
        };

        // Left out (docs/TRAINER.md; every model was tried): the ferry, the train, the airliner and the Dodo that crosses the
        // sky run on tracks of the game's; the two scenery helicopters fall
        // through the ground; the Dodo on the ground does not move; the RC toys are toys.
        bool offered(int model)
        {
            constexpr int kNot[] = {164, 169, 192, 197, 198, 199, 200, 201, 211, 212};
            return std::find(std::begin(kNot), std::end(kNot), model) == std::end(kNot);
        }
        const char *ownName(int model) // the game has no text for these
        {
            switch (model)
            {
            case 213: return "Hunter";
            case 214: return "Maverick";
            case 215: return "Police Maverick";
            case 216: return "News Maverick";
            default: return nullptr;
            }
        }

        // ---- State ------------------------------------------------------------------------------------------------------
        std::array<std::atomic<bool>, ToggleCount> g_toggles{};
        std::atomic<bool> g_ready{false}, g_inVehicle{false}, g_indoors{false}, g_mission{false}, g_hasSaved{false};
        std::atomic<int> g_speed{100}, g_clock{12}, g_cameraSpeed{20};

        struct Group // steps of one thing: when one fails, the rest is left out
        {
            bool failed = false;
        };
        using Build = std::function<bool(uint8_t *ram, Code &code, std::string &notice)>;
        struct Action
        {
            Build build; // game thread: fills the script; false refuses, the reason in the notice
            std::vector<int> models{}; // loaded before
            int delay = 0;             // game frames to wait first
            std::shared_ptr<Group> group{};
            ps2control::Reply reply{}; // a test's
        };
        std::mutex g_actionsMutex;
        std::deque<Action> g_actions;

        // game thread
        struct Current
        {
            bool active = false, requested = false;
            Action action;
            script::Running running{}; // its script, when that takes more than a frame (some commands end a script's turn)
            std::string notice{};
            uint64_t start = 0, deadline = 0;
        } g_current;
        constexpr uint64_t kLoadFrames = 300;
        uint64_t g_frames = 0;
        uint32_t g_protectedCar = 0;
        int g_frozenHour = 12, g_frozenMinute = 0;
        struct
        {
            float x = 0, y = 0, z = 0;
        } g_saved;

        std::mutex g_namesMutex;
        uint32_t g_namesFrom = 0; // the text the names were read from
        std::vector<Entry> g_vehicleNames, g_placeNames, g_storyNames, g_jobNames;
        std::vector<std::string> g_missionKeys;

        std::mutex g_noticesMutex;
        std::deque<Notice> g_notices;

        std::string fmt(const char *format, ...)
        {
            char buffer[256];
            va_list args;
            va_start(args, format);
            std::vsnprintf(buffer, sizeof(buffer), format, args);
            va_end(args);
            return buffer;
        }
        template <typename T>
        T rd(const uint8_t *ram, uint32_t a)
        {
            T v;
            std::memcpy(&v, ram + (a & kRamMask), sizeof(T));
            return v;
        }
        template <typename T>
        void wr(uint8_t *ram, uint32_t a, T v) { std::memcpy(ram + (a & kRamMask), &v, sizeof(T)); }

        void post(const std::string &text)
        {
            std::lock_guard<std::mutex> lock(g_noticesMutex);
            g_notices.push_back({text, now()});
            while (g_notices.size() > 8)
                g_notices.pop_front();
        }
        void queue(Action a)
        {
            std::lock_guard<std::mutex> lock(g_actionsMutex);
            g_actions.push_back(std::move(a));
        }

        bool driving(const uint8_t *ram, uint32_t ped)
        {
            return ram[(ped + kInVehicle) & kRamMask] && rd<uint32_t>(ram, ped + kVehicle) && rd<uint32_t>(ram, ped + kState) == kDriving;
        }
        bool alive(const uint8_t *ram, uint32_t ped)
        {
            const uint32_t state = rd<uint32_t>(ram, ped + kState);
            return state != kDying && state != kDead && rd<float>(ram, ped + kHealth) >= 1.0f;
        }
        bool modelLoaded(const uint8_t *ram, int model)
        {
            const uint32_t s = rd<uint32_t>(ram, kStreaming);
            return s && ram[(s + 20u * static_cast<uint32_t>(model) + 0xCu) & kRamMask] == 1u;
        }

        // ---- Names ------------------------------------------------------------------------------------------------------
        std::string keyAt(const uint8_t *ram, uint32_t a)
        {
            std::string key;
            for (uint32_t k = 0; k < 8u && ram[(a + k) & kRamMask]; ++k)
                key += static_cast<char>(ram[(a + k) & kRamMask]);
            return key;
        }
        std::string textAt(const uint8_t *ram, uint32_t a) // UTF-8, without ~x~ and the quotes round some titles
        {
            std::string out;
            bool token = false;
            for (int n = 0; n < 64; ++n, a += 2)
            {
                const uint16_t c = rd<uint16_t>(ram, a);
                if (!c)
                    break;
                if (c == '~')
                    token = !token;
                else if (token)
                    continue;
                else if (c < 0x80)
                    out += static_cast<char>(c);
                else if (c < 0x800)
                    (out += static_cast<char>(0xC0 | (c >> 6))) += static_cast<char>(0x80 | (c & 0x3F));
                else
                    ((out += static_cast<char>(0xE0 | (c >> 12))) += static_cast<char>(0x80 | ((c >> 6) & 0x3F))) +=
                        static_cast<char>(0x80 | (c & 0x3F));
            }
            if (out.size() > 2 && out.front() == '\'' && out.back() == '\'')
                out = out.substr(1, out.size() - 2);
            return out;
        }

        void refreshNames(const uint8_t *ram)
        {
            const uint32_t table = rd<uint32_t>(ram, kText), infos = rd<uint32_t>(ram, kModelInfos);
            if (!table || !infos)
                return;
            const uint32_t entries = rd<uint32_t>(ram, table), count = rd<uint32_t>(ram, table + 4);
            if (!entries || !count || count > 20000u || entries == g_namesFrom || g_frames % 30u)
                return;
            std::unordered_map<std::string, std::string> text;
            for (uint32_t i = 0; i < count; ++i)
                text.emplace(keyAt(ram, entries + 12 * i + 4), textAt(ram, rd<uint32_t>(ram, entries + 12 * i)));
            const auto lookup = [&](const std::string &key, const std::string &otherwise) {
                const auto it = text.find(key);
                return it != text.end() && !it->second.empty() ? it->second : otherwise;
            };
            const auto byName = [](const Entry &a, const Entry &b) { return a.name < b.name; };

            std::vector<Entry> vehicles, places, story, jobs;
            for (int id = kVehicleFirst; id <= kVehicleLast; ++id)
                if (const uint32_t info = rd<uint32_t>(ram, infos + 4u * id); info && offered(id))
                {
                    const char *own = ownName(id);
                    const std::string key = keyAt(ram, info + kInfoNameKey);
                    vehicles.push_back({own ? own : lookup(key, key), id});
                }
            std::stable_sort(vehicles.begin(), vehicles.end(), byName);
            for (size_t k = 0; k < vehicles.size();) // two of one name: numbered
            {
                size_t end = k + 1;
                while (end < vehicles.size() && vehicles[end].name == vehicles[k].name)
                    ++end;
                for (size_t n = k; end - k > 1 && n < end; ++n)
                    vehicles[n].name += fmt(" (%zu)", n - k + 1);
                k = end;
            }
            for (size_t k = 0; k < std::size(kPlaces); ++k)
                places.push_back({lookup(kPlaces[k].key, kPlaces[k].name), static_cast<int>(k)});
            for (const StoryDef &s : kStory)
                for (int m = s.first; m <= s.last && m < static_cast<int>(g_missionKeys.size()); ++m)
                    story.push_back({lookup(g_missionKeys[m], g_missionKeys[m]), m});
            for (const JobDef &j : kJobs)
                jobs.push_back({lookup(j.key, j.name), j.mission});

            std::lock_guard<std::mutex> lock(g_namesMutex);
            g_vehicleNames = std::move(vehicles);
            g_placeNames = std::move(places);
            g_storyNames = std::move(story);
            g_jobNames = std::move(jobs);
            if (!g_vehicleNames.empty())
                g_namesFrom = entries;
        }
        std::string nameOf(const std::vector<Entry> &list, int id, const std::string &otherwise)
        {
            std::lock_guard<std::mutex> lock(g_namesMutex);
            for (const Entry &e : list)
                if (e.id == id)
                    return e.name;
            return otherwise;
        }

        // ---- What the switches hold ---------------------------------------------------------------------------------------
        Code &protectCar(Code &c, bool on)
        {
            playersCar(c);
            c.op(SET_CAR_PROOFS).local(kCar).b(on).b(on).b(on).b(on).b(on);
            c.op(SET_CAR_CAN_BE_DAMAGED).local(kCar).b(!on);
            return c.op(SET_UPSIDEDOWN_CAR_NOT_DAMAGED).local(kCar).b(on);
        }
        Code &protectPlayer(Code &c, bool on)
        {
            c.op(SET_CHAR_PROOFS).toni().b(on).b(on).b(on).b(on).b(on);
            return c.op(SET_CHAR_DROWNS_IN_WATER).toni().b(!on);
        }

        // The game's own value while its scripts run (a mission may give the player endless breath for good), ours for the
        // rest of the frame. A save being written gets the game's.
        template <typename T>
        struct Kept
        {
            uint32_t at;
            T own{}, ours{};
            bool held = false;
            void before(uint8_t *ram)
            {
                if (held && rd<T>(ram, at) == ours) // else a game was loaded
                    wr(ram, at, own);
                held = false;
            }
            void after(uint8_t *ram, bool on, T value)
            {
                if (!on)
                    return;
                own = rd<T>(ram, at);
                ours = value;
                held = true;
                wr(ram, at, ours);
            }
        };
        Kept<uint32_t> g_tired{kNeverTired}, g_reload{kFastReload};
        Kept<int16_t> g_forced{kForcedWeather};
        int g_weather = -1;

        // Every 10 frames; the commands that last every 60: a mission, a death or an arrest can take them back
        void hold(uint8_t *ram, uint32_t ped, Code &code)
        {
            const bool again = g_frames % 60u == 0u;
            if (toggle(GodMode))
            {
                if (rd<float>(ram, ped + kHealth) < 100.0f)
                    wr(ram, ped + kHealth, 100.0f);
                if (again)
                    protectPlayer(code, true);
            }
            if (toggle(NeverWanted))
                code.op(CLEAR_WANTED_LEVEL).player();
            if (toggle(UnlimitedAmmo) || toggle(NoReload))
            {
                const uint32_t w = rd<uint32_t>(ram, kWeaponInfos), infos = w ? rd<uint32_t>(ram, w + 4u) : 0u;
                for (uint32_t s = 0; infos && s < kWeaponSlots; ++s)
                {
                    const uint32_t slot = ped + kWeapons + s * kWeaponSize, type = rd<uint32_t>(ram, slot);
                    if (type < 12u || type > 36u) // empty hands and blades have nothing to count
                        continue;
                    if (toggle(UnlimitedAmmo) && rd<uint32_t>(ram, slot + 0xCu) < 9000u)
                        wr(ram, slot + 0xCu, 9999u);
                    const uint32_t full = std::min(rd<uint32_t>(ram, infos + 0x70u * type + 0x10u), rd<uint32_t>(ram, slot + 0xCu));
                    if (toggle(NoReload) && full < 1000u && rd<uint32_t>(ram, slot + 8u) < full)
                        wr(ram, slot + 8u, full);
                }
            }
            if (again)
            {
                if (toggle(PoliceIgnore))
                    code.op(SET_POLICE_IGNORE_PLAYER).player().b(true);
                if (toggle(EveryoneIgnores))
                    code.op(SET_EVERYONE_IGNORE_PLAYER).player().b(true);
            }
            if (toggle(VehicleInvincible) && driving(ram, ped))
            {
                const uint32_t car = rd<uint32_t>(ram, ped + kVehicle);
                if (rd<float>(ram, car + kCarHealth) < 1000.0f)
                    wr(ram, car + kCarHealth, 1000.0f);
                if (car != g_protectedCar || again)
                    protectCar(code, true);
                g_protectedCar = car;
            }
            if (toggle(FreezeTime))
                code.op(SET_TIME_OF_DAY).i(g_frozenHour).i(g_frozenMinute);
        }

        void applyToggle(Toggle t, bool on)
        {
            queue({[t, on](uint8_t *ram, Code &code, std::string &notice) {
                static const char *const names[ToggleCount] = {
                    "God mode", "Never wanted", "Unlimited ammo", "No reload", "Infinite sprint", "Fast reload", "Police ignore you",
                    "Everyone ignores you", "Vehicle invincible", "Get in spawned vehicles", "Freeze time", "Hide HUD", "Cockroach-man", "Free camera"};
                notice = std::string(names[t]) + (on ? " on" : " off");
                switch (t)
                {
                case GodMode:
                    protectPlayer(code, on);
                    if (on)
                        code.op(SET_CHAR_HEALTH).toni().i(100);
                    break;
                case NeverWanted:
                    if (on)
                        code.op(CLEAR_WANTED_LEVEL).player();
                    break;
                case PoliceIgnore: code.op(SET_POLICE_IGNORE_PLAYER).player().b(on); break;
                case EveryoneIgnores: code.op(SET_EVERYONE_IGNORE_PLAYER).player().b(on); break;
                case VehicleInvincible:
                    g_protectedCar = 0;
                    if (driving(ram, rd<uint32_t>(ram, kPlayerPed)))
                        protectCar(code, on);
                    break;
                case CockroachMan: roach::enable(on); break;
                case FreezeTime:
                    g_frozenHour = ram[kHours];
                    g_frozenMinute = ram[kMinutes];
                    if (on)
                        notice += fmt(" at %02d:%02d", g_frozenHour, g_frozenMinute);
                    break;
                default: break;
                }
                return true;
            }});
        }

        // ---- The queue ------------------------------------------------------------------------------------------------------
        void finish(Action &a, bool ok, const std::string &text)
        {
            if (!ok && a.group)
                a.group->failed = true;
            if (!text.empty())
                post(text);
            if (a.reply)
                a.reply(ok ? "ok " + text : "error " + text);
        }

        // One script a frame, and what it did is there for the next action
        PS2_GUEST_CC void runWithOurs(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ped = rd<uint32_t>(ram, kPlayerPed);
            g_ready = ped != 0u && script::engineReady(ram);
            g_inVehicle = g_ready && driving(ram, ped);
            g_indoors = rd<uint32_t>(ram, kArea) != 0u;
            g_mission = g_ready && ram[kMissionRunning] != 0u;
            g_clock = ram[kHours];
            g_speed = static_cast<int>(rd<float>(ram, kTimeScale) * 100.0f + 0.5f);
            ++g_frames;
            refreshNames(ram);
            if (!g_ready)
            {
                FUN_0010a288_0x10a288(ram, ctx, runtime);
                return;
            }

            Code code;
            std::string notice;
            bool ran = false; // the current action's own script is in `code`
            if (!g_current.active)
            {
                std::lock_guard<std::mutex> lock(g_actionsMutex);
                if (!g_actions.empty())
                {
                    g_current = {true, false, std::move(g_actions.front()), {}, {}, g_frames, 0};
                    g_actions.pop_front();
                }
            }
            Action &a = g_current.action;
            if (g_current.running.script)
            {
                const bool done = !script::active(ram, g_current.running);
                if (done || g_frames >= g_current.deadline)
                {
                    finish(a, done, done ? g_current.notice : "The game did not finish it");
                    g_current.active = false;
                    g_current.running = {};
                }
            }
            else if (g_current.active && a.group && a.group->failed)
                g_current.active = false;
            else if (g_current.active && g_frames >= g_current.start + static_cast<uint64_t>(a.delay))
            {
                const bool loaded = std::all_of(a.models.begin(), a.models.end(), [ram](int m) { return modelLoaded(ram, m); });
                if (!loaded && !g_current.requested)
                {
                    for (int m : a.models)
                        code.op(REQUEST_MODEL).i(m);
                    g_current.requested = true;
                    g_current.deadline = g_frames + kLoadFrames;
                }
                else if (!loaded && g_frames >= g_current.deadline)
                {
                    for (int m : a.models)
                        code.op(MARK_MODEL_AS_NO_LONGER_NEEDED).i(m);
                    finish(a, false, "Could not load it: the game's memory for models is full here");
                    g_current.active = false;
                }
                else if (loaded)
                {
                    if (!alive(ram, ped))
                        finish(a, false, "Not now: the player is down");
                    else if (!a.build(ram, code, notice))
                        code = {}, finish(a, false, notice);
                    else
                        ran = true;
                    g_current.active = ran;
                }
            }
            else if (g_frames % 10u == 0u && alive(ram, ped))
                hold(ram, ped, code);

            script::Running running;
            if (!code.empty())
                running = script::start(ram, code);
            FUN_0010a288_0x10a288(ram, ctx, runtime);
            if (ran)
            {
                if (running.script && script::active(ram, running))
                {
                    g_current.running = running;
                    g_current.notice = notice;
                    g_current.deadline = g_frames + 60u;
                    return;
                }
                const bool ok = code.empty() || running.script;
                finish(a, ok, ok ? notice : fmt("Too long for a script (%zu bytes)", code.bytes().size()));
                g_current.active = false;
            }
        }

        PS2Runtime::RecompiledFunction g_writeSave;
        void giveBack(uint8_t *ram)
        {
            g_tired.before(ram);
            g_reload.before(ram);
            g_forced.before(ram);
        }
        PS2_GUEST_CC void writeSave(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime)
        {
            giveBack(ram);
            freecam::beforeSave(ram);
            g_writeSave(ram, ctx, runtime);
            freecam::afterSave(ram);
        }
        PS2_GUEST_CC void runScripts(uint8_t *ram, R5900Context *ctx, PS2Runtime *runtime)
        {
            giveBack(ram);
            runWithOurs(ram, ctx, runtime);
            if (!g_ready)
                return;
            g_tired.after(ram, toggle(InfiniteSprint), 1u);
            g_reload.after(ram, toggle(FastReload), 1u);
            g_forced.after(ram, g_weather >= 0, static_cast<int16_t>(g_weather));
        }

        // The city's streets from anywhere: out of a safehouse as the game itself leaves it (main script 0xD7BD)
        Code &goOutdoors(uint8_t *ram, Code &c)
        {
            if (rd<uint32_t>(ram, kArea) == 0u)
                return c;
            c.op(OUTDOORS_4FF).i(0);
            c.op(OUTDOORS_3B2).i(1);
            c.op(SET_CAR_DENSITY_MULTIPLIER).f(1.0f);
            c.op(OUTDOORS_60D).global(kOutdoors60D);
            c.op(OUTDOORS_613).i(0);
            c.op(SET_AREA_VISIBLE).i(0);
            return c.op(SET_GLOBAL_INT).global(kInSafehouse).i(0);
        }
        void moveTo(uint8_t *ram, Code &c, float x, float y, float z)
        {
            goOutdoors(ram, c);
            c.op(LOAD_SCENE).f(x).f(y).f(z);
            c.op(SET_CHAR_COORDINATES).toni().f(x).f(y).f(z); // moves the vehicle when the player drives one
        }

        // A new vehicle at locals 1-3, heading 4
        void createCar(Code &c, int model, bool getIn, bool fromCar, bool camera)
        {
            c.op(CREATE_CAR).i(model).local(kX).local(kY).local(kZ).local(kNew);
            c.op(SET_CAR_HEADING).local(kNew).local(kHeading);
            if (getIn)
            {
                if (fromCar)
                    c.op(WARP_CHAR_FROM_CAR_TO_COORD).toni().local(kX).local(kY).local(kZ);
                c.op(WARP_CHAR_INTO_CAR).toni().local(kNew);
                if (camera)
                    c.op(RESTORE_CAMERA_JUMPCUT); // else it keeps following the vehicle left
            }
            c.op(MARK_MODEL_AS_NO_LONGER_NEEDED).i(model); // the game's again, like any other
            c.op(MARK_CAR_AS_NO_LONGER_NEEDED).local(kNew);
        }

        void vehicleAction(const char *done, std::function<void(Code &)> body)
        {
            queue({[done, body](uint8_t *ram, Code &code, std::string &notice) {
                if (!driving(ram, rd<uint32_t>(ram, kPlayerPed)))
                    return (notice = "Not in a vehicle", false);
                body(playersCar(code));
                notice = done;
                return true;
            }});
        }

        void addWeapon(Code &c, const WeaponDef &w, bool select)
        {
            c.op(GIVE_WEAPON_TO_CHAR).toni().i(w.type).i(w.ammo);
            if (select)
                c.op(SET_CURRENT_CHAR_WEAPON).toni().i(w.type);
            c.op(MARK_MODEL_AS_NO_LONGER_NEEDED).i(w.model);
            if (w.model2)
                c.op(MARK_MODEL_AS_NO_LONGER_NEEDED).i(w.model2);
        }
        std::vector<int> weaponModels(const WeaponDef &w)
        {
            return w.model2 ? std::vector<int>{w.model, w.model2} : std::vector<int>{w.model};
        }

        // ---- Tests ----------------------------------------------------------------------------------------------------------
        std::string listReply(const std::vector<Entry> &list)
        {
            std::string out = "ok";
            for (const Entry &e : list)
                out += fmt(" %d:", e.id) + e.name + ";";
            return out;
        }
        void command(const std::string &args, ps2control::Reply reply)
        {
            static const std::pair<const char *, Toggle> kNames[] = {
                {"god", GodMode}, {"wanted", NeverWanted}, {"ammo", UnlimitedAmmo}, {"reload", NoReload}, {"sprint", InfiniteSprint},
                {"fastreload", FastReload}, {"police", PoliceIgnore}, {"ignore", EveryoneIgnores}, {"vehicle", VehicleInvincible},
                {"warp", WarpIntoSpawned}, {"freeze", FreezeTime}, {"hidehud", HideHud}, {"roach", CockroachMan}, {"freecam", FreeCamera}};
            std::istringstream in(args);
            std::string verb, what, value;
            in >> verb >> what >> value;
            const int arg = std::atoi(what.c_str());
            const auto whenDone = [&reply] { // after all that was queued before
                queue({[](uint8_t *, Code &, std::string &) { return true; }, {}, 0, {}, [reply](const std::string &) {
                    const std::vector<Notice> n = notices(20.0);
                    reply("ok " + (n.empty() ? std::string() : n.back().text));
                }});
            };
            if (verb == "state")
            {
                std::string out = fmt("ok ready=%d vehicle=%d indoors=%d mission=%d speed=%d hour=%d", ready(), inVehicle(), indoors(),
                                      missionRunning(), gameSpeed(), clockHour());
                for (const auto &[name, t] : kNames)
                    out += fmt(" %s=%d", name, toggle(t) ? 1 : 0);
                return reply(out);
            }
            if (verb == "list")
                return reply(listReply(what == "vehicles" ? vehicles() : what == "weapons" ? weapons() : what == "loadouts" ? loadouts()
                             : what == "places" ? places() : what == "weathers" ? weathers() : missions(what == "story")));
            if (verb == "notices")
            {
                std::string out = "ok";
                for (const Notice &n : notices(1e9))
                    out += " " + n.text + ";";
                return reply(out);
            }
            if (verb == "freecam") // as of its last picture
            {
                const freecam::Pose p = freecam::pose();
                return reply(fmt("ok active=%d x=%.3f y=%.3f z=%.3f yaw=%.4f pitch=%.4f fov=%.1f speed=%d", p.active ? 1 : 0, p.x, p.y,
                                 p.z, p.yaw, p.pitch, p.fov, freeCameraSpeed()));
            }
            if (!ready())
                return reply("error not in game");
            if (verb == "toggle")
            {
                for (const auto &[name, t] : kNames)
                    if (what == name)
                        return setToggle(t, value == "1"), whenDone();
                return reply("error unknown toggle");
            }
            const std::pair<const char *, std::function<void()>> actions[] = {
                {"heal", heal}, {"money", [arg] { addMoney(arg); }}, {"setwanted", [arg] { setWanted(arg); }},
                {"weapon", [arg] { giveWeapon(arg); }}, {"loadout", [arg] { giveLoadout(arg); }}, {"noweapons", removeWeapons},
                {"spawn", [arg] { spawnVehicle(arg); }}, {"repair", repairVehicle}, {"flip", flipVehicle}, {"boost", boostVehicle},
                {"paint", paintVehicle}, {"teleport", [arg] { teleport(arg); }}, {"savepos", savePosition}, {"returnpos", returnToSaved},
                {"camtp", teleportToCamera}, {"camspeed", [arg] { setFreeCameraSpeed(arg); }},
                {"time", [arg] { setTime(arg); }}, {"weather", [arg] { setWeather(arg); }}, {"speed", [arg] { setGameSpeed(arg); }},
                {"mission", [arg] { launchMission(arg); }}};
            for (const auto &[name, run] : actions)
                if (verb == name)
                    return run(), whenDone();
            reply("error usage: trainer state|notices|list <what>|toggle <name> 0|1|heal|money N|setwanted N|weapon T|loadout N|noweapons|"
                  "spawn MODEL|repair|flip|boost|paint|teleport N|savepos|returnpos|freecam|camtp|camspeed M|time H|weather W|speed PERCENT|mission N");
        }
    }

    double now()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void install(PS2Runtime &runtime)
    {
        g_toggles[WarpIntoSpawned] = true; // only says what "spawn" does
        runtime.replaceFunction(kScripts, &runScripts);
        g_writeSave = runtime.lookupFunction(kWriteSave);
        runtime.replaceFunction(kWriteSave, &writeSave);
    }
    void addCommand() { ps2control::addCommand("trainer", command); }

    // The mission table: where each of the 118 starts, from the end of the 8-byte header. Each opens within a few commands with LOAD_MISSION_TEXT (0x3A9) and an 8-character key.
    void setMissionScript(const std::vector<uint8_t> &d)
    {
        constexpr size_t kTable = 0x648A, kCount = 118, kHeader = 8;
        std::vector<std::string> keys(kCount);
        if (d.size() < kTable + 4 * kCount)
            return;
        for (size_t m = 0; m < kCount; ++m)
        {
            uint32_t start;
            std::memcpy(&start, d.data() + kTable + 4 * m, 4);
            for (size_t p = start + kHeader; p + 10 <= d.size() && p < start + kHeader + 64; ++p)
                if (d[p] == 0xA9 && d[p + 1] == 0x03)
                {
                    for (size_t k = 0; k < 8 && d[p + 2 + k]; ++k)
                        keys[m] += static_cast<char>(d[p + 2 + k]);
                    break;
                }
        }
        std::lock_guard<std::mutex> lock(g_namesMutex);
        g_missionKeys = std::move(keys);
    }

    bool toggle(Toggle t) { return t >= 0 && t < ToggleCount && g_toggles[t].load(std::memory_order_relaxed); }
    void setToggle(Toggle t, bool on)
    {
        if (t == FreeCamera && on && (!freecam::available() || !ready()))
            return;
        if (t < 0 || t >= ToggleCount || g_toggles[t].exchange(on) == on)
            return;
        if (t == FreeCamera) // no script, and at once
            post(on ? "Free camera on" : "Free camera off");
        else
            applyToggle(t, on);
    }
    void endFreeCamera(const char *why)
    {
        if (g_toggles[FreeCamera].exchange(false))
            post(std::string("Free camera off: ") + why);
    }
    int freeCameraSpeed() { return g_cameraSpeed.load(std::memory_order_relaxed); }
    void setFreeCameraSpeed(int metresPerSecond) { g_cameraSpeed = std::clamp(metresPerSecond, 1, 200); }
    bool ready() { return g_ready.load(std::memory_order_relaxed); }
    bool inVehicle() { return g_inVehicle.load(std::memory_order_relaxed); }
    bool indoors() { return g_indoors.load(std::memory_order_relaxed); }
    bool missionRunning() { return g_mission.load(std::memory_order_relaxed); }
    bool hasSavedPosition() { return g_hasSaved.load(std::memory_order_relaxed); }
    int gameSpeed() { return g_speed.load(std::memory_order_relaxed); }
    int clockHour() { return g_clock.load(std::memory_order_relaxed); }

    void heal()
    {
        queue({[](uint8_t *, Code &code, std::string &notice) {
            code.op(SET_CHAR_HEALTH).toni().i(100);
            code.op(ADD_ARMOUR_TO_CHAR).toni().i(100);
            notice = "Health and armour filled";
            return true;
        }});
    }

    void addMoney(int amount)
    {
        queue({[amount](uint8_t *, Code &code, std::string &notice) {
            code.op(ADD_SCORE).player().i(amount);
            notice = fmt("$%d added", amount);
            return true;
        }});
    }

    void setWanted(int stars)
    {
        stars = std::clamp(stars, 0, 6);
        queue({[stars](uint8_t *, Code &code, std::string &notice) {
            if (stars > 0 && toggle(NeverWanted))
                return (notice = "Never wanted is on", false);
            code.op(CLEAR_WANTED_LEVEL).player();
            if (stars > 0)
                code.op(ALTER_WANTED_LEVEL_NO_DROP).player().i(stars);
            notice = stars ? fmt("Wanted level %d", stars) : "Wanted level cleared";
            return true;
        }});
    }

    void giveWeapon(int type)
    {
        const WeaponDef *w = weaponDef(type);
        if (!w)
            return post("No such weapon");
        queue({[w](uint8_t *, Code &code, std::string &notice) {
            addWeapon(code, *w, true);
            notice = std::string(w->name) + " given";
            return true;
        }, weaponModels(*w)});
    }

    void giveLoadout(int which)
    {
        if (which < 0 || which >= static_cast<int>(std::size(kLoadouts)))
            return post("No such loadout");
        for (int type : kLoadouts[which].types)
            if (const WeaponDef *w = weaponDef(type))
                queue({[w](uint8_t *, Code &code, std::string &) { return (addWeapon(code, *w, false), true); }, weaponModels(*w)});
        queue({[which](uint8_t *, Code &, std::string &notice) {
            return (notice = std::string(kLoadouts[which].name) + " loadout given", true);
        }});
    }

    void removeWeapons()
    {
        queue({[](uint8_t *, Code &code, std::string &notice) {
            code.op(REMOVE_ALL_CHAR_WEAPONS).toni();
            notice = "Weapons removed";
            return true;
        }});
    }

    // Ahead of the player, or of the vehicle driven, facing the same way
    void spawnVehicle(int model)
    {
        if (model < kVehicleFirst || model > kVehicleLast || !offered(model))
            return post("No such vehicle");
        const std::string name = nameOf(g_vehicleNames, model, fmt("Vehicle %d", model));
        queue({[model, name](uint8_t *ram, Code &code, std::string &notice) {
            if (rd<uint32_t>(ram, kArea) != 0u)
                return (code.op(MARK_MODEL_AS_NO_LONGER_NEEDED).i(model), notice = "Go outdoors first", false);
            const bool fromCar = driving(ram, rd<uint32_t>(ram, kPlayerPed));
            if (fromCar)
            {
                playersCar(code).op(GET_OFFSET_FROM_CAR_IN_WORLD_COORDS).local(kCar).f(0.0f).f(8.0f).f(0.5f).local(kX).local(kY).local(kZ);
                code.op(GET_CAR_HEADING).local(kCar).local(kHeading);
            }
            else
            {
                code.op(GET_OFFSET_FROM_CHAR_IN_WORLD_COORDS).toni().f(0.0f).f(5.0f).f(0.0f).local(kX).local(kY).local(kZ);
                code.op(GET_CHAR_HEADING).toni().local(kHeading);
            }
            createCar(code, model, toggle(WarpIntoSpawned), fromCar, fromCar && !ram[kMissionRunning]);
            g_protectedCar = 0;
            notice = name + " spawned";
            return true;
        }, {model}});
    }

    void repairVehicle()
    {
        vehicleAction("Vehicle repaired", [](Code &c) { c.op(SET_CAR_HEALTH).local(kCar).i(1000); });
    }
    void flipVehicle() // the heading's command builds the vehicle's rotation anew, upright
    {
        vehicleAction("Vehicle upright", [](Code &c) {
            c.op(GET_CAR_COORDINATES).local(kCar).local(kX).local(kY).local(kZ);
            c.op(GET_CAR_HEADING).local(kCar).local(kHeading);
            c.op(SET_CAR_COORDINATES).local(kCar).local(kX).local(kY).local(kZ);
            c.op(SET_CAR_HEADING).local(kCar).local(kHeading);
        });
    }
    void boostVehicle()
    {
        vehicleAction("Boost!", [](Code &c) { c.op(SET_CAR_FORWARD_SPEED).local(kCar).f(45.0f); });
    }
    void paintVehicle()
    {
        static std::mt19937 random{std::random_device{}()};
        const int a = static_cast<int>(random() % 93u), b = static_cast<int>(random() % 93u); // the game's scripts use 0 - 92
        vehicleAction("Vehicle painted", [a, b](Code &c) { c.op(CHANGE_CAR_COLOUR).local(kCar).i(a).i(b); });
    }

    void teleport(int place)
    {
        if (place < 0 || place >= static_cast<int>(std::size(kPlaces)))
            return post("No such place");
        const std::string name = nameOf(g_placeNames, place, kPlaces[place].name);
        queue({[place, name](uint8_t *ram, Code &code, std::string &notice) {
            const PlaceDef &p = kPlaces[place];
            moveTo(ram, code, p.x, p.y, p.z);
            notice = "Teleported to " + name;
            return true;
        }});
    }
    void savePosition()
    {
        queue({[](uint8_t *ram, Code &, std::string &notice) {
            if (rd<uint32_t>(ram, kArea) != 0u)
                return (notice = "Only outdoors", false);
            const uint32_t ped = rd<uint32_t>(ram, kPlayerPed), at = driving(ram, ped) ? rd<uint32_t>(ram, ped + kVehicle) : ped;
            g_saved = {rd<float>(ram, at + kPosition), rd<float>(ram, at + kPosition + 4u), rd<float>(ram, at + kPosition + 8u)};
            g_hasSaved = true;
            notice = "Position saved";
            return true;
        }});
    }
    void returnToSaved()
    {
        queue({[](uint8_t *ram, Code &code, std::string &notice) {
            if (!g_hasSaved)
                return (notice = "No position saved", false);
            moveTo(ram, code, g_saved.x, g_saved.y, g_saved.z);
            notice = "Back at the saved position";
            return true;
        }});
    }

    void teleportToCamera()
    {
        queue({[](uint8_t *ram, Code &code, std::string &notice) {
            const freecam::Pose p = freecam::pose();
            if (!freecam::flying() || !p.active)
                return (notice = "Turn the free camera on first", false);
            if (rd<uint32_t>(ram, kArea) != 0u)
                return (notice = "Only outdoors", false);
            moveTo(ram, code, p.x, p.y, -100.0f); // the game looks for the ground itself
            g_toggles[FreeCamera] = false;
            notice = "Teleported below the camera";
            return true;
        }});
    }

    void setTime(int hour)
    {
        hour = ((hour % 24) + 24) % 24;
        queue({[hour](uint8_t *, Code &code, std::string &notice) {
            code.op(SET_TIME_OF_DAY).i(hour).i(0);
            g_frozenHour = hour;
            g_frozenMinute = 0;
            notice = fmt("Time %02d:00", hour);
            return true;
        }});
    }
    void setWeather(int weather)
    {
        if (weather >= static_cast<int>(std::size(kWeatherNames)))
            return post("No such weather");
        queue({[weather](uint8_t *ram, Code &, std::string &notice) {
            g_weather = weather;
            if (weather >= 0) // at once, as FORCE_WEATHER_NOW does
            {
                wr(ram, kOldWeather, static_cast<int16_t>(weather));
                wr(ram, kNewWeather, static_cast<int16_t>(weather));
            }
            notice = weather < 0 ? "Weather changes by itself" : std::string("Weather: ") + kWeatherNames[weather];
            return true;
        }});
    }
    void setGameSpeed(int percent)
    {
        percent = std::clamp(percent, 25, 200);
        queue({[percent](uint8_t *, Code &code, std::string &notice) {
            code.op(SET_TIME_SCALE).f(static_cast<float>(percent) / 100.0f);
            notice = fmt("Game speed %d%%", percent);
            return true;
        }});
    }

    // As the main script starts one: marked as on a mission, control off, the screen faded out, then the mission - at its
    // marker, in the vehicle it asks for.
    void launchMission(int index)
    {
        const JobDef *job = nullptr;
        const StoryDef *story = nullptr;
        for (const JobDef &j : kJobs)
            if (j.mission == index)
                job = &j;
        for (const StoryDef &s : kStory)
            if (index >= s.first && index <= s.last)
                story = &s;
        if (!job && !story)
            return post("No such mission");
        const std::string name = job ? nameOf(g_jobNames, index, job->name) : nameOf(g_storyNames, index, fmt("Mission %d", index));
        const int vehicle = job ? job->vehicle : 0;
        const float x = job ? job->x : story->x, y = job ? job->y : story->y, z = job ? job->z : story->z;
        const bool place = x != 0.0f || y != 0.0f;
        const auto group = std::make_shared<Group>();
        // the vehicle's model first: without it the screen would stay dark
        queue({[](uint8_t *ram, Code &code, std::string &notice) {
            if (ram[kMissionRunning])
                return (notice = "A mission is running: finish or fail it first", false);
            endFreeCamera("a mission starts");
            code.op(SET_GLOBAL_INT).global(kOnMission).i(1);
            code.op(SET_GLOBAL_INT).global(kJobOffer).i(0);
            code.op(SET_PLAYER_CONTROL).player().b(false);
            code.op(DO_FADE).i(500).b(false);
            return true;
        }, vehicle ? std::vector<int>{vehicle} : std::vector<int>{}, 0, group});
        queue({[=](uint8_t *ram, Code &code, std::string &) {
            const uint32_t ped = rd<uint32_t>(ram, kPlayerPed);
            const bool inCar = driving(ram, ped);
            const uint32_t car = rd<uint32_t>(ram, ped + kVehicle);
            const bool right = vehicle && inCar && rd<uint16_t>(ram, car + kModel) == vehicle;
            const uint32_t at = inCar ? car : ped;
            const float px = place ? x : rd<float>(ram, at + kPosition), py = place ? y : rd<float>(ram, at + kPosition + 4u),
                        pz = place ? z : rd<float>(ram, at + kPosition + 8u);
            if (place && right)
                moveTo(ram, code, px, py, pz);
            else if (place)
            {
                goOutdoors(ram, code).op(LOAD_SCENE).f(px).f(py).f(pz);
                if (inCar)
                    code.op(WARP_CHAR_FROM_CAR_TO_COORD).toni().f(px).f(py).f(pz);
                else
                    code.op(SET_CHAR_COORDINATES).toni().f(px).f(py).f(pz);
            }
            if (vehicle && !right)
            {
                // beside where the player stands or drove
                code.op(GET_OFFSET_FROM_CHAR_IN_WORLD_COORDS).toni().f(0.0f).f(place ? 0.0f : 5.0f).f(0.5f).local(kX).local(kY).local(kZ);
                code.op(GET_CHAR_HEADING).toni().local(kHeading);
                createCar(code, vehicle, true, inCar && !place, false);
            }
            return true;
        }, {}, 20, group});
        queue({[=](uint8_t *ram, Code &code, std::string &notice) {
            code.op(LOAD_AND_LAUNCH_MISSION_INTERNAL).i(index);
            (void)ram;
            notice = "Mission: " + name;
            return true;
        }, {}, 10, group});
        // one that did not start (it asked for something else): the screen and the controls back
        queue({[](uint8_t *ram, Code &code, std::string &notice) {
            if (ram[kMissionRunning])
                return true;
            code.op(SET_GLOBAL_INT).global(kOnMission).i(0);
            code.op(SET_PLAYER_CONTROL).player().b(true);
            code.op(DO_FADE).i(500).b(true);
            notice = "It ended at once";
            return true;
        }, {}, 60, group});
    }

    std::vector<Entry> vehicles()
    {
        std::lock_guard<std::mutex> lock(g_namesMutex);
        return g_vehicleNames;
    }
    std::vector<Entry> weapons()
    {
        std::vector<Entry> out;
        for (const WeaponDef &w : kWeaponDefs)
            out.push_back({w.name, w.type});
        return out;
    }
    std::vector<Entry> loadouts()
    {
        std::vector<Entry> out;
        for (size_t k = 0; k < std::size(kLoadouts); ++k)
            out.push_back({kLoadouts[k].name, static_cast<int>(k)});
        return out;
    }
    std::vector<Entry> places()
    {
        std::lock_guard<std::mutex> lock(g_namesMutex);
        return g_placeNames;
    }
    std::vector<Entry> weathers()
    {
        std::vector<Entry> out{{"Changes by itself", -1}};
        for (size_t k = 0; k < std::size(kWeatherNames); ++k)
            out.push_back({kWeatherNames[k], static_cast<int>(k)});
        return out;
    }
    std::vector<Entry> missions(bool story)
    {
        std::lock_guard<std::mutex> lock(g_namesMutex);
        return story ? g_storyNames : g_jobNames;
    }

    std::vector<Notice> notices(double maxAgeSeconds)
    {
        const double t = now();
        std::lock_guard<std::mutex> lock(g_noticesMutex);
        std::vector<Notice> out;
        for (const Notice &n : g_notices)
            if (t - n.time <= maxAgeSeconds)
                out.push_back(n);
        return out;
    }
}
