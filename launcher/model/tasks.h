// The launcher's state and what it runs. Everything long is a Python tool from tools/ (the same scripts people run by
// hand): doctor.py for the checks, build.py for the build, backup.py, report.py.
// They print `@lcs {...}` events (tools/toolchain.py) that become a Task's stages, progress, error and result.
#pragma once

#include "disc_check.h"
#include "json.h"
#include "process.h"

#include <deque>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace launcher
{
    struct Task
    {
        std::string kind;  // build, tools, backup, backup_list, restore, report
        std::string title;
        std::unique_ptr<Process> process;
        struct Stage
        {
            std::string id, title;
            double start = 0, end = 0;
        };
        std::vector<Stage> stages;
        int done = 0, total = 0, eta = -1;
        std::string note;
        std::deque<std::string> log;
        std::string errorCode, errorMessage, errorLog;
        Json result;
        bool finished = false, cancelled = false;
        int exitCode = 0;
        double startTime = 0, endTime = 0;

        bool ok() const { return finished && !cancelled && exitCode == 0 && errorCode.empty(); }
    };

    // What a failure code from the tools means and what the player can do (shown under the error).
    struct ErrorHelp
    {
        const char *title;
        const char *fix;
    };
    const ErrorHelp &errorHelp(const std::string &code);

    struct Settings
    {
        std::string afterLaunch = "minimize"; // minimize, close, stay
        std::string opt;                      // "" (keep the build's), lto, none, pgo
        bool reduceMotion = false;            // the launcher's animations off; this alone decides (off until set)
        std::string theme = "system";         // system (the desktop's), light, dark
    };

    class App
    {
    public:
        bool init(std::string &error);
        void update(double now); // polls the processes; call every frame

        // the repository (where tools/build.py is) and its build folder
        std::filesystem::path root, build;
        // started from the AppImage (tools/release.py): the source inside the read-only image. root is then the folder it
        // is copied to, where the game is built ($XDG_DATA_HOME/lcs2ps2recomp/install, LCS_INSTALL_DIR); empty otherwise
        std::filesystem::path payload;
        bool installing() const { return task && task->kind == "install" && !task->finished; }
        std::vector<std::string> python; // the interpreter
        std::string pythonText;
        std::string sourceVersion;        // VERSION, or the clone's commit

        // tools/doctor.py --json
        Json doctor;
        bool doctorRunning = false, doctorDone = false;
        // shown from build/launcher_state.json (the last answer) until this run's check answers: the first frame
        // already has the right layout; nothing in it may act on what the cache says (the UI shows it as checking)
        bool doctorCached = false;
        std::string doctorError;
        std::string toolsProblem; // the scripts the launcher runs aren't all in tools/ (set by init)
        // the check ran and gave no answer: the steps it decides are unknown, never "missing"
        bool doctorFailed() const { return doctorDone && !doctorRunning && !doctor.isObject(); }
        void refresh();

        // the disc: checked here (instantly), remembered as iso= in build/lcs.ini
        std::filesystem::path iso;
        DiscResult disc;
        bool discChecked = false, discFound = false; // found = picked by the scan, not the player
        void chooseDisc(const std::filesystem::path &path, bool byScan = false);
        void scanForDisc();

        std::unique_ptr<Task> task; // the one long thing running (or finished, until dismissed)
        bool busy() const { return task && !task->finished; }
        void startBuild();
        void startInstallTools();
        void startBackup();
        void startRestore(const std::string &backup);
        void startBackupList();
        void startReport();
        void cancelTask();
        void dismissTask() { if (task && task->finished) task.reset(); }
        Json backups; // kept from its task
        // the game
        std::unique_ptr<Process> game;
        bool gameRunning = false, gameEnded = false;
        int gameExit = 0;
        double gameStart = 0, gameEnd = 0;
        std::filesystem::path gameLog;
        bool play(std::string &error);
        std::string gameExitText() const;

        Settings settings;
        void saveSettings();

        std::string toast; // a short message under the buttons
        double toastTime = 0;
        void say(const std::string &text, double now = -1);

        bool shortcut(std::string &error);
        std::filesystem::path savesFolder() const; // LCS_DATA_DIR, else userdata/ here, as play.sh
        std::filesystem::path playFolder() const { return root / "play"; }
        std::string next() const; // doctor's "next" with the launcher's own disc check over it; "recheck" when it failed

    private:
        std::unique_ptr<Process> m_doctor;
        std::vector<std::string> m_doctorOut;
        double m_now = 0;
        void runTool(const std::string &kind, const std::string &title, const std::vector<std::string> &args);
        void handleLine(Task &t, const std::string &line);
        void finishTask(Task &t);
        void loadSettings();
        void loadFolder(); // root's scripts, version, settings, disc, the doctor - once root holds the files
        bool writeIsoToIni(const std::filesystem::path &path);
    };
}
