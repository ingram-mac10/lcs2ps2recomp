// Game-specific bindings for SLUS_214.23 v1.01, applied when the ELF loads. Every address is LCS's own; how each was
// found is in docs/game-internals.md.
#include "game/lcs_aim.h"
#include "game/lcs_freecam.h"
#include "game/lcs_carcam.h"
#include "game/lcs_display.h"
#include "game/lcs_frontend.h"
#include "game/lcs_hud.h"
#include "game/lcs_step_timing.h"
#include "game/lcs_trainer.h"
#include "game/lcs_roach.h"
#include "game/lcs_movie.h"

#include "game_overrides.h"
#include "ps2_runtime.h"
#include "runtime/ps2_render_worker.h"
#include "ps2_runtime_macros.h"
#if __has_include("ps2_recompiled_functions.h")
#include "ps2_recompiled_functions.h"
#endif

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace
{
    // The game's debug prints: two functions the retail build left empty, still called with their format strings.
    constexpr uint32_t kDebugPrint = 0x00104530u;  // returns nothing
    constexpr uint32_t kDebugPrintf = 0x00104BA0u; // returns 0

    constexpr uint32_t kRamMask = 0x01FFFFFFu;

    // Guest text up to `limit` bytes; false when it is not printable text.
    bool guestText(const uint8_t *rdram, uint32_t address, size_t limit, std::string &out)
    {
        out.clear();
        if (address < 0x00100000u || address >= 0x02000000u)
            return false;
        for (uint32_t a = address & kRamMask; a <= kRamMask && out.size() < limit; ++a)
        {
            const uint8_t c = rdram[a];
            if (c == 0)
                return true;
            if (c < 0x20 && c != '\n' && c != '\r' && c != '\t')
                return false;
            out += static_cast<char>(c);
        }
        return true;
    }

    // printf with the EE's arguments: $a1-$a3, $t0-$t3 (integers), $f12-$f19 (floats). Beyond those: "?".
    std::string format(const uint8_t *rdram, const R5900Context *ctx, const std::string &text)
    {
        std::string out;
        int nextInt = 5, nextFloat = 12;
        for (size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] != '%')
            {
                out += text[i];
                continue;
            }
            if (i + 1 < text.size() && text[i + 1] == '%')
            {
                out += '%';
                ++i;
                continue;
            }
            std::string spec = "%";
            size_t j = i + 1;
            while (j < text.size() && spec.size() < 12 && std::strchr("-+ #0123456789.", text[j]))
                spec += text[j++];
            while (j < text.size() && std::strchr("hlqL", text[j]))
                ++j;
            if (j >= text.size())
                break;
            const char kind = text[j];
            i = j;
            char buffer[64];
            if (std::strchr("eEfgG", kind))
            {
                if (nextFloat > 19)
                {
                    out += '?';
                    continue;
                }
                spec += kind;
                std::snprintf(buffer, sizeof(buffer), spec.c_str(), static_cast<double>(ctx->f[nextFloat++]));
                out += buffer;
                continue;
            }
            if (nextInt > 11)
            {
                out += '?';
                continue;
            }
            const uint32_t value = GPR_U32(ctx, nextInt);
            ++nextInt;
            if (kind == 's')
            {
                std::string s;
                out += guestText(rdram, value, 256, s) ? s : "(bad string)";
            }
            else if (std::strchr("diuxXoc", kind))
            {
                spec += kind;
                std::snprintf(buffer, sizeof(buffer), spec.c_str(), value);
                out += buffer;
            }
            else
            {
                std::snprintf(buffer, sizeof(buffer), "0x%08x", value);
                out += buffer;
            }
        }
        return out;
    }

    template <bool ReturnsZero>
    PS2_GUEST_CC void debugPrint(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        std::string text;
        if (guestText(rdram, GPR_U32(ctx, 4), 512, text) && !text.empty())
        {
            std::string line = format(rdram, ctx, text);
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
                line.pop_back();
            std::fprintf(stderr, "[game] %08x: %s\n", GPR_U32(ctx, 31), line.c_str());
        }
        if (ReturnsZero)
            SET_GPR_U64(ctx, 2, 0);
        ctx->pc = GPR_U32(ctx, 31);
    }

    // LCS_FILE_LOG=1 wrappers. A guest function that waits unwinds through its caller and is resumed further down, so
    // the wrapper only sees the end of calls that did not wait.
    bool returned(const R5900Context *ctx, uint32_t ra) { return ctx->pc == ra; }

    PS2_GUEST_CC void traceRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) // (handle, buffer, size)
    {
        const uint32_t handle = GPR_U32(ctx, 4), buffer = GPR_U32(ctx, 5), size = GPR_U32(ctx, 6), ra = GPR_U32(ctx, 31);
        const uint32_t end = (buffer + size + 15u) & kRamMask & ~15u;
        uint8_t before[64];
        std::memcpy(before, rdram + end, sizeof(before));
        FUN_002e5da0_0x2e5da0(rdram, ctx, runtime);
        if (std::memcmp(before, rdram + end, sizeof(before)) != 0)
            std::fprintf(stderr, "[file] the read changed memory past its end, at %08x\n", end);
        const uint8_t *p = rdram + (buffer & kRamMask);
        std::fprintf(stderr, "[file] read handle %u -> %08x size %x ra=%08x%s: %02x%02x%02x%02x %02x%02x%02x%02x\n", handle, buffer,
                     size, ra, returned(ctx, ra) ? "" : " (waits)", p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
    }

    PS2_GUEST_CC void traceTextTag(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) // (text, tag out, file, &position)
    {
        const uint32_t out = GPR_U32(ctx, 5), position = GPR_U32(ctx, 7), ra = GPR_U32(ctx, 31);
        FUN_00332628_0x332628(rdram, ctx, runtime);
        if (!returned(ctx, ra))
        {
            std::fprintf(stderr, "[file] text tag: waits\n");
            return;
        }
        uint32_t size, at;
        std::memcpy(&size, rdram + ((out + 4) & kRamMask), 4);
        std::memcpy(&at, rdram + (position & kRamMask), 4);
        const uint8_t *p = rdram + (out & kRamMask);
        std::fprintf(stderr, "[file] text tag %02x%02x%02x%02x size %x, position now %x\n", p[0], p[1], p[2], p[3], size, at);
    }

    // LCS_HEAP_LOG=1: the heap's allocator for blocks over 256 bytes, (heap, size) -> block. Heap + 8: the root of the
    // free tree (block: size, flags, smaller, larger); + 0x14: bytes in use.
    PS2_GUEST_CC void traceAlloc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t heap = GPR_U32(ctx, 4) & kRamMask, size = GPR_U32(ctx, 5);
        const auto word = [&](uint32_t a) { uint32_t v; std::memcpy(&v, rdram + (a & kRamMask), 4); return v; };
        const uint32_t sp = GPR_U32(ctx, 29), ra0 = word(sp + 24), ra1 = word(sp + 32 + 8);
        FUN_00150530_0x150530(rdram, ctx, runtime);
        const uint32_t block = GPR_U32(ctx, 2);
        if (size < 0x8000u && block >= 0x1000u)
            return;
        uint32_t largest = 0, node = word(heap + 8);
        for (int i = 0; i < 64 && node; ++i, node = word(node + 12))
            largest = word(node);
        std::fprintf(stderr, "[heap] %08x: %x -> %08x, used %x, largest free %x, from %08x %08x\n", heap, size, block, word(heap + 0x14),
                     largest, ra0, ra1);
    }

    PS2_GUEST_CC void traceAlignedAlloc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) // (size, alignment) -> block
    {
        const uint32_t size = GPR_U32(ctx, 4), alignment = GPR_U32(ctx, 5), ra = GPR_U32(ctx, 31);
        FUN_001cc5e8_0x1cc5e8(rdram, ctx, runtime);
        std::fprintf(stderr, "[heap] aligned: %x, alignment %x -> %08x, from %08x\n", size, alignment, GPR_U32(ctx, 2), ra);
    }

    // LCS_HEAP_CHECK=1: at every allocation, walks the heap's blocks (each: size, previous block's size | in-use bit) and
    // reports the first damaged one, once.
    PS2_GUEST_CC void checkHeap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static bool reported = false;
        static uint32_t lastRa = 0;
        const uint32_t heap = GPR_U32(ctx, 4) & kRamMask;
        const auto word = [&](uint32_t a) { uint32_t v; std::memcpy(&v, rdram + (a & kRamMask), 4); return v; };
        const uint32_t end = word(heap + 16), ra = word(GPR_U32(ctx, 29) + 8);
        for (uint32_t block = word(heap + 12), n = 0; !reported && block && block < end; ++n)
        {
            const uint32_t size = word(block), next = block + size;
            if (size < 16u || (size & 7u) || next > end || (word(next + 4) & 0x0FFFFFFFu) != size)
            {
                std::fprintf(stderr, "[heap] %08x damaged: block %u at %08x size %x flags %08x, next %08x: %08x %08x; caller %08x "
                             "%08x, last good check from %08x\n", heap, n, block, size, word(block + 4), next, word(next),
                             word(next + 4), GPR_U32(ctx, 31), ra, lastRa);
                reported = true;
            }
            block = next;
        }
        lastRa = ra;
        FUN_00150478_0x150478(rdram, ctx, runtime);
    }

    // LCS_STREAM_CHECK=<disc image>: every read sent to the disc driver is remembered by its channel; when the
    // game is told that it has finished, what is in memory is compared with the disc.
    struct DiscRead
    {
        uint32_t buffer = 0, lsn = 0, size = 0, serial = 0;
    };
    DiscRead g_discReads[256];
    FILE *g_disc = nullptr;

    PS2_GUEST_CC void noteDiscRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) // (channel, buffer, lsn, sectors or -bytes)
    {
        static uint32_t serial = 0;
        const int32_t count = static_cast<int32_t>(GPR_U32(ctx, 7));
        const uint32_t channel = GPR_U32(ctx, 4) & 255u;
        g_discReads[channel] = {GPR_U32(ctx, 5), GPR_U32(ctx, 6), count < 0 ? uint32_t(-count) : uint32_t(count) << 11, ++serial};
        std::fprintf(stderr, "[stream] #%u channel %u lsn %x -> %08x size %x\n", serial, channel, g_discReads[channel].lsn,
                     g_discReads[channel].buffer, g_discReads[channel].size);
        FUN_001f6ca0_0x1f6ca0(rdram, ctx, runtime);
    }

    void compareWithDisc(const uint8_t *rdram, uint32_t channel)
    {
        const DiscRead &r = g_discReads[channel];
        std::string disc(r.size, '\0');
        if (!r.size || std::fseek(g_disc, long(r.lsn) * 2048L, SEEK_SET) != 0 || std::fread(disc.data(), 1, r.size, g_disc) != r.size)
            return;
        uint32_t wrong = 0, first = 0;
        for (uint32_t i = 0; i + 16u <= r.size; i += 16u)
        {
            const uint8_t *here = rdram + ((r.buffer + i) & kRamMask);
            if (std::memcmp(disc.data() + i, here, 16u) == 0)
                continue;
            if (!wrong++)
                first = i;
            if (wrong > 4u)
                continue;
            std::fprintf(stderr, "[stream] %08x:", r.buffer + i);
            for (int k = 0; k < 16; ++k)
                std::fprintf(stderr, " %02x", here[k]);
            std::fprintf(stderr, "  disc");
            for (int k = 0; k < 16; ++k)
                std::fprintf(stderr, " %02x", static_cast<uint8_t>(disc[i + k]));
            std::fprintf(stderr, "\n");
        }
        if (wrong)
            std::fprintf(stderr, "[stream] #%u channel %u size %x: WRONG, %u of %u blocks, first at +%x\n", r.serial, channel, r.size, wrong, r.size / 16u, first);
        else
            std::fprintf(stderr, "[stream] #%u channel %u: as on the disc\n", r.serial, channel);
    }

    PS2_GUEST_CC void checkDiscRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) // (channel): the read's state, 0 when done
    {
        const uint32_t channel = GPR_U32(ctx, 4) & 255u;
        FUN_001f6d78_0x1f6d78(rdram, ctx, runtime);
        if (GPR_U32(ctx, 2) == 0u && g_discReads[channel].size)
        {
            compareWithDisc(rdram, channel);
            g_discReads[channel].size = 0;
        }
    }

    // sceSifSearchModuleByName(name): its remote call goes to LOADFILE, which the runtime does not have.
    PS2_GUEST_CC void searchModuleByName(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        std::string name;
        for (uint32_t a = GPR_U32(ctx, 4); name.size() < 251u && rdram[a & kRamMask]; ++a)
            name += static_cast<char>(rdram[a & kRamMask]);
        const int32_t id = runtime->findIopModule(name);
        std::fprintf(stderr, "[game] module \"%s\": %d\n", name.c_str(), id);
        SET_GPR_S32(ctx, 2, id < 0 ? -202 : id); // KE_UNKNOWN_MODULE
        ctx->pc = GPR_U32(ctx, 31);
    }

    void applyLcs(PS2Runtime &runtime)
    {
        runtime.replaceFunction(0x00382E70u, &searchModuleByName);
        // The flip 0x2D9640 and the movie player 0x1FC908 are the only readers of the GS's CSR and use its FIELD bit only. The
        // game draws every second vblank, so two frame ends are one picture.
        ps2_render_worker::setPacing(false, 2);
        runtime.usePrivateGuestHeap(); // the game's own heap starts right after the program
        if (const char *v = std::getenv("LCS_STREAM_CHECK"); v && *v && (g_disc = std::fopen(v, "rb")))
        {
            runtime.replaceFunction(0x001F6CA0u, &noteDiscRead);
            runtime.replaceFunction(0x001F6D78u, &checkDiscRead);
        }
        if (const char *v = std::getenv("LCS_HEAP_CHECK"); v && *v && *v != '0')
            runtime.replaceFunction(0x00150478u, &checkHeap);
        if (const char *v = std::getenv("LCS_HEAP_LOG"); v && *v && *v != '0')
        {
            runtime.replaceFunction(0x00150530u, &traceAlloc);
            runtime.replaceFunction(0x001CC5E8u, &traceAlignedAlloc);
        }
        if (const char *v = std::getenv("LCS_FILE_LOG"); v && *v && *v != '0')
        {
            runtime.replaceFunction(0x002E5DA0u, &traceRead);
            runtime.replaceFunction(0x00332628u, &traceTextTag);
        }
        lcs::installMovieHooks(runtime);
        lcs::installDisplayHooks(runtime);
        lcs::installHudHooks(runtime);
        lcs::installStepTimingHooks(runtime);
        lcs::trainer::install(runtime);
        lcs::roach::install(runtime);
        lcs::carcam::install(runtime);
        lcs::aim::install(runtime);
        lcs::freecam::install(runtime);
        lcs::frontend::install(runtime);
        // LCS_GAME_LOG=1: the game's own debug messages, with the address that printed them
        if (const char *v = std::getenv("LCS_GAME_LOG"); v && *v && *v != '0')
        {
            runtime.replaceFunction(kDebugPrint, &debugPrint<false>);
            runtime.replaceFunction(kDebugPrintf, &debugPrint<true>);
        }
    }
}

PS2_REGISTER_GAME_OVERRIDE("GTA Liberty City Stories (SLUS-21423)", "SLUS_214.23", 0x001C6A60u, 0xDC486B9Du, &applyLcs)
