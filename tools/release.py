#!/usr/bin/env python3
"""Make a release's files: the AppImage and the archive for Linux. Never holds a game file; uploads nothing.

    python3 tools/release.py [--out DIR] [--ref COMMIT]

Writes lcs2ps2recomp-<VERSION>-x86_64.AppImage, lcs2ps2recomp-<VERSION>-linux-x64.tar.gz and a .sha256 for each to DIR (build/dist).

The AppImage holds the launcher, the source at COMMIT (HEAD) and the libraries (tools/deps.py), so building the game from it
downloads none. The launcher copies the source to a folder it can write to (tools/install_files.py). The archive holds the source
and the launcher. The launcher is built with LCS_PORTABLE (launcher/CMakeLists.txt) and refused when it needs a glibc newer than
GLIBC_FLOOR. appimagetool and the AppImage runtime are downloaded once to .tools/appimage and checked against the SHA-256 below.
"""
import argparse
import gzip
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deps  # noqa: E402
import toolchain as tc  # noqa: E402

NAME = "lcs2ps2recomp"
APP_ID = "gta-lcs-launcher"  # the Wayland app id (launcher/platform/linux/wayland.cpp)
CACHE = os.path.join(tc.PORTABLE_TOOLS, "appimage")
APPIMAGETOOL = ("https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage",
                "ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0")
RUNTIME = ("https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64",
           "2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d")
GLIBC_FLOOR = (2, 35)  # Ubuntu 22.04
RUNTIME_NOTICE = """AppImage type 2 runtime 20251108, https://github.com/AppImage/type2-runtime (MIT): the start of the .AppImage file.
Statically linked with libfuse 3 (LGPL-2.1), squashfuse (BSD-2-Clause), zstd (BSD-3-Clause) and zlib (zlib licence); their
sources are at that release. Made with appimagetool 1.9.1, https://github.com/AppImage/appimagetool (MIT).

The launcher holds parts of the GNU C++ library and libgcc (GPL-3.0 with the GCC Runtime Library Exception).
"""
FORBIDDEN = re.compile(r"(?i)\.(iso|chd|cso|cue|bin|irx|elf|gzf|pss|img|lvz)$|(^|/)S[CL][UEP][SM]_\d{3}\.\d{2}|"
                       r"^(generated|build|play|userdata|backups)/")


def git(*args):
    return subprocess.run(["git", "-C", tc.ROOT] + list(args), check=True, stdout=subprocess.PIPE).stdout


def digest(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def pinned(url_sha, name):
    url, sha = url_sha
    path = os.path.join(CACHE, name)
    if not os.path.isfile(path) or digest(path) != sha:
        print("[release] downloading " + url)
        os.makedirs(CACHE, exist_ok=True)
        deps.download(url, path)
        if digest(path) != sha:
            os.remove(path)
            tc.fail("%s is not the file expected (SHA-256)" % url, "download_failed")
    os.chmod(path, 0o755)
    return path


def build_launcher():
    env = tc.build_env()
    if not tc.check_linux_deps(env, tc.LAUNCHER_LINUX_DEPS):
        tc.fail("missing packages for the launcher (above)", "missing_packages")
    folder = os.path.join(tc.BUILD, "launcher-portable")
    cmd = ["cmake", "-S", os.path.join(tc.ROOT, "launcher"), "-B", folder, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
           "-DLCS_PORTABLE=ON"] + tc.launcher_compiler_defines(env) + tc.python_defines()
    for step in (cmd, ["cmake", "--build", folder]):
        if subprocess.run(step, env=env, stdout=subprocess.DEVNULL).returncode:
            tc.fail("the launcher didn't build")
    exe = os.path.join(folder, "LCSLauncher")
    with open(exe, "rb") as f:
        need = max((int(a), int(b)) for a, b in re.findall(rb"GLIBC_(\d+)\.(\d+)", f.read()))
    print("[release] the launcher needs glibc %d.%d" % need)
    if need > GLIBC_FLOOR:
        tc.fail("that is newer than %d.%d: add the function to launcher/platform/linux/old_glibc.c" % GLIBC_FLOOR)
    return exe


def files_of(folder):
    return sorted(os.path.relpath(os.path.join(d, f), folder) for d, _, fs in os.walk(folder) for f in fs)


def guard(folder):
    """Stops at a game file: by name, a PS2 program or a disc image."""
    for rel in files_of(folder):
        with open(os.path.join(folder, rel), "rb") as f:
            head = f.read(20)
            f.seek(16 * 2048)
            disc = f.read(6) == b"\x01CD001"
        mips = head[:4] == b"\x7fELF" and head[18:20] == b"\x08\0"
        # the libraries' own files may have any name
        if mips or disc or (not rel.startswith("deps/") and FORBIDDEN.search(rel)):
            tc.fail("a game file in the release: " + rel, "release_refused")


def licences(payload):
    parts = [RUNTIME_NOTICE]
    for lib in sorted(os.listdir(os.path.join(payload, "deps"))):
        folder = os.path.join(payload, "deps", lib)
        if os.path.isdir(folder):
            for f in sorted(os.listdir(folder)):
                if re.match(r"(?i)(license|licence|copying)(\.(txt|md|rst))?$", f):
                    with open(os.path.join(folder, f), encoding="utf-8", errors="replace") as fh:
                        parts.append("%s (deps/%s/%s)\n\n%s" % (lib, lib, f, fh.read()))
    with open(os.path.join(payload, "THIRD_PARTY_LICENSES.txt"), "w", encoding="utf-8") as f:
        f.write("What this AppImage carries besides the project (GPL-3.0: LICENSE, THIRD_PARTY.md)\n\n" +
                ("\n" + "=" * 78 + "\n").join(parts))


def appimage(source, launcher, version, commit, when, out):
    stage = os.path.join(tc.BUILD, "dist-stage", "AppDir")
    shutil.rmtree(stage, ignore_errors=True)
    payload = os.path.join(stage, "usr", "share", NAME, "release")
    os.makedirs(os.path.join(stage, "usr", "bin"))
    shutil.copy2(launcher, os.path.join(stage, "usr", "bin", "LCSLauncher"))
    os.symlink("usr/bin/LCSLauncher", os.path.join(stage, "AppRun"))
    with open(os.path.join(stage, APP_ID + ".desktop"), "w", encoding="utf-8") as f:
        f.write("[Desktop Entry]\nType=Application\nName=GTA: Liberty City Stories\n"
                "Comment=Build the game from your own disc and play it\nExec=LCSLauncher\nIcon=%s\nCategories=Game;\n"
                "Terminal=false\nStartupWMClass=LCSLauncher\nX-AppImage-Version=%s\n" % (APP_ID, version))
    shutil.copy2(os.path.join(source, "launcher", "launcher.png"), os.path.join(stage, APP_ID + ".png"))
    os.symlink(APP_ID + ".png", os.path.join(stage, ".DirIcon"))
    shutil.copytree(source, payload)
    libraries = os.path.join(CACHE, "deps")
    if deps.check(libraries, "linux"):
        deps.fetch(libraries, "linux")
    shutil.copytree(libraries, os.path.join(payload, "deps"))
    licences(payload)
    guard(payload)
    with open(os.path.join(payload, "RELEASE.json"), "w", encoding="utf-8") as f:
        json.dump({"version": version, "commit": commit, "files": files_of(payload)}, f, indent=0)
    tool, runtime = pinned(APPIMAGETOOL, "appimagetool-1.9.1-x86_64.AppImage"), pinned(RUNTIME, "runtime-20251108-x86_64")
    env = dict(os.environ, ARCH="x86_64", APPIMAGE_EXTRACT_AND_RUN="1", SOURCE_DATE_EPOCH=str(when))
    if subprocess.run([tool, "--no-appstream", "--runtime-file", runtime, stage, out], env=env).returncode:
        tc.fail("appimagetool failed (above)")
    os.chmod(out, 0o755)
    shutil.rmtree(stage)


def self_test(image):
    folder = os.path.join(tc.BUILD, "dist-stage", "install")
    shutil.rmtree(folder, ignore_errors=True)
    code = subprocess.run([image, "--self-test"], env=dict(os.environ, LCS_INSTALL_DIR=folder)).returncode
    shutil.rmtree(folder, ignore_errors=True)
    if code:
        os.remove(image)
        tc.fail("the AppImage failed its self-test (above)")


def archive(source, launcher, version, when, out):
    top = "%s-%s-linux-x64" % (NAME, version)

    def neutral(info):
        info.uid = info.gid = 0
        info.uname = info.gname = ""
        info.mtime = when
        info.mode = 0o755 if info.isdir() or info.mode & 0o100 else 0o644
        return info
    with open(out, "wb") as raw, gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as z, \
            tarfile.open(fileobj=z, mode="w", format=tarfile.PAX_FORMAT) as tar:
        for rel in files_of(source):
            tar.add(os.path.join(source, rel), top + "/" + rel, filter=neutral)
        tar.add(launcher, top + "/LCSLauncher", filter=neutral)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=os.path.join(tc.BUILD, "dist"))
    ap.add_argument("--ref", default="HEAD")
    a = ap.parse_args()
    if git("status", "--porcelain").strip():
        tc.fail("uncommitted changes: the launcher would not match the source in the release. Commit them first")
    if git("rev-parse", a.ref) != git("rev-parse", "HEAD"):
        tc.fail("the launcher is built from the files here: check out %s first" % a.ref)
    if os.path.exists(os.path.join(tc.ROOT, "launcher", "art", "local", "home.gif")):
        tc.fail("launcher/art/local/home.gif would be in the launcher: make a release from a clean clone")
    commit, when = git("rev-parse", "HEAD").decode().strip(), int(git("log", "-1", "--format=%ct"))
    source = os.path.join(tc.BUILD, "dist-stage", "source")
    shutil.rmtree(source, ignore_errors=True)
    with tarfile.open(fileobj=io.BytesIO(git("archive", "--format=tar", "HEAD"))) as tar:
        tar.extractall(source, filter="data")
    guard(source)
    with open(os.path.join(source, "VERSION"), encoding="utf-8") as f:
        version = f.read().strip()
    launcher = build_launcher()
    os.makedirs(a.out, exist_ok=True)
    image = os.path.join(a.out, "%s-%s-x86_64.AppImage" % (NAME, version))
    tarball = os.path.join(a.out, "%s-%s-linux-x64.tar.gz" % (NAME, version))
    appimage(source, launcher, version, commit, when, image)
    self_test(image)
    archive(source, launcher, version, when, tarball)
    shutil.rmtree(os.path.join(tc.BUILD, "dist-stage"))
    for path in (image, tarball):
        with open(path + ".sha256", "w", encoding="utf-8") as f:
            f.write("%s  %s\n" % (digest(path), os.path.basename(path)))
        print("[release] ok: %s (%.1f MB, SHA-256 %s)" % (path, os.path.getsize(path) / 1e6, digest(path)))


if __name__ == "__main__":
    main()
