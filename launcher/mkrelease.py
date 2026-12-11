#!/usr/bin/env python3
"""Pack a release zip for a game profile with "runner": "python" (release.sh calls this):

    <Program>-<tag>-Windows-x64.zip
      python/                 the official Windows embeddable Python (signed by the Python Software Foundation),
                              unchanged, except that pythonw.exe is named "<program>.exe": RecompLauncher's Play
                              refuses to start a game whose program name is already running, and pythonw.exe is
                              common (Codex). The file is the same signed pythonw.exe; Python finds its library
                              through python312._pth, named after its DLL.
      ps2launcher.py          the launcher, run by python/<program>.exe (no console window)
      game.json               the game profile
      release_tag.txt         the project version the setup step installs
      recomplauncher.json     RecompLauncher installs from it
      THIRD_PARTY_NOTICES.txt Python's licence
      LICENSE.txt             the project's own licence, if it has a LICENSE file

No unsigned program is in the release: the PyInstaller program it replaces drew generic virus-scanner detections.

usage: python -I launcher/mkrelease.py <tag> <out folder> (--python-zip ZIP | --python-dir DIR)
  --python-zip: the embeddable zip from python.org; its SHA-256 must be the one ps2launcher.py pins (PY_SHA256).
  --python-dir: that zip already unpacked by the launcher (tools/python, with its version mark naming PY_NAME).
  Either way every file must be one of PY_FILES, byte for byte, and none may be missing.
"""
import hashlib
import io
import json
import os
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ps2launcher as L      # noqa: E402  (the pinned Python and the profile)
import mkmanifest            # noqa: E402

# Every file of python-3.12.8-embed-amd64.zip (PY_SHA256 in ps2launcher.py) and its SHA-256: a folder or zip that
# differs in any file, or lacks one (_ssl.pyd: no HTTPS downloads), is refused (Codex). Update with the pin.
PY_FILES = {
    "LICENSE.txt": "e502c6b880ff58d614901495a9009c136539cd0b1e2a2abb8fc00b934c203419",
    "_asyncio.pyd": "bac2870d61a72be50cabc968be924147132036185b3b538aa3b1b43d8c828a2e",
    "_bz2.pyd": "178c6eeb30843e656cc407aaf53ae6d0f170966e4e0bdd2ee1bede73962275cd",
    "_ctypes.pyd": "9ffdedd0f1f09f21870bd75c08d05c32994a1193be3955e367f260690a36cbd0",
    "_decimal.pyd": "847e2b2c69ca623e0f96bbda0f421ca978fbb5925beec4cc5e4c5d9c966c4bbc",
    "_elementtree.pyd": "9dead134ccd6c3c2e2bdbed8a02b5853200deb11aa2a22b926f9f2955d3f5143",
    "_hashlib.pyd": "823717926adce6b36f9c13b6555eaeaf5714c4756828f11cffc1ce0bef970a7e",
    "_lzma.pyd": "f6e0c786395ccc7b22f4c435b19f7073eb5974eb29e09f4c91060cab10450e6a",
    "_msi.pyd": "d0e1b18b94fadaf35d087e37fce5c74e6fd43184fb3bca8ffd18bb5f1b30c5c9",
    "_multiprocessing.pyd": "b66a5a1a4aa1f187cc349e7548c3cf6d815552937a6a1d33ecc87b76794a1939",
    "_overlapped.pyd": "0e6081da5bbf8fcd756b02153ab7fca12bd0bc04842abe5765f7409af4987b17",
    "_queue.pyd": "37622ca591fb8e45a894db9c0da99bfcb18a820a48f028e4949d9256b69247e3",
    "_socket.pyd": "0e2c1089974a2757426dac3295201a33c990c36f3c09593f8a2b6e07fd36b99c",
    "_sqlite3.pyd": "c135f756acf749cb5bac4c4eb48adc06a22a6c5318399ea26763530bd73df5f6",
    "_ssl.pyd": "81344e3e16cf6f2d5b24cc0cf92e95c5fd0592e4a3859bb00c3f5891e2482128",
    "_uuid.pyd": "20557961ac93ae00829b0865018bcc565e41b52b103d2aa58405a0208ada148f",
    "_wmi.pyd": "af1077d6377d5a0aea123f0c324cc6d151ac4a29a84aae23a6936b6d1c64b70a",
    "_zoneinfo.pyd": "265c280dd685af8782b1d632e2bec47cd83dc0e945a59a7cedeffa45943a3220",
    "libcrypto-3.dll": "4e5d5d20d6d31e72ab341c81e97b89e514326c4c861b48638243bdf0918cfa43",
    "libffi-8.dll": "eff52743773eb550fcc6ce3efc37c85724502233b6b002a35496d828bd7b280a",
    "libssl-3.dll": "2e4d35b681a172d3298caf7dc670451be7a8ba27c26446efc67470742497a950",
    "pyexpat.pyd": "fb0be386ab5bc1695e47e49220f52beee99239bbe85c1749694a8a696054865f",
    "python.cat": "9d83dc2cf38bf37f3d75d9a88f4b096a9fd9a0f6fe0b2fe9a4c915b81a941967",
    "python.exe": "1a078825122b059f04b6c1545909f1d3ed0838dd24ab80d1c7fa60ca68ff9af5",
    "python3.dll": "7c3e2956271eff4949145d14635c0ca659db5ed19215201d2d8b3a4a3d3006f9",
    "python312._pth": "2820f241bc9d6810d4db21c21cca3845799367fbdf0199620fb37c86a74b945c",
    "python312.dll": "3b56fa10d3797c231468cee42caeaaaff40dbede7bc0d142ec4878493f48e07d",
    "python312.zip": "9b3697310fa506b4a098adf7a037342b1112b10fa036d378cc9420e68768f6a6",
    "pythonw.exe": "2689aa613159a76df109a11ebf0f278300511cf477ab449436e2f7353ab63ada",
    "select.pyd": "fcac4646ff709ac07aee532c4612a19b7070f2dd6ef67ba09c743644e92f7376",
    "sqlite3.dll": "272c41fb992490d32a1b4904b28ef3fad7fbbd07bbdcee625d849960809cf0bd",
    "unicodedata.pyd": "e7fe7ae7342b1dec8dfe52a95d768039a46189209b9f42a21c4d2473faaa1753",
    "vcruntime140.dll": "36585912e5eaf83ba9fea0631534f690ccdc2d7ba91537166fe53e56c221e153",
    "vcruntime140_1.dll": "82a2f9ae1e6146ae3cb0f4bc5a62b7227e0384209d9b1aef86bbcc105912f7cd",
    "winsound.pyd": "5bca86870468ecac2da9234c7157007e59bf5697b1ab86c5d0f4d85ffc2f0ab8",
}


def runner_name(g):
    """The windowless Python's name in the release: the game's program name."""
    return g["program"] + ".exe"


def python_files(args, pinned=PY_FILES):
    """{name: bytes} of the embeddable Python, every file checked against pinned."""
    if args[0] == "--python-zip":
        with open(args[1], "rb") as f:
            data = f.read()                   # hashed and unpacked from the same bytes (Codex)
        if hashlib.sha256(data).hexdigest() != L.PY_SHA256:
            sys.exit("%s is not the pinned %s (SHA-256 differs)" % (args[1], L.PY_NAME))
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            files = {i.filename: z.read(i) for i in z.infolist() if not i.is_dir()}
    elif args[0] == "--python-dir":
        d = args[1]
        try:
            with open(os.path.join(d, L.TOOL_MARK), encoding="utf-8") as f:
                mark = f.read().strip()
        except OSError:
            mark = ""
        if mark != L.PY_NAME:
            sys.exit("%s has no version mark naming %s (unpack it with the launcher, or use --python-zip)" % (d, L.PY_NAME))
        files = {}
        for n in sorted(os.listdir(d)):
            if n != L.TOOL_MARK and os.path.isfile(os.path.join(d, n)):
                with open(os.path.join(d, n), "rb") as f:
                    files[n] = f.read()
    else:
        sys.exit(__doc__)
    miss = sorted(set(pinned) - set(files))
    extra = sorted(set(files) - set(pinned))
    bad = sorted(n for n in set(files) & set(pinned) if hashlib.sha256(files[n]).hexdigest() != pinned[n])
    if miss or extra or bad:
        sys.exit("the embeddable Python is not the pinned %s: missing %s, extra %s, changed %s"
                 % (L.PY_NAME, miss or "none", extra or "none", bad or "none"))
    return files


def main(argv, pinned=PY_FILES):
    if len(argv) < 4:
        sys.exit(__doc__)
    tag, out = argv[0], argv[1]
    g = L.GAME
    if g.get("runner") != "python":
        sys.exit("game.json has no \"runner\": \"python\": use build_program.sh for a PyInstaller program")
    if not (tag.isascii() and tag.startswith("v") and L.version_tuple(tag)):
        sys.exit("the version must look like v1.2.3, not %s" % tag)
    manifest = os.path.join(HERE, "..", "recomplauncher.json")
    with open(manifest, encoding="utf-8") as f:
        shipped = f.read()
    if shipped != mkmanifest.text_of(mkmanifest.build(g)):
        sys.exit("recomplauncher.json is out of date: run python -I launcher/mkmanifest.py")
    m = json.loads(shipped)
    run = "python/" + runner_name(g)
    if m["start"]["program"] != [run] or m["prepare"]["program"] != [run]:
        sys.exit("recomplauncher.json does not run %s" % run)
    files = python_files(argv[2:4], pinned)
    lic = files["LICENSE.txt"].decode("utf-8", "replace").strip()
    notices = ("This release contains the Windows embeddable Python %s (in python/), unchanged from python.org; "
               "its pythonw.exe is named %s.\r\n" % (L.PY_NAME.split("-")[1], runner_name(g))
               + "\r\n" + "=" * 78 + "\r\nPython\r\n" + "=" * 78 + "\r\n\r\n"
               + lic.replace("\r\n", "\n").replace("\n", "\r\n") + "\r\n")
    os.makedirs(out, exist_ok=True)
    zpath = os.path.join(out, "%s-%s-Windows-x64.zip" % (g["program"].replace(" ", "").replace(":", ""), tag))
    with zipfile.ZipFile(zpath + ".tmp", "w", zipfile.ZIP_DEFLATED) as z:
        for n in sorted(files):
            z.writestr("python/" + (runner_name(g) if n == "pythonw.exe" else n), files[n])
        for n in ("ps2launcher.py", "game.json"):
            z.write(os.path.join(HERE, n), n)
        z.writestr("release_tag.txt", tag + "\n")
        z.writestr("recomplauncher.json", shipped)
        z.writestr("THIRD_PARTY_NOTICES.txt", notices)
        own = os.path.join(HERE, "..", "LICENSE")
        if os.path.isfile(own):
            z.write(own, "LICENSE.txt")
    os.replace(zpath + ".tmp", zpath)
    print("packed %s (%d bytes)" % (zpath, os.path.getsize(zpath)))


if __name__ == "__main__":
    main(sys.argv[1:])
