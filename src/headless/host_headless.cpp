// The windowless host (CMake -DLCS_HEADLESS=ON): platform.h, presenter.h and what gs_hw.cpp links of the RHI, without
// SDL, Dear ImGui or a graphics API. The game's picture comes from the software GS and is kept in memory, for the
// control channel's screenshots. No sound, no physical input. For boot tests; not a way to play.
#include "platform/platform.h"
#include "render/gs_shaders.h"
#include "render/presenter.h"
#include "rhi/rhi.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstring>
#include <mutex>
#include <thread>

namespace platform
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        std::atomic<bool> g_ready{false}, g_quit{false};
        std::atomic<double> g_rate{60.0};
        std::atomic<int64_t> g_snapshotNs{0};
        int g_width = 640, g_height = 448;
        Clock::time_point g_next;
        bool g_slept = false;
    }

    void setStartPlacement(const WindowPlacement &) {}
    void onPlacementChanged(PlacementChanged) {}
    void setFullscreen(bool) {}
    bool fullscreen() { return false; }
    bool init(const WindowDesc &desc)
    {
        g_width = desc.width;
        g_height = desc.height;
        g_next = Clock::now();
        std::signal(SIGTERM, [](int) { g_quit.store(true); });
        std::signal(SIGINT, [](int) { g_quit.store(true); });
        g_ready.store(true);
        return true;
    }
    void shutdown() { g_ready.store(false); }
    bool ready() { return g_ready.load(); }
    void *nativeWindow() { return nullptr; }
    bool windowHidden() { return true; }
    void *metalLayer() { return nullptr; }
    const char *const *vulkanInstanceExtensions(uint32_t *count)
    {
        *count = 0;
        return nullptr;
    }
    bool vulkanCreateSurface(void *, uint64_t *) { return false; }

    void pumpEvents(bool) { g_snapshotNs.store(Clock::now().time_since_epoch().count()); }
    int64_t inputSnapshotNs() { return g_snapshotNs.load(); }
    bool quitRequested() { return g_quit.load(); }
    void requestQuit() { g_quit.store(true); }
    void beginFrame() {}
    void endUiFrame() {}
    void waitNextFrame()
    {
        const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / g_rate.load()));
        g_next += period;
        const auto now = Clock::now();
        g_slept = g_next > now;
        if (g_slept)
            std::this_thread::sleep_until(g_next);
        else
            g_next = now; // late: carry on from here instead of catching up
    }
    void setFrameLead(uint64_t, FrameLead) {}
    bool frameLeadRan() { return false; }
    bool frameSlept() { return g_slept; }
    void setFrameRate(double hz) { g_rate.store(hz > 0.0 ? hz : 60.0); }
    double displayRefreshHz() { return 60.0; }
    void delayPrecise(uint64_t ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); }

    void windowSize(int &width, int &height)
    {
        width = g_width;
        height = g_height;
    }
    void monitorSize(int &width, int &height) { width = height = 0; }
    bool windowFocused() { return false; }

    bool keyDown(int) { return false; }
    bool keyPressed(int) { return false; }
    bool mouseDown(MouseButton) { return false; }
    bool mousePosition(float &, float &) { return false; }
    bool gamepadConnected() { return false; }
    bool gamepadButton(GamepadButton) { return false; }
    float gamepadAxis(GamepadAxis) { return 0.0f; }
    const char *gamepadName() { return ""; }
    GamepadFamily gamepadFamily() { return GamepadFamily::None; }
    void gamepadRumble(float, float) {}
    void setMouseCaptured(bool) {}
    bool mouseCaptured() { return false; }
    void takeMouseMotion(float &dx, float &dy) { dx = dy = 0.0f; }

    bool audioAvailable() { return false; }
    bool audioOpen(uint32_t, uint32_t, AudioFill) { return false; }
    void audioClose() {}
}

namespace rhi
{
    const char *backendName(Backend) { return "none (windowless build)"; }
}

namespace render
{
    const GsShaders &gsShaders(rhi::Backend)
    {
        static const GsShaders none;
        return none;
    }
}

namespace present
{
    namespace
    {
        struct CpuTexture final : rhi::Texture
        {
            CpuTexture(int width, int height) : pixels(static_cast<size_t>(width) * height) {}
            std::vector<uint32_t> pixels; // RGBA8, as uploaded
        };
        std::atomic<float> g_aspect{4.0f / 3.0f};
        bool g_lost = false;

        const CpuTexture *cpu(const Picture &picture) { return static_cast<const CpuTexture *>(picture.texture.get()); }
    }

    void setBackend(int) {}
    int backend() { return static_cast<int>(rhi::Backend::Null); }
    bool backendNeedsVulkanWindow() { return false; }
    void setGpu(int) {}
    bool init(int, int) { return true; }
    void shutdown() {}
    rhi::Device *device() { return nullptr; }

    Picture createPicture(int width, int height, bool linear)
    {
        Picture p;
        p.width = std::max(width, 1);
        p.height = std::max(height, 1);
        p.linear = linear;
        p.texture = std::make_shared<CpuTexture>(p.width, p.height);
        return p;
    }
    void updatePicture(const Picture &picture, const void *rgba)
    {
        auto &pixels = static_cast<CpuTexture *>(picture.texture.get())->pixels;
        std::memcpy(pixels.data(), rgba, pixels.size() * sizeof(uint32_t));
    }

    void beginFrame() {}
    void drawWindow(const Picture &, int, int, float, int, int, float) {}
    void present() {}
    bool deviceLost() { return g_lost; }
    void simulateDeviceLost() { g_lost = true; }
    void setFrameInputTime(int64_t) {}
    void setPresentMode(int) {}

    void fitRect(float aspect, float frameAspect, float width, float height, float &x0, float &y0, float &w, float &h)
    {
        float fw = width, fh = height;
        if (frameAspect > 0.0f && fw / frameAspect <= height)
            fh = fw / frameAspect;
        else if (frameAspect > 0.0f)
            fw = fh * frameAspect;
        w = fw;
        h = aspect > 0.0f ? w / aspect : fh;
        if (h > fh)
        {
            h = fh;
            w = h * aspect;
        }
        x0 = (width - w) * 0.5f;
        y0 = (height - h) * 0.5f;
    }

    bool capture(const Picture &picture, int srcWidth, int srcHeight, float aspect, int width, int height, std::vector<uint8_t> &rgb,
                 float frameAspect)
    {
        if (!picture.texture || width <= 0 || height <= 0)
            return false;
        srcWidth = std::clamp(srcWidth, 1, picture.width);
        srcHeight = std::clamp(srcHeight, 1, picture.height);
        const std::vector<uint32_t> &pixels = cpu(picture)->pixels;
        float x0, y0, w, h;
        fitRect(aspect, frameAspect, static_cast<float>(width), static_cast<float>(height), x0, y0, w, h);
        rgb.assign(static_cast<size_t>(width) * height * 3, 0);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const float u = (x + 0.5f - x0) / w, v = (y + 0.5f - y0) / h;
                if (u < 0.0f || u >= 1.0f || v < 0.0f || v >= 1.0f)
                    continue;
                const size_t from = static_cast<size_t>(v * srcHeight) * picture.width + static_cast<size_t>(u * srcWidth);
                std::memcpy(&rgb[(static_cast<size_t>(y) * width + x) * 3], &pixels[from], 3);
            }
        return true;
    }

    bool frameLuma(const Picture &picture, int srcWidth, int srcHeight, float &mean)
    {
        constexpr int kW = 32, kH = 24;
        std::vector<uint8_t> rgb;
        if (!capture(picture, srcWidth, srcHeight, 4.0f / 3.0f, kW, kH, rgb, 0.0f))
            return false;
        double sum = 0.0;
        int n = 0;
        for (int y = kH / 4; y < kH * 4 / 5; ++y) // the middle: the HUD stays out
            for (int x = kW / 5; x < kW * 4 / 5; ++x, ++n)
            {
                const uint8_t *px = &rgb[(y * kW + x) * 3];
                sum += 0.299 * px[0] + 0.587 * px[1] + 0.114 * px[2];
            }
        mean = static_cast<float>(sum / n);
        return true;
    }

    void setDisplayAspect(float aspect) { g_aspect.store(aspect); }
    float displayAspect(bool showing3d) { return showing3d ? g_aspect.load() : 4.0f / 3.0f; }
}
