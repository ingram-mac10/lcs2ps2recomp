#include "tasks.h"

#include "os.h"
#include "system.h"

#include <cstdlib>
#include <fstream>
#include <map>
#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace launcher
{
    namespace
    {
        constexpr const char *kEventPrefix = "@lcs "; // tools/toolchain.py EVENT_PREFIX
        // what the launcher runs
        constexpr const char *kTools[] = {"doctor.py", "build.py", "toolchain.py", "recompile.py", "lcs_disc.py",
                                          "backup.py", "report.py"};
        constexpr size_t kLogLines = 4000;

        std::string findOnPath(const char *name)
        {
#ifdef _WIN32
            wchar_t buffer[MAX_PATH * 2];
            const DWORD n = SearchPathW(nullptr, widen(name).c_str(), nullptr, DWORD(std::size(buffer)), buffer, nullptr);
            return n == 0 || n >= std::size(buffer) ? std::string() : narrow(buffer);
#else
            const char *path = std::getenv("PATH");
            std::string_view rest = path ? path : "/usr/local/bin:/usr/bin:/bin";
            while (!rest.empty())
            {
                const size_t colon = rest.find(':');
                const std::string_view dir = rest.substr(0, colon);
                rest = colon == std::string_view::npos ? std::string_view() : rest.substr(colon + 1);
                if (dir.empty())
                    continue;
                const fs::path candidate = pathFrom(std::string(dir)) / name;
                std::error_code ec;
                if (fs::is_regular_file(candidate, ec) &&
                    (fs::status(candidate, ec).permissions() & fs::perms::others_exec) != fs::perms::none)
                    return pathText(candidate);
            }
            return {};
#endif
        }

        std::string toolPath(const fs::path &root, const char *name) { return pathText(root / "tools" / name); }

        std::string readFile(const fs::path &path)
        {
            std::ifstream in(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in), {});
        }

        std::string trim(std::string s)
        {
            while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t'))
                s.pop_back();
            size_t i = 0;
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
                ++i;
            return s.substr(i);
        }

        const std::map<std::string, ErrorHelp> kErrors = {
            {"no_disc", {"No disc image", "Choose your GTA: Liberty City Stories (USA) .iso on the Disc step."}},
            {"disc_not_found", {"The disc image is gone", "It was moved or deleted: choose it again on the Disc step."}},
            {"wrong_disc", {"This is not the supported disc",
                            "Only GTA: Liberty City Stories for the USA (SLUS-21423) works. Choose another image."}},
            {"game_open", {"The game is open",
                           "The new build is ready but the game in use is never replaced. Close the game and choose Try "
                           "again: it only takes a moment."}},
            {"missing_packages", {"Packages the build needs are missing",
                                  "Install them with the command on the Build tools step, then choose Check again."}},
            {"download_failed", {"A library is missing", "The build could not find or fetch one of its open-source "
                                                          "libraries. Check the internet connection and try again."}},
            {"no_cmake", {"CMake is missing", "Install it with your package manager, then build again."}},
            {"configure_failed", {"Setting up the build failed", "Open the log for the details, or make a report."}},
            {"disk_full", {"The drive is full", "Free some space (a build needs about 3 GB) and build again."}},
            {"file_locked", {"A file was locked", "Something else held a file of the build. Build again."}},
            {"file_dates", {"Files are dated in the future",
                            "Some files in the folder are newer than the PC's clock, so the build keeps starting over. "
                            "Check the clock and time zone, then build again."}},
            {"out_of_memory", {"The PC ran out of memory",
                               "Close other programs and build again; it continues where it stopped."}},
            {"compiler_crashed", {"The compiler crashed, twice",
                                  "Often heat, an overclock or faulty memory. Let the PC cool down and build again; it "
                                  "continues where it stopped."}},
            {"build_failed", {"The build failed", "Open the log for the details, or make a report."}},
            {"recompiler_failed", {"Recompiling the game failed", "Open the log for the details, or make a report."}},
            {"cpu_unsupported", {"This processor is too old for the game",
                                 "The game needs a processor with SSE4.2: an Intel Core i (2008) or AMD Bulldozer (2011) "
                                 "or newer."}},
            {"illegal_instruction", {"A program used an instruction this processor doesn't have",
                                     "It was built for a newer processor. Build again: the build is set up for this "
                                     "PC's processor."}},
            {"install_failed", {"The game's files could not be put in place",
                                "Check the free space and that the folder can be written to, then start the launcher again."}},
            {"python_failed", {"A tool could not run", "Python stopped with an error: open the log."}},
            {"game_running", {"The game is open", "Close it first: it keeps the memory card open."}},
            {"no_card", {"No saves yet", "The game hasn't saved anything so far."}},
        };
#ifdef _WIN32
        // the same codes where Windows needs other words, and its own
        const std::map<std::string, ErrorHelp> kWindowsErrors = {
            {"no_cmake", {"CMake couldn't be downloaded",
                          "The build downloads CMake when the PC has none, and that failed: check the internet connection and "
                          "build again."}},
            {"no_clang", {"The compiler couldn't be downloaded",
                          "The first build downloads its compiler (llvm-mingw, about 190 MB), and that failed: check the internet "
                          "connection and build again."}},
            {"path_too_long", {"A path is too long for Windows",
                               "Move the whole folder somewhere short, like C:\\Games\\LCS, and build again."}},
            {"file_locked", {"A file was locked",
                             "Often an antivirus scanning the build, or a cloud-synced folder. Build again; if it keeps happening, "
                             "move the folder out of OneDrive or add it to Windows Security's exclusions."}},
            {"disk_full", {"The drive is full", "Free some space (the first build needs about 4 GB) and build again."}},
        };
#endif
        const ErrorHelp kUnknown = {"Something went wrong", "Open the log for the details, or copy a report for help."};
    }

    const ErrorHelp &errorHelp(const std::string &code)
    {
#ifdef _WIN32
        if (const auto own = kWindowsErrors.find(code); own != kWindowsErrors.end())
            return own->second;
#endif
        const auto it = kErrors.find(code);
        return it == kErrors.end() ? kUnknown : it->second;
    }

    bool App::init(std::string &error)
    {
        // the AppImage: the source is in the image next to the launcher (usr/bin -> usr/share), and the game is built in a
        // folder of its own
        if (const fs::path files = exePath().parent_path().parent_path() / "share" / "lcs2ps2recomp" / "release";
            fs::is_regular_file(files / "RELEASE.json"))
        {
            payload = files;
            std::error_code ec;
            const char *dir = std::getenv("LCS_INSTALL_DIR");
            root = dir && *dir ? fs::absolute(pathFrom(dir), ec) : knownFolder(Folder::LocalAppData) / "lcs2ps2recomp" / "install";
        }
        // the repository: the exe's folder (build.py --launcher puts it there), or one above it
        for (fs::path dir = exePath().parent_path(); root.empty() && !dir.empty(); dir = dir.parent_path())
        {
            if (fs::is_regular_file(dir / "tools" / "build.py"))
            {
                root = dir;
                break;
            }
            if (dir == dir.parent_path())
                break;
        }
        if (root.empty())
        {
            error = std::string(os::kLauncherExe) + " must stay in the game's folder, next to tools and src (it builds the "
                    "game from there). It was started from " + pathText(exePath().parent_path());
            return false;
        }
        // the build folder as the tools see it (toolchain.BUILD): LCS_BUILD_DIR, else .lcs-build-dir, else build/
        build = root / "build";
        if (const char *env = std::getenv("LCS_BUILD_DIR"); env && *env)
            build = pathFrom(env);
        else if (const std::string chosen = trim(readFile(root / ".lcs-build-dir")); !chosen.empty())
            build = pathFrom(chosen);
        std::vector<std::vector<std::string>> candidates;
#ifdef _WIN32
        // a release's own python\ first; else the PC's, each tried (a py.exe can exist with no Python behind it, and the
        // Microsoft Store's python.exe stub only opens the Store)
        if (const fs::path bundled = root / "python" / "python.exe"; fs::is_regular_file(bundled))
            candidates.push_back({pathText(bundled)});
        if (std::string exe = findOnPath("python.exe"); !exe.empty() && exe.find("WindowsApps") == std::string::npos)
            candidates.push_back({exe});
        if (std::string py = findOnPath("py.exe"); !py.empty())
            candidates.push_back({py, "-3"});
#else
        for (const char *name : {"python3", "python"})
            if (std::string exe = findOnPath(name); !exe.empty())
                candidates.push_back({exe});
#endif
        for (const auto &candidate : candidates)
        {
            std::vector<std::string> argv = candidate;
            argv.insert(argv.end(), {"-I", "-c", "import sys; print(sys.version_info >= (3, 8))"});
            Process probe;
            Process::Options options;
            std::string ignored;
            if (!probe.start(argv, options, ignored))
                continue;
            probe.wait();
            const auto lines = probe.takeLines();
            if (probe.exitCode() == 0 && !lines.empty() && lines.back() == "True")
            {
                python = candidate;
                break;
            }
        }
        if (python.empty())
        {
            error = os::kWindows ? "Python wasn't found. A release brings its own, in the python folder next to the launcher: extract the "
                                   "whole zip, not only the launcher. In a copy of the source, install Python from python.org."
                                 : "Python 3.8 or newer wasn't found. Install your distribution's python3 package (Arch: python).";
            return false;
        }
        pythonText = python[0];

        // the AppImage's files aren't in the folder yet, or are another version's: they go in place first (the image's
        // own copy of the script; a task the window shows), then the folder opens
        if (!payload.empty() && readFile(payload / "RELEASE.json") != readFile(root / "RELEASE.json"))
        {
            std::error_code ec;
            fs::create_directories(root, ec);
            if (ec)
            {
                error = "Could not create the game's folder " + pathText(root) + " (" + ec.message() + ")";
                return false;
            }
            sourceVersion = trim(readFile(payload / "VERSION"));
            runTool("install", "Putting the game's files in place",
                    {toolPath(payload, "install_files.py"), "--from", pathText(payload), "--to", pathText(root)});
            return true;
        }
        loadFolder();
        return true;
    }

    void App::loadFolder()
    {
        {
            std::string missing;
            for (const char *tool : kTools)
                if (!fs::is_regular_file(root / "tools" / tool))
                    missing += (missing.empty() ? "" : ", ") + std::string(tool);
            if (!missing.empty())
                toolsProblem = "The launcher's scripts are missing from tools/ (" + missing + "), so nothing can be checked.";
        }

        // VERSION ; a clone adds its commit, since the same number covers many commits
        sourceVersion = trim(readFile(root / "VERSION"));
        {
            std::string head = trim(readFile(root / ".git" / "HEAD"));
            if (head.rfind("ref:", 0) == 0)
                head = trim(readFile(root / ".git" / trim(head.substr(4))));
            if (head.size() >= 7)
                sourceVersion = sourceVersion.empty() ? "git " + head.substr(0, 7) : sourceVersion + " (" + head.substr(0, 7) + ")";
            else if (sourceVersion.empty())
                sourceVersion = "development";
        }
        loadSettings();

        // the disc used last time
        std::string iniIso;
        {
            std::ifstream in(build / "lcs.ini");
            std::string line;
            while (std::getline(in, line))
                if (line.rfind("iso=", 0) == 0)
                    iniIso = trim(line.substr(4));
        }
        if (!iniIso.empty() && iniIso.front() == '"')
            iniIso = iniIso.substr(1, iniIso.size() - 2);
        if (!iniIso.empty())
        {
            // a relative iso= (written by hand) is the build folder's, or the source folder's, not the launcher's cwd
            fs::path isoPath = pathFrom(iniIso);
            std::error_code ec;
            if (isoPath.is_relative())
                for (const fs::path &base : {build, root})
                    if (fs::is_regular_file(base / isoPath, ec))
                    {
                        isoPath = base / isoPath;
                        break;
                    }
            chooseDisc(isoPath);
        }
        if (!disc.ok)
            scanForDisc();
        {
            bool ok = false;
            Json cached = Json::parse(readFile(build / "launcher_state.json"), &ok);
            if (ok && cached.isObject() && !cached["next"].str().empty())
            {
                doctor = cached;
                doctorDone = doctorCached = true;
            }
        }
        refresh();
    }

    void App::refresh()
    {
        if (m_doctor)
            return;
        if (!toolsProblem.empty()) // the scripts aren't there: nothing to run, say why
        {
            doctor = Json();
            doctorError = toolsProblem;
            doctorDone = true;
            return;
        }
        std::vector<std::string> argv = python;
        argv.insert(argv.end(), {"-I", toolPath(root, "doctor.py"), "--json"});
        Process::Options options;
        options.cwd = root;
        options.env = {{"PYTHONUTF8", "1"}, {"PYTHONIOENCODING", "utf-8"}};
        m_doctor = std::make_unique<Process>();
        m_doctorOut.clear();
        std::string error;
        if (!m_doctor->start(argv, options, error))
        {
            doctorError = error;
            m_doctor.reset();
            return;
        }
        doctorRunning = true;
    }

    void App::say(const std::string &text, double now)
    {
        toast = text;
        toastTime = now < 0 ? m_now : now;
    }

    void App::update(double now)
    {
        m_now = now;
        if (m_doctor)
        {
            for (auto &line : m_doctor->takeLines())
                m_doctorOut.push_back(std::move(line));
            if (!m_doctor->running())
            {
                for (auto &line : m_doctor->takeLines())
                    m_doctorOut.push_back(std::move(line));
                bool ok = false;
                for (auto it = m_doctorOut.rbegin(); it != m_doctorOut.rend() && !ok; ++it)
                    if (!it->empty() && (*it)[0] == '{')
                    {
                        Json parsed = Json::parse(*it, &ok);
                        if (ok)
                        {
                            doctor = parsed;
                            std::error_code ec;
                            fs::create_directories(build, ec);
                            std::ofstream(build / "launcher_state.json", std::ios::binary | std::ios::trunc) << *it << '\n';
                        }
                    }
                doctorError.clear();
                if (!ok)
                {
                    doctor = Json(); // no answer: nothing below may read an old or empty one as "missing"
                    doctorError = "tools/doctor.py failed";
                    for (size_t i = m_doctorOut.size() > 12 ? m_doctorOut.size() - 12 : 0; i < m_doctorOut.size(); ++i)
                        doctorError += "\n" + m_doctorOut[i];
                }
                doctorRunning = false;
                doctorDone = true;
                doctorCached = false;
                m_doctor.reset();
            }
        }

        if (task && task->process)
        {
            for (const auto &line : task->process->takeLines())
                handleLine(*task, line);
            if (!task->process->running())
            {
                for (const auto &line : task->process->takeLines())
                    handleLine(*task, line);
                task->exitCode = task->process->exitCode();
                task->process.reset();
                finishTask(*task);
            }
        }

        if (game && gameRunning && !game->running())
        {
            gameExit = game->exitCode();
            gameRunning = false;
            gameEnded = true;
            gameEnd = now;
            game.reset();
        }
    }

    void App::handleLine(Task &t, const std::string &line)
    {
        if (line.rfind(kEventPrefix, 0) == 0)
        {
            bool ok = false;
            const Json e = Json::parse(std::string_view(line).substr(5), &ok);
            if (!ok)
                return;
            if (e.has("stage"))
            {
                if (!t.stages.empty() && t.stages.back().end == 0)
                    t.stages.back().end = m_now;
                t.stages.push_back({e["stage"].str(), e["title"].str(), m_now, 0});
                t.done = t.total = 0;
                t.eta = -1;
                t.note.clear();
            }
            if (e.has("progress"))
            {
                t.done = int(e["progress"].num());
                t.total = int(e["total"].num());
                t.eta = e["eta"].type() == Json::Type::Number ? int(e["eta"].num()) : -1;
                t.note = e["note"].str();
            }
            if (e.has("error") && t.errorCode.empty())
            {
                t.errorCode = e["error"].str();
                t.errorMessage = e["message"].str();
                t.errorLog = e["log"].str();
            }
            if (e.has("result"))
                t.result = e;
            return;
        }
        t.log.push_back(line);
        if (t.log.size() > kLogLines)
            t.log.pop_front();
    }

    void App::finishTask(Task &t)
    {
        t.finished = true;
        t.endTime = m_now;
        if (!t.stages.empty() && t.stages.back().end == 0)
            t.stages.back().end = m_now;
        keepAwake(false);
        if (!t.cancelled && t.exitCode != 0 && t.errorCode.empty())
        {
            t.errorCode = t.kind == "install" ? "install_failed" : "python_failed";
            t.errorMessage = t.title + " stopped (exit code " + std::to_string(t.exitCode) + ")";
        }
        if (t.kind == "install")
        {
            if (t.ok())
            {
                task.reset(); // the folder opens as if the files had always been there
                loadFolder();
            }
            return; // failed: there is nothing to check yet
        }
        if (t.kind == "backup_list" && t.ok())
            backups = t.result["backups"];
        if (t.kind == "backup" && t.ok())
            say("Saves backed up: " + t.result["path"].str());
        if (t.kind == "restore" && t.ok())
            say("Saves restored (the card before it was backed up too)");
        if ((t.kind == "backup_list" || t.kind == "backup" || t.kind == "restore") && t.ok())
            task.reset(); // their results show elsewhere
        refresh();
    }

    void App::runTool(const std::string &kind, const std::string &title, const std::vector<std::string> &args)
    {
        if (busy())
            return;
        task = std::make_unique<Task>();
        task->kind = kind;
        task->title = title;
        task->startTime = m_now;
        std::vector<std::string> argv = python;
        argv.push_back("-I");
        if (kind == "install")
            argv.push_back("-B"); // it runs inside the image: no __pycache__
        argv.insert(argv.end(), args.begin(), args.end());
        Process::Options options;
        options.cwd = root;
        options.env = {{"LCS_PROGRESS", "json"}, {"PYTHONUTF8", "1"}, {"PYTHONIOENCODING", "utf-8"},
                       {"PYTHONUNBUFFERED", "1"}};
        task->process = std::make_unique<Process>();
        std::string error;
        if (!task->process->start(argv, options, error))
        {
            task->process.reset();
            task->errorCode = "python_failed";
            task->errorMessage = error;
            finishTask(*task);
        }
    }

    void App::startBuild()
    {
        std::vector<std::string> args = {toolPath(root, "build.py"), "--recompile-if-needed", pathText(iso), "--install",
                                         "--progress", "json"};
        if (!settings.opt.empty())
            args.insert(args.end(), {"--opt", settings.opt});
        runTool("build", "Building the game", args);
        if (busy())
            keepAwake(true);
    }

    void App::startInstallTools()
    {
        // the distribution's packages, through pkexec (the desktop's password prompt): build.py --install-deps
        runTool("tools", "Installing the packages the build needs", {toolPath(root, "build.py"), "--install-deps", "--progress", "json"});
    }

    void App::startBackup() { runTool("backup", "Backing up your saves", {toolPath(root, "backup.py"), "create"}); }

    void App::startBackupList() { runTool("backup_list", "Listing backups", {toolPath(root, "backup.py"), "list"}); }

    void App::startRestore(const std::string &name)
    {
        runTool("restore", "Restoring saves", {toolPath(root, "backup.py"), "restore", name});
    }

    void App::startReport() { runTool("report", "Making a report", {toolPath(root, "report.py")}); }

    void App::cancelTask()
    {
        if (!busy() || !task->process)
            return;
        task->cancelled = true;
        task->process->kill();
    }

    void App::chooseDisc(const fs::path &chosen, bool byScan)
    {
        std::error_code ec; // absolute: the game starts in a folder of its own
        fs::path path = fs::absolute(chosen, ec).lexically_normal();
        if (ec)
            path = chosen;
        DiscResult result = checkDisc(path);
        if (byScan && !result.ok)
            return;
        iso = path;
        disc = result;
        discChecked = true;
        discFound = byScan;
        if (disc.ok && !writeIsoToIni(path))
            say(std::string("Could not write ") + os::kBuildIni + " - is the folder read-only?");
        if (!byScan)
            refresh();
    }

    void App::scanForDisc()
    {
        for (const fs::path &candidate : discCandidates(root))
        {
            chooseDisc(candidate, true);
            if (disc.ok)
                return;
        }
    }

    bool App::writeIsoToIni(const fs::path &path)
    {
        // the build's own note of the disc (tools/toolchain.py find_iso); the game's settings are play/lcs.ini
        const fs::path ini = build / "lcs.ini";
        std::vector<std::string> lines;
        {
            std::ifstream in(ini);
            std::string line;
            while (std::getline(in, line))
                if (line.rfind("iso=", 0) != 0)
                    lines.push_back(line);
        }
        lines.push_back("iso=" + pathText(path));
        std::error_code ec;
        fs::create_directories(build, ec);
        std::ofstream out(ini, std::ios::trunc | std::ios::binary);
        for (const auto &l : lines)
            out << (l.empty() || l.back() != '\r' ? l : l.substr(0, l.size() - 1)) << "\n";
        return bool(out);
    }

    bool App::play(std::string &error)
    {
        if (gameRunning)
            return true;
        const fs::path exe = playFolder() / os::kGameExe;
        if (!fs::is_regular_file(exe))
        {
            error = std::string(os::kGame) + " isn't there: build the game first";
            return false;
        }
        gameLog = build / "run" / "launcher_game.log";
        std::error_code ec;
        fs::create_directories(gameLog.parent_path(), ec);
        Process::Options options;
        options.cwd = playFolder(); // its settings (lcs.ini) are next to it
        options.env = {{"LCS_DATA_DIR", pathText(savesFolder())}};
        options.outputFile = gameLog;
        options.killOnClose = false; // the game plays on when the launcher closes
        game = std::make_unique<Process>();
        if (!game->start({pathText(exe), pathText(iso)}, options, error))
        {
            game.reset();
            return false;
        }
        gameRunning = true;
        gameEnded = false;
        gameStart = m_now;
        return true;
    }

    std::string App::gameExitText() const
    {
        switch (gameExit)
        {
        case 0: return "";
        case 2: return "The game found no disc image. Choose your disc again.";
        case 3: return "The game could not read the disc image (moved, or on a drive that's gone?).";
        case 4: return "The game says this is not the supported disc (GTA: Liberty City Stories USA, SLUS-21423).";
        case 5: return "The game could not start its window, graphics or sound. Update the graphics driver; "
                       "the log has the details.";
        case 6: return "The graphics card stopped responding, so the game had to close. Update the graphics driver; if "
                       "it keeps happening, lower the internal resolution or undo any overclock.";
        default: break;
        }
#ifdef _WIN32
        if (const unsigned code = static_cast<unsigned>(gameExit); code >= 0xC0000000u)
        {
            char hex[16];
            std::snprintf(hex, sizeof(hex), "0x%08X", code);
            return std::string("The game crashed (") + (code == 0xC0000005u ? "access violation" : hex) +
                   "). The log has the details: please make a report.";
        }
#endif
        // a death by signal N is 128 + N (model/process_posix.cpp)
        if (!os::kWindows && gameExit > 128 && gameExit < 128 + 32)
        {
            const int sig = gameExit - 128;
            const char *what = sig == 11 ? "segmentation fault" : sig == 4 ? "illegal instruction - built for a newer processor?"
                             : sig == 6  ? "aborted" : sig == 7 ? "bus error" : sig == 8 ? "arithmetic error"
                             : sig == 9  ? "killed - out of memory?" : nullptr;
            if (sig == 15 || sig == 2 || sig == 1)
                return "The game was stopped from outside (signal " + std::to_string(sig) + ").";
            const std::string name = what ? std::string(what) : "signal " + std::to_string(sig);
            return "The game crashed (" + name + "). The log has the details: please make a report.";
        }
        return "The game stopped with an error (code " + std::to_string(gameExit) + "). The log has the details.";
    }

    bool App::shortcut(std::string &error)
    {
        const fs::path desktop = knownFolder(Folder::Desktop);
        if (desktop.empty())
        {
            error = "no Desktop folder";
            return false;
        }
        // an AppImage starts from its own file, not from where it is mounted this time
        fs::path target = exePath();
        if (const char *image = std::getenv("APPIMAGE"); image && *image && !payload.empty())
            target = pathFrom(image);
        return createShortcut(desktop / os::kShortcutName, target, root,
                              "GTA: Liberty City Stories (PC port) - launcher", error);
    }

    fs::path App::savesFolder() const
    {
        if (const char *dir = std::getenv("LCS_DATA_DIR"); dir && *dir)
        {
            std::error_code ec;
            const fs::path full = fs::absolute(pathFrom(dir), ec);
            return ec ? pathFrom(dir) : full;
        }
        return root / "userdata";
    }

    std::string App::next() const
    {
        if (!disc.ok)
            return "disc";
        if (doctorFailed())
            return "recheck";
        const std::string n = doctor["next"].str();
        if (n == "disc") // the doctor ran before the disc was chosen
            return doctorDone ? "build" : "";
        return n;
    }

    void App::loadSettings()
    {
        std::ifstream in(build / "launcher.ini");
        std::string line;
        while (std::getline(in, line))
        {
            line = trim(line);
            const size_t eq = line.find('=');
            if (eq == std::string::npos)
                continue;
            const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
            if (key == "after_launch" && (value == "minimize" || value == "close" || value == "stay"))
                settings.afterLaunch = value;
            else if (key == "opt" && (value.empty() || value == "lto" || value == "none" || value == "pgo"))
                settings.opt = value;
            else if (key == "theme" && (value == "system" || value == "light" || value == "dark"))
                settings.theme = value;
            else if (key == "reduce_motion")
                settings.reduceMotion = value == "1";
        }
    }

    void App::saveSettings()
    {
        std::error_code ec;
        fs::create_directories(build, ec);
        std::ofstream out(build / "launcher.ini", std::ios::trunc | std::ios::binary);
        out << "# the launcher's own settings (the game's are in play/lcs.ini)\n"
            << "after_launch=" << settings.afterLaunch << "\n"
            << "opt=" << settings.opt << "\n"
            << "theme=" << settings.theme << "\n"
            << "reduce_motion=" << (settings.reduceMotion ? 1 : 0) << "\n";
    }
}
