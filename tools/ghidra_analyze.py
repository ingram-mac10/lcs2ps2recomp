#!/usr/bin/env python3
"""Headless Ghidra analysis of your boot ELF (lcs_disc.TARGET), exporting the PS2Recomp function map
(ghidra/export/ghidra_export.toml + functions.csv). Only needed to redo the analysis.

    python tools/ghidra_analyze.py [build/elf/<TARGET>]

Needs Ghidra 12.1.4 with the ghidra-emotionengine-reloaded extension and JDK 21: GHIDRA_HOME and
JAVA_HOME, or both unpacked in .tools/.
"""
import argparse
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lcs_disc  # noqa: E402
import toolchain as tc  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("elf", nargs="?", default=os.path.join(tc.BUILD, "elf", lcs_disc.TARGET))
    ap.add_argument("--max-cpu", type=int, default=6)
    a = ap.parse_args()

    ghidra = tc.ghidra_home()
    env = tc.ghidra_env()
    headless = os.path.join(ghidra, "support", "analyzeHeadless" + (".bat" if tc.IS_WINDOWS else ""))
    if not os.path.isfile(headless):
        tc.fail(f"{headless} not found: set GHIDRA_HOME")
    if not os.path.isfile(a.elf):
        tc.fail(f"{a.elf} not found: python3 tools/lcs_disc.py elf <iso> {a.elf} (make the folder first)")
    project = os.path.join(tc.ROOT, "ghidra", "project")
    out = os.path.join(tc.ROOT, "ghidra", "export")
    os.makedirs(project, exist_ok=True)
    os.makedirs(out, exist_ok=True)
    scripts = os.path.join(tc.ROOT, "third_party", "PS2Recomp", "ps2xRecomp", "tools", "ghidra")
    cmd = [headless, project, "lcs", "-import", os.path.abspath(a.elf), "-overwrite", "-scriptPath", scripts,
           "-postScript", "ExportPS2Functions.java", os.path.join(out, "ghidra_export.toml"), os.path.join(out, "functions.csv"),
           "-max-cpu", str(a.max_cpu)]
    sys.exit(subprocess.run(cmd, env=env, stdin=subprocess.DEVNULL).returncode)


if __name__ == "__main__":
    main()
