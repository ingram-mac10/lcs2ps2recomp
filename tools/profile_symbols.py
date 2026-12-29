#!/usr/bin/env python3
"""Names the functions in a profile written with LCS_PROFILE_RAW=FILE, static ones included.

    python3 tools/profile_symbols.py FILE [--exe build/windowed/.../lcs] [--top 15]

FILE holds one block per report (LCS_PROFILE seconds); the last whole one is shown (--window N: another, -2 the one before).
The profiler's own report names only exported functions ("lcs!?" is the rest); this reads the program's symbols (nm).
"""
import argparse
import bisect
import collections
import os
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("raw")
ap.add_argument("--exe", default=os.path.join(ROOT, "build/windowed/third_party/PS2Recomp/ps2xRuntime/lcs"))
ap.add_argument("--top", type=int, default=15)
ap.add_argument("--window", type=int, default=-1)
ap.add_argument("--lines", action="store_true", help="by source line (llvm-symbolizer), for the program's own code")
a = ap.parse_args()
windows = [w.splitlines() for w in open(a.raw).read().split("# window\n")[1:]]
symbols = []
for line in subprocess.run(["nm", "-C", a.exe], capture_output=True, text=True).stdout.splitlines():
    p = line.split(" ", 2)
    if len(p) == 3 and p[0] and p[1] in "tTwW":
        symbols.append((int(p[0], 16), p[2]))
symbols.sort()
starts = [s[0] for s in symbols]
count = collections.Counter()
at = collections.Counter()
for line in windows[a.window]:
    p = line.rsplit(" ", 2)
    if len(p) < 3:
        continue
    if os.path.basename(p[0]) == os.path.basename(a.exe):
        if a.lines:
            at[int(p[1], 16)] += int(p[2])
        i = bisect.bisect(starts, int(p[1], 16)) - 1
        count[symbols[i][1] if i >= 0 else "?"] += int(p[2])
    else:
        count[os.path.basename(p[0])] += int(p[2])
total = sum(count.values()) or 1
for name, n in count.most_common(a.top):
    print(f"{100 * n / total:5.1f}%  {name[:130]}")
if a.lines:
    text = "\n".join(hex(x) for x in at)
    out = subprocess.run(["/usr/lib/llvm-20/bin/llvm-symbolizer", "--obj=" + a.exe, "--no-inlines", "-s"], input=text, capture_output=True, text=True).stdout
    lines = collections.Counter()
    for x, block in zip(at, out.strip().split("\n\n")):
        lines[block.splitlines()[-1].rsplit(":", 1)[0]] += at[x]
    print("by line:")
    for name, n in lines.most_common(a.top):
        print(f"{100 * n / total:5.1f}%  {name}")
