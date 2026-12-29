// Looks at (and for tests, changes of) the game's memory over the test control channel (runtime/ps2_control.h)
// (origin: THIRD_PARTY.md), and the switch for the native drawing stages:
//   hle [stages]                  -> ok <stages> (src/game/lcs_hle_world.cpp)
//   peek <addr> [bytes=64]        -> ok <hex>
//   poke <addr> <hex>            -> ok: writes 1 - 16 bytes, not between frames
//   dump <path>                   -> all 32 MB to a file, not between frames. Game memory: keep it under build/.
#include "game/lcs_hle_world.h"
#include "runtime/ps2_control.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>

namespace lcs
{
    void addMemoryCommands(uint8_t *rdram)
    {
        constexpr uint32_t kRamSize = 0x02000000u;
        ps2control::addCommand("peek", [rdram](const std::string &args, const auto &reply) {
            std::istringstream in(args);
            std::string address;
            uint32_t count = 64u;
            in >> address >> count;
            char *end = nullptr;
            const uint32_t at = static_cast<uint32_t>(std::strtoul(address.c_str(), &end, 0)) & (kRamSize - 1u);
            if (address.empty() || *end || count == 0u || count > 4096u)
                return reply("error usage: peek <addr> [bytes<=4096]");
            std::string out = "ok ";
            char digits[3];
            for (uint32_t i = 0; i < std::min(count, kRamSize - at); ++i)
            {
                std::snprintf(digits, sizeof(digits), "%02x", rdram[at + i]);
                out += digits;
            }
            reply(out);
        });
        ps2control::addCommand("poke", [rdram](const std::string &args, const auto &reply) {
            std::istringstream in(args);
            std::string address, hex;
            in >> address >> hex;
            char *end = nullptr;
            const uint32_t at = static_cast<uint32_t>(std::strtoul(address.c_str(), &end, 0)) & (kRamSize - 1u);
            const size_t count = hex.size() / 2u;
            if (address.empty() || *end || hex.size() % 2u || count < 1u || count > 16u || at + count > kRamSize ||
                hex.find_first_not_of("0123456789abcdef") != std::string::npos)
                return reply("error usage: poke <addr> <1-16 bytes as lower case hex>");
            for (size_t i = 0; i < count; ++i)
                rdram[at + i] = static_cast<uint8_t>(std::strtoul(hex.substr(i * 2u, 2u).c_str(), nullptr, 16));
            reply("ok");
        });
        ps2control::addCommand("hle", [](const std::string &args, const auto &reply) { reply(lcs::hleworld::stagesCommand(args)); });
        ps2control::addCommand("dump", [rdram](const std::string &path, const auto &reply) {
            FILE *f = path.empty() ? nullptr : std::fopen(path.c_str(), "wb");
            if (!f)
                return reply("error cannot write '" + path + "'");
            const bool whole = std::fwrite(rdram, 1u, kRamSize, f) == kRamSize;
            reply(std::fclose(f) == 0 && whole ? "ok" : "error short write");
        });
    }
}
