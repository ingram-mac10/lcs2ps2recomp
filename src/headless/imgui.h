// Not Dear ImGui: just enough names for the runtime's performance overlay (ps2_perf.cpp) to compile in the windowless
// build, where nothing is drawn. The windowed build uses the real library.
#pragma once

#include <cfloat>
#include <cstdint>

using ImU32 = uint32_t;
#define IM_COL32(R, G, B, A) \
    ((static_cast<ImU32>(A) << 24) | (static_cast<ImU32>(B) << 16) | (static_cast<ImU32>(G) << 8) | static_cast<ImU32>(R))

struct ImVec2
{
    float x = 0.0f, y = 0.0f;
    constexpr ImVec2() = default;
    constexpr ImVec2(float x_, float y_) : x(x_), y(y_) {}
};

struct ImFont
{
    ImVec2 CalcTextSizeA(float, float, float, const char *) const { return {}; }
};

struct ImDrawList
{
    void AddRectFilled(const ImVec2 &, const ImVec2 &, ImU32) {}
    void AddLine(const ImVec2 &, const ImVec2 &, ImU32, float = 1.0f) {}
    void AddText(ImFont *, float, const ImVec2 &, ImU32, const char *) {}
    void PushClipRect(const ImVec2 &, const ImVec2 &, bool = false) {}
    void PopClipRect() {}
};

struct ImGuiIO
{
    ImVec2 DisplaySize{960.0f, 672.0f};
};

namespace ImGui
{
    inline ImGuiIO &GetIO()
    {
        static ImGuiIO io;
        return io;
    }
    inline ImFont *GetFont()
    {
        static ImFont font;
        return &font;
    }
    inline ImDrawList *GetBackgroundDrawList()
    {
        static ImDrawList list;
        return &list;
    }
}
