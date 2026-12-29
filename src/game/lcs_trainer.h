// The trainer (docs/TRAINER.md): god mode, wanted level, money, weapons, vehicles, teleports, missions, time, weather and
// game speed, for fun. Nothing of it is on by default, and its switches are never stored.
//
// What it does goes through the game's own script commands, as a short script the game runs with its others
// (game/lcs_script.h). Only what has to hold (health in god mode, ammunition, the vehicle's health) is written into the
// player or the vehicle, every few frames. Names come from the game's own text.
//
// The menu is src/ui/trainer_menu.cpp. Tests: `trainer <command> [argument]` over the control channel.
// Imported from the project named in THIRD_PARTY.md; commands, ids, places and addresses are LCS's.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

class PS2Runtime;

namespace lcs::trainer
{
    enum Toggle : int
    {
        GodMode,
        NeverWanted,
        UnlimitedAmmo,
        NoReload,
        InfiniteSprint,
        FastReload,
        PoliceIgnore,
        EveryoneIgnores,
        VehicleInvincible,
        WarpIntoSpawned,
        FreezeTime,
        HideHud,
        CockroachMan, // game/lcs_roach.h
        FreeCamera,   // game/lcs_freecam.h
        ToggleCount
    };

    struct Entry // of a list: what the menu shows, and the number the action takes
    {
        std::string name;
        int id = 0;
    };

    void install(PS2Runtime &runtime);                           // the hook on the game's scripts
    void addCommand();                                           // the control channel's `trainer`
    void setMissionScript(const std::vector<uint8_t> &mainScm);  // DATA/MAIN.SCM: the missions' names in the text

    // Any thread. Actions wait for the game's next frame - while it is paused, until it runs again.
    bool toggle(Toggle t);
    void setToggle(Toggle t, bool on);
    bool ready();     // in the game: the player exists
    bool inVehicle(); // the player drives
    bool indoors();
    bool missionRunning();
    void heal();
    void addMoney(int amount);
    void setWanted(int stars); // 0 clears it
    void giveWeapon(int type);
    void giveLoadout(int which);
    void removeWeapons();
    void spawnVehicle(int model);
    void repairVehicle();
    void flipVehicle();
    void boostVehicle();
    void paintVehicle();
    void teleport(int place);
    void savePosition();
    void returnToSaved();
    bool hasSavedPosition();
    void teleportToCamera();
    int freeCameraSpeed(); // metres a second
    void setFreeCameraSpeed(int metresPerSecond);
    void endFreeCamera(const char *why); // from the camera itself: says so
    void setTime(int hour);
    void setWeather(int weather); // -1: changes by itself again
    void launchMission(int index);
    void setGameSpeed(int percent); // 25 - 200
    int gameSpeed();
    int clockHour();

    std::vector<Entry> vehicles(); // by name; empty until the game's text is loaded, as the missions
    std::vector<Entry> weapons();
    std::vector<Entry> loadouts();
    std::vector<Entry> places();
    std::vector<Entry> weathers();
    std::vector<Entry> missions(bool story);

    struct Notice // what was done, or why not
    {
        std::string text;
        double time = 0.0;
    };
    std::vector<Notice> notices(double maxAgeSeconds); // the newest last
    double now();                                      // their clock, seconds
}
