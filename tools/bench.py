#!/usr/bin/env python3
"""The city benchmark: new game, both story scenes skipped with Cross, then standing in the first street. Hidden and silent.

python3 tools/bench.py NAME --iso DISC [--exe EXE] [--seconds 128] [--from 90] [boot_test.py options, e.g. --env A=B --shots 100]
Writes build/bench/NAME.csv (a line per vblank), NAME.txt (memory and threads, every 15 s) and build/run/NAME.log, then prints
tools/perf_report.py's summary from --from on."""
import argparse
import os
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def host():
    try:
        mhz = max(float(x.split(":")[1]) for x in open("/proc/cpuinfo") if x.startswith("cpu MHz"))
        zone = next(z for z in Path("/sys/class/thermal").glob("thermal_zone*") if (z / "type").read_text().strip() == "x86_pkg_temp")
        slow = Path("/sys/devices/system/cpu/cpu0/thermal_throttle/package_throttle_total_time_ms").read_text().strip()
        return f"{mhz:.0f} MHz {int((zone / 'temp').read_text()) // 1000} C throttled {slow} ms"
    except (OSError, StopIteration, ValueError):
        return ""


def watch(exe, out, stop):
    """Resident memory (own / mapped files), CPU use per thread, and the PC's clock (fastest core), temperature and
    throttled time so far, from /proc and /sys."""
    start, last, pid = time.time(), {}, None
    with open(out, "w") as f:
        while not stop.wait(15 if pid else 0.5):
            if not pid:
                for p in filter(str.isdigit, os.listdir("/proc")):
                    try:
                        if os.path.samefile(f"/proc/{p}/exe", exe):
                            pid = p
                    except OSError:
                        pass
                continue
            try:
                line = []
                for t in os.listdir(f"/proc/{pid}/task"):
                    s = Path(f"/proc/{pid}/task/{t}/stat").read_text()
                    v = s[s.rindex(")") + 2:].split()
                    ticks = int(v[11]) + int(v[12])
                    used, last[t] = ticks - last.get(t, 0), ticks
                    if used > 75:
                        line.append(f"{s[s.index('(') + 1:s.rindex(')')]} {used // 15}%")
                rss = {x.split(":")[0]: int(x.split()[1]) // 1024 for x in open(f"/proc/{pid}/status") if x.startswith("Rss")}
            except (OSError, StopIteration):
                return
            print(f"{time.time() - start:4.0f} s  {rss['RssAnon']} + {rss['RssFile']} MB  {', '.join(line)}  {host()}", file=f, flush=True)


ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("name")
ap.add_argument("--iso", required=True)
ap.add_argument("--exe", default="build/windowed/third_party/PS2Recomp/ps2xRuntime/lcs")
ap.add_argument("--seconds", type=int, default=128)
ap.add_argument("--from", dest="start", type=int, default=90)
a, rest = ap.parse_known_args()
out = ROOT / "build/bench"
out.mkdir(parents=True, exist_ok=True)
csv = out / f"{a.name}.csv"
csv.unlink(missing_ok=True)
stop = threading.Event()
t = threading.Thread(target=watch, args=(os.path.abspath(a.exe), out / f"{a.name}.txt", stop))
t.start()
press = [x for s in range(25, 96, 7) for x in ("--press", f"{s}:Cross")]
test = subprocess.Popen([sys.executable, "-I", str(ROOT / "tools/boot_test.py"), str(a.seconds), "--exe", a.exe, "--name", a.name,
                       "--iso", a.iso, "--lines", "1", "--env", f"PS2X_PERF_LOG={csv}", *press, *rest])
signal.signal(signal.SIGTERM, lambda *_: test.terminate())  # boot_test.py then closes the game
code = test.wait()
stop.set()
t.join()
subprocess.run([sys.executable, "-I", str(ROOT / "tools/perf_report.py"), str(csv), "--from", str(a.start)])
sys.exit(code)
