#!/usr/bin/env python3
"""Compile the generated C++ (generated/ee) to objects, without linking a game: does everything compile?

    python3 tools/compile_generated.py [--jobs N]

Incremental (build/generated_check). Goes on past errors, then counts the batches that compiled and failed and lists the
first errors (build/generated_check.log). Jobs: one per 2 GB of memory available now, at most one per core.
"""
import argparse
import glob
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import toolchain as tc  # noqa: E402

OUT = os.path.join(tc.BUILD, "generated_check")


def default_jobs():
    with open("/proc/meminfo", encoding="ascii") as f:
        available_kb = int(re.search(r"MemAvailable:\s+(\d+)", f.read()).group(1))
    return max(1, min(os.cpu_count() or 1, available_kb // (2 << 20)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", type=int, default=default_jobs())
    a = ap.parse_args()
    env = tc.build_env()
    os.makedirs(tc.BUILD, exist_ok=True)
    cmd = ["cmake", "-S", os.path.join(tc.ROOT, "tools", "generated_check"), "-B", OUT, "-G", "Ninja",
           "-DCMAKE_BUILD_TYPE=Release"] + tc.compiler_defines(env)
    if subprocess.run(cmd, env=env, stdout=subprocess.DEVNULL).returncode != 0:
        tc.fail("CMake configure failed")
    log = os.path.join(tc.BUILD, "generated_check.log")
    print("[compile] %d jobs" % a.jobs, flush=True)
    with open(log, "w", encoding="utf-8") as f:
        code = subprocess.run(["cmake", "--build", OUT, "-j", str(a.jobs), "--", "-k", "0"], env=env, stdout=f,
                              stderr=subprocess.STDOUT).returncode
    with open(log, encoding="utf-8", errors="replace") as f:
        text = f.read()
    # The build's own list: files of batches from an earlier, larger run may still lie around.
    with open(os.path.join(OUT, "build.ninja"), encoding="utf-8") as f:
        batches = sorted(set(re.findall(r"^build (CMakeFiles/lcs_generated\.dir/Unity/unity_\S+)\.o:", f.read(), re.M)))
    objects = [b for b in batches if os.path.exists(os.path.join(OUT, b + ".o"))]
    included = set()
    for b in batches:
        with open(os.path.join(OUT, b), encoding="utf-8") as f:
            included |= {os.path.basename(m) for m in re.findall(r'#include "([^"]+\.cpp)"', f.read())}
    failed = len(re.findall(r"^FAILED: ", text, re.M))
    errors = re.findall(r"^.*\berror: .*$", text, re.M)
    sources = glob.glob(os.path.join(tc.ROOT, "generated", "ee", "*.cpp"))
    print("[compile] %d generated files in %d batches: %d objects, %d failed, %d errors, %d warnings" % (
        len(sources), len(batches), len(objects), failed, len(errors), len(re.findall(r"\bwarning: ", text))))
    left_out = {os.path.basename(x) for x in sources} - included
    if left_out:
        print("[compile] in no batch: " + ", ".join(sorted(left_out)[:10]))
    for e in errors[:15]:
        print("  " + e[:220])
    print("[compile] log: " + tc.show(log))
    sys.exit(0 if code == 0 and not left_out and len(objects) == len(batches) else 1)


if __name__ == "__main__":
    main()
