// The game's own radio and effects volume as settings, in step with its pause menu. Origin: THIRD_PARTY.md.
#pragma once

#include <cstdint>

class PS2Runtime;
struct R5900Context;

namespace lcs::volume
{
    void attachSettings();
    void onGameFrame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime); // game thread, once a frame
    void onHostFrame();                                                       // main thread, once a host frame
}
