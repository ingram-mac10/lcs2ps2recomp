// See lcs_script.h.
#include "game/lcs_script.h"

namespace lcs::script
{
    namespace
    {
        constexpr uint32_t kSpace = 0x003CF0F4u;  // -> the scripts' memory; a place in a script is relative to it
        constexpr uint32_t kNextId = 0x003CF100u;
        constexpr uint32_t kActive = 0x003D9C00u, kIdle = 0x003D9C04u; // lists: +0 next, +4 previous
        // a script: +8 id, +0x10 name, +0x18 place, +0x60 variables (106, the last two are timers), +0x20C active
        constexpr uint32_t kSize = 0x21Cu, kCode = 0x120u, kCodeEnd = 0x200u; // variables 0-47 stay free for the code
        constexpr char kName[8] = "trainer";

        uint32_t &word(uint8_t *ram, uint32_t a) { return *reinterpret_cast<uint32_t *>(ram + (a & 0x01FFFFFFu)); }
        uint32_t word(const uint8_t *ram, uint32_t a) { return *reinterpret_cast<const uint32_t *>(ram + (a & 0x01FFFFFFu)); }
    }

    bool engineReady(const uint8_t *ram) { return word(ram, kSpace) != 0u && word(ram, kIdle) != 0u; }

    // As the game's own start of a script (0x10A210)
    Running start(uint8_t *ram, const Code &code)
    {
        const uint32_t s = word(ram, kIdle);
        if (!s || !word(ram, kSpace) || code.bytes().size() + 2u > kCodeEnd - kCode)
            return {};
        const uint32_t next = word(ram, s), previous = word(ram, s + 4u);
        word(ram, previous ? previous : kIdle) = next;
        if (next)
            word(ram, next + 4u) = previous;
        const uint32_t id = word(ram, kNextId)++;
        uint8_t *at = ram + (s & 0x01FFFFFFu);
        std::memset(at, 0, kSize);
        std::memcpy(at + 0x10u, kName, sizeof(kName));
        word(ram, s + 8u) = id;
        at[0x217u] = 1u;
        std::memcpy(at + kCode, code.bytes().data(), code.bytes().size());
        at[kCode + code.bytes().size()] = 0x4Eu; // TERMINATE_THIS_SCRIPT
        word(ram, s + 0x18u) = s + kCode - word(ram, kSpace);
        const uint32_t head = word(ram, kActive);
        word(ram, s) = head;
        if (head)
            word(ram, head + 4u) = s;
        word(ram, kActive) = s;
        at[0x20Cu] = 1u;
        return {s, id};
    }

    bool active(const uint8_t *ram, const Running &r)
    {
        if (!r.script)
            return false;
        const uint8_t *at = ram + (r.script & 0x01FFFFFFu);
        return at[0x20Cu] != 0u && word(ram, r.script + 8u) == r.id && std::memcmp(at + 0x10u, kName, sizeof(kName)) == 0;
    }
}
