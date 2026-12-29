#!/usr/bin/env python3
"""Read the user's own GTA: Liberty City Stories (PS2) disc image. Standard library only.

    python3 tools/lcs_disc.py info    <iso>
    python3 tools/lcs_disc.py check   <iso>              exit 0 when it is the disc this project targets
    python3 tools/lcs_disc.py ls      <iso>
    python3 tools/lcs_disc.py extract <iso> <ISO path> <out file>
    python3 tools/lcs_disc.py elf     <iso> <out file>   the boot executable, checked

The ISO 9660 reader is tools/iso9660.py.
"""
import hashlib
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from iso9660 import IsoImage, cmd_extract, cmd_ls  # noqa: E402

# Every release this project knows, by boot ELF: (SHA-1 or None while no disc has been read, title)
RELEASES = {
    "SLES_541.35": ("88fa33fd6841ce3dad14c6526ed9376c2b7cb513", "SLES-54135 (Europe, PAL) v1.01"),
    "SLUS_214.23": ("9b021b4c4e42087bb9b374709f26cf67744b75ab", "SLUS-21423 (USA, NTSC) v1.01"),
}
# The one release the scripts work on. The function map and every address belong to this executable only.
TARGET = "SLUS_214.23"


def boot_name(img):
    cnf = img.find("SYSTEM.CNF")
    m = cnf and re.search(rb"BOOT2\s*=\s*cdrom0:\\?([^;\s]+)", img.read_file(cnf))
    return m.group(1).decode("ascii", "replace") if m else ""


def load_elf(img):
    """(boot name, ELF bytes, SHA-1, the target's title or None when this is not the target)"""
    boot = boot_name(img)
    rec = img.find(boot) if boot else None
    if not rec or rec["dir"]:
        sys.exit("error: no PS2 boot executable on this disc")
    data = img.read_file(rec)
    sha1 = hashlib.sha1(data).hexdigest()
    return boot, data, sha1, RELEASES[TARGET][1] if is_target(boot, sha1) else None


def is_target(boot, sha1):
    return boot.upper() == TARGET and sha1 == RELEASES[TARGET][0]


def describe(boot, sha1):
    """What this disc is, for messages."""
    known_sha1, title = RELEASES.get(boot.upper(), (None, None))
    if not title:
        return "%s (sha1 %s), an unknown disc" % (boot, sha1)
    note = "" if sha1 == known_sha1 else ", executable not on record" if known_sha1 is None else ", a different executable"
    return "%s (sha1 %s%s)" % (title, sha1, note)


def find_target(folders):
    """The .iso files directly in `folders` that hold the target release, whatever they are called:
    (paths, [(path, why not) of the others])."""
    found, others = [], []
    for folder in folders:
        for name in sorted(os.listdir(folder)):
            path = os.path.join(folder, name)
            if not name.lower().endswith(".iso") or not os.path.isfile(path):
                continue
            result = check(path)
            if result["ok"]:
                found.append(path)
            else:
                others.append((path, result["message"]))
    return found, others


def check(iso):
    """{"ok", "code", "message", "boot", "sha1"} for tools/doctor.py; never exits."""
    try:
        boot, _, sha1, known = load_elf(IsoImage(iso))
    except (OSError, ValueError, SystemExit) as e:
        return {"ok": False, "code": "not_iso", "message": "not a readable PS2 disc image (%s)" % e}
    if not known:
        return {"ok": False, "code": "other_release", "boot": boot, "sha1": sha1,
                "message": "this disc is %s; the project targets %s" % (describe(boot, sha1), RELEASES[TARGET][1])}
    return {"ok": True, "code": "ok", "boot": boot, "sha1": sha1, "message": "GTA: Liberty City Stories - " + known}


def main(argv):
    counts = {"info": 1, "check": 1, "ls": 1, "extract": 3, "elf": 2}
    if len(argv) < 2 or counts.get(argv[1]) != len(argv) - 2:
        sys.exit(__doc__)
    cmd = argv[1]
    if cmd == "ls":
        return cmd_ls(argv[2])
    if cmd == "extract":
        return cmd_extract(*argv[2:])
    img = IsoImage(argv[2])
    boot, data, sha1, known = load_elf(img)
    if cmd == "info":
        print("volume:", img.volume_id)
        print("elf:", boot, "size", len(data))
        print("sha1:", sha1, "->", describe(boot, sha1) + (" - the target" if known else " - not the target"))
        return
    if not known:
        sys.exit("error: this disc is %s; the project targets %s" % (describe(boot, sha1), RELEASES[TARGET][1]))
    if cmd == "elf":
        with open(argv[3], "wb") as f:
            f.write(data)
    print("ok: GTA: Liberty City Stories - " + known)


if __name__ == "__main__":
    main(sys.argv)
