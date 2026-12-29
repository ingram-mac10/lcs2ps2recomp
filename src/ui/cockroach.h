// A small pixel-art cockroach that walks along the top edge of the settings menu, in the free picture above it.
#pragma once

struct ImDrawList;

namespace ui
{
    // left..right: the edge it walks on, at y `edge`; room: the free height above it, in pixels. Nothing is drawn where a
    // whole-pixel cockroach doesn't fit. seconds: the clock it moves by.
    void drawCockroach(ImDrawList *draw, float left, float right, float edge, float room, double seconds);
}
