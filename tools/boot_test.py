#!/usr/bin/env python3
"""Boot the game without a window for a set time, with a log, screenshots and a watch for hangs.

    python3 -I tools/boot_test.py [seconds] [--name boot] [--shots 5,15,30] [--press 20:Return] [--env NAME=VALUE] [--iso X]

Uses the windowless build (build/headless, CMake -DLCS_HEADLESS=ON) unless --exe names another. The log, the screenshots
and the test's own save folder go to build/run/<name>* - derived from the game: never commit them. The disc image is
opened read-only. Exit code: 0 when the game was still running at the end, 1 when it stopped earlier.
"""
import argparse
import os
import signal
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import toolchain as tc  # noqa: E402

HEADLESS = os.path.join(tc.ROOT, "build", "headless", "third_party", "PS2Recomp", "ps2xRuntime", "lcs")
INTERESTING = ("[game]", "[heap]", "[file]", "[movie]", "[host-watch]", "error", "Unhandled", "unhandled", "TODO",
               "[watchdog] cycle", "[watchdog]   thread", "crash", "exception", "Warning", "exhausted")


def main():
    signal.signal(signal.SIGTERM, lambda *_: sys.exit("stopped"))  # the game is closed too
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("seconds", nargs="?", type=float, default=30)
    ap.add_argument("--name", default="boot")
    ap.add_argument("--shots", default="", help="seconds after the start, comma separated (default: near the end)")
    ap.add_argument("--press", action="append", default=[], metavar="SECOND:KEY", help="tools/gamectl.py key names")
    ap.add_argument("--env", action="append", default=[], metavar="NAME=VALUE")
    ap.add_argument("--movies", action="store_true", help="play the start-up logos instead of skipping them")
    ap.add_argument("--iso")
    ap.add_argument("--exe", default=HEADLESS)
    ap.add_argument("--lines", type=int, default=60, help="log lines to show (the last ones)")
    a = ap.parse_args()

    out = os.path.join(tc.ROOT, "build", "run")
    os.makedirs(os.path.join(out, "data"), exist_ok=True)
    env = dict(os.environ, PS2X_HIDDEN="1", PS2X_AUDIO=os.environ.get("PS2X_AUDIO", "0"), LCS_GAME_LOG="1",
               LCS_DATA_DIR=os.path.join(out, "data"), LCS_KEEP_SETTINGS="1", LCS_WATCHDOG="5")
    if not a.movies:
        env["LCS_SKIP_MOVIES"] = "1"
    env.update(e.split("=", 1) for e in a.env)
    events = [(float(t), "shot", None) for t in a.shots.split(",") if t] or [(max(a.seconds - 2, 1), "shot", None)]
    events += [(float(p.split(":", 1)[0]), "press", p.split(":", 1)[1]) for p in a.press]
    log_path = os.path.join(out, a.name + ".log")
    iso = tc.find_iso(a.iso)
    if gamectl.available():
        sys.exit("another game is already listening on the control port: close it first")
    with open(log_path, "wb") as log:
        game = subprocess.Popen([a.exe, iso], stdout=log, stderr=subprocess.STDOUT, env=env)
        start = time.monotonic()
        try:
            for at, kind, key in sorted(events, key=lambda e: e[0]):
                while time.monotonic() - start < at and game.poll() is None:
                    time.sleep(0.05)
                if game.poll() is not None:
                    break
                try:
                    if kind == "shot":
                        path = os.path.join(out, "%s_%03d.png" % (a.name, round(at)))
                        print("[test] %5.1f s: screenshot %s: %s" % (at, tc.show(path), gamectl.send("screenshot " + path)))
                    else:
                        print("[test] %5.1f s: press %s: %s" % (at, key, gamectl.send("press " + key)))
                except OSError as e:
                    print("[test] %5.1f s: %s: no answer (%s)" % (at, kind, e))
            while time.monotonic() - start < a.seconds and game.poll() is None:
                time.sleep(0.05)
        finally:
            alive = game.poll() is None
            if alive:
                game.send_signal(signal.SIGTERM)
                try:
                    game.wait(5)
                except subprocess.TimeoutExpired:
                    game.kill()
                    game.wait()
    with open(log_path, encoding="utf-8", errors="replace") as f:
        lines = [x.rstrip("\n") for x in f]
    shown = [x[:240] for x in lines if any(k in x for k in INTERESTING)]
    print("\n".join(shown[-a.lines:]))
    print("[test] %s after %.0f s; log: %s (%d lines)" % ("still running" if alive else "STOPPED, exit code %s" % game.returncode,
                                                         time.monotonic() - start, tc.show(log_path), len(lines)))
    return 0 if alive else 1


if __name__ == "__main__":
    sys.exit(main())
