#!/usr/bin/env python3
"""The AppImage's files into the folder the game is built in. The launcher runs it at start when the two differ.

    python3 tools/install_files.py --from DIR --to FOLDER

An AppImage (tools/release.py) is read-only, so its source is copied to $XDG_DATA_HOME/lcs2ps2recomp/install (LCS_INSTALL_DIR).
Only files whose bytes changed are written, so the build after an update is short. Files that the version before had and this one
has not are removed (RELEASE.json lists them); everything else stays: saves, backups, settings, the built game.
"""
import argparse
import filecmp
import json
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import toolchain as tc  # noqa: E402

KEEP = ("build/", "generated/", "play/", "userdata/", "backups/")  # never written or removed


def release(folder):
    try:
        with open(os.path.join(folder, "RELEASE.json"), encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def inside(folder, rel):
    """`rel` below `folder`, None for what is kept or would lie outside."""
    path = os.path.normpath(os.path.join(folder, rel))
    return path if path.startswith(os.path.normpath(folder) + os.sep) and not rel.startswith(KEEP) else None


def install(source, target):
    new, old = release(source), release(target)
    if not new.get("files"):
        tc.fail("no RELEASE.json in " + source, "install_failed")
    tc.stage("install", "Putting version %s's files in place" % new.get("version", "?"))
    names = [n for n in new["files"] if n != "RELEASE.json" and inside(target, n)]
    written = removed = 0
    for i, rel in enumerate(names):
        if i % 200 == 0:
            tc.event(progress=i, total=len(names), eta=None, note="files")
        src, dst = os.path.join(source, rel), inside(target, rel)
        if os.path.isfile(dst) and os.path.getsize(dst) == os.path.getsize(src) and filecmp.cmp(src, dst, shallow=False):
            continue
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(src, dst + ".new")
        os.chmod(dst + ".new", 0o755 if os.access(src, os.X_OK) else 0o644)
        os.replace(dst + ".new", dst)
        written += 1
    for rel in sorted(set(old.get("files", [])) - set(new["files"])):
        path = inside(target, rel)
        if path and os.path.isfile(path):
            os.remove(path)
            removed += 1
    # last: an install that was interrupted is done again
    shutil.copyfile(os.path.join(source, "RELEASE.json"), os.path.join(target, "RELEASE.json.new"))
    os.replace(os.path.join(target, "RELEASE.json.new"), os.path.join(target, "RELEASE.json"))
    print("[install] %s: %d files written, %d unchanged, %d removed (%s)"
          % (new.get("version", "?"), written, len(names) - written, removed, target))
    tc.event(result="ok", version=new.get("version", ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--from", dest="source", required=True)
    ap.add_argument("--to", dest="target", required=True)
    a = ap.parse_args()
    try:
        os.makedirs(a.target, exist_ok=True)
        install(os.path.abspath(a.source), os.path.abspath(a.target))
    except OSError as e:
        tc.fail("could not write the files: %s" % e, "install_failed")


if __name__ == "__main__":
    main()
