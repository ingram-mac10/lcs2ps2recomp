#!/usr/bin/env python3
"""Draws the launcher's icon: a suspension bridge before a low autumn sun, on slate, in a rounded square. Original
artwork, drawn here so the repository holds the source of every byte. Standard library only.

    python3 launcher/make_icon.py                  writes launcher/launcher.png (256 px: the .desktop entry's icon),
                                                   launcher/launcher.ico and src/lcs.ico (Windows: the launcher's icon
                                                   and the game's, the same bridge by night)
    python3 launcher/make_icon.py --header OUT.h   the X11 window icon (32, 64, 128 px as ARGB) as a C header
"""
import os
import struct
import sys
import zlib

TOP, LOW, WATER, DARK = (0x2A, 0x38, 0x43), (0x8E, 0x82, 0x70), (0x22, 0x30, 0x3A), (0x0D, 0x13, 0x18)
SUN, SUN_LOW = (0xF7, 0xB9, 0x62), (0xDE, 0x7C, 0x2E)
DUSK = (TOP, LOW, WATER, DARK, SUN, SUN_LOW)
NIGHT = ((0x0B, 0x12, 0x24), (0x2C, 0x3C, 0x66), (0x10, 0x1A, 0x30), (0x04, 0x07, 0x0E), (0xF2, 0xF0, 0xE2), (0xB4, 0xC0, 0xD6))
ICO_SIZES = (16, 20, 24, 32, 40, 48, 64, 256)


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def colour(x, y, palette):
    """The picture at (x, y) in 0..1, or None outside its rounded corners."""
    TOP, LOW, WATER, DARK, SUN, SUN_LOW = palette
    r = 0.2
    dx, dy = max(r - x, x - (1 - r), 0), max(r - y, y - (1 - r), 0)
    if dx * dx + dy * dy > r * r:
        return None
    water, deck, tower = 0.76, 0.64, 0.24
    c = mix(TOP, LOW, y / water) if y < water else mix(WATER, DARK, (y - water) / (1 - water))
    if y < water and (x - 0.5) ** 2 + (y - 0.50) ** 2 < 0.22 ** 2:
        c = mix(SUN, SUN_LOW, (y - 0.28) / 0.44)
    if y > water + 0.05 and abs(x - 0.5) < 0.2 - (y - water) * 0.5 and int((y - water) * 26) % 2:
        c = SUN_LOW
    if x < 0.27:  # the cables: from the edges up to the towers, and between them
        cable = tower + 0.05 + (deck - tower) * ((0.27 - x) / 0.27) ** 1.35
    elif x > 0.73:
        cable = tower + 0.05 + (deck - tower) * ((x - 0.73) / 0.27) ** 1.35
    else:
        cable = 0.58 - (0.58 - tower - 0.05) * ((x - 0.5) / 0.23) ** 2
    hanger = cable < y < deck and abs((x * 16) % 1 - 0.5) < 0.09
    towers = any(abs(x - t) < 0.028 for t in (0.27, 0.73)) and tower < y < water + 0.03
    if abs(y - cable) < 0.016 or hanger or towers or deck < y < deck + 0.045:
        c = DARK
    return c


def render(size, palette=DUSK):
    n, out = 4, bytearray()
    for py in range(size):
        for px in range(size):
            total, hits = [0, 0, 0], 0
            for k in range(n * n):
                c = colour((px + (k % n + 0.5) / n) / size, (py + (k // n + 0.5) / n) / size, palette)
                if c:
                    hits += 1
                    total = [a + b for a, b in zip(total, c)]
            out += bytes([round(v / hits) for v in total] if hits else [0, 0, 0]) + bytes([round(255 * hits / n / n)])
    return bytes(out)


def png(size, palette=DUSK):
    data = render(size, palette)
    rows = b"".join(b"\0" + data[i:i + size * 4] for i in range(0, len(data), size * 4))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def ico(palette):
    """An .ico: 32-bit bitmaps, and a PNG for 256 px as Windows wants it."""
    images = []
    for size in ICO_SIZES:
        if size == 256:
            images.append(png(size, palette))
            continue
        data = render(size, palette)
        rows = [data[y * size * 4:(y + 1) * size * 4] for y in reversed(range(size))]
        pixels = b"".join(bytes((r[i + 2], r[i + 1], r[i], r[i + 3])) for r in rows for i in range(0, len(r), 4))
        mask = bytes((size + 31) // 32 * 4 * size)  # unused: the alpha decides
        images.append(struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(pixels), 0, 0, 0, 0) + pixels + mask)
    out, at = struct.pack("<HHH", 0, 1, len(images)), 6 + 16 * len(images)
    for size, image in zip(ICO_SIZES, images):
        out += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(image), at)
        at += len(image)
    return out + b"".join(images)


def main():
    if "--header" not in sys.argv:
        here = os.path.dirname(os.path.abspath(__file__))
        for path, data in (("launcher.png", png(256)), ("launcher.ico", ico(DUSK)), (os.path.join("..", "src", "lcs.ico"), ico(NIGHT))):
            with open(os.path.join(here, path), "wb") as f:
                f.write(data)
        return
    words = []
    for size in (32, 64, 128):  # _NET_WM_ICON: width, height, ARGB
        data = render(size)
        words += [size, size] + [data[i + 3] << 24 | data[i] << 16 | data[i + 1] << 8 | data[i + 2] for i in range(0, len(data), 4)]
    lines = ["// Generated by launcher/make_icon.py --header - do not edit.", "#pragma once",
             "static const unsigned long g_launcher_icon[] = {"]
    lines += ["    " + ", ".join("0x%08x" % w for w in words[i:i + 8]) + "," for i in range(0, len(words), 8)]
    with open(sys.argv[sys.argv.index("--header") + 1], "w", encoding="utf-8") as f:
        f.write("\n".join(lines + ["};", ""]))


main()
