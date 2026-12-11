"""Offline checks for the launcher's download/unpack helpers (no network).

    python -I launcher/test_launcher.py
"""
import importlib.util
import os
import shutil
import struct
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("mh2launcher", os.path.join(HERE, "mh2launcher.py"))
bl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bl)


def check(cond, what):
    """assert that survives python -O"""
    if not cond:
        raise AssertionError(what)


def expect_fail(fn, text):
    try:
        fn()
    except bl.Fail as e:
        check(text in str(e), "Fail text %r lacks %r" % (str(e), text))
    else:
        raise AssertionError("no Fail (wanted %r)" % text)


def files_under(d):
    return sorted(os.path.relpath(os.path.join(r, f), d).replace(os.sep, "/") for r, _, fs in os.walk(d) for f in fs)


def make_zip(path, names):
    with zipfile.ZipFile(path, "w") as z:
        for n in names:
            z.writestr(n, "x")


def test_only_takes_the_project_folder(d):
    z = os.path.join(d, "repo.zip")
    make_zip(z, ["repo-v1/LICENSE", "repo-v1/launcher/mh2launcher.py", "repo-v1/mhrecomp/build.sh",
                 "repo-v1/mhrecomp/tools/recomp_ee.py", "repo-v1/mhrecompX/evil.txt"])
    out = os.path.join(d, "out")
    bl.safe_extract(z, out, strip=2, only="mhrecomp/")
    check(files_under(out) == ["build.sh", "tools/recomp_ee.py"], files_under(out))


def test_damaged_zip_is_a_clear_error(d):
    bad = os.path.join(d, "bad.zip")
    with open(bad, "wb") as f:
        f.write(b"PK\x03\x04 cut off")
    expect_fail(lambda: bl.safe_extract(bad, os.path.join(d, "o")), "damaged")


def test_bad_crc_is_a_clear_error(d):
    z = os.path.join(d, "crc.zip")
    with zipfile.ZipFile(z, "w", zipfile.ZIP_STORED) as f:
        f.writestr("top/a.txt", "hello world")
    data = bytearray(open(z, "rb").read())
    data[data.index(b"hello world")] ^= 0xff          # corrupt the stored data, keep the index
    open(z, "wb").write(bytes(data))
    expect_fail(lambda: bl.safe_extract(z, os.path.join(d, "o2"), strip=1), "damaged")


def test_replace_dir_swaps_and_cleans_up(d):
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")
    os.makedirs(final); open(os.path.join(final, "old.txt"), "w").close()
    os.makedirs(tmp); open(os.path.join(tmp, "new.txt"), "w").close()
    bl.replace_dir(tmp, final)
    check(os.listdir(final) == ["new.txt"], os.listdir(final))
    check(not os.path.exists(tmp) and not os.path.exists(final + ".old"), "tmp or .old left")


def test_replace_dir_into_missing_final(d):
    final, tmp = os.path.join(d, "f2"), os.path.join(d, "t2")
    os.makedirs(tmp); open(os.path.join(tmp, "a"), "w").close()
    bl.replace_dir(tmp, final)
    check(os.listdir(final) == ["a"], os.listdir(final))


def test_replace_dir_rolls_back_when_the_swap_fails(d):
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")
    os.makedirs(final); open(os.path.join(final, "old.txt"), "w").close()
    os.makedirs(tmp); open(os.path.join(tmp, "new.txt"), "w").close()
    real = bl.rename_dir
    def failing(src, dst):
        if src == tmp:
            raise PermissionError("simulated: tmp is locked")
        real(src, dst)
    bl.rename_dir = failing
    try:
        bl.replace_dir(tmp, final)
    except PermissionError:
        pass
    else:
        raise AssertionError("the simulated failure did not surface")
    finally:
        bl.rename_dir = real
    check(os.listdir(final) == ["old.txt"], "old folder not put back: %r" % os.listdir(final))
    check(not os.path.exists(final + ".old"), ".old left")


def test_replace_dir_no_restore_without_a_move(d):
    # no final to move aside: the only rename is the swap, and when it fails nothing is "restored"
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")
    os.makedirs(tmp)
    real, calls = bl.rename_dir, []
    def failing(src, dst):
        calls.append((src, dst))
        if src == tmp:
            raise PermissionError("simulated: tmp is locked")
        real(src, dst)
    bl.rename_dir = failing
    try:
        bl.replace_dir(tmp, final)
    except PermissionError:
        pass
    else:
        raise AssertionError("the simulated failure did not surface")
    finally:
        bl.rename_dir = real
    check(calls == [(tmp, final)], "unexpected renames: %r" % calls)
    check(not os.path.exists(final), "a folder appeared although none was moved aside")


def test_replace_dir_refuses_a_stuck_old_folder(d):
    if os.name != "nt":
        print("skip %s (needs Windows: an open file blocks deleting its folder)" % "test_replace_dir_refuses_a_stuck_old_folder")
        return
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")
    os.makedirs(final); open(os.path.join(final, "keep.txt"), "w").close()
    os.makedirs(tmp)
    os.makedirs(final + ".old")
    held = open(os.path.join(final + ".old", "locked.txt"), "w")   # an open file: Windows cannot delete it
    try:
        expect_fail(lambda: bl.replace_dir(tmp, final), "left from an earlier update")
    finally:
        held.close()
    check(os.listdir(final) == ["keep.txt"], "final changed: %r" % os.listdir(final))


def test_unsafe_path_is_refused(d):
    z = os.path.join(d, "evil.zip")
    make_zip(z, ["top/../../escape.txt"])
    expect_fail(lambda: bl.safe_extract(z, os.path.join(d, "o"), strip=1), "unsafe path")
    check(not os.path.exists(os.path.join(os.path.dirname(d), "escape.txt")), "file escaped")


def test_only_needs_strip_and_slash(d):
    z = os.path.join(d, "a.zip")
    make_zip(z, ["top/mhrecomp/a"])
    for kw in (dict(strip=0, only="mhrecomp/"), dict(strip=2, only="mhrecomp")):
        try:
            bl.safe_extract(z, os.path.join(d, "o"), **kw)
        except ValueError:
            continue
        raise AssertionError("no ValueError for %r" % kw)


def test_bad_offsets_are_a_clear_error(d):
    # central directory intact but pointing past moved data: zipfile seeks to a negative offset (EINVAL)
    z = os.path.join(d, "off.zip")
    with zipfile.ZipFile(z, "w", zipfile.ZIP_STORED) as f:
        f.writestr("top/a.txt", "A" * 4000)
        f.writestr("top/b.txt", "B" * 4000)
    data = open(z, "rb").read()
    cut = data.index(b"B" * 100)
    open(z, "wb").write(data[:cut - 2000] + data[cut:])   # drop 2000 bytes before b.txt's data
    expect_fail(lambda: bl.safe_extract(z, os.path.join(d, "o"), strip=1), "damaged")


def test_link_objects_go_in_a_response_file(d):
    r = os.path.join(d, "link.rsp")
    bl.write_rsp(r, ["C:\\Mat Hoffman's \u00dc (USA)\\a.o", "C:\\b.o"])
    with open(r, encoding="utf-8") as f:
        check(f.read() == '"C:/Mat Hoffman\'s \u00dc (USA)/a.o"\n"C:/b.o"\n', "response file text")


def test_disc_folder_new_name_by_default(d):
    check(os.path.basename(bl.Paths(d).discdir) == bl.DISC_DIR, "no folder yet: the new name")


def test_disc_folder_old_name_still_used(d):
    os.makedirs(os.path.join(d, "Mat Hoffman 2"))
    check(os.path.basename(bl.Paths(d).discdir) == "Mat Hoffman 2", "only the old folder: keep using it")


def test_disc_folder_new_name_wins(d):
    os.makedirs(os.path.join(d, "Mat Hoffman 2"))
    os.makedirs(os.path.join(d, bl.DISC_DIR))
    check(os.path.basename(bl.Paths(d).discdir) == bl.DISC_DIR, "both folders: the new one")


def test_replace_dir_restores_the_backup_of_an_interrupted_swap(d):
    # an earlier update moved final to .old and stopped: .old is the only copy and must survive a retry
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")      # tmp is gone (the retry cannot promote it)
    os.makedirs(final + ".old"); open(os.path.join(final + ".old", "old.txt"), "w").close()
    try:
        bl.replace_dir(tmp, final)
    except OSError:
        pass
    else:
        raise AssertionError("no error for a missing tmp")
    check(os.listdir(final) == ["old.txt"], "the backup was lost: %r" % os.path.exists(final))
    # and with a tmp that can be promoted, the retry ends with the new content and no .old
    os.makedirs(tmp); open(os.path.join(tmp, "new.txt"), "w").close()
    bl.replace_dir(tmp, final)
    check(os.listdir(final) == ["new.txt"] and not os.path.exists(final + ".old"), "retry did not finish")


def dirrec(name, lba, size):
    nm = name.encode()
    n = 33 + len(nm)
    n += n & 1
    r = bytearray(n)
    r[0] = n
    struct.pack_into("<I", r, 2, lba); struct.pack_into(">I", r, 6, lba)
    struct.pack_into("<I", r, 10, size); struct.pack_into(">I", r, 14, size)
    r[32] = len(nm); r[33:33 + len(nm)] = nm
    return bytes(r)


def make_iso(path, boot="SLUS_203.35", sectors=22, extra=0):
    """A small 2048-byte-sector image: SYSTEM.CNF at 18, the boot file at 19-20, the IOP module at 21."""
    img = bytearray(22 * 2048)
    pvd = 16 * 2048
    img[pvd] = 1; img[pvd + 1:pvd + 6] = b"CD001"
    struct.pack_into("<I", img, pvd + 158, 17); struct.pack_into("<I", img, pvd + 166, 2048)
    cnf = ("BOOT2 = cdrom0:\\%s;1\r\nVER = 1.00\r\n" % boot).encode()
    root = dirrec("SYSTEM.CNF;1", 18, len(cnf)) + dirrec(boot + ";1", 19, 4096) + dirrec("PS2SOUND.IRX;1", 21, 2048)
    img[17 * 2048:17 * 2048 + len(root)] = root
    img[18 * 2048:18 * 2048 + len(cnf)] = cnf
    with open(path, "wb") as f:
        f.write(img[:sectors * 2048 + extra])
    return path


def test_complete_image_passes_check_disc(d):
    C = bl.Config(os.path.join(d, "cfg.json"))
    bl.check_disc(C, make_iso(os.path.join(d, "ok.iso")))


def test_truncated_image_is_refused(d):
    C = bl.Config(os.path.join(d, "cfg.json"))
    # cut inside the boot file, then inside SYSTEM.CNF: an error each time, never zero-filled data
    expect_fail(lambda: bl.check_disc(C, make_iso(os.path.join(d, "a.iso"), sectors=20)), "incomplete")
    expect_fail(lambda: bl.check_disc(C, make_iso(os.path.join(d, "b.iso"), sectors=18)), "incomplete")
    check(not any("b.iso" in k for k in C.get("ident", {})), "an incomplete image was cached as 'not a game'")


def test_short_sector_is_an_error_not_zeros(d):
    # the sector reader itself: past the end, and a sector cut in the middle
    whole = make_iso(os.path.join(d, "w.iso"))
    im = bl.Image(whole)
    try:
        check(len(im.sector(21)) == 2048, "a sector inside the image reads whole")
        expect_fail(lambda: im.sector(22), "ends early")
    finally:
        im.close()
    cut = make_iso(os.path.join(d, "c.iso"), sectors=21, extra=100)     # sector 21 has 100 of its 2048 bytes
    im = bl.Image(cut)
    try:
        expect_fail(lambda: im.sector(21), "ends early")
    finally:
        im.close()


def test_missing_iop_module_is_refused(d):
    C = bl.Config(os.path.join(d, "cfg.json"))
    # SYSTEM.CNF and the boot file are whole; only PS2SOUND.IRX (sector 21) is cut off
    expect_fail(lambda: bl.check_disc(C, make_iso(os.path.join(d, "m.iso"), sectors=21)), "PS2SOUND.IRX")


def test_other_disc_is_refused(d):
    C = bl.Config(os.path.join(d, "cfg.json"))
    expect_fail(lambda: bl.check_disc(C, make_iso(os.path.join(d, "o.iso"), boot="SLUS_999.99")), "not")


def test_play_checks_the_disc(d):
    P = bl.Paths(d)
    C = bl.Config(os.path.join(d, "cfg.json"))
    os.makedirs(os.path.dirname(P.exe), exist_ok=True); open(P.exe, "wb").close()
    C.set("disc", make_iso(os.path.join(d, "o.iso"), boot="SLUS_999.99"))
    real = bl.subprocess.Popen
    def no_start(*a, **k):
        raise AssertionError("the game was started with the wrong disc")
    bl.subprocess.Popen = no_start
    try:
        expect_fail(lambda: bl.play(P, C, lambda s: None), "not")
    finally:
        bl.subprocess.Popen = real


def test_update_does_not_say_up_to_date_when_it_cannot_look(d):
    P = bl.Paths(d)
    C = bl.Config(os.path.join(d, "cfg.json"))
    for n in bl.PROJECT_FILES:
        os.makedirs(os.path.dirname(os.path.join(P.project, n)), exist_ok=True)
        open(os.path.join(P.project, n), "w").close()
    open(os.path.join(P.project, bl.MARKER), "w").close()
    C.set("tag", "main")
    msgs = []
    real_latest, real_fetch = bl.latest_tag, bl.fetch_project_zip
    def fetched(*a, **k):
        raise bl.Fail("fetch called")
    bl.fetch_project_zip = fetched
    try:
        # no tags online: Play and Download keep the installed main, Update fetches it again
        bl.latest_tag = lambda log, strict=False: None
        check(bl.install_project(P, C, msgs.append) == "main", "plain run should keep main")
        expect_fail(lambda: bl.install_project(P, C, msgs.append, update=True), "fetch called")
        # the look-up fails: Update fails, Play and Download go on offline
        def offline(log, strict=False):
            if strict:
                raise bl.Fail("could not look up the newest version (offline)")
            return None
        C.set("tag", "v1.0.0")
        bl.latest_tag = offline
        check(bl.install_project(P, C, msgs.append) == "v1.0.0", "plain run should work offline")
        expect_fail(lambda: bl.install_project(P, C, msgs.append, update=True), "could not look up")
    finally:
        bl.latest_tag, bl.fetch_project_zip = real_latest, real_fetch


def main():
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    failed = 0
    for t in tests:
        d = tempfile.mkdtemp(prefix="mh2lt-")
        try:
            t(d)
            print("ok   %s" % t.__name__)
        except Exception as e:      # report every test, then exit non-zero
            failed += 1
            print("FAIL %s: %r" % (t.__name__, e))
        finally:
            shutil.rmtree(d, ignore_errors=True)
    print("%d of %d passed" % (len(tests) - failed, len(tests)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
