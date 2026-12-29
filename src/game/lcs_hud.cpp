// See lcs_hud.h. The method is imported (THIRD_PARTY.md); the functions are LCS's own.
//
// RwIm2D (FUN_002B1A70 plain, FUN_002B1AD0 indexed) takes 16-byte vertices: u, v (u16), RGBA (bytes), x, y (s16 pixels in
// 640x448), z (u32). What is drawn from CHud::Draw's or the menu's entry to the frame's end is collected, grouped into
// elements and given a place; the renderer asks classify() about each 2D primitive it gets and finds it by its corners.
// Text comes as one batch for the whole screen (FUN_00320CB0), four corners a letter: each letter is grouped by itself.
#include "game/lcs_hud.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/gs/gs_hw.h"
#include "runtime/ps2_render_worker.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <numeric>
#include <unordered_map>
#include <vector>

namespace lcs
{
    namespace
    {
        constexpr uint32_t kRamSize = 0x02000000u, kRamMask = kRamSize - 1u;
        constexpr uint32_t kIm2D = 0x002B1A70u;          // (primitive, vertices, count)
        constexpr uint32_t kIm2DIndexed = 0x002B1AD0u;   // (primitive, vertices, count, indices, index count)
        constexpr uint32_t kGlyphVertices = 0x006239E0u; // the text batch's
        constexpr uint32_t kRenderState = 0x00144B58u;   // RwRenderStateSet(state, value); 6 = the depth test
        constexpr uint32_t kHudDraw = 0x0023F438u, kMenuDraw = 0x00339200u;
        constexpr uint32_t kRadarMap = 0x00115AE0u, kRadarBlips = 0x00117C08u;
        constexpr uint32_t kDrawRect = 0x003219C0u; // CSprite2d::DrawRect(rectangle, colour, scaled): 480x272 units
        constexpr uint32_t kMaskLeftReturn = 0x0023FB7Cu, kMaskRightReturn = 0x0023FBC8u; // the sniper scope's side bars
        constexpr uint32_t kCutsceneBars = 0x0028CF08u; // CCamera::DrawBordersForWideScreen: draws nothing else
        constexpr uint32_t kFarZ = 0x00FFFFFEu;         // the HUD's depth; the renderer knows 2D by it

        PS2Runtime::RecompiledFunction g_im2d, g_im2dIndexed, g_renderState, g_hudDraw, g_menuDraw, g_radarMap, g_radarBlips,
            g_drawRect, g_cutsceneBarsDraw;

        enum class Part : uint8_t
        {
            Other,
            Radar,   // always the left edge: its map tiles reach far past its circle
            MaskBar, // the scope's side bar, widened to the screen's edge
        };
        struct Piece
        {
            float x0, y0, x1, y1;
            uint32_t firstKey, keyCount;
            bool menu;
            Part part;
        };
        // game thread
        bool g_inHud = false, g_inMenu = false, g_inRadar = false, g_maskBar = false, g_depthTest = true;
        std::vector<Piece> g_pieces;
        std::vector<uint32_t> g_keys;
        int g_trace = 0; // LCS_TRACE_HUD=<n>: the elements of every 200th frame, n times
        uint32_t g_frames = 0;

        std::atomic<bool> g_edges{false}, g_bars{true};
        std::atomic<float> g_squeeze{1.0f};
        bool g_native = false;

        using Places = std::unordered_map<uint32_t, uint8_t>;
        std::shared_ptr<const Places> g_places = std::make_shared<Places>(); // the GS side's

        uint32_t keyOf(int x, int y) { return uint32_t(uint16_t(x)) | (uint32_t(uint16_t(y)) << 16); }

        void capture(uint8_t *rdram, R5900Context *ctx)
        {
            const bool mask = g_maskBar;
            g_maskBar = false;
            const uint32_t at = GPR_U32(ctx, 5) & kRamMask, count = GPR_U32(ctx, 6);
            if (!(g_inHud || g_inMenu) || !count || count > 4096u || at + count * 16u > kRamSize || g_pieces.size() > 8192u)
                return;
            const uint32_t each = at == kGlyphVertices ? 4u : count;
            for (uint32_t first = 0; first < count; first += each)
            {
                const uint32_t n = std::min(each, count - first);
                Piece p{1e9f, 1e9f, -1e9f, -1e9f, static_cast<uint32_t>(g_keys.size()), n, g_inMenu,
                        mask ? Part::MaskBar : g_inRadar ? Part::Radar : Part::Other};
                for (uint32_t i = 0; i < n; ++i)
                {
                    uint8_t *vertex = rdram + at + (first + i) * 16u;
                    int16_t xy[2];
                    std::memcpy(xy, vertex + 8, 4);
                    p.x0 = std::min<float>(p.x0, xy[0]);
                    p.x1 = std::max<float>(p.x1, xy[0]);
                    p.y0 = std::min<float>(p.y0, xy[1]);
                    p.y1 = std::max<float>(p.y1, xy[1]);
                    g_keys.push_back(keyOf(xy[0], xy[1]));
                    if (g_inHud && !g_depthTest) // some sprites come at a depth of their own; without a test it changes nothing
                        std::memcpy(vertex + 12, &kFarZ, 4);
                }
                g_pieces.push_back(p);
            }
        }

        // Pieces closer than the gap between words are one element (a line of text; the clock, weapon and money), placed by
        // where it is on the 4:3 screen: at the left or right edge when it is off to that side, else in the middle. Full-width
        // pieces (fades) stretch. Menus stay as laid out.
        void place()
        {
            const uint32_t n = static_cast<uint32_t>(g_pieces.size());
            std::vector<uint32_t> parent(n), order(n);
            std::iota(parent.begin(), parent.end(), 0u);
            std::iota(order.begin(), order.end(), 0u);
            const auto root = [&](uint32_t i) {
                while (parent[i] != i)
                    i = parent[i] = parent[parent[i]];
                return i;
            };
            const auto full = [](const Piece &p) { return p.x0 <= 1.0f && p.x1 >= 639.0f; };
            const auto alone = [&](const Piece &p) { return full(p) || p.menu || p.part != Part::Other; };
            constexpr float kGapX = 12.0f, kGapY = 3.0f;
            std::sort(order.begin(), order.end(), [](uint32_t a, uint32_t b) { return g_pieces[a].x0 < g_pieces[b].x0; });
            for (uint32_t i = 0; i < n; ++i)
            {
                const Piece &a = g_pieces[order[i]];
                if (alone(a))
                    continue;
                for (uint32_t j = i + 1; j < n && g_pieces[order[j]].x0 <= a.x1 + kGapX; ++j)
                {
                    const Piece &b = g_pieces[order[j]];
                    if (!alone(b) && b.y0 <= a.y1 + kGapY && a.y0 <= b.y1 + kGapY)
                        parent[root(order[j])] = root(order[i]);
                }
            }
            std::vector<Piece> boxes(n, Piece{1e9f, 1e9f, -1e9f, -1e9f, 0u, 0u, false, Part::Other});
            for (uint32_t i = 0; i < n; ++i)
            {
                Piece &b = boxes[root(i)];
                b.x0 = std::min(b.x0, g_pieces[i].x0);
                b.x1 = std::max(b.x1, g_pieces[i].x1);
                b.y0 = std::min(b.y0, g_pieces[i].y0);
                b.y1 = std::max(b.y1, g_pieces[i].y1);
                ++b.keyCount;
            }
            const bool edges = g_edges.load(std::memory_order_relaxed), trace = g_trace > 0 && ++g_frames % 200u == 0u;
            if (trace)
                std::fprintf(stderr, "[hud] frame (%d left)\n", --g_trace);
            auto places = std::make_shared<Places>();
            for (uint32_t i = 0; i < n; ++i)
            {
                const Piece &p = g_pieces[i], &b = boxes[root(i)];
                const float centre = (b.x0 + b.x1) * 0.5f;
                const uint8_t anchor = full(p) || p.part == Part::MaskBar   ? GSHwAnchorStretch
                                       : !edges || p.menu                   ? GSHwAnchorCentre
                                       : p.part == Part::Radar              ? GSHwAnchorLeft
                                       : centre < 280.0f && b.x0 < 160.0f   ? GSHwAnchorLeft
                                       : centre > 360.0f && b.x1 > 480.0f   ? GSHwAnchorRight
                                                                            : GSHwAnchorCentre;
                for (uint32_t k = 0; k < p.keyCount; ++k)
                    (*places)[g_keys[p.firstKey + k]] = static_cast<uint8_t>(anchor | (p.menu ? GSHwAnchorMenu : 0u));
                if (trace && root(i) == i)
                    std::fprintf(stderr, "[hud]   x %4.0f..%4.0f y %4.0f..%4.0f pieces %3u part %d%s: %d\n", b.x0, b.x1, b.y0, b.y1,
                                 b.keyCount, static_cast<int>(p.part), p.menu ? " menu" : "", anchor);
            }
            ps2_render_worker::post([places] { ps2_render_worker::runOnGsStage([places] { g_places = places; }); });
        }

        // The renderer sees the whole-pixel corners half a pixel up and left, or within a sixteenth of them.
        uint8_t classify(const float *xy, uint32_t count)
        {
            const Places &places = *g_places;
            if (places.empty())
                return GSHwAnchorNone;
            uint8_t anchor = GSHwAnchorNone;
            for (uint32_t i = 0; i < count; ++i)
            {
                const float x = xy[2 * i], y = xy[2 * i + 1];
                const int xs[2] = {static_cast<int>(std::lround(x)), static_cast<int>(std::lround(x + 0.5f))};
                const int ys[2] = {static_cast<int>(std::lround(y)), static_cast<int>(std::lround(y + 0.5f))};
                auto it = places.end();
                for (int k = 0; k < 4 && it == places.end(); ++k)
                    it = places.find(keyOf(xs[k & 1], ys[k >> 1]));
                if (it == places.end())
                    return GSHwAnchorNone;
                anchor = it->second;
            }
            return anchor;
        }

        PS2_GUEST_CC void im2d(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            capture(rdram, ctx);
            g_im2d(rdram, ctx, runtime);
        }
        PS2_GUEST_CC void im2dIndexed(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            capture(rdram, ctx);
            g_im2dIndexed(rdram, ctx, runtime);
        }
        PS2_GUEST_CC void renderState(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (GPR_U32(ctx, 4) == 6u)
                g_depthTest = GPR_U32(ctx, 5) != 0u;
            g_renderState(rdram, ctx, runtime);
        }
        PS2_GUEST_CC void hudDraw(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            g_inHud = true;
            g_hudDraw(rdram, ctx, runtime);
        }
        PS2_GUEST_CC void menuDraw(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            g_inMenu = true;
            g_menuDraw(rdram, ctx, runtime);
        }
        template <PS2Runtime::RecompiledFunction *Original>
        PS2_GUEST_CC void radarPart(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            g_inRadar = true;
            (*Original)(rdram, ctx, runtime);
            g_inRadar = false;
        }

        // The scope is squeezed into the middle with the HUD: its side bars reach from there to the screen's edges.
        PS2_GUEST_CC void drawRect(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ra = GPR_U32(ctx, 31), at = GPR_U32(ctx, 4) & kRamMask;
            const float s = g_squeeze.load(std::memory_order_relaxed);
            if ((ra == kMaskLeftReturn || ra == kMaskRightReturn) && s < 0.999f && at + 16u <= kRamSize)
            {
                float r[4]; // left, bottom, right, top; on the caller's stack, built anew for each bar
                std::memcpy(r, rdram + at, 16);
                if (ra == kMaskLeftReturn)
                    r[0] = 0.0f, r[2] = 240.0f + (r[2] - 240.0f) * s;
                else
                    r[0] = 240.0f + (r[0] - 240.0f) * s, r[2] = 480.0f;
                std::memcpy(rdram + at, r, 16);
                g_maskBar = true;
            }
            g_drawRect(rdram, ctx, runtime);
        }

        PS2_GUEST_CC void cutsceneBars(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_bars.load(std::memory_order_relaxed))
                g_cutsceneBarsDraw(rdram, ctx, runtime);
            else
                ctx->pc = GPR_U32(ctx, 31);
        }
    }

    void setHudEdges(bool on) { g_edges.store(on, std::memory_order_relaxed); }
    void setHudSqueeze(float factor) { g_squeeze.store(factor, std::memory_order_relaxed); }
    void setCutsceneBars(bool on) { g_bars.store(on, std::memory_order_relaxed); }

    void hudFrameEnd()
    {
        if (!g_native)
            return;
        g_inHud = g_inMenu = g_inRadar = g_maskBar = false;
        place();
        g_pieces.clear();
        g_keys.clear();
    }

    void installHudHooks(PS2Runtime &runtime)
    {
        const auto hook = [&](uint32_t address, PS2Runtime::RecompiledFunction &original, PS2Runtime::RecompiledFunction ours) {
            original = runtime.lookupFunction(address);
            if (original)
                runtime.replaceFunction(address, ours);
        };
        hook(kCutsceneBars, g_cutsceneBarsDraw, &cutsceneBars);
        if (const char *e = std::getenv("LCS_HUD_NATIVE"); e && e[0] == '0')
            return;
        if (const char *e = std::getenv("LCS_TRACE_HUD"))
            g_trace = std::atoi(e);
        hook(kIm2D, g_im2d, &im2d);
        hook(kIm2DIndexed, g_im2dIndexed, &im2dIndexed);
        hook(kRenderState, g_renderState, &renderState);
        hook(kHudDraw, g_hudDraw, &hudDraw); // over the one lcs_display.cpp put there
        hook(kMenuDraw, g_menuDraw, &menuDraw);
        hook(kRadarMap, g_radarMap, &radarPart<&g_radarMap>);
        hook(kRadarBlips, g_radarBlips, &radarPart<&g_radarBlips>);
        hook(kDrawRect, g_drawRect, &drawRect);
        g_native = true;
        gsHwSetHudLayer(true);
        gsHwSetHudClassifier(&classify);
    }
}
