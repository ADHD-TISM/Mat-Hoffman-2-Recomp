#!/usr/bin/env python3
"""A generic launcher for PS2 static recompilations (Windows, x86-64): builds the game from the player's own
disc and starts it. RecompLauncher (recomplauncher.json) runs it; it has no window of its own.

Everything about one game (its name, serial, executable, IOP modules, translator options, link libraries,
settings) is in game.json next to this file (packed into the program by release.sh). Adapting the launcher
to another game of the same recomp family means writing its game.json, not editing this file.

    <program>.exe --root DIR --disc=FILE prepare --accept-downloads
                                       download the tools and the project, build the game (RecompLauncher's setup)
    <program>.exe --root DIR --disc=FILE run [words for the game]
                                       start the game and wait until it ends; its exit code is the game's
                                       (7: the disc is missing or another game; 1: another problem)
    <program>.exe ... status | download | update | build | play

--root DIR keeps everything in DIR (RecompLauncher passes its data folder); without it RECOMPLAUNCHER_DATA,
else the folder this program is in. Under the root: tools/ (the downloaded C compiler and Python), <project>/
(the recompilers and the runtime, downloaded from the project's GitHub), work/ (files read from the disc,
generated code, objects) and game/ (the built game, its settings, memory card and log). Updates replace only the
game's program in game/, so settings and saves are kept. Nothing is written outside the root.

The player's disc gives the game code: the generated C code and the VU1 programs are made on the player's PC
and never shipped. Developer switches: PS2L_PROFILE (another game.json), PS2L_CLANG (your own llvm-mingw clang).
"""
import errno
import hashlib
import http.client
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
import zipfile
import zlib
from concurrent.futures import ThreadPoolExecutor

FROZEN = bool(getattr(sys, "frozen", False))
WIN = os.name == "nt"
NO_WINDOW = 0x08000000 if WIN else 0        # Popen creationflags (Windows only)


class Fail(Exception):
    """A step failed; the message says what to do about it."""


class DiscFail(Fail):
    """The chosen disc image is missing or not this game: exit code BAD_DISC, which RecompLauncher explains."""


# ---------------------------------------------------------------- the game profile

def profile_path():
    if os.environ.get("PS2L_PROFILE"):
        return os.environ["PS2L_PROFILE"]
    here = getattr(sys, "_MEIPASS", None) if FROZEN else os.path.dirname(os.path.abspath(__file__))
    return os.path.join(here or ".", "game.json")


def load_profile(path=None):
    path = path or profile_path()
    try:
        with open(path, encoding="utf-8") as f:
            g = json.load(f)
    except (OSError, ValueError) as e:
        raise SystemExit("cannot read the game profile %s: %s" % (path, e))
    need = ("name", "serial", "elf", "repo", "project_dir", "exe", "ini", "log", "launcher_version")
    miss = [k for k in need if not g.get(k)]
    if miss:
        raise SystemExit("the game profile %s lacks %s" % (path, ", ".join(miss)))
    g.setdefault("iop_modules", [])
    g.setdefault("ee_args", [])
    g.setdefault("cflags", ["-O2", "-fno-strict-aliasing", "-fwrapv"])
    g.setdefault("runtime_cflags", [])
    g.setdefault("link", ["-static", "-Wl,--stack,67108864", "-lwinmm", "-lgdi32", "-luser32", "-lopengl32"])
    g.setdefault("ini_defaults", [])
    g.setdefault("ini_header", [])
    return g


GAME = load_profile()
LAUNCHER_VERSION = GAME["launcher_version"]
UA = {"User-Agent": "ps2recomp-launcher"}
MARKER = ".downloaded-by-launcher"     # in a project folder the launcher installed (and so may replace)

# Build tools: llvm-mingw (clang + a MinGW-w64 UCRT sysroot) and an embeddable Python for the code generators,
# pinned and checked (the same versions the Dave Mirra launchers use).
LLVM_NAME = "llvm-mingw-20261104-ucrt-x86_64"
LLVM_URL = "https://github.com/mstorsjo/llvm-mingw/releases/download/20261104/%s.zip" % LLVM_NAME
LLVM_SHA256 = "552191b5754c49a5a20723276a6fc56541ea1922c4c50b7b669022333fc1b40f"
LLVM_SKIP = ("aarch64-w64-mingw32/", "armv7-w64-mingw32/", "i686-w64-mingw32/", "arm64ec-w64-mingw32/")
PY_URL = "https://www.python.org/ftp/python/3.12.8/python-3.12.8-embed-amd64.zip"
PY_SHA256 = "8d3f33be9eb810f23c102f08475af2854e50484b8e4e06275e937be61ce3d2fb"
PY_NAME = "python-3.12.8-embed-amd64"
TOOL_MARK = "ps2l-tools-version.txt"     # in tools/llvm-mingw and tools/python: which pinned version is there


# ---------------------------------------------------------------- paths/config

class Paths:
    def __init__(self, root):
        self.root = os.path.abspath(root)
        self.tools = os.path.join(self.root, "tools")
        self.project = os.path.join(self.root, GAME["project_dir"])
        self.work = os.path.join(self.root, "work")
        self.dl = os.path.join(self.work, "dl")
        self.discfiles = os.path.join(self.work, "disc")
        self.gen = os.path.join(self.work, "gen")
        self.gen_iop = os.path.join(self.work, "gen_iop")
        self.gen_vu = os.path.join(self.work, "gen_vu")
        self.obj = os.path.join(self.work, "obj")
        self.llvm = os.path.join(self.tools, "llvm-mingw")
        self.pydir = os.path.join(self.tools, "python")
        self.game = os.path.join(self.root, "game")
        self.exe = os.path.join(self.game, GAME["exe"])
        self.ini = os.path.join(self.game, GAME["ini"])
        self.cfg = os.path.join(self.root, "launcher.json")

    @property
    def clang(self):
        """The C compiler: PS2L_CLANG (a developer's own llvm-mingw clang) or the downloaded one."""
        return os.environ.get("PS2L_CLANG") or os.path.join(self.llvm, "bin", "x86_64-w64-mingw32-clang.exe")

    @property
    def tool_python(self):
        """Python for the code generators: the downloaded one in the packaged program, else this Python (its
        python.exe when this is pythonw.exe, the windowless one a release starts this file with)."""
        if FROZEN:
            return os.path.join(self.pydir, "python.exe")
        exe = sys.executable
        if os.path.basename(exe).lower() != "python.exe":     # pythonw.exe, renamed in a release (mkrelease.py)
            con = os.path.join(os.path.dirname(exe), "python.exe")
            if os.path.isfile(con):
                return con
        return exe


class Config:
    """launcher.json in the root: what was installed and built, and from what."""
    def __init__(self, path):
        self.path = path
        self.lock = threading.RLock()
        try:
            with open(path, encoding="utf-8") as f:
                self.d = json.load(f)
        except (OSError, ValueError):
            self.d = {}

    def get(self, k, default=None):
        return self.d.get(k, default)

    def set(self, k, v):
        with self.lock:
            self.d[k] = v
            self.save()

    def save(self):
        with self.lock:
            tmp = self.path + ".tmp"
            os.makedirs(os.path.dirname(self.path), exist_ok=True)
            with open(tmp, "w", encoding="utf-8") as f:
                json.dump(self.d, f, indent=1, sort_keys=True)
            os.replace(tmp, self.path)


def default_root():
    return os.path.dirname(os.path.abspath(sys.executable if FROZEN else __file__))


# ---------------------------------------------------------------- helpers

def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch(url, dest, log, sha256=None, label=None):
    """Download url to dest (through a .part file), checking the SHA-256 if given."""
    label = label or os.path.basename(dest)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    part = dest + ".part"
    last = None
    for attempt in range(3):
        try:
            h = hashlib.sha256()
            req = urllib.request.Request(url, headers=UA)
            with urllib.request.urlopen(req, timeout=30) as r, open(part, "wb") as f:
                total = int(r.headers.get("Content-Length") or 0)
                got, shown = 0, -1
                while True:
                    b = r.read(1 << 18)
                    if not b:
                        break
                    f.write(b)
                    h.update(b)
                    got += len(b)
                    if total and got * 10 // total != shown:
                        shown = got * 10 // total
                        log("  %s: %d%% of %.1f MB" % (label, shown * 10, total / 1e6))
            if sha256 and h.hexdigest() != sha256:
                raise Fail("%s failed its checksum (corrupt or tampered download)" % label)
            os.replace(part, dest)
            return
        except (urllib.error.URLError, OSError, TimeoutError, http.client.HTTPException) as e:
            last = e
            log("  %s: %s%s" % (label, e, ", retrying" if attempt < 2 else ""))
            time.sleep(2)
    raise Fail("could not download %s: %s. Check your internet connection." % (label, last))


def safe_extract(zpath, dest, strip=0, skip=(), only=None):
    """Unpack a zip into dest, dropping `strip` leading path parts and refusing any member that would land outside
    dest. only: keep just the members whose path (after dropping strip - 1 parts) starts with this folder."""
    base = os.path.realpath(dest)
    os.makedirs(base, exist_ok=True)
    if only is not None and (strip < 1 or not only.endswith("/")):
        raise ValueError("only= needs strip >= 1 and a folder name ending in /")
    try:
        with zipfile.ZipFile(zpath) as z:
            for info in z.infolist():
                all_parts = [p for p in info.filename.split("/") if p]
                if only is not None and not ("/".join(all_parts[strip - 1:]) + "/").startswith(only):
                    continue
                parts = all_parts[strip:]
                if not parts:
                    continue
                rel = "/".join(parts)
                if any((rel + "/").startswith(s) for s in skip):
                    continue
                target = os.path.realpath(os.path.join(base, *parts))
                if target != base and not target.startswith(base + os.sep):
                    raise Fail("unsafe path in archive: %s" % info.filename)
                if info.is_dir() or info.filename.endswith("/"):
                    os.makedirs(target, exist_ok=True)
                    continue
                os.makedirs(os.path.dirname(target), exist_ok=True)
                with z.open(info) as src, open(target, "wb") as out:
                    shutil.copyfileobj(src, out, 1 << 20)
    except (zipfile.BadZipFile, zlib.error, EOFError):
        raise Fail("the download is damaged; try again")
    except OSError as e:
        if e.errno == errno.EINVAL and e.filename is None:     # offsets that do not match the data
            raise Fail("the download is damaged; try again")
        raise


def rename_dir(src, dst):
    """os.replace for a folder, retried: a virus scanner holding a just-written file open makes it fail a moment."""
    for attempt in range(10):
        try:
            os.replace(src, dst)
            return
        except PermissionError:
            if attempt == 9:
                raise
            time.sleep(0.5)


def replace_dir(tmp, final):
    """Swap tmp in for final; final is moved aside whole first, so a failure never leaves it half deleted."""
    old = final + ".old"
    shutil.rmtree(old, ignore_errors=True)
    if os.path.exists(old):
        raise Fail("%s is left from an earlier update and cannot be deleted (a file in it is open?). "
                   "Close other programs or delete it, then try again." % old)
    moved = False
    if os.path.isdir(final):
        rename_dir(final, old)
        moved = True
    try:
        rename_dir(tmp, final)
    except OSError:
        if moved and not os.path.exists(final):
            rename_dir(old, final)
        raise
    shutil.rmtree(old, ignore_errors=True)


def run(cmd, log, cwd=None, env=None, tag=""):
    """Run a command, streaming its output to log when tag is given. Returns the output text."""
    p = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         creationflags=NO_WINDOW, text=True, errors="replace")
    out = []
    for line in p.stdout:
        out.append(line)
        if tag:
            log(tag + line.rstrip())
    p.wait()
    text = "".join(out)
    if p.returncode != 0:
        raise Fail("%s failed (exit %d)\n%s" % (os.path.basename(cmd[0]), p.returncode, text[-2000:]))
    return text


def write_rsp(path, args):
    """Put args in a response file (clang @file): hundreds of full paths overrun Windows' 32,767 character command line."""
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        for a in args:
            f.write('"%s"\n' % a.replace("\\", "/"))     # clang reads a backslash as an escape


def key_of(*parts):
    h = hashlib.sha256()
    for p in parts:
        h.update(p if isinstance(p, bytes) else str(p).encode("utf-8"))
        h.update(b"\0")
    return h.hexdigest()


def file_bytes(path):
    with open(path, "rb") as f:
        return f.read()


# ---------------------------------------------------------------- build tools

def _tool_current(folder, tool_file, want):
    """True when tool_file is there and folder's version mark names want."""
    if not os.path.isfile(tool_file):
        return False
    try:
        with open(os.path.join(folder, TOOL_MARK), encoding="utf-8") as f:
            return f.read().strip() == want
    except (OSError, ValueError):
        return False


def _mark_tool(folder, name):
    mark = os.path.join(folder, TOOL_MARK)
    with open(mark + ".new", "w", encoding="utf-8") as f:
        f.write(name + "\n")
    os.replace(mark + ".new", mark)


def compiler_id(P):
    """Which compiler builds the objects (part of every object key): the pinned one, or a developer's own by size
    and date, so a different compiler at the same path recompiles everything."""
    if os.environ.get("PS2L_CLANG"):
        try:
            st = os.stat(P.clang)
            return "own %d %d" % (st.st_size, st.st_mtime_ns)
        except OSError:
            return "own missing"
    return LLVM_NAME


def compiler_current(P):
    if os.environ.get("PS2L_CLANG"):
        return os.path.isfile(P.clang)
    return _tool_current(P.llvm, P.clang, LLVM_NAME)


def python_current(P):
    return not FROZEN or _tool_current(P.pydir, P.tool_python, PY_NAME)


def toolchain_ok(P):
    return compiler_current(P) and python_current(P)


def install_toolchain(P, log):
    if not WIN:
        raise Fail("this launcher builds the game on Windows only for now")
    if not compiler_current(P):
        z = os.path.join(P.dl, LLVM_NAME + ".zip")
        if not (os.path.isfile(z) and sha256_file(z) == LLVM_SHA256):
            log("downloading the C compiler (about 190 MB)")
            fetch(LLVM_URL, z, log, LLVM_SHA256, "compiler")
        log("unpacking the compiler")
        tmp = P.llvm + ".tmp"
        shutil.rmtree(tmp, ignore_errors=True)
        safe_extract(z, tmp, strip=1, skip=LLVM_SKIP)
        _mark_tool(tmp, LLVM_NAME)
        replace_dir(tmp, P.llvm)
        os.remove(z)
    else:
        log("build tools: compiler is installed")
    if not python_current(P):
        z = os.path.join(P.dl, "python-embed.zip")
        log("downloading Python for the code generators (about 11 MB)")
        fetch(PY_URL, z, log, PY_SHA256, "python")
        tmp = P.pydir + ".tmp"
        shutil.rmtree(tmp, ignore_errors=True)
        safe_extract(z, tmp)
        _mark_tool(tmp, PY_NAME)
        replace_dir(tmp, P.pydir)
        os.remove(z)
    if not toolchain_ok(P):
        raise Fail("the build tools did not unpack correctly; delete the tools folder and try again")


# ---------------------------------------------------------------- the project (recompilers + runtime)

def project_files():
    files = [os.path.join("tools", "recomp_ee.py"), os.path.join("runtime", "main.c")]
    if GAME["iop_modules"]:
        files.append(os.path.join("tools", "recomp_iop.py"))
    if GAME.get("vu_recipe"):
        files.append(os.path.join("tools", "recomp_vu.py"))
    if GAME.get("vu_recipe"):
        files.append(GAME["vu_recipe"])
    return files


def project_ok(P):
    return all(os.path.isfile(os.path.join(P.project, n)) for n in project_files())


def is_working_copy(P):
    """A project folder the launcher did not download (a developer's own): never replaced."""
    return project_ok(P) and not os.path.isfile(os.path.join(P.project, MARKER))


def version_tuple(tag):
    m = re.fullmatch(r"v?(\d+(?:\.\d+)*)", tag or "")
    return tuple(int(x) for x in m.group(1).split(".")) if m else None


def latest_tag(log, strict=False):
    """Newest vX.Y.Z tag of the project, or None (no tags, or GitHub not reachable)."""
    try:
        req = urllib.request.Request("https://api.github.com/repos/%s/tags?per_page=100" % GAME["repo"], headers=UA)
        with urllib.request.urlopen(req, timeout=20) as r:
            tags = [t["name"] for t in json.load(r)]
    except (urllib.error.URLError, OSError, ValueError, TimeoutError, http.client.HTTPException) as e:
        if strict:
            raise Fail("could not look up the newest version (%s). Try again in a few minutes." % e)
        log("could not look up the newest version: %s" % e)
        return None
    tags = [t for t in tags if version_tuple(t)]
    return max(tags, key=version_tuple) if tags else None


def release_tag():
    """The project version a packaged release was made with (release.sh packs it in), or None."""
    here = getattr(sys, "_MEIPASS", "") if FROZEN else os.path.dirname(os.path.abspath(__file__))
    try:      # packed in (PyInstaller), or next to this file (a release that runs it with the embedded Python)
        with open(os.path.join(here, "release_tag.txt"), encoding="ascii") as f:
            tag = f.read().strip()
        return tag if tag.startswith("v") and version_tuple(tag) else None
    except FileNotFoundError:
        pass
    except (OSError, ValueError):
        return None
    if FROZEN:
        return None
    # a run from source with no release_tag.txt (a developer's): PS2L_RELEASE_TAG; a release's own file always
    # wins over a variable it inherits (Codex)
    tag = os.environ.get("PS2L_RELEASE_TAG", "").strip()
    return tag if tag.startswith("v") and version_tuple(tag) else None


def install_project(P, C, log, force=False, want=None):
    """Download the project at version want (or the newest) unless that one is already installed."""
    if is_working_copy(P):
        log("project: using your own copy in %s (the launcher never replaces it)" % P.project)
        return "local"
    if os.path.isdir(P.project) and not os.path.isfile(os.path.join(P.project, MARKER)) and os.listdir(P.project):
        raise Fail("%s exists but is incomplete and was not made by the launcher, so it is not replaced. "
                   "Move it away, then try again." % P.project)
    tag = want or latest_tag(log, strict=not (project_ok(P) and C.get("tag")))
    have = C.get("tag")
    if project_ok(P) and not force and have and (tag is None or tag == have):
        log("project is up to date (%s)" % have)
        return have
    ref = "refs/tags/" + tag if tag else "refs/heads/main"
    z = os.path.join(P.dl, "project-%s.zip" % (tag or "main"))
    log("downloading the project (%s)" % (tag or "main"))
    fetch("https://github.com/%s/archive/%s.zip" % (GAME["repo"], ref), z, log, None, "project")
    tmp = P.project + ".tmp"
    shutil.rmtree(tmp, ignore_errors=True)
    try:
        # the archive is <repo>-<ref>/<project_dir>/...: unpack just that folder
        safe_extract(z, tmp, strip=2, only=GAME["project_dir"] + "/")
        if not all(os.path.isfile(os.path.join(tmp, n)) for n in project_files()):
            raise Fail("the downloaded project looks wrong (files missing)")
        open(os.path.join(tmp, MARKER), "w").close()
        C.set("tag", None)      # until the new one is in place: a stop in between must not pass the old tag (Codex)
        replace_dir(tmp, P.project)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
        try:
            os.remove(z)
        except OSError:
            pass
    C.set("tag", tag or "main")
    log("project installed: %s" % (tag or "main"))
    return tag or "main"


# ---------------------------------------------------------------- disc image

CHD_MAGIC = b"MComprHD"


def resolve_image(path):
    """The data file behind a .cue (or the .bin/.iso itself)."""
    if not path or not os.path.isfile(path):
        raise DiscFail("game image not found: %s" % (path or "(none chosen)"))
    if path.lower().endswith(".cue"):
        with open(path, encoding="utf-8", errors="replace") as f:
            m = re.search(r'^\s*FILE\s+"(.+?)"', f.read(), re.M | re.I)
        if not m:
            raise DiscFail("%s has no FILE line" % os.path.basename(path))
        b = os.path.join(os.path.dirname(os.path.abspath(path)), m.group(1))
        if not os.path.isfile(b):
            raise DiscFail("%s names %s, which is not next to it" % (os.path.basename(path), m.group(1)))
        return b
    return path


def image_present(path):
    try:
        return os.path.isfile(resolve_image(path))
    except (Fail, OSError):
        return False


class Image:
    """Reads files by path (subfolders included) from a 2048-byte-sector .iso or a raw 2352-byte-sector .bin."""
    def __init__(self, path):
        self.path = resolve_image(path)
        with open(self.path, "rb") as f:
            if f.read(8) == CHD_MAGIC:
                raise DiscFail("%s is a .chd: this version reads .iso images only. Convert it back to an .iso "
                               "(chdman extractdvd), or use your original .iso" % os.path.basename(self.path))
        n = os.path.getsize(self.path)
        sizes = [s for s in (2048, 2352) if n % s == 0]
        if not sizes:
            raise DiscFail("%s is not a disc image (its size fits neither .iso nor .bin sectors)"
                           % os.path.basename(self.path))
        self.f = open(self.path, "rb")
        # a .bin can also divide by 2048: the sector size is the one that finds the file system header (Codex)
        self.ss = sizes[0]
        for s in sizes:
            self.ss = s
            if self.sector(16)[1:6] == b"CD001":
                return
        self.ss = sizes[0]      # no header at either size: root() says it is not a game disc

    def close(self):
        self.f.close()

    def sector(self, lba):
        self.f.seek(lba * self.ss)
        raw = self.f.read(self.ss)
        if len(raw) < self.ss:      # a truncated image: never hand zeros to the translators (Codex)
            raise DiscFail("%s ends before its file system says (an incomplete copy?)" % os.path.basename(self.path))
        if self.ss == 2048:
            return raw
        return raw[24:24 + 2048] if raw[15] == 2 else raw[16:16 + 2048]

    def _dir(self, lba, size, dirs=False):
        """{NAME: (lba, size)} for the files (or, with dirs, the subfolders) of one directory."""
        if not 0 < size <= 1 << 20:
            raise Fail("%s: bad directory on the disc" % os.path.basename(self.path))
        data = b"".join(self.sector(lba + i) for i in range((size + 2047) // 2048))[:size]
        out, p = {}, 0
        while p + 34 <= len(data):
            n = data[p]
            if n == 0:
                p = (p // 2048 + 1) * 2048
                continue
            k = data[p + 32]
            name = data[p + 33:p + 33 + k].decode("ascii", "replace").split(";")[0]
            if bool(data[p + 25] & 2) == dirs and name not in ("\0", "\1"):
                out[name.upper()] = (struct.unpack_from("<I", data, p + 2)[0], struct.unpack_from("<I", data, p + 10)[0])
            p += n
        return out

    def root(self, dirs=False):
        pvd = self.sector(16)
        if pvd[1:6] != b"CD001":
            raise Fail("%s is not a game disc image (no ISO 9660 file system)" % os.path.basename(self.path))
        return self._dir(struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0], dirs)

    def read(self, name):
        """A file by its path, e.g. SLUS_204.19 or WRC/IRX/EVO_OPT4.IRX."""
        parts = name.upper().split("/")
        if len(parts) == 1:
            ent = self.root().get(parts[0])
        else:
            d = self.root(dirs=True).get(parts[0])
            for sub in parts[1:-1]:
                d = d and self._dir(d[0], d[1], dirs=True).get(sub)
            ent = d and self._dir(d[0], d[1]).get(parts[-1])
        if not ent:
            raise DiscFail("%s is not on this disc: is it %s (%s)?" % (name, GAME["name"], GAME["serial"]))
        lba, size = ent
        return b"".join(self.sector(lba + i) for i in range((size + 2047) // 2048))[:size]


def image_fingerprint(path):
    b = resolve_image(path)
    st = os.stat(b)
    return "%s|%d|%d" % (os.path.abspath(b), st.st_size, st.st_mtime_ns)


def identify(C, path):
    """The boot file the disc's SYSTEM.CNF names (e.g. SLUS_204.19), or "" if none. Cached per image."""
    fp = image_fingerprint(path)
    cached = C.get("ident", {}).get(fp)
    if cached is None:
        im = Image(path)
        try:
            cnf = im.read("SYSTEM.CNF").decode("ascii", "replace")
            m = re.search(r"BOOT2\s*=\s*cdrom0:\\?([^;\s]+)", cnf, re.I)
            cached = m.group(1).upper() if m else ""
        except Fail:
            cached = ""
        finally:
            im.close()
        with C.lock:
            C.d.setdefault("ident", {})[fp] = cached
            C.save()
    return cached


def check_disc(C, path):
    """Raise DiscFail unless path is this game."""
    have = identify(C, path)
    if have != GAME["elf"]:
        raise DiscFail("this image is %s, not %s (%s)" % (("a disc that boots " + have) if have else "not a PS2 game disc",
                                                     GAME["name"], GAME["serial"]))


# ---------------------------------------------------------------- generate

def _subst(args, P):
    return [a.replace("{project}", P.project) for a in args]


def gen_inputs(P):
    pr = P.project
    files = [os.path.join(pr, "tools", n) for n in ("recomp_ee.py", "recomp_iop.py", "recomp_vu.py")]
    files += [a for a in _subst(GAME["ee_args"], P) if os.path.isfile(a)]      # e.g. extra_ee.txt
    if GAME.get("vu_recipe"):
        files.append(os.path.join(pr, GAME["vu_recipe"]))
    return files


def regen_key(P, disc):
    return key_of("gen1", image_fingerprint(disc), json.dumps([GAME["ee_args"], GAME["iop_modules"]]),
                  *[file_bytes(p) for p in gen_inputs(P)])


def generated_ok(P, C, disc):
    try:
        return (bool(disc) and project_ok(P) and C.get("regen_key") == regen_key(P, disc)
                and os.path.isfile(os.path.join(P.gen, "table.c"))
                and (not GAME.get("vu_recipe") or os.path.isfile(os.path.join(P.gen_vu, "vu1_rec.h")))
                and all(os.path.isfile(os.path.join(P.gen_iop, "iop_%s.c" % n)) for _f, n, _a in GAME["iop_modules"])
                and bool(C.get("gen_files"))
                and all(os.path.isfile(os.path.join(P.work, f)) for f in C.get("gen_files")))
    except (Fail, OSError):
        return False


def build_vu_snapshots(P, log):
    """Rebuild the VU1 code snapshots from the game's own files: the recipe says where each piece is."""
    with open(os.path.join(P.project, GAME["vu_recipe"]), encoding="utf-8") as f:
        recipe = json.load(f)
    cache, outs = {}, []
    for snap in recipe["snapshots"]:
        code = bytearray(snap["size"])
        for pc in snap["pieces"]:
            name = pc.get("from_file", snap.get("from_file"))
            if name not in cache:
                cache[name] = file_bytes(os.path.join(P.discfiles, name))
            piece = cache[name][pc["file"]:pc["file"] + pc["len"]]
            if len(piece) != pc["len"]:
                raise Fail("%s is shorter than expected: is the disc %s?" % (name, GAME["serial"]))
            code[pc["vu"]:pc["vu"] + pc["len"]] = piece
        if hashlib.sha256(code).hexdigest() != snap["sha256"]:
            raise Fail("a VU1 program read from the disc does not match: is the disc %s (%s)?"
                       % (GAME["name"], GAME["serial"]))
        base = os.path.join(P.gen_vu, "vu1_%s" % snap["hash"])
        with open(base + ".bin", "wb") as f:
            f.write(code)
        with open(base + ".pcs", "w") as f:
            f.write("\n".join(snap["pcs"]) + "\n")
        outs.append(base + ".bin")
    log("  %d VU1 program(s) rebuilt from the disc" % len(outs))
    return outs


def generate(P, C, disc, log):
    if generated_ok(P, C, disc):
        log("generated code is up to date")
        return
    if not project_ok(P):
        raise Fail("the project is missing (download)")
    check_disc(C, disc)
    key = regen_key(P, disc)
    py = P.tool_python
    tools = os.path.join(P.project, "tools")
    C.set("regen_key", None)
    for d in (P.discfiles, P.gen, P.gen_iop, P.gen_vu):
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
    log("reading the game files from the disc image")
    im = Image(disc)
    try:
        for path in [GAME["elf"]] + [f for f, _n, _a in GAME["iop_modules"]]:
            with open(os.path.join(P.discfiles, path.split("/")[-1]), "wb") as f:
                f.write(im.read(path))
    finally:
        im.close()
    elf = os.path.join(P.discfiles, GAME["elf"])
    log("translating the game code (EE)")
    run([py, "-I", os.path.join(tools, "recomp_ee.py"), elf, P.gen] + _subst(GAME["ee_args"], P), log, cwd=P.project)
    for fpath, name, addr in GAME["iop_modules"]:
        log("translating %s (IOP)" % fpath)
        run([py, "-I", os.path.join(tools, "recomp_iop.py"), os.path.join(P.discfiles, fpath.split("/")[-1]), name, addr,
             P.gen_iop], log, cwd=P.project)
    if GAME.get("vu_recipe"):
        log("translating the VU1 microcode")
        snaps = build_vu_snapshots(P, log)
        run([py, "-I", os.path.join(tools, "recomp_vu.py"), os.path.join(P.gen_vu, "vu1_rec.h")] + snaps, log,
            cwd=P.project)
    # every generated file, so a later check notices one gone (not only the sentinels) (Codex)
    C.set("gen_files", sorted(os.path.relpath(os.path.join(dp, n), P.work).replace(os.sep, "/")
                              for d in (P.gen, P.gen_iop, P.gen_vu) for dp, _ds, fs in os.walk(d) for n in fs))
    C.set("regen_key", key)
    log("code translated")


# ---------------------------------------------------------------- compile

def _c_files(d):
    return [os.path.join(d, n) for n in sorted(os.listdir(d)) if n.endswith(".c")] if os.path.isdir(d) else []


def _sources(P):
    """The C files to compile, and every other file they may include: all non-.c files under runtime/ (its
    subfolders too, e.g. runtime/vulkan/*.h) and the headers of the generated folders (Codex)."""
    rt = os.path.join(P.project, "runtime")
    src = _c_files(rt) + _c_files(P.gen) + _c_files(P.gen_iop) + _c_files(P.gen_vu)
    hdr = []
    for dp, ds, fs in os.walk(rt):
        ds.sort()
        hdr += [os.path.join(dp, n) for n in sorted(fs) if not (dp == rt and n.endswith(".c"))]
    for d in (P.gen, P.gen_iop, P.gen_vu):
        if os.path.isdir(d):
            hdr += [os.path.join(d, n) for n in sorted(os.listdir(d)) if n.endswith(".h")]
    return src, hdr


def _name(P, p):
    """A file's name in the keys: its path under the root, so runtime/vulkan/x.h and runtime/x.h differ."""
    return os.path.relpath(p, P.root).replace(os.sep, "/")


def _flags(P, src):
    f = list(GAME["cflags"]) + ["-I", os.path.join(P.project, "runtime"), "-I", P.gen, "-I", P.gen_vu]
    if os.path.dirname(src) == os.path.join(P.project, "runtime"):
        f += GAME["runtime_cflags"]
    else:
        f += ["-w"]
    return f


def _link_args():
    return list(GAME["link"])


def build_key(P):
    src, hdr = _sources(P)
    h = hashlib.sha256(b"build2")    # build2: runtime/*.rc linked in (an exe built without them is rebuilt)
    flags = [a for d in (os.path.join(P.project, "runtime"), P.gen) for a in _flags(P, os.path.join(d, "x.c"))
             if not os.path.isabs(a)]
    h.update(repr((_link_args(), compiler_id(P), flags)).encode())
    for p in hdr + src:
        h.update(_name(P, p).encode())
        h.update(file_bytes(p))
    elf = os.path.join(P.discfiles, GAME["elf"])    # the ELF installed next to the game is part of the build (Codex)
    h.update(file_bytes(elf) if os.path.isfile(elf) else b"no elf")
    return h.hexdigest()


def built_ok(P, C):
    try:
        return (os.path.isfile(P.exe) and os.path.isfile(os.path.join(P.game, GAME["elf"]))
                and os.path.isdir(P.gen) and C.get("build_key") == build_key(P))
    except OSError:
        return False


def default_ini_text():
    out = ["# " + line for line in GAME["ini_header"]] + [""]
    for key, value, comment in GAME["ini_defaults"]:
        if comment:
            out.append("# " + comment)
        out.append("%s = %s" % (key, value))
    return "\n".join(out) + "\n"


def compile_resources(P, env):
    """Windows resources: each runtime/*.rc (e.g. the game's manifest) compiled to an object for the link. Their
    files are in the build key already (_sources: every non-.c file under runtime/). Built every link: a few ms."""
    rt = os.path.join(P.project, "runtime")
    rcs = sorted(n for n in os.listdir(rt) if n.endswith(".rc")) if os.path.isdir(rt) else []
    if not rcs:
        return []
    bindir = os.path.dirname(P.clang)
    windres = next((w for w in (os.path.join(bindir, "x86_64-w64-mingw32-windres.exe"), os.path.join(bindir, "windres.exe"),
                                 shutil.which("windres")) if w and os.path.isfile(w)), None)
    if not windres:    # PS2L_CLANG naming a compiler with no windres beside it, and none on PATH (Codex)
        raise Fail("windres was not found next to %s: it builds the game's manifest" % P.clang)
    out = []
    for n in rcs:
        o = os.path.join(P.obj, "runtime_" + n + ".o")    # runtime_wrc.rc.o: never a .c file's object name
        # run in runtime/: the .rc names its files relative to itself; no preprocessor (no #include in it)
        run([windres, "--no-preprocess", n, "-O", "coff", "-o", o + ".tmp"], lambda s: None, cwd=rt, env=env)
        os.replace(o + ".tmp", o)
        out.append(o)
    return out


def record_build_tag(P, C, cache_hit=False):
    """The project version the built exe is a build of (MH2_VERSION for the game's log and title); none for a
    developer's own copy. Set right after a new exe replaced the old one, and when a build finds the game up to date
    (build_key then matches the installed project's sources). On that cache hit an unknown installed tag (cleared by
    a project update that did not finish) keeps the recorded one instead of erasing it (Codex)."""
    tag = C.get("tag")
    if is_working_copy(P):
        C.set("build_tag", None)
    elif isinstance(tag, str) and tag:
        C.set("build_tag", tag)
    elif not cache_hit:
        C.set("build_tag", None)


def version_env(env, var, C):
    """env for the game with var = the built version, or without var when there is none (an inherited value must
    not label a build it does not belong to)."""
    btag = C.get("build_tag")
    if isinstance(btag, str) and btag:
        return dict(env or os.environ, **{var: btag})
    if var in (env or os.environ):
        env = dict(env or os.environ)
        env.pop(var)
    return env


def place_runtime_files(P, log):
    """Files the game loads from its own folder (game.json "runtime_files", paths under the project, e.g. SDL3.dll for
    PlayStation and Switch pads): copied next to the exe when missing or different. Best effort: a file in use (the
    game running) or a missing one is logged and the game still starts (it falls back, e.g. to XInput pads)."""
    for rel in GAME.get("runtime_files", []):
        src = os.path.join(P.project, *rel.split("/"))
        dst = os.path.join(P.game, os.path.basename(src))
        try:
            if os.path.isfile(dst) and file_bytes(dst) == file_bytes(src):
                continue
            os.makedirs(P.game, exist_ok=True)
            shutil.copyfile(src, dst + ".new")
            os.replace(dst + ".new", dst)
            log("%s placed next to the game" % os.path.basename(src))
        except OSError as e:
            log("%s could not be placed next to the game (%s)" % (os.path.basename(src), e))
            try:
                os.remove(dst + ".new")
            except OSError:
                pass


def compile_game(P, C, log, progress=None):
    if not toolchain_ok(P):
        raise Fail("the build tools are not downloaded yet (download)")
    if built_ok(P, C):
        place_runtime_files(P, log)
        record_build_tag(P, C, cache_hit=True)
        log("game is up to date")
        return
    bk = build_key(P)
    src, hdr = _sources(P)
    hh = hashlib.sha256(b"".join(_name(P, p).encode() + b"\0" + file_bytes(p) for p in hdr)).hexdigest()
    cid = compiler_id(P)
    os.makedirs(P.obj, exist_ok=True)
    keyfile = os.path.join(P.obj, "keys.json")
    try:
        with open(keyfile) as f:
            keys = json.load(f)
    except (OSError, ValueError):
        keys = {}
    env = dict(os.environ)
    env["PATH"] = os.path.dirname(P.clang) + os.pathsep + env.get("PATH", "")
    todo, objs, newkeys = [], [], {}
    for p in src:
        tag = os.path.basename(os.path.dirname(p)) + "_" + os.path.basename(p)     # runtime_main.c, gen_code_000.c
        o = os.path.join(P.obj, tag[:-2] + ".o")
        objs.append(o)
        k = key_of(hh, " ".join(_flags(P, p)), P.clang, cid, file_bytes(p))
        newkeys[tag] = k
        if not (os.path.isfile(o) and keys.get(tag) == k):
            todo.append((tag, p, o))
    todo.sort(key=lambda t: os.path.getsize(t[1]), reverse=True)     # the largest first: the build ends sooner
    log("compiling %d of %d files%s" % (len(todo), len(src), " (the first build takes a few minutes)" if len(todo) > 20 else ""))
    done, errors, ok_done = [0], [], {}
    lock = threading.Lock()

    def one(t):
        tag, p, o = t
        if errors:
            return
        tmp = o + ".tmp"
        try:
            run([P.clang, "-c", p, "-o", tmp] + _flags(P, p), lambda s: None, cwd=P.root, env=env)
            os.replace(tmp, o)
            ok_done[tag] = True
        except Fail as e:
            errors.append(str(e))
        with lock:
            done[0] += 1
            if progress:
                progress(done[0], len(todo))
            if done[0] % 10 == 0 or done[0] == len(todo):
                log("  %d / %d" % (done[0], len(todo)))

    if todo:
        for tag, _p, _o in todo:
            keys.pop(tag, None)
        # saved before compiling: an interrupted build must not leave a new object under its old key (Codex)
        with open(keyfile, "w") as f:
            json.dump(keys, f)
        with ThreadPoolExecutor(max_workers=max(1, os.cpu_count() or 2)) as ex:
            list(ex.map(one, todo))
        if errors:     # keep the keys of what did compile, so the next build does not redo it
            pending = set(t[0] for t in todo)
            with open(keyfile, "w") as f:
                json.dump({k: v for k, v in newkeys.items() if k not in pending or ok_done.get(k)}, f)
            raise Fail("compile error:\n" + errors[0])
    with open(keyfile, "w") as f:
        json.dump(newkeys, f)
    log("linking")
    # cleared before the exe is replaced: a build that fails after that must not leave the old record (a watch the
    # new exe may lack) with it; set again only when the whole build is done (Codex)
    C.set("build_watch", None)
    os.makedirs(P.game, exist_ok=True)
    tmp = P.exe + ".new"
    rsp = os.path.join(P.obj, "link.rsp")
    write_rsp(rsp, objs + compile_resources(P, env))
    # forward slashes: a link line this long makes clang double the backslashes, and lld then can't open \\server\share
    run([P.clang, "@" + rsp, "-o", tmp.replace("\\", "/")] + _link_args(), log, cwd=P.root, env=env)
    if not os.path.isfile(P.ini):
        with open(P.ini, "w", encoding="utf-8", newline="\n") as f:
            f.write(default_ini_text())
    try:
        os.replace(tmp, P.exe)
    except OSError:
        os.remove(tmp)
        raise Fail("%s is in use: close the game and build again" % GAME["exe"])
    # the version this exe is built from, as soon as it is the one on disk: a link or replace that fails keeps the
    # old exe and its tag (Codex); none for a developer's own copy
    record_build_tag(P, C)
    # the game's ELF (the runtime loads it at start) goes in last: RecompLauncher takes it as "built" (prepare.done)
    elf = os.path.join(P.game, GAME["elf"])
    shutil.copyfile(os.path.join(P.discfiles, GAME["elf"]), elf + ".new")
    os.replace(elf + ".new", elf)
    place_runtime_files(P, log)       # before build_key: RecompLauncher may start the game right after
    C.set("build_watch", source_watches(src))      # before build_key: play trusts it for this build
    C.set("build_key", bk)
    log("game built: %s" % P.exe)


def build_all(P, C, disc, log, progress=None):
    if not disc:
        raise DiscFail("choose your disc image with --disc=FILE")
    if not toolchain_ok(P) or not project_ok(P):
        raise Fail("download the build tools and the project first (download)")
    generate(P, C, disc, log)
    compile_game(P, C, log, progress)


# ---------------------------------------------------------------- play

def _rotate_logs(P):
    """Keep the logs of the last 3 runs: <log>, <log>.1, <log>.2 (the newest first)."""
    base = os.path.join(P.game, GAME["log"])
    stem, ext = os.path.splitext(base)
    for n in (2, 1):
        older = "%s.%d%s" % (stem, n, ext)
        newer = base if n == 1 else "%s.%d%s" % (stem, n - 1, ext)
        try:
            if os.path.isfile(newer):
                os.replace(newer, older)
        except OSError:
            pass
    return base


def one_folder():
    """True when packed by PyInstaller in one-folder mode (_internal beside the exe): one process, the one
    RecompLauncher starts and ends. False for a one-file program (a starter plus this process) or a run from source."""
    meipass = getattr(sys, "_MEIPASS", None)
    if not (FROZEN and meipass):
        return False
    norm = lambda p: os.path.normcase(os.path.abspath(p))
    return norm(os.path.dirname(meipass)) == norm(os.path.dirname(sys.executable))


def source_watches(src):
    """True when the game's runtime reads the profile's watch variable (so it closes itself when this program ends):
    the name as a quoted C string (getenv("WRC_WATCH_PID")), not a mention in a comment (Codex)."""
    name = GAME.get("watch_env")
    if not name:
        return False
    for p in src:
        if os.path.basename(os.path.dirname(p)) != "runtime":     # the generated game code never names it
            continue
        try:
            if b'"' + name.encode() + b'"' in file_bytes(p):
                return True
        except OSError:
            pass
    return False


def watches(C):
    """The built game watches this program: the profile names a watch variable and the last build's source read it."""
    return bool(GAME.get("watch_env")) and C.get("build_watch") is True


def play(P, C, log, wait=False, extra=()):
    """Start the built game; with wait, stay until it ends and return its exit code. extra: arguments for the game."""
    if not os.path.isfile(P.exe):
        raise Fail("the game is not built yet (run prepare, or build)")
    disc = C.get("disc")
    if not disc:
        raise DiscFail("no game image chosen (--disc=FILE)")
    check_disc(C, disc)
    if not os.path.isfile(P.ini):   # deleted since the build: the defaults again, so the game can save into it
        with open(P.ini, "w", encoding="utf-8", newline="\n") as f:
            f.write(default_ini_text())
    place_runtime_files(P, log)       # an install from before they existed, or one deleted by hand
    args = [P.exe, "--image", os.path.abspath(resolve_image(disc))] + list(extra) + [P.game]
    logpath = _rotate_logs(P)
    # A game built with a watch (game.json "watch_env", e.g. WRC_WATCH_PID) watches this process and closes itself
    # cleanly when it ends (RecompLauncher's Close Game ends this program). Only when this program is the process
    # RecompLauncher ends: from source, or packed one-folder (a one-file program runs under a separate starter).
    watched = wait and watches(C) and not (FROZEN and not one_folder())
    env = dict(os.environ, **{GAME["watch_env"]: str(os.getpid())}) if watched else None
    if GAME.get("version_env"):   # the version the exe was built from, for the game's log and window title
        env = version_env(env, GAME["version_env"], C)
    logf = open(logpath, "w")       # what the game prints, for when something goes wrong
    try:
        proc = subprocess.Popen(args, cwd=P.game, stdout=logf, stderr=subprocess.STDOUT, creationflags=NO_WINDOW,
                                env=env)
    finally:
        logf.close()
    if not wait:
        log("started the game (its messages go to %s)" % logpath)
        return 0
    # A game that does not watch is kept in a job while waiting: when this program is ended, Windows ends the game
    # at once (nothing saved). Not for a watched game: the job would end it before it can close itself.
    job = end_with_us(proc) if WIN and not watched else None
    if WIN and not watched and not job:
        _try_log(log, "note: the game could not be tied to this program; closing it here may leave the game running")
    try:
        _try_log(log, "started the game (its messages go to %s)" % logpath)
        return proc.wait()
    finally:
        if job:
            import ctypes
            ctypes.windll.kernel32.CloseHandle(job)


def end_with_us(proc):
    """Put proc in a job that Windows closes, ending proc, when this program ends. The job handle, or None."""
    try:
        import ctypes
        from ctypes import wintypes
        k32 = ctypes.windll.kernel32
        k32.CreateJobObjectW.restype = wintypes.HANDLE
        k32.OpenProcess.restype = wintypes.HANDLE
        k32.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
        k32.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
        k32.CloseHandle.argtypes = [wintypes.HANDLE]

        class Basic(ctypes.Structure):
            _fields_ = [("PerProcessUserTimeLimit", ctypes.c_int64), ("PerJobUserTimeLimit", ctypes.c_int64),
                        ("LimitFlags", wintypes.DWORD), ("MinimumWorkingSetSize", ctypes.c_size_t),
                        ("MaximumWorkingSetSize", ctypes.c_size_t), ("ActiveProcessLimit", wintypes.DWORD),
                        ("Affinity", ctypes.c_size_t), ("PriorityClass", wintypes.DWORD),
                        ("SchedulingClass", wintypes.DWORD)]

        class Io(ctypes.Structure):
            _fields_ = [(n, ctypes.c_uint64) for n in ("ReadOps", "WriteOps", "OtherOps", "ReadBytes", "WriteBytes",
                                                       "OtherBytes")]

        class Extended(ctypes.Structure):
            _fields_ = [("Basic", Basic), ("Io", Io), ("ProcessMemoryLimit", ctypes.c_size_t),
                        ("JobMemoryLimit", ctypes.c_size_t), ("PeakProcessMemoryUsed", ctypes.c_size_t),
                        ("PeakJobMemoryUsed", ctypes.c_size_t)]
        job = k32.CreateJobObjectW(None, None)
        if not job:
            return None
        info = Extended()
        info.Basic.LimitFlags = 0x2000   # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        h = k32.OpenProcess(0x0101, False, proc.pid)   # PROCESS_SET_QUOTA | PROCESS_TERMINATE
        ok = (h and k32.SetInformationJobObject(job, 9, ctypes.byref(info), ctypes.sizeof(info))
              and k32.AssignProcessToJobObject(job, h))
        if h:
            k32.CloseHandle(h)
        if not ok:
            k32.CloseHandle(job)
            return None
        return job
    except (OSError, AttributeError, ImportError):
        return None


def _try_log(log, text):
    try:
        log(text)
    except (OSError, ValueError):   # no one reads this program's output any more
        pass


# ---------------------------------------------------------------- status and commands

def status(P, C):
    """(label, ok, command_that_fixes_it) for each requirement."""
    disc = C.get("disc")
    disc_ok = False
    try:
        if disc:
            check_disc(C, disc)
            disc_ok = True
    except (Fail, OSError):
        pass
    return [
        ("Build tools", toolchain_ok(P), "download"),
        ("Project files", project_ok(P), "download"),
        ("Your game (%s)" % GAME["serial"], disc_ok, "--disc=FILE"),
        ("Game code generated", generated_ok(P, C, disc) if disc_ok else False, "build"),
        ("Game built", built_ok(P, C) if disc_ok else os.path.isfile(P.exe), "build"),
    ]


def open_session(root, disc=None):
    # RecompLauncher gives its data folder as RECOMPLAUNCHER_DATA too, also when this program starts with no arguments
    P = Paths(root or os.environ.get("RECOMPLAUNCHER_DATA") or default_root())
    C = Config(P.cfg)
    if disc:
        check_disc(C, disc)
        C.set("disc", os.path.abspath(disc))
    return P, C


NEEDS_DOWNLOADS = 10    # prepare's exit code; the game's own codes (1, 3, 4, 5, 6) mean something else
BAD_DISC = 7            # the disc image is missing or another game (recomplauncher.json exit_codes explains it)


def prepare(P, C, accept, log):
    """RecompLauncher's setup step: no window, nothing asked. Downloads the build tools and the project only with
    accept (the player ticked it on the setup screen), then builds the game from the chosen disc. Prints lines
    "progress <0 to 1> <text>". Returns 0 when the game is built, NEEDS_DOWNLOADS (10) when downloads are needed but
    not allowed; a failure raises Fail."""
    def say(f, text):
        print("progress %.3f %s" % (min(max(f, 0.0), 1.0), text), flush=True)
    disc = C.get("disc")
    if not disc:
        raise DiscFail("prepare: no disc image given (--disc=FILE)")
    if not (toolchain_ok(P) and project_ok(P)) and not accept:
        print("the build tools and the project are not downloaded yet, and --accept-downloads was not given", flush=True)
        return NEEDS_DOWNLOADS
    if not toolchain_ok(P):
        say(0.01, "Downloading the C compiler")

        def download_log(s):   # fetch logs "  compiler: 40% of 190.0 MB": show it on the setup screen too
            m = re.match(r"\s*(compiler|python): (\d+)% of", s)
            if m:
                lo, span = (0.01, 0.15) if m.group(1) == "compiler" else (0.16, 0.03)
                say(lo + span * int(m.group(2)) / 100, "Downloading the %s (%s%%)"
                    % ("C compiler" if m.group(1) == "compiler" else "Python", m.group(2)))
            log(s)
        install_toolchain(P, download_log)
    if not project_ok(P):
        say(0.2, "Downloading the project")
        install_project(P, C, log, want=release_tag())
    elif not accept and release_tag() and release_tag() != C.get("tag") and not is_working_copy(P):
        print("this release needs project version %s (installed: %s), and --accept-downloads was not given"
              % (release_tag(), C.get("tag", "none")), flush=True)
        return NEEDS_DOWNLOADS
    elif accept and release_tag():   # a packaged release builds its own project version
        say(0.2, "Getting project version %s" % release_tag())
        install_project(P, C, log, want=release_tag())
    if generated_ok(P, C, disc) and built_ok(P, C):
        record_build_tag(P, C, cache_hit=True)
        say(1, "Already built")
        return 0
    say(0.25, "Translating the game's code from your disc")
    generate(P, C, disc, log)
    say(0.4, "Building the game")

    def build_log(s):
        if s == "linking":
            say(0.97, "Linking")
        log(s)
    compile_game(P, C, build_log,
                 lambda d, n: say(0.4 + 0.55 * d / max(n, 1), "Building the game (%d of %d files)" % (d, n)))
    say(1, "Ready to play")
    return 0


def parse_args(argv):
    """(root, disc, accept_downloads, the command and its words) from the command line."""
    root, disc, cmd, accept = None, None, [], False
    it = iter(argv)
    for a in it:
        if a == "--root":
            root = next(it, None)
        elif a == "--disc":
            disc = next(it, None)
        elif a.startswith("--disc="):
            disc = a[len("--disc="):]
        elif a == "--accept-downloads":
            accept = True
        else:
            cmd.append(a)
    return root, disc, accept, cmd


def cli(argv):
    root, disc, accept, cmd = parse_args(argv)
    try:
        P, C = open_session(root, disc)
    except DiscFail as e:
        print("error: %s" % e, flush=True)
        return BAD_DISC
    except (Fail, OSError) as e:
        print("error: %s" % e, flush=True)
        return 1
    log = lambda s: print(s, flush=True)
    what = cmd[0] if cmd else "status"
    try:
        if what == "status":
            print("%s, launcher %s, root: %s" % (GAME["name"], LAUNCHER_VERSION, P.root))
            for label, ok, fix in status(P, C):
                print("%s %s%s" % ("OK " if ok else "-- ", label, "" if ok else "   (%s)" % fix))
            print("game image: %s" % C.get("disc", "none"))
        elif what == "prepare":
            return prepare(P, C, accept, log)
        elif what == "download":
            install_toolchain(P, log)
            install_project(P, C, log, want=release_tag())
        elif what == "update":
            install_project(P, C, log)
        elif what == "build":
            build_all(P, C, C.get("disc"), log)
        elif what == "play":
            play(P, C, log)
        elif what == "run":            # like play, but stays until the game ends and returns its exit code
            return play(P, C, log, wait=True, extra=cmd[1:])
        else:
            print(__doc__)
            return 2
    except DiscFail as e:
        print("error: %s" % e, flush=True)
        return BAD_DISC
    except (Fail, OSError) as e:
        print("error: %s" % e, flush=True)
        return 1
    return 0


def attach_std_streams():
    """The packaged program has no console, so Python gives it no stdout and stderr. When whoever started it handed
    it a pipe or a file (RecompLauncher reads the setup step's progress lines that way), write there."""
    if sys.stdout is not None:
        # run by the release's Python into a pipe: the stream is there, but in Windows' code page, where a path with
        # another letter raises an error. RecompLauncher reads UTF-8.
        for st in (sys.stdout, sys.stderr):
            if hasattr(st, "reconfigure"):
                st.reconfigure(encoding="utf-8", errors="replace")
        return
    streams = []
    try:
        import ctypes
        import msvcrt
        k32 = ctypes.windll.kernel32
        k32.GetStdHandle.restype = ctypes.c_void_p
        for which in (-11, -12):    # STD_OUTPUT_HANDLE, STD_ERROR_HANDLE
            h = k32.GetStdHandle(which)
            if h in (None, 0, ctypes.c_void_p(-1).value) or k32.GetFileType(ctypes.c_void_p(h)) == 0:
                streams.append(None)
                continue
            streams.append(os.fdopen(msvcrt.open_osfhandle(h, os.O_WRONLY), "w", encoding="utf-8", errors="replace"))
    except (OSError, AttributeError, ValueError, ImportError):
        streams = []
    out = streams[0] if streams else None
    err = streams[1] if len(streams) > 1 else None
    sink = None if (out and err) else open(os.devnull, "w", encoding="utf-8", errors="replace")
    sys.stdout = out or err or sink
    sys.stderr = err or out or sink


def message_box(text):
    """Say something when started without a console (a double click), where nothing printed is seen."""
    if not WIN:
        return
    try:
        import ctypes
        ctypes.windll.user32.MessageBoxW(None, text, GAME["name"], 0x40)
    except (OSError, AttributeError, ImportError):
        pass


COMMANDS = {"status", "prepare", "download", "update", "build", "play", "run", "-h", "--help", "help"}


def main(argv):
    attach_std_streams()
    if any(a in COMMANDS for a in argv):
        return cli(argv)
    # no command (a double click, or RecompLauncher with Easy Setup skipped): start the game when it is built
    try:
        root, disc, _accept, words = parse_args(argv)
        P, C = open_session(root, disc)
        chosen = C.get("disc")
        if os.path.isfile(P.exe) and chosen and image_present(chosen):
            return play(P, C, lambda s: print(s, flush=True), wait=True, extra=words)
        if os.path.isfile(P.exe) and chosen:
            message = "The game is built, but its disc image is not where it was (%s). Put it back, or pick it again." % chosen
        elif os.path.isfile(P.exe):
            message = "The game is built, but no disc image is chosen: pick it with --disc=FILE or in RecompLauncher."
        else:
            message = ("The game is not set up yet. Install it with RecompLauncher (recomplauncher.com), which builds "
                       "it from your own disc, or run this program with --disc=<your disc image> prepare --accept-downloads.")
    except (Fail, OSError) as e:
        message = "%s cannot start: %s" % (GAME["name"], e)
    print(message, flush=True)
    message_box(message)
    return 1


def guarded_main(argv):
    """main, but nothing escapes: in the packaged program an uncaught error would open a dialog and hold up
    RecompLauncher's windowless setup step."""
    try:
        return main(argv)
    except Exception as e:
        text = "%s: %s: %s" % (GAME["name"], type(e).__name__, e)
        try:
            print("error: " + text, flush=True)
        except Exception:
            pass
        if not any(a in COMMANDS for a in argv):
            message_box(text)
        return 1


if __name__ == "__main__":
    sys.exit(guarded_main(sys.argv[1:]))
