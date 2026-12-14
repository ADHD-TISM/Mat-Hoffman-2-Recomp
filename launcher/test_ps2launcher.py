#!/usr/bin/env python3
"""Offline tests for ps2launcher.py and mkmanifest.py: no network, no game data (a tiny ISO 9660 image is made
in memory). Run: python -I launcher/test_ps2launcher.py"""
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ps2launcher as L      # noqa: E402
import mkmanifest            # noqa: E402

FAILS = []


def check(name, ok):
    print("%s %s" % ("ok  " if ok else "FAIL", name))
    if not ok:
        FAILS.append(name)


def raises(fn, exc):
    try:
        fn()
    except exc:
        return True
    except Exception:
        return False
    return False


# ---------------------------------------------------------------- a tiny ISO 9660 image

def _dirent(name, lba, size, is_dir):
    n = name.encode("ascii")
    rec = bytearray(33 + len(n) + (1 - len(n) % 2))
    rec[0] = len(rec)
    struct.pack_into("<I", rec, 2, lba)
    struct.pack_into(">I", rec, 6, lba)
    struct.pack_into("<I", rec, 10, size)
    struct.pack_into(">I", rec, 14, size)
    rec[25] = 2 if is_dir else 0
    rec[32] = len(n)
    rec[33:33 + len(n)] = n
    return bytes(rec)


def make_iso(path, files):
    """files: {"NAME": bytes} in the root, or {"DIR/NAME": bytes} one folder down. 2048-byte sectors."""
    sectors = {}
    nxt = [20]

    def alloc(data):
        lba = nxt[0]
        n = max(1, (len(data) + 2047) // 2048)
        for i in range(n):
            sectors[lba + i] = data[i * 2048:(i + 1) * 2048].ljust(2048, b"\0")
        nxt[0] += n
        return lba
    root_files, sub = {}, {}
    for name, data in files.items():
        if "/" in name:
            d, f = name.split("/", 1)
            sub.setdefault(d, {})[f] = data
        else:
            root_files[name] = data
    root_entries = [_dirent("\0", 0, 2048, True), _dirent("\1", 0, 2048, True)]
    for d, fs in sub.items():
        ents = [_dirent("\0", 0, 2048, True), _dirent("\1", 0, 2048, True)]
        for f, data in fs.items():
            ents.append(_dirent(f + ";1", alloc(data), len(data), False))
        blob = b"".join(ents)
        root_entries.append(_dirent(d, alloc(blob), 2048, True))
    for f, data in root_files.items():
        root_entries.append(_dirent(f + ";1", alloc(data), len(data), False))
    root_blob = b"".join(root_entries)
    root_lba = alloc(root_blob)
    pvd = bytearray(2048)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[156:156 + 34] = _dirent("\0", root_lba, 2048, True)[:34]
    struct.pack_into("<I", pvd, 158, root_lba)
    struct.pack_into("<I", pvd, 166, 2048)
    sectors[16] = bytes(pvd)
    with open(path, "wb") as f:
        for lba in range(nxt[0]):
            f.write(sectors.get(lba, b"\0" * 2048))


def main():
    tmp = tempfile.mkdtemp(prefix="ps2l-test-")
    try:
        g = L.GAME
        # profile
        check("profile has the names", all(g.get(k) for k in ("name", "serial", "elf", "repo", "project_dir", "exe")))
        check("serial and elf agree", g["serial"].replace("-", "_")[:8] == g["elf"].replace(".", "")[:8])
        check("ini defaults are key/value/comment", all(len(r) == 3 for r in g["ini_defaults"]))
        manifest_keys = set()
        for s in g["manifest"].get("settings", []):
            for c in s.get("choices", []):
                manifest_keys |= set(c["set"])
            manifest_keys |= set(s.get("defaults", {}))
        ini_keys = set(k for k, _v, _c in g["ini_defaults"]) - {"config_version"}   # the file format, not a setting
        check("every ini default is a manifest setting", ini_keys <= manifest_keys or sorted(ini_keys - manifest_keys) == [])

        # manifest in sync with the profile
        out = os.path.join(tmp, "m.json")
        mkmanifest.main([os.path.join(HERE, "game.json"), out])
        with open(out, encoding="utf-8") as f:
            m = json.load(f)
        with open(os.path.join(HERE, "..", "recomplauncher.json"), encoding="utf-8") as f:
            shipped = f.read()
        check("recomplauncher.json matches the profile", shipped == mkmanifest.text_of(mkmanifest.build(g)))
        if g.get("runner") == "python":
            run = "python/%s.exe" % g["program"]
            check("the runner has the game's name, not pythonw.exe (RecompLauncher's already-running check)",
                  m["start"]["program"] == [run] and m["prepare"]["program"] == [run])
            check("manifest start runs ps2launcher.py",
                  m["start"]["args"][:2] == ["-I", "{install}/ps2launcher.py"] and m["start"]["args"][-1] == "run")
            check("manifest prepare runs ps2launcher.py",
                  m["prepare"]["args"][:2] == ["-I", "{install}/ps2launcher.py"] and m["prepare"]["args"][-1] == "prepare")
        else:
            check("manifest start runs the program", m["start"]["program"] == [g["program"] + ".exe"] and "run" in m["start"]["args"])

        # the release zip (runner python): a fake embeddable Python folder, pinned like the real one
        if g.get("runner") == "python":
            import hashlib
            import mkrelease
            check("the real pin covers HTTPS and the windowless runner",
                  all(n in mkrelease.PY_FILES for n in ("_ssl.pyd", "libssl-3.dll", "libcrypto-3.dll", "_socket.pyd",
                                                         "pythonw.exe", "python.exe", "python312._pth", "python312.zip")))
            pyd = os.path.join(tmp, "pyembed")
            os.makedirs(pyd)
            fake = {}
            for n in ("python.exe", "pythonw.exe", "python312.dll", "python312.zip", "python312._pth", "_ssl.pyd",
                      "LICENSE.txt"):
                body = (b"Python licence text" if n == "LICENSE.txt" else n.encode())
                with open(os.path.join(pyd, n), "wb") as f:
                    f.write(body)
                fake[n] = hashlib.sha256(body).hexdigest()
            with open(os.path.join(pyd, L.TOOL_MARK), "w") as f:
                f.write(L.PY_NAME + "\n")
            outd = os.path.join(tmp, "rel")
            mkrelease.main(["v9.9.9", outd, "--python-dir", pyd], pinned=fake)
            zp = [os.path.join(outd, n) for n in os.listdir(outd) if n.endswith(".zip")]
            with zipfile.ZipFile(zp[0]) as zf:
                names = set(zf.namelist())
                tag_txt = zf.read("release_tag.txt").decode().strip()
                runner = zf.read(run)
            check("release zip has the runner, launcher, profile, tag, manifest and notices",
                  {run, "python/python.exe", "ps2launcher.py", "game.json", "release_tag.txt",
                   "recomplauncher.json", "THIRD_PARTY_NOTICES.txt"} <= names)
            check("the runner is pythonw.exe's bytes, and pythonw.exe itself is not shipped",
                  runner == b"pythonw.exe" and "python/pythonw.exe" not in names)
            check("release zip leaves out the launcher's version mark", "python/" + L.TOOL_MARK not in names)
            check("release zip has no PyInstaller program", not any(n.endswith(".exe") and not n.startswith("python/")
                                                                   for n in names))
            check("release zip pins its tag", tag_txt == "v9.9.9")
            check("release zip has the project's licence, if there is one",
                  ("LICENSE.txt" in names) == os.path.isfile(os.path.join(HERE, "..", "LICENSE")))
            os.remove(os.path.join(pyd, "_ssl.pyd"))
            check("a Python folder missing a pinned file is refused",
                  raises(lambda: mkrelease.main(["v9.9.9", outd, "--python-dir", pyd], pinned=fake), SystemExit))
            with open(os.path.join(pyd, "_ssl.pyd"), "wb") as f:
                f.write(b"changed")
            check("a Python folder with a changed file is refused",
                  raises(lambda: mkrelease.main(["v9.9.9", outd, "--python-dir", pyd], pinned=fake), SystemExit))
            with open(os.path.join(pyd, "_ssl.pyd"), "wb") as f:
                f.write(b"_ssl.pyd")
            os.remove(os.path.join(pyd, L.TOOL_MARK))
            check("an unmarked Python folder is refused",
                  raises(lambda: mkrelease.main(["v9.9.9", outd, "--python-dir", pyd], pinned=fake), SystemExit))

            # release_tag.txt next to the script wins over an inherited PS2L_RELEASE_TAG
            src = os.path.join(tmp, "srcrun")
            os.makedirs(src)
            shutil.copy(os.path.join(HERE, "ps2launcher.py"), src)
            shutil.copy(os.path.join(HERE, "game.json"), src)
            with open(os.path.join(src, "release_tag.txt"), "w") as f:
                f.write("v1.2.3\n")
            env = dict(os.environ, PS2L_RELEASE_TAG="v0.0.1")
            r = subprocess.run([sys.executable, "-I", "-c", "import sys; sys.path.insert(0, sys.argv[1]); "
                                "import ps2launcher; print(ps2launcher.release_tag())", src],
                               capture_output=True, text=True, env=env)
            check("the shipped release_tag.txt wins over PS2L_RELEASE_TAG", r.stdout.strip() == "v1.2.3")
        check("manifest prepare done is the ELF in game/", m["prepare"]["done"] == ["{data}/game/%s" % g["elf"]])
        check("manifest checks the serial", m["inputs"][0]["check"]["ids"] == [g["serial"]])
        check("manifest has no invented dumps", "dumps" not in m["inputs"][0] or bool(g.get("dumps")))
        check("manifest exit code 7 is the disc", "7" in m.get("exit_codes", {}))

        # disc reading and identification
        elf = b"\x7fELF" + bytes(300)
        cnf = ("BOOT2 = cdrom0:\\%s;1\r\nVER = 1.00\r\n" % g["elf"]).encode()
        files = {"SYSTEM.CNF": cnf, g["elf"]: elf}
        for fpath, _n, _a in g["iop_modules"]:
            d, _, f = fpath.rpartition("/")
            files[(d.split("/")[0] + "/" if d else "") + f] = b"IRX" + fpath.encode()
        iso = os.path.join(tmp, "game.iso")
        make_iso(iso, files)
        im = L.Image(iso)
        try:
            check("reads a root file", im.read(g["elf"]) == elf)
            check("reads SYSTEM.CNF", im.read("SYSTEM.CNF") == cnf)
            check("a missing file fails", raises(lambda: im.read("NOPE.BIN"), L.Fail))
        finally:
            im.close()
        C = L.Config(os.path.join(tmp, "launcher.json"))
        check("identify finds the boot file", L.identify(C, iso) == g["elf"])
        check("check_disc accepts the game", L.check_disc(C, iso) is None)
        other = os.path.join(tmp, "other.iso")
        make_iso(other, {"SYSTEM.CNF": b"BOOT2 = cdrom0:\\SLUS_999.99;1\r\n"})
        check("another game is a DiscFail", raises(lambda: L.check_disc(C, other), L.DiscFail))
        check("a missing image is a DiscFail", raises(lambda: L.check_disc(C, os.path.join(tmp, "none.iso")), L.DiscFail))
        chd = os.path.join(tmp, "game.chd")
        with open(chd, "wb") as f:
            f.write(L.CHD_MAGIC + bytes(4096))
        check("a .chd is refused with a DiscFail", raises(lambda: L.Image(chd), L.DiscFail))
        odd = os.path.join(tmp, "odd.iso")
        with open(odd, "wb") as f:
            f.write(bytes(1000))
        check("a file of no sector size is a DiscFail", raises(lambda: L.Image(odd), L.DiscFail))

        # safe_extract refuses paths out of the folder
        z = os.path.join(tmp, "evil.zip")
        with zipfile.ZipFile(z, "w") as zf:
            zf.writestr("top/../../evil.txt", "x")
        check("safe_extract refuses ../", raises(lambda: L.safe_extract(z, os.path.join(tmp, "x"), strip=1), L.Fail))
        z2 = os.path.join(tmp, "good.zip")
        with zipfile.ZipFile(z2, "w") as zf:
            zf.writestr("repo-main/%s/runtime/main.c" % g["project_dir"], "int main;")
            zf.writestr("repo-main/launcher/ps2launcher.py", "#")
        dest = os.path.join(tmp, "proj")
        L.safe_extract(z2, dest, strip=2, only=g["project_dir"] + "/")
        check("safe_extract only= keeps the project folder", os.path.isfile(os.path.join(dest, "runtime", "main.c"))
              and not os.path.exists(os.path.join(dest, "ps2launcher.py")))

        # command line and defaults
        check("parse_args", L.parse_args(["--root", "R", "--disc=D.iso", "run", "--frames", "5", "--accept-downloads"])
              == ("R", "D.iso", True, ["run", "--frames", "5"]))
        ini = L.default_ini_text()
        check("default ini has every key", all(("\n%s = %s\n" % (k, v)) in "\n" + ini for k, v, _c in g["ini_defaults"]))
        check("version_tuple", L.version_tuple("v1.2.3") == (1, 2, 3) and L.version_tuple("main") is None)

        # Close Game watch: only a build whose runtime reads the profile's variable is trusted to close itself
        rt = os.path.join(tmp, "proj", "runtime")
        os.makedirs(rt, exist_ok=True)
        old_c, new_c, gen_c = os.path.join(rt, "old.c"), os.path.join(rt, "new.c"), os.path.join(tmp, "gen_code.c")
        with open(old_c, "w") as f:
            f.write("int main(void) { return 0; }\n")
        wname = g.get("watch_env", "NONE")
        cmt_c = os.path.join(rt, "comment.c")
        with open(new_c, "w") as f:
            f.write('void w(void) { const char *e = getenv("%s"); (void)e; }\n' % wname)
        with open(cmt_c, "w") as f:
            f.write("/* %s: close when the launcher ends (watch removed) */\nint x;\n" % wname)
        with open(gen_c, "w") as f:
            f.write('const char *w = "%s";\n' % wname)
        check("profile names a watch variable", bool(g.get("watch_env")))
        check("a runtime that reads it watches", L.source_watches([old_c, new_c]))
        check("an older runtime does not; the name in generated code does not count",
              not L.source_watches([old_c, gen_c]))
        check("a mention in a comment does not count", not L.source_watches([old_c, cmt_c]))
        Cw = L.Config(os.path.join(tmp, "w.json"))
        check("no build record: not watched (the job ends the game)", not L.watches(Cw))
        Cw.set("build_watch", True)
        check("build record True: watched", L.watches(Cw))
        Cw.set("build_watch", None)
        check("record cleared (a build in progress or failed): not watched", not L.watches(Cw))
        # the built version for the game (MH2_VERSION): from build_tag, never the installed tag
        Cv = L.Config(os.path.join(tmp, "v.json"))
        Cv.set("tag", "v9.9.9")
        os.environ.pop("PS2L_TEST_VER", None)
        check("no build_tag: no version, env untouched", L.version_env(None, "PS2L_TEST_VER", Cv) is None)
        Cv.set("build_tag", "v9.9.8")
        e = L.version_env({"W": "1"}, "PS2L_TEST_VER", Cv)
        check("build_tag goes in beside the watch variable", e.get("PS2L_TEST_VER") == "v9.9.8" and e.get("W") == "1")
        Cv.set("build_tag", None)
        os.environ["PS2L_TEST_VER"] = "inherited"
        check("an inherited value is removed when there is no build_tag",
              "PS2L_TEST_VER" not in L.version_env(None, "PS2L_TEST_VER", Cv))
        os.environ.pop("PS2L_TEST_VER", None)
        Pv = L.Paths(os.path.join(tmp, "vroot"))
        L.record_build_tag(Pv, Cv)
        check("a downloaded project's tag is recorded as built", Cv.get("build_tag") == "v9.9.9")
        Cv.set("tag", None)
        L.record_build_tag(Pv, Cv, cache_hit=True)
        check("an up-to-date check with no installed tag keeps the recorded one", Cv.get("build_tag") == "v9.9.9")
        Cv.set("tag", 5)
        L.record_build_tag(Pv, Cv)
        check("a tag that is not a string is not recorded", Cv.get("build_tag") is None)
        check("not packed: not one-folder", L.one_folder() is False)

        # prepare without downloads on an empty root: exit 10, nothing written but launcher.json
        root = os.path.join(tmp, "root")
        P = L.Paths(root)
        C2 = L.Config(P.cfg)
        C2.set("disc", iso)
        old = os.environ.pop("PS2L_CLANG", None)
        try:
            rc = L.prepare(P, C2, False, lambda s: None) if not L.toolchain_ok(P) else L.NEEDS_DOWNLOADS
        finally:
            if old is not None:
                os.environ["PS2L_CLANG"] = old
        check("prepare without consent returns NEEDS_DOWNLOADS", rc == L.NEEDS_DOWNLOADS)
        check("nothing downloaded or built", sorted(os.listdir(root)) == ["launcher.json"])

        # the link's response file: quoted, forward slashes
        rsp = os.path.join(tmp, "link.rsp")
        L.write_rsp(rsp, ["C:\\Mat Hoffman's \u00dc (USA)\\a.o", "C:\\b.o"])
        with open(rsp, encoding="utf-8") as f:
            check("link objects go in a response file",
                  f.read() == '"C:/Mat Hoffman\'s \u00dc (USA)/a.o"\n"C:/b.o"\n')

        # Windows resources (the game's UTF-8 manifest): each runtime/*.rc is compiled by the windres beside clang
        # and its object goes in the link; without it the game cannot open paths with other letters
        import inspect
        rroot = os.path.join(tmp, "res \u0141\u00f3d\u017a")
        PR = L.Paths(rroot)
        rt = os.path.join(PR.project, "runtime")
        os.makedirs(rt)
        os.makedirs(PR.obj)
        with open(os.path.join(rt, "game.rc"), "w") as f:
            f.write('1 24 "utf8.manifest"\n')
        fakebin = os.path.join(tmp, "fakebin")
        os.makedirs(fakebin)
        for n in ("x86_64-w64-mingw32-clang.exe", "x86_64-w64-mingw32-windres.exe"):
            open(os.path.join(fakebin, n), "wb").close()
        calls = []

        def fake_run(cmd, log, cwd=None, env=None, tag=""):
            calls.append((cmd, cwd))
            open(cmd[cmd.index("-o") + 1], "wb").close()
            return ""
        old_run, old_clang = L.run, os.environ.get("PS2L_CLANG")
        L.run = fake_run
        os.environ["PS2L_CLANG"] = os.path.join(fakebin, "x86_64-w64-mingw32-clang.exe")
        try:
            objs = L.compile_resources(PR, dict(os.environ))
        finally:
            L.run = old_run
            if old_clang is None:
                os.environ.pop("PS2L_CLANG", None)
            else:
                os.environ["PS2L_CLANG"] = old_clang
        check("runtime/*.rc is compiled by the windres beside clang, without a preprocessor, in runtime/",
              len(calls) == 1 and calls[0][0][0] == os.path.join(fakebin, "x86_64-w64-mingw32-windres.exe")
              and "--no-preprocess" in calls[0][0] and calls[0][0][1:].count("game.rc") == 1 and calls[0][1] == rt)
        check("the resource object is returned for the link, named apart from C objects",
              objs == [os.path.join(PR.obj, "runtime_game.rc.o")] and os.path.isfile(objs[0]))
        check("the link takes the resource objects", "objs + compile_resources(P, env)" in inspect.getsource(L.compile_game))
        own_rt = os.path.join(HERE, "..", L.GAME["project_dir"], "runtime")
        if os.path.isdir(own_rt):     # in the repository: the game's own manifest sets UTF-8
            rcs = [n for n in os.listdir(own_rt) if n.endswith(".rc")]
            mans = [n for n in os.listdir(own_rt) if n.endswith(".manifest")]
            utf8 = [n for n in mans
                    if ">UTF-8</activeCodePage>" in open(os.path.join(own_rt, n), encoding="utf-8").read()]
            check("the game ships an .rc that embeds a UTF-8 code page manifest",
                  any(re.search(r'^\s*1\s+24\s+"%s"' % re.escape(m), open(os.path.join(own_rt, r), encoding="utf-8").read(), re.M)
                      for r in rcs for m in utf8))

        # the command line, as RecompLauncher calls it (a fresh process)
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "ps2launcher.py"), "--root", root,
                            "--disc=" + other, "run"], capture_output=True, text=True)
        check("run with another game exits 7", r.returncode == L.BAD_DISC)
        odd = os.path.join(tmp, "\u0141\u00f3d\u017a \u65e5\u672c.iso")
        env = {k: v for k, v in os.environ.items() if not k.startswith("PYTHON")}
        # utf8=0: the release's Python 3.12 prints in Windows' code page; 3.15 and later print UTF-8 by themselves
        r = subprocess.run([sys.executable, "-I", "-X", "utf8=0", os.path.join(HERE, "ps2launcher.py"), "--root", root,
                            "--disc=" + odd, "run"], capture_output=True, env=env)
        check("a missing disc with any letters in its name exits 7, named in UTF-8",
              r.returncode == L.BAD_DISC and odd.encode("utf-8") in r.stdout)
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "ps2launcher.py"), "--root", root, "status"],
                           capture_output=True, text=True)
        check("status runs", r.returncode == 0 and g["serial"] in r.stdout)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("%d failed" % len(FAILS) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
