// See lcs_volume.h. The game keeps each level, 0..127, in its options (0x3D8B7C radio, 0x3D8B78 effects), which saves carry,
// and hands it to the sound driver through FUN_002A1F08 / FUN_002A1EC8. A changed setting is written and handed over at the
// next frame. A change made on the pause menu's Audio page goes into the setting; one made by anything else (a save being
// loaded) is put back. Until a level is first set, the save's own becomes the setting.
#include "game/lcs_volume.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "settings/definitions.h"
#include "settings/settings.h"
#include <ps2_recompiled_functions.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace lcs::volume
{
    namespace
    {
        constexpr uint32_t kSound = 0x003D99E0u; // DMAudio, the setters' a0
        constexpr uint32_t kPaused = 0x003D9CB4u, kMenuPage = 0x00634B98u;
        constexpr uint32_t kAudioPage = 4u;

        struct Level
        {
            const char *key;
            uint32_t option;
            PS2Runtime::RecompiledFunction setter;
            std::atomic<int> target{-1}; // -1: the game's own stands
            std::atomic<bool> dirty{false};
            std::atomic<int> adopted{-1}; // for the main thread
            std::atomic<int> seen{-1};
            bool applied = false; // main thread: past the settings' first round
        };
        Level g_levels[2] = {{"audio.music_volume", 0x003D8B7Cu, &FUN_002a1f08_0x2a1f08},
                             {"audio.sfx_volume", 0x003D8B78u, &FUN_002a1ec8_0x2a1ec8}};

        int toGame(int percent) { return (percent * 127 + 50) / 100; }
        int toPercent(int level) { return (level * 100 + 63) / 127; }

        uint32_t load(const uint8_t *rdram, uint32_t at)
        {
            uint32_t v;
            std::memcpy(&v, rdram + at, 4);
            return v;
        }

        void changed(Level &l, int percent)
        {
            if (!l.applied)
            {
                l.applied = true;
                if (settings::state(std::string(l.key) + ".set").empty())
                    return; // never set: the save's own level
            }
            settings::setState({{std::string(l.key) + ".set", "1"}});
            const int seen = l.seen.load(); // the menu's steps are no whole percents
            l.target.store(seen >= 0 && toPercent(seen) == percent ? seen : toGame(percent));
            l.dirty.store(true);
        }
    }

    void attachSettings()
    {
        for (Level &l : g_levels)
            settings::handle(l.key, [&l](int value) { changed(l, value); });
    }

    void onGameFrame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const bool menu = rdram[kPaused] != 0 && load(rdram, kMenuPage) == kAudioPage;
        for (Level &l : g_levels)
        {
            const int now = static_cast<int>(load(rdram, l.option)), target = l.target.load(), seen = l.seen.load();
            if (now < 0 || now > 127)
                continue;
            if (!l.dirty.exchange(false) && (target < 0 || (menu && now != seen)))
            {
                l.seen.store(now);
                if (now != seen)
                {
                    if (target >= 0)
                        l.target.store(now);
                    l.adopted.store(now);
                }
                continue;
            }
            if (target < 0 || now == target)
            {
                l.seen.store(now);
                continue;
            }
            const uint32_t level = static_cast<uint32_t>(target);
            std::memcpy(rdram + l.option, &level, 4);
            // called from a function's entry: only its arguments and the return address are still wanted
            const uint32_t a0 = GPR_U32(ctx, 4), a1 = GPR_U32(ctx, 5), ra = GPR_U32(ctx, 31), pc = ctx->pc;
            SET_GPR_U32(ctx, 4, kSound);
            SET_GPR_U32(ctx, 5, level);
            l.setter(rdram, ctx, runtime);
            SET_GPR_U32(ctx, 4, a0);
            SET_GPR_U32(ctx, 5, a1);
            SET_GPR_U32(ctx, 31, ra);
            ctx->pc = pc;
            l.seen.store(target);
        }
    }

    void onHostFrame()
    {
        for (Level &l : g_levels)
            if (const int level = l.adopted.exchange(-1); level >= 0)
            {
                l.applied = true;
                settings::setState({{std::string(l.key) + ".set", "1"}});
                settings::set(l.key, toPercent(level));
            }
    }
}
