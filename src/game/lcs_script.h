// Short scripts of our own on the game's script engine (docs/game-internals.md, "Scripts of our own"): the bytes of a few
// commands go into the variables of an idle script, which then runs like any other. Game thread, right before the game
// runs its scripts (lcs_trainer.cpp's hook), so a script without a WAIT has ended before anything else happens.
// The method is imported (THIRD_PARTY.md); layout and command numbers are LCS's.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace lcs::script
{
    // The bytes of a script. Every argument carries its type.
    class Code
    {
    public:
        Code &op(uint16_t command) { return put(command & 0xFFu).put(command >> 8); }
        Code &i(int32_t v)
        {
            if (v == 0)
                return put(1u);
            if (v >= -128 && v < 128)
                return put(7u).put(static_cast<uint8_t>(v));
            if (v >= -32768 && v < 32768)
                return put(8u).raw(static_cast<uint32_t>(v), 2);
            return put(6u).raw(static_cast<uint32_t>(v), 4);
        }
        Code &f(float v)
        {
            uint32_t bits;
            std::memcpy(&bits, &v, 4);
            return put(9u).raw(bits, 4);
        }
        Code &b(bool v) { return i(v ? 1 : 0); }
        Code &local(int n) { return put(0x0Cu + n); }
        Code &global(int n) { return put(0xCCu + (n >> 8)).put(n & 0xFF); }
        Code &player() { return global(0x218); } // for the commands about a player
        Code &toni() { return global(0x21C); }   // for the commands about a character
        Code &text(const char *key)              // eight characters, no type
        {
            char k[8] = {};
            std::strncpy(k, key, 8);
            for (char c : k)
                put(static_cast<uint8_t>(c));
            return *this;
        }
        Code &call(int label) { return op(0x05AEu).put(0u).put(0u).put(0u).i(label); } // a routine of the main script
        bool empty() const { return m_bytes.empty(); }
        const std::vector<uint8_t> &bytes() const { return m_bytes; }

    private:
        Code &put(uint32_t byte)
        {
            m_bytes.push_back(static_cast<uint8_t>(byte));
            return *this;
        }
        Code &raw(uint32_t v, int bytes)
        {
            for (int k = 0; k < bytes; ++k)
                put((v >> (8 * k)) & 0xFFu);
            return *this;
        }
        std::vector<uint8_t> m_bytes;
    };

    struct Running
    {
        uint32_t script = 0, id = 0;
    };
    bool engineReady(const uint8_t *ram);
    // Adds the TERMINATE. script 0: the code is too long or no script is idle.
    Running start(uint8_t *ram, const Code &code);
    bool active(const uint8_t *ram, const Running &r);
}
