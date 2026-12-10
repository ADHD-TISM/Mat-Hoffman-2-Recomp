#!/usr/bin/env python3
"""Write recomplauncher.json (RecompLauncher installs the game from it) from the game profile, so the two never
drift apart. The generic parts (inputs, start, prepare, config) come from the profile's names; the game's own
settings, saves, folders, actions, exit codes and looks come from its "manifest" section unchanged.

    python -I launcher/mkmanifest.py [launcher/game.json] [recomplauncher.json]      (defaults shown)
    python -I launcher/mkmanifest.py --check                                          fail if the file is out of date
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def build(g):
    prog = g["program"]
    m = {
        "$schema": "https://recomplauncher.com/schema/recomplauncher.json",
        "format": 1,
        "name": g["name"],
        "repo": g["repo"],
        "inputs": [{
            "id": "game",
            "label": g.get("disc_label") or "Your %s disc image (%s)." % (g["name"], g["serial"]),
            "formats": [{"type": "file", "extensions": g.get("disc_extensions", ["iso"])}],
            "check": {"ids": [g["serial"]]},
        }],
        "start": {"program": [prog + ".exe"], "args": ["--root", "{data}", "--disc={input:game}", "run"]},
        "prepare": {
            "program": [prog + ".exe"],
            "args": ["--root", "{data}", "--disc={input:game}", "prepare"],
            "label": "Translating the game's code from your disc and building it",
            "done": ["{data}/game/%s" % g["elf"]],
            "options": [{
                "id": "downloads",
                "label": "Download the build tools and the project's source",
                "note": "From GitHub and python.org, kept in the game's folder: this project's source, the "
                        "llvm-mingw C compiler and a small Python for the code translators (about 200 MB).",
                "required": True,
                "os": ["windows"],
                "args": ["--accept-downloads"],
            }],
        },
        "config": [{"id": "main", "format": "ini", "file": [{"path": "{data}/game/%s" % g["ini"]}]}],
    }
    if g.get("dumps"):                      # only values checked against a dump database (never invented)
        m["inputs"][0]["dumps"] = g["dumps"]
    for k, v in g.get("manifest", {}).items():
        m[k] = v
    return m


def text_of(m):
    return json.dumps(m, indent=2, ensure_ascii=False) + "\n"


def main(argv):
    check = "--check" in argv
    args = [a for a in argv if a != "--check"]
    prof = args[0] if args else os.path.join(HERE, "game.json")
    out = args[1] if len(args) > 1 else os.path.join(HERE, "..", "recomplauncher.json")
    with open(prof, encoding="utf-8") as f:
        g = json.load(f)
    text = text_of(build(g))
    if check:
        try:
            with open(out, encoding="utf-8") as f:
                same = f.read() == text
        except OSError:
            same = False
        if not same:
            sys.exit("%s is out of date: run python -I launcher/mkmanifest.py" % out)
        print("%s is up to date" % out)
        return
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("wrote %s" % os.path.normpath(out))


if __name__ == "__main__":
    main(sys.argv[1:])
