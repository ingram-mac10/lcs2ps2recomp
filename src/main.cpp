// GTA: Liberty City Stories (PS2, USA) - finds the disc image, checks it holds the supported executable, maps it as
// cdrom0: and boots the recompiled game. Origin: THIRD_PARTY.md.
//
//   lcs [path/to/disc.iso]
//
// Without an argument: "iso=" in lcs.ini next to the program, then the first .iso with the supported executable in the
// program's folder or the current one. LCS_DATA_DIR: another folder for saves and the cached executable.
#include "ps2_runtime.h"
#include "Stubs/MemoryCard.h"
#include "runtime/gs/gs_hw.h"
#include "runtime/ps2_audio_out.h"
#include "runtime/ps2_control.h"
#include "runtime/ps2_disc_image.h"
#include "runtime/ps2_perf.h"

#include "debug/crash.h"
#include "debug/host_watch.h"
#include "debug/profiler.h"
#include "debug/watchdog.h"
#include "disc/iso_image.h"
#include "disc/lcs_disc_id.h"
#include "game/lcs_display.h"
#include "game/lcs_hle_world.h"
#include "game/lcs_hud.h"
#include "game/lcs_input.h"
#include "game/lcs_trainer.h"
#include "game/lcs_volume.h"
#include "game/lcs_movie.h"
#include "platform/platform.h"
#include "render/presenter.h"
#include "settings/definitions.h"
#include "settings/settings.h"
#include "util/old_env.h"
#include "util/set_env.h"
#include "util/sha1.h"
#if !defined(LCS_HEADLESS)
#include "rhi/rhi.h"
#include <imgui.h>
#include "ui/settings_menu.h"
#include "ui/trainer_menu.h"
#endif

#include <cfloat>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace lcs
{
    void configureWatch(uint8_t *rdram); // debug/watch.cpp
}
namespace lcs
{
    void addMemoryCommands(uint8_t *rdram); // debug/memory_commands.cpp
}

namespace
{
    using namespace lcs::disc;

    class MappedDisc final : public IPS2DiscImage
    {
    public:
        explicit MappedDisc(const lcs::IsoImage &iso) : m_iso(iso) {}

        bool findFile(std::string_view ps2Path, uint32_t &lsn, uint32_t &sizeBytes, bool &isDirectory) const override
        {
            lcs::IsoEntry entry;
            if (!m_iso.find(ps2Path, entry))
                return false;
            lsn = entry.lba;
            sizeBytes = entry.size;
            isDirectory = entry.isDirectory;
            return true;
        }

        bool readBytes(uint64_t offset, size_t byteCount, void *destination) const override
        {
            return m_iso.readBytes(offset, byteCount, destination);
        }

        uint32_t totalSectors() const override { return m_iso.totalSectors(); }

        bool listDirectory(std::string_view ps2Path, std::vector<DirEntry> &out) const override
        {
            const lcs::IsoImage::Children *kids = m_iso.children(ps2Path);
            if (!kids)
                return false;
            out.clear();
            out.reserve(kids->size());
            for (const auto &[name, entry] : *kids)
                out.push_back(DirEntry{name, entry.lba, entry.size, entry.isDirectory});
            return true;
        }

    private:
        const lcs::IsoImage &m_iso;
    };

    fs::path exeDirectory()
    {
#ifdef _WIN32
        std::wstring buffer(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
            if (n == 0)
                return fs::current_path();
            if (n < buffer.size())
                return fs::path(buffer.substr(0, n)).parent_path();
            buffer.resize(buffer.size() * 2);
        }
#else
        std::error_code ec;
        const fs::path self = fs::read_symlink("/proc/self/exe", ec);
        return !ec && !self.empty() ? self.parent_path() : fs::current_path();
#endif
    }

    fs::path dataDirectory()
    {
        if (const char *dir = std::getenv("LCS_DATA_DIR"); dir && *dir)
            return fs::path(dir);
#ifdef _WIN32
        // play\lcs.exe started by itself: the saves the launcher uses, when they are there
        std::error_code ec;
        if (const fs::path beside = exeDirectory().parent_path() / "userdata"; fs::is_directory(beside, ec))
            return beside;
        if (const char *local = std::getenv("LOCALAPPDATA"); local && *local)
            return fs::path(local) / "lcs2ps2recomp" / "userdata";
#endif
        if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg == '/') // absolute only (the XDG spec)
            return fs::path(xdg) / "LCSRecomp";
        if (const char *home = std::getenv("HOME"); home && *home == '/')
            return fs::path(home) / ".local/share/LCSRecomp";
        return exeDirectory() / "userdata";
    }

    fs::path isoFromIni(const fs::path &ini)
    {
        std::ifstream in(ini);
        std::string line;
        while (std::getline(in, line))
        {
            if (line.rfind("iso=", 0) != 0)
                continue;
            std::string value = line.substr(4);
            while (!value.empty() && (value.back() == '\r' || value.back() == ' ' || value.back() == '"'))
                value.pop_back();
            if (!value.empty() && value.front() == '"')
                value.erase(0, 1);
            return fs::path(value);
        }
        return {};
    }

    // Other releases may lie beside it: only an image with the supported executable's name counts.
    fs::path firstIsoIn(const fs::path &dir)
    {
        std::error_code ec;
        for (const auto &entry : fs::directory_iterator(dir, ec))
        {
            std::string ext = entry.path().extension().string();
            for (char &c : ext)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext != ".iso" || !entry.is_regular_file(ec))
                continue;
            lcs::IsoImage iso;
            lcs::IsoEntry elf;
            if (iso.open(entry.path()) && iso.find(kElfName, elf))
                return entry.path();
        }
        return {};
    }

    fs::path locateIso(int argc, char *argv[])
    {
        if (argc >= 2 && argv[1] && argv[1][0])
            return fs::path(argv[1]);
        if (fs::path p = isoFromIni(exeDirectory() / "lcs.ini"); !p.empty())
            return p;
#ifdef _WIN32
        // play\lcs.exe started by itself: the disc the launcher built it from
        if (fs::path p = isoFromIni(exeDirectory().parent_path() / "build" / "lcs.ini"); !p.empty())
            return p;
#endif
        if (fs::path p = firstIsoIn(exeDirectory()); !p.empty())
            return p;
        return firstIsoIn(fs::current_path());
    }

    // Writes the guest ELF from the disc into the cache folder (the runtime loads it from a file). kExitOk, or the exit
    // code for the failure with `error` set.
    int stageElf(const lcs::IsoImage &iso, const fs::path &out, std::string &error)
    {
        lcs::IsoEntry entry;
        if (!iso.find(kElfName, entry))
        {
            error = std::string(kElfName) + " not found: this is not GTA: Liberty City Stories (USA)";
            return kExitWrongDisc;
        }
        std::vector<uint8_t> elf(entry.size);
        if (!iso.readBytes(uint64_t(entry.lba) * lcs::IsoImage::kSectorSize, elf.size(), elf.data()))
        {
            error = std::string("cannot read ") + kElfName;
            return kExitDiscUnreadable;
        }
        if (const std::string sha1 = lcs::sha1Hex(elf.data(), elf.size()); sha1 != kElfSha1)
        {
            error = "unsupported game build (executable sha1 " + sha1 + ")";
            return kExitWrongDisc;
        }
        // written every time: a damaged cached copy must not be what runs
        std::error_code ec;
        fs::create_directories(out.parent_path(), ec);
        std::ofstream file(out, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char *>(elf.data()), static_cast<std::streamsize>(elf.size()));
        file.close();
        if (!file)
        {
            error = "cannot write " + out.string();
            return kExitError;
        }
        return kExitOk;
    }

    void applyVolume(int)
    {
        const auto gain = [](int percent) { return (percent / 100.0f) * (percent / 100.0f); }; // even steps to the ear
        ps2AudioSetVolume(gain(settings::value("audio.volume")), gain(settings::value("audio.movie_volume")));
    }

    // display.aspect: 43, 1610, 169, 219, 329, or 0 = the window's shape (4:3 to 32:9)
    float g_aspect = 0.0f;
    float aspectFor(int code)
    {
        constexpr float kNarrowest = 4.0f / 3.0f, kWidest = 32.0f / 9.0f;
        if (code == 0)
        {
            int w = 0, h = 0;
            platform::windowSize(w, h);
            if (w > 0 && h > 0)
                return std::clamp(static_cast<float>(w) / static_cast<float>(h), kNarrowest, kWidest);
            return g_aspect > 0.0f ? g_aspect : kNarrowest;
        }
        return code == 1610 ? 1.6f : code == 169 ? 16.0f / 9.0f : code == 219 ? 21.0f / 9.0f : code == 329 ? kWidest : kNarrowest;
    }

    // The presenter's shape, the game camera's width (game/lcs_display.h) and where the HUD goes (game/lcs_hud.h):
    // display.hud 0 at 4:3 in the middle, 1 stretched with the picture, 2 at the screen's edges
    int g_hud = -1;
    void applyAspect()
    {
        const float aspect = aspectFor(settings::value("display.aspect")), wider = aspect / (4.0f / 3.0f);
        const int hud = settings::value("display.hud");
        if (aspect == g_aspect && hud == g_hud)
            return;
        g_aspect = aspect;
        g_hud = hud;
        const float squeeze = hud == 1 ? 1.0f : 1.0f / wider;
        present::setDisplayAspect(aspect);
        lcs::setAspectWidening(wider);
        gsHwSetAspectWidening(wider);
        gsHwSetHudSqueeze(squeeze);
        lcs::setHudSqueeze(squeeze);
        lcs::setHudEdges(hud == 2);
        std::fprintf(stderr, "[settings] picture shape %.3f, HUD %d\n", aspect, hud);
    }

    // The bars are part of the PS2's 4:3 picture: they can only go in a wider one.
    bool barsLocked() { return settings::value("display.aspect") == 43; }
    void applyBars() { lcs::setCutsceneBars(barsLocked() || settings::value("display.cutscene_bars") != 0); }

    std::string renderSizeText()
    {
        uint32_t w = 0, h = 0;
        gsHwRenderSize(w, h);
        return w && h ? "The city is drawn at " + std::to_string(w) + "x" + std::to_string(h) : std::string();
    }

#if !defined(LCS_HEADLESS)
    // Alt+Enter; Enter is only a key of the pause menu, which leaves it alone while Alt is held
    void altEnter()
    {
        const auto down = [](int k) { return platform::keyDown(k) || ps2control::keyDown(k); };
        const auto pressed = [](int k) { return platform::keyPressed(k) || ps2control::keyPressed(k); };
        if (!(down(platform::KEY_LEFT_ALT) || down(platform::KEY_RIGHT_ALT)) ||
            !(pressed(platform::KEY_ENTER) || pressed(platform::KEY_KP_ENTER)))
            return;
        const int next = platform::fullscreen() ? 0 : 1;
        if (!settings::set("display.window", next))
            platform::setFullscreen(next != 0);
        std::fprintf(stderr, "[settings] Alt+Enter: %s\n", next ? "full screen" : "windowed");
    }

    // Display > Show frame rate: the game's pictures a second, counted over half a second
    void drawFrameRate()
    {
        const int corner = settings::value("display.fps_counter");
        if (corner == 0)
            return;
        static auto since = std::chrono::steady_clock::now();
        static uint64_t before = lcs::pictures();
        static float fps = 0.0f;
        const auto now = std::chrono::steady_clock::now();
        if (const double seconds = std::chrono::duration<double>(now - since).count(); seconds >= 0.5)
        {
            const uint64_t pictures = lcs::pictures();
            fps = static_cast<float>((pictures - before) / seconds);
            before = pictures;
            since = now;
        }
        char text[32];
        std::snprintf(text, sizeof(text), "%.0f fps", fps);
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        const float size = std::max(16.0f, vp->Size.y / 40.0f), margin = size * 0.6f;
        const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
        const float x = corner % 2 ? vp->Pos.x + margin : vp->Pos.x + vp->Size.x - margin - extent.x;
        const float y = corner <= 2 ? vp->Pos.y + margin : vp->Pos.y + vp->Size.y - margin - extent.y;
        ImDrawList *draw = ImGui::GetForegroundDrawList();
        draw->AddText(ImGui::GetFont(), size, ImVec2(x + 1.5f, y + 1.5f), IM_COL32(0, 0, 0, 200), text);
        draw->AddText(ImGui::GetFont(), size, ImVec2(x, y), IM_COL32(255, 255, 160, 255), text);
    }
#endif

    // Every setting (settings/definitions.cpp) and what it does here
    void registerSettings()
    {
        using settings::handle;
        std::vector<settings::Choice> gpus;
#if !defined(LCS_HEADLESS)
        for (const rhi::Gpu &g : rhi::listGpus())
            gpus.push_back({g.name + (g.integrated ? " (integrated)" : ""), g.id});
        ui::setSettingsPageNote("Graphics", renderSizeText);
#endif
        settings::defineAll(gpus);
        handle("display.window", [](int v) { platform::setFullscreen(v != 0); }, [] { return platform::fullscreen() ? 1 : 0; });
        handle("display.aspect", [](int) { applyAspect(); });
        handle("display.hud", [](int) { applyAspect(); });
        handle("display.cutscene_bars", [](int) { applyBars(); });
        handle("display.fps", [](int v) { lcs::setSixtyFps(v == 60); });
        handle("display.vsync", [](int v) { present::setPresentMode(v); });
#if !defined(LCS_HEADLESS)
        handle("display.gpu", [](int v) { present::setGpu(v); });
#endif
        handle("display.scale", [](int v) { gsHwSetInternalScale(static_cast<uint32_t>(v)); });
        handle("display.msaa", [](int v) { setenv("PS2X_HW_MSAA", std::to_string(v).c_str(), 1); });
        handle("display.aniso", [](int v) { setenv("PS2X_HW_ANISO", std::to_string(v).c_str(), 1); });
        handle("display.direct_drawing", [](int v) { lcs::hleworld::setDirectDrawing(v != 0); });
        handle("audio.volume", applyVolume);
        handle("audio.movie_volume", applyVolume);
        handle("audio.output", [](int v) { ps2AudioSetOutputMode(v); });
        handle("game.skip_movies", [](int v) { lcs::setSkipIntroMovies(v != 0); });
        handle("advanced.perf_overlay", [](int v) { ps2perf::setOverlay(v != 0); }, [] { return ps2perf::overlayOn() ? 1 : 0; });
        lcs::volume::attachSettings();
        lcs::input::attachSettings();
    }
    // "set <key> <value>" (tests): applied on the main thread, as the menu does
    std::mutex g_wantedMutex;
    std::vector<std::pair<std::string, int>> g_wanted;
    void applyWanted()
    {
        std::vector<std::pair<std::string, int>> wanted;
        {
            std::lock_guard<std::mutex> lock(g_wantedMutex);
            wanted.swap(g_wanted);
        }
        for (const auto &[key, value] : wanted)
        {
            bool pressed = false; // a button of the menu
            for (const settings::Spec &s : settings::all())
                if (s.key == key && s.type == settings::Type::Action)
                    s.onChange(value), pressed = true;
            if (pressed)
                continue;
            std::fprintf(stderr, "[settings] %s = %d%s\n", key.c_str(), value, settings::set(key, value) ? "" : " refused");
        }
    }

    // The launcher may change settings while the game runs
    void pollSettingsFile()
    {
        static auto next = std::chrono::steady_clock::now();
        if (const auto now = std::chrono::steady_clock::now(); now >= next)
        {
            next = now + std::chrono::milliseconds(500);
            settings::poll();
        }
    }

    [[noreturn]] void leave(int code)
    {
        std::cout.flush();
        std::cerr.flush();
        std::_Exit(code);
    }
}

int main(int argc, char *argv[])
{
    lcs::adoptOldEnvironment();
    lcs::installCrashHandlers();
    try
    {
        // Which GS renderer (PS2X_GS overrides): the graphics card's with a window, the software one without.
#if defined(LCS_HEADLESS)
        setenv("PS2X_GS", "cpu", 0);
#else
        setenv("PS2X_GS", "hw", 0);
#endif
        registerSettings();
        settings::load(exeDirectory() / "lcs.ini");
        if (const char *keep = std::getenv("LCS_KEEP_SETTINGS"); ps2control::hiddenMode() || (keep && keep[0] == '1'))
            settings::keepFile(); // a test run never changes the player's settings
        settings::applyAll();

        const fs::path isoPath = locateIso(argc, argv);
        if (isoPath.empty())
        {
            std::cerr << "No disc image found. Pass your Liberty City Stories (USA) .iso as the first argument, or put\n"
                         "iso=<path> in lcs.ini next to the program."
                      << std::endl;
            return kExitNoDisc;
        }
        lcs::IsoImage iso;
        if (!iso.open(isoPath))
        {
            std::cerr << "Cannot read disc image " << isoPath.string() << ": " << iso.error() << std::endl;
            return kExitDiscUnreadable;
        }
        const fs::path data = dataDirectory();
        const fs::path elfPath = data / "cache" / kElfName;
        std::string error;
        if (const int code = stageElf(iso, elfPath, error))
        {
            std::cerr << error << std::endl;
            return code;
        }
        MappedDisc disc(iso);
        ps2_disc::setImage(&disc);
        if (lcs::IsoEntry scm; iso.find("DATA/MAIN.SCM", scm)) // the trainer's mission list
        {
            std::vector<uint8_t> bytes(scm.size);
            if (iso.readBytes(uint64_t{scm.lba} * lcs::IsoImage::kSectorSize, bytes.size(), bytes.data()))
                lcs::trainer::setMissionScript(bytes);
        }

        // the memory card in our data folder from the start: the runtime's default is the working directory
        {
            PS2Runtime::IoPaths early = PS2Runtime::getIoPaths();
            early.mcRoot = data / "mc0";
            PS2Runtime::setIoPaths(early);
        }

        PS2Runtime runtime;
#if !defined(LCS_HEADLESS)
        // the settings menu draws in the runtime's UI hook (registered before initialize(), which runs the init hook)
        runtime.setDebugUiCallbacks([](PS2Runtime &, void *) {},
                                    [](PS2Runtime &, void *) {
                                        pollSettingsFile();
                                        applyWanted();
                                        altEnter();
                                        applyAspect(); // "Match window" follows the window
                                        applyBars();
                                        ui::drawSettingsMenu();
                                        ui::drawTrainerMenu();
                                        ps2control::setGameInputBlocked(ui::settingsMenuBlocksInput() || ui::trainerMenuBlocksInput());
                                        lcs::input::onHostFrame(ui::settingsMenuOpen() || ui::trainerMenuOpen());
                                        lcs::volume::onHostFrame();
                                        drawFrameRate();
                                    },
                                    nullptr, nullptr);
#endif
        if (!runtime.initialize(kTitle))
        {
            std::cerr << "Failed to initialize runtime" << std::endl;
            return kExitInitFailed;
        }
        if (!runtime.loadELF(elfPath.string()))
        {
            std::cerr << "Failed to load " << elfPath.string() << std::endl;
            leave(kExitError);
        }

        // loadELF points every root at the cache folder; keep saves in our data folder and route cdrom0: through the
        // mapped disc (cdImage is used by the IOP fallback)
        PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
        paths.cdImage = isoPath;
        paths.mcRoot = data / "mc0";
        PS2Runtime::setIoPaths(paths);

        lcs::configureWatch(runtime.memory().getRDRAM());
        lcs::configureHostWatch(runtime.memory().getRDRAM());
        lcs::addMemoryCommands(runtime.memory().getRDRAM());
        lcs::trainer::addCommand();
        lcs::input::install(runtime); // the player's bindings feed the pad
        ps2control::addCommand("set", [](const std::string &args, ps2control::Reply reply) {
            std::istringstream in(args);
            std::string key;
            int value = 0;
            if (!(in >> key >> value) || !ps2control::hiddenMode())
                return reply("error usage (hidden runs): set <key> <value>");
            std::lock_guard<std::mutex> lock(g_wantedMutex);
            g_wanted.emplace_back(key, value);
            reply("ok");
        });
#if !defined(LCS_HEADLESS)
        ui::setQuitGame([] { platform::requestQuit(); }, [] { return ps2_stubs::memoryCardBusy(); });
        // "ui key <ImGui key name>", "ui move X Y", "ui click X Y": input for the menu in hidden test runs;
        // "ui card": is the memory card in use
        ps2control::addCommand("ui", [](const std::string &args, ps2control::Reply reply) {
            std::istringstream in(args);
            std::string verb, name;
            in >> verb;
            ImGuiIO &io = ImGui::GetIO();
            if (!ps2control::hiddenMode())
                return reply("error hidden runs only");
            if (verb == "state")
            {
                char text[160];
                std::snprintf(text, sizeof(text), "ok mouse %.0f %.0f display %.0f %.0f flags %x capture %d hovered %d", io.MousePos.x, io.MousePos.y,
                              io.DisplaySize.x, io.DisplaySize.y, io.ConfigFlags, io.WantCaptureMouse, ImGui::IsAnyItemHovered());
                return reply(text);
            }
            if (verb == "card")
                return reply(ps2_stubs::memoryCardBusy() ? "ok busy" : "ok idle");
            if (verb == "key" && in >> name)
            {
                for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
                    if (name == ImGui::GetKeyName(static_cast<ImGuiKey>(k)))
                    {
                        io.AddKeyEvent(static_cast<ImGuiKey>(k), true);
                        io.AddKeyEvent(static_cast<ImGuiKey>(k), false);
                        return reply("ok");
                    }
                return reply("error unknown key");
            }
            float x = 0, y = 0;
            in >> x >> y;
            io.AddMousePosEvent(x, y);
            if (verb == "click")
            {
                io.AddMouseButtonEvent(0, true);
                io.AddMouseButtonEvent(0, false);
            }
            reply("ok");
        });
        // "menu <page>" opens the settings menu in hidden test runs, "menu close" closes it
        ps2control::addCommand("menu", [](const std::string &args, ps2control::Reply reply) {
            if (args == "close")
                ui::closeSettingsMenu();
            else
                ui::openSettingsMenu(args);
            reply("ok");
        });
#endif
        lcs::startWatchdog(runtime);
        lcs::startProfiler(runtime);
        runtime.run();
        leave(present::deviceLost() ? kExitDeviceLost : kExitOk);
    }
    catch (const std::exception &e)
    {
        std::cerr << "[main] fatal exception: " << e.what() << std::endl;
    }
    leave(kExitError);
}
