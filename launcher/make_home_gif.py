#!/usr/bin/env python3
"""Draws launcher/art/home.gif, the billboard on the launcher's first page: a cockroach out for a walk, and who it is.
Original artwork, drawn here so the repository holds the source of every byte. Standard library only.

    python3 launcher/make_home_gif.py

A launcher/art/local/home.gif (git-ignored) is shown instead when there is one: launcher/CMakeLists.txt.
"""
import math
import os
import struct

WIDTH, HEIGHT, FRAMES, DELAY = 300, 106, 8, 11  # hundredths of a second
PALETTE = {".": (0xF6, 0xEC, 0xD8), "o": (58, 26, 14), "b": (146, 72, 32), "d": (104, 48, 22), "h": (214, 132, 70),
           "c": (0xFF, 0xF8, 0xEE), "t": (0xC4, 0x4A, 0x1E), "g": (0xC9, 0xB8, 0x98)}
KEYS = "".join(PALETTE)
# the cockroach of the game's F2 menu (src/ui/cockroach.cpp), facing right
BODY = (".......oooooooo..........", "....ooobhhhhhhbooooo.....", "..oobbhhhbbbbbbbbocco....", ".obbbbbbbbbbbbbbbocccoo..",
        "obbdddddddddddbbbocccoco.", "oobbbbbbbbbbbbbbbocccooo.", "..oooooooooooooooooooo...")
LEGS = (("....oo....oo.....oo......", "...o.....o.........o.....", "..o......o..........o....", ".oo.....oo..........oo..."),
        (".....oo..oo.......oo.....", "....o......o.....o.......", "...o........o....o.......", "..oo........oo...oo......"))
WORDS = ("LIBERTY'S", "OLDEST", "RESIDENT")
FONT = {"L": "10000 10000 10000 10000 10000 10000 11111", "I": "11111 00100 00100 00100 00100 00100 11111",
        "B": "11110 10001 10001 11110 10001 10001 11110", "E": "11111 10000 10000 11110 10000 10000 11111",
        "R": "11110 10001 10001 11110 10100 10010 10001", "T": "11111 00100 00100 00100 00100 00100 00100",
        "Y": "10001 10001 01010 00100 00100 00100 00100", "S": "01111 10000 10000 01110 00001 00001 11110",
        "O": "01110 10001 10001 10001 10001 10001 01110", "D": "11110 10001 10001 10001 10001 10001 11110",
        "N": "10001 11001 10101 10101 10011 10001 10001", "'": "00100 00100 01000 00000 00000 00000 00000"}


def frame(n):
    picture = [["."] * WIDTH for _ in range(HEIGHT)]

    def block(x, y, size, key):
        for row in range(max(y, 0), min(y + size, HEIGHT)):
            for column in range(max(x, 0), min(x + size, WIDTH)):
                picture[row][column] = key

    left, top, pixel = 9, 42, 3
    for y, row in enumerate(BODY + LEGS[n % 2]):
        for x, key in enumerate(row):
            if key != ".":
                block(left + x * pixel, top + y * pixel, pixel, key)
    turn = 2 * math.pi * n / FRAMES
    for reach, rise, phase in ((8, 10, 0.0), (11, 6, 1.9)):  # the antennae
        last = None
        for i in range(reach + 1):
            t = i / reach
            y = 3 - round(rise * math.sqrt(t) + 0.9 * math.sin(turn + phase) * t * t)
            for k in range(y, max(y, (last if last is not None else y) - 1) + 1):
                block(left + (21 + i) * pixel, top + k * pixel, pixel, "o")
            last = y
    ground = top + (len(BODY) + 4) * pixel
    for x in range(WIDTH):
        for y in range(2):
            picture[ground + 1 + y][x] = "o" if x < 118 else "."
        if x < 118 and (x + n * 6) % 48 < 20:  # the pavement passes under it
            picture[ground + 6][x] = picture[ground + 7][x] = "g"
    for line, word in enumerate(WORDS):
        for i, letter in enumerate(word):
            for y, row in enumerate(FONT[letter].split()):
                for x, on in enumerate(row):
                    if on == "1":
                        block(130 + (i * 6 + x) * 3, 15 + line * 28 + y * 3, 3, "t" if line == 1 else "o")
    return bytes(KEYS.index(key) for row in picture for key in row)


def lzw(data, bits=3):
    clear, end = 1 << bits, (1 << bits) + 1
    codes, size, out, held, count = {}, bits + 1, bytearray(), 0, 0

    def put(code):
        nonlocal held, count
        held |= code << count
        count += size
        while count >= 8:
            out.append(held & 255)
            held >>= 8
            count -= 8

    def reset():
        nonlocal codes, size
        codes, size = {bytes([i]): i for i in range(clear)}, bits + 1

    reset()
    put(clear)
    word = b""
    for value in data:
        longer = word + bytes([value])
        if longer in codes:
            word = longer
            continue
        put(codes[word])
        code = len(codes) + 2
        if code < 4096:
            codes[longer] = code
            if code == 1 << size and size < 12:
                size += 1
        else:
            put(clear)
            reset()
        word = bytes([value])
    put(codes[word])
    put(end)
    if count:
        out.append(held & 255)
    return bytes([bits]) + b"".join(bytes([len(out[i:i + 255])]) + bytes(out[i:i + 255]) for i in range(0, len(out), 255)) + b"\0"


def main():
    gif = b"GIF89a" + struct.pack("<HHBBB", WIDTH, HEIGHT, 0xF2, 0, 0) + b"".join(bytes(c) for c in PALETTE.values())
    gif += b"\x21\xFF\x0BNETSCAPE2.0\x03\x01\0\0\0"
    for n in range(FRAMES):
        gif += b"\x21\xF9\x04\x04" + struct.pack("<H", DELAY) + b"\0\0"
        gif += b"\x2C" + struct.pack("<HHHHB", 0, 0, WIDTH, HEIGHT, 0) + lzw(frame(n))
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "art", "home.gif"), "wb") as f:
        f.write(gif + b"\x3B")


main()
