#!/usr/bin/env python3
"""Find code Ghidra left outside any function that the game reaches indirectly.

Scans .data/.rodata/.sdata-like sections for 32-bit words pointing into .text
that fall in a gap between known functions (vtables, callback tables). Writes
them to game/lcs/extra_functions.csv (merged by make_config.py); each one ends
at the next known or new function start. Direct calls (jal) from known or found
functions into a gap count too, repeated until nothing new turns up.

LCS keeps VU microcode in .text, between functions, and refers to it the same
way. Such blocks are not EE code: they go to game/lcs/vu_microcode.csv (start,
end; addresses only) and not into the function map. They are told apart by the
VU's NOP (upper 0x000002FF or lower 0x8000033C, which no EE compiler emits) in
the first four instruction pairs, before any jr $ra.

Data words that only look like code addresses are listed by hand under
not_functions in game/lcs/overrides.toml.

    python -I tools/find_missing_functions.py build/elf/<TARGET> ghidra/export/functions.csv
"""
import bisect
import csv
import struct
import sys
import tomllib

OUT = "game/lcs/extra_functions.csv"
OVERRIDES = "game/lcs/overrides.toml"
VU_OUT = "game/lcs/vu_microcode.csv"
VU_NOPS = (0x000002FF, 0x8000033C)  # upper, lower
LABEL_PREFIXES = ("entry_", "caseD_", "default", "LAB_", "switchD_")


def sections(d):
    shoff = struct.unpack_from("<I", d, 0x20)[0]
    shnum, shstrndx = struct.unpack_from("<HH", d, 0x30)
    secs = [struct.unpack_from("<10I", d, shoff + i * 40) for i in range(shnum)]
    base = secs[shstrndx][4]
    for s in secs:
        yield d[base + s[0]:d.index(b"\0", base + s[0])].decode(), s


def is_branch(w):
    op = w >> 26
    if op == 0:
        return w & 63 in (8, 9) and w != 0x03E00008
    if op == 1:
        return (w >> 16) & 31 in (0, 1, 2, 3, 16, 17, 18, 19)
    return op in (2, 3, 4, 5, 6, 7, 20, 21, 22, 23) or (op in (16, 17, 18) and (w >> 21) & 31 == 8)


def is_jump(w):
    """An unconditional jump that does not come back: b, j, jr."""
    return w >> 26 == 2 or w >> 16 == 0x1000 or (w >> 26 == 0 and w & 63 == 8)


def writes(w, r):
    """Whether the instruction sets general register r (the common ones: ALU, loads, moves from a coprocessor)."""
    op = w >> 26
    if op in (0, 0x1C):  # register forms: rd
        return (w >> 11) & 31 == r and not (op == 0 and w & 63 in (8, 0x0C, 0x0D, 0x0F))
    if op in (0x10, 0x11, 0x12):  # mfc/dmfc/cfc/qmfc2
        return (w >> 21) & 31 in (0, 1, 2) and (w >> 16) & 31 == r
    return (8 <= op <= 0x0F or op in (0x18, 0x19, 0x1A, 0x1B, 0x1E, 0x37) or 0x20 <= op <= 0x27) and (w >> 16) & 31 == r


def main(elf, csv_path):
    d = open(elf, "rb").read()
    secs = dict(sections(d))
    text = secs[".text"]
    t_lo, t_hi = text[3], text[3] + text[5]
    funcs = sorted((int(r["Start"], 16), int(r["End"], 16)) for r in csv.DictReader(open(csv_path))
                   if not r["Name"].startswith(LABEL_PREFIXES) and not r["Name"].startswith("fn_"))
    starts = [f[0] for f in funcs]

    def covered(a):
        i = bisect.bisect_right(starts, a) - 1
        return i >= 0 and funcs[i][0] <= a < funcs[i][1]

    found = set()
    for name in (".data", ".rodata", ".sdata", ".vudata"):
        if name not in secs:
            continue
        s = secs[name]
        blob = d[s[4]:s[4] + s[5]]
        for i in range(0, len(blob) - 3, 4):
            v = struct.unpack_from("<I", blob, i)[0]
            if t_lo <= v < t_hi and v % 4 == 0 and not covered(v):
                if struct.unpack_from("<I", d, text[4] + (v - t_lo))[0] != 0:
                    found.add(v)

    # Function pointers built in code: lui rX, hi ; ... addiu/ori rY, rX, lo. The compiler schedules other work in between,
    # so take the last lui of rX before the addiu, up to 100 instructions back.
    code = d[text[4]:text[4] + text[5]]
    n = len(code) // 4
    words = struct.unpack_from("<%dI" % n, code)
    for j, x in enumerate(words):
        op, rs = x >> 26, (x >> 21) & 31
        if op not in (0x09, 0x0D):  # addiu / ori
            continue
        for i in range(j - 1, max(j - 101, -1), -1):
            w = words[i]
            if i < j - 1 and is_jump(w):  # past its delay slot, code that does not run on into this
                break
            if not writes(w, rs):
                continue
            if (w >> 26) != 0x0F:  # not a lui
                break
            lo = x & 0xFFFF
            v = (((w & 0xFFFF) << 16) + (lo - 0x10000 if (op == 0x09 and lo & 0x8000) else lo)) & 0xFFFFFFFF
            if t_lo <= v < t_hi and v % 4 == 0 and not covered(v) and words[(v - t_lo) // 4] != 0:
                found.add(v)
            break

    with open(OVERRIDES, "rb") as f:
        found -= set(tomllib.load(f).get("not_functions", []))

    def is_microcode(v):
        i = (v - t_lo) // 4
        for w in words[i:i + 8]:
            if w == 0x03E00008:  # jr $ra: an EE function ends here
                return False
            if w in VU_NOPS:
                return True
        return False

    def end_of(v, all_starts):
        j = bisect.bisect_right(all_starts, v)
        return all_starts[j] if j < len(all_starts) else t_hi

    # Direct calls from EE code into a gap, to a fixpoint.
    called = set()
    while True:
        all_starts = sorted(set(starts) | found)
        extra = [(v, end_of(v, all_starts)) for v in found if not is_microcode(v)]
        fresh = set()
        for lo, hi in funcs + extra:
            for i in range((lo - t_lo) // 4, min(n, (hi - t_lo) // 4)):
                if words[i] >> 26 == 0x03:  # jal
                    v = (words[i] & 0x3FFFFFF) << 2
                    if t_lo <= v < t_hi and v not in found and not covered(v) and words[(v - t_lo) // 4] != 0:
                        fresh.add(v)
        if not fresh:
            break
        found |= fresh
        called |= fresh

    all_starts = sorted(set(starts) | found)
    microcode = sorted(v for v in found if is_microcode(v))
    new = sorted(found - set(microcode))
    # A start right after a branch would cut the branch off from its delay slot. (After jr $ra it is legitimate: an
    # empty function whose delay slot is the next function's first instruction.)
    split = [v for v in new if is_branch(words[(v - t_lo) // 4 - 1])]
    if split:
        sys.exit("in a branch's delay slot, so not functions; check them and add them to not_functions in %s: %s"
                 % (OVERRIDES, ", ".join("0x%08X" % v for v in split)))
    for path, header, rows in ((OUT, "Name,Start,End,Size\n", [("fn", v) for v in new]),
                               (VU_OUT, "Name,Start,End,Size\n", [("vu", v) for v in microcode])):
        with open(path, "w", newline="\n") as out:
            out.write(header)
            for prefix, v in rows:
                end = end_of(v, all_starts)
                out.write("%s_%08x,0x%08X,0x%08X,%d\n" % (prefix, v, v, end, end - v))
    print("wrote %s: %d functions Ghidra missed (%d found through direct calls)" % (OUT, len(new), len(called)))
    print("wrote %s: %d VU microcode blocks" % (VU_OUT, len(microcode)))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
