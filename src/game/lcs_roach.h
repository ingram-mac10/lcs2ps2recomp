// Cockroach-man (trainer, Player page): a model of our own on Toni's skeleton, drawn in place of Toni's. The model is made
// here from tubes and shells; nothing of the game is in it, and neither its files nor what it saves change.
#pragma once

#include <cstdint>
#include <vector>

class PS2Runtime;

namespace lcs::roach
{
    void install(PS2Runtime &runtime);
    void enable(bool on); // any thread
    bool enabled();

    constexpr int32_t kOurs = 0x4B43, kDrawn = 0x4B44; // the spare word of a bone palette's header, VU data 0xA8.w

    struct Vertex // GSNativeDraw::LcsLit's
    {
        float pos[3], uv[3], normal[3], pad[3];
    };
    struct Colour
    {
        float rgb[3];
        std::vector<Vertex> strip;
    };
    // The model in the pose of the palette (four rows a bone, as the game sends them to the VU1): 24 bones, or the 53 of the
    // cutscenes' models, which have a face and fingers. GS stage only.
    constexpr uint32_t kMostBones = 53;
    const std::vector<Colour> &pose(const float *palette, uint32_t bones);
}
